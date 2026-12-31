#!/usr/bin/env python3
"""Capture real Home widgets from isolated persisted daily/per-book records (not preview sample data)."""
import argparse
from datetime import date, timedelta
from pathlib import Path
import os
import struct
import subprocess
import tempfile
from PIL import Image
ROOT = Path(__file__).resolve().parents[2]
parser = argparse.ArgumentParser()
parser.add_argument('--picker', action='store_true', help='Also exercise Style selection, save and restart through the real UI')
parser.add_argument('--output', type=Path, default=Path('/tmp/inx-statistics-widgets'))
args = parser.parse_args() if __name__ == "__main__" else parser.parse_args([])
args.output.mkdir(parents=True, exist_ok=True)
def string(value):
    text = value.encode()
    return struct.pack('<I', len(text)) + text

def theme(styles, layout=1, summary=1, version=38):
    # Mirrors HomeTheme's versioned byte layout, including all fields after the new style array.
    data = bytes([version, 1, 0]) + string('Statistics') + bytes([layout])
    data += bytes([17]*4) + bytes([1]*4) + bytes(4)
    data += bytes([1 if style == 1 else 0 for style in styles]) # Legacy Line migration.
    data += bytes(12) + bytes(32)
    data += bytes([1]*4) + bytes(4) + bytes([summary]*4)
    if version >= 38:
        data += bytes(styles)
    data += bytes(4) + bytes(4) + bytes([1]*4) + bytes([1]*4)
    data += string('') * 16 + bytes(8) + bytes([128]*8)
    return data + bytes([0]) + string('') + bytes([2, 0, 1, 2, 3, 0, 0])

def seed(sd):
    (sd/'.system').mkdir()
    last = date(2026,12,27) # Sunday: all seven bars can be tested without a host hardware RTC.
    history = []
    for age in range(56):
        day = int((last-timedelta(days=age)).strftime('%Y%m%d'))
        minutes = [18,32,28,40,26,12,6,14,10,20,0,8,22,16][age%14]
        history.append((day, minutes*60000))
    history.reverse()
    data = struct.pack('<II6II', 0x53544154,3,4,1,sum(t for _,t in history),1200,20,60,len(history))
    data += b''.join(struct.pack('<II', *entry) for entry in history)
    (sd/'.system/statistics.bin').write_bytes(data)
    books = []
    for i, (title, minutes) in enumerate([('Strange Pictures',64),('The Butterfly Garden',48),('I Am Malala',30),('A very long book title that must fit in the available space',20)]):
        cache=f'/.metadata/epub/{i+100}'
        path=sd/cache.lstrip('/')
        path.mkdir(parents=True)
        stats=struct.pack('<IIIIII f HH II',0x53544154,2,minutes*60000,100,4,0,25.,1,1,60000,4)
        stats+=string(f'/books/{title}.epub')+string(title)+string('Author')
        (path/'statistics.bin').write_bytes(stats)
        books.append(struct.pack('<II',20261227,minutes*60000)+string(cache))
    (sd/'.system/reading_history_books.bin').write_bytes(struct.pack('<IB3xI',0x5248424B,1,len(books))+b''.join(books))

def capture(sd, name, styles, layout=1, summary=1, version=38, actions="2000:QUIT", shot_ms=1400):
    theme_path=sd/'.system/home_themes.bin'
    if styles is not None:
        theme_path.write_bytes(theme(styles, layout, summary, version))
    env={k:v for k,v in os.environ.items() if not k.startswith('CROSSPOINT_SIM_')}
    output=args.output.resolve()
    env.update(CROSSPOINT_SIM_SD=str(sd),CROSSPOINT_SIM_INPUT_SCRIPT=actions,
               CROSSPOINT_SIM_SCREENSHOTS=f'{shot_ms}:{output}/{name}.bmp')
    with (output/f'{name}.log').open('w') as log:
        subprocess.run([str(ROOT/'.pio/build/simulator/program')],cwd=ROOT,env=env,stdout=log,stderr=subprocess.STDOUT,check=True,timeout=30)
    with Image.open(output/f'{name}.bmp') as image:
        assert image.convert('L').getextrema() == (0,255)
        image.save(output/f'{name}.png')
    assert theme_path.read_bytes()[0] in [version,38]
    assert '[GFX] Line drawing not supported' not in (output/f'{name}.log').read_text()
    return output/f'{name}.png'

