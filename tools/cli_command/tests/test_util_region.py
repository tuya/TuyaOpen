#!/usr/bin/env python3
# coding=utf-8
#
# Unit tests for tools/cli_command/util_region.py.

import io
import json
import os
import tempfile
import time
import unittest
from contextlib import redirect_stdout
from unittest.mock import patch

from tools.cli_command import util_region


class TestRegionEnvOverrides(unittest.TestCase):
    def setUp(self):
        util_region.reset_region_cache()

    def test_open_country_code_takes_priority_over_cn_download(self):
        with patch.dict(
            os.environ,
            {"OPEN_COUNTRY_CODE": "Other", "TUYAOPEN_CN_DOWNLOAD": "1"},
            clear=True,
        ):
            res = util_region.detect_region(allow_network=False)
            self.assertEqual(res.region, "Other")
            self.assertEqual(res.source, "env")

    def test_open_country_code_china_aliases(self):
        for val in ("China", "china", "CN", "cn", "PRC"):
            with patch.dict(os.environ, {"OPEN_COUNTRY_CODE": val}, clear=True):
                res = util_region.detect_region(allow_network=False)
                self.assertEqual(res.region, "China", msg=f"failed for {val}")

    def test_tuyaopen_cn_download_override(self):
        with patch.dict(os.environ, {"TUYAOPEN_CN_DOWNLOAD": "1"}, clear=True):
            self.assertEqual(util_region.detect_region(allow_network=False).region, "China")
        with patch.dict(os.environ, {"TUYAOPEN_CN_DOWNLOAD": "0"}, clear=True):
            self.assertEqual(util_region.detect_region(allow_network=False).region, "Other")


