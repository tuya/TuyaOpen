"""Run the application camera lifecycle with a simulated clock and camera."""

from pathlib import Path
import subprocess
import tempfile
import unittest


class CameraPreviewTest(unittest.TestCase):
    def test_preview_recovery(self):
        source = Path(__file__).with_name("camera_preview_test.c")
        with tempfile.TemporaryDirectory() as tmp:
            # All simulated dependencies are provided by the C harness.
            for name in ("tal_api", "ai_user_event", "lvgl", "tuya_cloud_types", "ai_picture",
                         "ai_video_input", "ai_ui_camera", "tdl_camera_frame", "tkl_memory"):
                Path(tmp, name + ".h").touch()
            binary = Path(tmp, "camera_test")
            Path(tmp, "tal_dma2d.h").write_text(
                "#define DMA2D_DST_ADDR_ALIGN 32U\n#define DMA2D_DST_STRIDE_ALIGN 32U\n")
            for dma in (0, 1):
                with self.subTest(dma=dma):
                    subprocess.run(["cc", "-std=c11", "-Wall", "-Werror", f"-DENABLE_DMA2D={dma}",
                                    "-I", tmp, source, "-o", binary], check=True)
                    subprocess.run([binary], check=True, timeout=10)


if __name__ == "__main__":
    unittest.main()
