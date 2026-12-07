#!/usr/bin/env python3
# coding=utf-8


import os
import re
import shutil
import stat
import subprocess
import sys
import time
import uuid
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
    r"unable to create .+\.lock|local changes to the following files)",
    re.IGNORECASE,
)

_NETWORK_GIT_ERROR_RE = re.compile(
    r"(could not resolve host|failed to connect|connection timed out|"
    r"connection reset|recv failure|operation timed out|timed out|"
    r"unable to access|ssl|tls|gnutls|schannel|early eof|"
    r"the remote end hung up unexpectedly|50[0-9]|502|503|504|429|"
    r"rpc failed|network is unreachable|no route to host)",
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


def _is_network_error(output: str) -> bool:
    return bool(_NETWORK_GIT_ERROR_RE.search(output or ""))


def _is_shallow_sha_rejected(output: str) -> bool:
    return bool(_SHALLOW_SHA_REJECTED_RE.search(output or ""))


def _apply_english_git_locale(env: Dict[str, str]) -> Dict[str, str]:
    """Force English Git messages without touching LC_ALL (keeps UTF-8 filenames intact)."""
    env["LC_MESSAGES"] = "C"
    env["LANGUAGE"] = "C"
    return env


def _safe_rmtree(path: str) -> None:
    """Remove a file, symlink (including broken), or directory tree cleanly.

    Handles Windows read-only .git/objects files and POSIX read-only directories
    (ensuring S_IRWXU on directories and their parents). Uses `onexc` on Python 3.12+.
    """
    if not path or not os.path.lexists(path):
        return

    if os.path.islink(path):
        try:
            os.unlink(path)
        except OSError:
            pass
        return

    if os.path.isfile(path):
        try:
            os.chmod(path, stat.S_IWRITE | stat.S_IREAD)
            os.remove(path)
        except OSError:
            pass
        return

    def _fix_and_retry(func, target, exc=None):
        try:
            parent = os.path.dirname(target)
            if parent and os.path.isdir(parent):
                os.chmod(parent, os.stat(parent).st_mode | stat.S_IRWXU)
            if os.path.islink(target):
                os.unlink(target)
                return
            if os.path.isdir(target):
                os.chmod(target, os.stat(target).st_mode | stat.S_IRWXU)
            elif os.path.exists(target):
                os.chmod(target, os.stat(target).st_mode | stat.S_IWRITE | stat.S_IREAD)
            func(target)
        except OSError:
            pass

    try:
        os.chmod(path, os.stat(path).st_mode | stat.S_IRWXU)
    except OSError:
        pass

    if sys.version_info >= (3, 12):
        shutil.rmtree(path, onexc=_fix_and_retry)
    else:
        shutil.rmtree(path, onerror=lambda f, t, ei: _fix_and_retry(f, t, ei[1]))


def _pid_is_alive(pid: int) -> bool:
    if pid <= 0:
        return False
    if pid == os.getpid():
        return True
    if sys.platform == "win32":
        # Conservative on Windows: rely on mtime check for stale tmp dirs.
        return False
    try:
        os.kill(pid, 0)
        return True
    except ProcessLookupError:
        return False
    except PermissionError:
        return True
    except OSError:
        return False


def _staging_dir_for(target_path: str, unique: bool = True) -> str:
    """Return a sibling staging directory on the same filesystem."""
    abs_target = os.path.abspath(target_path.rstrip("/\\") or target_path)
    parent = os.path.dirname(abs_target)
    base = os.path.basename(abs_target)
    if not unique:
        return os.path.join(parent, f".{base}.tmp")
    return os.path.join(parent, f".{base}.tmp.{os.getpid()}.{uuid.uuid4().hex[:6]}")


def _cleanup_stale_staging_dirs(abs_target: str) -> None:
    """Remove leftover staging dirs from prior abrupt exits (e.g. SIGKILL)."""
    parent = os.path.dirname(abs_target)
    base = os.path.basename(abs_target)
    if not parent or not os.path.isdir(parent):
        return
    exact_legacy = f".{base}.tmp"
    prefix = f".{base}.tmp."
    now = time.time()
    try:
        entries = os.listdir(parent)
    except OSError:
        return
    for name in entries:
        full = os.path.join(parent, name)
        if name == exact_legacy:
            _safe_rmtree(full)
            continue
        if not name.startswith(prefix):
            continue
        rest = name[len(prefix):]
        pid_part = rest.split(".", 1)[0]
        try:
            pid = int(pid_part)
        except ValueError:
            continue
        if pid == os.getpid():
            continue
        if sys.platform == "win32":
            try:
                if (now - os.path.getmtime(full)) > 3600:
                    _safe_rmtree(full)
            except OSError:
                pass
        elif not _pid_is_alive(pid):
            _safe_rmtree(full)


def _atomic_promote_dir(
    staging_dir: str,
    abs_target: str,
    *,
    retries: int = 4,
    delay: float = 0.2,
) -> bool:
    """Atomically rename `staging_dir` to `abs_target`, retrying transient AV locks on Windows."""
    logger = get_logger()
    for attempt in range(max(1, retries)):
        try:
            os.replace(staging_dir, abs_target)
            return True
        except (PermissionError, OSError) as e:
            # Another concurrent process may have finished populating abs_target.
            if os.path.exists(os.path.join(abs_target, ".git")):
                _safe_rmtree(staging_dir)
                return True
            if attempt + 1 < retries:
                time.sleep(delay * (2 ** attempt))
            else:
                logger.error(f"Failed to promote staging dir [{staging_dir}] -> [{abs_target}]: {e}")
                return False
    return False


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
    """Execute `git <args>` with English messages and return (returncode, output)."""
    cmd = ["git", *args]
    run_env = _apply_english_git_locale(dict(os.environ if env is None else env))
    if not stream:
        try:
            proc = subprocess.run(
                cmd,
                cwd=cwd,
                env=run_env,
                stdout=subprocess.PIPE,
                stderr=subprocess.STDOUT,
                text=True,
                errors="replace",
            )
            return proc.returncode, proc.stdout or ""
        except OSError as e:
            return 1, str(e)

    chunks: List[str] = []
    buffered_len = 0
    try:
        # Read raw bytes so `\r` progress updates stay single-line on interactive terminals.
        with subprocess.Popen(
            cmd,
            cwd=cwd,
            env=run_env,
            stdout=subprocess.PIPE,
            stderr=subprocess.STDOUT,
        ) as proc:
            assert proc.stdout is not None
            while True:
                raw = proc.stdout.read(256)
                if not raw:
                    break
                chunk = raw.decode("utf-8", errors="replace")
                sys.stderr.write(chunk)
                sys.stderr.flush()
                chunks.append(chunk)
                buffered_len += len(chunk)
                if buffered_len > 32768:
                    joined = "".join(chunks)[-16384:]
                    chunks = [joined]
                    buffered_len = len(joined)
            rc = proc.wait()
        return rc, "".join(chunks)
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


def _is_shallow_repository(repo_path: str, git_dir: Optional[str] = None) -> bool:
    if git_dir:
        return os.path.isfile(os.path.join(git_dir, "shallow"))
    rc, out = _run_git_cmd(["rev-parse", "--is-shallow-repository"], cwd=repo_path)
    if rc == 0:
        return out.strip().lower() == "true"
    return os.path.isfile(os.path.join(repo_path, ".git", "shallow"))


def _ensure_standard_origin_config(repo_path: str, env: Optional[Dict[str, str]] = None) -> None:
    """Ensure origin has standard multi-branch fetch refspec and no sticky --no-tags."""
    _run_git_cmd(
        ["config", "remote.origin.fetch", "+refs/heads/*:refs/remotes/origin/*"],
        cwd=repo_path,
        env=env,
    )
    _run_git_cmd(
        ["config", "--unset", "remote.origin.tagOpt"],
        cwd=repo_path,
        env=env,
    )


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
    """Return an env dict for git subprocesses / GitPython with optional mirrors & C locale."""
    env = _apply_english_git_locale(dict(os.environ if base_env is None else base_env))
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
    match the real fetch URL. Warns if a stale global ~/.gitconfig Gitee rule
    still redirects when `use_mirror=False`.
    """
    if not repo_url:
        return repo_url

    global_rules: List[Tuple[str, str]] = []
    try:
        out = Git().config("--get-regexp", r"url\..*\.insteadOf")
        for line in out.splitlines():
            line = line.strip()
            if not line:
                continue
            parts = line.split(None, 1)
            if len(parts) < 2:
                continue
            global_rules.append((parts[0], parts[1].strip()))
    except (GitCommandError, Exception):
        pass

    rules = list(global_rules)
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

    effective = resolved if resolved is not None else repo_url
    if (
        use_mirror is False
        and effective != repo_url
        and "gitee.com/tuya-open/" in effective
    ):
        get_logger().warning(
            "Detected stale global git insteadOf rule rewriting to Gitee "
            f"({effective}). Remove old url.https://gitee.com/tuya-open.*.insteadOf "
            "entries from ~/.gitconfig to allow direct GitHub failover."
        )
    return effective


def get_git_tag_describe(repo_path):
    logger = get_logger()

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
    local FS/worktree error that must abort immediately without fallback.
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
            # Server policy rejection or missing ref won't improve on retry.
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

    _ensure_standard_origin_config(staging_dir, env=env)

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
    """Tier 2: single-branch shallow clone (--depth 1), restoring full refspec cleanly."""
    def _do_clone() -> Tuple[int, str]:
        _safe_rmtree(staging_dir)
        # Do NOT pass `--no-tags` to `git clone`, which permanently writes
        # `remote.origin.tagOpt=--no-tags` into `.git/config`.
        args = [*_protocol_v2_args(), "clone", "--depth", "1", "--single-branch"]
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

    # Restore multi-branch refspec so future `tos.py update` is never trapped on one branch.
    _ensure_standard_origin_config(staging_dir, env=env)

    if not commit:
        return True, "", False

    if not _commit_exists_locally(staging_dir, commit):
        # Target commit/tag is not at branch tip; deepen only if repository is actually shallow
        # (a 1-commit repo is already complete and rejects `--unshallow`).
        fetch_args = [*_protocol_v2_args(), "fetch", "--tags"]
        if _is_shallow_repository(staging_dir):
            fetch_args.append("--unshallow")
        if stream:
            fetch_args.append("--progress")
        fetch_args.append("origin")
        ok, out, stop_all = _run_with_retries(
            lambda: _run_git_cmd(fetch_args, cwd=staging_dir, env=env, stream=stream),
            retries=retries,
            retry_delay=retry_delay,
            label="Git deepen fetch",
        )
        if not ok:
            return False, out, stop_all

    if not _is_full_sha(commit) and _is_remote_branch(staging_dir, commit):
        checkout_args = ["checkout", "-B", commit, f"refs/remotes/origin/{commit}"]
    else:
        checkout_args = ["checkout", "--detach", commit]
    rc, out = _run_git_cmd(checkout_args, cwd=staging_dir, env=env)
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
        checkout_args = (
            ["checkout", "--detach", target_ref]
            if (commit and (_is_full_sha(target_ref) or not _is_remote_branch(staging_dir, target_ref)))
            else ["checkout", target_ref]
        )
        rc, out = _run_git_cmd(checkout_args, cwd=staging_dir, env=env)
        if rc != 0:
            return False, out, _is_local_git_error(out)
    return True, "", False


def _is_remote_branch(repo_path: str, ref: str) -> bool:
    rc, _ = _run_git_cmd(
        ["rev-parse", "--verify", "--quiet", f"refs/remotes/origin/{ref}"],
        cwd=repo_path,
    )
    return rc == 0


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
    """Clone atomically via a unique sibling staging dir with cross-source shallow priority.

    Phase 1 tries Tier 1 (exact 40-char SHA shallow fetch) across all candidate
    sources first so a lagging Gitee mirror fails over to a fast GitHub shallow
    fetch instead of unshallowing Gitee. Phase 2 falls back to Tier 2 (branch
    shallow clone) and Tier 3 (full clone) only if Phase 1 cannot satisfy it.
    """
    logger = get_logger()
    repo_url = (repo_url or "").strip()
    target_path = (target_path or "").strip()
    branch = (branch or "").strip()
    commit = (commit or "").strip()

    if not repo_url or not target_path:
        logger.error(f"Git clone parameters error:\n\
repo_url: {repo_url}\n\
target_path: {target_path}")
        return False

    if os.path.exists(target_path):
        logger.debug(f"git clone path is exists [{target_path}]")
        return True

    abs_target = os.path.abspath(target_path.rstrip("/\\") or target_path)
    parent_dir = os.path.dirname(abs_target)
    if parent_dir:
        os.makedirs(parent_dir, exist_ok=True)

    # Clean stale staging dirs from prior abrupt exits (e.g. SIGKILL).
    _cleanup_stale_staging_dirs(abs_target)
    staging_dir = _staging_dir_for(abs_target, unique=True)

    is_ci = bool(
        os.getenv("CI")
        or os.getenv("GITHUB_ACTIONS")
        or os.getenv("CONTINUOUS_INTEGRATION")
    )
    stream = not is_ci
    attempts = get_mirror_attempt_order(repo_url, use_mirror=use_mirror)

    try:
        # Phase 1: try Tier 1 exact-commit shallow fetch across all sources first.
        tier1_eligible = shallow and _is_full_sha(commit) and git_supports_shallow_sha_fetch()
        tier1_last_out: Dict[bool, str] = {}
        if tier1_eligible:
            for idx, mirror in enumerate(attempts):
                effective_url = resolve_effective_git_url(repo_url, use_mirror=mirror)
                if effective_url != repo_url:
                    logger.info(
                        f"Git clone {effective_url} {target_path} (resolved from {repo_url})"
                    )
                else:
                    logger.info(f"Git clone {repo_url} {target_path}")

                env = build_git_env(use_mirror=mirror)
                ok, out, stop_all = _shallow_fetch_commit_into(
                    repo_url,
                    staging_dir,
                    commit,
                    env=env,
                    stream=stream,
                    retries=retries,
                    retry_delay=retry_delay,
                )
                if ok:
                    if _atomic_promote_dir(staging_dir, abs_target):
                        print("Success.")
                        return True
                    return False

                tier1_last_out[mirror] = out
                _safe_rmtree(staging_dir)
                if stop_all:
                    logger.error(f"Git clone error: {out.strip()}")
                    return False
                if idx + 1 < len(attempts):
                    next_src = "Gitee mirror" if attempts[idx + 1] else "GitHub upstream"
                    logger.warning(f"Shallow SHA fetch failed; retrying via {next_src} ...")

            # If every source failed purely due to network errors, no point retrying
            # full clones on unreachable remotes.
            if tier1_last_out and all(
                _is_network_error(msg) and not _is_shallow_sha_rejected(msg)
                for msg in tier1_last_out.values()
            ):
                last_msg = list(tier1_last_out.values())[-1]
                logger.error(f"Git clone error: {last_msg.strip()}")
                return False

            logger.warning(
                "Shallow SHA fetch unavailable on remote; falling back to branch/full clone ..."
            )

        # Phase 2: Tier 2 (branch shallow clone) -> Tier 3 (full clone) per source.
        for idx, mirror in enumerate(attempts):
            if not tier1_eligible:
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

            if shallow:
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
                if not ok and not stop_all and not _is_network_error(last_out):
                    logger.warning(
                        "Branch shallow clone could not resolve target ref; falling back to full clone ..."
                    )

            if not ok and not stop_all and (
                not shallow or not _is_network_error(last_out)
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
                if _atomic_promote_dir(staging_dir, abs_target):
                    print("Success.")
                    return True
                return False

            logger.error(f"Git clone error: {last_out.strip()}")
            _safe_rmtree(staging_dir)
            if stop_all:
                return False
            if idx + 1 < len(attempts):
                next_src = "Gitee mirror" if attempts[idx + 1] else "GitHub upstream"
                logger.warning(f"Retrying git clone via {next_src} ...")

        return False
    finally:
        if os.path.lexists(staging_dir):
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
        # Only inspect repo.active_branch when no explicit branch was given
        # (avoids crashing on detached HEAD shallow clones).
        pull_branch = branch.strip() if branch else repo.active_branch.name
    except Exception as e:
        logger.error(f"Git pull error: {str(e)}")
        return False

    remote_url = _remote_url_or_none(remote)
    attempts = get_mirror_attempt_order(remote_url, use_mirror=use_mirror)

    for idx, mirror in enumerate(attempts):
        logger.info(f"Git pull {remote_name} {pull_branch}")
        params = build_git_config_parameters(use_mirror=mirror)
        env_kwargs = {"LC_MESSAGES": "C", "LANGUAGE": "C"}
        if params:
            env_kwargs["GIT_CONFIG_PARAMETERS"] = params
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


def _fetch_head_is_branch(git_dir: str, target: str) -> bool:
    """Inspect .git/FETCH_HEAD to tell whether a fetched ref is a branch."""
    fh_path = os.path.join(git_dir, "FETCH_HEAD")
    try:
        with open(fh_path, "r", encoding="utf-8", errors="replace") as f:
            first_line = f.readline()
        return f"branch '{target}'" in first_line
    except OSError:
        return False


def _checkout_branch_ff_only(
    repo_path: str,
    git_dir: str,
    target: str,
    remote_ref: str,
    *,
    env: Dict[str, str],
    pre_fetch_tracking_sha: str = "",
) -> Tuple[bool, str, bool]:
    """Checkout `target` branch without overwriting diverged local commits.

    Creates `target` if it does not exist locally. If it already exists, only
    allows fast-forward (or advancing an untouched shallow tracking tip) and
    returns an error with `stop_all=True` when the local branch has diverged.
    """
    rc_local, local_out = _run_git_cmd(
        ["rev-parse", "--verify", "--quiet", f"refs/heads/{target}"],
        cwd=repo_path,
        env=env,
    )
    if rc_local != 0:
        rc, out = _run_git_cmd(["checkout", "-B", target, remote_ref], cwd=repo_path, env=env)
        return rc == 0, out, _is_local_git_error(out)

    local_sha = local_out.strip()
    rc_rem, rem_out = _run_git_cmd(
        ["rev-parse", "--verify", "--quiet", f"{remote_ref}^{{commit}}"],
        cwd=repo_path,
        env=env,
    )
    if rc_rem != 0:
        return False, rem_out, _is_local_git_error(rem_out)
    remote_sha = rem_out.strip()

    if local_sha == remote_sha:
        rc, out = _run_git_cmd(["checkout", target], cwd=repo_path, env=env)
        return rc == 0, out, _is_local_git_error(out)

    # Standard fast-forward check: local branch is an ancestor of remote_sha.
    rc_anc, _ = _run_git_cmd(
        ["merge-base", "--is-ancestor", local_sha, remote_sha],
        cwd=repo_path,
        env=env,
    )
    if rc_anc == 0:
        rc, out = _run_git_cmd(["checkout", target], cwd=repo_path, env=env)
        if rc != 0:
            return False, out, _is_local_git_error(out)
        rc, out = _run_git_cmd(["merge", "--ff-only", remote_sha], cwd=repo_path, env=env)
        if rc == 0:
            _run_git_cmd(
                ["update-ref", f"refs/remotes/origin/{target}", remote_sha],
                cwd=repo_path,
                env=env,
            )
            return True, out, False
        return False, out, _is_local_git_error(out)

    # Shallow repo special case: a `--depth 1` fetch produces an unrelated root
    # commit with no shared ancestor (and git fetch updates refs/remotes/origin/<target>
    # during the fetch). Allow advancing ONLY when local branch matched the
    # pre-fetch tracking ref (zero local-only commits).
    if _is_shallow_repository(repo_path, git_dir=git_dir) and pre_fetch_tracking_sha:
        if pre_fetch_tracking_sha == local_sha:
            rc, out = _run_git_cmd(["checkout", "-B", target, remote_sha], cwd=repo_path, env=env)
            if rc == 0:
                _run_git_cmd(
                    ["update-ref", f"refs/remotes/origin/{target}", remote_sha],
                    cwd=repo_path,
                    env=env,
                )
                return True, out, False
            return False, out, _is_local_git_error(out)

    return (
        False,
        f"Local branch '{target}' has diverged from '{remote_ref}' and cannot be fast-forwarded.",
        True,
    )


def _checkout_fetched_target(
    repo_path: str,
    git_dir: str,
    target: str,
    *,
    env: Dict[str, str],
    from_fetch_head: bool,
    pre_fetch_tracking_sha: str = "",
) -> Tuple[bool, str, bool]:
    """Checkout `target` accurately after fetch without discarding local branch commits."""
    if _is_full_sha(target):
        co_ref = "FETCH_HEAD" if from_fetch_head else target
        rc, out = _run_git_cmd(["checkout", "--detach", co_ref], cwd=repo_path, env=env)
        return rc == 0, out, _is_local_git_error(out)

    if from_fetch_head:
        if _fetch_head_is_branch(git_dir, target):
            return _checkout_branch_ff_only(
                repo_path,
                git_dir,
                target,
                "FETCH_HEAD",
                env=env,
                pre_fetch_tracking_sha=pre_fetch_tracking_sha,
            )
        rc, out = _run_git_cmd(["checkout", "--detach", "FETCH_HEAD"], cwd=repo_path, env=env)
        return rc == 0, out, _is_local_git_error(out)

    # Full-fetch fallback path: fast-forward branch if refs/remotes/origin/<target> exists.
    if _is_remote_branch(repo_path, target):
        return _checkout_branch_ff_only(
            repo_path,
            git_dir,
            target,
            f"refs/remotes/origin/{target}",
            env=env,
            pre_fetch_tracking_sha=pre_fetch_tracking_sha,
        )

    rc, out = _run_git_cmd(["checkout", "--detach", target], cwd=repo_path, env=env)
    return rc == 0, out, _is_local_git_error(out)


def git_checkout(
    repo_path,
    target,
    use_mirror: Optional[bool] = None,
    shallow: bool = True,
    retries: int = DEFAULT_CLONE_RETRIES,
    retry_delay: float = DEFAULT_RETRY_DELAY_SEC,
):
    """Switch repository to `target`, preferring cross-source shallow fetch and preserving shallowness."""
    logger = get_logger()
    repo_path = (repo_path or "").strip()
    target = (target or "").strip()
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

    git_dir = repo.git_dir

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
    last_out = ""

    # Snapshot the pre-fetch remote tracking SHA before `git fetch` updates it,
    # so shallow-repo fast-forward validation can distinguish an untouched branch
    # tip from a locally diverged branch.
    pre_fetch_tracking_sha = ""
    if not _is_full_sha(target):
        rc_trk, trk_out = _run_git_cmd(
            ["rev-parse", "--verify", "--quiet", f"refs/remotes/origin/{target}"],
            cwd=repo_path,
        )
        if rc_trk == 0:
            pre_fetch_tracking_sha = trk_out.strip()

    # Phase 1: try targeted fetch across ALL candidate sources first so a lagging
    # Gitee mirror fails over cleanly to GitHub without destroying `.git/shallow`.
    # Only pass `--depth 1` when the repository is ALREADY shallow; passing
    # `--depth 1` on a full clone would unexpectedly truncate developer history.
    repo_is_shallow = _is_shallow_repository(repo_path, git_dir=git_dir)
    use_depth_1 = shallow and repo_is_shallow
    shallow_eligible = shallow and ((not _is_full_sha(target)) or git_supports_shallow_sha_fetch())
    shallow_outputs: Dict[bool, str] = {}
    if shallow_eligible:
        for idx, mirror in enumerate(attempts):
            env = build_git_env(use_mirror=mirror)
            fetch_args = [*_protocol_v2_args(), "fetch"]
            if use_depth_1:
                fetch_args.extend(["--depth", "1"])
            if _is_full_sha(target):
                fetch_args.append("--no-tags")
            fetch_args.extend(["origin", target])

            fetched, out, stop_all = _run_with_retries(
                lambda: _run_git_cmd(fetch_args, cwd=repo_path, env=env),
                retries=retries,
                retry_delay=retry_delay,
                label=f"Git shallow fetch {target[:12]}",
            )
            if fetched:
                co_ok, co_out, co_stop = _checkout_fetched_target(
                    repo_path,
                    git_dir,
                    target,
                    env=env,
                    from_fetch_head=True,
                    pre_fetch_tracking_sha=pre_fetch_tracking_sha,
                )
                if co_ok:
                    logger.info(f"Git checkout {target}.")
                    return True
                last_out = co_out
                if co_stop:
                    logger.error(f"Git checkout erorr: {co_out.strip()}.")
                    return False
                shallow_outputs[mirror] = co_out
            else:
                last_out = out
                shallow_outputs[mirror] = out
                if stop_all:
                    logger.error(f"Git checkout erorr: {out.strip()}.")
                    return False

            if idx + 1 < len(attempts):
                next_src = "Gitee mirror" if attempts[idx + 1] else "GitHub upstream"
                logger.warning(f"Shallow fetch/checkout failed; retrying via {next_src} ...")

        # If every remote failed purely due to network errors, do not waste time unshallowing.
        if shallow_outputs and all(
            _is_network_error(msg) and not _is_shallow_sha_rejected(msg)
            for msg in shallow_outputs.values()
        ):
            logger.error(f"Git checkout erorr: {last_out.strip()}.")
            return False

    # Phase 2: full fetch fallback (unshallowing only when all shallow fetches failed).
    for idx, mirror in enumerate(attempts):
        env = build_git_env(use_mirror=mirror)
        _ensure_standard_origin_config(repo_path, env=env)
        is_shallow_repo = _is_shallow_repository(repo_path, git_dir=git_dir)
        fallback_fetch_args = [*_protocol_v2_args(), "fetch", "--tags"]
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
            co_ok, co_out, co_stop = _checkout_fetched_target(
                repo_path,
                git_dir,
                target,
                env=env,
                from_fetch_head=False,
                pre_fetch_tracking_sha=pre_fetch_tracking_sha,
            )
            if co_ok:
                logger.info(f"Git checkout {target}.")
                return True
            last_out = co_out
            if co_stop:
                logger.error(f"Git checkout erorr: {co_out.strip()}.")
                return False
        else:
            last_out = out_full
            if stop_full:
                logger.error(f"Git checkout erorr: {out_full.strip()}.")
                return False

        if idx + 1 < len(attempts):
            next_src = "Gitee mirror" if attempts[idx + 1] else "GitHub upstream"
            logger.warning(f"Retrying git fetch/checkout via {next_src} ...")

    logger.error(f"Git checkout erorr: {last_out.strip()}.")
    return False


def git_get_commit(repo_path):
    logger = get_logger()
    repo = Repo(repo_path)
    if repo.bare:
        logger.error(f"[{repo_path}] is bare repository.")
        return ""

    return repo.head.commit.hexsha


def _is_strict_subpath(child_path: str, parent_path: str) -> bool:
    """Return True if `child_path` resolves strictly inside `parent_path`."""
    try:
        abs_parent = os.path.realpath(parent_path)
        abs_child = os.path.realpath(child_path)
        return os.path.commonpath([abs_parent, abs_child]) == abs_parent and abs_child != abs_parent
    except ValueError:
        return False


def _worktree_has_user_files(wt_abs: str) -> bool:
    """Return True if a worktree directory contains anything besides a `.git` pointer."""
    if not wt_abs or not os.path.isdir(wt_abs):
        return False
    try:
        entries = os.listdir(wt_abs)
    except OSError:
        return True
    return any(name != ".git" for name in entries)


def _mod_gitdir_has_local_refs(mod_gitdir: str, env: Dict[str, str]) -> bool:
    """Return True if a submodule gitdir already has local branches, tags, or stashes."""
    rc, out = _run_git_cmd(
        [
            "--git-dir",
            mod_gitdir,
            "for-each-ref",
            "--format=%(refname)",
            "refs/heads",
            "refs/tags",
            "refs/stash",
        ],
        env=env,
    )
    if rc != 0:
        return False
    return any(line.strip().startswith("refs/") for line in (out or "").splitlines())


def _unshallow_or_clean_shallow_submodules(
    git_dir: str,
    env: Dict[str, str],
    repo_root: Optional[str] = None,
) -> bool:
    """Clear shallow boundaries left by a failed `--depth 1` submodule update.

    Recursively finds every `.git/modules/.../shallow` file (including nested
    submodules). Only truly empty/half-initialized module gitdirs (no HEAD, no
    local refs, and no user files in the worktree) are removed; modules with
    uncommitted/untracked worktree files or local refs (e.g. an orphan branch)
    are preserved and reported as an error so user data is never deleted.
    Returns True if recovery can proceed safely, False otherwise.
    """
    modules_root = os.path.join(git_dir, "modules")
    if not os.path.isdir(modules_root):
        return True

    expected_root = repo_root or os.path.dirname(os.path.abspath(git_dir))

    shallow_gitdirs: List[str] = []
    for root, dirs, files in os.walk(modules_root):
        if "shallow" in files:
            shallow_gitdirs.append(root)

    safe = True
    for mod_gitdir in shallow_gitdirs:
        rc_head, _ = _run_git_cmd(
            ["--git-dir", mod_gitdir, "rev-parse", "--verify", "--quiet", "HEAD"],
            env=env,
        )
        if rc_head != 0:
            rc_wt, wt_out = _run_git_cmd(
                ["--git-dir", mod_gitdir, "config", "--get", "core.worktree"],
                env=env,
            )
            wt_lines = [
                ln.strip()
                for ln in (wt_out or "").splitlines()
                if ln.strip() and not ln.strip().startswith("warning:")
            ]
            wt_rel = wt_lines[-1] if rc_wt == 0 and wt_lines else ""
            wt_abs = (
                os.path.normpath(os.path.join(mod_gitdir, wt_rel))
                if wt_rel
                else ""
            )
            wt_inside_repo = bool(
                wt_abs and os.path.isdir(wt_abs) and _is_strict_subpath(wt_abs, expected_root)
            )
            if (wt_inside_repo and _worktree_has_user_files(wt_abs)) or _mod_gitdir_has_local_refs(
                mod_gitdir, env=env
            ):
                get_logger().error(
                    f"Cannot safely recover submodule [{mod_gitdir}]: unresolved HEAD with "
                    "existing worktree files or local refs (preserving local data)."
                )
                safe = False
                continue

            # Truly empty half-initialized shallow module: safe to remove so full update clones cleanly.
            _safe_rmtree(mod_gitdir)
            if wt_inside_repo:
                _safe_rmtree(wt_abs)
            continue

        _run_git_cmd(
            [
                "--git-dir",
                mod_gitdir,
                "config",
                "remote.origin.fetch",
                "+refs/heads/*:refs/remotes/origin/*",
            ],
            env=env,
        )
        rc_unsh, out_unsh = _run_git_cmd(
            [*_protocol_v2_args(), "--git-dir", mod_gitdir, "fetch", "--unshallow", "origin"],
            env=env,
        )
        if rc_unsh != 0:
            # Never unlink the `shallow` file when unshallow fails: doing so
            # without the missing parent objects corrupts the object database
            # and prevents a subsequent mirror fallback from unshallowing.
            get_logger().warning(
                f"Failed to unshallow submodule [{mod_gitdir}]: {out_unsh.strip()}"
            )
    return safe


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

    # Phase 1: try shallow submodule update across candidate sources first.
    if shallow:
        for idx, mirror in enumerate(attempts):
            shallow_cmd = [
                "git",
                *protocol_args,
                *build_git_mirror_args(use_mirror=mirror),
                "submodule",
                "update",
                "--init",
                "--recursive",
                "--depth",
                "1",
                *job_args,
            ]
            if 0 == do_subprocess(shallow_cmd, cwd=repo_path):
                logger.note("Download submoudules successfully.")
                return True
            if idx + 1 < len(attempts):
                next_src = "Gitee mirror" if attempts[idx + 1] else "GitHub upstream"
                logger.warning(
                    f"Shallow submodule update failed; retrying shallow via {next_src} ..."
                )

        logger.warning(
            "Shallow submodule update failed (possibly non-tip pinned commit); "
            "unshallowing stuck submodules and falling back to full update ..."
        )

    # Phase 2: clear stuck shallow boundaries and run full submodule update.
    for idx, mirror in enumerate(attempts):
        if shallow:
            if not _unshallow_or_clean_shallow_submodules(
                repo.git_dir,
                env=build_git_env(use_mirror=mirror),
                repo_root=repo_path,
            ):
                logger.error("Download submoudules failed.")
                return False
        full_cmd = [
            "git",
            *protocol_args,
            *build_git_mirror_args(use_mirror=mirror),
            "submodule",
            "update",
            "--init",
            "--recursive",
            *job_args,
        ]
        if 0 == do_subprocess(full_cmd, cwd=repo_path):
            logger.note("Download submoudules successfully.")
            return True
        if idx + 1 < len(attempts):
            next_src = "Gitee mirror" if attempts[idx + 1] else "GitHub upstream"
            logger.warning(f"Submodule download failed; retrying via {next_src} ...")

    logger.error("Download submoudules failed.")
    return False
