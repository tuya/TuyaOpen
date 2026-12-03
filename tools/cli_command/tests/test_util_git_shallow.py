#!/usr/bin/env python3
# coding=utf-8
#
# Unit & real-git integration tests for shallow cloning, version capability
# detection, atomic staging directories, tiered fallback, and shallow checkout.

import os
import stat
import subprocess
import tempfile
import unittest
from unittest.mock import MagicMock, patch

from tools.cli_command import util_git


def _git(cwd, *args):
    env = dict(os.environ)
    env.update({
        "GIT_AUTHOR_NAME": "Test",
        "GIT_AUTHOR_EMAIL": "test@example.com",
        "GIT_COMMITTER_NAME": "Test",
        "GIT_COMMITTER_EMAIL": "test@example.com",
    })
    return subprocess.check_output(
        ["git", *args],
        cwd=cwd,
        env=env,
        text=True,
        stderr=subprocess.STDOUT,
    ).strip()


def _create_bare_repo_with_commits(root: str, count: int = 3):
    """Create a real local bare git repo with `count` commits on master."""
    work = os.path.join(root, "work")
    bare = os.path.join(root, "origin.git")
    os.makedirs(work)
    _git(work, "init")
    _git(work, "checkout", "-b", "master")
    commits = []
    for i in range(1, count + 1):
        with open(os.path.join(work, f"file_{i}.txt"), "w", encoding="utf-8") as f:
            f.write(f"commit {i}\n")
        _git(work, "add", ".")
        _git(work, "commit", "-m", f"commit {i}")
        commits.append(_git(work, "rev-parse", "HEAD"))
    _git(root, "clone", "--bare", work, bare)
    # Enable allowReachableSHA1InWant on the local bare server (matches GitHub/Gitee).
    _git(bare, "config", "uploadpack.allowReachableSHA1InWant", "true")
    return f"file://{bare}", bare, commits


class TestGitVersionCapabilities(unittest.TestCase):
    def tearDown(self):
        util_git._reset_git_version_cache()

    def test_version_feature_gates(self):
        with patch.object(util_git, "get_git_version", return_value=(2, 0, 0)):
            self.assertFalse(util_git.git_supports_shallow_sha_fetch())
            self.assertFalse(util_git.git_supports_submodule_jobs())
            self.assertFalse(util_git.git_supports_protocol_v2())

        with patch.object(util_git, "get_git_version", return_value=(2, 9, 0)):
            self.assertTrue(util_git.git_supports_shallow_sha_fetch())
            self.assertTrue(util_git.git_supports_submodule_jobs())
            self.assertFalse(util_git.git_supports_protocol_v2())

        with patch.object(util_git, "get_git_version", return_value=(2, 25, 1)):
            self.assertTrue(util_git.git_supports_shallow_sha_fetch())
            self.assertTrue(util_git.git_supports_submodule_jobs())
            self.assertTrue(util_git.git_supports_protocol_v2())

    def test_old_git_omits_jobs_and_protocol_v2_on_submodules(self):
        with tempfile.TemporaryDirectory() as tmp:
            with open(os.path.join(tmp, ".gitmodules"), "w", encoding="utf-8") as f:
                f.write("[submodule \"x\"]\n\tpath = x\n\turl = https://github.com/unknown/x\n")
            fake_repo = MagicMock()
            fake_repo.bare = False
            fake_repo.submodules = [MagicMock()]
            seen = []

            with patch.object(util_git, "Repo", return_value=fake_repo), \
                    patch.object(util_git, "is_china_region", return_value=False), \
                    patch.object(util_git, "get_git_version", return_value=(2, 4, 0)), \
                    patch.object(util_git, "do_subprocess", side_effect=lambda c, cwd=None: seen.append(c) or 0):
                self.assertTrue(util_git.download_submoudules(tmp))

            self.assertEqual(len(seen), 1)
            self.assertNotIn("--jobs", seen[0])
            self.assertNotIn("protocol.version=2", seen[0])
            self.assertIn("--depth", seen[0])


