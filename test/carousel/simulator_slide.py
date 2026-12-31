#!/usr/bin/env python3
"""Real SDL home carousel captures using isolated theme/recent/favorite files."""
import argparse
import os
from pathlib import Path
import struct
import subprocess
import tempfile
import re

from PIL import Image, ImageDraw

ROOT = Path(__file__).resolve().parents[2]
parser = argparse.ArgumentParser()
parser.add_argument("epub", type=Path, help="User-provided book used for tap/open validation")
parser.add_argument("--output", type=Path, default=Path("/tmp/inx-slide-simulator"))
parser.add_argument("--layout", type=int, choices=[1, 3, 4, 8, 9, 10], default=1,
                    help="1: 1x2; 3: full page; 4: equal 1x3; 8/9/10: top/middle/bottom 50%% row")
parser.add_argument("--rounding", type=int, choices=[0, 1, 2])
parser.add_argument("--front", action="store_true", help="Capture Slide Front instead of Slide")
parser.add_argument("--no-full-height", action="store_true", help="Use the 20 px inset instead of 10 px")
args = parser.parse_args()
args.output.mkdir(parents=True, exist_ok=True)

def string(value):
    data = value.encode()
    return struct.pack("<I", len(data)) + data

def theme():
    # Version 37. A recent carousel in the selected 50% row; remaining favorites.
    slot = args.layout - 8 if args.layout >= 8 else 0
    widgets = [10, 10, 0 if args.layout in [1, 3] else 10, 0]
    widgets[slot] = 1
    data = bytes([37, 1, 0]) + string("Slide") + bytes([args.layout])
    style = 4 if args.front else 3
    data += bytes(widgets) + bytes(8) + bytes([style, style, style, 0])
    data += bytes([1, 1, 1, 0]) + bytes(8) + bytes(32)
    data += bytes([1, 0, 0, 0]) + bytes([0 if args.no_full_height else 1] * 4) + bytes([1] * 4) + bytes(4)
    data += bytes(4) + bytes([1] * 4) + bytes([1] * 4)
    data += string("") * 16 + bytes(8) + bytes([128] * 8)
    return data + bytes([0]) + string("") + bytes([2, 0, 1, 2, 3, 0, 0])

def settings(rounding):
    # Version 1, first 20 settings only; the normal loader supplies later defaults.
    return (bytes([1, 20, 0, 0, 0, 0, 0]) + string("") + bytes([0])
            + string("") * 2 + bytes([0, 0, 0, 2]) + string("")
            + bytes([0] * 5 + [rounding]))

