"""Exercise the album UI with LVGL and injected I/O errors."""

from pathlib import Path
import subprocess
import tempfile
import unittest


class AlbumActionsTest(unittest.TestCase):
    def test_album_actions(self):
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
            # The C harness provides deterministic storage, AI and SDK stubs.
            for header in ("tal_api", "tuya_cloud_types", "ai_picture", "ai_picture_input", "ai_audio_player",
                           "tuya_ai_agent", "tuya_ai_output", "desk_buddy_storage", "ai_user_event",
                           "image_album_thumb", "lv_vendor", "tkl_fs", "tkl_memory"):
                (build / f"{header}.h").touch()
            flags.append("-Dui_font_vision_16=lv_font_montserrat_14")
            binary = build / "album_test"
            subprocess.run(["cc", "-std=c11", "-Wall", "-Werror", "-ffunction-sections", "-fdata-sections",
                            "-Wl,--gc-sections", "-DLV_CONF_SKIP=1", *flags, "-I", build, "-I", lvgl,
                            "-I", ui, "-I", ui / "assets/generated", app / "tests/album_actions_test.c",
                            ui / "components/ui_page_input.c", build / "lib/liblvgl.a", "-lm", "-o", binary],
                           check=True)
            subprocess.run([binary], check=True, timeout=10)


if __name__ == "__main__":
    unittest.main()
