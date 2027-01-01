#!/usr/bin/env python3
"""Production sleep entry/hint and renderer overlay hooks: final wallpaper + lock text."""
from pathlib import Path
import subprocess,tempfile
ROOT=Path(__file__).resolve().parents[2]
sleep=(ROOT/'src/activity/system/SleepActivity.cpp').read_text()
gfx=(ROOT/'lib/GfxRenderer/GfxRenderer.cpp').read_text()
def function(source,signature):
 start=source.index(signature);end=source.index('{',start)+1;depth=1
 while depth:
  depth+=(source[end]=='{')-(source[end]=='}');end+=1
 return source[start:end]
code=r'''
#include <algorithm>
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>
#define FREEINK_DEVICE_PICCO 1
struct SystemSetting {
 enum SLEEP_SCREEN_MODE {TRANSPARENT,BLANK,CUSTOM,COVER,WIDGET};
 enum {PICCO_TOGGLE_LIGHT,PICCO_TOGGLE_LOCK};
};
struct Settings {uint8_t sleepScreen=0,piccoToggleMode=0;void setSleepCustomBmpFromInput(const char*){}} SETTINGS;
struct Theme {uint8_t sleepScreenMode=0;const char* sleepCustomBmp="";} theme;
namespace HomeTheme {const Theme& sleep(){return theme;}}
namespace BoardConfig {enum class DisplayController {UC8179,OTHER};struct {DisplayController displayController=DisplayController::OTHER;} ACTIVE;}
struct {bool locked=false;bool isSliderLocked()const{return locked;}} gpio;
namespace HalDisplay {enum RefreshMode {FAST_REFRESH};}
namespace EpdFontFamily {enum Style {BOLD};}
int systemFontId(){return 10;}
struct Rect {int x=0,y=0,w=0,h=0;bool contains(int px,int py)const{return px>=x&&py>=y&&px<x+w&&py<y+h;}};
struct GfxRenderer {
 enum RenderMode {BW,GRAYSCALE_LSB,GRAYSCALE_MSB,GRAY2_LSB,GRAY2_MSB};
 mutable RenderMode mode=BW;
 int width,height;mutable std::vector<uint8_t> write,active,lsb,msb,glass;
 mutable Rect hint;mutable int textDraws=0,submits=0;
 void(*frameOverlay_)(void*)=nullptr;void* frameOverlayContext_=nullptr;mutable bool composingOverlay_=false;
 struct Display {
  GfxRenderer* g;
  uint8_t* getFrameBuffer()const{return g->write.data();}
  void displayBuffer(HalDisplay::RefreshMode)const{g->active=g->glass=g->write;++g->submits;}
  void copyGrayscaleLsbBuffers(const uint8_t*)const{g->lsb=g->write;}
  void copyGrayscaleMsbBuffers(const uint8_t*)const{g->msb=g->write;}
 } display;
 void pixel(int x,int y,bool ink)const{assert(x>=0&&y>=0&&x<width&&y<height);write[y*width+x]=!ink;}
 struct Rectangle {
  GfxRenderer* g;
  void fill(int x,int y,int w,int h,bool ink,bool){
   g->hint={x,y,w,h};for(int yy=y;yy<y+h;++yy)for(int xx=x;xx<x+w;++xx)g->pixel(xx,yy,ink);
  }
  void render(int x,int y,int w,int h,bool ink,bool){
   for(int xx=x;xx<x+w;++xx){g->pixel(xx,y,ink);g->pixel(xx,y+h-1,ink);}
   for(int yy=y;yy<y+h;++yy){g->pixel(x,yy,ink);g->pixel(x+w-1,yy,ink);}
  }
 } rectangle;
 struct Text {
  GfxRenderer* g;
  int getWidth(int,const char* s,EpdFontFamily::Style)const{return std::string(s).size()*7;}
  int getLineHeight(int)const{return 20;}
  void render(int f,int x,int y,const char* s,bool ink,EpdFontFamily::Style style){
   ++g->textDraws;
   for(int yy=y;yy<y+20;++yy)for(int xx=x;xx<x+getWidth(f,s,style);++xx)if((xx+yy)%3)g->pixel(xx,yy,ink);
  }
 } text;
 GfxRenderer(int w,int h,int previous):width(w),height(h),write(w*h,previous),active(write),glass(write),display{this},rectangle{this},text{this}{}
 int getScreenWidth()const{return width;}int getScreenHeight()const{return height;}
 void setRenderMode(RenderMode m)const{mode=m;}
 void setFrameOverlay(void(*draw)(void*),void* context){frameOverlay_=draw;frameOverlayContext_=context;}
 void syncWriteBufferFromActive()const{write=active;}
 void displayWindow(Rect,HalDisplay::RefreshMode)const{glass=write;++submits;}
 void composeFrameOverlay()const;
 void displayBuffer(HalDisplay::RefreshMode mode=HalDisplay::FAST_REFRESH)const;
 void copyGrayscaleLsbBuffers()const;
 void copyGrayscaleMsbBuffers()const;
};
static int quality=0;
uint8_t imagePixel(int x,int y,int kind){return (x/11+y/13+kind)%4;}
void drawImage(GfxRenderer& g,int kind){
 for(int y=0;y<g.height;++y)for(int x=0;x<g.width;++x){
  const auto level=imagePixel(x,y,kind);
  g.write[y*g.width+x]=g.mode==GfxRenderer::BW?level>=2:
    (g.mode==GfxRenderer::GRAY2_LSB||g.mode==GfxRenderer::GRAYSCALE_LSB)?(level&1):(level>>1);
 }
}
struct Activity {void onEnter(){}};
struct SleepActivity:Activity {
 GfxRenderer& renderer;
 void onEnter();void renderSliderLockHint()const;
 void renderImage(int kind){
  renderer.setRenderMode(GfxRenderer::BW);drawImage(renderer,kind);
  if(!quality){renderer.displayBuffer();return;}
  if(quality==1)renderer.displayBuffer();
  renderer.setRenderMode(quality==1?GfxRenderer::GRAYSCALE_LSB:GfxRenderer::GRAY2_LSB);
  drawImage(renderer,kind);const auto lsbMode=renderer.mode;renderer.copyGrayscaleLsbBuffers();assert(renderer.mode==lsbMode);
  renderer.setRenderMode(quality==1?GfxRenderer::GRAYSCALE_MSB:GfxRenderer::GRAY2_MSB);
  drawImage(renderer,kind);const auto msbMode=renderer.mode;renderer.copyGrayscaleMsbBuffers();assert(renderer.mode==msbMode);
  renderer.glass.resize(renderer.lsb.size());
  for(size_t i=0;i<renderer.glass.size();++i)renderer.glass[i]=renderer.lsb[i]|(renderer.msb[i]<<1);
  ++renderer.submits;renderer.setRenderMode(GfxRenderer::BW);
  // Grayscale cleanup leaves white in the write buffer and an older active base.
  // Neither is a valid wallpaper to resubmit after the grayscale image.
  std::fill(renderer.write.begin(),renderer.write.end(),1);
 }
 void renderCustomSleepScreen(){renderImage(1);}void renderCoverSleepScreen(){renderImage(2);}
 void renderTransparentSleepScreen(){renderImage(3);}void renderBlankSleepScreen(){renderImage(4);}
 void renderWidgetSleepScreen(){renderImage(5);}void renderDefaultSleepScreen(){renderImage(6);}
};
static void prepareSleepImageBuffer(GfxRenderer&){}
'''
for signature in ['void GfxRenderer::composeFrameOverlay()', 'void GfxRenderer::displayBuffer(',
                  'void GfxRenderer::copyGrayscaleLsbBuffers()', 'void GfxRenderer::copyGrayscaleMsbBuffers()']:
 code+=function(gfx,signature)+'\n'
