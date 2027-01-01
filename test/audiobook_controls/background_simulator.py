#!/usr/bin/env python3
"""Real AAC + EPUB navigation, sticky controls and shared TOC over a reading page.

Usage: background_simulator.py book.m4b book.epub [artifacts-directory]
"""
from pathlib import Path
import os,re,subprocess,sys,tempfile
from PIL import Image,ImageChops
root=Path(__file__).resolve().parents[2]
audio=Path(sys.argv[1]).resolve();epub=Path(sys.argv[2]).resolve()
out=Path(sys.argv[3] if len(sys.argv)>3 else '/tmp/inx-audiobook-background').resolve();out.mkdir(parents=True,exist_ok=True)
program=root/'.pio/build/simulator/program'
def run(sd,name,variables,timeout):
 env=os.environ.copy()
 for key in ('CROSSPOINT_SIM_OPEN_BOOK','CROSSPOINT_SIM_OPEN_LIBRARY','CROSSPOINT_SIM_INPUT_SCRIPT','CROSSPOINT_SIM_SCREENSHOTS'):
  env.pop(key,None)
 env.update(CROSSPOINT_SIM_SD=str(sd));env.update(variables)
 with (out/(name+'.log')).open('w') as log:
  subprocess.run([str(program)],cwd=root,env=env,stdout=log,stderr=subprocess.STDOUT,timeout=timeout,check=True)
 return (out/(name+'.log')).read_text()
shots={'background-home':3000,'reading':17500,'toc':20000,'after-toc':23500,'paused':26000,
       'paused-stable':27000,'playing':28500,'player-overlay':34000,'after-player':36500,
       'reading-next':37250,'reading-restored':37850,'closed':49500,'locked':39500,'unlocked-reading':45500}
actions=['2000:BACK','3000:SWIPE:0.01,0.5,0.65,0.5,250;3500:TAP:0.2,0.281','5000:TAP:0.16,0.14','7500:TAP:0.16,0.14',
         '11000:DOWN:120','13000:DOWN:120','15000:DOWN:120','16000:DOWN:120','19000:TAP:0.795,0.936','21000:TAP:0.5,0.63',
         '22000:BACK','25000:TAP:0.468,0.936','27500:TAP:0.468,0.936','30000:TAP:0.577,0.936',
         '31500:TAP:0.359,0.936','32000:TAP:0.250,0.936','32500:TAP:0.686,0.936','33000:TAP:0.106,0.936','35000:BACK','36700:DOWN:120','37500:UP:120','38000:POWER:800',
         '40500:TAP:0.5,0.4','41500:RIGHT','42500:UP','44000:POWER:80','47000:TAP:0.904,0.936','51500:QUIT']
with tempfile.TemporaryDirectory(prefix='inx-background-readalong-') as temp:
 sd=Path(temp);(sd/'books').mkdir()
 (sd/'books/1 Read Along.epub').symlink_to(epub)
 (sd/'books/2 Audiobook.m4b').symlink_to(audio)
 # Prepare the same real library index a user's device already has, without
 # opening an AAC decoder. The second process exercises normal UI navigation.
 index=run(sd,'index',{'CROSSPOINT_SIM_OPEN_LIBRARY':'/books','CROSSPOINT_SIM_INPUT_SCRIPT':'3500:QUIT'},45)
 assert '[AUDIO][MP4] open' not in index
 log=run(sd,'background',{'CROSSPOINT_SIM_OPEN_BOOK':'/books/2 Audiobook.m4b',
      'CROSSPOINT_SIM_AUDIO_LIGHT':'40','CROSSPOINT_SIM_INPUT_SCRIPT':';'.join(actions),
      'CROSSPOINT_SIM_SCREENSHOTS':';'.join(f'{time}:{out}/{name}.bmp' for name,time in shots.items())},80)
 assert log.count('[AUDIO][MP4] open')==1, 'Navigation reopened or duplicated the audio decoder'
 assert log.count('[AUDIO][SESSION] started')==1 and '[AUDIO][SESSION] background' in log
 assert log.count('reader branch=EPUB')==1, 'Reading context was reopened'
 assert len(re.findall(r'\[PAGE-TIMING\].*request direction=next',log))==5, 'Book page turns did not reach the chapter'
 for expected in ('overlay=toc','overlay=player','overlay=lock','paused=1','paused=0',
                  '[AUDIO][MINI] next','[AUDIO][MINI] previous','skip_seconds=-10','skip_seconds=10','[AUDIO][LOCK] light=0',
                  '[AUDIO][LOCK] light=40','[AUDIO][VOLUME] percent=85 locked=1'):
  assert expected in log, f'Missing background behavior: {expected}'
 seeks=[int(n) for n in re.findall(r'\[AUDIO\]\[CHAPTER\] seek_ms=(\d+)',log)]
 assert len(seeks)==3 and seeks[0]==2224936 and seeks[1]==3946417 and 2224936<seeks[2]<2240000,seeks
 assert 'Activity: Sleep' not in log and log.count('[AUDIO][SESSION] stopped')==1, 'Compact close did not stop the session exactly once'
 enter=int(re.search(r'entered position_ms=(\d+)',log)[1]);exit=int(re.search(r'unlocked position_ms=(\d+)',log)[1])
 assert exit>enter+1500,(enter,exit)
 for name in shots:
  im=Image.open(out/(name+'.bmp'));assert im.convert('L').getextrema()==(0,255)
  im.save(out/(name+'.png'))
 before=Image.open(out/'reading.png').convert('RGB')
 page=(0,0,before.width,int(before.height*.77))
 for name in ('after-toc','playing','after-player','reading-restored','unlocked-reading'):
  after=Image.open(out/(name+'.png')).convert('RGB')
  assert ImageChops.difference(before.crop(page),after.crop(page)).getbbox() is None, f'{name}: reading page changed'
 assert ImageChops.difference(before.crop(page),Image.open(out/'reading-next.png').convert('RGB').crop(page)).getbbox() is not None, 'Next prepared page was overwritten by the mini-player'
 paused=Image.open(out/'paused.png').convert('RGB');stable=Image.open(out/'paused-stable.png').convert('RGB')
 strip=(0,1370,paused.width,paused.height)
 assert ImageChops.difference(paused.crop(strip),stable.crop(strip)).getbbox() is None, 'Pause did not hold the audio position'
print('SDL verified: exit to background, real EPUB reading, sticky controls, pause/resume, next/previous chapters, shared TOC seek, unchanged reading page, full-player return and background soft lock; exactly one AAC decoder opened.')
print(out)
