#!/usr/bin/env python3
# coding=utf-8
"""Unified uv dependency sync helper with real mirror support and failover.

Zero third-party dependencies (stdlib-only) so export.sh, export.ps1, and
cli_prepare.py can all share one implementation across Linux, macOS, and Windows.

Why `uv export --frozen` + `uv pip sync --require-hashes` for mirrors?
  `uv.lock` pins absolute `https://files.pythonhosted.org/...` wheel URLs.
  `uv sync --frozen` downloads directly from those lockfile URLs and ignores
  UV_DEFAULT_INDEX / UV_INDEX_URL / uv.toml default indexes. Exporting a
  hash-pinned requirements file from `uv.lock` and running `uv pip sync
  --require-hashes --default-index <mirror>` keeps `uv.lock` untouched and
  cryptographically verified while actually downloading wheels from the mirror.
"""

from __future__ import annotations

import argparse
from dataclasses import dataclass
import os
import re
import subprocess
import sys
import tempfile
import time
from typing import Dict, List, Optional, Sequence, Tuple

# Allow running both as `python tools/cli_command/util_uv_sync.py` and as
# `from tools.cli_command import util_uv_sync`.
_THIS_DIR = os.path.dirname(os.path.abspath(__file__))
if _THIS_DIR not in sys.path:
    sys.path.insert(0, _THIS_DIR)

try:
    from tools.cli_command import util_mirrors, util_region
except ImportError:
    import util_mirrors  # type: ignore
    import util_region  # type: ignore


_PYPI_MIRRORS_DEFAULT = util_mirrors.get_pypi_mirrors()
ALIYUN_PYPI_INDEX = (
    _PYPI_MIRRORS_DEFAULT[0][1]
    if len(_PYPI_MIRRORS_DEFAULT) >= 1
    else "https://mirrors.aliyun.com/pypi/simple/"
)
TSINGHUA_PYPI_INDEX = (
    _PYPI_MIRRORS_DEFAULT[1][1]
    if len(_PYPI_MIRRORS_DEFAULT) >= 2
    else "https://pypi.tuna.tsinghua.edu.cn/simple"
)

DEFAULT_HTTP_RETRIES = "3"

_RECOVERABLE_ERROR_RE = re.compile(
    r"(network|timeout|timed out|connection|dns|resolve|tls|ssl|handshake|"
    r"reset by peer|broken pipe|eof|50[0-9]|502|503|504|429|403|404|"
    r"failed to download|failed to fetch|reqwest|hyper|certificate|"
    r"no solution found|could not find|no matching distribution|"
    r"hash mismatch|does not match the expected hash|checksum|digest|"
    r"error sending request|client error)",
    re.IGNORECASE,
)

_LOCK_PKG_RE = re.compile(r"^\[\[package\]\]", re.MULTILINE)
_PKG_SUMMARY_RE = re.compile(r"\b(?:Installed|Audited)\s+(\d+)\s+packages?\b", re.IGNORECASE)


@dataclass(frozen=True)
class SyncSource:
    label: str
    index_url: Optional[str]  # None => native `uv sync --frozen` (PyPI default)
    preserve_extra_indexes: bool = False


def count_lock_packages(project_root: str) -> int:
    lock_path = os.path.join(project_root, "uv.lock")
    if not os.path.isfile(lock_path):
        return 1
    try:
        with open(lock_path, "r", encoding="utf-8") as f:
            count = len(_LOCK_PKG_RE.findall(f.read()))
        return max(1, count)
    except OSError:
        return 1


def _extract_user_index(environ: Dict[str, str]) -> str:
    for key in ("UV_DEFAULT_INDEX", "UV_INDEX_URL", "UV_INDEX"):
        raw = environ.get(key, "").strip()
        if not raw:
            continue
        # UV_INDEX may carry space-separated entries or `name=url` format.
        first = raw.split()[0]
        if "=" in first and not first.startswith(("http://", "https://", "file://")):
            first = first.split("=", 1)[1].strip()
        if first:
            return first
    return ""


