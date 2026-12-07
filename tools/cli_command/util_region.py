#!/usr/bin/env python3
# coding=utf-8
"""Unified China / overseas region detection (stdlib-only, zero dependencies).

Decision layers (in priority order):
  1. Explicit environment overrides (0 ms):
     - OPEN_COUNTRY_CODE: "China"/"CN" -> China, any other non-empty -> Other
     - TUYAOPEN_CN_DOWNLOAD: "1"/"true"/"yes" -> China, "0"/"false"/"no" -> Other
  2. Proxy-aware TTL cache (.cache/region.json + in-memory cache, 0 ms):
     - Invalidated automatically when HTTP_PROXY / HTTPS_PROXY / ALL_PROXY /
       NO_PROXY changes, or when TTL expires (6h for probe, 5m for timezone).
  3. Concurrent real-endpoint latency probe (when allow_network=True, <=1.5s):
     - Parallel HTTPS HEAD to https://github.com and https://gitee.com.
     - Automatically honors system proxy settings via urllib.
  4. Offline timezone heuristic fallback (0 ms):
     - Excludes known non-mainland UTC+8 timezones (e.g. Asia/Singapore,
       Asia/Taipei, Australia/Perth), falls back to UTC+8 +/- 30 min.

Can be imported by tools.cli_command.* or executed directly as a CLI helper
from export.sh / export.ps1 once any Python 3 interpreter is available.
"""

from __future__ import annotations

import argparse
from concurrent.futures import ThreadPoolExecutor
from dataclasses import dataclass, asdict
import datetime
import hashlib
import json
import os
import sys
import threading
import time
import urllib.error
import urllib.request
from typing import Dict, Optional, Tuple


REGION_CHINA = "China"
REGION_OTHER = "Other"

PROBE_URL_GITHUB = "https://github.com"
PROBE_URL_GITEE = "https://gitee.com"
PROBE_TIMEOUT_SEC = 1.5
GITHUB_FAST_THRESHOLD_MS = 350.0
GITEE_SPEEDUP_RATIO = 0.6

CACHE_TTL_PROBE_SEC = 6 * 3600
CACHE_TTL_TIMEZONE_SEC = 5 * 60
CACHE_FILENAME = "region.json"

CN_TZ_OFFSET_TARGET_MIN = 480
CN_TZ_OFFSET_TOLERANCE_MIN = 30

_CN_TIMEZONE_NAMES = frozenset({
    "asia/shanghai",
    "asia/chongqing",
    "asia/chungking",
    "asia/harbin",
    "asia/urumqi",
    "asia/kashgar",
    "prc",
    "china standard time",
})

_NON_CN_UTC8_TIMEZONE_NAMES = frozenset({
    "asia/singapore",
    "asia/kuala_lumpur",
    "asia/kuching",
    "asia/manila",
    "asia/taipei",
    "asia/hong_kong",
    "asia/macau",
    "asia/macao",
    "asia/makassar",
    "asia/brunei",
    "asia/irkutsk",
    "asia/ulaanbaatar",
    "asia/ulan_bator",
    "asia/choibalsan",
    "australia/perth",
    "australia/west",
    "singapore",
    "hongkong",
    "roc",
    "singapore standard time",
    "taipei standard time",
    "w. australia standard time",
    "malay peninsula standard time",
    "north asia east standard time",
    "ulaanbaatar standard time",
})

_PROXY_ENV_KEYS = (
    "HTTP_PROXY",
    "HTTPS_PROXY",
    "ALL_PROXY",
    "NO_PROXY",
    "http_proxy",
    "https_proxy",
    "all_proxy",
    "no_proxy",
)


@dataclass(frozen=True)
class RegionResult:
    region: str
    source: str  # "env" | "cache" | "probe" | "timezone"
    reason: str = ""
    github_ms: Optional[float] = None
    gitee_ms: Optional[float] = None


# In-memory cache keyed by (cache_path, proxy_fingerprint) -> (expires_at, RegionResult)
_MEM_CACHE: Dict[Tuple[str, str], Tuple[float, RegionResult]] = {}


def reset_region_cache() -> None:
    """Clear in-memory region cache (primarily for tests)."""
    _MEM_CACHE.clear()


def normalize_region_value(raw: Optional[str]) -> Optional[str]:
    """Normalize an explicit OPEN_COUNTRY_CODE value to 'China' or 'Other'."""
    if not isinstance(raw, str):
        return None
    val = raw.strip()
    if not val:
        return None
    low = val.lower()
    if low in ("china", "cn", "prc", "zh_cn", "zh-cn"):
        return REGION_CHINA
    return REGION_OTHER