with tempfile.TemporaryDirectory(prefix="inx-slide-sd-") as directory:
    sd = Path(directory)
    for folder in [".system", ".metadata", "books"]:
        (sd / folder).mkdir()
    paths = [f"/books/Slide {i}.epub" for i in range(1, 6)]
    cpp = sd / "hash.cpp"
    cpp.write_text('#include <functional>\n#include <string>\n#include <iostream>\nint main(int argc,char**argv){for(int i=1;i<argc;++i)std::cout<<std::hash<std::string>{}(argv[i])<<"\\n";}\n')
    subprocess.run(["c++", "-std=c++17", str(cpp), "-o", str(sd / "hash")], check=True)
    hashes = subprocess.check_output([str(sd / "hash"), *paths], text=True).splitlines()
    recent = bytes([5, 5])
    favorites = bytes([2]) + struct.pack("<II", 6, 5)
    for i, (path, digest) in enumerate(zip(paths, hashes), 1):
        (sd / path.lstrip("/")).symlink_to(args.epub.resolve())
        cache = f"/.metadata/epub/{digest}"
        (sd / cache.lstrip("/")).mkdir(parents=True)
        # Deliberately different line-art covers make layer order/tilt visible.
        image = Image.new("RGB", (240, 360), "white")
        draw = ImageDraw.Draw(image)
        draw.rectangle((8, 8, 231, 351), outline="black", width=6)
        for row in range(40, 320, 24):
            draw.line((15, row, 225, row + (i - 3) * 7), fill="black", width=i + 1)
        draw.rectangle((65, 125, 175, 235), fill="white", outline="black", width=4)
        draw.text((89, 143), str(i), fill="black", font_size=72)
        image.save(sd / cache.lstrip("/") / "cover.jpg", quality=96)
        title = f"Slide {i}"
        recent += (string(path) + string(cache) + string(title) + string("Author")
                   + struct.pack("<f", i / 10) + string(cache + "/cover.jpg")
                   + string("") * 2 + struct.pack("<HHB", 240, 360, 1))
        favorites += string(path) + string(title) + string("Author") + struct.pack("<IB", i, 1)
    (sd / ".metadata/recent.bin").write_bytes(recent)
    (sd / ".metadata/books.bin").write_bytes(favorites)
    (sd / ".system/home_themes.bin").write_bytes(theme())
    rounds = range(3) if args.rounding is None else [args.rounding]
    target_y = {1: 0.32, 3: 0.5, 4: 0.25, 8: 0.32, 9: 0.55, 10: 0.77}[args.layout]
    for rounding in rounds:
        (sd / ".system/settings.bin").write_bytes(settings(rounding))
        env = {k: v for k, v in os.environ.items() if not k.startswith("CROSSPOINT_SIM_")}
        output = args.output.resolve()
        env.update(CROSSPOINT_SIM_SD=str(sd), CROSSPOINT_SIM_PROFILE_SLIDE='1',
                   CROSSPOINT_SIM_SCREENSHOTS=f"4000:{output}/rounding-{rounding}.bmp;6500:{output}/swiped-{rounding}.bmp",
                   CROSSPOINT_SIM_INPUT_SCRIPT=f"4500:SWIPE:0.85,{target_y},0.15,{target_y},250;7000:QUIT")
        with (output / f"rounding-{rounding}.log").open("w") as log:
            subprocess.run([str(ROOT / ".pio/build/simulator/program")], cwd=ROOT, env=env,
                           stdout=log, stderr=subprocess.STDOUT, check=True, timeout=30)
        for name in [f"rounding-{rounding}", f"swiped-{rounding}"]:
            with Image.open(output / (name + ".bmp")) as image:
                assert image.convert("L").getextrema() == (0, 255)
                image.save(output / (name + ".png"))
        assert (output / f"rounding-{rounding}.bmp").read_bytes() != (output / f"swiped-{rounding}.bmp").read_bytes()
        print(f"Rounding {rounding}: recent/favorite Slide, persisted theme, swipe captured", flush=True)
    for a, b in ([(0, 1), (0, 2), (1, 2)] if args.rounding is None else []):
        assert (output / f"rounding-{a}.bmp").read_bytes() != (output / f"rounding-{b}.bmp").read_bytes()
    # Use production geometry: tall cards can leave only a sliver of a neighbor.
    cards = {}
    for match in re.finditer(r'\[SLIDE-PREVIEW\] offset=(-?\d+) rect=(-?\d+),(-?\d+) (\d+)x(\d+) clip=(-?\d+),(-?\d+)\.\.(-?\d+),(-?\d+)',
                             (output / f'rounding-{rounding}.log').read_text()):
        values = list(map(int, match.groups()))
        cards[values[0]] = values[1:]
        if values[0] == 0:
            break
    left, center = cards[-1], cards[0]
    clip_left, clip_top, clip_right, clip_bottom = center[4:]
    visible_left = max(clip_left, left[0])
    visible_right = min(clip_right, left[0] + left[2], center[0])
    side_visible = visible_right - visible_left >= 4
    tapped = left if side_visible else center
    tap_x = (visible_left + visible_right) / 2 if side_visible else center[0] + center[2] / 2
    tap_y = tapped[1] + tapped[3] / 2
    with Image.open(output / f'rounding-{rounding}.png') as image:
        screen_width, screen_height = image.width / 2, image.height / 2
    gap_left, gap_right = max(clip_left, left[0] + left[2]), min(clip_right, center[0])
    gap_tap = (f"1500:TAP:{(gap_left + gap_right)/2/screen_width},{tap_y/screen_height};"
               if args.front and gap_right > gap_left else "")
    env.update(CROSSPOINT_SIM_SCREENSHOTS=f"6000:{output}/opened-side.bmp",
               CROSSPOINT_SIM_INPUT_SCRIPT=gap_tap + f"2500:TAP:{tap_x/screen_width},{tap_y/screen_height};7000:QUIT")
    with (output / "opened-side.log").open("w") as log:
        subprocess.run([str(ROOT / ".pio/build/simulator/program")], cwd=ROOT, env=env,
                       stdout=log, stderr=subprocess.STDOUT, check=True, timeout=30)
    open_log = (output / "opened-side.log").read_text()
    expected_index = 4 if side_visible else 0
    assert f"[RECENT-CAROUSEL] opening index={expected_index} path=/books/Slide {expected_index+1}.epub" in open_log
    assert open_log.count("[RECENT-CAROUSEL] opening") == 1, "Gap must not open a book"
    with Image.open(output / "opened-side.bmp") as image:
        image.save(output / "opened-side.png")
    print("Visible cover tap opened the correct book; gap stayed inactive", flush=True)
    print(output)
