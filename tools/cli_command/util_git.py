#!/usr/bin/env python3
# coding=utf-8


import os
import re
import shutil
import stat
import subprocess
import sys
import time
from typing import Dict, List, Optional, Sequence, Tuple
from git import Repo, Git
from git import RemoteProgress
from git.exc import GitCommandError

from tools.cli_command.util import get_logger, do_subprocess, is_china_region


_INSTEADOF_KEY_RE = re.compile(r"^url\.(.+)\.insteadOf$", re.IGNORECASE)
_FULL_SHA_RE = re.compile(r"^[0-9a-fA-F]{40}$")
_GIT_VERSION_RE = re.compile(r"(\d+)\.(\d+)(?:\.(\d+))?")

_LOCAL_GIT_ERROR_RE = re.compile(
    r"(permission denied|no space left on device|read-only file system|"
    r"disk full|not a git repository|would be overwritten by checkout|"
    r"please commit your changes or stash them|cannot lock ref|"
    r"unable to create .+\.lock)",
    re.IGNORECASE,
)

_SHALLOW_SHA_REJECTED_RE = re.compile(
    r"(unadvertised object|not our ref|does not allow request|"
    r"couldn't find remote ref|no such remote ref|"
    r"allowreachablesha1inwant|want [0-9a-f]+ not valid|"
    r"server does not support shallow|dumb http transport does not support shallow)",
    re.IGNORECASE,
)


MIRROR_LIST = [
    "armink/FlashDB",
    "littlefs-project/littlefs",
    "DaveGamble/cJSON",
    "FreeRTOS/backoffAlgorithm",
    "fukuchi/libqrencode",
    "tuya/TuyaOpen-T2",
    "tuya/TuyaOpen-T3",
    "tuya/TuyaOpen-ubuntu",
    "tuya/TuyaOpen-T5AI",
    "tuya/TuyaOpen-esp32",
    "tuya/TuyaOpen-ln882h",
    "tuya/TuyaOpen-bk7231x",
    "tuya/arduino-tuyaopen",
]

DEFAULT_CLONE_RETRIES = 2
DEFAULT_RETRY_DELAY_SEC = 2.0
DEFAULT_SUBMODULE_JOBS = 4

_GIT_VERSION_CACHE: Optional[Tuple[int, int, int]] = None


def _reset_git_version_cache() -> None:
    """Clear cached Git version (primarily for unit tests)."""
    global _GIT_VERSION_CACHE
    _GIT_VERSION_CACHE = None


def get_git_version() -> Tuple[int, int, int]:
    """Detect and cache local git (major, minor, patch); defaults to (2, 0, 0)."""
    global _GIT_VERSION_CACHE
    if _GIT_VERSION_CACHE is not None:
        return _GIT_VERSION_CACHE
    try:
        proc = subprocess.run(
            ["git", "--version"],
            stdout=subprocess.PIPE,
            stderr=subprocess.STDOUT,
            text=True,
            timeout=5,
        )
        m = _GIT_VERSION_RE.search(proc.stdout or "")
        if m:
            _GIT_VERSION_CACHE = (
                int(m.group(1)),
                int(m.group(2)),
                int(m.group(3) or 0),
            )
            return _GIT_VERSION_CACHE
    except Exception:
        pass
    _GIT_VERSION_CACHE = (2, 0, 0)
    return _GIT_VERSION_CACHE


def git_supports_protocol_v2() -> bool:
    return get_git_version() >= (2, 18, 0)


def git_supports_shallow_sha_fetch() -> bool:
    return get_git_version() >= (2, 5, 0)


def git_supports_submodule_jobs() -> bool:
    return get_git_version() >= (2, 9, 0)


def _is_full_sha(ref: Optional[str]) -> bool:
    return bool(ref and _FULL_SHA_RE.match(ref.strip()))


