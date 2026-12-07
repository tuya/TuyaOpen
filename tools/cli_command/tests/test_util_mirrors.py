#!/usr/bin/env python3
# coding=utf-8
#
# Unit tests for tools/cli_command/util_mirrors.py and tools/mirrors.json.

import json
import os
import tempfile
import unittest

from tools.cli_command import util_mirrors


class TestUtilMirrors(unittest.TestCase):
    def test_default_mirrors_json_exists_and_loads(self):
        self.assertTrue(os.path.isfile(util_mirrors.MIRRORS_JSON_PATH))

        git_mirrors = util_mirrors.get_git_mirrors()
        self.assertEqual(
            git_mirrors.get("tuya/TuyaOpen-T5AI"),
            "https://gitee.com/tuya-open/TuyaOpen-T5AI",
        )
        self.assertEqual(
            git_mirrors.get("tuya/TuyaOpen-JieLi"),
            "https://gitee.com/tuya-open/TuyaOpen-JieLi",
        )
        self.assertEqual(
            git_mirrors.get("tuya/TuyaOpen-GigaDevice"),
            "https://gitee.com/tuya-open/TuyaOpen-GigaDevice",
        )
        self.assertEqual(
            git_mirrors.get("tuya/TuyaOpen-SiliconLabs"),
            "https://gitee.com/tuya-open/TuyaOpen-SiliconLabs",
        )
        self.assertEqual(
            git_mirrors.get("tuya/TuyaOpen-T9"),
            "https://gitee.com/tuya-open/TuyaOpen-T9",
        )
        self.assertEqual(
            git_mirrors.get("FreeRTOS/coreHTTP"),
            "https://gitee.com/tuya-open/coreHTTP",
        )
        self.assertEqual(
            git_mirrors.get("FreeRTOS/coreMQTT"),
            "https://gitee.com/tuya-open/coreMQTT",
        )
        self.assertEqual(
            git_mirrors.get("Mbed-TLS/mbedtls"),
            "https://gitee.com/tuya-open/mbedtls",
        )
        self.assertEqual(
            git_mirrors.get("nodejs/llhttp"),
            "https://gitee.com/tuya-open/llhttp",
        )

        pypi_mirrors = util_mirrors.get_pypi_mirrors()
        self.assertGreaterEqual(len(pypi_mirrors), 2)
        self.assertEqual(pypi_mirrors[0][1], "https://mirrors.aliyun.com/pypi/simple/")
        self.assertEqual(pypi_mirrors[1][1], "https://pypi.tuna.tsinghua.edu.cn/simple")

    def test_custom_mirrors_json_normalizes_urls_and_overrides_defaults(self):
        with tempfile.TemporaryDirectory() as tmp:
            cfg_path = os.path.join(tmp, "mirrors.json")
            with open(cfg_path, "w", encoding="utf-8") as f:
                json.dump(
                    {
                        "pypi": [
                            {"label": "Corp PyPI", "url": " https://pypi.corp.local/simple/ "}
                        ],
                        "git": {
                            "org/repo": "https://mirror.local/org/repo.git/",
                        },
                    },
                    f,
                )

            git_mirrors = util_mirrors.get_git_mirrors(cfg_path)
            self.assertEqual(git_mirrors, {"org/repo": "https://mirror.local/org/repo"})

            pypi_mirrors = util_mirrors.get_pypi_mirrors(cfg_path)
            self.assertEqual(pypi_mirrors, [("Corp PyPI", "https://pypi.corp.local/simple/")])

    def test_missing_or_corrupt_json_falls_back_to_builtin_defaults(self):
        with tempfile.TemporaryDirectory() as tmp:
            missing = os.path.join(tmp, "does_not_exist.json")
            self.assertIn("tuya/TuyaOpen-T5AI", util_mirrors.get_git_mirrors(missing))
            self.assertGreaterEqual(len(util_mirrors.get_pypi_mirrors(missing)), 2)

            corrupt = os.path.join(tmp, "corrupt.json")
            with open(corrupt, "w", encoding="utf-8") as f:
                f.write("{invalid json")
            self.assertIn("tuya/TuyaOpen-T5AI", util_mirrors.get_git_mirrors(corrupt))
            self.assertGreaterEqual(len(util_mirrors.get_pypi_mirrors(corrupt)), 2)


if __name__ == "__main__":
    unittest.main()
