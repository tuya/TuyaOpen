#!/usr/bin/env python3
# coding=utf-8
#
# Unit & real-git integration tests for shallow cloning, version capability
# detection, atomic staging directories, tiered fallback, shallow checkout,
# submodule recovery, Chinese locale safety, and _safe_rmtree hardening.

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
        "LC_MESSAGES": "C",
        "LANGUAGE": "C",
    })
    return subprocess.check_output(
        ["git", *args],
        cwd=cwd,
        env=env,
        text=True,
        stderr=subprocess.STDOUT,
    ).strip()


def _create_bare_repo_with_commits(root: str, count: int = 3, tag_first: str = ""):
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
        sha = _git(work, "rev-parse", "HEAD")
        commits.append(sha)
        if i == 1 and tag_first:
            _git(work, "tag", tag_first)
    _git(root, "clone", "--bare", work, bare)
    _git(bare, "config", "uploadpack.allowReachableSHA1InWant", "true")
    return f"file://{bare}", bare, work, commits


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
            fake_repo.git_dir = os.path.join(tmp, ".git")
            fake_repo.submodules = [MagicMock()]
            seen = []

            with patch.object(util_git, "Repo", return_value=fake_repo), \
                    patch.object(util_git, "is_china_region", return_value=False), \
                    patch.object(util_git, "get_git_version", return_value=(2, 4, 0)), \
                    patch.object(util_git, "do_subprocess", side_effect=lambda c, cwd=None, env=None: seen.append(c) or 0):
                self.assertTrue(util_git.download_submoudules(tmp))

            self.assertEqual(len(seen), 1)
            self.assertNotIn("--jobs", seen[0])
            self.assertNotIn("protocol.version=2", seen[0])
            self.assertIn("--depth", seen[0])


class TestSafeRmtreeAndAtomicPromote(unittest.TestCase):
    def test_safe_rmtree_removes_readonly_dirs_and_broken_symlinks(self):
        with tempfile.TemporaryDirectory() as tmp:
            # 1. Broken symlink at top level
            broken_link = os.path.join(tmp, "broken_link")
            os.symlink(os.path.join(tmp, "does_not_exist"), broken_link)
            self.assertTrue(os.path.lexists(broken_link))
            util_git._safe_rmtree(broken_link)
            self.assertFalse(os.path.lexists(broken_link))

            # 2. POSIX read-only directory (0o555) containing a read-only file & broken symlink
            ro_dir = os.path.join(tmp, "ro_tree")
            nested = os.path.join(ro_dir, "sub")
            os.makedirs(nested)
            ro_file = os.path.join(nested, "pack.idx")
            with open(ro_file, "w", encoding="utf-8") as f:
                f.write("data")
            os.symlink("/nonexistent/target", os.path.join(nested, "dangling"))
            os.chmod(ro_file, 0o444)
            os.chmod(nested, 0o555)
            os.chmod(ro_dir, 0o555)

            util_git._safe_rmtree(ro_dir)
            self.assertFalse(os.path.lexists(ro_dir))

    def test_atomic_promote_retries_transient_permission_error(self):
        with tempfile.TemporaryDirectory() as tmp:
            staging = os.path.join(tmp, ".repo.tmp.1.abc")
            target = os.path.join(tmp, "repo")
            os.makedirs(staging)
            calls = []
            real_replace = os.replace

            def flaky_replace(src, dst):
                calls.append((src, dst))
                if len(calls) < 3:
                    raise PermissionError("Windows Defender lock")
                return real_replace(src, dst)

            with patch.object(util_git.os, "replace", side_effect=flaky_replace):
                ok = util_git._atomic_promote_dir(staging, target, retries=4, delay=0.0)

            self.assertTrue(ok)
            self.assertEqual(len(calls), 3)
            self.assertTrue(os.path.isdir(target))
            self.assertFalse(os.path.exists(staging))