def build_sync_sources(
    env: Optional[Dict[str, str]] = None,
    *,
    allow_network_detect: bool = True,
) -> List[SyncSource]:
    """Build ordered [primary, fallback...] PyPI sources."""
    environ = os.environ if env is None else env

    # 1. Respect explicit user uv index settings (never clobber private mirrors).
    user_index = _extract_user_index(environ)
    if user_index:
        return [SyncSource("custom PyPI index", user_index, preserve_extra_indexes=True)]

    pypi_mirrors = util_mirrors.get_pypi_mirrors()
    cn_sources = [SyncSource(label, url) for label, url in pypi_mirrors]

    # 2. Explicit TUYAOPEN_PYPI_MIRROR override (backward compatibility).
    pypi_override = environ.get("TUYAOPEN_PYPI_MIRROR", "").strip()
    if pypi_override == "1":
        return [
            *cn_sources,
            SyncSource("PyPI (default)", None),
        ]
    if pypi_override == "0":
        return [SyncSource("PyPI (default)", None)]

    # 3. Unified region detection with bidirectional failover (respecting custom env).
    region = util_region.detect_region(
        allow_network=allow_network_detect,
        env=env,
    ).region
    is_cn = region == util_region.REGION_CHINA

    if is_cn:
        return [
            *cn_sources,
            SyncSource("PyPI (default)", None),
        ]

    overseas_sources = [SyncSource("PyPI (default)", None)]
    if cn_sources:
        overseas_sources.append(cn_sources[0])
    return overseas_sources


def is_recoverable_sync_error(output_text: str) -> bool:
    """Return True if uv output indicates a network / mirror / index failure."""
    if not output_text or not output_text.strip():
        return True
    return bool(_RECOVERABLE_ERROR_RE.search(output_text))


def _resolve_wheelhouse_dir(project_root: str, env: Dict[str, str]) -> Optional[str]:
    explicit = env.get("TUYAOPEN_WHEELHOUSE", "").strip()
    if explicit and os.path.isdir(explicit):
        return explicit
    default_dir = os.path.join(project_root, ".tools", "wheels")
    if os.path.isdir(default_dir):
        return default_dir
    return None


def _build_uv_env(
    base_env: Dict[str, str],
    *,
    clear_index_vars: bool,
    preserve_extra_indexes: bool = False,
    ide_mode: bool = False,
) -> Dict[str, str]:
    env = dict(base_env)
    if clear_index_vars:
        # Always preserve user-supplied UV_EXTRA_INDEX_URL so private extra
        # indexes keep working alongside CN mirrors as well as custom indexes.
        keys = (
            ("UV_DEFAULT_INDEX", "UV_INDEX_URL")
            if preserve_extra_indexes
            else ("UV_DEFAULT_INDEX", "UV_INDEX_URL", "UV_INDEX")
        )
        for k in keys:
            env.pop(k, None)
    if not env.get("UV_HTTP_RETRIES", "").strip():
        env["UV_HTTP_RETRIES"] = DEFAULT_HTTP_RETRIES
    if not env.get("UV_LINK_MODE", "").strip():
        env["UV_LINK_MODE"] = "copy"
    if ide_mode and not env.get("UV_NO_PROGRESS", "").strip():
        env["UV_NO_PROGRESS"] = "1"
    return env


def _export_locked_requirements(
    uv_exe: str,
    project_root: str,
    out_path: str,
    env: Dict[str, str],
) -> Tuple[int, str]:
    cmd = [
        uv_exe,
        "export",
        "--frozen",
        "--no-emit-project",
        "--quiet",
        "-o",
        out_path,
    ]
    try:
        proc = subprocess.run(
            cmd,
            cwd=project_root,
            env=env,
            stdout=subprocess.PIPE,
            stderr=subprocess.STDOUT,
            text=True,
        )
        return proc.returncode, proc.stdout or ""
    except OSError as e:
        return 1, str(e)


