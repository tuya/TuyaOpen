#!/usr/bin/env python3
# coding=utf-8
"""Unified mirror configuration loader (stdlib-only, zero dependencies).

Reads SDK runtime mirrors (PyPI indexes and Git repository mirrors) from
`tools/mirrors.json`, with built-in defaults as a safe fallback if the JSON
file is missing or malformed.

Bootstrap-stage mirrors (uv binary and managed Python, needed before any
Python interpreter exists) live in `uv-manifest.env`.
"""

from __future__ import annotations

import json
import os
from typing import Any, Dict, List, Optional, Tuple


MIRRORS_JSON_PATH = os.path.join(
    os.path.dirname(os.path.dirname(os.path.abspath(__file__))),
    "mirrors.json",
)

_DEFAULT_PYPI_MIRRORS: List[Tuple[str, str]] = [
    ("Aliyun PyPI mirror (CN)", "https://mirrors.aliyun.com/pypi/simple/"),
    ("Tsinghua PyPI mirror (CN)", "https://pypi.tuna.tsinghua.edu.cn/simple"),
]

_DEFAULT_GIT_MIRRORS: Dict[str, str] = {
    "armink/FlashDB": "https://gitee.com/tuya-open/FlashDB",
    "littlefs-project/littlefs": "https://gitee.com/tuya-open/littlefs",
    "DaveGamble/cJSON": "https://gitee.com/tuya-open/cJSON",
    "FreeRTOS/backoffAlgorithm": "https://gitee.com/tuya-open/backoffAlgorithm",
    "FreeRTOS/coreHTTP": "https://gitee.com/tuya-open/coreHTTP",
    "FreeRTOS/coreMQTT": "https://gitee.com/tuya-open/coreMQTT",
    "Mbed-TLS/mbedtls": "https://gitee.com/tuya-open/mbedtls",
    "nodejs/llhttp": "https://gitee.com/tuya-open/llhttp",
    "fukuchi/libqrencode": "https://gitee.com/tuya-open/libqrencode",
    "tuya/TuyaOpen-Core": "https://gitee.com/tuya-open/TuyaOpen-Core",
    "tuya/TuyaOpen-T2": "https://gitee.com/tuya-open/TuyaOpen-T2",
    "tuya/TuyaOpen-T3": "https://gitee.com/tuya-open/TuyaOpen-T3",
    "tuya/TuyaOpen-ubuntu": "https://gitee.com/tuya-open/TuyaOpen-ubuntu",
    "tuya/TuyaOpen-T5AI": "https://gitee.com/tuya-open/TuyaOpen-T5AI",
    "tuya/TuyaOpen-esp32": "https://gitee.com/tuya-open/TuyaOpen-esp32",
    "tuya/TuyaOpen-ln882h": "https://gitee.com/tuya-open/TuyaOpen-ln882h",
    "tuya/TuyaOpen-bk7231x": "https://gitee.com/tuya-open/TuyaOpen-bk7231x",
    "tuya/TuyaOpen-JieLi": "https://gitee.com/tuya-open/TuyaOpen-JieLi",
    "tuya/TuyaOpen-GigaDevice": "https://gitee.com/tuya-open/TuyaOpen-GigaDevice",
    "tuya/TuyaOpen-SiliconLabs": "https://gitee.com/tuya-open/TuyaOpen-SiliconLabs",
    "tuya/TuyaOpen-T9": "https://gitee.com/tuya-open/TuyaOpen-T9",
    "tuya/arduino-tuyaopen": "https://gitee.com/tuya-open/arduino-TuyaOpen",
}


def _normalize_mirror_url(url: str) -> str:
    clean = url.strip().rstrip("/")
    if clean.endswith(".git"):
        clean = clean[:-4]
    return clean


def load_mirrors_config(config_path: Optional[str] = None) -> Dict[str, Any]:
    """Load raw JSON dict from `tools/mirrors.json`; return {} on error."""
    path = config_path or MIRRORS_JSON_PATH
    if not path or not os.path.isfile(path):
        return {}
    try:
        with open(path, "r", encoding="utf-8") as f:
            data = json.load(f)
        return data if isinstance(data, dict) else {}
    except (OSError, ValueError):
        return {}


def get_git_mirrors(config_path: Optional[str] = None) -> Dict[str, str]:
    """Return ordered mapping of `<github_owner>/<repo>` -> `<mirror_base_url>`."""
    data = load_mirrors_config(config_path)
    raw_git = data.get("git")
    if isinstance(raw_git, dict):
        parsed: Dict[str, str] = {}
        for slug, url in raw_git.items():
            if not isinstance(slug, str) or not isinstance(url, str):
                continue
            slug_clean = slug.strip().strip("/")
            url_clean = _normalize_mirror_url(url)
            if slug_clean and url_clean:
                parsed[slug_clean] = url_clean
        if parsed:
            return parsed
    return dict(_DEFAULT_GIT_MIRRORS)


def get_pypi_mirrors(config_path: Optional[str] = None) -> List[Tuple[str, str]]:
    """Return ordered list of `(label, index_url)` CN PyPI mirrors."""
    data = load_mirrors_config(config_path)
    raw_pypi = data.get("pypi")
    if isinstance(raw_pypi, list):
        parsed: List[Tuple[str, str]] = []
        for item in raw_pypi:
            if not isinstance(item, dict):
                continue
            url = item.get("url")
            label = item.get("label")
            if not isinstance(url, str) or not url.strip():
                continue
            url_clean = url.strip()
            label_clean = label.strip() if isinstance(label, str) and label.strip() else url_clean
            parsed.append((label_clean, url_clean))
        if parsed:
            return parsed
    return list(_DEFAULT_PYPI_MIRRORS)