def _is_local_git_error(err) -> bool:
    """Return True if an exception or git output is clearly a local FS/worktree error."""
    if isinstance(err, PermissionError):
        return True
    return bool(_LOCAL_GIT_ERROR_RE.search(str(err)))


def _is_shallow_sha_rejected(output: str) -> bool:
    return bool(_SHALLOW_SHA_REJECTED_RE.search(output or ""))


def _safe_rmtree(path: str) -> None:
    """Remove a directory tree cleanly, clearing Windows read-only bits in .git/objects."""
    if not path or not os.path.lexists(path):
        return

    def _on_error(func, target, exc_info):
        try:
            os.chmod(target, stat.S_IWRITE | stat.S_IREAD)
            func(target)
        except OSError:
            pass

    if os.path.isfile(path) or os.path.islink(path):
        try:
            os.chmod(path, stat.S_IWRITE | stat.S_IREAD)
            os.remove(path)
        except OSError:
            pass
        return

    shutil.rmtree(path, onerror=_on_error)


def _staging_dir_for(target_path: str) -> str:
    """Return a deterministic sibling staging directory on the same filesystem."""
    abs_target = os.path.abspath(target_path)
    parent = os.path.dirname(abs_target)
    base = os.path.basename(abs_target)
    return os.path.join(parent, f".{base}.tmp")


def _protocol_v2_args() -> List[str]:
    if git_supports_protocol_v2():
        return ["-c", "protocol.version=2"]
    return []


def _run_git_cmd(
    args: Sequence[str],
    *,
    cwd: Optional[str] = None,
    env: Optional[Dict[str, str]] = None,
    stream: bool = False,
) -> Tuple[int, str]:
    """Execute `git <args>` and return (returncode, combined_output)."""
    cmd = ["git", *args]
    if not stream:
        try:
            proc = subprocess.run(
                cmd,
                cwd=cwd,
                env=env,
                stdout=subprocess.PIPE,
                stderr=subprocess.STDOUT,
                text=True,
                errors="replace",
            )
            return proc.returncode, proc.stdout or ""
        except OSError as e:
            return 1, str(e)

    diag_lines: List[str] = []
    try:
        with subprocess.Popen(
            cmd,
            cwd=cwd,
            env=env,
            stdout=subprocess.PIPE,
            stderr=subprocess.STDOUT,
            text=True,
            errors="replace",
        ) as proc:
            assert proc.stdout is not None
            for line in proc.stdout:
                diag_lines.append(line)
                if len(diag_lines) > 200:
                    diag_lines = diag_lines[-200:]
                sys.stderr.write(line)
                sys.stderr.flush()
            rc = proc.wait()
        return rc, "".join(diag_lines)
    except OSError as e:
        return 1, str(e)


def _commit_exists_locally(repo_path: str, commit: str) -> bool:
    if not repo_path or not commit:
        return False
    rc, _ = _run_git_cmd(
        ["rev-parse", "--verify", "--quiet", f"{commit}^{{commit}}"],
        cwd=repo_path,
    )
    return rc == 0


def get_git_mirror_pairs() -> List[Tuple[str, str]]:
    """Return process-scoped (config_key, github_prefix) insteadOf pairs."""
    pairs: List[Tuple[str, str]] = []
    for target in MIRROR_LIST:
        repo_name = target.split("/")[1]
        gitee = f"https://gitee.com/tuya-open/{repo_name}"
        github = f"https://github.com/{target}"
        pairs.append((f"url.{gitee}.insteadOf", github))
        pairs.append((f"url.{gitee}.git.insteadOf", f"{github}.git"))
    return pairs


def has_mirror_for_url(repo_url: Optional[str]) -> bool:
    """Return True if repo_url matches any configured Gitee mirror rule."""
    if not repo_url:
        return False
    for _, old_prefix in get_git_mirror_pairs():
        if repo_url.startswith(old_prefix):
            return True
    return False


def _quote_git_config_param(item: str) -> str:
    """Encode one key=value entry for Git's GIT_CONFIG_PARAMETERS env var."""
    escaped = item.replace("'", "'\\''")
    return f"'{escaped}'"


