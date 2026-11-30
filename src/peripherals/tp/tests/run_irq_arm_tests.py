"""Run production CST816X/TDL/LVGL input-port checks on ARM with mocked hardware."""
import argparse
import json
from pathlib import Path
import shlex
import subprocess
import tempfile
from elftools.elf.elffile import ELFFile
from unicorn import Uc, UC_ARCH_ARM, UC_MODE_THUMB
from unicorn.arm_const import UC_ARM_REG_SP, UC_ARM_REG_LR, UC_ARM_REG_R0, UC_ARM_REG_PC, UC_ARM_REG_C1_C0_2, UC_ARM_REG_FPEXC

ROOT = Path(__file__).resolve().parents[4]

def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--build', type=Path, required=True)
    build = parser.parse_args().build.resolve()
    commands = json.loads((build / 'compile_commands.json').read_text())
    entry = next(x for x in commands if x['file'].endswith('lv_port_indev.c'))
    command = shlex.split(entry['command'].replace(chr(92), '/'))
    compiler, flags = command[0], command[1:command.index('-o')]
    sources = [Path(__file__).with_name('irq_test.c'), ROOT / 'src/peripherals/tp/tdl_tp/src/tdl_tp_manage.c',
               ROOT / 'src/peripherals/tp/tdd_tp/src/i2c/tdd_tp_cst816x.c']
    with tempfile.TemporaryDirectory(prefix='touch-irq-arm-') as tmp:
        binary = Path(tmp) / 'irq.elf'
        subprocess.run([compiler, *flags, *map(str, sources), '-nostartfiles', '--specs=nosys.specs',
                        '-Wl,--gc-sections', '-Wl,-e,test_main', '-Wl,-Ttext=0x10000', '-o', str(binary)], check=True)
        with binary.open('rb') as f:
            elf = ELFFile(f)
            symbols = {s.name: s.entry.st_value for s in elf.get_section_by_name('.symtab').iter_symbols()}
            cpu = Uc(UC_ARCH_ARM, UC_MODE_THUMB)
            cpu.mem_map(0, 16 * 1024 * 1024)
            for segment in elf.iter_segments():
                if segment['p_type'] == 'PT_LOAD':
                    cpu.mem_write(segment['p_vaddr'], segment.data())
            cpu.reg_write(UC_ARM_REG_SP, 0xF00000)
            cpu.reg_write(UC_ARM_REG_LR, 0x8001)
            cpu.reg_write(UC_ARM_REG_C1_C0_2, 0xF00000)
            cpu.reg_write(UC_ARM_REG_FPEXC, 0x40000000)
            cpu.emu_start(symbols['test_main'] | 1, 0x8000, count=3_000_000)
            assert cpu.reg_read(UC_ARM_REG_PC) == 0x8000, 'instruction budget exhausted'
            assert cpu.reg_read(UC_ARM_REG_R0) == 0, f"C test failed at line {cpu.reg_read(UC_ARM_REG_R0)}"
            print('PASS: IRQ pulse latched, no I2C/LVGL in ISR, idle/hold cache, press/move/release, read error, close cleanup, polling fallback, IRQ setup failure')

if __name__ == '__main__':
    main()
