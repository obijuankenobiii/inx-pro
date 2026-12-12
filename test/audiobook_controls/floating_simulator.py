#!/usr/bin/env python3
"""Background audio appears only in the light drawer, with a simple cover, metadata, progress and pause card."""
from pathlib import Path
import os,subprocess,sys,tempfile
from PIL import Image,ImageChops
root=Path(__file__).resolve().parents[2];sample=Path(sys.argv[1]).resolve()
out=Path(sys.argv[2] if len(sys.argv)>2 else '/tmp/inx-light-audio');out.mkdir(parents=True,exist_ok=True)
shots={'home':3000,'drawer':4200,'paused':5800,'home-again':8200,'player':10200,'drawer-returned':11100,'closed':12200}
actions=['2000:BACK','3500:SWIPE:0.5,0.02,0.5,0.5,250',
 '5000:TAP:0.8875,0.872','6500:TAP:0.8875,0.872','7400:SWIPE:0.5,0.9,0.5,0.1,250',
 '8800:SWIPE:0.5,0.02,0.5,0.5,250','9600:TAP:0.1,0.90','10700:BACK',
 '11400:SWIPE:0.5,0.9,0.5,0.1,250','12800:QUIT']
with tempfile.TemporaryDirectory(prefix='inx-light-audio-') as tmp:
 sd=Path(tmp);(sd/'books').mkdir();(sd/'books/book.m4b').symlink_to(sample)
 env=os.environ.copy();env.pop('CROSSPOINT_SIM_OPEN_LIBRARY',None)
 env.update(CROSSPOINT_SIM_SD=str(sd),CROSSPOINT_SIM_OPEN_BOOK='/books/book.m4b',CROSSPOINT_SIM_AUDIO_LIGHT='40',
  CROSSPOINT_SIM_INPUT_SCRIPT=';'.join(actions),
  CROSSPOINT_SIM_SCREENSHOTS=';'.join(f'{time}:{out}/{name}.bmp' for name,time in shots.items()))
 with (out/'drawer.log').open('w') as log:
  subprocess.run([str(root/'.pio/build/simulator/program')],cwd=root,env=env,stdout=log,stderr=subprocess.STDOUT,check=True,timeout=30)
 log=(out/'drawer.log').read_text()
 assert 'overlay=toc' not in log
 assert log.count('[AUDIO][SESSION] started')==1 and log.count('[AUDIO][SESSION] stopped')==0
 for expected in ('paused=1','paused=0','overlay=player','overlay-closed','[LIGHTDRAWER] swipe-down'): assert expected in log,expected
 for name in shots: Image.open(out/(name+'.bmp')).save(out/(name+'.png'))
 paused=Image.open(out/'paused.png').convert('L')
 assert paused.getpixel((852,1394))==255 and paused.getpixel((828,1394))==0,'Play triangle must be filled white inside the black button'
 borderRows=[y for y in range(1120,1600) if all(paused.getpixel((x,y))<128 for x in range(960))]
 assert len(borderRows)==2 and borderRows[1]==borderRows[0]+1,'Top divider must be one logical pixel'
 coverTop=next(y for y in range(borderRows[-1]+1,1600) if any(paused.getpixel((x,y))<128 for x in range(48,258)))
 assert coverTop-borderRows[-1]-1==40,'Top padding must equal the 20px page inset at screenshot scale'
 home=Image.open(out/'home.png').convert('RGB')
 for name in ('home-again','closed'):
  assert ImageChops.difference(home,Image.open(out/(name+'.png')).convert('RGB')).getbbox() is None,'Audio UI leaked onto main page or changed its layout'
 drawer=Image.open(out/'drawer.png').convert('RGB');returned=Image.open(out/'drawer-returned.png').convert('RGB')
 assert ImageChops.difference(drawer.crop((0,0,960,480)),returned.crop((0,0,960,480))).getbbox() is None,'Player return changed the light controls'
print('SDL verified: simple audio card only in light drawer; single button pauses/resumes; cover opens player; returning and swipe dismissal preserve light controls, background playback and main page.')
print(out)