class TestRegionProbeDecision(unittest.TestCase):
    def test_only_gitee_reachable_selects_china(self):
        # Covers CN Docker/WSL containers stuck on UTC timezone.
        res = util_region.decide_region_from_probe(None, 65.0, tz_hint="Other")
        self.assertIsNotNone(res)
        self.assertEqual(res.region, "China")

    def test_only_github_reachable_selects_other(self):
        res = util_region.decide_region_from_probe(80.0, None, tz_hint="China")
        self.assertIsNotNone(res)
        self.assertEqual(res.region, "Other")

    def test_fast_github_prefers_upstream_even_in_utc8(self):
        # Covers overseas, Singapore/Taipei, and CN users with a fast proxy.
        res = util_region.decide_region_from_probe(120.0, 50.0, tz_hint="China")
        self.assertIsNotNone(res)
        self.assertEqual(res.region, "Other")

    def test_slow_github_much_slower_than_gitee_selects_china(self):
        res = util_region.decide_region_from_probe(950.0, 70.0, tz_hint="Other")
        self.assertIsNotNone(res)
        self.assertEqual(res.region, "China")

    def test_moderate_github_uses_tz_tiebreaker_when_gitee_faster(self):
        res_cn = util_region.decide_region_from_probe(500.0, 400.0, tz_hint="China")
        self.assertEqual(res_cn.region, "China")
        res_os = util_region.decide_region_from_probe(500.0, 400.0, tz_hint="Other")
        self.assertEqual(res_os.region, "Other")

    def test_both_unreachable_returns_none_for_timezone_fallback(self):
        self.assertIsNone(util_region.decide_region_from_probe(None, None, tz_hint="China"))

    def test_probe_single_url_handles_ok_redirect_proxy_errors_and_network_failure(self):
        import urllib.error

        class _DummyResp:
            def __init__(self, status=200):
                self.status = status

            def __enter__(self):
                return self

            def __exit__(self, *args):
                return False

        class _DummyOpener:
            def __init__(self, *, ret=None, err=None):
                self._ret = ret
                self._err = err

            def open(self, req, timeout=None):
                if self._err is not None:
                    raise self._err
                return self._ret

        with patch.object(util_region, "_build_probe_opener", return_value=_DummyOpener(ret=_DummyResp(200))):
            ms = util_region._probe_single_url("https://github.com", timeout=0.5)
            self.assertIsNotNone(ms)
            self.assertGreaterEqual(ms, 0.0)

        # 301/302 (non-redirected) and 403 prove target reachability.
        for ok_code in (301, 302, 403):
            http_err = urllib.error.HTTPError("https://github.com", ok_code, "OK-ish", {}, None)
            with patch.object(util_region, "_build_probe_opener", return_value=_DummyOpener(err=http_err)):
                self.assertIsNotNone(
                    util_region._probe_single_url("https://github.com", timeout=0.5),
                    msg=f"status {ok_code} should count as reachable",
                )

        # 407 proxy auth and 5xx (502/503/504) must NOT count as fast reachable.
        for bad_code in (407, 500, 502, 503, 504):
            http_err = urllib.error.HTTPError("https://github.com", bad_code, "Proxy Error", {}, None)
            with patch.object(util_region, "_build_probe_opener", return_value=_DummyOpener(err=http_err)):
                self.assertIsNone(
                    util_region._probe_single_url("https://github.com", timeout=0.5),
                    msg=f"status {bad_code} must be rejected as unreachable",
                )

        with patch.object(
            util_region,
            "_build_probe_opener",
            return_value=_DummyOpener(err=urllib.error.URLError("dns fail")),
        ):
            self.assertIsNone(util_region._probe_single_url("https://github.com", timeout=0.5))

    def test_probe_opener_reflects_proxy_env_changes(self):
        import urllib.request

        with patch.dict(os.environ, {}, clear=True):
            op1 = util_region._build_probe_opener()
            ph1 = [h for h in op1.handlers if isinstance(h, urllib.request.ProxyHandler)]
            self.assertEqual(ph1, [])

        with patch.dict(os.environ, {"HTTPS_PROXY": "http://127.0.0.1:7890"}, clear=True):
            op2 = util_region._build_probe_opener()
            ph2 = [h for h in op2.handlers if isinstance(h, urllib.request.ProxyHandler)]
            self.assertEqual(len(ph2), 1)
            self.assertEqual(ph2[0].proxies.get("https"), "http://127.0.0.1:7890")

    def test_probe_endpoints_runs_concurrently(self):
        def fake_single(url, timeout=1.5):
            time.sleep(0.12)
            return 45.0 if "gitee" in url else None

        start = time.monotonic()
        with patch.object(util_region, "_probe_single_url", side_effect=fake_single):
            gh, gt = util_region.probe_endpoints(timeout=0.5)
        elapsed = time.monotonic() - start
        self.assertIsNone(gh)
        self.assertEqual(gt, 45.0)
        # Sequential execution would take >=0.24s; parallel must finish well under 0.22s.
        self.assertLess(elapsed, 0.22)


class TestRegionTimezoneFallback(unittest.TestCase):
    def test_non_cn_utc8_timezones_excluded(self):
        for tz in ("Asia/Singapore", "Asia/Taipei", "Australia/Perth", "Singapore Standard Time"):
            res = util_region.detect_region_by_timezone(tz_name=tz, offset_minutes=480)
            self.assertEqual(res.region, "Other", msg=f"should exclude {tz}")

    def test_cn_timezone_names_detected(self):
        for tz in ("Asia/Shanghai", "Asia/Chongqing", "China Standard Time"):
            res = util_region.detect_region_by_timezone(tz_name=tz, offset_minutes=480)
            self.assertEqual(res.region, "China", msg=f"should match {tz}")

    def test_unnamed_timezone_uses_utc8_tolerance(self):
        self.assertEqual(
            util_region.detect_region_by_timezone(tz_name="", offset_minutes=480).region,
            "China",
        )
        self.assertEqual(
            util_region.detect_region_by_timezone(tz_name="", offset_minutes=450).region,
            "China",
        )
        self.assertEqual(
            util_region.detect_region_by_timezone(tz_name="", offset_minutes=510).region,
            "China",
        )
        self.assertEqual(
            util_region.detect_region_by_timezone(tz_name="", offset_minutes=0).region,
            "Other",
        )