def _parse_cn_download_flag(raw: Optional[str]) -> Optional[str]:
    if not isinstance(raw, str):
        return None
    val = raw.strip().lower()
    if val in ("1", "true", "yes", "on"):
        return REGION_CHINA
    if val in ("0", "false", "no", "off"):
        return REGION_OTHER
    return None


def detect_region_from_env(env: Optional[Dict[str, str]] = None) -> Optional[RegionResult]:
    """Layer 1: explicit environment variable overrides."""
    environ = os.environ if env is None else env

    country_raw = environ.get("OPEN_COUNTRY_CODE", "")
    exported_cc = environ.get("_TUYA_EXPORTED_COUNTRY_CODE", "")
    # Ignore OPEN_COUNTRY_CODE auto-exported by export.sh / export.ps1 / tos.py
    # so Layer 2 proxy-aware TTL cache and Layer 3 re-probing remain active.
    if country_raw and country_raw == exported_cc:
        country_raw = ""
    country_norm = normalize_region_value(country_raw)
    if country_norm is not None:
        return RegionResult(
            region=country_norm,
            source="env",
            reason=f"OPEN_COUNTRY_CODE={country_raw.strip()}",
        )

    cn_dl_raw = environ.get("TUYAOPEN_CN_DOWNLOAD", "")
    cn_dl_norm = _parse_cn_download_flag(cn_dl_raw)
    if cn_dl_norm is not None:
        return RegionResult(
            region=cn_dl_norm,
            source="env",
            reason=f"TUYAOPEN_CN_DOWNLOAD={cn_dl_raw.strip()}",
        )

    return None


def compute_proxy_fingerprint(env: Optional[Dict[str, str]] = None) -> str:
    """Hash active proxy environment variables so proxy toggles invalidate cache."""
    environ = os.environ if env is None else env
    pairs = [f"{k}={environ.get(k, '').strip()}" for k in _PROXY_ENV_KEYS if environ.get(k, "").strip()]
    joined = "\n".join(pairs).encode("utf-8")
    return hashlib.sha256(joined).hexdigest()[:12]


def _get_system_timezone_name() -> str:
    """Best-effort offline lookup of the OS timezone identifier."""
    tz_env = os.environ.get("TZ", "").strip()
    if tz_env:
        return tz_env.lstrip(":")

    # Linux / macOS: /etc/localtime is commonly a symlink into .../zoneinfo/<Area>/<City>
    try:
        localtime = "/etc/localtime"
        if os.path.islink(localtime):
            target = os.path.realpath(localtime)
            marker = "zoneinfo/"
            idx = target.find(marker)
            if idx != -1:
                return target[idx + len(marker):].strip()
    except OSError:
        pass

    # Debian / Ubuntu fallback
    try:
        if os.path.isfile("/etc/timezone"):
            with open("/etc/timezone", "r", encoding="utf-8") as f:
                name = f.read().strip()
                if name:
                    return name
    except OSError:
        pass

    # Standard library fallback (covers Windows tzname such as "China Standard Time")
    try:
        tzinfo = datetime.datetime.now().astimezone().tzinfo
        if tzinfo is not None:
            key = getattr(tzinfo, "key", None)
            if key:
                return str(key)
            name = tzinfo.tzname(None)
            if name:
                return str(name)
    except Exception:
        pass

    return ""


