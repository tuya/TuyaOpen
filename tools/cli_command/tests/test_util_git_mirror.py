#!/usr/bin/env python3
# coding=utf-8
#
# Unit tests for process-scoped Git mirrors and bidirectional failover in
# tools/cli_command/util_git.py.

import os
import subprocess
import tempfile
import unittest
from unittest.mock import MagicMock, patch

from tools.cli_command import util_git


class TestProcessScopedGitMirror(unittest.TestCase):
    def test_set_repo_mirro_never_calls_global_git_config(self):
        with patch.object(util_git, "Git") as mock_git:
            util_git.set_repo_mirro(unset=False)
            util_git.set_repo_mirro(unset=True)
            mock_git.assert_not_called()

    def test_build_git_mirror_args_and_config_parameters(self):
        args = util_git.build_git_mirror_args(use_mirror=True)
        self.assertEqual(util_git.build_git_mirror_args(use_mirror=False), [])
        self.assertIn(
            "url.https://gitee.com/tuya-open/TuyaOpen-T5AI.insteadOf=https://github.com/tuya/TuyaOpen-T5AI",
            args,
        )
        self.assertIn(
            "url.https://gitee.com/tuya-open/TuyaOpen-JieLi.insteadOf=https://github.com/tuya/TuyaOpen-JieLi",
            args,
        )
        self.assertIn(
            "url.https://gitee.com/tuya-open/TuyaOpen-Core.insteadOf=https://github.com/tuya/TuyaOpen-Core",
            args,
        )
        self.assertIn(
            "url.https://gitee.com/tuya-open/TuyaOpen-GigaDevice.insteadOf=https://github.com/tuya/TuyaOpen-GigaDevice",
            args,
        )
        self.assertIn(
            "url.https://gitee.com/tuya-open/TuyaOpen-SiliconLabs.insteadOf=https://github.com/tuya/TuyaOpen-SiliconLabs",
            args,
        )
        self.assertIn(
            "url.https://gitee.com/tuya-open/TuyaOpen-T9.insteadOf=https://github.com/tuya/TuyaOpen-T9",
            args,
        )
        self.assertIn(
            "url.https://gitee.com/tuya-open/coreHTTP.insteadOf=https://github.com/FreeRTOS/coreHTTP",
            args,
        )
        self.assertIn(
            "url.https://gitee.com/tuya-open/coreMQTT.insteadOf=https://github.com/FreeRTOS/coreMQTT",
            args,
        )
        self.assertIn(
            "url.https://gitee.com/tuya-open/mbedtls.insteadOf=https://github.com/Mbed-TLS/mbedtls",
            args,
        )
        self.assertIn(
            "url.https://gitee.com/tuya-open/llhttp.insteadOf=https://github.com/nodejs/llhttp",
            args,
        )

        params = util_git.build_git_config_parameters(
            use_mirror=True,
            base_env={"GIT_CONFIG_PARAMETERS": "'core.autocrlf=false'"},
        )
        self.assertIsNotNone(params)
        self.assertTrue(params.startswith("'core.autocrlf=false' "))
        self.assertIn(
            "'url.https://gitee.com/tuya-open/TuyaOpen-T5AI.insteadOf=https://github.com/tuya/TuyaOpen-T5AI'",
            params,
        )

    def test_resolve_effective_git_url_applies_process_mirror_and_warns_stale_global(self):
        fake_git = MagicMock()
        fake_git.config.return_value = ""
        url = "https://github.com/tuya/TuyaOpen-T5AI"
        with patch.object(util_git, "Git", return_value=fake_git):
            self.assertEqual(
                util_git.resolve_effective_git_url(url, use_mirror=True),
                "https://gitee.com/tuya-open/TuyaOpen-T5AI",
            )
            self.assertEqual(
                util_git.resolve_effective_git_url(
                    "https://github.com/tuya/TuyaOpen-Core.git", use_mirror=True
                ),
                "https://gitee.com/tuya-open/TuyaOpen-Core.git",
            )
            self.assertEqual(
                util_git.resolve_effective_git_url(
                    "https://github.com/FreeRTOS/coreHTTP", use_mirror=True
                ),
                "https://gitee.com/tuya-open/coreHTTP",
            )
            self.assertEqual(
                util_git.resolve_effective_git_url(
                    "https://github.com/FreeRTOS/coreMQTT", use_mirror=True
                ),
                "https://gitee.com/tuya-open/coreMQTT",
            )
            self.assertEqual(
                util_git.resolve_effective_git_url(
                    "https://github.com/Mbed-TLS/mbedtls", use_mirror=True
                ),
                "https://gitee.com/tuya-open/mbedtls",
            )
            self.assertEqual(
                util_git.resolve_effective_git_url(
                    "https://github.com/nodejs/llhttp.git", use_mirror=True
                ),
                "https://gitee.com/tuya-open/llhttp.git",
            )
            self.assertEqual(
                util_git.resolve_effective_git_url(url, use_mirror=False),
                url,
            )

        # If a stale ~/.gitconfig rule rewrites to Gitee even when use_mirror=False, warn.
        fake_git.config.return_value = (
            "url.https://gitee.com/tuya-open/TuyaOpen-T5AI.insteadOf "
            "https://github.com/tuya/TuyaOpen-T5AI\n"
        )
        mock_logger = MagicMock()
        with patch.object(util_git, "Git", return_value=fake_git), \
                patch.object(util_git, "get_logger", return_value=mock_logger):
            eff = util_git.resolve_effective_git_url(url, use_mirror=False)
            self.assertEqual(eff, "https://gitee.com/tuya-open/TuyaOpen-T5AI")
            mock_logger.warning.assert_called_once()

    def test_attempt_order_skips_unmirrored_repo_fallback(self):
        with patch.object(util_git, "is_china_region", return_value=True):
            self.assertEqual(
                util_git.get_mirror_attempt_order("https://github.com/tuya/TuyaOpen-T5AI"),
                [True, False],
            )
            self.assertEqual(
                util_git.get_mirror_attempt_order("https://github.com/unknown/unmirrored-repo"),
                [False],
            )
        with patch.object(util_git, "is_china_region", return_value=False):
            self.assertEqual(
                util_git.get_mirror_attempt_order("https://github.com/tuya/TuyaOpen-T5AI"),
                [False, True],
            )

    def test_real_git_recognizes_build_git_env_parameters_and_english_locale(self):
        env = util_git.build_git_env(use_mirror=True)
        self.assertEqual(env["LC_MESSAGES"], "C")
        self.assertEqual(env["LANGUAGE"], "C")
        out = subprocess.check_output(
            ["git", "config", "--get-regexp", r"url\..*\.insteadOf"],
            env=env,
            text=True,
        )
        self.assertIn(
            "url.https://gitee.com/tuya-open/TuyaOpen-T5AI.insteadof https://github.com/tuya/TuyaOpen-T5AI",
            out,
        )


