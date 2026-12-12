#!/usr/bin/env python3
"""Reopened player owns transport input while the parent light drawer stays hidden."""
from pathlib import Path
import os,re,subprocess,tempfile,sys
from PIL import Image,ImageChops
root=Path(__file__).resolve().parents[2];sample=Path(sys.argv[1]).resolve();out=Path(sys.argv[2] if len(sys.argv)>2 else '/tmp/inx-player-reopen');out.mkdir(exist_ok=True)
actions=['2000:BACK','3500:SWIPE:0.5,0.02,0.5,0.5,250','4500:TAP:0.1,0.90',
 '5500:TAP:0.5,0.875','6500:TAP:0.5,0.875','7500:TAP:0.71,0.875','8500:TAP:0.29,0.875',
 '9500:TAP:0.125,0.875','10500:TAP:0.875,0.875','11500:TAP:0.72,0.615','12500:UP',
 '13500:TAP:0.5,0.96','14500:BACK','15500:BACK','16500:TAP:0.8875,0.872','17500:TAP:0.8875,0.872',
 '18500:TAP:0.1,0.90','19500:ENTER','20500:ENTER','21500:RIGHT','22500:LEFT','23500:TAP:0.72,0.615','24500:BACK',
 '25500:TAP:0.1,0.90','26500:TAP:0.5,0.875','27500:SWIPE:0.5,0.02,0.5,0.5,250',
 '28500:TAP:0.8875,0.872','29500:SWIPE:0.5,0.9,0.5,0.1,250','31000:QUIT']
actions=['1500:SWIPE:0.5,0.02,0.5,0.5,250','2500:BACK'] + [str(int(a.split(':',1)[0])+2500)+':'+a.split(':',1)[1] for a in actions]
shots={'home':3000,'player-one':5000,'paused':6000,'toc':14000,'drawer-returned':16000,'player-two':19000,'player-three':26000,'home-again':30200}
shots={name:t+2500 for name,t in shots.items()}
with tempfile.TemporaryDirectory(prefix='inx-player-reopen-') as tmp:
 sd=Path(tmp);(sd/'books').mkdir();(sd/'books/book.m4b').symlink_to(sample)
 env={k:v for k,v in os.environ.items() if not k.startswith('CROSSPOINT_SIM_')}
 env.update(CROSSPOINT_SIM_SD=tmp,CROSSPOINT_SIM_OPEN_BOOK='/books/book.m4b',CROSSPOINT_SIM_AUDIO_LIGHT='40',CROSSPOINT_SIM_INPUT_SCRIPT=';'.join(actions),CROSSPOINT_SIM_SCREENSHOTS=';'.join(f'{t}:{out}/{n}.bmp' for n,t in shots.items()))
 with (out/'run.log').open('w') as f:subprocess.run([str(root/'.pio/build/simulator/program')],cwd=root,env=env,stdout=f,stderr=subprocess.STDOUT,check=True,timeout=55)
 log=(out/'run.log').read_text()
 assert log.count('overlay=player')==3 and log.count('overlay-closed')==3,log[-3000:]
 assert log.count('[AUDIO][MP4] open')==1 and log.count('[AUDIO][SESSION] started')==1,'Reopening restarted the decoder'
 assert len(re.findall(r'\[AUDIO\]\[CHAPTER\] seek_ms=',log))==4,'Touch or hardware chapter controls failed'
 assert '[AUDIO][SEEK] offset_seconds=-10' in log and '[AUDIO][SEEK] offset_seconds=10' in log,'Ten-second controls failed'
 assert '[AUDIO][SPEED] 1.2x' in log and '[AUDIO][SPEED] 1.4x' in log,'Speed control failed after reopening'
 assert '[AUDIO][VOLUME] percent=85 locked=0' in log,'Hardware volume failed'
 assert len(re.findall(r'\[AUDIO\]\[PLAYBACK\] paused',log))>=4 and len(re.findall(r'\[AUDIO\]\[PLAYBACK\] resumed',log))>=4,'Play/pause stopped responding'
 for name in shots:Image.open(out/(name+'.bmp')).save(out/(name+'.png'))
 assert ImageChops.difference(Image.open(out/'home.png').convert('RGB'),Image.open(out/'home-again.png').convert('RGB')).getbbox() is None,'Drawer dismissal did not restore the page'
print('SDL verified three thumbnail reopen cycles: touch/hardware play-pause and chapters, ten-second seeks, speed, volume, TOC/back, return to light drawer and page restoration, with one decoder.')
print(out)
