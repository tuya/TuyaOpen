#!/usr/bin/env python3
"""Host regression for the TuyaOpen Opus encoder adapter."""

from pathlib import Path
import subprocess
import sys
import tempfile


TESTS = Path(__file__).resolve().parent
CODEC_ROOT = TESTS.parent
OPUS_ROOT = CODEC_ROOT.parent / "thirdparty" / "opus" / "upstream"
ROOT = TESTS.parents[3]


def opus_sources():
    excluded = {
        "analysis", "mlp", "mlp_data", "opus_compare", "opus_demo",
        "opus_custom_demo", "repacketizer_demo",
    }
    return sorted(
        path
        for directory in ("src", "celt", "silk", "silk/fixed")
        for path in (OPUS_ROOT / directory).glob("*.c")
        if path.stem not in excluded
    )


def main():
    required = [
        OPUS_ROOT / "src/opus_encoder.c",
        CODEC_ROOT / "src/tuya_ai_encoder_opus.c",
        TESTS / "test_encoder_opus_host.c",
    ]
    missing = [str(path) for path in required if not path.exists()]
    if missing:
        raise SystemExit("missing test input: " + ", ".join(missing))

    with tempfile.TemporaryDirectory(prefix="tuya-opus-encoder-test-") as directory:
        executable = Path(directory) / "test_encoder_opus_host"
        command = [
            "gcc", "-std=c99", "-O2", "-w",
            "-DOPUS_BUILD", "-DFIXED_POINT", "-DDISABLE_FLOAT_API",
            "-DVAR_ARRAYS", "-DHAVE_LRINTF", '-DPACKAGE_VERSION="v1.3.1"',
            "-I" + str(TESTS / "stubs"),
            "-I" + str(CODEC_ROOT / "include"),
            "-I" + str(OPUS_ROOT / "include"),
            "-I" + str(OPUS_ROOT / "include/opus"),
            "-I" + str(OPUS_ROOT / "src"),
            "-I" + str(OPUS_ROOT / "celt"),
            "-I" + str(OPUS_ROOT / "silk"),
            "-I" + str(OPUS_ROOT / "silk/fixed"),
            str(TESTS / "test_encoder_opus_host.c"),
            str(CODEC_ROOT / "src/tuya_ai_encoder_opus.c"),
            *map(str, opus_sources()),
            "-lm", "-o", str(executable),
        ]
        print(f"Compiling Opus adapter test from {ROOT}")
        subprocess.run(command, check=True)
        subprocess.run([str(executable)], check=True)


if __name__ == "__main__":
    main()
