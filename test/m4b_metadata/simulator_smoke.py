#!/usr/bin/env python3
"""Exercise the actual SDL UI with the supplied Project Hail Mary M4B.

Build first: pio run -e simulator
Run: python3 test/m4b_metadata/simulator_smoke.py /path/to/book.m4b [output-directory]
Requires a graphical desktop, SDL2, and Pillow. No converted audio or mock tags.
"""
import os
from pathlib import Path
import subprocess
import sys
import tempfile
from PIL import Image

root = Path(__file__).resolve().parents[2]
sample = Path(sys.argv[1]).resolve()
output = Path(sys.argv[2] if len(sys.argv) > 2 else '/tmp/inx-m4b-sim-artifacts').resolve()
output.mkdir(parents=True, exist_ok=True)
program = root / '.pio/build/simulator/program'
shots = {'player':1500, 'chapters':2700, 'chapter-selected':3800,
         'chapter-seek':4900, 'cover-tap':6500, 'last-chapters':15000}
actions = ['2000:TAP:0.5,0.98','3200:TAP:0.5,0.63','4300:BACK',
           '5500:TAP:0.5,0.2','8200:TAP:0.5,0.98']
actions += [f'{time}:SWIPE:0.5,0.9,0.5,0.5,250' for time in range(9200,14200,1000)]
actions += ['16300:QUIT']
def run(sd, log_name, variables):
    env = os.environ.copy()
    for name in ('CROSSPOINT_SIM_OPEN_BOOK','CROSSPOINT_SIM_OPEN_LIBRARY','CROSSPOINT_SIM_INPUT_SCRIPT','CROSSPOINT_SIM_SCREENSHOTS'):
        env.pop(name,None)
    env['CROSSPOINT_SIM_SD'] = str(sd)
    env.update(variables)
    log = output / log_name
    with log.open('w') as stream:
        subprocess.run([str(program)], cwd=root, env=env, stdout=stream,
                       stderr=subprocess.STDOUT, check=True, timeout=45)
    return log.read_text()
def populate(sd):
    (sd / 'books').mkdir()
    (sd / 'books' / sample.name).symlink_to(sample)
def convert(names):
    for name in names:
        image = Image.open(output / (name + '.bmp'))
        assert image.width > 0 and image.height > 0
        assert image.convert('L').getextrema() == (0,255), f'{name}: blank frame'
        image.save(output / (name + '.png'))
with tempfile.TemporaryDirectory(prefix='inx-m4b-ui-') as temp:
    sd=Path(temp); populate(sd)
    log=run(sd,'playback.log',{
        'CROSSPOINT_SIM_OPEN_BOOK':'/books/'+sample.name,
        'CROSSPOINT_SIM_INPUT_SCRIPT':';'.join(actions),
        'CROSSPOINT_SIM_SCREENSHOTS':';'.join(f'{time}:{output/name}.bmp' for name,time in shots.items())})
    for expected in ('chapters=30 artwork=59965','seek_ms=2224936','output=380x370'):
        assert expected in log, f'Missing live verification: {expected}'
    assert 'Activity: Home' not in log and 'Activity: Settings' not in log, 'Back leaked out of the player'
    assert not list(sd.rglob('toc.bin')), 'M4B generated a folder TOC'
    covers=list(sd.rglob('embedded-cover.jpg'))
    assert len(covers)==1 and covers[0].stat().st_size==59965
    assert Image.open(covers[0]).size==(500,500)
    convert(shots)
    from PIL import ImageChops
    before=Image.open(output/'player.png').convert('RGB')
    after=Image.open(output/'cover-tap.png').convert('RGB')
    cover=(0,0,before.width,int(before.height*0.55))
    assert ImageChops.difference(before.crop(cover),after.crop(cover)).getbbox() is None, 'Cover tap opened an overlay'
with tempfile.TemporaryDirectory(prefix='inx-m4b-library-ui-') as temp:
    sd=Path(temp); populate(sd)
    log=run(sd,'library.log',{
        'CROSSPOINT_SIM_OPEN_LIBRARY':'/books',
        'CROSSPOINT_SIM_INPUT_SCRIPT':'4500:QUIT',
        'CROSSPOINT_SIM_SCREENSHOTS':f'3500:{output}/library.bmp'})
    assert '[AUDIO][MP4] open' not in log, 'Library test unexpectedly opened playback'
    covers=list(sd.rglob('embedded-cover.jpg'))
    assert len(covers)==1 and covers[0].stat().st_size==59965, 'Cold library artwork missing'
    convert(['library'])
print('SDL verified: cold library cover, player cover, 30 embedded chapters, chapter-2 seek, inert cover taps, and drawer navigation.')
print('Screenshots:',output)
