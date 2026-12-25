"""Exercise home swipes and temporary animations with LVGL pointer events."""

from pathlib import Path
import subprocess
import tempfile
import unittest


class HomeFacesTest(unittest.TestCase):
    def test_home_faces(self):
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
            (build / "tal_api.h").touch()
            fonts = ["vision_16", "sensor_20", "clock_bold_64", "zh_20"]
            flags.extend(f"-Dui_font_{font}=lv_font_montserrat_14" for font in fonts)
            (build / "tuya_cloud_types.h").touch()
            binary = build / "home_test"
            for options in ([], ["-DENABLE_DESK_BUDDY_ADC_CALIBRATION_DISPLAY=1"]):
                subprocess.run(["cc", "-std=c11", "-Wall", "-Werror", "-ffunction-sections", "-fdata-sections",
                                "-Wl,--gc-sections", "-DLV_CONF_SKIP=1", *flags, *options, "-I", build, "-I", lvgl,
                                "-I", ui, "-I", ui / "assets/generated", app / "tests/home_faces_test.c",
                                ui / "components/ui_page_input.c", build / "lib/liblvgl.a", "-lm", "-o", binary],
                               check=True)
                subprocess.run([binary], check=True, timeout=10)


if __name__ == "__main__":
    unittest.main()