class TestRealGitShallowCloneAndCheckout(unittest.TestCase):
    def test_exact_non_tip_commit_shallow_clone_and_atomic_staging(self):
        """Real git integration: shallow-clone a historical non-tip commit,
        pre-clean a simulated SIGKILL leftover staging dir with read-only files,
        and verify depth=1 and exact HEAD."""
        with tempfile.TemporaryDirectory() as tmp:
            url, _, commits = _create_bare_repo_with_commits(tmp, count=3)
            target = os.path.join(tmp, "platforms", "T5AI")
            staging = util_git._staging_dir_for(target)

            # Simulate leftover staging dir with a read-only file from a prior SIGKILL.
            os.makedirs(os.path.join(staging, ".git", "objects"), exist_ok=True)
            ro_file = os.path.join(staging, ".git", "objects", "stale.pack")
            with open(ro_file, "w", encoding="utf-8") as f:
                f.write("corrupt")
            os.chmod(ro_file, stat.S_IREAD)

            ok = util_git.git_clone(
                url,
                target,
                branch="master",
                commit=commits[0],  # historical commit (NOT tip!)
                use_mirror=False,
                retries=1,
                retry_delay=0,
            )
            self.assertTrue(ok)
            self.assertTrue(os.path.isdir(target))
            self.assertFalse(os.path.exists(staging))
            self.assertEqual(_git(target, "rev-parse", "HEAD"), commits[0])
            # Shallow clone must have .git/shallow and exactly 1 commit in history!
            self.assertTrue(os.path.isfile(os.path.join(target, ".git", "shallow")))
            self.assertEqual(_git(target, "rev-list", "--count", "HEAD"), "1")

            # Fast path: checking out the same commit locally must not touch network.
            with patch.object(util_git, "_run_with_retries") as net_fetch:
                self.assertTrue(util_git.git_checkout(target, commits[0], use_mirror=False))
                net_fetch.assert_not_called()

            # Upgrading to commit[2] via git_checkout stays shallow!
            self.assertTrue(
                util_git.git_checkout(target, commits[2], use_mirror=False, retries=1, retry_delay=0)
            )
            self.assertEqual(_git(target, "rev-parse", "HEAD"), commits[2])
            self.assertTrue(os.path.isfile(os.path.join(target, ".git", "shallow")))
            self.assertTrue(os.path.isfile(os.path.join(target, "file_3.txt")))

    def test_tier1_rejected_unadvertised_sha_falls_back_to_branch_clone_and_unshallow(self):
        """Real git integration: when Tier 1 is rejected with unadvertised object,
        Tier 2 executes a real branch shallow clone + unshallow to reach
        historical commit[0]."""
        with tempfile.TemporaryDirectory() as tmp:
            url, _, commits = _create_bare_repo_with_commits(tmp, count=3)
            target = os.path.join(tmp, "T3")

            with patch.object(
                util_git,
                "_shallow_fetch_commit_into",
                return_value=(
                    False,
                    "error: Server does not allow request for unadvertised object",
                    False,
                ),
            ) as mock_t1:
                ok = util_git.git_clone(
                    url,
                    target,
                    branch="master",
                    commit=commits[0],
                    use_mirror=False,
                    retries=1,
                    retry_delay=0,
                )
            self.assertTrue(ok)
            mock_t1.assert_called_once()
            self.assertEqual(_git(target, "rev-parse", "HEAD"), commits[0])
            self.assertEqual(_git(target, "rev-list", "--count", "HEAD"), "1")
            # Unshallowed branch clone fetched full history so .git/shallow is gone.
            self.assertFalse(os.path.isfile(os.path.join(target, ".git", "shallow")))
            self.assertFalse(os.path.exists(util_git._staging_dir_for(target)))

    def test_failed_clone_cleans_staging_and_leaves_no_target_dir(self):
        with tempfile.TemporaryDirectory() as tmp:
            target = os.path.join(tmp, "broken_platform")
            staging = util_git._staging_dir_for(target)
            ok = util_git.git_clone(
                "file:///nonexistent/repo/path.git",
                target,
                branch="master",
                commit="a" * 40,
                use_mirror=False,
                retries=1,
                retry_delay=0,
            )
            self.assertFalse(ok)
            self.assertFalse(os.path.exists(target))
            self.assertFalse(os.path.exists(staging))


class TestCliBuildDownloadPlatformIntegration(unittest.TestCase):
    def test_download_platform_passes_branch_and_commit_without_duplicate_checkout(self):
        import tools.cli_command.cli_build as m

        with tempfile.TemporaryDirectory() as tmp:
            p_info = {
                "name": "T5AI",
                "repo": "https://github.com/tuya/TuyaOpen-T5AI",
                "branch": "master",
                "commit": "5d1ec7d11659e59b7d90e2d041bfdccd628b9d4e",
            }
            with patch.object(m, "get_global_params", return_value={"platforms_root": tmp}), \
                    patch.object(m, "get_platform_info", return_value=p_info), \
                    patch.object(m, "export_country_code", return_value="China"), \
                    patch.object(m, "git_clone", return_value=True) as mock_clone, \
                    patch.object(m, "git_checkout") as mock_co:
                self.assertTrue(m.download_platform("T5AI"))

            mock_clone.assert_called_once_with(
                p_info["repo"],
                os.path.join(tmp, "T5AI"),
                branch="master",
                commit=p_info["commit"],
            )
            mock_co.assert_not_called()


if __name__ == "__main__":
    unittest.main()
