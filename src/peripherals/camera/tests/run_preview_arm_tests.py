"""Verify preview-only production ARM code and strict 32-bit PSRAM access.

Requires the configured your_chat_bot preview build, Unicorn and pyelftools.
"""
import argparse
import json
from pathlib import Path
import shlex
import subprocess
import tempfile
from elftools.elf.elffile import ELFFile
from unicorn import Uc, UC_ARCH_ARM, UC_MODE_THUMB, UC_HOOK_MEM_READ, UC_HOOK_MEM_WRITE
from unicorn.arm_const import UC_ARM_REG_SP, UC_ARM_REG_LR, UC_ARM_REG_R0, UC_ARM_REG_PC, UC_ARM_REG_C1_C0_2, UC_ARM_REG_FPEXC

ROOT = Path(__file__).resolve().parents[4]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--build', type=Path, required=True)
    build = parser.parse_args().build.resolve()
    commands = json.loads((build / 'compile_commands.json').read_text())
    entry = next(x for x in commands if x['file'].endswith('ai_ui_camera.c'))
    command = shlex.split(entry['command'].replace(chr(92), '/'))
    compiler, flags = command[0], command[1:command.index('-o')]
    camera = ROOT / 'src/peripherals/camera/tdl_camera/src'
    sources = [Path(__file__).with_name('preview_test.c'), camera / 'tdl_camera_frame.c',
               ROOT / 'src/ai_components/ai_ui/src/ai_ui_camera.c',
               ROOT / 'src/ai_components/ai_video/src/ai_video_input.c',
               ROOT / 'src/tal_image/src/tal_image_yuv422_to_rgb.c']
    with tempfile.TemporaryDirectory(prefix='camera-preview-arm-') as tmp:
        binary = Path(tmp) / 'preview.elf'
        subprocess.run([compiler, *flags, '-I' + str(camera), *map(str, sources),
                        '-nostartfiles', '--specs=nosys.specs', '-Wl,--gc-sections',
                        '-Wl,-e,test_main', '-Wl,-Ttext=0x10000', '-o', str(binary)], check=True)
        with binary.open('rb') as f:
            elf = ELFFile(f)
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

            cpu.hook_add(UC_HOOK_MEM_READ | UC_HOOK_MEM_WRITE, check_access, begin=0x90000000, end=0x903FFFFF)
            cpu.reg_write(UC_ARM_REG_SP, 0xF00000)
            cpu.reg_write(UC_ARM_REG_LR, 0x8001)
            cpu.reg_write(UC_ARM_REG_C1_C0_2, 0xF00000)
            cpu.reg_write(UC_ARM_REG_FPEXC, 0x40000000)
            cpu.emu_start(symbols['test_main'] | 1, 0x8000, count=10_000_000)
            assert cpu.reg_read(UC_ARM_REG_PC) == 0x8000, 'instruction budget exhausted'
            assert cpu.reg_read(UC_ARM_REG_R0) == 0, f"C test failed at line {cpu.reg_read(UC_ARM_REG_R0)}"
            print(f'PASS: device selection/retry, preview-only callbacks, disabled photos, padded YUYV/UYVY scaling, '
                  f'allocation/read failure cleanup; {accesses[0]} aligned 32-bit PSRAM accesses')


if __name__ == '__main__':
    main()