def build_git_mirror_args(use_mirror: bool = True) -> List[str]:
    """Build `git -c key=val` arguments for process-scoped mirror rewriting."""
    if not use_mirror:
        return []
    args: List[str] = []
    for key, val in get_git_mirror_pairs():
        args.extend(["-c", f"{key}={val}"])
    return args


def build_git_config_parameters(
    use_mirror: bool = True,
    base_env: Optional[Dict[str, str]] = None,
) -> Optional[str]:
    """Build GIT_CONFIG_PARAMETERS value without touching ~/.gitconfig."""
    environ = os.environ if base_env is None else base_env
    existing = environ.get("GIT_CONFIG_PARAMETERS", "").strip()
    if not use_mirror:
        return existing or None

    encoded = " ".join(
        _quote_git_config_param(f"{key}={val}")
        for key, val in get_git_mirror_pairs()
    )
    if existing:
        return f"{existing} {encoded}"
    return encoded


def build_git_env(
    use_mirror: bool = True,
    base_env: Optional[Dict[str, str]] = None,
) -> Dict[str, str]:
    """Return an env dict for git subprocesses / GitPython with optional mirrors."""
    env = dict(os.environ if base_env is None else base_env)
    params = build_git_config_parameters(use_mirror=use_mirror, base_env=env)
    if params:
        env["GIT_CONFIG_PARAMETERS"] = params
    return env


def get_mirror_attempt_order(
    repo_url: Optional[str] = None,
    use_mirror: Optional[bool] = None,
) -> List[bool]:
    """Decide ordered [primary, fallback] mirror flags for a git network op."""
    if use_mirror is not None:
        return [bool(use_mirror)]
    if repo_url is not None and not has_mirror_for_url(repo_url):
        return [False]
    if is_china_region():
        return [True, False]
    return [False, True]


def set_repo_mirro(unset=False):
    """Deprecated no-op retained for backward compatibility.

    Global ~/.gitconfig rewriting has been replaced by process-scoped
    `git -c` / `GIT_CONFIG_PARAMETERS` injection so concurrent runs or
    interrupted processes can never pollute the user's Git config.
    """
    logger = get_logger()
    action = "unset" if unset else "set"
    logger.debug(
        f"set_repo_mirro({action}) is a no-op; mirrors are now process-scoped."
    )


def resolve_effective_git_url(repo_url, use_mirror: Optional[bool] = None):
    """Apply Git's url.<base>.insteadOf rules (global + process-scoped mirrors).

    Chooses the longest matching old-prefix when multiple rules apply so logs
    match the real fetch URL.
    """
    if not repo_url:
        return repo_url

    rules: List[Tuple[str, str]] = []
    try:
        out = Git().config("--get-regexp", r"url\..*\.insteadOf")
        for line in out.splitlines():
            line = line.strip()
            if not line:
                continue
            parts = line.split(None, 1)
            if len(parts) < 2:
                continue
            rules.append((parts[0], parts[1].strip()))
    except (GitCommandError, Exception):
        pass

    apply_mirror = is_china_region() if use_mirror is None else bool(use_mirror)
    if apply_mirror:
        rules.extend(get_git_mirror_pairs())

    best_len = -1
    resolved = None
    for key, old_prefix in rules:
        match = _INSTEADOF_KEY_RE.match(key)
        if not match:
            continue
        new_base = match.group(1)
        if repo_url.startswith(old_prefix) and len(old_prefix) >= best_len:
            best_len = len(old_prefix)
            resolved = new_base + repo_url[len(old_prefix):]

    return resolved if resolved is not None else repo_url


