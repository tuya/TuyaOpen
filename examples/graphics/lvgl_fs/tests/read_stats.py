"""Read completed lvgl_fs windows over SWD without halting the running target."""
import argparse
import csv
from pathlib import Path
import re
import subprocess
import sys
import time

from pyocd.core.helpers import ConnectHelper

PROJECT = Path(__file__).resolve().parents[1]
FIELDS = ('clip elapsed_ms frames renders decode_us convert_us flush_us wait_us '
          'bytes flushes io_wait_ms reads heap psram errors total_frames').split()


def addresses(elf):
    output = subprocess.check_output(['arm-none-eabi-nm', '-S', elf], text=True)
    found = {}
    for line in output.splitlines():
        parts = line.split()
        if len(parts) == 4 and parts[-1] in ('profile', 'playback', 'history'):
            found[parts[-1]] = (int(parts[0], 16), int(parts[1], 16))
    if (len(found) != 3 or found['playback'][1] != 20 or found['profile'][1] != 24
            or found['history'][1] % (4 * len(FIELDS))):
        raise ValueError('Expected the matching lvgl_fs ELF')
    return found


def snapshot(target, symbols):
    base, size = symbols['history']
    stride = len(FIELDS) * 4
    slots = size // stride
    state, clip, done, checked, errors = target.read_memory_block32(symbols['playback'][0], 5)
    profile = target.read_memory_block32(symbols['profile'][0], 6)
    fault = target.read32(0xe000ed28)
    print(f'state={state} clip={clip} completed={done} checked={checked} errors={errors} '
          f'current_frames={profile[2]} decode_errors={profile[5]} CFSR={fault:#x}', file=sys.stderr)
    if state != 7 or fault or errors or profile[5]:
        raise RuntimeError('Target failed startup or playback')
    rows = []
    for seq in range(max(0, done - slots), done):
        values = target.read_memory_block32(base + (seq % slots) * stride, len(FIELDS))
        rows.append((seq, dict(zip(FIELDS, values))))
    # A clip can finish while reading. Only slots overwritten since the
    # first snapshot are suspect. Leave out the next slot being published.
    after = target.read32(symbols['playback'][0] + 8)
    if after < done or after - done >= slots:
        raise RuntimeError('History changed during snapshot. Repeat the read.')
    return [(seq, row) for seq, row in rows if seq > after - slots]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--probe', required=True)
    parser.add_argument('--elf', type=Path, default=PROJECT / '.build/gd32h77x/firmware.elf')
    parser.add_argument('--reset', action='store_true', help='restart after flashing, discards history')
    args = parser.parse_args()
    names = re.findall(r'F:/extflash/animations/([^"]+\.gif)', (PROJECT / 'src/example_lvgl_fs.c').read_text())
    symbols = addresses(args.elf)
    with ConnectHelper.session_with_chosen_probe(
            unique_id=args.probe, target_override='cortex_m', connect_mode='attach',
            resume_on_disconnect=False, auto_unlock=False, dap_swj_use_dormant=True,
            frequency=1000000, blocking=False) as session:
        target = session.target
        if args.reset:
            target.reset(target.ResetType.SYSRESETREQ)
            target.resume()
            time.sleep(5)
        rows = snapshot(target, symbols)
    writer = csv.writer(sys.stdout)
    writer.writerow(['sequence', 'gif', *FIELDS, 'fps', 'decode_ms', 'convert_ms', 'flush_ms', 'KiB'])
    for seq, row in rows:
        n = row['frames']
        timing = [row['decode_us'], row['convert_us'], row['flush_us'] + row['wait_us']]
        averages = [round(v / (1000 * n), 3) for v in timing] if n else ['', '', '']
        writer.writerow([seq, names[row['clip']], *row.values(), round(n * 1000 / row['elapsed_ms'], 3),
                         *averages, round(row['bytes'] / (1024 * n), 3) if n else ''])


if __name__ == '__main__':
    main()
