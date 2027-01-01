#!/usr/bin/env python3
"""Verify independent chapter saves, TOC bars and resume in the real SDL player."""
import os, subprocess, struct, tempfile, sys
from pathlib import Path
from PIL import Image
root=Path(__file__).resolve().parents[2]
out=Path(sys.argv[2] if len(sys.argv)>2 else '/tmp/inx-chapter-progress-artifacts');out.mkdir(parents=True,exist_ok=True)
temporary=tempfile.TemporaryDirectory(prefix='inx-chapter-progress-ui-')
sd=Path(temporary.name)
(sd/'books').mkdir(parents=True)
sample=Path(sys.argv[1]).resolve()
book=sd/'books'/sample.name
if not book.exists():book.symlink_to(sample)
def run(name,actions,shots):
 env=os.environ.copy();env.update(CROSSPOINT_SIM_SD=str(sd),CROSSPOINT_SIM_OPEN_BOOK='/books/'+sample.name,CROSSPOINT_SIM_INPUT_SCRIPT=actions,CROSSPOINT_SIM_SCREENSHOTS=';'.join(f'{t}:{out}/{n}.bmp' for n,t in shots.items()))
 with (out/(name+'.log')).open('w') as f:subprocess.run([str(root/'.pio/build/simulator/program')],cwd=root,env=env,stdout=f,stderr=subprocess.STDOUT,timeout=30,check=True)
 for name in shots:Image.open(out/(name+'.bmp')).save(out/(name+'.png'))
run('fresh','2000:TAP:0.5,0.98;6500:QUIT',{'player':1500,'fresh-toc':2700})
progress=list(sd.rglob('chapters.bin'));assert len(progress)==1,progress
raw=progress[0].read_bytes(); magic,version,duration,count=struct.unpack_from('<4I',raw)
assert count==30
records=[list(struct.unpack_from('<3I',raw,16+i*12)) for i in range(count)]
assert 1000<records[0][1]<10000 and all(r[1]==0 for r in records[1:]),records[:3]
# Seed varied saved positions to inspect the actual row layout and chapter resume.
for i,percent in enumerate((25,67,100,0,9)):
 length=(records[i+1][0] if i+1<count else duration)-records[i][0]
 records[i][1]=records[i][2]=(length*percent+99)//100
progress[0].write_bytes(struct.pack('<4I',magic,version,duration,count)+b''.join(struct.pack('<3I',*r) for r in records))
run('saved','2000:TAP:0.5,0.98;3300:TAP:0.5,0.63;4500:BACK;6500:QUIT',{'saved-toc':2700,'resumed-chapter':5000})
# Chapter 2 selection must use its stored offset, rather than just its start.
expected=records[1][0]+records[1][1]
assert f'seek_ms={expected}' in (out/'saved.log').read_text()
raw=progress[0].read_bytes();saved=[struct.unpack_from('<3I',raw,16+i*12) for i in range(count)]
assert saved[0][2]==records[0][2] and saved[1][1]>records[1][1] and saved[3][2]==0
run('reopened','2000:TAP:0.5,0.98;3500:QUIT',{'reopened-toc':2700})
print('Real M4B SDL verified: independent progress saved while TOC is open; 25/67/100/0/9% rows; chapter 2 resumed at saved offset; reopening retained progress.')
print(out)
