"""Run production ARM frame/encoder code on a host with Unicorn and Pillow.

Requires a configured ARM application build and its liblibjpegturbo.a.
Example:
  python run_arm_tests.py --build apps/tuya.ai/your_chat_bot/.build

Install test-only dependencies separately; they are not SDK runtime dependencies.
"""
import argparse
import io
import json
from pathlib import Path
import shlex
import subprocess
import tempfile

from elftools.elf.elffile import ELFFile
from PIL import Image
from unicorn import Uc, UC_ARCH_ARM, UC_MODE_THUMB, UC_HOOK_MEM_READ, UC_HOOK_MEM_WRITE
from unicorn.arm_const import UC_ARM_REG_SP, UC_ARM_REG_LR, UC_ARM_REG_R0, UC_ARM_REG_C1_C0_2, UC_ARM_REG_FPEXC, UC_ARM_REG_PC

ROOT = Path(__file__).resolve().parents[4]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--build', type=Path, required=True)
    args = parser.parse_args()
    build = args.build.resolve()
    commands = json.loads((build / 'compile_commands.json').read_text())
    entry = next(item for item in commands if item['file'].endswith('tdl_camera_frame.c'))
    command = shlex.split(entry['command'].replace(chr(92), '/'))
    compiler = command[0]
    flags = command[1:command.index('-o')]
    harness = Path(__file__).with_name('frame_encode_test.c')
    camera_src = harness.parent.parent / 'tdl_camera/src'
    with tempfile.TemporaryDirectory(prefix='camera-arm-') as tmp:
        executable = Path(tmp) / 'test.elf'
        subprocess.run([compiler, *flags, '-I' + str(camera_src), str(harness),
                        str(camera_src / 'tdl_camera_frame.c'),
                        str(ROOT / 'src/tal_image/src/tal_image_jpeg_encode.c'),
                        str(build / 'lib/liblibjpegturbo.a'),
                        '-nostartfiles', '--specs=nosys.specs', '-Wl,--gc-sections',
                        '-Wl,-e,test_main', '-Wl,-Ttext=0x10000', '-o', str(executable)], check=True)
        with executable.open('rb') as stream:
            elf = ELFFile(stream)
            symbols = {s.name: s.entry.st_value for s in elf.get_section_by_name('.symtab').iter_symbols()}
            cpu = Uc(UC_ARCH_ARM, UC_MODE_THUMB)
            cpu.mem_map(0, 16 * 1024 * 1024)
            cpu.mem_map(0x90000000, 4 * 1024 * 1024)
            for segment in elf.iter_segments():
                if segment['p_type'] == 'PT_LOAD':
                    cpu.mem_write(segment['p_vaddr'], segment.data())
            accesses = [0]

            def check_access(uc, access, address, size, value, data):
                assert size == 4 and address % 4 == 0, (hex(address), size)
                accesses[0] += 1

            cpu.hook_add(UC_HOOK_MEM_READ | UC_HOOK_MEM_WRITE, check_access,
                         begin=0x90000000, end=0x903fffff)
            cpu.reg_write(UC_ARM_REG_SP, 0xf00000)
            cpu.reg_write(UC_ARM_REG_LR, 0x8001)
            cpu.reg_write(UC_ARM_REG_C1_C0_2, 0xf00000)
            cpu.reg_write(UC_ARM_REG_FPEXC, 0x40000000)
            cpu.emu_start(symbols['test_main'] | 1, 0x8000, count=500_000_000)
            assert cpu.reg_read(UC_ARM_REG_PC) == 0x8000, 'instruction budget exhausted'
            result = cpu.reg_read(UC_ARM_REG_R0)
            assert result == 0, f'C test failed at line {result}'
            lengths = cpu.mem_read(symbols['jpeg_lengths'], 20)
            encoded = []
            for index in range(5):
                length = int.from_bytes(lengths[index * 4:index * 4 + 4], 'little')
                data = bytes(cpu.mem_read(symbols['jpeg_result'] + index * 65536, length))
                image = Image.open(io.BytesIO(data)).convert('RGB')
                if index >= 3:
                    w, h = image.size
                    assert (w, h) == ((320, 240) if index == 3 else (240, 320))
                    expected = (90, 40, 190, 140) if index == 3 else (140, 40, 190, 90)
                    corners = [(8, 8), (w - 9, 8), (8, h - 9), (w - 9, h - 9)]
                    yuv = image.convert('YCbCr')
                    for point, luma in zip(corners, expected):
                        pixel = yuv.getpixel(point)
                        assert all(abs(a - b) <= 5 for a, b in zip(pixel, (luma, 110, 145))), (point, pixel)
                    continue
                assert image.size == ((320, 240) if index == 2 else (18, 9))
                pixel = image.getpixel((image.width - 1, image.height - 1))
                assert all(abs(a - b) <= 5 for a, b in zip(pixel, (173, 79, 15))), pixel
                encoded.append(data)
            assert encoded[0] == encoded[1], 'UYVY and YUYV colors differ'
            print(f'PASS: frame boundaries, copy, failure cleanup, JPEG decode (18x9/320x240), mirror, rotation, byte orders, latest-frame ownership; '
                  f'{accesses[0]} aligned 32-bit PSRAM accesses')


if __name__ == '__main__':
    main()
