#!/usr/bin/env python3
"""Exercise production link/load/build code with real layout-lock contention."""
from pathlib import Path
import subprocess
import tempfile
ROOT = Path(__file__).resolve().parents[2]
source = (ROOT/'src/activity/reader/Epub/EpubActivity.cpp').read_text()

def function(signature):
    start=source.index(signature);end=source.index('{',start)+1;depth=1
    while depth:
        depth+=(source[end]=='{')-(source[end]=='}');end+=1
    return source[start:end]+'\n'

render = function('void EpubActivity::renderScreen(')
# Use the real render scope, mutex, missing-section call and loading-page exits.
render = 'void EpubActivity::renderCacheMiss(bool clearFramebuffer) {\n' + render[
    render.index('  SemaphoreGuard layoutGuard('):render.index('  if (section->currentPage < 0')]+ '  (void)sectionLoadMs;\n}\n'
assert 'loadCurrentSection(showSectionLoadProgress, false);' in render
code = r'''
#include <algorithm>
#include <atomic>
#include <cassert>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>
using Clock=std::chrono::steady_clock;
auto boot=Clock::now();
unsigned long millis(){return std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now()-boot).count();}
struct Logger {template<class... T>void printf(const char*,T...)const{}};
Logger INX_SERIAL;
struct Mutex {std::timed_mutex value;};using SemaphoreHandle_t=Mutex*;
thread_local bool ownsLayout=false;
thread_local Clock::time_point acquired;
using TickType_t=unsigned;using BaseType_t=int;
constexpr int pdTRUE=1,pdPASS=1,ARDUINO_RUNNING_CORE=1,MALLOC_CAP_SPIRAM=1,MALLOC_CAP_8BIT=2;
constexpr int kInitialProgressivePages=20;
unsigned pdMS_TO_TICKS(unsigned value){return value;}
int xSemaphoreTake(Mutex* mutex,unsigned timeout){
 if(!mutex)return 0;
 const bool locked=timeout?mutex->value.try_lock_for(std::chrono::milliseconds(timeout)):mutex->value.try_lock();
 if(locked){assert(!ownsLayout);ownsLayout=true;acquired=Clock::now();}return locked;
}
void xSemaphoreGive(Mutex* mutex){assert(ownsLayout);ownsLayout=false;mutex->value.unlock();}
struct BlockedAwait{};
void vTaskDelay(unsigned ms){
 if(ownsLayout && Clock::now()-acquired>std::chrono::milliseconds(200))throw BlockedAwait{};
 std::this_thread::sleep_for(std::chrono::milliseconds(std::max(1u,ms)));
}
void yield(){std::this_thread::yield();}
struct TaskExit{};void vTaskDeleteWithCaps(void*){throw TaskExit{};}
unsigned uxTaskGetStackHighWaterMark(void*){return 32768;}
struct Task {std::thread thread;};using TaskHandle_t=Task*;
std::vector<std::unique_ptr<Task>> tasks;
bool failTask=false;unsigned taskStarts=0;
int xTaskCreatePinnedToCoreWithCaps(void(*entry)(void*),const char*,int,void* arg,int,Task** out,int,int){
 if(failTask)return 0;auto task=std::make_unique<Task>();*out=task.get();++taskStarts;
 task->thread=std::thread([entry,arg]{try{entry(arg);}catch(TaskExit&){};});tasks.push_back(std::move(task));return pdPASS;
}
void joinTasks(){for(auto& task:tasks)if(task->thread.joinable())task->thread.join();tasks.clear();}
''' + function('class SemaphoreGuard final') .rstrip('\n') .rstrip(';') + r''';
struct ViewportInfo {int fontId=1;float lineCompression=1,wordSpacing=1;uint16_t width=420,height=700;};
struct GfxRenderer {void clearScreen(uint8_t=255){}};
namespace ScreenComponents {
 bool visible=false;void setReaderLinkBackButtonActive(GfxRenderer&){visible=true;}
 bool readerLinkBackButtonVisible(){return visible;}void resetPageHeaderBackButton(){visible=false;}
}
namespace FsHelpers {std::string normalisePath(const std::string& path){return path;}}
namespace FontManager {int getNextFont(int id){return id+1;}int getMaxFontId(int id){return id+2;}}
struct Settings {bool hideWatermark=true;} READER_SETTINGS;
struct BookState {void setFinished(const std::string&,bool){}} BOOK_STATE;
struct Epub {
 struct Item {std::string href;};
 std::vector<Item> items;
 Epub(){for(int i=0;i<12;++i)items.push_back({"chapter"+std::to_string(i)+".xhtml"});}
 int getSpineItemsCount(){return items.size();}const Item& getSpineItem(int i){return items[i];}
 std::string getPath(){return "/book.epub";}
};
struct Section {
 std::atomic<uint16_t> pageCount{0};int currentPage=0,knownPageCount=0,spine;
 std::atomic<bool> active{true};
 Section(const std::shared_ptr<Epub>&,int index,GfxRenderer&):spine(index){}
 template<class... T>bool beginProgressiveSectionFile(T...){return true;}
 bool progressiveActive()const{return active.load();}
 bool pumpProgressive(unsigned){
  assert(ownsLayout);std::this_thread::sleep_for(std::chrono::milliseconds(3));
  if(++pageCount>=5)active=false;return true;
 }
 void persistProgressivePages(){}
};
struct BookSettings {bool extraParagraphSpacing=false,hyphenationEnabled=true,paragraphCssIndentEnabled=true,bionicReadingEnabled=false;uint8_t paragraphAlignment=0;};
struct EpubActivity {
 GfxRenderer renderer;BookSettings bookSettings;
 std::unique_ptr<Epub> epub=std::make_unique<Epub>();std::unique_ptr<Section> section;
 Mutex mutex;Mutex* readerLayoutMutex_=&mutex;
 TaskHandle_t initialSectionBuildTask_=nullptr;
 std::atomic<bool> initialSectionBuildStopRequested_{false},initialSectionBuildFinished_{false};
 bool initialSectionBuildDeferred_=false,firstPagePresented_=true;
 int initialSectionBuildTargetPages_=0,progressiveResumePage_=-1;
 bool progressiveResumeLastPage_=false;
 unsigned long initialSectionBuildNextPumpAt_=0;
 std::atomic<unsigned long> initialSectionBuildPauseUntil_{0};
 std::atomic<bool> updateRequired{false};
 unsigned long lastLayoutBusyLogAt_=0;
 int currentSpineIndex=6,nextPageNumber=0,cachedSpineIndex=6,cachedChapterTotalPageCount=5;
 bool pendingPercentJump=false,suppressNextSectionLoadProgress_=false,bookFinished_=false;
 float pendingSpineProgress=0;
 bool internalLinkBackActive_=false;
 int internalLinkBackSpineIndex_=-1,internalLinkBackPageNumber_=-1;
 uint8_t internalLinkBackPagesRemaining_=0;
 int internalLinkBackLastSpineIndex_=-1,internalLinkBackLastPageNumber_=-1;
 bool cacheHit=false;unsigned syncFallbacks=0,invalidations=0;
 ViewportInfo calculateViewport(){return {};}
 std::unique_ptr<Section> loadSection(int spine,const ViewportInfo&,bool,bool build){
  if(build)++syncFallbacks;if(!cacheHit && !build)return nullptr;
  auto result=std::make_unique<Section>(std::shared_ptr<Epub>(epub.get(),[](Epub*){}),spine,renderer);
  result->pageCount=5;result->active=false;return result;
 }
 void invalidatePreparedPage(){++invalidations;}
 void startPageTimer(){}void displayBookStats(){}void readerLoadingPopup(){}
 void readerPopup(const char*){}void handleChapterLoadFailure(){assert(false);}
 static void initialSectionBuildTaskTrampoline(void*);
 void initialSectionBuildTaskLoop();void serviceInitialSectionBuild();
 void stopInitialSectionBuild(bool persist=false);
 bool startInitialSectionBuild(const ViewportInfo&,int,bool=false,bool=true);
 void loadCurrentSection(bool=true,bool=true);
 bool openInternalLink(const std::string&);bool restoreInternalLink();
 void renderCacheMiss(bool=true);
 ~EpubActivity(){stopInitialSectionBuild();joinTasks();}
};
''' + ''.join(function(sig) for sig in [
    'void EpubActivity::initialSectionBuildTaskTrampoline(', 'void EpubActivity::initialSectionBuildTaskLoop()',
    'void EpubActivity::serviceInitialSectionBuild()', 'void EpubActivity::stopInitialSectionBuild(',
    'bool EpubActivity::startInitialSectionBuild(', 'void EpubActivity::loadCurrentSection(',
    'bool EpubActivity::openInternalLink(', 'bool EpubActivity::restoreInternalLink()']) + render + r'''
void waitForPage(EpubActivity& reader,int spine,int page){
 const auto deadline=Clock::now()+std::chrono::seconds(2);
 while(Clock::now()<deadline){
  reader.serviceInitialSectionBuild();reader.renderCacheMiss();
  if(reader.section && reader.currentSpineIndex==spine && reader.section->pageCount>page &&
     reader.section->currentPage==page)return;
  std::this_thread::sleep_for(std::chrono::milliseconds(1));
 }
 assert(false && "link navigation did not finish");
}
int main(){
 EpubActivity reader;
 reader.cacheHit=true;reader.loadCurrentSection(false);reader.section->currentPage=3;reader.cacheHit=false;
 try {
  for(int i=0;i<10;++i){
   assert(reader.openInternalLink("L:chapter9.xhtml#note"));
   assert(reader.internalLinkBackSpineIndex_==6 && reader.internalLinkBackPageNumber_==3);
   auto start=Clock::now();reader.renderCacheMiss();
   assert(Clock::now()-start<std::chrono::milliseconds(200));
   assert(reader.section && reader.updateRequired);
   waitForPage(reader,9,0);
   // Return while the target may still be building. The origin cache is stale too.
   assert(reader.restoreInternalLink());
   assert(!ScreenComponents::visible && !reader.section && reader.currentSpineIndex==6);
   start=Clock::now();reader.renderCacheMiss();
   assert(Clock::now()-start<std::chrono::milliseconds(200));
   waitForPage(reader,6,3);
   reader.stopInitialSectionBuild();joinTasks();
  }
 }catch(BlockedAwait&){
  reader.stopInitialSectionBuild();joinTasks();
#if REPRODUCE_OLD_WAIT
  puts("Negative control reproduced: render waits while holding the mutex needed by the builder");return 0;
#else
  assert(false && "render deadlocked its progressive worker");
#endif
 }
#if REPRODUCE_OLD_WAIT
 assert(false && "negative control did not reproduce the original deadlock");
#endif
 assert(reader.syncFallbacks==0);
 reader.cacheHit=true;auto starts=taskStarts;
 assert(reader.openInternalLink("L:chapter9.xhtml"));reader.renderCacheMiss();
 assert(reader.section->pageCount==5 && taskStarts==starts);
 assert(reader.restoreInternalLink());reader.renderCacheMiss();assert(reader.section->currentPage==3);
 assert(!reader.openInternalLink("L:missing.xhtml") && !reader.internalLinkBackActive_);
 assert(!reader.openInternalLink("http://example.test") && !reader.restoreInternalLink());
 // Initial open may still wait for page one when no render mutex is held.
 reader.section.reset();reader.cacheHit=false;reader.firstPagePresented_=false;
 reader.loadCurrentSection(false,true);assert(reader.section && reader.section->pageCount>=1);
 reader.stopInitialSectionBuild();joinTasks();
 puts("10 real-thread link/back cycles: stale target/origin caches, return to page 4, worker cancellation, cached links and initial-open waiting pass");
}
'''
with tempfile.TemporaryDirectory(prefix='inx-epub-links-') as directory:
    temp=Path(directory)
    for negative in [True,False]:
        text=code
        if negative:
            text=text.replace('loadCurrentSection(showSectionLoadProgress, false);','loadCurrentSection(showSectionLoadProgress, true);')
        cpp=temp/'test.cpp';cpp.write_text(text)
        exe=temp/'links'
        subprocess.run(['c++','-std=c++17','-Wall','-Wextra','-Werror','-Wno-unused-variable',
                        '-fsanitize=address,undefined','-pthread',f'-DREPRODUCE_OLD_WAIT={int(negative)}',
                        str(cpp),'-o',str(exe)],check=True)
        subprocess.run([str(exe)],check=True,timeout=15)
