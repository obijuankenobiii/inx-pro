#!/usr/bin/env python3
"""Check landscape TOC capacity and Metalio text-AA axis remapping."""
from pathlib import Path
import subprocess
import tempfile

root = Path(__file__).resolve().parents[2]
toc = (root / 'src/activity/reader/Epub/TocSidebar.cpp').read_text()
gfx = (root / 'lib/GfxRenderer/GfxRenderer.cpp').read_text()


def function(source, signature):
    start = source.index(signature)
    end = source.index('{', start) + 1
    depth = 1
    while depth:
        depth += (source[end] == '{') - (source[end] == '}')
        end += 1
    return source[start:end] + '\n'


code = r'''
#include <algorithm>
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <utility>
#include <vector>
#include "system/UiLayout.h"
struct Logger {template<class... T> void printf(const char*,T...)const{}};
static Logger INX_SERIAL;
unsigned long millis(){return 0;}
int systemFontId(){return 0;}
struct Display {
  std::vector<std::pair<uint8_t,bool>> animations;
  unsigned images=0;
  uint8_t speed=1;
  bool shown=true;
  void setTextAaAnimation(uint8_t mode,bool reverse){animations.emplace_back(mode,reverse);}
  void setTextAaAnimationSpeed(uint8_t value){speed=value;}
  bool displayGray16Image(const uint8_t* pixels,bool turnOff,bool fast) {
    assert(pixels && turnOff && !fast);++images;return shown;
  }
};
class GfxRenderer {
 public:
  enum Orientation {Portrait,LandscapeClockwise,PortraitInverted,LandscapeCounterClockwise};
  enum RenderMode {BW,NATIVE_GRAY16};
  Orientation orientation=Portrait;
  int panelWidth=1216,panelHeight=684,reserved=0;
  struct Text {int lineHeight=44;int getLineHeight(int)const{return lineHeight;}} text;
  mutable Display display;
  uint8_t pixel=0;
  uint8_t* gray16Buffer_=&pixel;
  RenderMode renderMode=NATIVE_GRAY16;
  Orientation getOrientation()const{return orientation;}
  int getScreenWidth()const{return orientation==Portrait || orientation==PortraitInverted?panelHeight:panelWidth;}
  int getScreenHeight()const{return (orientation==Portrait || orientation==PortraitInverted?panelWidth:panelHeight)-reserved;}
  void setTextAaAnimation(uint8_t,bool=false)const;
  bool commitGrayscale16Text(uint8_t,bool=false,uint8_t=1);
};
struct ButtonBounds {int x,y,width,height;};
class TocSidebar {
 public:
  explicit TocSidebar(GfxRenderer& value):renderer(value){}
  GfxRenderer& renderer;
  int rowScanIndex=31,tocCount=31;
  std::vector<int> visibleItems=std::vector<int>(31,0);
  int width()const;int top()const;int height()const;
  int headerHeight()const;int footerHeight()const;int rowHeight()const;
  int visibleRows()const;int maxScroll()const;ButtonBounds syncButtonBounds()const;
};
'''
for name in ['padding', 'footerPadding']:
    start = toc.index('constexpr int ' + name + ' =')
    code += toc[start:toc.index(';', start) + 1] + '\n'
for name in ['width', 'top', 'height', 'headerHeight', 'footerHeight', 'rowHeight', 'visibleRows', 'maxScroll']:
    code += function(toc, 'int TocSidebar::' + name + '() const')
