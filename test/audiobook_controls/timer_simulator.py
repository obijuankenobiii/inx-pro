#!/usr/bin/env python3
"""Compare incrementally redrawn timer pixels against a clean paused frame."""
import os,sys,tempfile,subprocess
from pathlib import Path
from PIL import Image,ImageChops
root=Path(__file__).resolve().parents[2]
sample=Path(sys.argv[1]).resolve()
out=Path(sys.argv[2] if len(sys.argv)>2 else '/tmp/inx-audiobook-timer');out.mkdir(parents=True,exist_ok=True)
with tempfile.TemporaryDirectory(prefix='inx-timer-') as temp:
 sd=Path(temp);(sd/'books').mkdir();(sd/'books/Project Hail Mary.m4b').symlink_to(sample)
 env=os.environ.copy();env.pop('CROSSPOINT_SIM_OPEN_LIBRARY',None)
 env.update(CROSSPOINT_SIM_SD=str(sd),CROSSPOINT_SIM_OPEN_BOOK='/books/Project Hail Mary.m4b',CROSSPOINT_SIM_INPUT_SCRIPT='8200:TAP:0.5,0.875;9200:QUIT',CROSSPOINT_SIM_SCREENSHOTS=f'8150:{out}/incremental.bmp;8550:{out}/clean.bmp')
 with (out/'timer.log').open('w') as log:subprocess.run([str(root/'.pio/build/simulator/program')],cwd=root,env=env,stdout=log,stderr=subprocess.STDOUT,timeout=25,check=True)
 for name in ('incremental','clean'):Image.open(out/(name+'.bmp')).save(out/(name+'.png'))
 a=Image.open(out/'incremental.bmp').convert('RGB');b=Image.open(out/'clean.bmp').convert('RGB')
 box=(40,1260,300,1340)
 difference=ImageChops.difference(a.crop(box),b.crop(box));difference.save(out/'difference.png')
 assert difference.getbbox() is None, 'Incremental timer retains pixels that disappear on a full redraw'
 cap=(a.width//2-12,round(a.height*325/398),a.width//2+12,round(a.height*330/398))
 assert ImageChops.difference(a.crop(cap),b.crop(cap)).getbbox() is None, 'Timer clearing clips the top of the play button'
 print('Elapsed timer matches a clean redraw after advancing through multiple digits.')
 print(out)
