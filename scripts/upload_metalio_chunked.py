#!/usr/bin/env python3
import os
import subprocess
import sys
import tempfile
from pathlib import Path


CHUNK_SIZE = 8 * 1024
RETRIES = 3


def esptool_path() -> str:
    return str(Path.home() / ".platformio" / "packages" / "tool-esptoolpy" / "esptool.py")


def run_flash(port: str, baud: str, address: int, payload: Path, before: str, after: str) -> None:
    command = [
        sys.executable,
        esptool_path(),
        "--chip", "esp32s31",
        "--port", port,
        "--baud", baud,
        "--before", before,
        "--after", after,
        "--no-stub",
        "write-flash",
        hex(address),
        str(payload),
    ]
    last_error = None
    for attempt in range(RETRIES):
        result = subprocess.run(command)
        if result.returncode == 0:
            return
        last_error = result.returncode
        if attempt + 1 < RETRIES:
            print(f"Chunk upload failed; retrying ({attempt + 2}/{RETRIES})", flush=True)
    raise SystemExit(last_error or 1)


def reset_device(port: str, baud: str) -> None:
    command = [
        sys.executable,
        esptool_path(),
        "--chip", "esp32s31",
        "--port", port,
        "--baud", baud,
        "--before", "no-reset",
        "--after", "hard-reset",
        "chip-id",
    ]
    result = subprocess.run(command)
    if result.returncode != 0:
        raise SystemExit(result.returncode)


def run_chunked_firmware_flash(port: str, baud: str, firmware: Path) -> None:
    chunks = []
    try:
        with firmware.open("rb") as source:
            offset = 0
            while True:
                data = source.read(CHUNK_SIZE)
                if not data:
                    break
                chunk = tempfile.NamedTemporaryFile(prefix="metalio-upload-", suffix=".bin", delete=False)
                chunk.write(data)
                chunk.close()
                chunk_path = Path(chunk.name)
                chunks.append(chunk_path)
                offset += len(data)

        command = [
            sys.executable,
            esptool_path(),
            "--chip", "esp32s31",
            "--port", port,
            "--baud", baud,
            "--before", "default-reset",
            "--after", "no-reset",
            "--no-compress",
            "write-flash",
        ]
        for index, chunk_path in enumerate(chunks):
            command.extend([hex(0x10000 + index * CHUNK_SIZE), str(chunk_path)])

        last_error = None
        for attempt in range(RETRIES):
            result = subprocess.run(command)
            if result.returncode == 0:
                return
            last_error = result.returncode
            if attempt + 1 < RETRIES:
                print(f"Chunked firmware upload failed; retrying ({attempt + 2}/{RETRIES})", flush=True)
        raise SystemExit(last_error or 1)
    finally:
        for chunk_path in chunks:
            chunk_path.unlink(missing_ok=True)


def main() -> int:
    if len(sys.argv) != 4:
        print("usage: upload_metalio_chunked.py PORT BAUD FIRMWARE", file=sys.stderr)
        return 2

    port, baud, firmware_arg = sys.argv[1:]
    firmware = Path(firmware_arg).resolve()
    build_dir = firmware.parent
    boot_app0 = Path.home() / ".platformio" / "packages" / "framework-arduinoespressif32" / "tools" / "partitions" / "boot_app0.bin"
    fixed = [
        (0x2000, build_dir / "bootloader.bin"),
        (0x8000, build_dir / "partitions.bin"),
        (0xE000, boot_app0),
    ]

    command = [
        sys.executable,
        esptool_path(),
        "--chip", "esp32s31",
        "--port", port,
        "--baud", baud,
        "--before", "default-reset",
        "--after", "hard-reset",
        "write-flash",
        "--no-compress",
    ]
    for address, payload in fixed:
        command.extend([hex(address), str(payload)])
    command.extend([hex(0x10000), str(firmware)])

    for attempt in range(RETRIES):
        result = subprocess.run(command)
        if result.returncode == 0:
            return 0
        if attempt + 1 < RETRIES:
            print(f"Metalio upload failed; retrying ({attempt + 2}/{RETRIES})", flush=True)
    return result.returncode


if __name__ == "__main__":
    raise SystemExit(main())
