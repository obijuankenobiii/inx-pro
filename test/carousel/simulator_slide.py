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
parser.add_argument("--layout", type=int, choices=[1, 3, 4, *range(5, 20), *range(21, 31)], default=1,
                    help="1: 1x2; 3: full page; 4: equal 1x3; 8/9/10: top/middle/bottom 50%% row")
parser.add_argument("--choose-widget", action="store_true", help="Capture the full-width widget selector after opening the builder")
parser.add_argument("--builder-preview", action="store_true", help="Verify the layout builder uses outline previews without cover rasterization")
parser.add_argument("--rounding", type=int, choices=[0, 1, 2])
style_options = parser.add_mutually_exclusive_group()
style_options.add_argument("--front", action="store_true", help="Capture Slide Front instead of Slide")
style_options.add_argument("--stack", action="store_true", help="Capture Stack's right-hand front cover and left fan")
style_options.add_argument("--panorama", action="store_true", help="Capture Panorama's portrait covers and off-screen clipping")
parser.add_argument("--slot", type=int, choices=range(4), help="Row containing the Recent carousel")
parser.add_argument("--no-full-height", action="store_true", help="Use the 20 px inset instead of 10 px")
args = parser.parse_args()
args.output.mkdir(parents=True, exist_ok=True)
percentages = {
    1: [50, 50], 3: [100], 4: [33, 33, 34], 5: [40, 30, 30], 6: [30, 40, 30], 7: [30, 30, 40],
    8: [50, 25, 25], 9: [25, 50, 25], 10: [25, 25, 50],
    11: [40, 40, 20], 12: [40, 20, 40], 13: [20, 40, 40],
    14: [50, 30, 20], 15: [50, 20, 30], 16: [30, 50, 20], 17: [20, 50, 30],
    18: [30, 20, 50], 19: [20, 30, 50],
    21: [40, 20, 20, 20], 22: [20, 40, 20, 20], 23: [20, 20, 40, 20], 24: [20, 20, 20, 40],
    25: [30, 30, 20, 20], 26: [30, 20, 30, 20], 27: [30, 20, 20, 30],
    28: [20, 30, 30, 20], 29: [20, 30, 20, 30], 30: [20, 20, 30, 30],
}
slot = args.slot if args.slot is not None else args.layout - 8 if args.layout in [8, 9, 10] else 0
assert slot < len(percentages[args.layout]), 'Slot must exist in selected layout'

def string(value):
    data = value.encode()
    return struct.pack("<I", len(data)) + data

def theme():
    # Version 37. A recent carousel in the selected 50% row; remaining favorites.
    widgets = [10 if i < len(percentages[args.layout]) else 0 for i in range(4)]
    if args.layout == 3:
        widgets[1] = 10  # Full-page themes swipe between widget pages.
    widgets[slot] = 1
    data = bytes([37, 1, 0]) + string("Slide") + bytes([args.layout])
    style = 6 if args.panorama else 5 if args.stack else 4 if args.front else 3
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

def carousel_cards(log, row):
    groups, cards = [], {}
    for match in re.finditer(r'\[SLIDE-PREVIEW\] offset=(-?\d+) rect=(-?\d+),(-?\d+) (\d+)x(\d+) clip=(-?\d+),(-?\d+)\.\.(-?\d+),(-?\d+)', log):
        values = list(map(int, match.groups()))
        cards[values[0]] = values[1:]
        if values[0] == 0:
            groups.append(cards)
            cards = {}
    return groups[row]

