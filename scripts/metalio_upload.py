#!/usr/bin/env python3
"""Reliable chunked uploader for the Metalio ESP32-S31 USB loader.

The S31 ROM loader is reliable for small erase/write regions but can lose its
USB-Serial/JTAG connection when one write-flash command erases the whole app
partition. Keep each command's erase region bounded and reconnect between
chunks when the port drops.
"""

from __future__ import annotations

import argparse
import os
import subprocess
import sys
import tempfile
from pathlib import Path


CHUNK_SIZE = 0x40000  # 256 KiB; sector aligned and small enough for S31 USB.


def parse_args() -> argparse.Namespace:
    parser = argparse.ArgumentParser()
    parser.add_argument("--python", required=True)
    parser.add_argument("--esptool", required=True)
    parser.add_argument("--port", required=True)
    parser.add_argument("--baud", required=True, type=int)
    parser.add_argument("--bootloader", required=True, type=Path)
    parser.add_argument("--partitions", required=True, type=Path)
    parser.add_argument("--boot-app0", required=True, type=Path)
    parser.add_argument("--firmware", required=True, type=Path)
    return parser.parse_args()


def run_write(args: argparse.Namespace, address: int, image: Path, before: str, after: str) -> None:
    command = [
        args.python,
        args.esptool,
        "--chip", "esp32s31",
        "--port", args.port,
        "--baud", str(args.baud),
        "--before", before,
        "--after", after,
        "--no-stub",
        "write-flash",
        "--no-compress",
        "--flash-size", "16MB",
        hex(address),
        str(image),
    ]
    print(f"[metalio-upload] write address={hex(address)} bytes={image.stat().st_size} before={before}", flush=True)
    subprocess.run(command, check=True)


def write_with_retry(args: argparse.Namespace, address: int, image: Path, first: bool, final: bool) -> None:
    for attempt in range(1, 4):
        before = "usb-reset" if first and attempt == 1 else "usb-reset"
        after = "hard-reset" if final else "no-reset"
        try:
            run_write(args, address, image, before, after)
            return
        except subprocess.CalledProcessError as error:
            if attempt == 3:
                raise
            print(f"[metalio-upload] retry address={hex(address)} attempt={attempt + 1} code={error.returncode}", flush=True)


def main() -> int:
    args = parse_args()
    for path in (args.bootloader, args.partitions, args.boot_app0, args.firmware):
        if not path.is_file():
            raise FileNotFoundError(path)

    # Keep the three small boot images separate, matching PlatformIO's normal
    # upload layout and preserving the existing app0 selection behavior.
    write_with_retry(args, 0x2000, args.bootloader, first=True, final=False)
    write_with_retry(args, 0x8000, args.partitions, first=False, final=False)
    write_with_retry(args, 0xE000, args.boot_app0, first=False, final=False)

    firmware_size = args.firmware.stat().st_size
    with tempfile.TemporaryDirectory(prefix="metalio-flash-") as temp_dir:
        with args.firmware.open("rb") as source:
            offset = 0
            while offset < firmware_size:
                data = source.read(CHUNK_SIZE)
                if not data:
                    break
                chunk_path = Path(temp_dir) / f"chunk-{offset:08x}.bin"
                chunk_path.write_bytes(data)
                final = offset + len(data) >= firmware_size
                write_with_retry(args, 0x10000 + offset, chunk_path, first=False, final=final)
                offset += len(data)

    print(f"[metalio-upload] complete firmware_bytes={firmware_size}", flush=True)
    return 0


if __name__ == "__main__":
    try:
        raise SystemExit(main())
    except (FileNotFoundError, subprocess.CalledProcessError) as error:
        print(f"[metalio-upload] failed: {error}", file=sys.stderr, flush=True)
        raise SystemExit(1)
