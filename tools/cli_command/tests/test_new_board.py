"""Board-local templates must not modify the platform's discovery rules."""

import shutil
import tempfile
import unittest
from pathlib import Path
from unittest.mock import patch

from click.testing import CliRunner

from tools.cli_command import cli_new


class TestBoardTemplates(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.root = Path(tmp.name) / "boards"
        self.platform = self.root / "JIELI"
        boards = Path(__file__).resolve().parents[3] / "boards"
        shutil.copytree(boards / "JIELI", self.platform)
        self.original = self.snapshot()

    def snapshot(self):
        return {p: p.read_bytes() for p in self.platform.rglob("*") if p.is_file()}

    def run_cli(self, *args, answers=None):
        with patch.object(cli_new, "get_global_params", return_value={"boards_root": str(self.root)}):
            return CliRunner().invoke(cli_new.new_board_exec, args, input=answers)

    def test_isolated_creation(self):
        for chip, template in (("wl82", "AC79_DevKitBoard"), ("wl83", "AC792N_Develop_Board")):
            name = "Lab_" + chip
            result = self.run_cli("--template", "JIELI/" + template, "--name", name)
            self.assertEqual(result.exit_code, 0, result.exception)
            board = self.platform / name
            flag = "BOARD_CHOICE_" + name.upper()
            self.assertIn("config " + flag, (board / "Kconfig.choice").read_text())
            config = (board / "Kconfig").read_text()
            self.assertIn("if " + flag, config)
            self.assertIn(f'default "{name}"', config)
            self.assertIn(f'default "{chip}"', config)
            self.assertIn("CONFIG_" + flag + "=y", (board / "config" / (name + ".config")).read_text())
            self.assertFalse((board / "board.template").exists())
            self.assertIn(f'bool "{name}"', (board / "Kconfig.choice").read_text())
            self.assertIn("if " + flag, (board / "Kconfig.spi").read_text())
            self.assertEqual({p.name for p in board.iterdir() if p.is_file()},
                             {p.name for p in (self.platform / template).iterdir() if p.name != "board.template"})
            tree = cli_new.Kconfig(str(self.platform / "Kconfig"), warn=False)
            tree.syms[flag].set_value(2)
            self.assertEqual(tree.syms["BOARD_CHOICE"].str_value, name)
            self.assertEqual(tree.syms["CHIP_CHOICE"].str_value, chip)
            for feature in ("WIFI", "BLUETOOTH", "UART", "FLASH", "GPIO", "ADC", "I2C"):
                self.assertEqual(tree.syms["ENABLE_" + feature].str_value, "y", feature)
        self.assertTrue(all(p.read_bytes() == b for p, b in self.original.items()))

    def test_template_file_list(self):
        source = self.platform / "AC79_DevKitBoard"
        marker = source / "board.template"
        files = marker.read_text()
        (source / "sensor_pins.h").write_text("// sensor\n")
        (source / "local.txt").touch()
        for invalid in ("../outside", "missing.h", "board.template"):
            marker.write_text(files + invalid + "\n")
            result = self.run_cli("--template", "JIELI/AC79_DevKitBoard", "--name", "Lab")
            self.assertNotEqual(result.exit_code, 0)
            self.assertFalse((self.platform / "Lab").exists())
        marker.write_text(files + "sensor_pins.h\n")
        result = self.run_cli("--template", "JIELI/AC79_DevKitBoard", "--name", "Lab")
        self.assertEqual(result.exit_code, 0, result.exception)
        self.assertTrue((self.platform / "Lab/sensor_pins.h").is_file())
        self.assertFalse((self.platform / "Lab/local.txt").exists())

    def test_interactive(self):
        result = self.run_cli(answers="1\n1\nExample\n")
        self.assertEqual(result.exit_code, 0, result.exception)
        self.assertTrue((self.platform / "Example/config/Example.config").is_file())

    def test_platform_without_templates(self):
        platform = self.root / "OTHER"
        platform.mkdir()
        (platform / "Kconfig").touch()
        template = self.root.parent / "template"
        template.mkdir()
        (template / "Kconfig").write_text('default "<board-name>"\n')
        params = {"boards_root": str(self.root), "board_template_root": str(template)}
        with patch.object(cli_new, "get_global_params", return_value=params):
            result = CliRunner().invoke(cli_new.new_board_exec, input="2\nDemo\n")
        self.assertEqual(result.exit_code, 0, result.exception)
        self.assertIn("BOARD_CHOICE_Demo", (platform / "Kconfig").read_text())
        self.assertIn('"Demo"', (platform / "Demo/Kconfig").read_text())

    def test_global_choice_collision(self):
        (self.root / "Kconfig").write_text("    config BOARD_CHOICE_JIELI\n", encoding="utf-8")
        other = self.root / "T5AI"
        other.mkdir()
        (other / "Kconfig.choice").write_text("config BOARD_CHOICE_T5AI\n", encoding="utf-8")
        for name in ("JIELI", "t5ai"):
            result = self.run_cli("--template", "JIELI/AC79_DevKitBoard", "--name", name)
            self.assertIn("already defined", result.output)
        self.assertEqual(self.original, self.snapshot())

    def test_invalid_targets(self):
        for template, name in (("AC79_DevKitBoard", "../escape"), ("AC792N_Develop_Board", "ac79_devkitboard"),
                               ("missing", "Example"), ("AC79_DevKitBoard", "Bad-Name"),
                               ("AC79_DevKitBoard", "clean"), ("AC79_DevKitBoard", "COM1")):
            result = self.run_cli("--template", "JIELI/" + template, "--name", name)
            self.assertNotEqual(result.exit_code, 0)
        self.assertEqual(self.original, self.snapshot())
