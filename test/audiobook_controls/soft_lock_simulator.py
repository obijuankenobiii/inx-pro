#!/usr/bin/env python3
"""Real SDL power routing, locked input, light and uninterrupted AAC checks."""
from pathlib import Path
import os,re,subprocess,sys,tempfile
from PIL import Image,ImageChops
root=Path(__file__).resolve().parents[2]
sample=Path(sys.argv[1]).resolve()
out=Path(sys.argv[2] if len(sys.argv)>2 else '/tmp/inx-audiobook-softlock').resolve();out.mkdir(parents=True,exist_ok=True)

def run(name,reader_action,global_action,actions,shots,dark=False):
    with tempfile.TemporaryDirectory(prefix='inx-softlock-ui-') as temp:
        sd=Path(temp);(sd/'books').mkdir();(sd/'books'/sample.name).symlink_to(sample)
        env=os.environ.copy();env.pop('CROSSPOINT_SIM_OPEN_LIBRARY',None)
        env.update(CROSSPOINT_SIM_SD=str(sd),CROSSPOINT_SIM_OPEN_BOOK='/books/'+sample.name,
                   CROSSPOINT_SIM_AUDIO_POWER_ACTION=str(reader_action),CROSSPOINT_SIM_AUDIO_GLOBAL_POWER_ACTION=str(global_action),
                   CROSSPOINT_SIM_AUDIO_LIGHT='40',CROSSPOINT_SIM_AUDIO_DARK=str(int(dark)),CROSSPOINT_SIM_INPUT_SCRIPT=';'.join(actions),
                   CROSSPOINT_SIM_SCREENSHOTS=';'.join(f'{time}:{out}/{name}-{shot}.bmp' for shot,time in shots.items()))
        with (out/(name+'.log')).open('w') as log:
            subprocess.run([str(root/'.pio/build/simulator/program')],cwd=root,env=env,stdout=log,stderr=subprocess.STDOUT,timeout=35,check=True)
        log=(out/(name+'.log')).read_text()
        assert 'Activity: Sleep' not in log and 'Activity: Home' not in log, log
        assert log.count('[AUDIO][LOCK] entered')==1 and log.count('[AUDIO][LOCK] unlocked')==1,log
        assert '[AUDIO][LOCK] light=0' in log and '[AUDIO][LOCK] light=40' in log and 'saved_light=40' in log and 'restored_light=40' in log
        enter=int(re.search(r'entered position_ms=(\d+)',log)[1]);exit=int(re.search(r'unlocked position_ms=(\d+)',log)[1])
        assert exit>enter+1500,(enter,exit)
        for shot in shots:
            path=out/f'{name}-{shot}.bmp';image=Image.open(path)
            assert image.convert('L').getextrema()==(0,255)
            image.save(path.with_suffix('.png'))
        return log

log=run('mapped',6,2,[
    '1500:POWER:80','2500:POWER:800','3700:TAP:0.72,0.615','3900:TAP:0.5,0.85',
    '4100:BACK','4300:RIGHT','4500:LEFT','4700:ENTER','4900:HOME',
    '5100:SWIPE:0.5,0.1,0.5,0.8,250','5700:UP','6200:DOWN','6700:TAP:0.5,0.98',
    '9000:POWER:80','10800:QUIT'],{'player':1000,'locked':3500,'volume':5900,'ignored-input':7500,'unlocked':9800})
assert log.count('[AUDIO][POWER] short_action=6')==1
assert '[AUDIO][SPEED]' not in log and '[AUDIO][CHAPTER]' not in log
assert '[AUDIO][VOLUME] percent=85 locked=1' in log and '[AUDIO][VOLUME] percent=80 locked=1' in log
before=Image.open(out/'mapped-locked.png').convert('RGB');after=Image.open(out/'mapped-ignored-input.png').convert('RGB')
assert ImageChops.difference(before.crop((0,0,int(before.width*.75),int(before.height*.6))),after.crop((0,0,int(after.width*.75),int(after.height*.6)))).getbbox() is None
log=run('direct',0,1,['1500:POWER:80','2500:BACK','2700:TAP:0.5,0.85','4500:POWER:80','5500:QUIT'],{'locked':2100,'unlocked':5000},dark=True)
assert '[AUDIO][POWER] short_action' not in log
light=Image.open(out/'mapped-locked.png').convert('RGB');dark=Image.open(out/'direct-locked.png').convert('RGB')
header=(48,1060,912,1200)
assert ImageChops.difference(light.crop(header),dark.crop(header)).getbbox() is None, 'White glass card changed contrast in dark mode'
log=run('toc-action',10,2,['1500:POWER:80','2500:POWER:800','5000:POWER:80','5800:QUIT'],{'toc':2000,'locked':3700,'unlocked':5400})
assert '[AUDIO][POWER] short_action=10' in log
print('SDL verified: configured short action, long-press lock, direct short lock, power unlock, blocked touch/buttons, volume rocker, light off/restore, continuing AAC playback and TOC action.')
print(out)
