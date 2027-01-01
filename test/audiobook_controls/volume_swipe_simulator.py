#!/usr/bin/env python3
from pathlib import Path
import os,re,subprocess,tempfile,sys
from PIL import Image,ImageChops
root=Path(__file__).resolve().parents[2];sample=Path(sys.argv[1]).resolve();out=Path(sys.argv[2] if len(sys.argv)>2 else '/tmp/inx-audio-volume-swipes');out.mkdir(exist_ok=True)
actions=['2000:BACK','3000:SWIPE:0.01,0.5,0.65,0.5,250','3500:TAP:0.2,0.281','5000:TAP:0.2,0.14',
 '6000:UP:1400','8000:DOWN:1000','11600:UP','12000:SWIPE:0.5,0.02,0.5,0.5,250',
 '13500:TAP:0.1,0.90','14500:UP:900','16500:DOWN:900',
 '19000:SWIPE:0.8,0.7,0.2,0.7,250','20500:TAP:0.1,0.90',
 '21500:SWIPE:0.2,0.7,0.8,0.7,250','23000:SWIPE:0.8,0.9,0.1,0.9,250','24800:QUIT']
shots={'library':5800,'volume-up':6800,'volume-down':8600,'library-restored':11500,'drawer':13000,'player-volume':15100,'left-dismissed':19900,'right-dismissed':22400,'stopped':24000}
with tempfile.TemporaryDirectory(prefix='inx-volume-swipe-') as tmp:
 sd=Path(tmp);(sd/'books').mkdir();(sd/'books/book.m4b').symlink_to(sample)
 env={k:v for k,v in os.environ.items() if not k.startswith('CROSSPOINT_SIM_')}
 env.update(CROSSPOINT_SIM_SD=str(sd),CROSSPOINT_SIM_OPEN_BOOK='/books/book.m4b',CROSSPOINT_SIM_INPUT_SCRIPT=';'.join(actions),CROSSPOINT_SIM_SCREENSHOTS=';'.join(f'{t}:{out}/{n}.bmp' for n,t in shots.items()))
 with (out/'run.log').open('w') as f:subprocess.run([str(root/'.pio/build/simulator/program')],cwd=root,env=env,stdout=f,stderr=subprocess.STDOUT,check=True,timeout=50)
 log=(out/'run.log').read_text();volumes=[int(v) for v in re.findall(r'\[AUDIO\]\[VOLUME\] percent=(\d+)',log)]
 assert len(volumes)>=12 and max(volumes)==100 and min(volumes)<80,volumes
 assert log.count('overlay=volume')>=2,'Background volume popup did not open'
 assert log.count('overlay=player')==2,'Horizontal dismissal failed to return to the drawer'
 assert log.count('[AUDIO][SESSION] stopped')==1,'Swiping the mini player did not stop/close it'
 assert '[AUDIO][SEEK]' not in log,'Horizontal dismissal unexpectedly sought audio'
 assert log.count('[AUDIO][MP4] open')==1,'Volume/dismissal restarted the decoder'
 assert 'Activity: Library' in log
 for n in shots:Image.open(out/(n+'.bmp')).save(out/(n+'.png'))
 base=Image.open(out/'library.png').convert('RGB');restored=Image.open(out/'library-restored.png').convert('RGB')
 assert ImageChops.difference(base,restored).getbbox() is None,'Volume keys navigated the list or the popup left marks'
 assert ImageChops.difference(base,Image.open(out/'volume-up.png').convert('RGB')).getbbox() is not None,'Volume popup was not visible'
print('SDL verified held Up/Down volume in Library and player, popup rendering/removal, no list navigation, pass-through light swipe, both player dismissal directions and mini-player swipe close with one decoder.')
print(out)
