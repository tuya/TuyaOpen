#!/usr/bin/env python3
"""Exercise the tcp_upload_bench firmware in upload-only or full-duplex mode.

The upload reader and optional paced download sender always run in separate
threads. A writer-then-reader test can fill the device TCP send buffer and make
a healthy path look hung.
"""

from __future__ import annotations

import argparse
import hashlib
import socket
import struct
import sys
import threading
import time
from dataclasses import dataclass

HEADER_MAGIC = 0x42454E43
REQUEST_MAGIC = 0x51524542
HEADER = struct.Struct("<5I")
REQUEST = struct.Struct("<5I")
PAYLOAD_CHUNK = 4096
MODE_UPLOAD_ONLY = 1
MODE_FULL_DUPLEX = 2


@dataclass
class SenderResult:
    sent: int = 0
    elapsed_s: float = 0.0
    error: str = ""


def make_stream(seed: int, length: int) -> bytes:
    return bytes(((index * seed) + 7) & 0xFF for index in range(length))


def expected_device_upload(upload_bytes: int, control_len: int, chunk_size: int) -> bytes:
    chunk = make_stream(31, chunk_size)
    parts = []
    remaining = upload_bytes
    while remaining:
        size = min(remaining, len(chunk))
        parts.append(chunk[:size])
        remaining -= size
    parts.append(chunk[:control_len])
    return b"".join(parts)


def checksum32(data: bytes, initial: int = 0) -> int:
    value = initial
    for byte in data:
        value = (value * 33 + byte) & 0xFFFFFFFF
    return value


def recv_exact(sock: socket.socket, length: int) -> bytes:
    chunks = bytearray()
    while len(chunks) < length:
        block = sock.recv(length - len(chunks))
        if not block:
            raise ConnectionError(f"peer closed after {len(chunks)}/{length} bytes")
        chunks.extend(block)
    return bytes(chunks)


def send_download(
    sock: socket.socket,
    down_bytes: int,
    chunk_size: int,
    gap_ms: float,
    started: threading.Event,
    result: SenderResult,
) -> None:
    pattern = make_stream(17, PAYLOAD_CHUNK)
    start = time.monotonic()
    started.set()
    try:
        remaining = down_bytes
        while remaining:
            size = min(remaining, chunk_size)
            sock.sendall(pattern[:size])
            result.sent += size
            remaining -= size
            if gap_ms:
                time.sleep(gap_ms / 1000.0)
    except BaseException as exc:
        result.error = f"{type(exc).__name__}: {exc}"
    finally:
        result.elapsed_s = time.monotonic() - start


def parse_args() -> argparse.Namespace:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("host", nargs="?", default="192.168.2.129")
    parser.add_argument("--port", type=int, default=9000)
    parser.add_argument("--mode", choices=("upload", "full"), default="upload",
                        help="upload: only device-to-host traffic; full: duplex")
    parser.add_argument("--download-bytes", type=int, default=1024 * 1024,
                        help="Downstream bytes in full-duplex mode")
    parser.add_argument("--down-chunk", type=int, default=1024)
    parser.add_argument("--gap-ms", type=float, default=128.0,
                        help="Delay after each download chunk; 128ms yields about 8KB/s")
    parser.add_argument("--upload-chunk", type=int, default=2048,
                        help="Synthetic audio frame size handed to tal_net_send")
    parser.add_argument("--upload-gap-ms", type=float, default=0.0,
                        help="Application delay after each uploaded frame")
    parser.add_argument("--read-stall-ms", type=float, default=0.0,
                        help="Pause host upload reads after the header to force TCP backlog")
    parser.add_argument("--socket-timeout", type=float, default=75.0,
                        help="Allowed receive stall before declaring failure")
    parser.add_argument("--wait-timeout", type=float, default=300.0)
    return parser.parse_args()