def get_git_tag_describe(repo_path):
    logger = get_logger()

    # Check if repository path exists
    if not os.path.exists(repo_path):
        logger.error(f"Repository path not found: {repo_path}")
        return ""

    try:
        repo = Repo(repo_path)
        if repo.bare:
            logger.warning(f"[{repo_path}] is bare repository.")
            return ""
        # --always: Output short commit hash if no tag is available,
        # to avoid failures in CI when there is a shallow clone or no tag.
        describe_output = repo.git.describe('--tags', '--always')
        return describe_output
    except Exception as e:
        cmd = f"git -C {repo_path} describe --tags --always"
        logger.error(f"[{cmd}]: {e}")
        return ""


class GitProgress(RemoteProgress):
    last_len = 0

    def show(self, msg):
        space = self.last_len - len(msg)
        self.last_len = len(msg) + 1
        print(f"\r{msg}{' '*space}", end="")

    def update(self, op_code, cur_count, max_count=None, message=''):
        if message:
            self.show(f"{cur_count}/{max_count or '?'} - {message}")


def _run_with_retries(
    fn,
    *,
    retries: int,
    retry_delay: float,
    label: str,
) -> Tuple[bool, str, bool]:
    """Run `fn() -> (rc, output)` with backoff retries.

    Returns ``(ok, last_output, stop_all)`` where ``stop_all=True`` indicates a
    local FS error that must abort immediately without fallback.
    """
    logger = get_logger()
    max_attempts = max(1, int(retries))
    last_out = ""
    for attempt in range(1, max_attempts + 1):
        rc, out = fn()
        last_out = out
        if rc == 0:
            return True, out, False
        if _is_local_git_error(out):
            return False, out, True
        if _is_shallow_sha_rejected(out):
            # Server policy rejection won't improve on retry; escalate immediately.
            return False, out, False
        if attempt < max_attempts:
            delay = retry_delay * attempt
            logger.warning(
                f"{label} failed (attempt {attempt}/{max_attempts}); "
                f"retrying in {delay:.1f}s ..."
            )
            if delay > 0:
                time.sleep(delay)
    return False, last_out, False


def _shallow_fetch_commit_into(
    repo_url: str,
    staging_dir: str,
    commit: str,
    *,
    env: Dict[str, str],
    stream: bool,
    retries: int,
    retry_delay: float,
) -> Tuple[bool, str, bool]:
    """Tier 1: git init + shallow fetch exact 40-char commit SHA."""
    _safe_rmtree(staging_dir)
    rc, out = _run_git_cmd(["init", staging_dir], env=env)
    if rc != 0:
        return False, out, _is_local_git_error(out)

    rc, out = _run_git_cmd(["remote", "add", "origin", repo_url], cwd=staging_dir, env=env)
    if rc != 0:
        return False, out, _is_local_git_error(out)

    _run_git_cmd(
        ["config", "remote.origin.fetch", "+refs/heads/*:refs/remotes/origin/*"],
        cwd=staging_dir,
        env=env,
    )

    fetch_args = [*_protocol_v2_args(), "fetch", "--depth", "1", "--no-tags"]
    if stream:
        fetch_args.append("--progress")
    fetch_args.extend(["origin", commit])

    ok, out, stop_all = _run_with_retries(
        lambda: _run_git_cmd(fetch_args, cwd=staging_dir, env=env, stream=stream),
        retries=retries,
        retry_delay=retry_delay,
        label=f"Git shallow fetch {commit[:12]}",
    )
    if not ok:
        return False, out, stop_all

    rc, out = _run_git_cmd(["checkout", "--detach", "FETCH_HEAD"], cwd=staging_dir, env=env)
    if rc != 0:
        return False, out, _is_local_git_error(out)
    return True, "", False


