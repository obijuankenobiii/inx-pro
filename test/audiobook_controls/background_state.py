#!/usr/bin/env python3
"""Production session ownership, reserved canvas and touch-coordinate contracts."""
from pathlib import Path
import subprocess,tempfile
root=Path(__file__).resolve().parents[2]
def method(source,signature):
 start=source.index(signature);end=source.index('{',start)+1;depth=1
 while depth:
  if source[end]=='{':depth+=1
  elif source[end]=='}':depth-=1
  end+=1
 return source[start:end]
renderer=(root/'lib/GfxRenderer/GfxRenderer.cpp').read_text()
input_source=(root/'src/system/MappedInputManager.cpp').read_text()
touch=(root/'src/system/TouchOrientationMetalio.cpp').read_text()
service=(root/'src/system/BackgroundAudio.cpp').read_text()
code=r'''
#include <algorithm>
#include <atomic>
#include <cassert>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <functional>
#include <memory>
#include <string>
#include <vector>
#include <AudioSoftLock.h>
#include "system/UiLayout.h"
std::vector<std::string> logs;
struct SerialStub {
 template<class... A> void printf(const char* format,A... args){
  char text[1024];std::snprintf(text,sizeof(text),format,args...);logs.emplace_back(text);
 }
 void println(const char* text){logs.emplace_back(text);}
} Serial;
#define INX_SERIAL Serial
struct GfxRenderer {
 enum Orientation {Portrait,LandscapeClockwise,PortraitInverted,LandscapeCounterClockwise};
 int panelWidth=1216,panelHeight=684;std::atomic<int> reservedBottomInset_{0};
 Orientation orientation=Portrait;
 void (*frameOverlay_)(void*)=nullptr;void* frameOverlayContext_=nullptr;
 mutable bool composingOverlay_=false;
 int getScreenHeight()const;int getFullScreenHeight()const;int getScreenWidth()const;
 void composeFrameOverlay()const;
 void setReservedBottomInset(int pixels){reservedBottomInset_=pixels;}
 void setFrameOverlay(void(*fn)(void*),void* context){frameOverlay_=fn;frameOverlayContext_=context;}
 void clearScreen(uint8_t){}void displayBuffer(){}
 void setOrientation(Orientation o){orientation=o;} Orientation getOrientation()const{return orientation;}
};
bool drawerOpen=false;
bool lightDrawerOpen(GfxRenderer&){return drawerOpen;}
namespace inx::touch {
void nativeToScreen(GfxRenderer::Orientation,float,float,float&,float&);
void screenToNative(GfxRenderer::Orientation,float,float,float&,float&);
}
struct MappedInputManager {
 void setInvertDirectionalAxes180(bool){}
 void mapNativeTouchToScreen(const GfxRenderer&,float,float,float&,float&)const;
 void mapScreenTouchToNative(const GfxRenderer&,float,float,float&,float&)const;
};
unsigned opened=0,closed=0,renders=0;
bool failOpening=false;
struct Mp3ReaderActivity {
 std::string path_;
 std::unique_ptr<int> audio_;
 std::function<void()> onGoBack_,dismissToc_;
 std::function<void(const std::string&)> onOpenAudio_;
 bool background_=false,tocDrawerVisible_=false,metadataVisible_=false,volumePopupVisible_=false;
 AudioSoftLock softLock_;
 std::atomic<uint32_t> playbackPositionMs_{0};
 Mp3ReaderActivity(GfxRenderer&,MappedInputManager&,std::string path,std::function<void()> back,
                   std::function<void(const std::string&)> open):path_(path),onGoBack_(back),onOpenAudio_(open){}
 void onEnter(){
  ++opened;
  if(failOpening){auto back=onGoBack_;if(back)back();return;}
  audio_=std::make_unique<int>(1);
 }
 void onExit(){audio_.reset();++closed;}
 void setVolumeFromDrawer(uint8_t){}
 void renderPlaybackScreen(){++renders;}void renderSoftLockScreen(){++renders;}
 void saveProgress(){}void loop(){}
};
struct BackgroundAudio {
 enum class View {None,Player,Background,VolumeOverlay};View view_=View::None;
 GfxRenderer* renderer_=nullptr;MappedInputManager* input_=nullptr;
 std::unique_ptr<Mp3ReaderActivity> player_;
 uint32_t lastMiniRenderMs_=0;std::vector<int> pendingActions_;bool miniTouch_=false;bool reading_=false;
 bool readingPageReady_=false;uint8_t volumePercent_=80;std::function<bool()> redraw_;
 ~BackgroundAudio();
 bool active()const;bool isSoftLocked()const;
 bool hasModal()const{return false;}void closeOverlay(bool){}
 int miniHeight()const;void updateViewport();void setReadingContext(bool);
 void open(const std::string&,std::function<void()>,std::function<void(const std::string&)>={});
 void leavePlayer();void loopPlayer();void stop(bool redraw=true);
};
'''.replace(')>={}',')> = {}')
for signature in ('int GfxRenderer::getScreenWidth()','int GfxRenderer::getScreenHeight()',
                  'int GfxRenderer::getFullScreenHeight()','void GfxRenderer::composeFrameOverlay()'):
 code+='\n'+method(renderer,signature)
code+='\nnamespace inx::touch {\n'+method(touch,'void nativeToScreen(')+'\n'+method(touch,'void screenToNative(')+'\n}\n'
for signature in ('void MappedInputManager::mapNativeTouchToScreen(', 'void MappedInputManager::mapScreenTouchToNative('):
 code+='\n'+method(input_source,signature)
