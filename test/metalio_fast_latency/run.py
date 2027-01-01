#!/usr/bin/env python3
"""ASan/UBSan checks for normal-Fast routing and coalesced theme writes."""
from pathlib import Path
import subprocess
import tempfile
ROOT = Path(__file__).resolve().parents[2]

def function(source, signature):
    start = source.index(signature)
    end = source.index('{', start) + 1
    depth = 1
    while depth:
        depth += (source[end] == '{') - (source[end] == '}')
        end += 1
    return source[start:end] + '\n'

hal = (ROOT/'lib/hal_metalio/HalDisplay.cpp').read_text()
code = r'''
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
unsigned long clockMs=0;
unsigned long millis(){return clockMs;}
struct Log { template<class... T> void printf(const char*,T...){} } logger;
#define INX_SERIAL logger
namespace freeink {
struct EpdiyDriver {void pollIdleDiagnostics(){}} driver;
EpdiyDriver& epdiyDriver(){return driver;}
}
struct EInkDisplay {
 enum RefreshMode {FULL_REFRESH,HALF_REFRESH,FAST_REFRESH};
 bool pending=false,retained=true,worker=true;
 int scans=0,shutdowns=0,joins=0,blocking=0,async=0,resync=0,syncs=0;
 unsigned long deadline=0;
 uint8_t host=1,native=0;
 void advance(){if(pending && clockMs>=deadline){pending=false;++shutdowns;}}
 void waitRefreshComplete(){advance();if(pending){clockMs=deadline;advance();}++joins;}
 void displayBuffer(RefreshMode){waitRefreshComplete();++blocking;++scans;native=host;clockMs+=676;++shutdowns;}
 void displayBufferAsync(RefreshMode mode){
   waitRefreshComplete();++async;++scans;native=host;
   if(mode!=FAST_REFRESH || !worker){clockMs+=676;++shutdowns;return;}
   clockMs+=472;pending=true;deadline=clockMs+204;
 }
 bool refreshBusy(){advance();return pending;}
 bool isRefreshPending(){return pending;}
 bool refreshRetainedFrame(){if(!retained)return false;waitRefreshComplete();++scans;++shutdowns;clockMs+=1123;return true;}
 void requestResync(){++resync;}
 void syncWriteBufferFromActive(){++syncs;}
 void displayWindow(uint16_t,uint16_t,uint16_t,uint16_t){waitRefreshComplete();++scans;++shutdowns;}
};
struct HalDisplay {
 enum RefreshMode{FULL_REFRESH,HALF_REFRESH,FAST_REFRESH,STRONG_FAST_REFRESH,MANUAL_REFRESH};
 EInkDisplay display;unsigned long asyncRefreshStartedAt=0;
 void displayBuffer(RefreshMode);void displayBufferAsync(RefreshMode);void serviceIdle();
 void displayWindow(uint16_t,uint16_t,uint16_t,uint16_t,RefreshMode);
};
''' + ''.join(function(hal, sig) for sig in [
    'EInkDisplay::RefreshMode convertMode(', 'void HalDisplay::displayBuffer(',
    'void HalDisplay::displayBufferAsync(', 'void HalDisplay::serviceIdle(', 'void HalDisplay::displayWindow(']) + r'''
int main(){
 HalDisplay hal;
 for(int i=0;i<25;++i){
   auto& display=hal.display;display.host=uint8_t(i+1);const auto before=clockMs;
   hal.displayBuffer(i&1?HalDisplay::STRONG_FAST_REFRESH:HalDisplay::FAST_REFRESH);
   assert(clockMs-before==472 && display.pending && display.native==i+1);
   display.host=255;assert(display.native==i+1); // completed scan owns its native image
   clockMs+=204;hal.serviceIdle();assert(!display.pending && display.shutdowns==i+1);
 }
 assert(hal.display.async==25 && hal.display.blocking==0);
 // A second Fast joins the previous discharge before its own scan.
 hal.displayBuffer(HalDisplay::FAST_REFRESH);auto before=clockMs;
 hal.displayBuffer(HalDisplay::FAST_REFRESH);assert(clockMs-before==676);
 hal.display.waitRefreshComplete();assert(!hal.display.pending);
 int async=hal.display.async;
 hal.displayBuffer(HalDisplay::FULL_REFRESH);hal.displayBuffer(HalDisplay::HALF_REFRESH);
 hal.displayBuffer(HalDisplay::MANUAL_REFRESH);assert(hal.display.async==async);
 hal.display.retained=false;hal.displayBuffer(HalDisplay::MANUAL_REFRESH);
 assert(hal.display.resync==1 && hal.display.syncs==1 && hal.display.async==async);
 hal.displayBuffer(HalDisplay::FAST_REFRESH);hal.displayWindow(1,1,2,2,HalDisplay::FAST_REFRESH);
 assert(!hal.display.pending); // bounded audio/progress path retains synchronous completion
 hal.display.worker=false;hal.displayBuffer(HalDisplay::FAST_REFRESH);assert(!hal.display.pending);
 puts("Metalio Fast: ordinary/strong UI routes use scan-complete handoff; frame ownership, joins, full/manual/window and worker-failure fallback pass");
}
'''

