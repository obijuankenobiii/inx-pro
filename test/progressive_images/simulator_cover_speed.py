#!/usr/bin/env python3
"""Verify one-time progressive-cover upgrade and warm baseline/cache redraws."""
import argparse
import os
from pathlib import Path
import re
import shutil
import subprocess
import tempfile

from PIL import Image, ImageChops, ImageStat

ROOT = Path(__file__).resolve().parents[2]
parser = argparse.ArgumentParser()
parser.add_argument('epub', type=Path)
parser.add_argument('--output', type=Path, default=Path('/tmp/inx-progressive-cover-speed'))
args = parser.parse_args()
args.output.mkdir(parents=True, exist_ok=True)
output = args.output.resolve()

with tempfile.TemporaryDirectory(prefix='cover-speed-sd-') as directory:
    sd = Path(directory)
    (sd / 'books').mkdir()
    book = '/books/' + args.epub.name
    (sd / book.lstrip('/')).symlink_to(args.epub.resolve())

    def run(name, seed=False):
        env = {k: v for k, v in os.environ.items() if not k.startswith('CROSSPOINT_SIM_')}
        env.update(CROSSPOINT_SIM_SD=str(sd), CROSSPOINT_SIM_INPUT_SCRIPT='7000:QUIT')
        if seed:
            env.update(CROSSPOINT_SIM_OPEN_BOOK=book, CROSSPOINT_SIM_EPUB_SPINE='3', CROSSPOINT_SIM_EPUB_PAGE='0')
        else:
            env.update(CROSSPOINT_SIM_OPEN_LIBRARY='/books',
                       CROSSPOINT_SIM_SCREENSHOTS=f'5500:{output}/{name}.bmp')
        with (output / (name + '.log')).open('w') as log:
            subprocess.run([str(ROOT / '.pio/build/simulator/program')], env=env, cwd=ROOT,
                           stdout=log, stderr=subprocess.STDOUT, check=True, timeout=40)
        text = (output / (name + '.log')).read_text()
        assert 'panic' not in text.lower() and 'AddressSanitizer' not in text
        if not seed:
            with Image.open(output / (name + '.bmp')) as image:
                assert image.convert('L').getextrema() == (0, 255)
                image.save(output / (name + '.png'))
        return text

    def remove_display_caches():
        shutil.rmtree(sd / '.system/cache', ignore_errors=True)
        for path in sd.rglob('*.idrc*'):
            path.unlink()

    run('seed', seed=True)
    folder = next(p for p in (sd / '.metadata/epub').iterdir() if (p / 'cover.jpg').exists())
    cover = Image.open(folder / 'cover.jpg').convert('L')
    assert Image.open(folder / 'cover.jpg').info.get('progressive'), 'Supply a book with a progressive JPEG cover'
    # Reproduce a pre-upgrade thumbnail that has permanently lost fine detail.
    cover.resize(((cover.width + 7)//8, (cover.height + 7)//8), Image.Resampling.BOX).resize(
        (480, 720), Image.Resampling.BILINEAR).save(folder / 'thumb.jpg', quality=90)
    (folder / 'thumb-detail-v1.jpg').unlink(missing_ok=True)
    remove_display_caches()
    cold = run('cold-upgrade')
    assert cold.count('[COVER-DETAIL] prepared=') == 1, 'Expected one lazy full-detail cover preparation'
    sharp_path = folder / 'thumb-detail-v1.jpg'
    with Image.open(sharp_path) as sharp:
        assert not sharp.info.get('progressive'), 'Prepared cover must use the fast baseline path'
        assert sharp.width <= 480 and sharp.height <= 720
        reference = cover.resize(sharp.size, Image.Resampling.BILINEAR)
        error = ImageStat.Stat(ImageChops.difference(sharp.convert('L'), reference)).mean[0]
        assert error < 10, f'Prepared thumbnail lost detail: mean luma error {error}'
        sharp.save(output / 'prepared-cover.png')
    remove_display_caches() # force a new decode at library size, retaining the sharp JPEG
    warm_decode = run('warm-jpeg')
    assert '[COVER-DETAIL] prepared=' not in warm_decode
    assert '[IMAGE][STB] decoded=' not in warm_decode, 'Warm cover must not decode the progressive original'
    warm_cache = run('warm-display-cache')
    assert '[COVER-DETAIL] prepared=' not in warm_cache and '[IMAGE][STB] decoded=' not in warm_cache
    # Baseline decoding is deterministic, as are later packed-pixel cache hits.
    a = Image.open(output / 'warm-jpeg.png').convert('RGB')
    b = Image.open(output / 'warm-display-cache.png').convert('RGB')
    assert ImageChops.difference(a.crop((0, 150, a.width, a.height)),
                                b.crop((0, 150, b.width, b.height))).getbbox() is None
    for name, log in [('cold', cold), ('warm JPEG', warm_decode), ('warm display cache', warm_cache)]:
        times = re.findall(r'\[LIBRARY\]\[THUMB-RENDER\].*?total=(\d+)us', log)
        print(name + ': thumbnail render times (simulator us)=' + ','.join(times), flush=True)
    print(f'One full-detail preparation; warm runs use zero progressive decodes; baseline/cache pixels match; JPEG mean error={error:.2f}')
    print(output)