for signature in ('BackgroundAudio::~BackgroundAudio()', 'bool BackgroundAudio::active()', 'bool BackgroundAudio::isSoftLocked()',
                  'void BackgroundAudio::setReadingContext(', 'int BackgroundAudio::miniHeight()', 'void BackgroundAudio::updateViewport()', 'void BackgroundAudio::open(',
                  'void BackgroundAudio::leavePlayer()', 'void BackgroundAudio::loopPlayer()', 'void BackgroundAudio::stop('):
 code+='\n'+method(service,signature)
code+=r'''
int main(){
 GfxRenderer r;MappedInputManager input;
 for(auto orientation:{GfxRenderer::Portrait,GfxRenderer::LandscapeClockwise,GfxRenderer::PortraitInverted,GfxRenderer::LandscapeCounterClockwise}){
  r.orientation=orientation;r.reservedBottomInset_=164;
  assert(r.getScreenHeight()==r.getFullScreenHeight()-164);
  for(float xx:{.1f,.5f,.9f}) for(float yy:{.1f,.3f,.6f}){
   float nx,ny,cx,cy,rx,ry;
   inx::touch::screenToNative(orientation,xx,yy,nx,ny);
   input.mapNativeTouchToScreen(r,nx,ny,cx,cy);
   assert(std::abs(cx-xx)<.00001f && std::abs(cy*r.getScreenHeight()-yy*r.getFullScreenHeight())<.001f);
   input.mapScreenTouchToNative(r,cx,cy,rx,ry);
   assert(std::abs(rx-nx)<.00001f && std::abs(ry-ny)<.00001f);
  }
 }
 unsigned overlays=0;
 r.frameOverlayContext_=&overlays;
 r.frameOverlay_=[](void* p){++*static_cast<unsigned*>(p);};
 r.composeFrameOverlay();assert(overlays==1 && !r.composingOverlay_);
 r.frameOverlayContext_=&r;r.frameOverlay_=[](void* p){auto& rr=*static_cast<GfxRenderer*>(p);assert(rr.getScreenHeight()==rr.getFullScreenHeight()-rr.reservedBottomInset_.load());rr.composeFrameOverlay();};
 r.composeFrameOverlay();assert(!r.composingOverlay_ && r.getScreenHeight()<r.getFullScreenHeight());
 r.setOrientation(GfxRenderer::Portrait);
 std::weak_ptr<int> oldView;
 {
  BackgroundAudio audio;audio.renderer_=&r;audio.input_=&input;
  auto owner=std::make_shared<int>(0);oldView=owner;
  audio.open("/book.m4b",[owner]{});owner.reset();
  auto* controller=audio.player_.get();audio.player_->playbackPositionMs_.store(12345);
  assert(opened==1 && closed==0 && !oldView.expired());
  audio.leavePlayer();assert(oldView.expired());
  assert(r.reservedBottomInset_==0); // main pages float without changing content height
  audio.setReadingContext(true);
  assert(audio.active() && audio.player_.get()==controller && closed==0);
  assert(r.reservedBottomInset_==0); // Only the open drawer reserves mini-player space.
  drawerOpen=true;audio.updateViewport();
  assert(r.reservedBottomInset_==audio.miniHeight() && r.getScreenHeight()<r.getFullScreenHeight());
  drawerOpen=false;audio.updateViewport();assert(r.reservedBottomInset_==0);
  unsigned backs=0;audio.open("/book.m4b",[&]{++backs;});
  assert(audio.player_.get()==controller && opened==1 && closed==0 && r.reservedBottomInset_==0);
  assert(audio.player_->playbackPositionMs_.load()==12345);
  audio.player_->onGoBack_();assert(backs==1);
  audio.open("/another.m4b",[]{});assert(opened==2 && closed==1 && audio.active());
  audio.stop();assert(closed==2 && !audio.active() && r.reservedBottomInset_==0);
 }
 assert(closed==2);
 {
  BackgroundAudio audio;audio.renderer_=&r;audio.input_=&input;
  auto pathOwner=std::make_unique<std::string>("/Pierce Brown/"+std::string(200,'x')+".m4b");
  failOpening=true;unsigned returns=0;
  const auto beforeLogs=logs.size();
  audio.open(*pathOwner,[&]{
   ++returns;pathOwner.reset(); // Returning to Library destroys the foreground view's path.
   audio.leavePlayer();
   std::string overwritten(1024,'z');assert(overwritten.size()==1024);
  });
  assert(returns==1 && !pathOwner && !audio.active());
  for(size_t i=beforeLogs;i<logs.size();++i)
   assert(logs[i].find("[AUDIO][SESSION] started")==std::string::npos);
  assert(!audio.player_ && audio.view_==BackgroundAudio::View::None);
  assert(closed==3 && r.reservedBottomInset_==0);
  audio.stop(false);assert(closed==3);
  failOpening=false;
  audio.open("/Pierce Brown/"+std::string(200,'y')+".m4b",[]{});
  const std::string expected=audio.player_->path_;
  audio.player_->audio_.reset();
  audio.open(audio.player_->path_,[]{}); // stop() destroys the argument's former owner.
  assert(audio.active() && audio.player_->path_==expected);
  audio.stop(false);assert(closed==5);
 }
 puts("Production session: failed startup can destroy the caller path safely; no false started log or stale player; inactive self-path replacement; normal ownership and touch-safe viewport preserved");
}
'''
with tempfile.TemporaryDirectory(prefix='inx-background-state-') as temp:
 cpp=Path(temp)/'test.cpp';cpp.write_text(code);binary=Path(temp)/'test'
 subprocess.run(['c++','-std=c++17','-Wall','-Wextra','-Werror','-fsanitize=address,undefined',
                 '-I'+str(root/'lib/Audio'),'-I'+str(root/'src'),str(cpp),'-o',str(binary)],check=True)
 subprocess.run([str(binary)],check=True)
