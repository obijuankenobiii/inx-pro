#!/usr/bin/env python3
"""The selector container is full-width; widget previews apply their own inset once."""
from pathlib import Path
import re,subprocess,tempfile
ROOT=Path(__file__).resolve().parents[2]
s=(ROOT/'src/activity/settings/ThemePickerActivity.cpp').read_text()
def function(signature):
 start=s.index(signature);end=s.index('{',start)+1;depth=1
 while depth:
  depth+=(s[end]=='{')-(s[end]=='}');end+=1
 return s[start:end]
constants='\n'.join(re.findall(r'constexpr int kWidgetGrid(?:Columns|Rows) = \d+;',s))
code='''#include <algorithm>
#include <cassert>
#include "system/UiLayout.h"
struct GfxRenderer {int w,h;int getScreenWidth()const{return w;}int getScreenHeight()const{return h;}};
namespace navigation {namespace Menu {constexpr int headerContentTop=40,iconSize=40;}}
'''+constants+'\n'+function('struct WidgetGridBounds')+';\n'+function('WidgetGridBounds widgetGridBounds(')+'''
int main(){
 for(auto screen:{GfxRenderer{480,800},GfxRenderer{684,1216},GfxRenderer{960,1280},GfxRenderer{800,480},GfxRenderer{1216,684}}){
  auto box=widgetGridBounds(screen);
  assert(box.gridX==0&&box.width==screen.w&&box.cellWidth==screen.w);
  assert(box.gridY>=box.header&&box.cellHeight>0);
  assert(box.gridY+box.cellHeight*2+12<=screen.h);
 }
}
'''
with tempfile.TemporaryDirectory(prefix='widget-preview-width-') as directory:
 p=Path(directory);(p/'test.cpp').write_text(code)
 for device in ['default','metalio','eego']:
  exe=p/device
  subprocess.run(['c++','-std=c++17','-Wall','-Wextra','-Werror','-fsanitize=address,undefined',
   '-DFREEINK_DEVICE_METALIO_EINK4_PLUS='+str(int(device=='metalio')),
   '-DFREEINK_DEVICE_EEGO_A4='+str(int(device=='eego')),'-I'+str(ROOT/'src'),str(p/'test.cpp'),'-o',str(exe)],check=True)
  subprocess.run([str(exe)],check=True)
print('Full-width selector and shared preview/tap geometry passed on default, Metalio and EEGO sizes, portrait/landscape')
