#!/usr/bin/env python3
from pathlib import Path
import subprocess,tempfile
root=Path(__file__).resolve().parents[2]
code=r'''
#include <cassert>
#include "AudioVolumeControl.h"
int main(){
 AudioVolumeControl c;
 assert(!c.poll(false,false,0).consumed);
 assert(c.poll(true,false,10).delta==5);
 assert(c.poll(true,false,409).delta==0);
 assert(c.poll(true,false,410).delta==5);
 assert(c.poll(true,false,529).delta==0);
 assert(c.poll(true,false,530).delta==5);
 assert(c.poll(false,false,531).consumed);
 assert(!c.poll(false,false,532).consumed);
 assert(c.poll(false,true,600).delta==-5);
 assert(c.poll(false,true,1000).delta==-5);
 assert(c.poll(true,true,1001).delta==0);
 assert(c.poll(true,true,2000).consumed);
 assert(c.poll(false,true,2001).delta==-5);
 assert(c.poll(false,false,2002).consumed);
 AudioVolumeControl wrap;
 assert(wrap.poll(true,false,0xffffff00u).delta==5);
 assert(wrap.poll(true,false,143).delta==0);
 assert(wrap.poll(true,false,144).delta==5);
}
'''
with tempfile.TemporaryDirectory() as tmp:
 src=Path(tmp)/'test.cpp';src.write_text(code);exe=Path(tmp)/'test'
 subprocess.run(['c++','-std=c++17','-I'+str(root/'lib/Audio'),str(src),'-o',str(exe)],check=True)
 subprocess.run([str(exe)],check=True)
print('Volume repeat: immediate 5% step, 400ms hold delay, 120ms repeats, release consumption, opposite keys and timer rollover passed.')
