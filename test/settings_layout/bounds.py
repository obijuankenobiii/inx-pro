#!/usr/bin/env python3
"""Exercise production popup geometry on tall, short and rotated device screens."""
from pathlib import Path
import subprocess,tempfile
root=Path(__file__).resolve().parents[2]
s=(root/'src/activity/page/components/global/PopUp.cpp').read_text()
body=s[s.index('PopUpBounds PopUp::bounds('):s.index('\nvoid PopUp::background')]
inset_start=s.index('#if defined(FREEINK_DEVICE_EEGO_A4)')
inset=s[inset_start:s.index('#endif',inset_start)+len('#endif')]
code='''#include <algorithm>
#include <cassert>
#include "system/UiLayout.h"
struct GfxRenderer { int w,h; int getScreenWidth()const{return w;} int getFullScreenHeight()const{return h;} int getScreenHeight()const{return h-96;} };
struct PopUpBounds {int x,y,width,height,header,row,rows;};
struct PopUp {static constexpr int maxRows=7; static PopUpBounds bounds(const GfxRenderer&,int,int=0,int=0);};
'''+inset+'\n'+body+'''
int main(){
 for(auto dims : {GfxRenderer{480,800},GfxRenderer{800,480},GfxRenderer{684,1216},GfxRenderer{1216,684},GfxRenderer{552,768},GfxRenderer{768,552}})
 for(int count : {0,1,2,4,7,30}) for(int top : {0,161,262}) for(int row : {0,76,116}) {
  auto box=PopUp::bounds(dims,count,top,row);
  assert(box.x>=0 && box.y>=0 && box.x+box.width<=dims.w && box.y+box.height<=dims.h);
  assert(dims.w-box.width-box.x*2<=1 && dims.h-box.height-box.y*2<=1);
  assert(box.rows<=count && box.rows<=7);
  auto plain=PopUp::bounds(dims,count,0,row);
  assert(box.x==plain.x && box.y==plain.y && box.rows==plain.rows);
 }
}
'''
with tempfile.TemporaryDirectory() as tmp:
 src=Path(tmp)/'bounds.cpp';src.write_text(code)
 for metalio in (0,1):
  exe=Path(tmp)/str(metalio)
  subprocess.run(['c++','-std=c++17',f'-DFREEINK_DEVICE_METALIO_EINK4_PLUS={metalio}','-I'+str(root/'src'),str(src),'-o',str(exe)],check=True)
  subprocess.run([str(exe)],check=True)
print('Popup bounds centered and inside all six device/orientation sizes, including reserved footer, row overrides and formerly top-anchored callers.')