theme = (ROOT/'src/state/HomeTheme.cpp').read_text()
batch = r'''
#include "state/HomeTheme.h"
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>
#include <type_traits>
namespace HomeTheme {
constexpr uint8_t kVersion=38;
constexpr char kThemeFile[]="/.system/home_themes.bin";
unsigned saveBatchDepth=0;bool saveBatchPending=false;
Theme themes[2]{},sleepThemes[2]{};
int themeCount=2,sleepThemeCount=1,selectedTheme=0,selectedSleepTheme=0;
int writes=0,closes=0;bool failOpen=false;
std::vector<uint8_t> persisted;
void ensureLoaded(){}
struct FsFile {
 std::vector<uint8_t> bytes;
 void close(){persisted=bytes;++closes;}
};
struct Sd {
 void mkdir(const char*){}
 bool openFileForWrite(const char*,const char*,FsFile&){if(failOpen)return false;++writes;return true;}
} SdMan;
namespace serialization {
 template<class T> void writePod(FsFile& file,const T& value){
   auto* p=reinterpret_cast<const uint8_t*>(&value);file.bytes.insert(file.bytes.end(),p,p+sizeof(value));
 }
 void writeString(FsFile& file,const std::string& value){
   writePod(file,static_cast<uint32_t>(value.size()));file.bytes.insert(file.bytes.end(),value.begin(),value.end());
 }
}
''' + ''.join(function(theme, sig) for sig in ['SaveBatch::SaveBatch()', 'SaveBatch::~SaveBatch()', 'bool save()']) + r'''
}
int main(){using namespace HomeTheme;
 static_assert(!std::is_copy_constructible<SaveBatch>::value && !std::is_move_constructible<SaveBatch>::value);
 std::strcpy(themes[0].name,"First");std::strcpy(themes[1].name,"Second");std::strcpy(sleepThemes[0].name,"Sleep");
 assert(save() && writes==1 && closes==1);
 {SaveBatch empty;}assert(writes==1);
 {SaveBatch outer;
   for(int i=0;i<12;++i){themes[0].statisticsStyles[0]=StatisticsStyle(i%6);assert(save());}
   {SaveBatch inner;sleepThemes[0].statisticsStyles[1]=StatisticsStyle::TopBooks;assert(save());}
   assert(writes==1 && closes==1);
 }
 assert(writes==2 && closes==2 && saveBatchDepth==0 && !saveBatchPending);
 const auto batched=persisted;assert(save());assert(persisted==batched); // exact final serialization incl sleep
 try {SaveBatch scope;selectedTheme=1;save();throw 7;}catch(int){}
 assert(writes==4 && saveBatchDepth==0 && !saveBatchPending && persisted[2]==1);
 failOpen=true;assert(!save());failOpen=false;
 {SaveBatch scope;themes[1].statisticsSummary[1]=1;save();}assert(writes==5);
 puts("Theme save batch: 12 requests become one write; empty/nested scopes, final bytes, sleep state, unwind and later save pass");
}
'''
# The commit is followed by a list redraw, not a second full editor save.
editor = (ROOT/'src/activity/settings/ThemePickerActivity.cpp').read_text()
assert 'saveEditorState();' not in function(editor,'void ThemePickerActivity::returnToThemeList()')
for sig in ['void ThemePickerActivity::saveEditorState()', 'void ThemePickerActivity::commitEditor()']:
    assert 'HomeTheme::SaveBatch' in function(editor,sig)
with tempfile.TemporaryDirectory(prefix='inx-fast-latency-') as tmp:
    temp=Path(tmp)
    for name,source in [('routing',code),('batch',batch)]:
        cpp=temp/(name+'.cpp');cpp.write_text(source)
        exe=temp/name
        subprocess.run(['c++','-std=c++17','-Wall','-Wextra','-Werror','-fsanitize=address,undefined',
                        '-Isrc',str(cpp),'-o',str(exe)],cwd=ROOT,check=True)
        subprocess.run([str(exe)],check=True)
