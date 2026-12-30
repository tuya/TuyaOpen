#!/usr/bin/env python3
# coding=utf-8
#
# Unit tests for the non-exiting helpers in
# tools/cli_command/cli_config.py
#
# Run from the repo root:
#   python -m unittest tools.cli_command.tests.test_cli_config -v

import os
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch, MagicMock


class TestBoardPresets(unittest.TestCase):
    def setUp(self):
        import tools.cli_command.cli_config as cli
        self.cli = cli
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.root = Path(tmp.name)
        self.boards = self.root / "boards"
        self.platform = self.boards / "JIELI"
        self.board = self.platform / "Example"
        self.local = self.board / "config" / "Example.config"
        self.legacy = self.platform / "config" / "Example.config"
        self.app = self.root / "app" / "config"
        self.params = {"app_build_path": str(self.root / "app" / ".build"),
                       "boards_root": str(self.boards), "app_configs_path": str(self.app),
                       "app_default_config": str(self.root / "app" / "app_default.config")}
        for directory in (self.app, self.local.parent, self.legacy.parent):
            directory.mkdir(parents=True)
        (self.board / "Kconfig.choice").touch()
        self.local.write_text("CONFIG_BOARD_CHOICE_EXAMPLE=y\n")

    def test_discovery_is_shallow_and_opt_in(self):
        (self.platform / "common" / "config").mkdir(parents=True)
        (self.boards / "OTHER" / "config").mkdir(parents=True)
        self.assertCountEqual(self.cli.get_board_config_dir(self.boards),
                         list(map(str, [self.legacy.parent, self.local.parent, self.boards / "OTHER/config"])))

    def test_unrelated_board_name_does_not_block_discovery(self):
        self.board.rename(self.platform / "bad-name")
        self.assertIn(str(self.legacy.parent), self.cli.get_board_config_dir(self.boards))

    def test_app_overrides_board_in_diff_lookup(self):
        preferred = str(self.app / "Example.config")
        with patch.object(self.cli, "get_global_params", return_value=self.params), \
                patch.object(self.cli, "get_files_from_path", return_value=[preferred]):
            self.assertEqual(self.cli._resolve_config_path("Example"), preferred)

    def test_ambiguity_is_reported_before_clean(self):
        from click.testing import CliRunner
        self.legacy.touch()
        with patch.object(self.cli, "get_global_params", return_value=self.params), \
                patch.object(self.cli, "full_clean_project") as clean, \
                patch.object(self.cli, "get_logger", return_value=MagicMock()), \
                patch.object(self.cli, "get_files_from_path", return_value=[str(self.local), str(self.legacy)]):
            result = CliRunner().invoke(self.cli.config_choice_exec, ["-d", "-c", "Example"])
            self.assertNotEqual(result.exit_code, 0)
            self.assertIn(str(self.local), result.output)
            self.assertIn(str(self.legacy), result.output)
            clean.assert_not_called()

    def test_diff_rejects_duplicate_board_presets(self):
        self.legacy.touch()
        with patch.object(self.cli, "get_global_params", return_value=self.params), \
                patch.object(self.cli, "get_logger", return_value=MagicMock()):
            with self.assertRaisesRegex(self.cli.click.ClickException, "Ambiguous preset"):
                self.cli._resolve_config_path("Example")

    def test_failed_copy_does_not_reload_old_preset(self):
        from click.testing import CliRunner
        with patch.object(self.cli, "get_global_params", return_value=self.params), \
                patch.object(self.cli, "full_clean_project"), \
                patch.object(self.cli, "copy_file", return_value=False), \
                patch.object(self.cli, "init_using_config") as init:
            result = CliRunner().invoke(self.cli.config_choice_exec, ["-d", "-c", "Example"])
            self.assertIn("Failed to copy preset", result.output)
            self.assertNotEqual(result.exit_code, 0)
            init.assert_not_called()

    def test_choice_uses_local_preset(self):
        from click.testing import CliRunner
        with patch.object(self.cli, "get_global_params", return_value=self.params), \
                patch.object(self.cli, "full_clean_project") as clean, \
                patch.object(self.cli, "get_logger", return_value=MagicMock()), \
                patch.object(self.cli, "init_using_config") as init:
            result = CliRunner().invoke(self.cli.config_choice_exec, ["-d", "-c", "Example"])
            self.assertEqual(result.exit_code, 0, result.exception)
            clean.assert_called_once()
            init.assert_called_once_with(force=True)
            self.assertEqual(Path(self.params["app_default_config"]).read_bytes(), self.local.read_bytes())


class TestNormalizeSaveName(unittest.TestCase):

    def setUp(self):
        import tools.cli_command.cli_config as m
        self.normalize = m._normalize_save_name

    def test_appends_config_suffix(self):
        self.assertEqual(self.normalize("my_board"), "my_board.config")

    def test_keeps_existing_suffix(self):
        self.assertEqual(self.normalize("my_board.config"),
                         "my_board.config")

    def test_strips_whitespace(self):
        self.assertEqual(self.normalize("  my_board  "),
                         "my_board.config")

    def test_rejects_empty(self):
        self.assertEqual(self.normalize(""), "")
        self.assertEqual(self.normalize("   "), "")
        self.assertEqual(self.normalize(None), "")

    def test_rejects_forward_slash(self):
        self.assertEqual(self.normalize("a/b"), "")

    def test_rejects_backslash(self):
        self.assertEqual(self.normalize("a\\b"), "")

    def test_rejects_parent_traversal(self):
        self.assertEqual(self.normalize("../evil"), "")
        self.assertEqual(self.normalize(".."), "")


