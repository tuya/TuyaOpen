"""Compare TJpgDec streaming scale with whole-frame decode. Requires cc and Pillow."""
from pathlib import Path
import subprocess
import tempfile
import unittest

from PIL import Image

ROOT = Path(__file__).resolve().parents[1]


class JpegRowsTest(unittest.TestCase):
    def test_rows(self):
        with tempfile.TemporaryDirectory() as temp:
            work = Path(temp)
            for name in ("tal_log", "tal_memory", "tal_mutex", "tuya_error_code", "tkl_memory"):
                (work / (name + ".h")).touch()
            (work / "tuya_cloud_types.h").write_text("""
#pragma once
#include <stdint.h>
#include <stddef.h>
typedef int OPERATE_RET;
typedef int bool_t;
typedef void *MUTEX_HANDLE;
enum {FALSE, TRUE};
enum {OPRT_OK, OPRT_INVALID_PARM, OPRT_MALLOC_FAILED, OPRT_COM_ERROR, OPRT_BUFFER_NOT_ENOUGH};
#define PR_ERR(...) ((void)0)
#define tal_mutex_create_init(p) (*(p) = (void *)1)
#define tal_mutex_lock(m) ((void)0)
#define tal_mutex_unlock(m) ((void)0)
#define ENABLE_PSRAM 1
void *Malloc(size_t);
void Free(void *);
void *tkl_system_psram_malloc(size_t);
void tkl_system_psram_free(void *);
void *tkl_system_psram_memcpy(void *, const void *, size_t);
""")
            exe = work / "test"
            subprocess.run(["cc", "-std=c11", "-O2", "-ffunction-sections", "-Wl,--gc-sections",
                            "-I", work, "-I", ROOT / "include", ROOT / "src/tal_image_scale.c",
                            ROOT / "src/tal_image_jpeg_codec.c", ROOT / "src/tjpgd/tjpgd.c",
                            ROOT / "tests/jpeg_rows_test.c", "-o", exe], check=True)
            for w, h in [(320, 240), (240, 320), (37, 29)]:
                im = Image.new("RGB", (w, h))
                im.putdata([((x * 17) % 256, (y * 11) % 256, (x ^ y) % 256)
                            for y in range(h) for x in range(w)])
                for sampling in (0, 1, 2):
                    with self.subTest(width=w, height=h, sampling=sampling):
                        im.save(work / "test.jpg", subsampling=sampling)
                        subprocess.run([exe, work / "test.jpg"], check=True)


if __name__ == "__main__":
    unittest.main()