if __name__ == "__main__":
    with tempfile.TemporaryDirectory(prefix='inx-statistics-sd-') as directory:
        sd=Path(directory)
        seed(sd)
        paths=[]
        paths.append(capture(sd,'reading', [2,3,0,0]))
        reader = sd/'.system/reader_settings.bin'
        settings = bytearray(reader.read_bytes())
        dictionary_length = struct.unpack_from('<I', settings, 9)[0]
        settings[38 + dictionary_length] = 25
        reader.write_bytes(settings)
        paths.append(capture(sd,'goals-books', [4,5,0,0]))
        capture(sd,'compact', [2,3,4,5],20)
        capture(sd,'top-books-25', [5,5,5,5],20)
        capture(sd,'top-books-30', [5,5,5,5],25)
        capture(sd,'top-books-40-30', [5,5,5,0],5)
        capture(sd,'narrow', [2,3,4,5],2)
        capture(sd,'no-summary', [2,3,4,5],20,0)
        current_line = capture(sd,'current-line', [1,0,0,0])
        legacy_line = capture(sd,'legacy-line', [1,0,0,0],1,1,37)
        assert Image.open(current_line).tobytes() == Image.open(legacy_line).tobytes(), 'Legacy Line selection was not migrated'
        bar = capture(sd,'bar', [0,0,0,0])
        invalid = capture(sd,'invalid-style', [255,0,0,0])
        assert Image.open(bar).tobytes() == Image.open(invalid).tobytes(), 'Invalid style must fall back to Bar'
        assert Image.open(bar).tobytes() != Image.open(current_line).tobytes(), 'Bar and Line must remain distinct'
        if args.picker:
            actions = ';'.join(['1000:SWIPE:0.01,0.5,0.65,0.5,250', '2000:TAP:0.2,0.374',
                '3000:TAP:0.2,0.55', '4000:TAP:0.2,0.17', '5000:TAP:0.2,0.30',
                '6000:TAP:0.3,0.54', '7000:TAP:0.8,0.55', '8000:TAP:0.05,0.51',
                '9000:TAP:0.7,0.17', '10000:TAP:0.4,0.745', '11000:TAP:0.92,0.05',
                '12000:TAP:0.92,0.05', '13700:QUIT'])
            capture(sd,'picker-saved',[2,3,4,5],actions=actions,shot_ms=13200)
            persisted = (sd/'.system/home_themes.bin').read_bytes()
            name_length = struct.unpack_from('<I',persisted,3)[0]
            assert persisted[0] == 38 and persisted[80+name_length:84+name_length] == bytes([5,3,4,5]), 'Style was not saved'
            restarted = capture(sd,'picker-reloaded',None)
            expected = capture(sd,'picker-expected',[5,3,4,5])
            assert Image.open(restarted).tobytes() == Image.open(expected).tobytes(), 'Style was not restored after restart'
        (sd/'.system/statistics.bin').unlink()
        (sd/'.system/reading_history_books.bin').unlink()
        capture(sd,'empty', [2,3,4,5],20)
        images=[Image.open(path).convert('RGB') for path in paths]
        contact=Image.new('RGB',(sum(i.width for i in images),max(i.height for i in images)), 'white')
        x=0
        for image in images:
            contact.paste(image,(x,0));x+=image.width
        contact.save(args.output/'overview.png')
    print('Persisted charts, compact, narrow, summary-off, legacy and empty captures saved to', args.output)
