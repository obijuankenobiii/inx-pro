#!/usr/bin/env python3
"""Test the real player controls with the Project Hail Mary sample in SDL."""
from pathlib import Path
import os
import re
import subprocess
import sys
import tempfile
from PIL import Image
root=Path(__file__).resolve().parents[2]
sample=Path(sys.argv[1]).resolve()
output=Path(sys.argv[2] if len(sys.argv)>2 else '/tmp/inx-audiobook-controls-artifacts').resolve()
output.mkdir(parents=True,exist_ok=True)
shots={'initial':1500,'next-chapter':3000,'previous-chapter':5000,'speed-1.2':7000,
       'speed-1.4':9000,'speed-2.0':12500,'double-tap-reset':15000,'skip-ten':17000}
actions=['2000:TAP:0.71,0.875','4000:TAP:0.29,0.875']
actions += [f'{time}:TAP:0.72,0.615' for time in (6000,8000,10000,11000,12000,13000,14000,14200)]
actions += ['16000:TAP:0.875,0.875','18000:QUIT']
with tempfile.TemporaryDirectory(prefix='inx-player-controls-') as temp:
    sd=Path(temp);(sd/'books').mkdir();(sd/'books'/sample.name).symlink_to(sample)
    env=os.environ.copy();env.pop('CROSSPOINT_SIM_OPEN_LIBRARY',None)
    env.update(CROSSPOINT_SIM_SD=str(sd),CROSSPOINT_SIM_OPEN_BOOK='/books/'+sample.name,
               CROSSPOINT_SIM_INPUT_SCRIPT=';'.join(actions),
               CROSSPOINT_SIM_SCREENSHOTS=';'.join(f'{time}:{output/name}.bmp' for name,time in shots.items()))
    log_path=output/'controls.log'
    with log_path.open('w') as log:
        subprocess.run([str(root/'.pio/build/simulator/program')],cwd=root,env=env,
                       stdout=log,stderr=subprocess.STDOUT,check=True,timeout=40)
    log=log_path.read_text()
    assert log.count('[AUDIO][CHAPTER] seek_ms=2224936')==1
    seeks=[int(value) for value in re.findall(r'\[AUDIO\]\[CHAPTER\] seek_ms=(\d+)',log)]
    assert len(seeks)==2 and 0<seeks[1]<4000, seeks
    assert log.count('[AUDIO][CHAPTER]')==2, 'Outer ten-second button changed chapters'
    speeds=[line.split('] ')[-1] for line in log.splitlines() if '[AUDIO][SPEED]' in line]
    assert speeds==['1.2x','1.4x','1.6x','1.8x','2.0x','1.0x','1.2x','1.0x'],speeds
    assert 'Activity: Home' not in log and 'Activity: Settings' not in log
    for name in shots:
        image=Image.open(output/(name+'.bmp'))
        assert image.convert('L').getextrema()==(0,255)
        image.save(output/(name+'.png'))
print('SDL verified: next/previous chapter buttons, separate ten-second controls, 0.2x speed cycle up to 2x, double-tap reset and player rendering.')
print('Screenshots:',output)
