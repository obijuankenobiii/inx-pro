#!/usr/bin/env python3
"""Capture real EPUB cover/illustration rendering without modifying the source book."""
import argparse
import os
from pathlib import Path
import subprocess
import tempfile

from PIL import Image

ROOT = Path(__file__).resolve().parents[2]
parser = argparse.ArgumentParser()
parser.add_argument("epub", type=Path)
parser.add_argument("--spine", type=int, default=3,
                    help="Illustration spine; 3 is the Strange Pictures prologue")
parser.add_argument("--output", type=Path, default=Path("/tmp/inx-progressive-simulator"))
args = parser.parse_args()
args.output.mkdir(parents=True, exist_ok=True)
binary = ROOT / ".pio/build/simulator/program"
assert binary.exists(), "Build first: pio run -e simulator"
assert args.epub.is_file(), args.epub

with tempfile.TemporaryDirectory(prefix="inx-progressive-sd-") as directory:
    sd = Path(directory)
    (sd / "books").mkdir()
    (sd / "books/sample.epub").symlink_to(args.epub.resolve())
    for name, spine, quality in [("illustration-low", args.spine, 0),
                                  ("illustration-high", args.spine, 2),
                                  ("cover", 0, 2)]:
        capture = args.output.resolve() / (name + ".bmp")
        capture.unlink(missing_ok=True)
        env = {k: v for k, v in os.environ.items() if not k.startswith("CROSSPOINT_SIM_")}
        env.update(CROSSPOINT_SIM_SD=str(sd),
                   CROSSPOINT_SIM_OPEN_BOOK="/books/sample.epub",
                   CROSSPOINT_SIM_EPUB_SPINE=str(spine),
                   CROSSPOINT_SIM_EPUB_PAGE="0",
                   CROSSPOINT_SIM_IMAGE_QUALITY=str(quality),
                   CROSSPOINT_SIM_SCREENSHOTS=f"5500:{capture}",
                   CROSSPOINT_SIM_INPUT_SCRIPT="7000:QUIT")
        with (args.output / (name + ".log")).open("w") as log:
            subprocess.run([str(binary)], env=env, stdout=log, stderr=subprocess.STDOUT,
                           timeout=30, check=True)
        assert capture.exists(), f"No screenshot: {name}"
        with Image.open(capture) as image:
            assert image.convert("L").getextrema() == (0, 255), f"Blank frame: {name}"
            image.save(args.output / (name + ".png"))
        print(f"Captured {name}: {args.output / (name + '.png')}", flush=True)

print("Inspect the captures for fine lines and readable cover lettering; nonblank checks alone do not establish sharpness.")