code += function(toc, 'ButtonBounds TocSidebar::syncButtonBounds() const')
code += function(gfx, 'void GfxRenderer::setTextAaAnimation(')
code += '#if FREEINK_DEVICE_METALIO_EINK4_PLUS\n'
code += function(gfx, 'bool GfxRenderer::commitGrayscale16Text(') + '#endif\n'
code += r'''
int main() {
  GfxRenderer renderer;TocSidebar sidebar(renderer);
  for(auto dims : {std::pair<int,int>{1216,684},{800,480},{768,552}}) {
    renderer.panelWidth=dims.first;renderer.panelHeight=dims.second;
    for(auto rotation : {GfxRenderer::Portrait,GfxRenderer::PortraitInverted,
                         GfxRenderer::LandscapeClockwise,GfxRenderer::LandscapeCounterClockwise}) {
      renderer.orientation=rotation;
      const bool landscape=rotation==GfxRenderer::LandscapeClockwise || rotation==GfxRenderer::LandscapeCounterClockwise;
      for(int reserved : {0,96}) for(int lineHeight : {24,28,44,58}) {
        renderer.reserved=reserved;renderer.text.lineHeight=lineHeight;
        const int percent=landscape?82:(FREEINK_DEVICE_EEGO_A4?84:80);
        assert(sidebar.height()==renderer.getScreenHeight()*percent/100);
        const int lastRowBottom=sidebar.top()+sidebar.headerHeight()+sidebar.visibleRows()*sidebar.rowHeight();
        const auto footer=sidebar.syncButtonBounds();
        assert(lastRowBottom<=footer.y && footer.y-lastRowBottom<sidebar.rowHeight());
        assert(footer.y+footer.height<=renderer.getScreenHeight()-UiLayout::PAGE_INSET);
        assert(sidebar.maxScroll()+sidebar.visibleRows()==sidebar.tocCount);
      }
    }
  }
  for(auto rotation : {GfxRenderer::Portrait,GfxRenderer::PortraitInverted,
                       GfxRenderer::LandscapeClockwise,GfxRenderer::LandscapeCounterClockwise}) {
    renderer.orientation=rotation;
    const bool landscape=rotation==GfxRenderer::LandscapeClockwise || rotation==GfxRenderer::LandscapeCounterClockwise;
    for(uint8_t mode : {0,1,2,3}) for(bool reverse : {false,true}) {
      renderer.display.animations.clear();renderer.setTextAaAnimation(mode,reverse);
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
      const uint8_t expected=landscape && (mode==1 || mode==2)?3-mode:mode;
      assert(renderer.display.animations.size()==1);
      assert(renderer.display.animations[0]==std::make_pair(expected,reverse));
      renderer.display.animations.clear();renderer.renderMode=GfxRenderer::NATIVE_GRAY16;
      assert(renderer.commitGrayscale16Text(mode,reverse,2));
      assert(renderer.display.animations.size()==2 && renderer.display.speed==2);
      const uint8_t committedMode=mode==0?3:expected;
      assert(renderer.display.animations[0]==std::make_pair(committedMode,reverse));
      assert(renderer.display.animations[1]==std::make_pair(uint8_t{0},false));
      assert(renderer.renderMode==GfxRenderer::BW);
#else
      (void)landscape;assert(renderer.display.animations.empty());
#endif
    }
  }
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
  renderer.display.animations.clear();renderer.gray16Buffer_=nullptr;
  assert(!renderer.commitGrayscale16Text(1) && renderer.display.animations.empty());
#endif
  std::puts("Landscape EPUB: TOC capacity/final-row bounds and text-AA axis mapping passed for all rotations");
}
'''
with tempfile.TemporaryDirectory(prefix='inx-epub-landscape-') as temp:
    path = Path(temp)
    (path / 'test.cpp').write_text(code)
    for metalio, eego in [(1, 0), (0, 1), (0, 0)]:
        binary = path / f'test-{metalio}-{eego}'
        subprocess.run(['c++', '-std=c++17', '-Wall', '-Wextra', '-Werror',
                        '-Wno-unused-function', '-Wno-unused-variable', '-fsanitize=address,undefined',
                        '-DFREEINK_DEVICE_METALIO_EINK4_PLUS=' + str(metalio),
                        '-DFREEINK_DEVICE_EEGO_A4=' + str(eego), '-I' + str(root / 'src'),
                        str(path / 'test.cpp'), '-o', str(binary)], check=True)
        subprocess.run([str(binary)], check=True)
