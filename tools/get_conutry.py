#!/usr/bin/env python3
# coding=utf-8
"""Legacy region probe CLI kept for platform scripts (e.g. T5AI toolchain_get.sh).

Delegates to tools/cli_command/util_region.py while preserving the legacy
stdout contract: prints `1` for mainland China, `2` for overseas.
"""

import os
import sys

_CLI_DIR = os.path.join(os.path.dirname(os.path.abspath(__file__)), "cli_command")
if _CLI_DIR not in sys.path:
    sys.path.insert(0, _CLI_DIR)

import util_region  # noqa: E402


def get_country_code():
    global MORROR
    if MORROR == 0:
        try:
            MORROR = 1 if util_region.is_china_region() else 2
        except Exception:
            MORROR = 2
    print(MORROR)


if __name__ == "__main__":
    MORROR = 0
    get_country_code()
