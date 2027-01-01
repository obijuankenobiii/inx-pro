#!/usr/bin/env python3
"""Exercise actual audio progress polling/rendering with a clock and display spy."""
from pathlib import Path
import subprocess
import tempfile

root = Path(__file__).resolve().parents[2]
source = (root/'src/activity/reader/Mp3ReaderActivity.cpp').read_text()
header = (root/'src/activity/reader/Mp3ReaderActivity.h').read_text()
background = (root/'src/system/BackgroundAudio.cpp').read_text()


def function(signature):
    start = source.index(signature)
    end = source.index('{', start) + 1
    depth = 1
    while depth:
        depth += (source[end] == '{') - (source[end] == '}')
        end += 1
    return source[start:end] + '\n'


interval = next(line.strip() for line in header.splitlines() if 'static constexpr uint32_t kProgressRefreshIntervalMs' in line)
code = r'''
#include <algorithm>
#include <atomic>
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <vector>
uint32_t now=0;
uint32_t millis(){return now;}
struct HalDisplay{enum RefreshMode{FAST_REFRESH,HALF_REFRESH};};
struct GfxRenderer{
 struct DisplayRegion{int x,y,width,height;};
 std::vector<HalDisplay::RefreshMode> modes;
 unsigned windows=0,fullFrames=0;
 bool busy=false;
 void syncWriteBufferFromActive(){}
 void displayBufferAsync(HalDisplay::RefreshMode m){modes.push_back(m);++fullFrames;}
 void displayWindow(DisplayRegion r,HalDisplay::RefreshMode m){assert(r.x==10 && r.y==800 && r.width==600 && r.height==90);modes.push_back(m);++windows;}
 bool isRefreshBusy()const{return busy;}
};
GfxRenderer::DisplayRegion drawPlaybackProgress(GfxRenderer&,uint32_t,uint32_t,bool){return {10,800,600,90};}
struct Layout{int visibleRows=2;};
Layout calculateAudioTocLayout(GfxRenderer&,size_t){return {};}
struct Mp3ReaderActivity{
 GfxRenderer renderer;
'''+interval+r'''
 uint32_t lastProgressRenderMs_=0,renderedProgressSecond_=UINT32_MAX,durationMs_=1000000;
 uint8_t progressRefreshCount_=0;
 std::atomic<uint32_t> playbackPositionMs_{0};
 std::atomic<bool> paused_{false};
 bool background_=false,tocDrawerVisible_=false,embeddedToc_=true,volumePopupVisible_=false;
 uint32_t volumePopupUntilMs_=0;
 int renderedChapterIndex_=0,chapter=0,tocScroll_=0,fullRenders=0,popupRenders=0;
 std::vector<int> tocEntries_={0,1,2};
 std::vector<uint8_t> tocRenderedPercent_={0,0,0},percent={0,0,0};
 std::vector<bool> tocProgress,fullProgress;
 int currentChapterIndex()const{return chapter;}
 uint32_t chapterPercent(int i)const{return percent[i];}
 bool useHalfRefreshForProgress();void pollPlaybackProgress();void renderPlaybackProgress();
 void togglePlayback();
 void renderPlaybackScreen(bool progress=false){++fullRenders;fullProgress.push_back(progress);renderedChapterIndex_=chapter;}
 void renderTocDrawer(bool progress=false){tocProgress.push_back(progress);tocRenderedPercent_=percent;}
 void renderVolumePopup(){++popupRenders;}
};
'''
for signature in ('bool Mp3ReaderActivity::useHalfRefreshForProgress(',
                  'void Mp3ReaderActivity::pollPlaybackProgress(',
                  'void Mp3ReaderActivity::renderPlaybackProgress(',
                  'void Mp3ReaderActivity::togglePlayback('):
    code += function(signature)