with tempfile.TemporaryDirectory(prefix="inx-slide-sd-") as directory:
    sd = Path(directory)
    for folder in [".system", ".metadata", "books"]:
        (sd / folder).mkdir()
    book_count = 10 if args.stack else 5
    paths = [f"/books/Slide {i}.epub" for i in range(1, book_count + 1)]
    cpp = sd / "hash.cpp"
    cpp.write_text('#include <functional>\n#include <string>\n#include <iostream>\nint main(int argc,char**argv){for(int i=1;i<argc;++i)std::cout<<std::hash<std::string>{}(argv[i])<<"\\n";}\n')
    subprocess.run(["c++", "-std=c++17", str(cpp), "-o", str(sd / "hash")], check=True)
    hashes = subprocess.check_output([str(sd / "hash"), *paths], text=True).splitlines()
    recent = bytes([5, book_count])
    favorites = bytes([2]) + struct.pack("<II", 6, book_count)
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
    rows = percentages[args.layout]
    target_y = .10 + .80 * (sum(rows[:slot]) + rows[slot] / 2) / 100
    for rounding in rounds:
        (sd / ".system/settings.bin").write_bytes(settings(rounding))
        env = {k: v for k, v in os.environ.items() if not k.startswith("CROSSPOINT_SIM_")}
        output = args.output.resolve()
        if args.builder_preview:
            env.update(CROSSPOINT_SIM_SD=str(sd), CROSSPOINT_SIM_PROFILE_SLIDE='1',
                CROSSPOINT_SIM_INPUT_SCRIPT=';'.join(['1000:SWIPE:0.01,0.5,0.65,0.5,250',
                    '2000:TAP:0.2,0.374','3000:TAP:0.2,0.55','4000:TAP:0.2,0.17',
                    '5000:TAP:0.2,0.30','6000:TAP:0.3,0.54','7000:TAP:0.8,0.55',
                    *(['8000:TAP:0.5,0.3'] if args.choose_widget else []),'10000:QUIT']),
                CROSSPOINT_SIM_SCREENSHOTS=f'9000:{output}/builder-{rounding}.bmp')
            with (output / f'builder-{rounding}.log').open('w') as log:
                subprocess.run([str(ROOT / '.pio/build/simulator/program')], cwd=ROOT, env=env,
                               stdout=log, stderr=subprocess.STDOUT, check=True, timeout=30)
            log = (output / f'builder-{rounding}.log').read_text()
            assert '[SLIDE-PREVIEW]' in log, 'Home must exercise real cover composition before entering the builder'
            assert '[SIM] Subactivity: ThemePicker' in log, 'Theme editor did not open'
            editor = log.split('[SIM] Subactivity: ThemePicker', 1)[1]
            assert '[SLIDE-PREVIEW]' not in editor, 'Builder called the full bitmap compositor'
            assert '[IDC][WIDGETS]' not in editor, 'Builder decoded book covers'
            with Image.open(output / f'builder-{rounding}.bmp') as frame:
                frame.save(output / f'builder-{rounding}.png')
            print(f'Builder rounding {rounding}: real covers on Home, outline-only editor with no cover decode or bitmap compositor', flush=True)
            continue
        if args.slot is not None:
            env.update(CROSSPOINT_SIM_SD=str(sd), CROSSPOINT_SIM_PROFILE_SLIDE='1',
                       CROSSPOINT_SIM_INPUT_SCRIPT='1000:QUIT',
                       CROSSPOINT_SIM_SCREENSHOTS=f'800:{output}/geometry.bmp')
            with (output / 'geometry.log').open('w') as log:
                subprocess.run([str(ROOT / '.pio/build/simulator/program')], cwd=ROOT, env=env,
                               stdout=log, stderr=subprocess.STDOUT, check=True, timeout=30)
            center = carousel_cards((output / 'geometry.log').read_text(), slot)[0]
            with Image.open(output / 'geometry.bmp') as image:
                target_y = (center[1] + center[3] / 2) / (image.height / 2)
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
    if args.builder_preview:
        raise SystemExit(0)
    for a, b in ([(0, 1), (0, 2), (1, 2)] if args.rounding is None else []):
        assert (output / f"rounding-{a}.bmp").read_bytes() != (output / f"rounding-{b}.bmp").read_bytes()
    # Use production geometry: tall cards can leave only a sliver of a neighbor.
    cards = carousel_cards((output / f'rounding-{rounding}.log').read_text(), slot)
    if args.stack:
        assert 1 <= len(cards) <= min(6, book_count)
        assert set(cards) == set(range(1-len(cards), 1)), 'Stack must use distinct consecutive rear books'
        if len(cards) > 1:
            first, front = cards[min(cards)], cards[0]
            assert first[0] == front[4] + 20, 'Stack must start at the simulator global page inset'
            assert front[0] + front[2] == front[6] - 20, 'Stack must reach the far global page inset'
            assert all(cards[i][0] < cards[i+1][0] for i in range(1-len(cards), 0))
    if args.panorama or args.front:
        assert 1 <= len(cards) <= book_count
        ordered = sorted(cards.values(), key=lambda c: c[0])
        assert all(b[0] - a[0] - a[2] == 20 for a, b in zip(ordered, ordered[1:])), 'Panorama requires exact 20px gaps'
        assert abs(cards[0][3] * 2 - cards[0][2] * 3) <= 2, 'Selected face must remain portrait'
        if rows[slot] == 50:
            assert len(cards) == 3, '50% Panorama rows must show the selected cover and both neighbors'
            assert set(cards) == {-1, 0, 1}
            assert all(min(c[0] + c[2], c[6]) > max(c[0], c[4]) for c in cards.values()), 'Each neighbor must remain visible'
        if args.layout == 4 or rows[slot] == 30:
            assert len(cards) == 4, '30% and equal 1x3 rows require four covers'
            groups, tilts = [], {}
            for match in re.finditer(r'\[SLIDE-PREVIEW\] offset=(-?\d+).*?tilt=(-?\d+)',
                                     (output / f'rounding-{rounding}.log').read_text()):
                offset, tilt = map(int, match.groups())
                tilts[offset] = tilt
                if offset == 0:
                    groups.append(tilts)
                    tilts = {}
            assert groups[slot][-1] == groups[slot][0] == 0, 'Both middle covers must be flat'
            assert (groups[slot][-2] > 0) == (not args.front) and (groups[slot][1] < 0) == (not args.front), 'Only outer covers should tilt'
    outer = min(cards) if args.panorama or args.front else -1 if -1 in cards else 0
    left, center = cards[outer], cards[0]
    clip_left, clip_top, clip_right, clip_bottom = center[4:]
    visible_left = max(clip_left, left[0])
    visible_right = min(clip_right, left[0] + left[2], center[0])
    if args.panorama:
        following = [c[0] for c in cards.values() if c[0] > left[0]]
        if following:
            visible_right = min(visible_right, min(following))
    side_visible = visible_right - visible_left >= 4
    tapped = left if side_visible else center
    tap_x = (visible_left + visible_right) / 2 if side_visible else center[0] + center[2] / 2
    tap_y = tapped[1] + tapped[3] / 2
    with Image.open(output / f'rounding-{rounding}.png') as image:
        screen_width, screen_height = image.width / 2, image.height / 2
    near = cards.get(-1, center)
    gap_left, gap_right = max(clip_left, near[0] + near[2]), min(clip_right, center[0])
    gap_tap = (f"1500:TAP:{(gap_left + gap_right)/2/screen_width},{tap_y/screen_height};"
               if (args.front or args.panorama) and gap_right > gap_left else "")
    env.update(CROSSPOINT_SIM_SCREENSHOTS=f"6000:{output}/opened-side.bmp",
               CROSSPOINT_SIM_INPUT_SCRIPT=gap_tap + f"2500:TAP:{tap_x/screen_width},{tap_y/screen_height};7000:QUIT")
    with (output / "opened-side.log").open("w") as log:
        subprocess.run([str(ROOT / ".pio/build/simulator/program")], cwd=ROOT, env=env,
                       stdout=log, stderr=subprocess.STDOUT, check=True, timeout=30)
    open_log = (output / "opened-side.log").read_text()
    expected_index = (book_count + outer) % book_count if side_visible else 0
    assert f"[RECENT-CAROUSEL] opening index={expected_index} path=/books/Slide {expected_index+1}.epub" in open_log
    assert open_log.count("[RECENT-CAROUSEL] opening") == 1, "Gap must not open a book"
    with Image.open(output / "opened-side.bmp") as image:
        image.save(output / "opened-side.png")
    print("Visible cover tap opened the correct book; gap stayed inactive", flush=True)
    print(output)
