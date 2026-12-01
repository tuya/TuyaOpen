#!/usr/bin/env python3
"""Host regression for the raw Opus player decoder."""

from pathlib import Path
import shutil
import subprocess
import sys
import tempfile


TESTS = Path(__file__).resolve().parent
PLAYER_ROOT = TESTS.parent
ROOT = PLAYER_ROOT.parents[1]
OPUS_ROOT = ROOT / "src/tuya_ai_service/thirdparty/opus/upstream"
CODEC_STUBS = ROOT / "src/tuya_ai_service/svc_ai_codec/tests/stubs"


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
        PLAYER_ROOT / "src/decoder/decoder_opus.c",
        TESTS / "test_decoder_opus_host.c",
    ]
    missing = [str(path) for path in required if not path.exists()]
    if missing:
        raise SystemExit("missing test input: " + ", ".join(missing))

    directory = Path(tempfile.mkdtemp(prefix="tuya-opus-decoder-test-"))
    executable = directory / "test_decoder_opus_host"
    try:
        command = [
            "gcc", "-std=c99", "-O2", "-w",
            "-DOPUS_BUILD", "-DFIXED_POINT", "-DDISABLE_FLOAT_API",
            "-DVAR_ARRAYS", "-DHAVE_LRINTF", '-DPACKAGE_VERSION="v1.3.1"',
            "-DENABLE_AI_PLAYER_DECODER_OPUS=1",
            "-DAI_PLAYER_DECODER_OPUS_FRAME_SIZE=40",
            "-DAI_PLAYER_DECODER_OPUS_KBPS=16",
            "-I" + str(TESTS / "stubs"),
            "-I" + str(CODEC_STUBS),
            "-I" + str(PLAYER_ROOT / "src/decoder"),
            "-I" + str(OPUS_ROOT / "include"),
            "-I" + str(OPUS_ROOT / "include/opus"),
            "-I" + str(OPUS_ROOT / "src"),
            "-I" + str(OPUS_ROOT / "celt"),
            "-I" + str(OPUS_ROOT / "silk"),
            "-I" + str(OPUS_ROOT / "silk/fixed"),
            str(TESTS / "test_decoder_opus_host.c"),
            str(PLAYER_ROOT / "src/decoder/decoder_opus.c"),
            *map(str, opus_sources()),
            "-lm", "-o", str(executable),
        ]
        print(f"Compiling raw Opus decoder test from {ROOT}")
        subprocess.run(command, check=True)
        subprocess.run([str(executable)], check=True)
    except Exception:
        print(f"Test artifact kept at {directory}", file=sys.stderr)
        raise
    shutil.rmtree(directory)


if __name__ == "__main__":
    main()
