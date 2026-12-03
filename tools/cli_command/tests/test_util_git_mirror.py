#!/usr/bin/env python3
# coding=utf-8
#
# Unit tests for process-scoped Git mirrors and bidirectional failover in
# tools/cli_command/util_git.py.

import os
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

    def test_resolve_effective_git_url_applies_process_mirror(self):
        fake_git = MagicMock()
        fake_git.config.return_value = ""
        url = "https://github.com/tuya/TuyaOpen-T5AI"
        with patch.object(util_git, "Git", return_value=fake_git):
            self.assertEqual(
                util_git.resolve_effective_git_url(url, use_mirror=True),
                "https://gitee.com/tuya-open/TuyaOpen-T5AI",
            )
            self.assertEqual(
                util_git.resolve_effective_git_url(url, use_mirror=False),
                url,
            )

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


class TestGitBidirectionalFailover(unittest.TestCase):
    def test_git_clone_china_falls_back_to_upstream_and_cleans_partial_dir(self):
        with tempfile.TemporaryDirectory() as tmp:
            target = os.path.join(tmp, "T5AI")
            calls = []

            def fake_clone(url, dst, **kwargs):
                calls.append(("GIT_CONFIG_PARAMETERS" in kwargs.get("env", {}), kwargs.get("env", {}).get("GIT_CONFIG_PARAMETERS", "")))
                if len(calls) == 1:
                    os.makedirs(dst, exist_ok=True)
                    with open(os.path.join(dst, "partial"), "w", encoding="utf-8") as f:
                        f.write("x")
                    raise RuntimeError("gitee timeout")
                # Partial directory from failed attempt 1 must be cleaned before attempt 2.
                self.assertFalse(os.path.exists(dst))
                os.makedirs(dst, exist_ok=True)

            with patch.object(util_git, "is_china_region", return_value=True), \
                    patch.object(util_git.Repo, "clone_from", side_effect=fake_clone), \
                    patch.object(util_git, "resolve_effective_git_url", side_effect=lambda u, use_mirror=None: u):
                ok = util_git.git_clone("https://github.com/tuya/TuyaOpen-T5AI", target)

            self.assertTrue(ok)
            self.assertEqual(len(calls), 2)
            self.assertTrue(calls[0][0])
            self.assertIn("TuyaOpen-T5AI", calls[0][1])
            self.assertFalse(calls[1][0])

    def test_git_clone_stops_immediately_on_local_permission_error(self):
        with tempfile.TemporaryDirectory() as tmp:
            target = os.path.join(tmp, "T5AI")
            with patch.object(util_git, "is_china_region", return_value=True), \
                    patch.object(util_git.Repo, "clone_from", side_effect=PermissionError("read-only")) as mock_clone, \
                    patch.object(util_git, "resolve_effective_git_url", side_effect=lambda u, use_mirror=None: u):
                ok = util_git.git_clone("https://github.com/tuya/TuyaOpen-T5AI", target)
            self.assertFalse(ok)
            self.assertEqual(mock_clone.call_count, 1)

    def test_git_clone_handles_relative_target_without_parent_dir(self):
        with tempfile.TemporaryDirectory() as tmp:
            old_cwd = os.getcwd()
            try:
                os.chdir(tmp)
                with patch.object(util_git, "is_china_region", return_value=False), \
                        patch.object(util_git.Repo, "clone_from", return_value=MagicMock()), \
                        patch.object(util_git, "resolve_effective_git_url", side_effect=lambda u, use_mirror=None: u):
                    self.assertTrue(util_git.git_clone("https://github.com/unknown/repo", "bare_dir_name"))
            finally:
                os.chdir(old_cwd)

    def test_real_git_recognizes_build_git_env_parameters(self):
        import subprocess
        env = util_git.build_git_env(use_mirror=True)
        out = subprocess.check_output(
            ["git", "config", "--get-regexp", r"url\..*\.insteadOf"],
            env=env,
            text=True,
        )
        self.assertIn(
            "url.https://gitee.com/tuya-open/TuyaOpen-T5AI.insteadof https://github.com/tuya/TuyaOpen-T5AI",
            out,
        )

    def test_git_clone_overseas_falls_back_to_mirror(self):
        with tempfile.TemporaryDirectory() as tmp:
            target = os.path.join(tmp, "T5AI")
            seen_mirror = []

            def fake_clone(url, dst, **kwargs):
                has_params = "GIT_CONFIG_PARAMETERS" in kwargs.get("env", {})
                seen_mirror.append(has_params)
                if len(seen_mirror) == 1:
                    raise RuntimeError("github reset")
                os.makedirs(dst, exist_ok=True)

            with patch.object(util_git, "is_china_region", return_value=False), \
                    patch.object(util_git.Repo, "clone_from", side_effect=fake_clone), \
                    patch.object(util_git, "resolve_effective_git_url", side_effect=lambda u, use_mirror=None: u):
                ok = util_git.git_clone("https://github.com/tuya/TuyaOpen-T5AI", target)

            self.assertTrue(ok)
            self.assertEqual(seen_mirror, [False, True])

    def test_download_submodules_passes_process_c_args_and_falls_back(self):
        with tempfile.TemporaryDirectory() as tmp:
            with open(os.path.join(tmp, ".gitmodules"), "w", encoding="utf-8") as f:
                f.write("[submodule \"x\"]\n\tpath = x\n\turl = https://github.com/littlefs-project/littlefs.git\n")

            fake_repo = MagicMock()
            fake_repo.bare = False
            fake_repo.submodules = [MagicMock()]

            seen_cmds = []

            def fake_subproc(cmd, cwd=None):
                seen_cmds.append(cmd)
                return 1 if len(seen_cmds) == 1 else 0

            with patch.object(util_git, "Repo", return_value=fake_repo), \
                    patch.object(util_git, "is_china_region", return_value=True), \
                    patch.object(util_git, "do_subprocess", side_effect=fake_subproc):
                ok = util_git.download_submoudules(tmp)

            self.assertTrue(ok)
            self.assertEqual(len(seen_cmds), 2)
            self.assertIn("-c", seen_cmds[0])
            self.assertNotIn("-c", seen_cmds[1])
            self.assertEqual(seen_cmds[1], ["git", "submodule", "update", "--init", "--recursive"])

    def test_git_checkout_falls_back_from_mirror_to_upstream(self):
        with tempfile.TemporaryDirectory() as tmp:
            fake_repo = MagicMock()
            fake_repo.bare = False
            fake_origin = MagicMock()
            fake_origin.urls = iter(["https://github.com/tuya/TuyaOpen-T5AI"])
            fake_repo.remote.return_value = fake_origin

            seen_env_kwargs = []

            def fake_custom_env(**kwargs):
                seen_env_kwargs.append(kwargs)
                cm = MagicMock()
                cm.__enter__.return_value = None
                cm.__exit__.return_value = False
                return cm

            fake_repo.git.custom_environment.side_effect = fake_custom_env
            fake_origin.fetch.side_effect = [RuntimeError("gitee fetch fail"), None]

            with patch.object(util_git, "Repo", return_value=fake_repo), \
                    patch.object(util_git, "is_china_region", return_value=True):
                ok = util_git.git_checkout(tmp, "deadbeef")

            self.assertTrue(ok)
            self.assertEqual(len(seen_env_kwargs), 2)
            self.assertIn("GIT_CONFIG_PARAMETERS", seen_env_kwargs[0])
            self.assertNotIn("GIT_CONFIG_PARAMETERS", seen_env_kwargs[1])
            fake_repo.git.checkout.assert_called_once_with("deadbeef")

    def test_git_checkout_falls_back_when_gitee_lags_missing_commit(self):
        with tempfile.TemporaryDirectory() as tmp:
            fake_repo = MagicMock()
            fake_repo.bare = False
            fake_origin = MagicMock()
            fake_origin.urls = iter(["https://github.com/tuya/TuyaOpen-T5AI"])
            fake_repo.remote.return_value = fake_origin
            # Attempt 1: Gitee fetch succeeds, but commit is not on Gitee yet -> checkout fails.
            # Attempt 2: Falls back to GitHub upstream fetch -> checkout succeeds.
            fake_repo.git.checkout.side_effect = [RuntimeError("pathspec 'deadbeef' did not match"), None]

            with patch.object(util_git, "Repo", return_value=fake_repo), \
                    patch.object(util_git, "is_china_region", return_value=True):
                ok = util_git.git_checkout(tmp, "deadbeef")

            self.assertTrue(ok)
            self.assertEqual(fake_origin.fetch.call_count, 2)
            self.assertEqual(fake_repo.git.checkout.call_count, 2)

    def test_git_pull_falls_back_from_upstream_to_mirror(self):
        with tempfile.TemporaryDirectory() as tmp:
            fake_repo = MagicMock()
            fake_repo.bare = False
            fake_repo.active_branch.name = "master"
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
                ok = util_git.git_pull(tmp)

            self.assertTrue(ok)
            self.assertEqual(len(seen_env_kwargs), 2)
            self.assertNotIn("GIT_CONFIG_PARAMETERS", seen_env_kwargs[0])
            self.assertIn("GIT_CONFIG_PARAMETERS", seen_env_kwargs[1])


if __name__ == "__main__":
    unittest.main()
