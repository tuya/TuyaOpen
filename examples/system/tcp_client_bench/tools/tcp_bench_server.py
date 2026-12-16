#!/usr/bin/env python3
"""TCP server for the board-as-client link benchmark."""

from __future__ import annotations

import argparse
import socket
import struct
import threading
import time

REQUEST_MAGIC = 0x434C424E
ACK_MAGIC = 0x4B434142
CONTROL_LEN = 29
MAX_TRANSFER = 4 * 1024 * 1024
HELLO = struct.Struct("<6I")
FINAL_ACK = struct.Struct("<I")


def recv_exact(sock: socket.socket, length: int) -> bytes:
    chunks = bytearray()
    while len(chunks) < length:
        block = sock.recv(length - len(chunks))
        if not block:
            raise ConnectionError(f"client closed at {len(chunks)}/{length} bytes")
        chunks.extend(block)
    return bytes(chunks)


def upload_byte(index: int, upload_bytes: int, upload_chunk: int) -> int:
    local = index % upload_chunk if index < upload_bytes else index - upload_bytes
    return (local * 31 + 7) & 0xFF


def run_download(conn: socket.socket, total: int, chunk: int, gap_ms: int, result: dict) -> None:
    pattern = bytes((index * 17 + 7) & 0xFF for index in range(4096))
    started = time.monotonic()
    try:
        remaining = total
        while remaining:
            count = min(remaining, chunk)
            conn.sendall(pattern[:count])
            result["sent"] += count
            remaining -= count
            if gap_ms:
                time.sleep(gap_ms / 1000.0)
    except BaseException as exc:  # noqa: BLE001 - report any transport failure
        result["error"] = f"{type(exc).__name__}: {exc}"
    finally:
        result["seconds"] = max(time.monotonic() - started, 1e-9)


def handle(conn: socket.socket, index: int, timeout_s: int) -> bool:
    conn.settimeout(timeout_s)
    hello = recv_exact(conn, HELLO.size)
    magic, mode, upload_bytes, download_bytes, upload_chunk, down_chunk = HELLO.unpack(hello)
    if (
        magic != REQUEST_MAGIC
        or mode not in (1, 2)
        or not 0 < upload_bytes <= MAX_TRANSFER
        or not 0 <= download_bytes <= MAX_TRANSFER
        or not 1 <= upload_chunk <= 4096
        or not 0 <= down_chunk <= 4096
        or (download_bytes > 0 and down_chunk == 0)
    ):
        print(
            f"hello[{index}]: invalid magic=0x{magic:08x} mode={mode} "
            f"up={upload_bytes} down={download_bytes} "
            f"up_chunk={upload_chunk} down_chunk={down_chunk}",
            flush=True,
        )
        raise ValueError("invalid client hello")
    mode_name = "full-duplex" if mode == 2 else "upload-only"
    print(
        f"accept[{index}]: mode={mode_name} upload={upload_bytes} "
        f"download={download_bytes} upload_chunk={upload_chunk}",
        flush=True,
    )
    conn.sendall(HELLO.pack(magic, mode, upload_bytes, download_bytes, upload_chunk, down_chunk))

    sender = {"sent": 0, "seconds": 1e-9, "error": ""}
    sender_thread = None
    if mode == 2 and download_bytes:
        sender_thread = threading.Thread(
            target=run_download,
            args=(conn, download_bytes, down_chunk, 128, sender),
            name="bench-download",
            daemon=True,
        )
        sender_thread.start()

    expected = upload_bytes + CONTROL_LEN
    received = 0
    mismatches = 0
    started = time.monotonic()
    last_report = started
    while received < expected:
        block = conn.recv(min(65536, expected - received))
        if not block:
            raise ConnectionError(f"client closed upload at {received}/{expected} bytes")
        for offset, value in enumerate(block):
            if value != upload_byte(received + offset, upload_bytes, upload_chunk):
                mismatches += 1
        received += len(block)
        now = time.monotonic()
        if now - last_report >= 5.0:
            elapsed_report = max(now - started, 1e-9)
            print(
                f"progress[{index}]: upload={received}/{expected} "
                f"download={sender['sent']}/{download_bytes} "
                f"up={received / elapsed_report / 1024:.2f}KiB/s",
                flush=True,
            )
            last_report = now
    elapsed = max(time.monotonic() - started, 1e-9)
    if sender_thread is not None:
        sender_thread.join(timeout_s)
        if sender_thread.is_alive():
            raise TimeoutError(f"download sender stuck at {sender['sent']}/{download_bytes}")

    conn.sendall(FINAL_ACK.pack(ACK_MAGIC))
    up_rate = received / elapsed
    ok = mismatches == 0 and received == expected
    print(
        f"upload[{index}]: bytes={received} mismatches={mismatches} "
        f"rate={up_rate:.0f}B/s {up_rate / 1024:.2f}KiB/s {up_rate * 8 / 1_000_000:.3f}Mbps",
        flush=True,
    )
    if sender_thread is not None:
        down_rate = sender["sent"] / max(sender["seconds"], 1e-9)
        print(
            f"download[{index}]: bytes={sender['sent']}/{download_bytes} "
            f"rate={down_rate:.0f}B/s {down_rate / 1024:.2f}KiB/s "
            f"{down_rate * 8 / 1_000_000:.3f}Mbps error={sender['error'] or 'none'}",
            flush=True,
        )
        ok = ok and sender["sent"] == download_bytes and not sender["error"]
    print(f"connection[{index}]: {'PASS' if ok else 'FAIL'}", flush=True)
    return ok


def parse_args() -> argparse.Namespace:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--listen", default="0.0.0.0")
    parser.add_argument("--port", type=int, default=9000)
    parser.add_argument("--timeout", type=int, default=300)
    parser.add_argument("--accept-timeout", type=int, default=120)
    return parser.parse_args()


def main() -> int:
    args = parse_args()
    results = [False] * 3
    workers = []

    def serve(conn, peer, index):
        with conn:
            conn.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)
            print(f"client[{index}]: {peer[0]}:{peer[1]}", flush=True)
            try:
                ok = handle(conn, index, args.timeout)
            except Exception as exc:  # noqa: BLE001 - benchmark reports all failures
                print(f"connection[{index}]: FAIL {type(exc).__name__}: {exc}", flush=True)
                ok = False
        results[index] = ok

    with socket.socket(socket.AF_INET, socket.SOCK_STREAM) as listener:
        listener.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
        listener.bind((args.listen, args.port))
        listener.listen(4)
        listener.settimeout(args.accept_timeout)
        print(f"tcp bench server listening on {args.listen}:{args.port}", flush=True)
        for index in range(3):
            try:
                conn, peer = listener.accept()
            except TimeoutError:
                print(f"accept[{index}]: timeout after {args.accept_timeout}s", flush=True)
                break

            worker = threading.Thread(target=serve, args=(conn, peer, index))
            worker.start()
            workers.append(worker)
    for worker in workers:
        worker.join()
    failures = results.count(False)
    print("SERVER RESULT: " + ("PASS" if failures == 0 else "FAIL"), flush=True)
    return 0 if failures == 0 else 1


if __name__ == "__main__":
    try:
        raise SystemExit(main())
    except KeyboardInterrupt:
        print("SERVER INTERRUPTED", flush=True)
        raise SystemExit(130)