class TestGitBidirectionalFailover(unittest.TestCase):
    def test_git_clone_china_falls_back_to_upstream_and_cleans_staging(self):
        with tempfile.TemporaryDirectory() as tmp:
            target = os.path.join(tmp, "T5AI")
            calls = []

            def fake_run(args, *, cwd=None, env=None, stream=False):
                if "clone" in args:
                    dst = args[-1]
                    has_mirror = "GIT_CONFIG_PARAMETERS" in (env or {})
                    calls.append((has_mirror, (env or {}).get("GIT_CONFIG_PARAMETERS", ""), dst))
                    if len(calls) == 1:
                        os.makedirs(dst, exist_ok=True)
                        with open(os.path.join(dst, "partial"), "w", encoding="utf-8") as f:
                            f.write("x")
                        return 128, "fatal: unable to access gitee: timed out"
                    # Staging from attempt 1 must be cleaned before attempt 2.
                    self.assertFalse(os.path.exists(dst))
                    os.makedirs(dst, exist_ok=True)
                    return 0, ""
                return 0, ""

            with patch.object(util_git, "is_china_region", return_value=True), \
                    patch.object(util_git, "_run_git_cmd", side_effect=fake_run), \
                    patch.object(util_git, "resolve_effective_git_url", side_effect=lambda u, use_mirror=None: u):
                ok = util_git.git_clone(
                    "https://github.com/tuya/TuyaOpen-T5AI",
                    target,
                    retries=1,
                    retry_delay=0,
                )

            self.assertTrue(ok)
            self.assertTrue(os.path.isdir(target))
            self.assertFalse(os.path.exists(calls[0][2]))
            self.assertEqual(len(calls), 2)
            self.assertTrue(calls[0][0])
            self.assertIn("TuyaOpen-T5AI", calls[0][1])
            self.assertFalse(calls[1][0])

    def test_git_clone_stops_immediately_on_local_permission_error(self):
        with tempfile.TemporaryDirectory() as tmp:
            target = os.path.join(tmp, "T5AI")
            with patch.object(util_git, "is_china_region", return_value=True), \
                    patch.object(util_git, "_run_git_cmd", return_value=(128, "fatal: Permission denied")) as mock_run, \
                    patch.object(util_git, "resolve_effective_git_url", side_effect=lambda u, use_mirror=None: u):
                ok = util_git.git_clone(
                    "https://github.com/tuya/TuyaOpen-T5AI",
                    target,
                    retries=2,
                    retry_delay=0,
                )
            self.assertFalse(ok)
            self.assertEqual(mock_run.call_count, 1)

    def test_git_clone_overseas_falls_back_to_mirror(self):
        with tempfile.TemporaryDirectory() as tmp:
            target = os.path.join(tmp, "T5AI")
            seen_mirror = []

            def fake_run(args, *, cwd=None, env=None, stream=False):
                if "clone" in args:
                    dst = args[-1]
                    has_params = "GIT_CONFIG_PARAMETERS" in (env or {})
                    seen_mirror.append(has_params)
                    if len(seen_mirror) == 1:
                        return 128, "fatal: Recv failure: Connection was reset"
                    os.makedirs(dst, exist_ok=True)
                    return 0, ""
                return 0, ""

            with patch.object(util_git, "is_china_region", return_value=False), \
                    patch.object(util_git, "_run_git_cmd", side_effect=fake_run), \
                    patch.object(util_git, "resolve_effective_git_url", side_effect=lambda u, use_mirror=None: u):
                ok = util_git.git_clone(
                    "https://github.com/tuya/TuyaOpen-T5AI",
                    target,
                    retries=1,
                    retry_delay=0,
                )

            self.assertTrue(ok)
            self.assertEqual(seen_mirror, [False, True])

    def test_git_clone_handles_relative_target_without_parent_dir(self):
        with tempfile.TemporaryDirectory() as tmp:
            old_cwd = os.getcwd()
            try:
                os.chdir(tmp)

                def fake_run(args, *, cwd=None, env=None, stream=False):
                    if "clone" in args:
                        os.makedirs(args[-1], exist_ok=True)
                    return 0, ""

                with patch.object(util_git, "is_china_region", return_value=False), \
                        patch.object(util_git, "_run_git_cmd", side_effect=fake_run), \
                        patch.object(util_git, "resolve_effective_git_url", side_effect=lambda u, use_mirror=None: u):
                    self.assertTrue(
                        util_git.git_clone("https://github.com/unknown/repo", "bare_dir_name", retries=1, retry_delay=0)
                    )
                    self.assertTrue(os.path.isdir("bare_dir_name"))
            finally:
                os.chdir(old_cwd)

    def test_download_submodules_tries_shallow_across_sources_before_full(self):
        with tempfile.TemporaryDirectory() as tmp:
            with open(os.path.join(tmp, ".gitmodules"), "w", encoding="utf-8") as f:
                f.write("[submodule \"x\"]\n\tpath = x\n\turl = https://github.com/littlefs-project/littlefs.git\n")

            fake_repo = MagicMock()
            fake_repo.bare = False
            fake_repo.git_dir = os.path.join(tmp, ".git")
            fake_repo.submodules = [MagicMock()]

            seen_cmds = []
            seen_envs = []

            def fake_subproc(cmd, cwd=None, env=None):
                seen_cmds.append(cmd)
                seen_envs.append(env or {})
                # 1st: CN shallow fails -> 2nd: GitHub shallow fails -> 3rd: CN full succeeds
                return 0 if len(seen_cmds) == 3 else 1

            with patch.object(util_git, "Repo", return_value=fake_repo), \
                    patch.object(util_git, "is_china_region", return_value=True), \
                    patch.object(util_git, "get_git_version", return_value=(2, 34, 0)), \
                    patch.object(util_git, "_unshallow_or_clean_shallow_submodules") as clean_fn, \
                    patch.object(util_git, "do_subprocess", side_effect=fake_subproc):
                ok = util_git.download_submoudules(tmp)

            self.assertTrue(ok)
            self.assertEqual(len(seen_cmds), 3)
            # Phase 1: CN shallow, then GitHub shallow (cross-source before unshallowing!)
            # Mirrors are injected via GIT_CONFIG_PARAMETERS env rather than cluttering argv.
            self.assertIn("--depth", seen_cmds[0])
            self.assertIn("--jobs", seen_cmds[0])
            self.assertFalse(any("insteadOf" in tok for tok in seen_cmds[0]))
            self.assertIn("gitee.com/tuya-open", seen_envs[0].get("GIT_CONFIG_PARAMETERS", ""))
            self.assertIn("gitee.com/tuya-open/mbedtls", seen_envs[0].get("GIT_CONFIG_PARAMETERS", ""))
            self.assertIn("--depth", seen_cmds[1])
            self.assertNotIn("GIT_CONFIG_PARAMETERS", seen_envs[1])
            # Phase 2: cleanup called before full update
            clean_fn.assert_called_once()
            self.assertNotIn("--depth", seen_cmds[2])
            self.assertIn("gitee.com/tuya-open", seen_envs[2].get("GIT_CONFIG_PARAMETERS", ""))

    def test_git_checkout_mirror_network_failure_does_not_unshallow_on_broken_mirror(self):
        sha = "a" * 40
        with tempfile.TemporaryDirectory() as tmp:
            fake_repo = MagicMock()
            fake_repo.bare = False
            fake_repo.git_dir = os.path.join(tmp, ".git")
            os.makedirs(fake_repo.git_dir, exist_ok=True)
            with open(os.path.join(fake_repo.git_dir, "shallow"), "w", encoding="utf-8") as f:
                f.write("0" * 40 + "\n")
            fake_origin = MagicMock()
            fake_origin.urls = iter(["https://github.com/tuya/TuyaOpen-T5AI"])
            fake_repo.remote.return_value = fake_origin

            fetch_calls = []

            def fake_run(args, *, cwd=None, env=None, stream=False):
                if "fetch" in args:
                    has_mirror = "GIT_CONFIG_PARAMETERS" in (env or {})
                    fetch_calls.append((has_mirror, list(args)))
                    if has_mirror:
                        return 128, "fatal: unable to access gitee: timed out"
                    return 0, ""
                return 0, ""

            with patch.object(util_git, "Repo", return_value=fake_repo), \
                    patch.object(util_git, "is_china_region", return_value=True), \
                    patch.object(util_git, "_commit_exists_locally", return_value=False), \
                    patch.object(util_git, "_run_git_cmd", side_effect=fake_run):
                ok = util_git.git_checkout(tmp, sha, retries=1, retry_delay=0)

            self.assertTrue(ok)
            # Must go directly from CN shallow -> GitHub shallow, with ZERO --unshallow calls!
            self.assertEqual(len(fetch_calls), 2)
            self.assertTrue(fetch_calls[0][0])
            self.assertIn("--depth", fetch_calls[0][1])
            self.assertFalse(fetch_calls[1][0])
            self.assertIn("--depth", fetch_calls[1][1])
            self.assertFalse(any("--unshallow" in args for _, args in fetch_calls))

    def test_git_pull_works_on_detached_head_with_explicit_branch(self):
        with tempfile.TemporaryDirectory() as tmp:
            fake_repo = MagicMock()
            fake_repo.bare = False
            # Accessing active_branch on detached HEAD raises TypeError.
            type(fake_repo).active_branch = property(
                lambda self: (_ for _ in ()).throw(TypeError("HEAD is a detached symbolic reference"))
            )
            fake_repo.head.commit.hexsha = "abcdef1234567"
            fake_remote = MagicMock()
            fake_remote.urls = iter(["https://github.com/tuya/TuyaOpen-T5AI"])
            fake_repo.remote.return_value = fake_remote

            seen_env_kwargs = []

            def fake_custom_env(**kwargs):
                seen_env_kwargs.append(kwargs)
                cm = MagicMock()
                cm.__enter__.return_value = None
                cm.__exit__.return_value = False
                return cm

            fake_repo.git.custom_environment.side_effect = fake_custom_env
            fake_remote.pull.side_effect = [RuntimeError("github pull timeout"), None]

            with patch.object(util_git, "Repo", return_value=fake_repo), \
                    patch.object(util_git, "is_china_region", return_value=False):
                ok = util_git.git_pull(tmp, branch="master")

            self.assertTrue(ok)
            self.assertEqual(len(seen_env_kwargs), 2)
            self.assertEqual(seen_env_kwargs[0].get("LC_MESSAGES"), "C")
            self.assertNotIn("GIT_CONFIG_PARAMETERS", seen_env_kwargs[0])
            self.assertIn("GIT_CONFIG_PARAMETERS", seen_env_kwargs[1])


if __name__ == "__main__":
    unittest.main()
