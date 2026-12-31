#!/usr/bin/env python3
"""Production Metalio swipe classification, rotation and theme-list paging."""
from pathlib import Path
import subprocess
import tempfile

root = Path(__file__).resolve().parents[2]
def function(source, signature):
    start = source.index(signature)
    end = source.index('{', start) + 1
    depth = 1
    while depth:
        depth += (source[end] == '{') - (source[end] == '}')
        end += 1
    return source[start:end] + '\n'

hal = (root / 'lib/hal_metalio/HalGPIO.cpp').read_text()
mapped = (root / 'src/system/MappedInputManager.cpp').read_text()
picker = (root / 'src/activity/settings/ThemePickerActivity.cpp').read_text()
list_start = picker.index('  if (screen_ == Screen::List && !themeActionPopup_ && mappedInput.hasTouch())')
list_branch = function(picker[list_start:], '  if (screen_ == Screen::List')

with tempfile.TemporaryDirectory(prefix='metalio-swipes-') as directory:
    p = Path(directory)
    (p / 'GfxRenderer.h').write_text('''#pragma once
class GfxRenderer {public:
 enum Orientation {Portrait,LandscapeClockwise,PortraitInverted,LandscapeCounterClockwise};
 Orientation orientation=Portrait;
 Orientation getOrientation()const{return orientation;}
 int getScreenWidth()const{return orientation==Portrait||orientation==PortraitInverted?684:1216;}
 int getFullScreenHeight()const{return orientation==Portrait||orientation==PortraitInverted?1216:684;}
};
''')
    (p / 'HalGPIO.h').write_text('''#pragma once
#include <cstdint>
#include "system/TouchGestureClassifier.h"
struct FakeInput {
 bool released=true;
 float sx=.5f,sy=.5f,ex=.5f,ey=.5f;
 bool hasTouch()const{return true;}
 bool isTouchPressed()const{return false;}
 bool wasTouchReleased()const{return released;}
 bool wasHomeKeyPressed()const{return false;}bool wasHomeKeyTapped()const{return false;}
 bool wasTouchPressedAt(float&,float&)const{return false;}
 bool isTouchHeldAt(float&,float&)const{return false;}
 bool wasTouchTap(float&,float&)const{return false;}
 unsigned long lastTouchHeldMs()const{return 150;}
 bool wasSwipe(float& a,float& b,float& c,float& d)const{a=sx;b=sy;c=ex;d=ey;return released;}
};
class HalGPIO {public:
 enum class TouchSwipe:uint8_t {None,Up,Down,Left,Right};
 FakeInput inputMgr;TouchGestureClassifier touchGesture;
 bool suppressTouchUntilRelease=false;
 uint8_t touchPressedEvents=0,touchReleasedEvents=0;
 TouchSwipe touchSwipeDirection=TouchSwipe::None;
 float touchSwipeStartNx=0,touchSwipeStartNy=0;
 TouchSwipe touchSwipe()const{return touchSwipeDirection;}
 void serviceTouchGestures();
};
extern HalGPIO gpio;
''')
    code = r'''
#include <algorithm>
#include <cassert>
#include <cmath>
#include <cstdio>
#include <initializer_list>
#include <GfxRenderer.h>
#include <HalGPIO.h>
#include "system/TouchOrientation.h"
struct SerialStub {template<class... A>void printf(const char*,A...){};} serial;
#define INX_SERIAL serial
unsigned long millis(){return 0;}
namespace BoardConfig {
struct Touch{int rawMinX=0,rawMaxX=1215,rawMinY=0,rawMaxY=683;};
struct Profile{Touch touch;} ACTIVE;
}
HalGPIO gpio;
const char* touchSwipeName(HalGPIO::TouchSwipe){return "test";}
const char* orientationName(GfxRenderer::Orientation){return "test";}
struct MappedInputManager {
 HalGPIO::TouchSwipe swipeForRenderer(const GfxRenderer&)const;
 bool hasTouch()const{return true;}
 bool wasTouchSwipeUpForRenderer(const GfxRenderer&)const;
 bool wasTouchSwipeDownForRenderer(const GfxRenderer&)const;
};
namespace HomeTheme {int count(){return 17;}int sleepCount(){return 12;}}
int themePageCapacity(const GfxRenderer&,bool){return 5;}
constexpr int kSleepFixedOptionCount=2;
struct ThemePickerActivity {
 enum class Screen{List,Other};Screen screen_=Screen::List;
 bool themeActionPopup_=false,sleepMode_=false;int listCursor_=0,renders=0;
 GfxRenderer renderer;MappedInputManager mappedInput;
 void render(){++renders;}void pageThemeList(int);void swipeLoop();
};
''' + function(hal, 'void HalGPIO::serviceTouchGestures()')
    for signature in ['HalGPIO::TouchSwipe MappedInputManager::swipeForRenderer(',
                      'bool MappedInputManager::wasTouchSwipeUpForRenderer(',
                      'bool MappedInputManager::wasTouchSwipeDownForRenderer(']:
        code += function(mapped, signature)
    code += function(picker, 'void ThemePickerActivity::pageThemeList(')
    code += 'void ThemePickerActivity::swipeLoop(){\n' + list_branch + '}\n'
    code += r'''
void gesture(float dx,float dy){
 gpio.inputMgr={};gpio.inputMgr.ex+=dx/1215.f;gpio.inputMgr.ey+=dy/683.f;
 gpio.touchGesture={};gpio.touchGesture.update(gpio.inputMgr,1215,683);gpio.serviceTouchGestures();
}
int main(){
 using S=HalGPIO::TouchSwipe;MappedInputManager input;GfxRenderer r;unsigned cases=0;
 for(auto orientation:{GfxRenderer::Portrait,GfxRenderer::LandscapeClockwise,GfxRenderer::PortraitInverted,GfxRenderer::LandscapeCounterClockwise}){
  r.orientation=orientation;
  for(float dx:{-140.f,-80.f,-28.f,0.f,28.f,80.f,140.f})for(float dy:{-90.f,-60.f,0.f,60.f,90.f}){
   if(std::abs(dx)<20&&std::abs(dy)<20)continue;
   gesture(dx,dy);
   S expected=std::abs(dy)>std::abs(dx)?(dy<0?S::Up:S::Down):(dx<0?S::Left:S::Right);
   assert(gpio.touchSwipe()==expected);
   float sx,sy,ex,ey;
   inx::touch::nativeToScreen(orientation,.5f,.5f,sx,sy);
   inx::touch::nativeToScreen(orientation,.5f+dx/1215.f,.5f+dy/683.f,ex,ey);
   float xx=(ex-sx)*r.getScreenWidth(),yy=(ey-sy)*r.getFullScreenHeight();
   S logical=std::abs(yy)>std::abs(xx)?(yy<0?S::Up:S::Down):(xx<0?S::Left:S::Right);
   assert(input.swipeForRenderer(r)==logical);++cases;
  }
 }
 // Before: 80 physical pixels upward and 60 sideways was labeled Down in
 // native coordinates, then Left in portrait. The list ignored that swipe.
 assert(60.f/683>80.f/1215);
 ThemePickerActivity page;gesture(-80,60);
 assert(input.swipeForRenderer(page.renderer)==S::Up);
 page.swipeLoop();assert(page.listCursor_==6&&page.renders==1);
 page.swipeLoop();assert(page.listCursor_==11&&page.renders==2);
 page.swipeLoop();assert(page.listCursor_==16&&page.renders==3);
 page.swipeLoop();assert(page.listCursor_==16&&page.renders==3);
 gesture(80,-60);page.swipeLoop();assert(page.listCursor_==11&&page.renders==4);
 gesture(30,120);page.swipeLoop();assert(page.listCursor_==11&&page.renders==4); // real horizontal stays horizontal
 page.sleepMode_=true;page.listCursor_=0;gesture(-80,60);page.swipeLoop();assert(page.listCursor_==8);
 gesture(80,-60);page.swipeLoop();assert(page.listCursor_==3);
 gpio.suppressTouchUntilRelease=true;gesture(-80,60);assert(gpio.touchSwipe()==S::None);
 gpio.suppressTouchUntilRelease=false;gpio.inputMgr.released=false;gpio.serviceTouchGestures();assert(gpio.touchSwipe()==S::None);
 printf("%u Metalio pixel-distance/rotation cases; diagonal-up regression, Home/Sleep theme paging, boundaries and suppression passed\n",cases);
}
'''
    (p / 'main.cpp').write_text(code)
    subprocess.run(['c++', '-std=c++17', '-Wall', '-Wextra', '-Werror', '-fsanitize=address,undefined',
                    '-DFREEINK_DEVICE_METALIO_EINK4_PLUS=1', '-I'+str(p), '-I'+str(root/'src'),
                    str(p/'main.cpp'), str(root/'src/system/TouchOrientationMetalio.cpp'), '-o', str(p/'swipes')], check=True)
    subprocess.run([str(p/'swipes')], check=True)
