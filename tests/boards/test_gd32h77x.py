"""Check TuyaOpen board wiring and example presets independently of platform unit tests."""

from pathlib import Path
import unittest


ROOT = Path(__file__).resolve().parents[2]
BOARDS = ROOT / "boards/GD32H77X"


class BoardConfigTests(unittest.TestCase):
    def test_desk_buddy_console(self):
        board = "GD32H77EI_DESK_BUDDY"
        config = (BOARDS / board / "platform_config/gd32h77x.config").read_text(encoding="utf-8")
        for setting in (
            "CONFIG_ENABLE_GD32H77X_CONSOLE_UART_USART0=y",
            "CONFIG_ENABLE_GD32H77X_CONSOLE_GPIO_PORT_F=y",
            "CONFIG_GD32H77X_CONSOLE_TX_PIN_NUMBER=4",
            "CONFIG_GD32H77X_CONSOLE_RX_PIN_NUMBER=5",
            "CONFIG_GD32H77X_CONSOLE_AF_NUMBER=4",
        ):
            self.assertIn(setting, config.splitlines())
        preset = (BOARDS / "config" / f"{board}.config").read_text(encoding="utf-8")
        self.assertIn("CONFIG_SERIAL_CLI_STACK_SIZE=12288", preset.splitlines())

    def test_psram_probe(self):
        config = ROOT / "examples/system/psram/config"
        presets = list(config.glob("GD32H77*.config"))
        self.assertTrue(presets)
        for preset in presets:
            with self.subTest(preset=preset.name):
                self.assertIn("CONFIG_ENABLE_PSRAM=y", preset.read_text(encoding="utf-8").splitlines())


if __name__ == "__main__":
    unittest.main()