def _shallow_branch_clone_into(
    repo_url: str,
    staging_dir: str,
    branch: str,
    commit: str,
    *,
    env: Dict[str, str],
    stream: bool,
    retries: int,
    retry_delay: float,
) -> Tuple[bool, str, bool]:
    """Tier 2: single-branch shallow clone (--depth 1), unshallowing only if commit != tip."""
    def _do_clone() -> Tuple[int, str]:
        _safe_rmtree(staging_dir)
        args = [*_protocol_v2_args(), "clone", "--depth", "1", "--single-branch", "--no-tags"]
        if branch:
            args.extend(["-b", branch])
        if stream:
            args.append("--progress")
        args.extend([repo_url, staging_dir])
        return _run_git_cmd(args, env=env, stream=stream)

    ok, out, stop_all = _run_with_retries(
        _do_clone,
        retries=retries,
        retry_delay=retry_delay,
        label="Git shallow clone",
    )
    if not ok:
        return False, out, stop_all

    if not commit:
        return True, "", False

    if not _commit_exists_locally(staging_dir, commit):
        # Target commit is older than branch tip; deepen to full history on this branch.
        unshallow_args = [*_protocol_v2_args(), "fetch", "--unshallow"]
        if stream:
            unshallow_args.append("--progress")
        ok, out, stop_all = _run_with_retries(
            lambda: _run_git_cmd(unshallow_args, cwd=staging_dir, env=env, stream=stream),
            retries=retries,
            retry_delay=retry_delay,
            label="Git unshallow fetch",
        )
        if not ok:
            return False, out, stop_all

    rc, out = _run_git_cmd(["checkout", "--detach", commit], cwd=staging_dir, env=env)
    if rc != 0:
        return False, out, _is_local_git_error(out)
    return True, "", False


def _full_clone_into(
    repo_url: str,
    staging_dir: str,
    branch: str,
    commit: str,
    *,
    env: Dict[str, str],
    stream: bool,
    retries: int,
    retry_delay: float,
) -> Tuple[bool, str, bool]:
    """Tier 3: standard full clone fallback."""
    def _do_clone() -> Tuple[int, str]:
        _safe_rmtree(staging_dir)
        args = [*_protocol_v2_args(), "clone"]
        if stream:
            args.append("--progress")
        args.extend([repo_url, staging_dir])
        return _run_git_cmd(args, env=env, stream=stream)

    ok, out, stop_all = _run_with_retries(
        _do_clone,
        retries=retries,
        retry_delay=retry_delay,
        label="Git clone",
    )
    if not ok:
        return False, out, stop_all

    target_ref = commit or branch
    if target_ref:
        checkout_args = ["checkout", "--detach", target_ref] if _is_full_sha(target_ref) else ["checkout", target_ref]
        rc, out = _run_git_cmd(checkout_args, cwd=staging_dir, env=env)
        if rc != 0:
            return False, out, _is_local_git_error(out)
    return True, "", False


