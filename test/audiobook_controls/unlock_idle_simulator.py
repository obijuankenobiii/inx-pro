#!/usr/bin/env python3
"""Paused background audio stays unlocked after exceeding the real 1-minute timeout."""
from pathlib import Path
import os,re,subprocess,sys,tempfile
from PIL import Image,ImageChops
root=Path(__file__).resolve().parents[2];sample=Path(sys.argv[1]).resolve()
out=Path(sys.argv[2] if len(sys.argv)>2 else '/tmp/inx-unlock-idle');out.mkdir(parents=True,exist_ok=True)
program=root/'.pio/build/simulator/program'
with tempfile.TemporaryDirectory(prefix='inx-unlock-idle-') as tmp:
 sd=Path(tmp);(sd/'books').mkdir();(sd/'books/book.m4b').symlink_to(sample)
 env=os.environ.copy()
 for name in ('CROSSPOINT_SIM_OPEN_BOOK','CROSSPOINT_SIM_OPEN_LIBRARY','CROSSPOINT_SIM_SCREENSHOTS'): env.pop(name,None)
 env.update(CROSSPOINT_SIM_SD=str(sd),CROSSPOINT_SIM_INPUT_SCRIPT='1500:QUIT')
 with (out/'setup.log').open('w') as log:
  subprocess.run([str(program)],cwd=root,env=env,stdout=log,stderr=subprocess.STDOUT,check=True,timeout=20)
 # The production settings format writes version/count, then the byte fields
 # sleepScreen, shortPwrBtn, sideButtonLayout, sleepTimeout. Use the real one-minute option.
 settings=sd/'.system/settings.bin';raw=bytearray(settings.read_bytes());assert raw[0]==1 and raw[1] in (50,51)
 raw[5]=0;settings.write_bytes(raw)
 env.update(CROSSPOINT_SIM_OPEN_BOOK='/books/book.m4b',CROSSPOINT_SIM_AUDIO_LIGHT='16',
  CROSSPOINT_SIM_AUDIO_POWER_ACTION='0',CROSSPOINT_SIM_AUDIO_GLOBAL_POWER_ACTION='2',
  CROSSPOINT_SIM_INPUT_SCRIPT='1500:TAP:0.5,0.875;2000:BACK;3000:POWER:800;72000:POWER:80;74500:SWIPE:0.01,0.5,0.65,0.5,250;76000:TAP:0.2,0.281;79000:QUIT',
  CROSSPOINT_SIM_SCREENSHOTS=f'2500:{out}/home.bmp;73500:{out}/unlocked.bmp;77500:{out}/library.bmp')
 with (out/'unlock.log').open('w') as log:
  subprocess.run([str(program)],cwd=root,env=env,stdout=log,stderr=subprocess.STDOUT,check=True,timeout=100)
 log=(out/'unlock.log').read_text()
 assert log.count('[AUDIO][LOCK] entered')==1 and log.count('[AUDIO][LOCK] unlocked')==1,'Unlock immediately re-locked'
 assert '[AUDIO][LOCK] light=16' in log and 'restored_light=16' in log and 'Activity: Library' in log
 locked=int(re.search(r'entered position_ms=(\d+)',log)[1]);unlocked=int(re.search(r'unlocked position_ms=(\d+)',log)[1])
 assert locked==unlocked,'Test did not remain paused while locked'
 assert 'Activity: Sleep' not in log
 for name in ('home','unlocked','library'):Image.open(out/(name+'.bmp')).save(out/(name+'.png'))
 assert ImageChops.difference(Image.open(out/'home.png').convert('RGB'),Image.open(out/'unlocked.png').convert('RGB')).getbbox() is None,'Unlock did not restore the original page'
print('SDL verified: paused audio locked beyond the real 1-minute idle limit unlocks once, restores light 16 and the original page, accepts Library navigation and does not re-lock.')
print(out)
