#!/usr/bin/env python3
"""Check production task creation against a time-sliced dual-core scan model."""
from pathlib import Path
import subprocess
import tempfile

root=Path(__file__).resolve().parents[2]
source=(root/'src/activity/reader/Mp3ReaderActivity.cpp').read_text()
start=source.index('bool Mp3ReaderActivity::startPlaybackTasks()')
end=source.index('{',start)+1
depth=1
while depth:
    depth+=(source[end]=='{')-(source[end]=='}')
    end+=1
code=r'''
#include <PcmPlaybackBuffer.h>
#include <atomic>
#include <cassert>
#include <cstdint>
#include <cstdlib>
#include <cstdio>
#include <cstring>
#include <vector>
using UBaseType_t=unsigned;
#define configMAX_PRIORITIES 25
constexpr int pdTRUE=1;
struct Task{unsigned priority;int core;};
std::vector<Task> tasks;
int failAt=-1;
int xTaskCreatePinnedToCore(void(*)(void*),const char*,unsigned,void*,unsigned priority,void** handle,int core){
 if(int(tasks.size())==failAt)return 0;
 tasks.push_back({priority,core});*handle=reinterpret_cast<void*>(tasks.size());return pdTRUE;
}
constexpr int MALLOC_CAP_SPIRAM=4,MALLOC_CAP_8BIT=8;
int xTaskCreatePinnedToCoreWithCaps(void(*entry)(void*),const char* name,unsigned bytes,void* context,
    unsigned priority,void** handle,int core,unsigned caps){
 assert(bytes==6144 && caps==(MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT));
 return xTaskCreatePinnedToCore(entry,name,bytes,context,priority,handle,core);
}
void* xSemaphoreCreateBinary(){return reinterpret_cast<void*>(1);}
struct Log{template<class... T>void printf(const char*,T...){}}INX_SERIAL;
struct Mp3ReaderActivity{
 std::atomic<bool> stopRequested_{true},pcmEof_{true},pcmReady_{true};
 std::atomic<uint32_t> pcmGeneration_{99};
 void* pcmStorage_=nullptr;void* playbackStopped_=nullptr;void* outputStopped_=nullptr;
 void* outputTask_=nullptr;void* playbackTask_=nullptr;PcmPlaybackBuffer pcmBuffer_;
 static void outputTaskEntry(void*){}static void playbackTaskEntry(void*){}
 unsigned stops=0;
 void stopPlaybackTasks(){++stops;std::free(pcmStorage_);pcmStorage_=nullptr;}
 bool startPlaybackTasks();
 ~Mp3ReaderActivity(){std::free(pcmStorage_);}
};
'''+source[start:end]+r'''
// Each core has one always-ready display feeder at priority 24. The audio
// peer wakes periodically; equal-priority time slicing gives it a turn.
// This models scheduling eligibility, not DMA deadlines or physical audio.
unsigned missedServices(unsigned priority,unsigned interval,unsigned work){
 unsigned next=0,remaining=0,misses=0,lastPeer=0;
 for(unsigned tick=0;tick<2000;++tick){
  if(tick==next){if(remaining)++misses;remaining=work;next+=interval;}
  bool audio=remaining && (priority>24 || (priority==24 && lastPeer==0));
  if(audio){--remaining;lastPeer=1;}else lastPeer=0;
 }
 return misses;
}
// A decoder refill can remain ready for hundreds of milliseconds. A strict
// priority advantage over the core-0 page-layout/prefetch workers prevents
// their progress until it fills the reserve. Peer priority shares that refill.
unsigned layoutServices(unsigned decoderPriority) {
 unsigned turns=0;
 for(unsigned tick=0;tick<200;++tick)
  if(decoderPriority<1 || (decoderPriority==1 && (tick&1)))++turns;
 return turns;
}
int main(){
 Mp3ReaderActivity player;assert(player.startPlaybackTasks());
 assert(!player.stopRequested_ && !player.pcmEof_ && !player.pcmReady_ && player.pcmGeneration_==0);
 assert(tasks.size()==2 && tasks[0].core==1 && tasks[1].core==0);
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
 assert(tasks[0].priority==24 && tasks[1].priority==1);
 assert(missedServices(4,5,1)>300 && missedServices(3,23,2)>70);
 assert(missedServices(tasks[0].priority,5,1)==0);
 // Decode runs from the existing 96-slot reserve instead of preempting core
 // 0's feeder. Only I2S output needs service during every physical scan.
 assert(PcmPlaybackBuffer::kSlots==96 && tasks[1].priority<24);
 assert(layoutServices(3)==0 && layoutServices(tasks[1].priority)==100);
#else
 assert(tasks[0].priority==4 && tasks[1].priority==3);
#endif
 tasks.clear();failAt=1;Mp3ReaderActivity failed;assert(!failed.startPlaybackTasks());
 assert(failed.stops==1 && !failed.pcmStorage_);
 puts("Audio/display scheduling: Metalio I2S remains eligible during scans; buffered decoder stays below feeder; generic priorities and partial-start cleanup retained");
}
'''
with tempfile.TemporaryDirectory(prefix='audio-display-contention-') as tmp:
    path=Path(tmp);(path/'test.cpp').write_text(code)
    for metalio in (0,1):
        subprocess.run(['c++','-std=c++17','-Wall','-Wextra','-Werror','-fsanitize=address,undefined',
                        '-DFREEINK_DEVICE_METALIO_EINK4_PLUS='+str(metalio),'-I'+str(root/'lib/Audio'),
                        str(path/'test.cpp'),'-o',str(path/'test')],check=True)
        subprocess.run([str(path/'test')],check=True)
