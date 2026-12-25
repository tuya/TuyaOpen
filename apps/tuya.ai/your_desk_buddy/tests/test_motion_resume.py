"""Exercise sensor shutdown, wake and failed close recovery without hardware."""
from pathlib import Path
import subprocess
import tempfile
import unittest


class MotionResumeTest(unittest.TestCase):
    def test_resume(self):
        source = Path(__file__).with_name("motion_resume_test.c")
        with tempfile.TemporaryDirectory() as tmp:
            for header in ("tal_api.h", "tal_semaphore.h", "tdl_motion_manage.h"):
                Path(tmp, header).touch()
            binary = Path(tmp, "motion_resume")
            subprocess.run(["cc", "-std=c11", "-Wall", "-Werror", "-I", tmp, source, "-o", binary], check=True)
            subprocess.run([binary], check=True, timeout=10)


if __name__ == "__main__":
    unittest.main()