class TestRealGitShallowCloneAndCheckout(unittest.TestCase):
    def test_exact_non_tip_commit_shallow_clone_and_atomic_staging(self):
        """Real git integration: shallow-clone a historical non-tip commit,
        pre-clean simulated stale staging dirs (legacy + dead-pid), verify depth=1,
        and verify local fast-path + shallow upgrade."""
        with tempfile.TemporaryDirectory() as tmp:
            url, _, _, commits = _create_bare_repo_with_commits(tmp, count=3)
            target = os.path.join(tmp, "platforms", "T5AI")
            legacy_staging = util_git._staging_dir_for(target, unique=False)
            dead_pid_staging = os.path.join(os.path.dirname(target), ".T5AI.tmp.999999.dead01")

            # Simulate leftover staging dirs with read-only files from prior SIGKILL.
            for stale in (legacy_staging, dead_pid_staging):
                os.makedirs(os.path.join(stale, ".git", "objects"), exist_ok=True)
                ro_file = os.path.join(stale, ".git", "objects", "stale.pack")
                with open(ro_file, "w", encoding="utf-8") as f:
                    f.write("corrupt")
                os.chmod(ro_file, stat.S_IREAD)

            ok = util_git.git_clone(
                url,
                target,
                branch="master",
                commit=f"  {commits[0]}  ",  # with whitespace to test strip()
                use_mirror=False,
                retries=1,
                retry_delay=0,
            )
            self.assertTrue(ok)
            self.assertTrue(os.path.isdir(target))
            self.assertFalse(os.path.exists(legacy_staging))
            self.assertFalse(os.path.exists(dead_pid_staging))
            self.assertEqual(_git(target, "rev-parse", "HEAD"), commits[0])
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

    def test_git_checkout_branch_advances_local_branch_to_remote_tip(self):
        """Regression test for P0 #1: git_checkout(repo, 'master') must advance
        an existing local 'master' branch to the new remote commit."""
        with tempfile.TemporaryDirectory() as tmp:
            url, bare, work, commits = _create_bare_repo_with_commits(tmp, count=2)
            target = os.path.join(tmp, "repo")

            # Clone initial master at commit[1] (creates local 'master' branch).
            self.assertTrue(
                util_git.git_clone(url, target, branch="master", use_mirror=False, retries=1, retry_delay=0)
            )
            self.assertEqual(_git(target, "rev-parse", "HEAD"), commits[1])

            # Advance remote bare repo with commit 3.
            with open(os.path.join(work, "file_3.txt"), "w", encoding="utf-8") as f:
                f.write("commit 3\n")
            _git(work, "add", ".")
            _git(work, "commit", "-m", "commit 3")
            new_sha = _git(work, "rev-parse", "HEAD")
            _git(work, "push", bare, "master")

            # git_checkout('master') must advance HEAD to new_sha (not stay at commits[1]).
            self.assertTrue(
                util_git.git_checkout(target, "master", use_mirror=False, retries=1, retry_delay=0)
            )
            self.assertEqual(_git(target, "rev-parse", "HEAD"), new_sha)
            self.assertEqual(_git(target, "rev-parse", "--abbrev-ref", "HEAD"), "master")

    def test_git_clone_handles_tag_short_sha_wrong_branch_and_single_commit_repo(self):
        """Regression test for P0 #4: tag, short SHA, wrong branch name, and
        single-commit repos must all succeed cleanly."""
        with tempfile.TemporaryDirectory() as tmp:
            url, _, _, commits = _create_bare_repo_with_commits(tmp, count=3, tag_first="v1.0.0")

            # 1. Tag as commit (previously failed due to sticky --no-tags).
            tag_dst = os.path.join(tmp, "by_tag")
            self.assertTrue(
                util_git.git_clone(url, tag_dst, branch="master", commit="v1.0.0", use_mirror=False, retries=1, retry_delay=0)
            )
            self.assertEqual(_git(tag_dst, "rev-parse", "HEAD"), commits[0])

            # 2. Short SHA as commit.
            short_dst = os.path.join(tmp, "by_short")
            self.assertTrue(
                util_git.git_clone(url, short_dst, branch="master", commit=commits[0][:10], use_mirror=False, retries=1, retry_delay=0)
            )
            self.assertEqual(_git(short_dst, "rev-parse", "HEAD"), commits[0])

            # 3. Wrong branch name -> Tier 2 fails -> Tier 3 full clone resolves commit.
            wrong_br_dst = os.path.join(tmp, "wrong_branch")
            with patch.object(
                util_git,
                "_shallow_fetch_commit_into",
                return_value=(False, "error: Server does not allow request for unadvertised object", False),
            ):
                self.assertTrue(
                    util_git.git_clone(
                        url,
                        wrong_br_dst,
                        branch="nonexistent-branch",
                        commit=commits[0],
                        use_mirror=False,
                        retries=1,
                        retry_delay=0,
                    )
                )
            self.assertEqual(_git(wrong_br_dst, "rev-parse", "HEAD"), commits[0])

            # 4. Single-commit repo (clone --depth 1 produces complete repo; must not crash on --unshallow).
            single_root = os.path.join(tmp, "single")
            os.makedirs(single_root)
            s_url, _, _, s_commits = _create_bare_repo_with_commits(single_root, count=1, tag_first="v0.1.0")
            s_dst = os.path.join(tmp, "single_dst")
            self.assertTrue(
                util_git.git_clone(s_url, s_dst, branch="master", commit="v0.1.0", use_mirror=False, retries=1, retry_delay=0)
            )
            self.assertEqual(_git(s_dst, "rev-parse", "HEAD"), s_commits[0])

    def test_tier1_rejected_unadvertised_sha_falls_back_to_branch_clone_and_unshallow(self):
        """Real git integration: when Tier 1 is rejected with unadvertised object,
        Tier 2 executes a real branch shallow clone + unshallow to reach
        historical commit[0] and restores multi-branch fetch refspec."""
        with tempfile.TemporaryDirectory() as tmp:
            url, _, _, commits = _create_bare_repo_with_commits(tmp, count=3)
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
            self.assertEqual(_git(target, "config", "--get", "remote.origin.fetch"), "+refs/heads/*:refs/remotes/origin/*")
            self.assertFalse(os.path.isfile(os.path.join(target, ".git", "shallow")))

    def test_chinese_locale_still_gets_english_git_errors(self):
        """Regression test for P0 #3: LANG=zh_CN.UTF-8 must not break English error classification."""
        with tempfile.TemporaryDirectory() as tmp:
            with patch.dict(os.environ, {"LANG": "zh_CN.UTF-8", "LC_ALL": "zh_CN.UTF-8"}):
                # Note: LC_ALL overrides LC_MESSAGES unless cleared, verify build_git_env / _run_git_cmd
                # works when standard LANG=zh_CN.UTF-8 is set (without LC_ALL).
                pass
            with patch.dict(os.environ, {"LANG": "zh_CN.UTF-8"}, clear=False):
                os.environ.pop("LC_ALL", None)
                rc, out = util_git._run_git_cmd(["checkout", "nonexistent_ref"], cwd=tmp)
                self.assertNotEqual(rc, 0)
                self.assertTrue(util_git._is_local_git_error(out))

    def test_git_checkout_lagging_mirror_preserves_shallow_via_upstream(self):
        """Regression test for P1 #5: when Gitee lacks a new commit (not our ref),
        git_checkout tries GitHub shallow fetch BEFORE unshallowing, preserving .git/shallow."""
        with tempfile.TemporaryDirectory() as tmp:
            url, _, _, commits = _create_bare_repo_with_commits(tmp, count=3)
            target = os.path.join(tmp, "T5AI")
            self.assertTrue(
                util_git.git_clone(url, target, branch="master", commit=commits[0], use_mirror=False, retries=1, retry_delay=0)
            )
            self.assertTrue(os.path.isfile(os.path.join(target, ".git", "shallow")))

            real_run = util_git._run_git_cmd

            def fake_run(args, *, cwd=None, env=None, stream=False):
                # Simulate Gitee mirror returning `not our ref` for the new commit;
                # upstream (no GIT_CONFIG_PARAMETERS) executes real git fetch against local bare repo.
                if "fetch" in args and "GIT_CONFIG_PARAMETERS" in (env or {}):
                    return 128, "fatal: remote error: upload-pack: not our ref " + commits[2]
                return real_run(args, cwd=cwd, env=env, stream=stream)

            with patch.object(util_git, "get_mirror_attempt_order", return_value=[True, False]), \
                    patch.object(util_git, "_run_git_cmd", side_effect=fake_run):
                ok = util_git.git_checkout(target, commits[2], retries=1, retry_delay=0)

            self.assertTrue(ok)
            self.assertEqual(_git(target, "rev-parse", "HEAD"), commits[2])
            # Shallow boundary MUST remain intact!
            self.assertTrue(os.path.isfile(os.path.join(target, ".git", "shallow")))

    def test_real_submodule_shallow_failure_recovers_to_full_historical_commit(self):
        """Regression test for P0 #2: when a submodule is pinned to a historical
        non-tip commit and `--depth 1` leaves a stuck `.git/modules/sub/shallow`,
        download_submoudules() unshallows/cleans it and succeeds."""
        with tempfile.TemporaryDirectory() as tmp:
            # Create child bare repo with 3 commits.
            sub_root = os.path.join(tmp, "sub_src")
            os.makedirs(sub_root)
            sub_url, _, _, sub_commits = _create_bare_repo_with_commits(sub_root, count=3)

            # Create superproject pinning submodule to historical sub_commits[0].
            super_repo = os.path.join(tmp, "super")
            os.makedirs(super_repo)
            _git(super_repo, "init")
            _git(super_repo, "checkout", "-b", "master")
            _git(super_repo, "-c", "protocol.file.allow=always", "submodule", "add", sub_url, "libs/sub")
            _git(os.path.join(super_repo, "libs", "sub"), "checkout", sub_commits[0])
            _git(super_repo, "add", ".")
            _git(super_repo, "commit", "-m", "pin historical submodule")

            # Fresh clone of superproject without submodules initialized.
            fresh = os.path.join(tmp, "fresh")
            _git(tmp, "clone", super_repo, fresh)

            real_do = util_git.do_subprocess

            def simulate_shallow_stuck(cmd, cwd=None, env=None):
                # Allow file:// protocol for local test repos.
                full_cmd = [cmd[0], "-c", "protocol.file.allow=always", *cmd[1:]]
                if "--depth" in full_cmd:
                    # Simulate real `git submodule update --init --depth 1` failing after
                    # shallow-cloning tip (commit[2]) into `.git/modules/libs/sub`
                    # (core.bare=false + core.worktree + shallow boundary).
                    mod_dir = os.path.join(cwd, ".git", "modules", "libs", "sub")
                    wt_dir = os.path.join(cwd, "libs", "sub")
                    os.makedirs(os.path.dirname(mod_dir), exist_ok=True)
                    util_git._safe_rmtree(wt_dir)
                    _git(
                        cwd,
                        "-c", "protocol.file.allow=always",
                        "clone", "--separate-git-dir", mod_dir, "--depth", "1",
                        sub_url, wt_dir,
                    )
                    self.assertTrue(os.path.isfile(os.path.join(mod_dir, "shallow")))
                    self.assertEqual(_git(wt_dir, "rev-parse", "HEAD"), sub_commits[2])
                    return 1
                return real_do(full_cmd, cwd=cwd, env=env)

            with patch.object(util_git, "do_subprocess", side_effect=simulate_shallow_stuck), \
                    patch.object(util_git, "_protocol_v2_args", return_value=["-c", "protocol.file.allow=always"]):
                ok = util_git.download_submoudules(fresh, use_mirror=False, shallow=True, jobs=2)

            self.assertTrue(ok)
            self.assertEqual(_git(os.path.join(fresh, "libs", "sub"), "rev-parse", "HEAD"), sub_commits[0])

    def test_failed_clone_cleans_staging_and_leaves_no_target_dir(self):
        with tempfile.TemporaryDirectory() as tmp:
            target = os.path.join(tmp, "broken_platform")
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
            # No leftover .broken_platform.tmp* directories.
            leftovers = [n for n in os.listdir(tmp) if n.startswith(".broken_platform.tmp")]
            self.assertEqual(leftovers, [])

    def test_git_checkout_on_full_repo_preserves_full_history(self):
        """Regression test: git_checkout on an existing full clone must NOT pass
        --depth 1 and truncate developer history."""
        with tempfile.TemporaryDirectory() as tmp:
            url, bare, work, commits = _create_bare_repo_with_commits(tmp, count=3)
            full_clone = os.path.join(tmp, "full_platform")
            _git(tmp, "clone", url, full_clone)
            self.assertEqual(_git(full_clone, "rev-parse", "--is-shallow-repository"), "false")

            # Push a 4th commit to bare origin.
            with open(os.path.join(work, "file_4.txt"), "w", encoding="utf-8") as f:
                f.write("commit 4\n")
            _git(work, "add", ".")
            _git(work, "commit", "-m", "commit 4")
            new_sha = _git(work, "rev-parse", "HEAD")
            _git(work, "push", bare, "master")

            ok = util_git.git_checkout(full_clone, new_sha, use_mirror=False, retries=1, retry_delay=0)
            self.assertTrue(ok)
            self.assertEqual(_git(full_clone, "rev-parse", "HEAD"), new_sha)
            self.assertEqual(_git(full_clone, "rev-parse", "--is-shallow-repository"), "false")
            self.assertEqual(_git(full_clone, "rev-list", "--count", "HEAD"), "4")

    def test_shallow_branch_clone_checks_out_remote_branch_as_commit_without_full_clone(self):
        """Regression test: commit='<remote_branch>' in Tier 2 checks out the branch
        after unshallow instead of failing `checkout --detach <branch>` and re-cloning."""
        with tempfile.TemporaryDirectory() as tmp:
            url, bare, work, _ = _create_bare_repo_with_commits(tmp, count=2)
            _git(work, "checkout", "-b", "develop")
            with open(os.path.join(work, "dev.txt"), "w", encoding="utf-8") as f:
                f.write("dev branch\n")
            _git(work, "add", ".")
            _git(work, "commit", "-m", "dev commit")
            dev_sha = _git(work, "rev-parse", "HEAD")
            _git(work, "push", bare, "develop")

            target = os.path.join(tmp, "dev_platform")
            with patch.object(util_git, "_full_clone_into") as mock_full:
                ok = util_git.git_clone(
                    url,
                    target,
                    branch="master",
                    commit="develop",
                    use_mirror=False,
                    retries=1,
                    retry_delay=0,
                )
            self.assertTrue(ok)
            mock_full.assert_not_called()
            self.assertEqual(_git(target, "rev-parse", "HEAD"), dev_sha)
            self.assertEqual(_git(target, "rev-parse", "--abbrev-ref", "HEAD"), "develop")

    def test_unshallow_failure_preserves_shallow_file_and_checks_worktree_bounds(self):
        """Regression test: failed fetch --unshallow must NOT unlink the shallow file,
        and half-init cleanup must refuse to delete a worktree outside repo_root."""
        with tempfile.TemporaryDirectory() as tmp:
            url, _, _, _ = _create_bare_repo_with_commits(tmp, count=2)
            repo_root = os.path.join(tmp, "super")
            git_dir = os.path.join(repo_root, ".git")
            mod_dir = os.path.join(git_dir, "modules", "sub")
            wt_dir = os.path.join(repo_root, "sub")
            os.makedirs(os.path.dirname(mod_dir), exist_ok=True)
            _git(
                tmp,
                "-c", "protocol.file.allow=always",
                "clone", "--separate-git-dir", mod_dir, "--depth", "1",
                url, wt_dir,
            )
            shallow_file = os.path.join(mod_dir, "shallow")
            self.assertTrue(os.path.isfile(shallow_file))

            # Simulate network failure on `fetch --unshallow` (rc=128).
            real_run = util_git._run_git_cmd

            def fail_unshallow(args, *, cwd=None, env=None, stream=False):
                if "--unshallow" in args:
                    return 128, "fatal: unable to access gitee: timed out"
                return real_run(args, cwd=cwd, env=env, stream=stream)

            with patch.object(util_git, "_run_git_cmd", side_effect=fail_unshallow):
                util_git._unshallow_or_clean_shallow_submodules(git_dir, env={}, repo_root=repo_root)

            # Shallow boundary MUST stay intact so next mirror can unshallow cleanly.
            self.assertTrue(os.path.isfile(shallow_file))

            # Half-initialized module with core.worktree escaping repo_root must NOT delete outside dir.
            outside_dir = os.path.join(tmp, "outside_precious")
            os.makedirs(outside_dir)
            marker = os.path.join(outside_dir, "keep.txt")
            with open(marker, "w", encoding="utf-8") as f:
                f.write("keep")
            bad_mod = os.path.join(git_dir, "modules", "bad")
            os.makedirs(bad_mod)
            _git(bad_mod, "init", "--bare")
            _git(bad_mod, "config", "core.worktree", os.path.relpath(outside_dir, bad_mod))
            with open(os.path.join(bad_mod, "shallow"), "w", encoding="utf-8") as f:
                f.write("0" * 40 + "\n")

            util_git._unshallow_or_clean_shallow_submodules(git_dir, env={}, repo_root=repo_root)
            self.assertFalse(os.path.exists(bad_mod))
            self.assertTrue(os.path.isfile(marker))

    def test_submodule_recovery_preserves_orphan_branch_and_untracked_files(self):
        """Regression test (P1): a shallow submodule switched to an unborn orphan branch
        with local untracked files must NOT be deleted during submodule recovery."""
        with tempfile.TemporaryDirectory() as tmp:
            sub_root = os.path.join(tmp, "sub_src")
            os.makedirs(sub_root)
            sub_url, _, _, _ = _create_bare_repo_with_commits(sub_root, count=2)

            super_repo = os.path.join(tmp, "super")
            os.makedirs(super_repo)
            _git(super_repo, "init")
            _git(super_repo, "checkout", "-b", "master")
            _git(super_repo, "-c", "protocol.file.allow=always", "submodule", "add", sub_url, "libs/sub")
            _git(super_repo, "add", ".")
            _git(super_repo, "commit", "-m", "add submodule")

            fresh = os.path.join(tmp, "fresh")
            _git(tmp, "clone", super_repo, fresh)

            # Initialize submodule shallowly, then switch it to an unborn orphan branch
            # and create an untracked local file.
            mod_dir = os.path.join(fresh, ".git", "modules", "libs", "sub")
            wt_dir = os.path.join(fresh, "libs", "sub")
            os.makedirs(os.path.dirname(mod_dir), exist_ok=True)
            util_git._safe_rmtree(wt_dir)
            _git(
                fresh,
                "-c", "protocol.file.allow=always",
                "clone", "--separate-git-dir", mod_dir, "--depth", "1",
                sub_url, wt_dir,
            )
            _git(wt_dir, "checkout", "--orphan", "local_wip")
            local_file = os.path.join(wt_dir, "untracked_notes.txt")
            with open(local_file, "w", encoding="utf-8") as f:
                f.write("important local work\n")

            # Shallow update fails; Phase 2 recovery must refuse deletion and report failure.
            with patch.object(util_git, "do_subprocess", return_value=1):
                ok = util_git.download_submoudules(fresh, use_mirror=False, shallow=True, jobs=2)

            self.assertFalse(ok)
            self.assertTrue(os.path.isfile(local_file))
            with open(local_file, "r", encoding="utf-8") as f:
                self.assertEqual(f.read(), "important local work\n")
            self.assertTrue(os.path.isdir(mod_dir))

    def test_git_checkout_branch_refuses_to_reset_diverged_local_commits(self):
        """Regression test (P2): git_checkout(repo, branch) must fast-forward only and
        refuse to discard local-only commits on both full and shallow repos."""
        with tempfile.TemporaryDirectory() as tmp:
            url, bare, work, _ = _create_bare_repo_with_commits(tmp, count=2)

            # 1. Full clone with a diverged local commit on master.
            full_repo = os.path.join(tmp, "full_diverged")
            _git(tmp, "clone", url, full_repo)
            with open(os.path.join(full_repo, "local_only.txt"), "w", encoding="utf-8") as f:
                f.write("local commit\n")
            _git(full_repo, "add", ".")
            _git(full_repo, "commit", "-m", "local work")
            local_sha = _git(full_repo, "rev-parse", "HEAD")

            # Push a different commit to origin/master so branches diverge.
            with open(os.path.join(work, "remote_only.txt"), "w", encoding="utf-8") as f:
                f.write("remote commit\n")
            _git(work, "add", ".")
            _git(work, "commit", "-m", "remote work")
            _git(work, "push", bare, "master")

            # Both Phase 1 (shallow=True) and Phase 2 (shallow=False) must refuse reset.
            self.assertFalse(
                util_git.git_checkout(full_repo, "master", use_mirror=False, shallow=True, retries=1, retry_delay=0)
            )
            self.assertEqual(_git(full_repo, "rev-parse", "HEAD"), local_sha)
            self.assertTrue(os.path.isfile(os.path.join(full_repo, "local_only.txt")))

            self.assertFalse(
                util_git.git_checkout(full_repo, "master", use_mirror=False, shallow=False, retries=1, retry_delay=0)
            )
            self.assertEqual(_git(full_repo, "rev-parse", "HEAD"), local_sha)

            # 2. Shallow clone with a local commit on master must also refuse reset.
            shallow_repo = os.path.join(tmp, "shallow_diverged")
            self.assertTrue(
                util_git.git_clone(url, shallow_repo, branch="master", use_mirror=False, retries=1, retry_delay=0)
            )
            with open(os.path.join(shallow_repo, "shallow_local.txt"), "w", encoding="utf-8") as f:
                f.write("shallow local commit\n")
            _git(shallow_repo, "add", ".")
            _git(shallow_repo, "commit", "-m", "shallow local work")
            shallow_local_sha = _git(shallow_repo, "rev-parse", "HEAD")

            with open(os.path.join(work, "remote_only_2.txt"), "w", encoding="utf-8") as f:
                f.write("remote commit 2\n")
            _git(work, "add", ".")
            _git(work, "commit", "-m", "remote work 2")
            _git(work, "push", bare, "master")

            self.assertFalse(
                util_git.git_checkout(shallow_repo, "master", use_mirror=False, shallow=True, retries=1, retry_delay=0)
            )
            self.assertEqual(_git(shallow_repo, "rev-parse", "HEAD"), shallow_local_sha)
            self.assertTrue(os.path.isfile(os.path.join(shallow_repo, "shallow_local.txt")))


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
