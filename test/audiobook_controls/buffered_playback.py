#!/usr/bin/env python3
"""Exercise production decoder/output loops through slow reads, pause and seeks."""
from pathlib import Path
import subprocess,tempfile
root=Path(__file__).resolve().parents[2]
source=(root/'src/activity/reader/Mp3ReaderActivity.cpp').read_text()
def method(signature):
 start=source.index(signature); brace=source.index('{',start); depth=1;end=brace+1
 while depth:
  depth+=(source[end]=='{')-(source[end]=='}');end+=1
 return source[start:end]
code=r'''
#include <PcmPlaybackBuffer.h>
#include <PlaybackSpeed.h>
#include <algorithm>
#include <atomic>
#include <cassert>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>
using Clock=std::chrono::steady_clock;
const auto boot=Clock::now();
uint32_t millis(){return std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now()-boot).count();}
void delay(uint32_t ms){std::this_thread::sleep_for(std::chrono::milliseconds(ms));}
std::atomic<unsigned> capsDeletes{0},ordinaryDeletes{0};
void vTaskDelete(void*){++ordinaryDeletes;}
void vTaskDeleteWithCaps(void*){++capsDeletes;}
namespace bluetooth_audio {bool playbackOutputReady(){return true;}}
void xSemaphoreGive(void*){}
struct Log {template<class... T> void printf(const char*,T...) {}} INX_SERIAL;
namespace CrashLog {void stage(const char*){}}
struct AudioClass {
 struct Frame {const int16_t* samples=nullptr;uint32_t sampleCount=0;uint8_t channels=0;uint32_t sampleRate=0;};
 std::atomic<uint32_t> position{0}, calls{0},endMs{UINT32_MAX};std::atomic<bool> stalled{false},stallDone{false};int16_t samples[10]{};
 bool decode(Frame& frame){
  if(position>=endMs) return false;
  const auto call=++calls;
  if(call==120){stalled=true;delay(350);stallDone=true;}
  position+=10;
  frame={samples,10,1,1000};return true;
 }
 bool seekToMs(uint32_t ms){position=ms;return true;} bool seekSeconds(int32_t seconds){position+=seconds*1000;return true;}
 const void* metadata(){return this;}uint32_t positionMs(){return position.load();}
};
class Mp3ReaderActivity {
 public:
 std::unique_ptr<AudioClass> audio_=std::make_unique<AudioClass>();
 struct Speaker {
  bool present(){return false;}
  bool writePcm(const int16_t*,uint32_t,uint8_t,uint32_t,uint32_t){return false;}
 } speaker_;
 PcmPlaybackBuffer pcmBuffer_;
 std::atomic<bool> stopRequested_{false},paused_{false},pcmEof_{false},pcmReady_{false},playbackEnded_{false};
 std::atomic<uint32_t> playbackPositionMs_{0},pendingChapterMs_{UINT32_MAX},pcmGeneration_{0};
 std::atomic<int32_t> pendingSeekSeconds_{0};std::atomic<uint8_t> speedFifths_{5};
 bool resumeFromProgress_=true;uint32_t durationMs_=600000;void* playbackStopped_=nullptr;void* outputStopped_=nullptr;
 AudioClass::Frame firstFrame_{};
 struct Event {uint32_t at,from,to;};std::mutex playbackPositionMutex_;std::mutex mutex;std::vector<Event> events;
 void recordChapterPlayback(uint32_t from,uint32_t to){std::lock_guard<std::mutex> lock(mutex);events.push_back({millis(),from,to});}
 void playbackLoop();void outputLoop();
};
'''
code+='\n'+method('void Mp3ReaderActivity::playbackLoop()')+'\n'+method('void Mp3ReaderActivity::outputLoop()')
code+=r'''
int main(){
 Mp3ReaderActivity r;
 auto storage=std::make_unique<unsigned char[]>(PcmPlaybackBuffer::storageBytes());r.pcmBuffer_.bind(storage.get());
 std::thread decoder([&]{r.playbackLoop();}), output([&]{r.outputLoop();});
 const auto wait=[&](auto condition){auto start=millis();while(!condition()){assert(millis()-start<4000);delay(2);}};
 wait([&]{return r.playbackPositionMs_>=80;});
 // The decoder may run far ahead; public progress must follow audible output.
 assert(r.audio_->position>r.playbackPositionMs_+500);
 r.paused_=true;delay(30);auto paused=r.playbackPositionMs_.load();delay(80);assert(r.playbackPositionMs_==paused);
 r.paused_=false;
 wait([&]{return r.audio_->stalled.load();});auto before=r.playbackPositionMs_.load();
 wait([&]{return r.audio_->stallDone.load();});auto after=r.playbackPositionMs_.load();
 assert(after>=before+250); // output continues while a simulated book read blocks decoding for 350ms
 r.pendingChapterMs_=20000;
 wait([&]{return r.playbackPositionMs_>=20020;});delay(40);
 assert(r.playbackPositionMs_<20200); // expired old PCM never overwrites the selected chapter
 const auto seekFrom=r.playbackPositionMs_.load();r.pendingSeekSeconds_=-10;
 wait([&]{return r.playbackPositionMs_<15000;});delay(40);
 assert(r.playbackPositionMs_>=seekFrom-10000 && r.playbackPositionMs_<seekFrom-9900);
 r.audio_->endMs=50100;r.pendingChapterMs_=50000;
 wait([&]{return r.playbackEnded_.load();});
 assert(r.paused_ && r.playbackPositionMs_==50100); // EOF waits for the buffered tail, including a short final prefill
 r.playbackEnded_=false;delay(40);assert(!r.playbackEnded_); // report once
 r.stopRequested_=true;decoder.join();output.join();
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
 assert(capsDeletes==2 && ordinaryDeletes==0);
#else
 assert(capsDeletes==0 && ordinaryDeletes==2);
#endif
 uint32_t maxGap=0;
 for(size_t i=1;i<r.events.size();++i)maxGap=std::max(maxGap,r.events[i].at-r.events[i-1].at);
 assert(maxGap<180); // includes intentional 110ms pause; no 350ms decoder stall reaches output
 std::printf("Production PCM loops: output continued during 350ms decoder stall; audible progress, pause, chapter flush, relative seeks and EOF drain passed (max gap %ums, including intentional pause).\n",maxGap);
}
'''
with tempfile.TemporaryDirectory(prefix='inx-pcm-buffer-') as tmp:
 cpp=Path(tmp)/'buffer.cpp';cpp.write_text(code);binary=Path(tmp)/'buffer'
 for metalio in (0,1):
  subprocess.run(['c++','-std=c++17','-pthread','-Wall','-Wextra','-Werror','-Wno-unused-variable','-fsanitize=address,undefined',f'-DFREEINK_DEVICE_METALIO_EINK4_PLUS={metalio}','-I'+str(root/'lib/Audio'),str(cpp),'-o',str(binary)],check=True)
  subprocess.run([str(binary)],check=True,timeout=15)
