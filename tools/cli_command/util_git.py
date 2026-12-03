#!/usr/bin/env python3
# coding=utf-8


import os
import re
from typing import Dict, List, Optional, Tuple
from git import Repo, Git
from git import RemoteProgress
from git.exc import GitCommandError

from tools.cli_command.util import get_logger, do_subprocess, is_china_region
from tools.cli_command.util_files import rm_rf


_INSTEADOF_KEY_RE = re.compile(r"^url\.(.+)\.insteadOf$", re.IGNORECASE)
_LOCAL_GIT_ERROR_RE = re.compile(
    r"(permission denied|no space left on device|read-only file system|"
    r"disk full|not a git repository|would be overwritten by checkout|"
    r"please commit your changes or stash them|cannot lock ref|"
    r"unable to create .+\.lock)",
    re.IGNORECASE,
)


def _is_local_git_error(exc: Exception) -> bool:
    """Return True if an exception is clearly a local FS/worktree error."""
    if isinstance(exc, PermissionError):
        return True
    return bool(_LOCAL_GIT_ERROR_RE.search(str(exc)))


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


def git_clone(repo_url, target_path, use_mirror: Optional[bool] = None):
    logger = get_logger()
    if not repo_url or not target_path:
        logger.error(f"Git clone parameters error:\n\
repo_url: {repo_url}\n\
target_path: {target_path}")
        return False

    if os.path.exists(target_path):
        logger.debug(f"git clone path is exists [{target_path}]")
        return True

    parent_dir = os.path.dirname(target_path)
    if parent_dir:
        os.makedirs(parent_dir, exist_ok=True)
    is_ci = os.getenv('CI') or os.getenv('GITHUB_ACTIONS') or os.getenv('CONTINUOUS_INTEGRATION')
    attempts = get_mirror_attempt_order(repo_url, use_mirror=use_mirror)

    for idx, mirror in enumerate(attempts):
        effective_url = resolve_effective_git_url(repo_url, use_mirror=mirror)
        if effective_url != repo_url:
            logger.info(
                f"Git clone {effective_url} {target_path} (resolved from {repo_url})")
        else:
            logger.info(f"Git clone {repo_url} {target_path}")

        env = build_git_env(use_mirror=mirror)
        try:
            if is_ci:
                Repo.clone_from(repo_url, target_path, env=env)
            else:
                Repo.clone_from(repo_url, target_path, progress=GitProgress(), env=env)
            print("Success.")
            return True
        except Exception as e:
            logger.error(f"Git clone error: {str(e)}")
            # Clean any partial directory before fallback or failure return.
            if os.path.exists(target_path):
                rm_rf(target_path)
            if _is_local_git_error(e):
                return False
            if idx + 1 < len(attempts):
                next_src = "Gitee mirror" if attempts[idx + 1] else "GitHub upstream"
                logger.warning(f"Retrying git clone via {next_src} ...")

    return False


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


def git_checkout(repo_path, target, use_mirror: Optional[bool] = None):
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

    try:
        origin = repo.remote(name="origin")
    except Exception as e:
        logger.error(f"Git checkout erorr: {str(e)}.")
        return False

    remote_url = _remote_url_or_none(origin)
    attempts = get_mirror_attempt_order(remote_url, use_mirror=use_mirror)

    for idx, mirror in enumerate(attempts):
        params = build_git_config_parameters(use_mirror=mirror)
        env_kwargs = {"GIT_CONFIG_PARAMETERS": params} if params else {}
        try:
            with repo.git.custom_environment(**env_kwargs):
                origin.fetch()
            repo.git.checkout(target)
            logger.info(f"Git checkout {target}.")
            return True
        except Exception as e:
            logger.error(f"Git checkout erorr: {str(e)}.")
            if _is_local_git_error(e):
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


def download_submoudules(repo_path, use_mirror: Optional[bool] = None):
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
    attempts = get_mirror_attempt_order(None, use_mirror=use_mirror)
    for idx, mirror in enumerate(attempts):
        cmd = [
            "git",
            *build_git_mirror_args(use_mirror=mirror),
            "submodule",
            "update",
            "--init",
            "--recursive",
        ]
        if 0 == do_subprocess(cmd, cwd=repo_path):
            logger.note("Download submoudules successfully.")
            return True
        if idx + 1 < len(attempts):
            next_src = "Gitee mirror" if attempts[idx + 1] else "GitHub upstream"
            logger.warning(f"Submodule download failed; retrying via {next_src} ...")

    logger.error("Download submoudules failed.")
    return False