def _get_local_utc_offset_minutes() -> Optional[int]:
    try:
        offset = datetime.datetime.now().astimezone().utcoffset()
        if offset is None:
            return None
        return int(offset.total_seconds() // 60)
    except Exception:
        return None


def detect_region_by_timezone(
    tz_name: Optional[str] = None,
    offset_minutes: Optional[int] = None,
) -> RegionResult:
    """Layer 4: offline timezone heuristic fallback."""
    resolved_name = _get_system_timezone_name() if tz_name is None else tz_name
    low_name = resolved_name.strip().lower()

    if low_name in _CN_TIMEZONE_NAMES:
        return RegionResult(
            region=REGION_CHINA,
            source="timezone",
            reason=f"tz={resolved_name}",
        )
    if low_name in _NON_CN_UTC8_TIMEZONE_NAMES:
        return RegionResult(
            region=REGION_OTHER,
            source="timezone",
            reason=f"non-CN tz={resolved_name}",
        )

    resolved_offset = _get_local_utc_offset_minutes() if offset_minutes is None else offset_minutes
    if resolved_offset is not None:
        lo = CN_TZ_OFFSET_TARGET_MIN - CN_TZ_OFFSET_TOLERANCE_MIN
        hi = CN_TZ_OFFSET_TARGET_MIN + CN_TZ_OFFSET_TOLERANCE_MIN
        if lo <= resolved_offset <= hi:
            return RegionResult(
                region=REGION_CHINA,
                source="timezone",
                reason=f"UTC offset={resolved_offset}m",
            )
        return RegionResult(
            region=REGION_OTHER,
            source="timezone",
            reason=f"UTC offset={resolved_offset}m",
        )

    return RegionResult(
        region=REGION_OTHER,
        source="timezone",
        reason="timezone unavailable",
    )


class _NoRedirectHandler(urllib.request.HTTPRedirectHandler):
    """Do not follow 3xx redirects during latency probing (keeps timeout bounded)."""

    def redirect_request(self, req, fp, code, msg, headers, newurl):
        return None


def _build_probe_opener() -> urllib.request.OpenerDirector:
    """Build a fresh opener per probe so proxy env changes take effect immediately."""
    return urllib.request.build_opener(_NoRedirectHandler())


def _is_reachable_http_status(status: Optional[int]) -> bool:
    """Only 2xx/3xx/4xx (excluding 407 proxy auth) prove target reachability.

    5xx (e.g. 502/503/504 from an unreachable proxy) and 407 indicate proxy
    failure rather than fast target reachability.
    """
    return isinstance(status, int) and 200 <= status < 500 and status != 407


def _probe_single_url(url: str, timeout: float = PROBE_TIMEOUT_SEC) -> Optional[float]:
    """Send a lightweight non-redirecting HTTPS HEAD probe and return latency in ms."""
    req = urllib.request.Request(
        url,
        method="HEAD",
        headers={"User-Agent": "TuyaOpen-RegionProbe/1.0"},
    )
    opener = _build_probe_opener()
    start = time.monotonic()
    try:
        with opener.open(req, timeout=timeout) as resp:
            status = getattr(resp, "status", None)
            if status is None:
                status = resp.getcode() if hasattr(resp, "getcode") else 200
            if not _is_reachable_http_status(status):
                return None
            return round((time.monotonic() - start) * 1000.0, 1)
    except urllib.error.HTTPError as e:
        if not _is_reachable_http_status(e.code):
            return None
        return round((time.monotonic() - start) * 1000.0, 1)
    except Exception:
        return None


def probe_endpoints(
    timeout: float = PROBE_TIMEOUT_SEC,
    github_url: str = PROBE_URL_GITHUB,
    gitee_url: str = PROBE_URL_GITEE,
) -> Tuple[Optional[float], Optional[float]]:
    """Concurrently probe GitHub and Gitee; total wall time is bounded by timeout."""
    with ThreadPoolExecutor(max_workers=2) as pool:
        f_gh = pool.submit(_probe_single_url, github_url, timeout)
        f_gt = pool.submit(_probe_single_url, gitee_url, timeout)
        gh_ms = f_gh.result()
        gt_ms = f_gt.result()
    return gh_ms, gt_ms


def decide_region_from_probe(
    github_ms: Optional[float],
    gitee_ms: Optional[float],
    tz_hint: Optional[str] = None,
) -> Optional[RegionResult]:
    """Decide region from concurrent endpoint latencies."""
    if github_ms is None and gitee_ms is None:
        return None

    if github_ms is None and gitee_ms is not None:
        return RegionResult(
            region=REGION_CHINA,
            source="probe",
            reason=f"gitee reachable ({gitee_ms}ms), github unreachable",
            github_ms=github_ms,
            gitee_ms=gitee_ms,
        )

    if github_ms is not None and gitee_ms is None:
        return RegionResult(
            region=REGION_OTHER,
            source="probe",
            reason=f"github reachable ({github_ms}ms), gitee unreachable",
            github_ms=github_ms,
            gitee_ms=gitee_ms,
        )

    # Both reachable: prefer upstream GitHub when fast and healthy.
    assert github_ms is not None and gitee_ms is not None
    if github_ms <= GITHUB_FAST_THRESHOLD_MS:
        return RegionResult(
            region=REGION_OTHER,
            source="probe",
            reason=f"github fast ({github_ms}ms <= {GITHUB_FAST_THRESHOLD_MS}ms, gitee={gitee_ms}ms)",
            github_ms=github_ms,
            gitee_ms=gitee_ms,
        )

    if gitee_ms < github_ms * GITEE_SPEEDUP_RATIO:
        return RegionResult(
            region=REGION_CHINA,
            source="probe",
            reason=f"gitee much faster ({gitee_ms}ms vs github {github_ms}ms)",
            github_ms=github_ms,
            gitee_ms=gitee_ms,
        )

    if gitee_ms < github_ms and tz_hint == REGION_CHINA:
        return RegionResult(
            region=REGION_CHINA,
            source="probe",
            reason=f"gitee faster ({gitee_ms}ms vs github {github_ms}ms, tz=China)",
            github_ms=github_ms,
            gitee_ms=gitee_ms,
        )

    return RegionResult(
        region=REGION_OTHER,
        source="probe",
        reason=f"github preferred ({github_ms}ms vs gitee {gitee_ms}ms)",
        github_ms=github_ms,
        gitee_ms=gitee_ms,
    )


def _resolve_cache_file(
    cache_dir: Optional[str] = None,
    env: Optional[Dict[str, str]] = None,
) -> Optional[str]:
    if cache_dir:
        return os.path.join(cache_dir, CACHE_FILENAME)
    environ = os.environ if env is None else env
    sdk_root = environ.get("OPEN_SDK_ROOT", "").strip()
    if sdk_root and os.path.isdir(sdk_root):
        return os.path.join(sdk_root, ".cache", CACHE_FILENAME)
    # Fallback relative to this file: <open_root>/tools/cli_command/util_region.py
    candidate = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
    if os.path.isfile(os.path.join(candidate, "tos.py")):
        return os.path.join(candidate, ".cache", CACHE_FILENAME)
    return None


def _read_disk_cache(cache_file: Optional[str], proxy_fp: str, now: float) -> Optional[Tuple[float, RegionResult]]:
    if not cache_file or not os.path.isfile(cache_file):
        return None
    try:
        with open(cache_file, "r", encoding="utf-8") as f:
            data = json.load(f)
    except Exception:
        return None

    if not isinstance(data, dict):
        return None
    if data.get("proxy_fingerprint") != proxy_fp:
        return None

    region = normalize_region_value(data.get("region"))
    if region is None:
        return None

    ts = data.get("timestamp")
    if isinstance(ts, bool) or not isinstance(ts, (int, float)):
        return None

    orig_source = str(data.get("source", "probe"))
    ttl = CACHE_TTL_PROBE_SEC if orig_source == "probe" else CACHE_TTL_TIMEZONE_SEC
    expires_at = float(ts) + ttl
    if now >= expires_at:
        return None

    gh_ms = data.get("github_ms")
    gt_ms = data.get("gitee_ms")
    if isinstance(gh_ms, bool) or not isinstance(gh_ms, (int, float)):
        gh_ms = None
    if isinstance(gt_ms, bool) or not isinstance(gt_ms, (int, float)):
        gt_ms = None

    return expires_at, RegionResult(
        region=region,
        source="cache",
        reason=f"cached({orig_source}): {data.get('reason', '')}".strip(),
        github_ms=gh_ms,
        gitee_ms=gt_ms,
    )


def _write_disk_cache(cache_file: Optional[str], proxy_fp: str, result: RegionResult, now: float) -> None:
    if not cache_file:
        return
    try:
        parent = os.path.dirname(cache_file)
        os.makedirs(parent, exist_ok=True)
        payload = {
            "region": result.region,
            "source": result.source,
            "reason": result.reason,
            "github_ms": result.github_ms,
            "gitee_ms": result.gitee_ms,
            "proxy_fingerprint": proxy_fp,
            "timestamp": now,
        }
        tmp_file = f"{cache_file}.{os.getpid()}.{threading.get_ident()}.tmp"
        try:
            with open(tmp_file, "w", encoding="utf-8") as f:
                json.dump(payload, f, indent=2)
            os.replace(tmp_file, cache_file)
        except OSError:
            try:
                if os.path.exists(tmp_file):
                    os.remove(tmp_file)
            except OSError:
                pass
            raise
    except OSError:
        # Read-only filesystem or sandbox: silently keep in-memory cache only.
        pass


def persist_probe_result(
    region: str,
    *,
    cache_dir: Optional[str] = None,
    source: str = "probe",
    reason: str = "native bare-metal probe",
    env: Optional[Dict[str, str]] = None,
) -> Optional[RegionResult]:
    """Persist a bare-metal shell/PowerShell probe result into region.json."""
    norm = normalize_region_value(region)
    if norm is None:
        return None
    now = time.time()
    proxy_fp = compute_proxy_fingerprint(env)
    cache_file = _resolve_cache_file(cache_dir, env=env)
    res = RegionResult(region=norm, source=source, reason=reason)
    _write_disk_cache(cache_file, proxy_fp, res, now)
    ttl = CACHE_TTL_PROBE_SEC if source == "probe" else CACHE_TTL_TIMEZONE_SEC
    _MEM_CACHE[(cache_file or "", proxy_fp)] = (now + ttl, res)
    return res


def detect_region(
    *,
    cache_dir: Optional[str] = None,
    allow_network: bool = True,
    force_refresh: bool = False,
    probe_timeout: float = PROBE_TIMEOUT_SEC,
    env: Optional[Dict[str, str]] = None,
) -> RegionResult:
    """Run the 4-layer region detection pipeline."""
    # Layer 1: explicit env override always wins immediately.
    env_res = detect_region_from_env(env)
    if env_res is not None:
        return env_res

    proxy_fp = compute_proxy_fingerprint(env)
    cache_file = _resolve_cache_file(cache_dir, env=env)
    mem_key = (cache_file or "", proxy_fp)
    now = time.time()

    # Layer 2: in-memory and disk TTL cache.
    if not force_refresh:
        mem_entry = _MEM_CACHE.get(mem_key)
        if mem_entry is not None and now < mem_entry[0]:
            return mem_entry[1]

        disk_entry = _read_disk_cache(cache_file, proxy_fp, now)
        if disk_entry is not None:
            _MEM_CACHE[mem_key] = disk_entry
            return disk_entry[1]

    # Layer 3: concurrent real-endpoint probe.
    tz_res = detect_region_by_timezone()
    result: Optional[RegionResult] = None
    if allow_network:
        gh_ms, gt_ms = probe_endpoints(timeout=probe_timeout)
        result = decide_region_from_probe(gh_ms, gt_ms, tz_hint=tz_res.region)

    # Layer 4: offline timezone fallback.
    if result is None:
        result = tz_res

    ttl = CACHE_TTL_PROBE_SEC if result.source == "probe" else CACHE_TTL_TIMEZONE_SEC
    _MEM_CACHE[mem_key] = (now + ttl, result)
    # Only persist disk cache when we actually ran a network probe (or when
    # explicitly refreshing), so an offline warm-start never poisons a later
    # cold-start download with a stale timezone guess.
    if allow_network or force_refresh:
        _write_disk_cache(cache_file, proxy_fp, result, now)
    return result


def get_country_code(allow_network: bool = True) -> str:
    """Return 'China' or 'Other' using the unified detector."""
    return detect_region(allow_network=allow_network).region


def is_china_region(allow_network: bool = True) -> bool:
    """Return True if the active region is mainland China."""
    return get_country_code(allow_network=allow_network) == REGION_CHINA


def export_country_code(allow_network: bool = True) -> str:
    """Detect and publish OPEN_COUNTRY_CODE ('China' or 'Other') to os.environ."""
    prev_cc = os.environ.get("OPEN_COUNTRY_CODE", "")
    prev_exported = os.environ.get("_TUYA_EXPORTED_COUNTRY_CODE", "")
    user_explicit = bool(prev_cc and prev_cc != prev_exported)
    code = get_country_code(allow_network=allow_network)
    os.environ["OPEN_COUNTRY_CODE"] = code
    if not user_explicit:
        os.environ["_TUYA_EXPORTED_COUNTRY_CODE"] = code
    return code


def main(argv=None) -> int:
    parser = argparse.ArgumentParser(description="Detect TuyaOpen download region (China or Other).")
    parser.add_argument("--cache-dir", default=None, help="Directory for region.json cache.")
    parser.add_argument("--no-network", action="store_true", help="Disable active network latency probe.")
    parser.add_argument("--refresh", action="store_true", help="Ignore existing cache and re-detect.")
    parser.add_argument("--timeout", type=float, default=PROBE_TIMEOUT_SEC, help="Per-probe timeout in seconds.")
    parser.add_argument("--write-cache", default=None, help="Persist an externally probed region ('China'/'Other') into region.json.")
    parser.add_argument("--json", action="store_true", dest="as_json", help="Emit full JSON result.")
    args = parser.parse_args(argv)

    if args.write_cache:
        persisted = persist_probe_result(
            args.write_cache,
            cache_dir=args.cache_dir,
            source="probe",
            reason="bare-metal native probe",
        )
        if persisted is None:
            return 1
        if args.as_json:
            print(json.dumps(asdict(persisted)))
        else:
            print(persisted.region)
        return 0

    res = detect_region(
        cache_dir=args.cache_dir,
        allow_network=not args.no_network,
        force_refresh=args.refresh,
        probe_timeout=args.timeout,
    )
    if args.as_json:
        print(json.dumps(asdict(res)))
    else:
        print(res.region)
    return 0


if __name__ == "__main__":
    sys.exit(main())
