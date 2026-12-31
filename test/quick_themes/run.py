#!/usr/bin/env python3
from pathlib import Path
import subprocess,tempfile
ROOT=Path(__file__).resolve().parents[2]
code=r'''
#include "activity/page/components/home/ThemeHold.h"
#include "activity/settings/QuickThemeLayout.h"
#include <cassert>
#include <cstdio>
int main(){
 home::ThemeHold hold;
 constexpr auto deadline=100+home::ThemeHold::thresholdMs;
 assert(!hold.update(true,true,100,200,100));
 assert(!hold.update(true,true,100,200,600)); // Existing widget hold still owns release before 1.5s.
 assert(!hold.update(true,true,100,200,deadline-1));
 assert(hold.update(true,true,102,202,deadline));
 assert(!hold.update(true,true,100,200,3000)); // Only once during a held contact.
 assert(!hold.update(false,true,100,200,3100));
 assert(!hold.update(true,true,100,200,3200));
 assert(!hold.update(true,true,200,200,3300));
 assert(!hold.update(true,true,100,200,5000)); // Swiping away cannot turn back into a hold.
 hold.update(false,false,0,0,5100);
 assert(!hold.update(true,false,100,20,5200));
 assert(!hold.update(true,true,100,200,8000)); // Starting on menu/header must not enter the switcher.
 hold.update(false,false,0,0,8100);
 assert(!hold.update(true,true,100,200,0xffffff00u));
 assert(hold.update(true,true,100,200,0xffffff00u+home::ThemeHold::thresholdMs));
 for(auto size:{std::pair<int,int>{480,800},{684,1216},{552,768},{800,480},{1216,684},{768,552}}){
  auto p=quick_theme::layout(size.first,size.second,100,30,20);
  assert(p.center.x>=0&&p.center.y>=130&&p.center.x+p.center.width<=size.first);
  assert(p.center.y+p.center.height<p.dotsY&&p.dotsY<p.add.y);
  assert(p.previous.x+p.previous.width<p.center.x&&p.next.x>p.center.x+p.center.width);
  assert(p.customize.x>=0&&p.customize.x+p.customize.width<p.add.x);
  assert(p.close.x>=0&&p.close.x+p.close.width<p.customize.x);
  assert(p.trash.x>p.center.x&&p.trash.x+p.trash.width<p.center.x+p.center.width);
  assert(p.trash.y>p.center.y&&p.trash.y+p.trash.height<p.center.y+p.center.height);
  assert(p.add.x+p.add.width<=size.first&&p.add.y+p.add.height<=size.second);
  assert(p.center.contains(p.center.x+p.center.width/2,p.center.y+p.center.height/2));
 }
 puts("Quick themes: configured hold threshold, release, swipe cancellation, header exclusion, timer wrap and six screen layouts passed");
}
'''
with tempfile.TemporaryDirectory(prefix='quick-theme-test-') as d:
 p=Path(d);(p/'test.cpp').write_text(code)
 subprocess.run(['c++','-std=c++17','-Wall','-Wextra','-Werror','-fsanitize=address,undefined','-I'+str(ROOT/'src'),str(p/'test.cpp'),'-o',str(p/'test')],check=True)
 subprocess.run([str(p/'test')],check=True)