# Compile the production mini-player refresh predicate as well.
start = background.index('    const bool drawer = lightDrawerOpen(*renderer_);', background.index('void BackgroundAudio::tick()'))
end = background.index('\n  };', start)
code += r'''
bool drawerOpen=true;
bool lightDrawerOpen(GfxRenderer&){return drawerOpen;}
struct Background{
 Mp3ReaderActivity player;Mp3ReaderActivity* player_=&player;
 GfxRenderer* renderer_=&player.renderer;
 bool miniPaused_=false,enabled=true;
 uint32_t lastMiniRenderMs_=100;
 unsigned draws=0;
 bool active()const{return enabled;}
 void refreshMini(){++draws;lastMiniRenderMs_=now;miniPaused_=player_->paused_.load();}
 void poll(){
'''+background[start:end]+r'''
 }
};
int main(){
 Mp3ReaderActivity player;
 for(now=0;now<5000;now+=100){player.playbackPositionMs_=now;player.pollPlaybackProgress();}
 assert(player.renderer.modes.empty());
 for(int update=1;update<=30;++update){
  now=update*5000;player.playbackPositionMs_=now;player.pollPlaybackProgress();
  assert(player.renderer.modes.size()==size_t(update));
  assert(player.renderer.modes.back()==(update%10==0?HalDisplay::HALF_REFRESH:HalDisplay::FAST_REFRESH));
  now+=4999;player.pollPlaybackProgress();assert(player.renderer.modes.size()==size_t(update));
 }
 // Unchanged/paused progress consumes neither a draw nor a cleanup count.
 assert(player.renderer.windows==27 && player.renderer.fullFrames==3);
 auto count=player.progressRefreshCount_;
 for(int i=0;i<20;++i){now+=5000;player.pollPlaybackProgress();}
 assert(player.renderer.modes.size()==30 && player.progressRefreshCount_==count);
 // An actively drawn volume overlay still gets committed with the timer.
 Mp3ReaderActivity popup;popup.volumePopupUntilMs_=10000;now=5000;
 popup.playbackPositionMs_=5000;popup.pollPlaybackProgress();
 assert(popup.popupRenders==1 && popup.renderer.fullFrames==1 && popup.renderer.windows==0);
 // Controls remain immediate between periodic progress deadlines.
 player.togglePlayback();assert(player.paused_ && player.fullRenders==1 && !player.fullProgress.back());
 player.togglePlayback();assert(!player.paused_ && player.fullRenders==2);
 // Chapter changes request a progress redraw; off-screen players never draw.
 now+=5000;player.chapter=1;player.pollPlaybackProgress();assert(player.fullProgress.back());
 player.background_=true;player.renderPlaybackProgress();assert(player.fullRenders==3);
 // Clock wrap still waits for a complete five-second interval.
 Mp3ReaderActivity wrap;wrap.lastProgressRenderMs_=0xfffffff0u;
 wrap.playbackPositionMs_=10000;now=4983;wrap.pollPlaybackProgress();assert(wrap.renderer.modes.empty());
 now=4984;wrap.pollPlaybackProgress();assert(wrap.renderer.modes.size()==1);
 // TOC percentages only repaint when a visible row changed, on the same cadence.
 Mp3ReaderActivity toc;toc.tocDrawerVisible_=true;now=5000;toc.pollPlaybackProgress();assert(toc.tocProgress.empty());
 toc.percent[0]=1;now=9999;toc.pollPlaybackProgress();assert(toc.tocProgress.empty());
 now=10000;toc.pollPlaybackProgress();assert(toc.tocProgress.size()==1 && toc.tocProgress.back());
 toc.percent[2]=2;now=15000;toc.pollPlaybackProgress();assert(toc.tocProgress.size()==1);
 // Mini progress follows five seconds too, skips paused polling, but responds
 // immediately to pause/resume and waits for a busy display to finish.
 Background mini;now=5099;mini.poll();assert(!mini.draws);
 now=5100;mini.poll();assert(mini.draws==1);
 mini.player.paused_=true;now=5101;mini.poll();assert(mini.draws==2);
 now=50000;mini.poll();assert(mini.draws==2);
 mini.player.paused_=false;mini.renderer_->busy=true;mini.poll();assert(mini.draws==2);
 mini.renderer_->busy=false;mini.poll();assert(mini.draws==3);
 puts("Audio progress: five-second boundaries/rollover, nine Fast then one Half, no unchanged progress refresh, immediate controls, TOC and mini-player cadence");
}
'''
with tempfile.TemporaryDirectory(prefix='audio-progress-refresh-') as directory:
    path = Path(directory)
    (path/'test.cpp').write_text(code)
    subprocess.run(['c++','-std=c++17','-Wall','-Wextra','-Werror',
                    '-fsanitize=address,undefined',str(path/'test.cpp'),'-o',str(path/'test')],check=True)
    subprocess.run([str(path/'test')],check=True)
