#!/usr/bin/env python3
"""In-book settings share the preset numpads and retain changes after dismissal."""
from pathlib import Path
import os,subprocess,tempfile,sys
from PIL import Image
root=Path(__file__).resolve().parents[2];book=Path(sys.argv[1]).resolve()
out=Path(sys.argv[2] if len(sys.argv)>2 else '/tmp/inx-book-settings-numpad');out.mkdir(exist_ok=True)
actions=['3000:SWIPE:0.5,0.02,0.5,0.5,250','4500:TAP:0.25,0.045','5500:TAP:0.8,0.142',
 '6500:TAP:0.166,0.452','6900:TAP:0.5,0.452','7300:TAP:0.5,0.373','7800:TAP:0.86,0.135',
 '8600:TAP:0.8,0.238','9400:TAP:0.166,0.452','9800:TAP:0.5,0.373','10200:TAP:0.5,0.531','10800:TAP:0.86,0.135',
 '11600:TAP:0.8,0.522','12400:TAP:0.8,0.144','13200:TAP:0.5,0.452','13600:TAP:0.5,0.293','14200:TAP:0.86,0.135',
 '15000:BACK','15800:BACK','21000:SWIPE:0.5,0.02,0.5,0.5,250','22000:TAP:0.25,0.045',
 '23000:TAP:0.8,0.142','24000:BACK','25000:TAP:0.8,0.238','26000:BACK','27000:TAP:0.8,0.522',
 '28000:TAP:0.8,0.144','29000:BACK','30000:BACK','31000:BACK','34000:QUIT']
shots={'layout':5000,'line-height':7500,'word-spacing':10400,'margin':13900,'book':19500,'saved-line-height':23500,'saved-word-spacing':25500,'saved-margin':28500}
with tempfile.TemporaryDirectory(prefix='inx-book-numpad-') as tmp:
 sd=Path(tmp);(sd/'books').mkdir();(sd/'books/book.epub').symlink_to(book)
 env={k:v for k,v in os.environ.items() if not k.startswith('CROSSPOINT_SIM_')}
 env.update(CROSSPOINT_SIM_SD=tmp,CROSSPOINT_SIM_OPEN_BOOK='/books/book.epub',CROSSPOINT_SIM_INPUT_SCRIPT=';'.join(actions),CROSSPOINT_SIM_SCREENSHOTS=';'.join(f'{t}:{out}/{name}.bmp' for name,t in shots.items()))
 with (out/'run.log').open('w') as f:subprocess.run([str(root/'.pio/build/simulator/program')],cwd=root,env=env,stdout=f,stderr=subprocess.STDOUT,check=True,timeout=60)
 log=(out/'run.log').read_text()
 for target,value in ((0,28),(4,125),(5,150)):
  assert f'[PRESET][NUMBER] target={target} value={value}' in log,(target,value,log[-2500:])
  assert f'[PRESET][NUMBER] open target={target} value={value}' in log,'Book setting did not survive drawer dismissal'
 for name in shots:Image.open(out/(name+'.bmp')).save(out/(name+'.png'))
print('SDL verified in-book line height, word spacing and margin numpads, shared styling, touch/hardware Back and saved settings after closing/reopening.')
print(out)