def git_clone(
    repo_url,
    target_path,
    branch: str = "",
    commit: str = "",
    use_mirror: Optional[bool] = None,
    shallow: bool = True,
    retries: int = DEFAULT_CLONE_RETRIES,
    retry_delay: float = DEFAULT_RETRY_DELAY_SEC,
):
    """Clone a repository atomically via a sibling staging dir with shallow tiers and failover.

    Pre-cleans any leftover staging directory before starting so a prior SIGKILL
    or power loss can never poison a subsequent run, and atomically moves the
    completed checkout into `target_path` via `os.replace`.
    """
    logger = get_logger()
    if not repo_url or not target_path:
        logger.error(f"Git clone parameters error:\n\
repo_url: {repo_url}\n\
target_path: {target_path}")
        return False

    if os.path.exists(target_path):
        logger.debug(f"git clone path is exists [{target_path}]")
        return True

    abs_target = os.path.abspath(target_path)
    parent_dir = os.path.dirname(abs_target)
    if parent_dir:
        os.makedirs(parent_dir, exist_ok=True)

    staging_dir = _staging_dir_for(abs_target)
    # Pre-clean any leftover temp dir from a previous abrupt exit / SIGKILL.
    _safe_rmtree(staging_dir)

    is_ci = bool(
        os.getenv("CI")
        or os.getenv("GITHUB_ACTIONS")
        or os.getenv("CONTINUOUS_INTEGRATION")
    )
    stream = not is_ci
    attempts = get_mirror_attempt_order(repo_url, use_mirror=use_mirror)

    try:
        for idx, mirror in enumerate(attempts):
            effective_url = resolve_effective_git_url(repo_url, use_mirror=mirror)
            if effective_url != repo_url:
                logger.info(
                    f"Git clone {effective_url} {target_path} (resolved from {repo_url})"
                )
            else:
                logger.info(f"Git clone {repo_url} {target_path}")

            env = build_git_env(use_mirror=mirror)
            ok = False
            last_out = ""
            stop_all = False

            # Tier 1: exact commit shallow fetch (saves 80-96% history traffic).
            if shallow and _is_full_sha(commit) and git_supports_shallow_sha_fetch():
                ok, last_out, stop_all = _shallow_fetch_commit_into(
                    repo_url,
                    staging_dir,
                    commit,
                    env=env,
                    stream=stream,
                    retries=retries,
                    retry_delay=retry_delay,
                )
                if not ok and not stop_all and _is_shallow_sha_rejected(last_out):
                    logger.warning(
                        "Remote rejected shallow SHA fetch; falling back to branch shallow clone ..."
                    )

            # Tier 2: shallow branch clone (when no commit, or Tier 1 rejected/skipped).
            if not ok and not stop_all and shallow and (
                not _is_full_sha(commit)
                or not git_supports_shallow_sha_fetch()
                or _is_shallow_sha_rejected(last_out)
            ):
                ok, last_out, stop_all = _shallow_branch_clone_into(
                    repo_url,
                    staging_dir,
                    branch,
                    commit,
                    env=env,
                    stream=stream,
                    retries=retries,
                    retry_delay=retry_delay,
                )
                if not ok and not stop_all and _is_shallow_sha_rejected(last_out):
                    logger.warning(
                        "Remote rejected shallow clone; falling back to full clone ..."
                    )

            # Tier 3: full clone fallback (when shallow=False or shallow unsupported).
            if not ok and not stop_all and (
                not shallow or _is_shallow_sha_rejected(last_out)
            ):
                ok, last_out, stop_all = _full_clone_into(
                    repo_url,
                    staging_dir,
                    branch,
                    commit,
                    env=env,
                    stream=stream,
                    retries=retries,
                    retry_delay=retry_delay,
                )

            if ok:
                os.replace(staging_dir, abs_target)
                print("Success.")
                return True

            logger.error(f"Git clone error: {last_out.strip()}")
            _safe_rmtree(staging_dir)
            if stop_all:
                return False
            if idx + 1 < len(attempts):
                next_src = "Gitee mirror" if attempts[idx + 1] else "GitHub upstream"
                logger.warning(f"Retrying git clone via {next_src} ...")

        return False
    finally:
        # Clean up staging directory on normal failure or KeyboardInterrupt.
        if os.path.exists(staging_dir):
            _safe_rmtree(staging_dir)


def _remote_url_or_none(remote) -> Optional[str]:
    try:
        urls = list(remote.urls)
        return urls[0] if urls else None
    except Exception:
        return None


