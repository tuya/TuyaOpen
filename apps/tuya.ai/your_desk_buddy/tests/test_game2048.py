"""Exercise the game screen using the SDK's LVGL pointer and encoder drivers."""

from pathlib import Path
import subprocess
import tempfile
import unittest


class Game2048Test(unittest.TestCase):
    def test_controls(self):
        app = Path(__file__).resolve().parents[1]
        lvgl = app.parents[2] / "src/liblvgl/v9/lvgl"
        ui = app / "src/ui"
        flags = ["-DLV_USE_STDLIB_MALLOC=1", "-DLV_INDEV_REFR_PERIOD=20", "-DLV_USE_GIF=1"]
        with tempfile.TemporaryDirectory() as tmp:
            build = Path(tmp)
            subprocess.run(["cmake", "-S", lvgl, "-B", build, "-DLV_CONF_SKIP=ON",
                            "-DLV_CONF_BUILD_DISABLE_DEMOS=ON", "-DLV_CONF_BUILD_DISABLE_EXAMPLES=ON",
                            "-DCMAKE_C_FLAGS=" + " ".join(flags)], check=True, stdout=subprocess.DEVNULL)
            subprocess.run(["cmake", "--build", build, "--target", "lvgl", "-j4"],
                           check=True, stdout=subprocess.DEVNULL)
            # ui_app.h uses only the navigation declarations in this test.
            (build / "tuya_cloud_types.h").touch()
            binary = build / "game_test"
            subprocess.run(["cc", "-std=c11", "-Wall", "-Werror", "-ffunction-sections", "-fdata-sections",
                            "-Wl,--gc-sections", "-DLV_CONF_SKIP=1", *flags, "-I", build, "-I", lvgl,
                            "-I", ui, "-I", ui / "assets/generated", app / "tests/game2048_test.c",
                            ui / "components/ui_page_input.c", build / "lib/liblvgl.a", "-lm", "-o", binary],
                           check=True)
            subprocess.run([binary], check=True, timeout=10)


if __name__ == "__main__":
    unittest.main()
