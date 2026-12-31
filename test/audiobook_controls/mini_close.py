#!/usr/bin/env python3
"""Production mini-player teardown must present only its completed replacement."""
from pathlib import Path
import subprocess
import tempfile
root=Path(__file__).resolve().parents[2]
source=(root/'src/system/BackgroundAudio.cpp').read_text()
def method(signature):
    start=source.index(signature);end=source.index('{',start)+1;depth=1
    while depth:
        depth+=(source[end]=='{')-(source[end]=='}');end+=1
    return source[start:end]+'\n'
code=r'''
#define INX_HAS_FRONTLIGHT 1
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <functional>
#include <memory>
#include <vector>
struct Logger{void println(const char*){}}INX_SERIAL;
struct GfxRenderer{
 enum Orientation{Portrait,Landscape};Orientation orientation=Landscape;
 int frame=9,inset=100,clears=0;bool overlay=true;
 std::vector<int> displayed;
 Orientation getOrientation()const{return orientation;}
 void setOrientation(Orientation o){orientation=o;}
 void setFrameOverlay(void(*)(void*),void*){overlay=false;}
 void setReservedBottomInset(int n){inset=n;}
 void clearScreen(uint8_t){++clears;frame=0;}
 void displayBuffer(){displayed.push_back(frame);}
};
struct Input{
 bool inverted=true;
 bool invertDirectionalAxes180()const{return inverted;}
 void setInvertDirectionalAxes180(bool n){inverted=n;}
};
bool drawerOpen=true;unsigned exits=0;
bool lightDrawerOpen(GfxRenderer&){return drawerOpen;}
struct Drawer{
 GfxRenderer* renderer=nullptr;unsigned restores=0,renders=0;
 bool restoreStoredFrameForRender(){++restores;renderer->frame=5;return true;}
 void render(){++renders;renderer->frame=7;}
}drawer;
namespace navigation{Drawer& globalLightDrawer(GfxRenderer& r){drawer.renderer=&r;return drawer;}}
struct Player{
 GfxRenderer* renderer;
 void onExit(){++exits;renderer->setOrientation(GfxRenderer::Portrait);}
};
struct BackgroundAudio{
 enum class View{None,Background};View view_=View::Background;
 GfxRenderer* renderer_;Input* input_;
 std::unique_ptr<Player> player_;
 std::vector<int> pendingActions_={1,2};bool miniTouch_=true,reading_=false;
 std::function<bool()> redraw_;std::function<void(bool)> suspend_;std::function<void()> viewportChanged_;
 BackgroundAudio(GfxRenderer& r,Input& in):renderer_(&r),input_(&in),player_(new Player{&r}){}
 bool active()const{return player_!=nullptr;}
 bool hasModal()const{return false;}
 void closeOverlay(bool){assert(false);}
 void stop(bool redraw=true);void closeMini();
};
'''+method('void BackgroundAudio::stop(')+method('void BackgroundAudio::closeMini()')+r'''
int main(){
 GfxRenderer r;Input input;BackgroundAudio audio(r,input);
 unsigned redraws=0;std::vector<bool> suspension;
 audio.redraw_=[&]{++redraws;return false;};
 audio.suspend_=[&](bool state){suspension.push_back(state);};
 audio.closeMini();
 assert(!audio.active() && exits==1 && audio.view_==BackgroundAudio::View::None);
 assert(!r.overlay && r.inset==0 && audio.pendingActions_.empty() && !audio.miniTouch_);
 assert(r.clears==0 && r.displayed==std::vector<int>{7});
 assert(drawer.restores==1 && drawer.renders==1 && redraws==0);
 assert(r.orientation==GfxRenderer::Landscape && input.inverted);
 assert(suspension==std::vector<bool>({true,false}));
 audio.closeMini();assert(exits==1 && r.displayed.size()==1);
 // Reader reflow owns the next frame; teardown must not flash ahead of it.
 GfxRenderer book;Input bookInput;BackgroundAudio reading(book,bookInput);reading.reading_=true;
 unsigned viewportChanges=0;reading.viewportChanged_=[&]{++viewportChanges;};
 reading.closeMini();assert(viewportChanges==1 && book.clears==0 && book.displayed.empty());
 // Without an open drawer, the page redraw callback similarly owns painting.
 drawerOpen=false;GfxRenderer page;Input pageInput;BackgroundAudio onPage(page,pageInput);
 onPage.redraw_=[&]{++redraws;return true;};onPage.closeMini();
 assert(redraws==1 && page.clears==0 && page.displayed.empty());
 // Existing ordinary stop callers retain the original redraw policy.
 GfxRenderer normal;Input normalInput;BackgroundAudio stop(normal,normalInput);
 stop.redraw_=[&]{normal.frame=6;return true;};stop.stop();
 assert(normal.clears==1 && normal.displayed==std::vector<int>{6});
 puts("Mini close: one finished drawer frame, no blank teardown draw; playback stops once, orientation and viewport restored; reader/page callbacks and normal stop preserved");
}
'''
with tempfile.TemporaryDirectory(prefix='audio-mini-close-') as temp:
    path=Path(temp);(path/'test.cpp').write_text(code)
    subprocess.run(['c++','-std=c++17','-Wall','-Wextra','-Werror','-fsanitize=address,undefined',
                    str(path/'test.cpp'),'-o',str(path/'test')],check=True)
    subprocess.run([str(path/'test')],check=True)
