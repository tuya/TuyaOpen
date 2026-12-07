#!/usr/bin/env python3
# coding=utf-8
#
# Unit tests for tools/cli_command/util_uv_sync.py.

import io
import os
import tempfile
import unittest
from contextlib import redirect_stderr
from unittest.mock import patch

from tools.cli_command import util_uv_sync


class TestUvSyncSourceSelection(unittest.TestCase):
    def test_respects_user_custom_uv_default_index_and_uv_index(self):
        sources = util_uv_sync.build_sync_sources(
            {"UV_DEFAULT_INDEX": "https://pypi.corp.local/simple", "OPEN_COUNTRY_CODE": "China"},
            allow_network_detect=False,
        )
        self.assertEqual(len(sources), 1)
        self.assertEqual(sources[0].index_url, "https://pypi.corp.local/simple")

        sources_idx = util_uv_sync.build_sync_sources(
            {"UV_INDEX": "corp=https://pypi.internal.local/simple", "OPEN_COUNTRY_CODE": "China"},
            allow_network_detect=False,
        )
        self.assertEqual(len(sources_idx), 1)
        self.assertEqual(sources_idx[0].index_url, "https://pypi.internal.local/simple")
        self.assertTrue(sources_idx[0].preserve_extra_indexes)

    def test_custom_index_preserves_extra_index_vars_while_builtin_mirror_clears_them(self):
        base = {
            "UV_DEFAULT_INDEX": "https://pypi.corp.local/simple",
            "UV_INDEX_URL": "https://legacy.corp.local/simple",
            "UV_EXTRA_INDEX_URL": "https://extra.corp.local/simple",
            "UV_INDEX": "extra2=https://extra2.corp.local/simple",
        }
        custom_env = util_uv_sync._build_uv_env(
            base, clear_index_vars=True, preserve_extra_indexes=True
        )
        self.assertNotIn("UV_DEFAULT_INDEX", custom_env)
        self.assertNotIn("UV_INDEX_URL", custom_env)
        self.assertEqual(custom_env.get("UV_EXTRA_INDEX_URL"), "https://extra.corp.local/simple")
        self.assertEqual(custom_env.get("UV_INDEX"), "extra2=https://extra2.corp.local/simple")

        mirror_env = util_uv_sync._build_uv_env(
            base, clear_index_vars=True, preserve_extra_indexes=False
        )
        for k in ("UV_DEFAULT_INDEX", "UV_INDEX_URL", "UV_INDEX"):
            self.assertNotIn(k, mirror_env)
        # User-supplied UV_EXTRA_INDEX_URL is always preserved even on built-in mirrors.
        self.assertEqual(mirror_env.get("UV_EXTRA_INDEX_URL"), "https://extra.corp.local/simple")

    def test_custom_env_isolated_from_process_os_environ(self):
        with patch.dict(os.environ, {"OPEN_COUNTRY_CODE": "China"}, clear=True):
            # Passing explicit env with Other must not leak process os.environ China.
            sources = util_uv_sync.build_sync_sources(
                {"OPEN_COUNTRY_CODE": "Other"},
                allow_network_detect=False,
            )
            self.assertIsNone(sources[0].index_url)

    def test_explicit_pypi_mirror_override(self):
        s_on = util_uv_sync.build_sync_sources({"TUYAOPEN_PYPI_MIRROR": "1"}, allow_network_detect=False)
        self.assertEqual([s.index_url for s in s_on], [
            util_uv_sync.ALIYUN_PYPI_INDEX,
            util_uv_sync.TSINGHUA_PYPI_INDEX,
            None,
        ])

        s_off = util_uv_sync.build_sync_sources({"TUYAOPEN_PYPI_MIRROR": "0"}, allow_network_detect=False)
        self.assertEqual([s.index_url for s in s_off], [None])

    def test_region_based_bidirectional_failover_order(self):
        s_cn = util_uv_sync.build_sync_sources({"OPEN_COUNTRY_CODE": "China"}, allow_network_detect=False)
        self.assertEqual(s_cn[0].index_url, util_uv_sync.ALIYUN_PYPI_INDEX)
        self.assertEqual(s_cn[1].index_url, util_uv_sync.TSINGHUA_PYPI_INDEX)
        self.assertIsNone(s_cn[2].index_url)

        s_os = util_uv_sync.build_sync_sources({"OPEN_COUNTRY_CODE": "Other"}, allow_network_detect=False)
        self.assertIsNone(s_os[0].index_url)
        self.assertEqual(s_os[1].index_url, util_uv_sync.ALIYUN_PYPI_INDEX)


