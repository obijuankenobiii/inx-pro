#!/usr/bin/env python3
"""Background audio appears only in the light drawer, with working TOC/close."""
from pathlib import Path
import os,subprocess,sys,tempfile
from PIL import Image,ImageChops
root=Path(__file__).resolve().parents[2];sample=Path(sys.argv[1]).resolve()
out=Path(sys.argv[2] if len(sys.argv)>2 else '/tmp/inx-light-audio');out.mkdir(parents=True,exist_ok=True)
shots={'home':3000,'drawer':4200,'toc':5200,'paused':6600,'home-again':8200,'drawer-closed-audio':10300,'closed':11800}
actions=['2000:BACK','3500:SWIPE:0.5,0.02,0.5,0.5,250','4500:TAP:0.882,0.929','5500:BACK',
 '6200:TAP:0.424,0.929','7000:TAP:0.424,0.929','7400:SWIPE:0.5,0.9,0.5,0.1,250',
 '8800:SWIPE:0.5,0.02,0.5,0.5,250','9600:TAP:0.917,0.733',
 '11000:SWIPE:0.5,0.9,0.5,0.1,250','12500:QUIT']
with tempfile.TemporaryDirectory(prefix='inx-light-audio-') as tmp:
 sd=Path(tmp);(sd/'books').mkdir();(sd/'books/book.m4b').symlink_to(sample)
 env=os.environ.copy();env.pop('CROSSPOINT_SIM_OPEN_LIBRARY',None)
 env.update(CROSSPOINT_SIM_SD=str(sd),CROSSPOINT_SIM_OPEN_BOOK='/books/book.m4b',CROSSPOINT_SIM_AUDIO_LIGHT='40',
  CROSSPOINT_SIM_INPUT_SCRIPT=';'.join(actions),
  CROSSPOINT_SIM_SCREENSHOTS=';'.join(f'{time}:{out}/{name}.bmp' for name,time in shots.items()))
 with (out/'drawer.log').open('w') as log:
  subprocess.run([str(root/'.pio/build/simulator/program')],cwd=root,env=env,stdout=log,stderr=subprocess.STDOUT,check=True,timeout=30)
 log=(out/'drawer.log').read_text()
 assert log.count('[AUDIO][SESSION] started')==1 and log.count('[AUDIO][SESSION] stopped')==1
 for expected in ('overlay=toc','overlay-closed','paused=1','paused=0','[LIGHTDRAWER] swipe-down'): assert expected in log,expected
 for name in shots: Image.open(out/(name+'.bmp')).save(out/(name+'.png'))
 home=Image.open(out/'home.png').convert('RGB')
 for name in ('home-again','closed'):
  assert ImageChops.difference(home,Image.open(out/(name+'.png')).convert('RGB')).getbbox() is None,'Audio UI leaked onto main page or changed its layout'
 drawer=Image.open(out/'drawer.png').convert('RGB');closed=Image.open(out/'drawer-closed-audio.png').convert('RGB')
 assert ImageChops.difference(drawer.crop((0,0,960,480)),closed.crop((0,0,960,480))).getbbox() is None,'Audio close changed the light controls'
 assert ImageChops.difference(drawer.crop((0,1120,960,1600)),closed.crop((0,1120,960,1600))).getbbox() is not None,'Close did not remove bottom audio controls'
print('SDL verified: audio hidden on main pages; swipe opens full-width bottom controls with light drawer; TOC, pause/resume, swipe dismissal, re-open and audio close preserve the light controls and main page.')
print(out)
