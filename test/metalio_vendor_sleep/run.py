#!/usr/bin/env python3
"""Exercise production sleep entry, preserving other boards' ordering."""
from pathlib import Path
import subprocess,tempfile
root=Path(__file__).resolve().parents[2]
s=(root/'src/main.cpp').read_text();a=s.index('void enterDeepSleep() {');b=s.index('{',a)+1;depth=1
while depth:
 depth+=(s[b]=='{')-(s[b]=='}');b+=1
code=r'''
#include <cassert>
#include <string>
#include <cstdio>
std::string calls;bool frame=false,card=true,touch=true,intercept=false;
struct Audio{bool interceptSleep(){return intercept;}void stop(){calls+='A';}};
namespace BackgroundAudio{Audio& instance(){static Audio a;return a;}}
struct Light{void off(){calls+='L';}}frontlight;
struct Gpio{void prepareForSleep(){assert(frame && card);touch=false;calls+='T';}}gpio;
struct Card{void shutdown(){assert(frame);card=false;calls+='S';}}SdMan;
struct Display{void deepSleep(){assert(frame);
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
 assert(!card && !touch);
#else
 assert(card && touch);
#endif
 calls+='D';}}display;
struct SleepActivity{};int render=0,input=0;
struct Activity {void prepareForSleep(){assert(card && !frame);calls+='F';}} activity;
Activity* currentActivity=&activity;
template<class T>void switchTo(int,int){assert(card);frame=true;calls+='R';}
struct SystemSetting{static constexpr int POWER_OFF_DEEP_SLEEP=1;};
struct Setting{int powerOffMode=0;}SETTINGS;
namespace DeviceRuntime{void startPowerOff(Gpio&){calls+='P';}void startDeepSleep(Gpio&){calls+='Q';}}
struct Logger{void println(const char*){}}logger;
#define INX_SERIAL logger
'''+s[a:b]+r'''
int main(){for(int mode=0;mode<2;++mode){calls.clear();frame=false;card=touch=true;SETTINGS.powerOffMode=mode;enterDeepSleep();
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
 assert(calls==(mode?"ALFRTSDP":"ALFRTSDQ"));
#else
 assert(calls==(mode?"ARDSP":"ARDSQ"));
#endif
}calls.clear();intercept=true;enterDeepSleep();assert(calls.empty());puts("Sleep entry: target drawn with SD; Metalio touch/SD stop before vendor rail cut; other-board ordering preserved");}
'''
with tempfile.TemporaryDirectory(prefix='metalio-vendor-sleep-') as tmp:
 p=Path(tmp);(p/'test.cpp').write_text(code)
 for metalio in [0,1]:
  subprocess.run(['c++','-std=c++17','-Wall','-Wextra','-Werror','-fsanitize=address,undefined',f'-DFREEINK_DEVICE_METALIO_EINK4_PLUS={metalio}','-DFREEINK_CAP_BLE_HID_HOST=0',str(p/'test.cpp'),'-o',str(p/'test')],check=True)
  subprocess.run([str(p/'test')],check=True)