class _IdeProgressTracker:
    """Emit `[TuyaOpen] Syncing dependencies [###---] N/M (P%) - pkg` to stderr."""

    def __init__(self, total: int, bar_width: int = 28) -> None:
        self.total = max(1, total)
        self.bar_width = bar_width
        self.current = 0
        self.downloaded = 0
        self.last_pkg = ""
        self.last_pct = -1
        self.last_emit = 0.0

    def _emit(self, force: bool = False) -> None:
        pct = min(100, (self.current * 100) // self.total)
        now = time.monotonic()
        if not force and pct == self.last_pct and (now - self.last_emit) < 0.2:
            return
        filled = (pct * self.bar_width) // 100
        bar = "#" * filled + "-" * (self.bar_width - filled)
        suffix = f" - {self.last_pkg}" if self.last_pkg else ""
        sys.stderr.write(
            f"[TuyaOpen] Syncing dependencies [{bar}] {self.current}/{self.total} ({pct}%){suffix}\n"
        )
        sys.stderr.flush()
        self.last_pct = pct
        self.last_emit = now

    def feed(self, line: str) -> None:
        stripped = line.strip()
        if stripped.startswith("+ "):
            pkg = stripped[2:].split()[0]
            self.current = min(self.total, self.current + 1)
            self.last_pkg = pkg
            self._emit()
            return
        if stripped.lower().startswith("downloading "):
            pkg = stripped[len("downloading "):].split()[0]
            self.downloaded += 1
            # Advance softly during download phase (capped below total until install finishes).
            dl_progress = min(max(1, self.total - 1), self.downloaded // 2 + 1)
            if dl_progress > self.current:
                self.current = dl_progress
            self.last_pkg = pkg
            self._emit()
            return
        m = _PKG_SUMMARY_RE.search(stripped)
        if m:
            count = int(m.group(1))
            if count > self.current:
                self.current = min(self.total, count)
            self._emit(force=True)

    def finish(self) -> None:
        if self.current < self.total:
            self.current = self.total
            self.last_pkg = "done"
            self._emit(force=True)


def _run_uv_command(
    cmd: Sequence[str],
    *,
    cwd: str,
    env: Dict[str, str],
    ide_mode: bool,
    total_pkgs: int,
    verbose: bool,
) -> Tuple[int, str]:
    diag_lines: List[str] = []
    tracker = _IdeProgressTracker(total_pkgs) if ide_mode else None

    try:
        with subprocess.Popen(
            list(cmd),
            cwd=cwd,
            env=env,
            stdout=subprocess.PIPE,
            stderr=subprocess.STDOUT,
            text=True,
            errors="replace",
        ) as proc:
            assert proc.stdout is not None
            for raw_line in proc.stdout:
                diag_lines.append(raw_line)
                if len(diag_lines) > 200:
                    diag_lines = diag_lines[-200:]
                if ide_mode and tracker is not None:
                    tracker.feed(raw_line)
                    if verbose:
                        sys.stderr.write(raw_line)
                        sys.stderr.flush()
                else:
                    sys.stderr.write(raw_line)
                    sys.stderr.flush()
            rc = proc.wait()
    except OSError as e:
        return 1, str(e)

    if rc == 0 and tracker is not None:
        tracker.finish()
    return rc, "".join(diag_lines)


def _build_attempt_command(
    *,
    uv_exe: str,
    source: SyncSource,
    venv_python: str,
    req_file: Optional[str],
    wheelhouse: Optional[str],
    reinstall_package: Optional[str],
) -> List[str]:
    if source.index_url is None:
        cmd = [uv_exe, "sync", "--frozen"]
        if reinstall_package:
            cmd.extend(["--reinstall-package", reinstall_package])
        if wheelhouse:
            cmd.extend(["--find-links", wheelhouse])
        return cmd

    assert req_file is not None
    cmd = [
        uv_exe,
        "pip",
        "sync",
        req_file,
        "--require-hashes",
        "--default-index",
        source.index_url,
        "--python",
        venv_python,
    ]
    if reinstall_package:
        cmd.extend(["--reinstall-package", reinstall_package])
    if wheelhouse:
        cmd.extend(["--find-links", wheelhouse])
    return cmd


def sync_dependencies(
    *,
    uv_exe: str,
    project_root: str,
    venv_python: str,
    reinstall_package: Optional[str] = None,
    ide_mode: Optional[bool] = None,
    verbose: Optional[bool] = None,
    env: Optional[Dict[str, str]] = None,
) -> int:
    """Sync project .venv from uv.lock with real mirror support and failover."""
    base_env = dict(os.environ if env is None else env)
    is_ide = (
        base_env.get("TUYAOPEN_EXPORT_IDE", "") == "1"
        if ide_mode is None
        else ide_mode
    )
    is_verbose = (
        bool(base_env.get("TUYAOPEN_EXPORT_VERBOSE", ""))
        if verbose is None
        else verbose
    )

    total_pkgs = count_lock_packages(project_root)
    wheelhouse = _resolve_wheelhouse_dir(project_root, base_env)

    # Fast path: when .venv + local uv cache already satisfy uv.lock completely
    # (e.g. warm verbose self-check or offline rebuild), finish in milliseconds
    # with zero network requests before touching region detection or any remote mirror.
    if not reinstall_package and os.path.isfile(venv_python):
        offline_env = _build_uv_env(base_env, clear_index_vars=False, ide_mode=is_ide)
        offline_cmd = [uv_exe, "sync", "--frozen", "--offline"]
        if wheelhouse:
            offline_cmd.extend(["--find-links", wheelhouse])
        try:
            probe_proc = subprocess.run(
                offline_cmd,
                cwd=project_root,
                env=offline_env,
                stdout=subprocess.PIPE,
                stderr=subprocess.STDOUT,
                text=True,
            )
            if probe_proc.returncode == 0:
                if is_verbose and probe_proc.stdout:
                    sys.stderr.write(probe_proc.stdout)
                    sys.stderr.flush()
                if is_ide:
                    tracker = _IdeProgressTracker(total_pkgs)
                    tracker.finish()
                return 0
        except OSError:
            pass

    sources = build_sync_sources(base_env)

    exported_req: Optional[str] = None
    export_failed = False
    last_rc = 1
    last_diag = ""

    try:
        for idx, source in enumerate(sources):
            if source.index_url is not None and export_failed:
                # uv export already failed; skip remaining mirror sources and
                # fall through to any native `uv sync --frozen` fallback.
                continue

            if idx == 0:
                if reinstall_package:
                    sys.stderr.write(
                        f"[TuyaOpen] Reinstalling {reinstall_package} from {source.label}...\n"
                    )
                else:
                    sys.stderr.write(
                        f"[TuyaOpen] Syncing {total_pkgs} Python dependencies from {source.label}...\n"
                    )
            else:
                sys.stderr.write(
                    f"[TuyaOpen] Retrying dependency sync from {source.label}...\n"
                )
            sys.stderr.flush()

            run_env = _build_uv_env(
                base_env,
                clear_index_vars=(source.index_url is not None),
                preserve_extra_indexes=source.preserve_extra_indexes,
                ide_mode=is_ide,
            )

            if source.index_url is not None and exported_req is None:
                fd, exported_req = tempfile.mkstemp(
                    prefix="tuyaopen_uv_req_", suffix=".txt"
                )
                os.close(fd)
                exp_rc, exp_out = _export_locked_requirements(
                    uv_exe, project_root, exported_req, run_env
                )
                if exp_rc != 0:
                    export_failed = True
                    last_rc = exp_rc
                    last_diag = exp_out
                    try:
                        os.remove(exported_req)
                    except OSError:
                        pass
                    exported_req = None
                    has_native_fallback = any(
                        s.index_url is None for s in sources[idx + 1:]
                    )
                    if has_native_fallback:
                        sys.stderr.write(
                            f"[TuyaOpen] uv export failed (exit {exp_rc}); "
                            f"falling back to native PyPI sync...\n"
                        )
                        sys.stderr.flush()
                        continue
                    sys.stderr.write(
                        f"[TuyaOpen] uv export failed (exit {exp_rc}): {exp_out}\n"
                    )
                    sys.stderr.flush()
                    return exp_rc

            cmd = _build_attempt_command(
                uv_exe=uv_exe,
                source=source,
                venv_python=venv_python,
                req_file=exported_req,
                wheelhouse=wheelhouse,
                reinstall_package=reinstall_package,
            )
            if is_verbose:
                sys.stderr.write(f"[TuyaOpen] Running: {' '.join(cmd)}\n")
                sys.stderr.flush()

            rc, diag = _run_uv_command(
                cmd,
                cwd=project_root,
                env=run_env,
                ide_mode=is_ide,
                total_pkgs=total_pkgs,
                verbose=is_verbose,
            )
            last_rc = rc
            last_diag = diag
            if rc == 0:
                return 0

            has_next = idx + 1 < len(sources)
            if has_next and is_recoverable_sync_error(diag):
                sys.stderr.write(
                    f"[TuyaOpen] Dependency sync from {source.label} failed (exit {rc}); "
                    f"falling back to {sources[idx + 1].label}...\n"
                )
                sys.stderr.flush()
                continue

            # Non-recoverable error or no more fallbacks.
            if is_ide and not is_verbose and diag.strip():
                sys.stderr.write(diag)
                sys.stderr.flush()
            return rc

        if is_ide and not is_verbose and last_diag.strip():
            sys.stderr.write(last_diag)
            sys.stderr.flush()
        return last_rc
    finally:
        if exported_req and os.path.exists(exported_req):
            try:
                os.remove(exported_req)
            except OSError:
                pass


def main(argv=None) -> int:
    parser = argparse.ArgumentParser(
        description="Sync TuyaOpen Python dependencies with real mirror failover."
    )
    parser.add_argument("--uv", required=True, help="Path to uv executable.")
    parser.add_argument("--project-root", required=True, help="Path to SDK root.")
    parser.add_argument("--venv-python", required=True, help="Path to .venv python executable.")
    parser.add_argument("--reinstall-package", default=None, help="Reinstall a single package.")
    args = parser.parse_args(argv)

    return sync_dependencies(
        uv_exe=args.uv,
        project_root=args.project_root,
        venv_python=args.venv_python,
        reinstall_package=args.reinstall_package,
    )


if __name__ == "__main__":
    sys.exit(main())