def git_pull(repo_path, remote_name='origin', branch="", use_mirror: Optional[bool] = None):
    logger = get_logger()
    if not repo_path or not remote_name:
        logger.error(f"Git pull parameters error:\n\
repo_path: {repo_path}\n\
remote_name: {remote_name}")
        return False

    if not os.path.exists(repo_path):
        logger.error(f"Not found [{repo_path}]")
        return False

    repo = Repo(repo_path)
    if repo.bare:
        logger.error(f"[{repo_path}] is bare repository.")
        return False

    try:
        remote = repo.remote(name=remote_name)
    except ValueError:
        logger.error(f"Remote not found [{remote_name}]")
        return False

    try:
        current_branch = repo.active_branch
        pull_branch = branch if branch else current_branch.name
    except Exception as e:
        logger.error(f"Git pull error: {str(e)}")
        return False

    remote_url = _remote_url_or_none(remote)
    attempts = get_mirror_attempt_order(remote_url, use_mirror=use_mirror)

    for idx, mirror in enumerate(attempts):
        logger.info(f"Git pull {remote_name} {pull_branch}")
        params = build_git_config_parameters(use_mirror=mirror)
        env_kwargs = {"GIT_CONFIG_PARAMETERS": params} if params else {}
        try:
            with repo.git.custom_environment(**env_kwargs):
                remote.pull(refspec=pull_branch, progress=GitProgress())
            logger.info(f"HEAD: {repo.head.commit.hexsha[:7]}...")
            return True
        except Exception as e:
            logger.error(f"Git pull error: {str(e)}")
            if _is_local_git_error(e):
                return False
            if idx + 1 < len(attempts):
                next_src = "Gitee mirror" if attempts[idx + 1] else "GitHub upstream"
                logger.warning(f"Retrying git pull via {next_src} ...")

    return False


def git_checkout(
    repo_path,
    target,
    use_mirror: Optional[bool] = None,
    shallow: bool = True,
    retries: int = DEFAULT_CLONE_RETRIES,
    retry_delay: float = DEFAULT_RETRY_DELAY_SEC,
):
    """Switch repository to `target`, preserving shallowness and zero-network local hits."""
    logger = get_logger()
    if not repo_path or not target:
        logger.error(f"Git checkout parameters error:\n\
repo_path: {repo_path}\n\
target: {target}")
        return False

    if not os.path.exists(repo_path):
        logger.error(f"Not found [{repo_path}]")
        return False

    repo = Repo(repo_path)
    if repo.bare:
        logger.error(f"[{repo_path}] is bare repository.")
        return False

    # Fast path: immutable 40-char commit already present locally -> 0 network calls.
    if _is_full_sha(target) and _commit_exists_locally(repo_path, target):
        rc, out = _run_git_cmd(["checkout", "--detach", target], cwd=repo_path)
        if rc == 0:
            logger.info(f"Git checkout {target}.")
            return True
        logger.error(f"Git checkout erorr: {out.strip()}.")
        return False

    try:
        origin = repo.remote(name="origin")
    except Exception as e:
        logger.error(f"Git checkout erorr: {str(e)}.")
        return False

    remote_url = _remote_url_or_none(origin)
    attempts = get_mirror_attempt_order(remote_url, use_mirror=use_mirror)

    for idx, mirror in enumerate(attempts):
        env = build_git_env(use_mirror=mirror)
        fetched = False
        last_out = ""
        stop_all = False

        # Prefer shallow fetch of the exact commit/ref so shallow repos stay shallow.
        if shallow and (
            (not _is_full_sha(target)) or git_supports_shallow_sha_fetch()
        ):
            fetch_args = [*_protocol_v2_args(), "fetch", "--depth", "1", "--no-tags", "origin", target]
            fetched, last_out, stop_all = _run_with_retries(
                lambda: _run_git_cmd(fetch_args, cwd=repo_path, env=env),
                retries=retries,
                retry_delay=retry_delay,
                label=f"Git shallow fetch {target[:12]}",
            )
            if fetched:
                co_ref = "FETCH_HEAD" if _is_full_sha(target) else target
                co_args = ["checkout", "--detach", co_ref] if _is_full_sha(target) else ["checkout", co_ref]
                rc, co_out = _run_git_cmd(co_args, cwd=repo_path, env=env)
                if rc != 0 and not _is_full_sha(target):
                    rc, co_out = _run_git_cmd(["checkout", "FETCH_HEAD"], cwd=repo_path, env=env)
                if rc == 0:
                    logger.info(f"Git checkout {target}.")
                    return True
                last_out = co_out
                if _is_local_git_error(co_out):
                    logger.error(f"Git checkout erorr: {co_out.strip()}.")
                    return False

        # Fallback: standard origin fetch (unshallow if repo is currently shallow
        # so historical commits beyond the shallow boundary become reachable).
        if not stop_all and (not shallow or not fetched or _is_shallow_sha_rejected(last_out)):
            is_shallow_repo = os.path.isfile(os.path.join(repo_path, ".git", "shallow"))
            fallback_fetch_args = [*_protocol_v2_args(), "fetch"]
            if is_shallow_repo:
                fallback_fetch_args.append("--unshallow")
            fallback_fetch_args.append("origin")
            ok_full, out_full, stop_full = _run_with_retries(
                lambda: _run_git_cmd(fallback_fetch_args, cwd=repo_path, env=env),
                retries=retries,
                retry_delay=retry_delay,
                label="Git fetch origin",
            )
            if ok_full:
                co_args = ["checkout", "--detach", target] if _is_full_sha(target) else ["checkout", target]
                rc, co_out = _run_git_cmd(co_args, cwd=repo_path, env=env)
                if rc == 0:
                    logger.info(f"Git checkout {target}.")
                    return True
                last_out = co_out
                if _is_local_git_error(co_out):
                    logger.error(f"Git checkout erorr: {co_out.strip()}.")
                    return False
            else:
                last_out = out_full
                stop_all = stop_full

        logger.error(f"Git checkout erorr: {last_out.strip()}.")
        if stop_all:
            return False
        if idx + 1 < len(attempts):
            next_src = "Gitee mirror" if attempts[idx + 1] else "GitHub upstream"
            logger.warning(f"Retrying git fetch/checkout via {next_src} ...")

    return False