code+=function(sleep,'void SleepActivity::onEnter()')+'\n'+function(sleep,'void SleepActivity::renderSliderLockHint()')
code+=r'''
int main(){
 for(int mode:{SystemSetting::CUSTOM,SystemSetting::COVER})for(int q:{0,1,2})
 for(bool locked:{false,true})for(int toggle:{SystemSetting::PICCO_TOGGLE_LIGHT,SystemSetting::PICCO_TOGGLE_LOCK})
 for(auto size:{std::pair<int,int>{480,800},{800,480}})for(int previous:{0,1}){
  quality=q;theme.sleepScreenMode=SETTINGS.sleepScreen=mode;SETTINGS.piccoToggleMode=toggle;gpio.locked=locked;
  GfxRenderer g(size.first,size.second,previous);SleepActivity activity{{},g};activity.onEnter();
  const bool hintExpected=locked&&toggle==SystemSetting::PICCO_TOGGLE_LOCK;
  assert((g.textDraws>0)==hintExpected);assert(!g.frameOverlay_&&!g.frameOverlayContext_);
  assert(g.submits==(q==1?2:1)); // No separate hint window/fullscreen submission.
  if(hintExpected)assert(g.textDraws==(q==0?1:q==1?3:2));
  size_t black=0,paper=0;
  for(int y=0;y<g.height;++y)for(int x=0;x<g.width;++x){
   const int pixel=g.glass[y*g.width+x];
   if(hintExpected&&g.hint.contains(x,y)){black+=pixel==0;paper+=pixel==(q?3:1);continue;}
   const int expected=imagePixel(x,y,mode==SystemSetting::CUSTOM?1:2);
   assert(pixel==(q?expected:expected>=2));
  }
  if(hintExpected)assert(black>100&&paper>100);
 }
 puts("Picco Light + Lock: selected wallpaper and text retained in BW/medium/HQ, both orientations, locked/unlocked/light-only; no stale footer refresh");
}
'''
with tempfile.TemporaryDirectory(prefix='picco-lock-wallpaper-') as d:
 p=Path(d);(p/'test.cpp').write_text(code)
 subprocess.run(['c++','-std=c++17','-O2','-Wall','-Wextra','-Werror','-fsanitize=address,undefined',str(p/'test.cpp'),'-o',str(p/'test')],check=True)
 subprocess.run([str(p/'test')],check=True)