def main() -> int:
    args = parse_args()
    if not (1 <= args.down_chunk <= PAYLOAD_CHUNK):
        print(f"--down-chunk must be between 1 and {PAYLOAD_CHUNK}", file=sys.stderr)
        return 2
    if not (1 <= args.upload_chunk <= PAYLOAD_CHUNK):
        print(f"--upload-chunk must be between 1 and {PAYLOAD_CHUNK}", file=sys.stderr)
        return 2
    if args.upload_gap_ms < 0 or args.upload_gap_ms > 1000:
        print("--upload-gap-ms must be between 0 and 1000", file=sys.stderr)
        return 2
    if args.read_stall_ms < 0 or args.read_stall_ms > 5000:
        print("--read-stall-ms must be between 0 and 5000", file=sys.stderr)
        return 2

    full_duplex = args.mode == "full"
    download_bytes = args.download_bytes if full_duplex else 0
    if download_bytes < 0 or download_bytes > 4 * 1024 * 1024:
        print("--download-bytes must be between 0 and 4MiB", file=sys.stderr)
        return 2

    request = REQUEST.pack(
        REQUEST_MAGIC,
        MODE_FULL_DUPLEX if full_duplex else MODE_UPLOAD_ONLY,
        download_bytes,
        args.upload_chunk,
        int(args.upload_gap_ms),
    )

    with socket.create_connection((args.host, args.port), timeout=10.0) as sock:
        sock.settimeout(args.socket_timeout)
        sock.sendall(request)
        magic, upload_bytes, down_bytes, control_len, mode = HEADER.unpack(
            recv_exact(sock, HEADER.size)
        )
        if magic != HEADER_MAGIC:
            raise RuntimeError(f"bad header magic: 0x{magic:08x}")
        expected_mode = MODE_FULL_DUPLEX if full_duplex else MODE_UPLOAD_ONLY
        if mode != expected_mode or down_bytes != download_bytes:
            raise RuntimeError(
                f"mode mismatch: requested={expected_mode}/{download_bytes} "
                f"device={mode}/{down_bytes}"
            )
        print(
            f"header: mode={args.mode} upload={upload_bytes} download={down_bytes} "
            f"control={control_len} upload_chunk={args.upload_chunk} "
            f"upload_gap={args.upload_gap_ms:g}ms"
        )

        if args.read_stall_ms:
            print(f"read stall: {args.read_stall_ms:g}ms", flush=True)
            time.sleep(args.read_stall_ms / 1000.0)

        started = threading.Event()
        sender = SenderResult()
        sender_thread = None
        if full_duplex:
            sender_thread = threading.Thread(
                target=send_download,
                args=(sock, down_bytes, args.down_chunk, args.gap_ms, started, sender),
                name="download-sender",
                daemon=True,
            )
            sender_thread.start()
            if not started.wait(2.0):
                raise RuntimeError("download sender did not start")

        expected = expected_device_upload(upload_bytes, control_len, args.upload_chunk)
        received = bytearray()
        started_at = time.monotonic()
        deadline = started_at + args.wait_timeout
        mismatches = 0
        last_report = started_at

        while len(received) < len(expected):
            if time.monotonic() >= deadline:
                raise TimeoutError(
                    f"upload receive timed out at {len(received)}/{len(expected)} bytes"
                )
            block = sock.recv(min(65536, len(expected) - len(received)))
            if not block:
                raise ConnectionError(
                    f"peer closed upload at {len(received)}/{len(expected)} bytes"
                )
            offset = len(received)
            received.extend(block)
            for index, byte in enumerate(block):
                if byte != expected[offset + index]:
                    mismatches += 1
            now = time.monotonic()
            if now - last_report >= 5.0:
                elapsed = max(now - started_at, 1e-9)
                print(
                    f"upload: {len(received)}/{len(expected)} bytes "
                    f"({len(received) / elapsed:.0f}B/s), "
                    f"download={sender.sent}/{down_bytes}",
                    flush=True,
                )
                last_report = now

        if sender_thread is not None:
            sender_thread.join(timeout=max(0.0, args.wait_timeout - (time.monotonic() - started_at)))
            if sender_thread.is_alive():
                raise TimeoutError(f"download sender stuck at {sender.sent}/{down_bytes} bytes")

        elapsed = max(time.monotonic() - started_at, 1e-9)
        down_pattern = make_stream(17, PAYLOAD_CHUNK)
        expected_down = (down_pattern * ((down_bytes + PAYLOAD_CHUNK - 1) // PAYLOAD_CHUNK))[:down_bytes]
        print(
            f"upload: bytes={len(received)} sha256={hashlib.sha256(received).hexdigest()} "
            f"mismatches={mismatches} rate={len(received) / elapsed:.0f}B/s"
        )
        if full_duplex:
            print(
                f"download: bytes={sender.sent}/{down_bytes} "
                f"rate={sender.sent / max(sender.elapsed_s, 1e-9):.0f}B/s "
                f"checksum={checksum32(expected_down):08x} error={sender.error or 'none'}"
            )

        if mismatches or len(received) != len(expected):
            return 1
        if full_duplex and (sender.sent != down_bytes or sender.error):
            return 1
        print(f"{args.mode} PASS")
        return 0


if __name__ == "__main__":
    try:
        raise SystemExit(main())
    except (ConnectionError, OSError, RuntimeError, TimeoutError) as exc:
        print(f"FAIL: {exc}", file=sys.stderr)
        raise SystemExit(1)