class TestInvalidateDerivedArtifacts(unittest.TestCase):
    '''
    tools/kconfiglib/CMakeLists.txt only regenerates using.cmake and
    tuya_kconfig.h when they are absent, so `config set` has to remove
    them. It must never remove using.config, which it just wrote.
    '''

    def setUp(self):
        import tools.cli_command.cli_config as m
        self.m = m

    def _run(self, build_path):
        params = {"app_build_path": build_path}
        with patch('tools.cli_command.cli_config.get_global_params',
                   return_value=params), \
             patch('tools.cli_command.cli_config.get_logger',
                   return_value=MagicMock()):
            return self.m._invalidate_derived_artifacts()

    def _make_tree(self, build_path):
        cache = os.path.join(build_path, "cache")
        include = os.path.join(build_path, "include")
        os.makedirs(cache)
        os.makedirs(include)
        paths = {
            "cmake": os.path.join(cache, "using.cmake"),
            "header": os.path.join(include, "tuya_kconfig.h"),
            "config": os.path.join(cache, "using.config"),
        }
        for path in paths.values():
            with open(path, 'w', encoding='utf-8') as f:
                f.write("placeholder\n")
        return paths

    def test_removes_using_cmake_and_header(self):
        with tempfile.TemporaryDirectory() as tmp:
            build_path = os.path.join(tmp, ".build")
            paths = self._make_tree(build_path)
            removed = self._run(build_path)
            self.assertFalse(os.path.exists(paths["cmake"]))
            self.assertFalse(os.path.exists(paths["header"]))
            self.assertEqual(sorted(removed),
                             sorted([paths["cmake"], paths["header"]]))

    def test_leaves_using_config_untouched(self):
        with tempfile.TemporaryDirectory() as tmp:
            build_path = os.path.join(tmp, ".build")
            paths = self._make_tree(build_path)
            self._run(build_path)
            self.assertTrue(os.path.exists(paths["config"]))

    def test_missing_files_is_not_an_error(self):
        with tempfile.TemporaryDirectory() as tmp:
            build_path = os.path.join(tmp, ".build")
            os.makedirs(build_path)
            self.assertEqual(self._run(build_path), [])

    def test_absent_build_dir_is_not_an_error(self):
        with tempfile.TemporaryDirectory() as tmp:
            build_path = os.path.join(tmp, "no_such_build")
            self.assertEqual(self._run(build_path), [])


class TestDerivedArtifactsList(unittest.TestCase):

    def test_matches_cmake_generated_files(self):
        '''
        Guard against the list drifting from
        tools/kconfiglib/CMakeLists.txt, which is what makes the
        invalidation necessary in the first place.
        '''
        import tools.cli_command.cli_config as m
        names = [parts[-1] for parts in m.DERIVED_ARTIFACTS]
        self.assertIn("using.cmake", names)
        self.assertIn("tuya_kconfig.h", names)


class TestConfigMenuResyncsUsingConfigMtime(unittest.TestCase):
    '''
    Regression test for the B11 follow-up: config_menu_exec must not
    leave app_default.config newer than using.config, or the very next
    init_using_config(force=False) call (e.g. from a plain `tos.py build`)
    would treat a menuconfig session as if the user had hand-edited
    app_default.config and pay for a needless full re-derive.
    '''

    def test_defconfig_runs_after_savedefconfig(self):
        import tools.cli_command.cli_config as m

        calls = []
        params = {
            "using_config": "using.config",
            "catalog_kconfig": "Catalog.Kconfig",
            "app_default_config": "app_default.config",
        }

        with patch('tools.cli_command.cli_config.full_clean_project'), \
             patch('tools.cli_command.cli_config.init_using_config'), \
             patch('tools.cli_command.cli_config.get_global_params',
                   return_value=params), \
             patch('tools.cli_command.cli_config.Kconfig'), \
             patch('tools.cli_command.cli_config.menuconfig'), \
             patch('tools.cli_command.cli_config._savedefconfig',
                   side_effect=lambda *a, **k: calls.append('savedefconfig')), \
             patch('tools.cli_command.cli_config._defconfig',
                   side_effect=lambda *a, **k: calls.append('defconfig')):
            with self.assertRaises(SystemExit):
                m.config_menu_exec.callback()

        self.assertEqual(
            calls, ['savedefconfig', 'defconfig'],
            "using.config must be re-derived AFTER app_default.config is "
            "written, or its mtime is left stale relative to "
            "app_default.config")


class TestNewestKconfigMtime(unittest.TestCase):

    def test_detects_modified_kconfig_in_tuyaopen_core(self):
        import time
        import tools.cli_command.cli_config as m

        with tempfile.TemporaryDirectory() as tmp:
            src_root = os.path.join(tmp, "src")
            core_root = os.path.join(tmp, "tuyaopen-core")
            os.makedirs(os.path.join(core_root, "iot-core"), exist_ok=True)
            os.makedirs(src_root, exist_ok=True)
            src_kconfig = os.path.join(src_root, "Kconfig")
            core_kconfig = os.path.join(core_root, "iot-core", "Kconfig")
            with open(src_kconfig, "w", encoding="utf-8") as f:
                f.write("# src\n")
            with open(core_kconfig, "w", encoding="utf-8") as f:
                f.write("# core\n")
            older = time.time() - 60
            newer = time.time() - 5
            os.utime(src_kconfig, (older, older))
            os.utime(core_kconfig, (newer, newer))

            newest = m._newest_kconfig_mtime(src_root, core_root)
            self.assertGreaterEqual(newest, newer - 1e-3)
            self.assertGreater(newest, older + 10)


if __name__ == "__main__":
    unittest.main()
