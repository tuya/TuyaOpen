"""Compile the real servo packet code with a fake UART. No physical motion."""
from pathlib import Path
import subprocess
import tempfile

def test_packets():
    root = Path(__file__).resolve().parents[1]
    with tempfile.TemporaryDirectory() as temp:
        d = Path(temp)
        (d / "driver").mkdir()
        for name in ["driver/uart.h", "esp_rom_sys.h", "tal_mutex.h", "tal_api.h"]:
            (d / name).touch()
        (d / "tuya_cloud_types.h").write_text("""
#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>
typedef int OPERATE_RET;
#define OPRT_OK 0
#define OPRT_COM_ERROR -1
#define OPRT_INVALID_PARM -2
""")
        subprocess.run(["cc", "-std=c11", "-I", temp, "-I", str(root),
                        str(root / "tests/servo_loopback.c"), "-o", str(d / "test")], check=True)
        subprocess.run([str(d / "test")], check=True)

if __name__ == "__main__":
    test_packets()