class TestRegionCacheAndProxyInvalidation(unittest.TestCase):
    def setUp(self):
        util_region.reset_region_cache()

    def test_disk_cache_reused_until_proxy_changes(self):
        with tempfile.TemporaryDirectory() as tmp:
            with patch.dict(os.environ, {}, clear=True), \
                    patch.object(util_region, "probe_endpoints", return_value=(None, 55.0)) as probe:
                r1 = util_region.detect_region(cache_dir=tmp, allow_network=True)
                self.assertEqual(r1.region, "China")
                self.assertEqual(r1.source, "probe")
                self.assertEqual(probe.call_count, 1)

                # Fresh process simulation: clear memory cache, disk cache should hit.
                util_region.reset_region_cache()
                r2 = util_region.detect_region(cache_dir=tmp, allow_network=True)
                self.assertEqual(r2.region, "China")
                self.assertEqual(r2.source, "cache")
                self.assertEqual(probe.call_count, 1)

            # Turning on a proxy invalidates cache and triggers a fresh probe.
            with patch.dict(os.environ, {"HTTPS_PROXY": "http://127.0.0.1:7890"}, clear=True), \
                    patch.object(util_region, "probe_endpoints", return_value=(90.0, 85.0)) as probe2:
                r3 = util_region.detect_region(cache_dir=tmp, allow_network=True)
                self.assertEqual(r3.region, "Other")
                self.assertEqual(r3.source, "probe")
                self.assertEqual(probe2.call_count, 1)

    def test_expired_disk_cache_reprobes(self):
        with tempfile.TemporaryDirectory() as tmp:
            cache_file = os.path.join(tmp, util_region.CACHE_FILENAME)
            with open(cache_file, "w", encoding="utf-8") as f:
                json.dump({
                    "region": "China",
                    "source": "probe",
                    "proxy_fingerprint": util_region.compute_proxy_fingerprint({}),
                    "timestamp": time.time() - util_region.CACHE_TTL_PROBE_SEC - 10,
                }, f)

            with patch.dict(os.environ, {}, clear=True), \
                    patch.object(util_region, "probe_endpoints", return_value=(80.0, 120.0)) as probe:
                res = util_region.detect_region(cache_dir=tmp, allow_network=True)
                self.assertEqual(res.region, "Other")
                self.assertEqual(probe.call_count, 1)

    def test_no_network_does_not_write_disk_cache(self):
        with tempfile.TemporaryDirectory() as tmp:
            with patch.dict(os.environ, {}, clear=True):
                res = util_region.detect_region(cache_dir=tmp, allow_network=False)
                self.assertEqual(res.source, "timezone")
                self.assertFalse(os.path.exists(os.path.join(tmp, util_region.CACHE_FILENAME)))

    def test_cli_json_output(self):
        buf = io.StringIO()
        with patch.dict(os.environ, {"OPEN_COUNTRY_CODE": "China"}, clear=True), \
                redirect_stdout(buf):
            rc = util_region.main(["--no-network", "--json"])
        self.assertEqual(rc, 0)
        parsed = json.loads(buf.getvalue())
        self.assertEqual(parsed["region"], "China")
        self.assertEqual(parsed["source"], "env")

    def test_corrupted_disk_cache_does_not_crash(self):
        with tempfile.TemporaryDirectory() as tmp:
            cache_file = os.path.join(tmp, util_region.CACHE_FILENAME)
            for payload in (
                '{"region": 123, "timestamp": 9999999999, "proxy_fingerprint": "' + util_region.compute_proxy_fingerprint({}) + '"}',
                '{"region": "China", "timestamp": true, "proxy_fingerprint": "' + util_region.compute_proxy_fingerprint({}) + '"}',
                '{not valid json',
            ):
                util_region.reset_region_cache()
                with open(cache_file, "w", encoding="utf-8") as f:
                    f.write(payload)
                with patch.dict(os.environ, {}, clear=True), \
                        patch.object(util_region, "probe_endpoints", return_value=(90.0, 80.0)):
                    res = util_region.detect_region(cache_dir=tmp, allow_network=True)
                    self.assertEqual(res.region, "Other")

    def test_force_refresh_and_write_cache_cli(self):
        with tempfile.TemporaryDirectory() as tmp:
            buf = io.StringIO()
            with patch.dict(os.environ, {}, clear=True), redirect_stdout(buf):
                rc = util_region.main(["--cache-dir", tmp, "--write-cache", "China"])
            self.assertEqual(rc, 0)
            self.assertEqual(buf.getvalue().strip(), "China")

            # Warm no-network call hits persisted bare-metal cache immediately.
            util_region.reset_region_cache()
            with patch.dict(os.environ, {}, clear=True):
                cached = util_region.detect_region(cache_dir=tmp, allow_network=False)
                self.assertEqual(cached.region, "China")
                self.assertEqual(cached.source, "cache")

            # force_refresh bypasses cache and re-probes.
            with patch.dict(os.environ, {}, clear=True), \
                    patch.object(util_region, "probe_endpoints", return_value=(75.0, 200.0)) as probe:
                refreshed = util_region.detect_region(cache_dir=tmp, allow_network=True, force_refresh=True)
                self.assertEqual(refreshed.region, "Other")
                self.assertEqual(refreshed.source, "probe")
                self.assertEqual(probe.call_count, 1)

    def test_legacy_get_conutry_script_delegates_to_util_region(self):
        import subprocess
        import sys
        script = os.path.join(
            os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__)))),
            "get_conutry.py",
        )
        env_cn = dict(os.environ, OPEN_COUNTRY_CODE="China")
        out_cn = subprocess.check_output([sys.executable, script], env=env_cn, text=True).strip()
        self.assertEqual(out_cn, "1")

        env_os = dict(os.environ, OPEN_COUNTRY_CODE="Other")
        out_os = subprocess.check_output([sys.executable, script], env=env_os, text=True).strip()
        self.assertEqual(out_os, "2")

    def test_auto_exported_country_code_does_not_bypass_cache_or_reprobe(self):
        with tempfile.TemporaryDirectory() as tmp:
            # Simulate export.sh warm start exporting OPEN_COUNTRY_CODE + _TUYA_EXPORTED_COUNTRY_CODE.
            env = {
                "OPEN_COUNTRY_CODE": "China",
                "_TUYA_EXPORTED_COUNTRY_CODE": "China",
                "HTTPS_PROXY": "http://127.0.0.1:7890",
            }
            with patch.dict(os.environ, env, clear=True), \
                    patch.object(util_region, "probe_endpoints", return_value=(80.0, 200.0)) as probe:
                res = util_region.detect_region(cache_dir=tmp, allow_network=True)
                self.assertEqual(res.region, "Other")
                self.assertEqual(res.source, "probe")
                self.assertEqual(probe.call_count, 1)

            # User explicitly overrides OPEN_COUNTRY_CODE to a different value -> Layer 1 wins.
            env_user = {
                "OPEN_COUNTRY_CODE": "Other",
                "_TUYA_EXPORTED_COUNTRY_CODE": "China",
            }
            with patch.dict(os.environ, env_user, clear=True), \
                    patch.object(util_region, "probe_endpoints") as probe_unused:
                res2 = util_region.detect_region(cache_dir=tmp, allow_network=True)
                self.assertEqual(res2.region, "Other")
                self.assertEqual(res2.source, "env")
                probe_unused.assert_not_called()

    def test_resolve_cache_file_honors_custom_env_sdk_root(self):
        with tempfile.TemporaryDirectory() as tmp:
            with patch.dict(os.environ, {}, clear=True):
                path = util_region._resolve_cache_file(None, env={"OPEN_SDK_ROOT": tmp})
                self.assertEqual(path, os.path.join(tmp, ".cache", util_region.CACHE_FILENAME))


if __name__ == "__main__":
    unittest.main()