class TestUvSyncRealMirrorExecution(unittest.TestCase):
    def test_mirror_uses_uv_export_and_pip_sync_with_hashes_then_falls_back(self):
        with tempfile.TemporaryDirectory() as tmp:
            with open(os.path.join(tmp, "uv.lock"), "w", encoding="utf-8") as f:
                f.write("[[package]]\nname = 'a'\n[[package]]\nname = 'b'\n")

            exported_files = []
            run_cmds = []

            def fake_export(uv_exe, project_root, out_path, env):
                exported_files.append(out_path)
                with open(out_path, "w", encoding="utf-8") as fh:
                    fh.write("a==1.0 --hash=sha256:abc\n")
                return 0, ""

            def fake_run(cmd, *, cwd, env, ide_mode, total_pkgs, verbose):
                run_cmds.append((list(cmd), env))
                # Aliyun fails with 404/network -> Tsinghua succeeds
                if len(run_cmds) == 1:
                    return 1, "Failed to download: 404 Not Found"
                return 0, "+ a==1.0\n+ b==2.0\n"

            buf = io.StringIO()
            with patch.object(util_uv_sync, "_export_locked_requirements", side_effect=fake_export), \
                    patch.object(util_uv_sync, "_run_uv_command", side_effect=fake_run), \
                    redirect_stderr(buf):
                rc = util_uv_sync.sync_dependencies(
                    uv_exe="/fake/uv",
                    project_root=tmp,
                    venv_python="/fake/.venv/bin/python",
                    env={"OPEN_COUNTRY_CODE": "China"},
                )

            self.assertEqual(rc, 0)
            self.assertEqual(len(exported_files), 1)
            # Temp requirements file must be cleaned up.
            self.assertFalse(os.path.exists(exported_files[0]))
            self.assertEqual(len(run_cmds), 2)
            # First attempt: pip sync with --require-hashes against Aliyun.
            self.assertEqual(run_cmds[0][0][:3], ["/fake/uv", "pip", "sync"])
            self.assertIn("--require-hashes", run_cmds[0][0])
            self.assertIn(util_uv_sync.ALIYUN_PYPI_INDEX, run_cmds[0][0])
            self.assertEqual(run_cmds[0][1].get("UV_HTTP_RETRIES"), util_uv_sync.DEFAULT_HTTP_RETRIES)
            self.assertEqual(run_cmds[0][1].get("UV_LINK_MODE"), "copy")
            # Second attempt: Tsinghua mirror.
            self.assertIn(util_uv_sync.TSINGHUA_PYPI_INDEX, run_cmds[1][0])

    def test_hash_mismatch_triggers_fallback_all_the_way_to_native_pypi(self):
        with tempfile.TemporaryDirectory() as tmp:
            run_cmds = []

            def fake_export(uv_exe, project_root, out_path, env):
                with open(out_path, "w", encoding="utf-8") as fh:
                    fh.write("a==1.0 --hash=sha256:abc\n")
                return 0, ""

            def fake_run(cmd, *, cwd, env, ide_mode, total_pkgs, verbose):
                run_cmds.append(list(cmd))
                if len(run_cmds) == 1:
                    return 1, "error: Hash mismatch for wheel a-1.0.whl"
                if len(run_cmds) == 2:
                    return 1, "error: timed out fetching from tuna"
                return 0, ""

            buf = io.StringIO()
            with patch.object(util_uv_sync, "_export_locked_requirements", side_effect=fake_export), \
                    patch.object(util_uv_sync, "_run_uv_command", side_effect=fake_run), \
                    redirect_stderr(buf):
                rc = util_uv_sync.sync_dependencies(
                    uv_exe="/fake/uv",
                    project_root=tmp,
                    venv_python="/fake/.venv/bin/python",
                    env={"OPEN_COUNTRY_CODE": "China"},
                )

            self.assertEqual(rc, 0)
            self.assertEqual(len(run_cmds), 3)
            self.assertEqual(run_cmds[2], ["/fake/uv", "sync", "--frozen"])

    def test_uv_export_failure_falls_back_to_native_pypi_sync(self):
        with tempfile.TemporaryDirectory() as tmp:
            run_cmds = []

            def fake_run(cmd, *, cwd, env, ide_mode, total_pkgs, verbose):
                run_cmds.append(list(cmd))
                return 0, ""

            buf = io.StringIO()
            with patch.object(util_uv_sync, "_export_locked_requirements", return_value=(1, "export broke")), \
                    patch.object(util_uv_sync, "_run_uv_command", side_effect=fake_run), \
                    redirect_stderr(buf):
                rc = util_uv_sync.sync_dependencies(
                    uv_exe="/fake/uv",
                    project_root=tmp,
                    venv_python="/fake/.venv/bin/python",
                    env={"OPEN_COUNTRY_CODE": "China"},
                )

            self.assertEqual(rc, 0)
            self.assertEqual(run_cmds, [["/fake/uv", "sync", "--frozen"]])

    def test_overseas_failure_falls_back_to_aliyun_with_lazy_export_and_wheelhouse(self):
        with tempfile.TemporaryDirectory() as tmp:
            wheels_dir = os.path.join(tmp, ".tools", "wheels")
            os.makedirs(wheels_dir, exist_ok=True)
            run_cmds = []

            def fake_export(uv_exe, project_root, out_path, env):
                with open(out_path, "w", encoding="utf-8") as fh:
                    fh.write("a==1.0 --hash=sha256:abc\n")
                return 0, ""

            def fake_run(cmd, *, cwd, env, ide_mode, total_pkgs, verbose):
                run_cmds.append(list(cmd))
                if len(run_cmds) == 1:
                    return 1, "error: connection reset by peer"
                return 0, ""

            buf = io.StringIO()
            with patch.object(util_uv_sync, "_export_locked_requirements", side_effect=fake_export) as mock_exp, \
                    patch.object(util_uv_sync, "_run_uv_command", side_effect=fake_run), \
                    redirect_stderr(buf):
                rc = util_uv_sync.sync_dependencies(
                    uv_exe="/fake/uv",
                    project_root=tmp,
                    venv_python="/fake/.venv/bin/python",
                    env={"OPEN_COUNTRY_CODE": "Other"},
                )

            self.assertEqual(rc, 0)
            self.assertEqual(mock_exp.call_count, 1)
            self.assertEqual(run_cmds[0], ["/fake/uv", "sync", "--frozen", "--find-links", wheels_dir])
            self.assertIn("--default-index", run_cmds[1])
            self.assertIn(util_uv_sync.ALIYUN_PYPI_INDEX, run_cmds[1])
            self.assertIn("--find-links", run_cmds[1])

    def test_reinstall_package_skips_offline_fast_path_and_passes_flag(self):
        with tempfile.TemporaryDirectory() as tmp:
            fake_py = os.path.join(tmp, "python")
            with open(fake_py, "w", encoding="utf-8") as f:
                f.write("")

            run_cmds = []

            def fake_export(uv_exe, project_root, out_path, env):
                with open(out_path, "w", encoding="utf-8") as fh:
                    fh.write("cmake==4.0.2 --hash=sha256:abc\n")
                return 0, ""

            def fake_run(cmd, *, cwd, env, ide_mode, total_pkgs, verbose):
                run_cmds.append(list(cmd))
                return 0, ""

            buf = io.StringIO()
            with patch.object(util_uv_sync.subprocess, "run") as sub_run, \
                    patch.object(util_uv_sync, "_export_locked_requirements", side_effect=fake_export), \
                    patch.object(util_uv_sync, "_run_uv_command", side_effect=fake_run), \
                    redirect_stderr(buf):
                rc = util_uv_sync.sync_dependencies(
                    uv_exe="/fake/uv",
                    project_root=tmp,
                    venv_python=fake_py,
                    reinstall_package="cmake",
                    env={"OPEN_COUNTRY_CODE": "China"},
                )

            self.assertEqual(rc, 0)
            sub_run.assert_not_called()
            self.assertIn("--reinstall-package", run_cmds[0])
            self.assertIn("cmake", run_cmds[0])

    def test_run_uv_command_streams_real_subprocess_in_ide_mode(self):
        import sys
        script = (
            "import sys; "
            "print('Downloading click', flush=True); "
            "print('+ click==8.1.8', flush=True); "
            "print('Installed 2 packages in 10ms', flush=True)"
        )
        buf = io.StringIO()
        with redirect_stderr(buf):
            rc, diag = util_uv_sync._run_uv_command(
                [sys.executable, "-c", script],
                cwd=os.getcwd(),
                env=dict(os.environ),
                ide_mode=True,
                total_pkgs=2,
                verbose=False,
            )
        self.assertEqual(rc, 0)
        self.assertIn("+ click==8.1.8", diag)
        out = buf.getvalue()
        self.assertIn("[TuyaOpen] Syncing dependencies [", out)
        self.assertIn("2/2 (100%)", out)

    def test_overseas_uses_native_uv_sync_frozen_first(self):
        with tempfile.TemporaryDirectory() as tmp:
            run_cmds = []

            def fake_run(cmd, *, cwd, env, ide_mode, total_pkgs, verbose):
                run_cmds.append(list(cmd))
                return 0, ""

            buf = io.StringIO()
            with patch.object(util_uv_sync, "_run_uv_command", side_effect=fake_run), \
                    redirect_stderr(buf):
                rc = util_uv_sync.sync_dependencies(
                    uv_exe="/fake/uv",
                    project_root=tmp,
                    venv_python="/fake/.venv/bin/python",
                    env={"OPEN_COUNTRY_CODE": "Other"},
                )

            self.assertEqual(rc, 0)
            self.assertEqual(run_cmds, [["/fake/uv", "sync", "--frozen"]])

    def test_non_recoverable_error_stops_immediately(self):
        with tempfile.TemporaryDirectory() as tmp:
            run_cmds = []

            def fake_export(uv_exe, project_root, out_path, env):
                with open(out_path, "w", encoding="utf-8") as fh:
                    fh.write("a==1.0 --hash=sha256:abc\n")
                return 0, ""

            def fake_run(cmd, *, cwd, env, ide_mode, total_pkgs, verbose):
                run_cmds.append(list(cmd))
                return 2, "error: Permission denied (os error 13)"

            buf = io.StringIO()
            with patch.object(util_uv_sync, "_export_locked_requirements", side_effect=fake_export), \
                    patch.object(util_uv_sync, "_run_uv_command", side_effect=fake_run), \
                    redirect_stderr(buf):
                rc = util_uv_sync.sync_dependencies(
                    uv_exe="/fake/uv",
                    project_root=tmp,
                    venv_python="/fake/.venv/bin/python",
                    env={"OPEN_COUNTRY_CODE": "China"},
                )

            self.assertEqual(rc, 2)
            self.assertEqual(len(run_cmds), 1)

    def test_ide_progress_tracker_emits_protocol_lines(self):
        buf = io.StringIO()
        with redirect_stderr(buf):
            tracker = util_uv_sync._IdeProgressTracker(total=2, bar_width=10)
            tracker.feed("+ click==8.1.8\n")
            tracker.finish()
        out = buf.getvalue()
        self.assertIn("[TuyaOpen] Syncing dependencies [#####-----] 1/2 (50%) - click==8.1.8", out)
        self.assertIn("[TuyaOpen] Syncing dependencies [##########] 2/2 (100%) - done", out)

    def test_only_extra_index_url_preserved_across_full_sync_failover(self):
        """Regression test (P2): when only UV_EXTRA_INDEX_URL is set, CN mirror attempts
        and native PyPI fallback must all retain UV_EXTRA_INDEX_URL."""
        with tempfile.TemporaryDirectory() as tmp:
            seen_attempts = []

            def fake_export(uv_exe, project_root, out_path, env):
                with open(out_path, "w", encoding="utf-8") as fh:
                    fh.write("a==1.0 --hash=sha256:abc\n")
                return 0, ""

            def fake_run(cmd, *, cwd, env, ide_mode, total_pkgs, verbose):
                seen_attempts.append((list(cmd), dict(env)))
                if len(seen_attempts) < 3:
                    return 1, "Failed to download: 503 Service Unavailable"
                return 0, ""

            extra_url = "https://private.corp.local/simple"
            buf = io.StringIO()
            with patch.object(util_uv_sync, "_export_locked_requirements", side_effect=fake_export), \
                    patch.object(util_uv_sync, "_run_uv_command", side_effect=fake_run), \
                    redirect_stderr(buf):
                rc = util_uv_sync.sync_dependencies(
                    uv_exe="/fake/uv",
                    project_root=tmp,
                    venv_python="/fake/.venv/bin/python",
                    env={
                        "OPEN_COUNTRY_CODE": "China",
                        "UV_EXTRA_INDEX_URL": extra_url,
                    },
                )

            self.assertEqual(rc, 0)
            self.assertEqual(len(seen_attempts), 3)
            self.assertIn(util_uv_sync.ALIYUN_PYPI_INDEX, seen_attempts[0][0])
            self.assertIn(util_uv_sync.TSINGHUA_PYPI_INDEX, seen_attempts[1][0])
            self.assertEqual(seen_attempts[2][0], ["/fake/uv", "sync", "--frozen"])
            for idx, (_, attempt_env) in enumerate(seen_attempts):
                self.assertEqual(
                    attempt_env.get("UV_EXTRA_INDEX_URL"),
                    extra_url,
                    msg=f"attempt {idx} dropped UV_EXTRA_INDEX_URL",
                )

    def test_offline_fast_path_skips_network_when_cache_satisfies_lock(self):
        with tempfile.TemporaryDirectory() as tmp:
            fake_py = os.path.join(tmp, "python")
            with open(fake_py, "w", encoding="utf-8") as f:
                f.write("")

            fake_proc = unittest.mock.MagicMock(returncode=0, stdout="Audited 28 packages\n")
            with patch.object(util_uv_sync.subprocess, "run", return_value=fake_proc) as sub_run, \
                    patch.object(util_uv_sync, "build_sync_sources") as build_sources, \
                    patch.object(util_uv_sync.util_region, "detect_region") as detect_reg, \
                    patch.object(util_uv_sync, "_run_uv_command") as online_run:
                rc = util_uv_sync.sync_dependencies(
                    uv_exe="/fake/uv",
                    project_root=tmp,
                    venv_python=fake_py,
                    env={},
                )

            self.assertEqual(rc, 0)
            sub_run.assert_called_once()
            self.assertIn("--offline", sub_run.call_args[0][0])
            # Offline success must NOT invoke region network probing or source selection.
            build_sources.assert_not_called()
            detect_reg.assert_not_called()
            online_run.assert_not_called()

    def test_cli_prepare_ensure_venv_tool_uses_util_uv_sync(self):
        from tools.cli_command import cli_prepare

        with tempfile.TemporaryDirectory() as tmp:
            os.makedirs(os.path.join(tmp, ".venv"), exist_ok=True)
            with patch.dict(os.environ, {"OPEN_SDK_UV": "/fake/uv", "OPEN_SDK_PYTHON": "/fake/py"}), \
                    patch.object(cli_prepare, "get_global_params", return_value={"open_root": tmp}), \
                    patch.object(cli_prepare, "resolve_venv_tool", side_effect=[None, "/fake/cmake"]), \
                    patch.object(cli_prepare, "_tool_runs_ok", return_value=True), \
                    patch.object(cli_prepare, "export_country_code", return_value="China") as exp_cc, \
                    patch.object(cli_prepare.util_uv_sync, "sync_dependencies", return_value=0) as sync_fn:
                ok, exe = cli_prepare.ensure_venv_tool("cmake", "cmake")

            self.assertTrue(ok)
            self.assertEqual(exe, "/fake/cmake")
            exp_cc.assert_called_once_with()
            sync_fn.assert_called_once_with(
                uv_exe="/fake/uv",
                project_root=tmp,
                venv_python="/fake/py",
                reinstall_package="cmake",
            )


if __name__ == "__main__":
    unittest.main()