def git_get_commit(repo_path):
    logger = get_logger()
    repo = Repo(repo_path)
    if repo.bare:
        logger.error(f"[{repo_path}] is bare repository.")
        return ""

    return repo.head.commit.hexsha


def download_submoudules(
    repo_path,
    use_mirror: Optional[bool] = None,
    shallow: bool = True,
    jobs: int = DEFAULT_SUBMODULE_JOBS,
):
    logger = get_logger()
    repo = Repo(repo_path)
    if repo.bare:
        logger.warning(f"[{repo_path}] is bare repository.")
        return True

    gitmodules_path = os.path.join(repo_path, ".gitmodules")
    if not os.path.exists(gitmodules_path):
        logger.warning(f"Not found [{gitmodules_path}].")
        return True

    submodules = repo.submodules
    if not submodules:
        logger.warning("Not found submodules.")
        return True

    logger.info("Downloading submoudules ...")
    # [tuyaopen-core integration] --recursive: nested submodules (e.g. the
    # tuyaopen-core submodule's third_party/) must be fetched too, otherwise
    # the first build fails on missing vendored sources.
    protocol_args = _protocol_v2_args()
    job_args = (
        ["--jobs", str(jobs)]
        if (jobs and jobs > 1 and git_supports_submodule_jobs())
        else []
    )
    attempts = get_mirror_attempt_order(None, use_mirror=use_mirror)

    for idx, mirror in enumerate(attempts):
        base_cmd = [
            "git",
            *protocol_args,
            *build_git_mirror_args(use_mirror=mirror),
            "submodule",
            "update",
            "--init",
            "--recursive",
        ]

        if shallow:
            shallow_cmd = [*base_cmd, "--depth", "1", *job_args]
            if 0 == do_subprocess(shallow_cmd, cwd=repo_path):
                logger.note("Download submoudules successfully.")
                return True
            logger.warning(
                "Shallow submodule update failed (possibly non-tip pinned commit); "
                "falling back to full submodule update ..."
            )

        full_cmd = [*base_cmd, *job_args]
        if 0 == do_subprocess(full_cmd, cwd=repo_path):
            logger.note("Download submoudules successfully.")
            return True

        if idx + 1 < len(attempts):
            next_src = "Gitee mirror" if attempts[idx + 1] else "GitHub upstream"
            logger.warning(f"Submodule download failed; retrying via {next_src} ...")

    logger.error("Download submoudules failed.")
    return False
