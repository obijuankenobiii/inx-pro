#!/usr/bin/env python3
"""Check independent Metalio keys, selector bounds, and reader-settings migration."""
from pathlib import Path
import subprocess
import tempfile

root = Path(__file__).resolve().parents[2]


def function(source, signature):
    start = source.index(signature)
    end = source.index('{', start) + 1
    depth = 1
    while depth:
        depth += (source[end] == '{') - (source[end] == '}')
        end += 1
    return source[start:end] + '\n'


bindings = (root / 'src/activity/reader/Epub/ReaderButtonBindings.cpp').read_text()
hal = (root / 'lib/hal_metalio/HalGPIO.cpp').read_text()
ui = (root / 'src/activity/settings/ButtonMappingActivity.cpp').read_text()
input_code = r'''
#include <algorithm>
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>
#include "state/ReaderSetting.h"
#include "system/UiLayout.h"
ReaderSetting ReaderSetting::instance;
static unsigned long now=100;
unsigned long millis() {return now;}
namespace freeink::metalioplus {
constexpr uint8_t PIN_VOLUME_UP=0,PIN_VOLUME_DOWN=1;
static uint16_t keys;
uint16_t readPressedKeys() {return keys;}
}
struct HalGPIO {
  static constexpr uint8_t BTN_UP=4,BTN_DOWN=5;
  struct Input {uint8_t mask=0;uint8_t capacitivePageButtonMask()const{return mask;}} inputMgr;
  bool isFrontLeftPressed()const;
  bool isFrontRightPressed()const;
  bool isVolumeUpPressed()const;
  bool isVolumeDownPressed()const;
} gpio;
class GfxRenderer {
 public:
  int height=1216;
  int getScreenHeight()const{return height;}
};
namespace SettingsListLayout {int centeredRowTop(const GfxRenderer&,int,int){return 100;}}
int systemFontId(){return 0;}
struct MappedInputManager {
  enum class Button {Up,Down,Ai,Side};
  bool inverted=false;
  bool hasTouch()const{return false;}
  bool invertDirectionalAxes180()const{return inverted;}
  bool wasTouchTapInScreen(const GfxRenderer&,float&,float&)const{return false;}
  bool isPressed(Button)const{return false;}
};
struct Drawer {bool isTouchEnabled()const{return true;}};
struct EpubActivity {
  MappedInputManager mappedInput;
  GfxRenderer renderer;
  bool readerTouchEnabled_=false;
  Drawer* settingsDrawer=nullptr;
};
uint8_t tapZoneAction(float,float){return 0;}
struct ReaderButtonBindings {
  struct PressState {bool active=false;unsigned long pressStartMs=0;bool longFired=false;};
  PressState upState_,downState_,aiState_,sideState_,sideUpState_,sideDownState_;
  bool pendingDoubleTap_=false;
  uint8_t pendingDoubleTapAction_=0,pendingDoubleTapZone_=0;
  unsigned long pendingDoubleTapAtMs_=0;
  static constexpr unsigned long kLongPressMs=700,kDoubleTapWindowMs=400;
  std::vector<uint8_t> fired;
  bool handleInput(EpubActivity&);
  bool handleButton(EpubActivity&,MappedInputManager::Button,PressState&,uint8_t,uint8_t);
  bool handlePress(EpubActivity&,bool,PressState&,uint8_t,uint8_t);
  void reset();
  void dispatch(EpubActivity&,uint8_t action){if(action!=SystemSetting::BTN_ACTION_NONE)fired.push_back(action);}
};
struct ButtonMappingActivity {
  enum class Section {Main,Buttons,Gestures,Haptics};
  Section section_=Section::Buttons;
  GfxRenderer renderer;
  int sectionScroll_=0;
  static constexpr int kButtonStartRow=1,kGestureStartRow=10,kItemCount=13,kRowHeight=116;
  int sectionRowCount()const{return 9;}
  int sectionVisibleRows()const;
  int sectionItemY(int)const;
  int itemRowAtY(int)const;
  int itemY(int row)const{return row*kRowHeight;}
  uint8_t* actionSlot(int);
};
'''
for name in ['isFrontLeftPressed', 'isFrontRightPressed', 'isVolumeUpPressed', 'isVolumeDownPressed']:
    input_code += function(hal, 'bool HalGPIO::' + name + '() const')
for signature in ['bool ReaderButtonBindings::handleInput(', 'bool ReaderButtonBindings::handleButton(',
                  'bool ReaderButtonBindings::handlePress(', 'void ReaderButtonBindings::reset()']:
    input_code += function(bindings, signature)
input_code += function(ui, 'constexpr bool usesVerticalSideButtons()')
input_code += function(ui, 'const char* previousButtonLabel()')
input_code += function(ui, 'const char* nextButtonLabel()')
input_code += function(ui, 'const char* buttonLabel(')
for signature in ['uint8_t* ButtonMappingActivity::actionSlot(',
                  'int ButtonMappingActivity::sectionVisibleRows() const',
                  'int ButtonMappingActivity::sectionItemY(', 'int ButtonMappingActivity::itemRowAtY(']:
    input_code += function(ui, signature)
input_code += r'''
int main() {
  using S=SystemSetting;
  auto& settings=READER_SETTINGS;
  settings.btnLeftAction=S::BTN_ACTION_TABLE_OF_CONTENTS;
  settings.btnRightAction=S::BTN_ACTION_BOOKMARK;
  settings.btnSideUpAction=S::BTN_ACTION_OPEN_SETTINGS;
  settings.btnSideDownAction=S::BTN_ACTION_PAGE_REFRESH;
  EpubActivity act;ReaderButtonBindings bindings;
  auto tap=[&](uint16_t side,uint8_t bezel) {
    gpio.inputMgr.mask=bezel;freeink::metalioplus::keys=side;
    assert(!bindings.handleInput(act));now+=30;
    gpio.inputMgr.mask=0;freeink::metalioplus::keys=0;
    assert(bindings.handleInput(act));
  };
  tap(1,0);assert(bindings.fired.back()==settings.btnSideUpAction);
  tap(2,0);assert(bindings.fired.back()==settings.btnSideDownAction);
  tap(0,1u<<4);assert(bindings.fired.back()==settings.btnLeftAction);
  tap(0,1u<<5);assert(bindings.fired.back()==settings.btnRightAction);
  assert(bindings.fired.size()==4);
  act.mappedInput.inverted=true;
  tap(0,1u<<4);assert(bindings.fired.back()==settings.btnRightAction);
  tap(1,0);assert(bindings.fired.back()==settings.btnSideUpAction);
  act.mappedInput.inverted=false;
  // A held side key fires once and does not acquire the bezel's long action.
  auto count=bindings.fired.size();freeink::metalioplus::keys=2;
  bindings.handleInput(act);now+=700;assert(bindings.handleInput(act));
  now+=700;assert(!bindings.handleInput(act));freeink::metalioplus::keys=0;
  assert(!bindings.handleInput(act) && bindings.fired.size()==count+1);
  settings.btnSideUpAction=S::BTN_ACTION_NONE;
  count=bindings.fired.size();tap(1,0);assert(bindings.fired.size()==count);
  // Simultaneous front and side presses retain distinct pending actions.
  settings.btnSideUpAction=S::BTN_ACTION_OPEN_SETTINGS;bindings.reset();
  gpio.inputMgr.mask=1u<<4;freeink::metalioplus::keys=1;
  bindings.handleInput(act);now+=30;gpio.inputMgr.mask=0;freeink::metalioplus::keys=0;
  count=bindings.fired.size();bindings.handleInput(act);bindings.handleInput(act);
  assert(bindings.fired.size()==count+2);
  assert(bindings.fired[count]==settings.btnLeftAction && bindings.fired[count+1]==settings.btnSideUpAction);
  ButtonMappingActivity page;
  assert(page.actionSlot(8)==&settings.btnSideUpAction && page.actionSlot(9)==&settings.btnSideDownAction);
  assert(std::string(buttonLabel(7))=="Side Up" && std::string(buttonLabel(8))=="Side Down");
  for(int height : {1216,832,684,552}) {
    page.renderer.height=height;
    int visible=page.sectionVisibleRows();page.sectionScroll_=std::max(0,9-visible);
    assert(page.sectionItemY(8)+116<=height-UiLayout::PAGE_INSET);
    assert(page.itemRowAtY(page.sectionItemY(8)+50)==8);
    assert(page.itemRowAtY(99)==-1);
    assert(page.itemRowAtY(page.sectionItemY(page.sectionScroll_)+visible*116)==-1);
  }
  std::puts("Metalio mapping: independent side/bezel actions, rotation, held/disabled/simultaneous keys and selector bounds passed");
}
'''

storage_header = r'''
#pragma once
#include <algorithm>
#include <cassert>
#include <cstdint>
#include <cstring>
#include <map>
#include <string>
#include <vector>
inline std::map<std::string,std::vector<uint8_t>> disk;
struct FsFile {
  std::vector<uint8_t>* bytes=nullptr;size_t position=0;
  explicit operator bool()const{return bytes!=nullptr;}
  bool available()const{return bytes && position<bytes->size();}
  size_t read(void* out,size_t count) {
    if(!bytes)return 0;count=std::min(count,bytes->size()-position);
    if(count)std::memcpy(out,bytes->data()+position,count);position+=count;return count;
  }
  size_t write(const void* data,size_t count) {
    if(!bytes)return 0;bytes->resize(std::max(bytes->size(),position+count));
    if(count)std::memcpy(bytes->data()+position,data,count);position+=count;return count;
  }
  void close(){bytes=nullptr;}
};
struct FakeSd {
  bool mkdir(const char*)const{return true;}
  bool remove(const char* path)const{disk.erase(path);return true;}
  bool openFileForRead(const char*,const char* path,FsFile& file)const {
    auto found=disk.find(path);if(found==disk.end())return false;
    file.bytes=&found->second;file.position=0;return true;
  }
  bool openFileForWrite(const char*,const char* path,FsFile& file)const {
    file.bytes=&disk[path];file.bytes->clear();file.position=0;return true;
  }
};
inline FakeSd SdMan;
'''
storage_code = r'''
#include <cstdio>
#include "state/ReaderSetting.h"
#include <Serialization.h>
void readAndValidate(FsFile& file,uint8_t& member,uint8_t maxValue) {
  uint8_t value=255;serialization::readPod(file,value);if(value<maxValue)member=value;
}
int main() {
  auto& settings=READER_SETTINGS;
  const char* path="/.system/reader_settings.bin";
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
  using S=SystemSetting;
  settings.btnLeftAction=S::BTN_ACTION_BOOKMARK;settings.btnRightAction=S::BTN_ACTION_TABLE_OF_CONTENTS;
  settings.btnAiAction=S::BTN_ACTION_QUICK_ACTIONS;settings.btnSideAction=S::BTN_ACTION_EXIT;
  settings.btnSideUpAction=S::BTN_ACTION_OPEN_SETTINGS;settings.btnSideDownAction=S::BTN_ACTION_PAGE_REFRESH;
  settings.textAaAnimation=2;settings.textAaAnimationSpeed=2;settings.fontWeight=23;
  settings.hapticPageTurns=1;settings.hapticNewChapters=1;settings.hapticLookupMode=1;
  settings.tapZoneActions[1]=S::BTN_ACTION_DICTIONARY;
  assert(settings.saveToFile());auto saved=disk[path];
  assert(saved[0]==20 && saved[1]==87);
  settings.btnSideUpAction=S::BTN_ACTION_EXIT;assert(settings.saveToFile());
  assert(disk[path]!=saved); // New fields participate in the unchanged-file hash.
  disk[path]=saved;assert(settings.loadFromFile());
  assert(settings.btnSideUpAction==S::BTN_ACTION_OPEN_SETTINGS);
  assert(settings.btnSideDownAction==S::BTN_ACTION_PAGE_REFRESH);
  for(int version : {17,18,19}) {
    auto fixture=saved;fixture.resize(fixture.size()-(21-version));
    fixture[0]=version;fixture[1]=version+66;disk[path]=fixture;
    settings.btnSideUpAction=255;settings.btnSideDownAction=255;
    assert(settings.loadFromFile());
    assert(settings.btnLeftAction==S::BTN_ACTION_BOOKMARK && settings.btnRightAction==S::BTN_ACTION_TABLE_OF_CONTENTS);
    assert(settings.btnSideUpAction==settings.btnLeftAction && settings.btnSideDownAction==settings.btnRightAction);
    assert(settings.btnAiAction==S::BTN_ACTION_QUICK_ACTIONS && settings.btnSideAction==S::BTN_ACTION_EXIT);
    assert(settings.hapticPageTurns==1 && settings.hapticNewChapters==1 && settings.hapticLookupMode==1);
    assert(settings.fontWeight==23);
    assert(settings.textAaAnimation==(version>=18?2:0));
    assert(settings.textAaAnimationSpeed==(version>=19?2:1));
    if(version==19)assert(settings.tapZoneActions[1]==S::BTN_ACTION_DICTIONARY);
    assert(disk[path][0]==20 && disk[path][1]==87);
  }
  saved[saved.size()-1]=255;saved[saved.size()-2]=255;disk[path]=saved;
  assert(settings.loadFromFile());
  assert(settings.btnSideUpAction==S::BTN_ACTION_PAGE_PREVIOUS && settings.btnSideDownAction==S::BTN_ACTION_PAGE_NEXT);
  std::puts("Metalio settings: v20 round trip/hash, v17/v18/v19 migration, custom tap zones and invalid actions passed");
#else
  assert(settings.saveToFile());assert(disk[path][0]==14 && disk[path][1]==78);
  assert(settings.loadFromFile());std::puts("Other devices retain the v14 reader-settings format");
#endif
}
'''

with tempfile.TemporaryDirectory(prefix='inx-metalio-mapping-') as temp:
    path = Path(temp)
    (path / 'input.cpp').write_text(input_code)
    common = ['c++', '-std=c++17', '-Wall', '-Wextra', '-Werror', '-fsanitize=address,undefined',
              '-I' + str(root / 'src')]
    binary = path / 'input'
    subprocess.run([*common, '-DFREEINK_DEVICE_METALIO_EINK4_PLUS=1',
                    '-DFREEINK_DEVICE_MURPHY_M4=0', '-DFREEINK_DEVICE_PICCO=0',
                    str(path / 'input.cpp'), '-o', str(binary)], check=True)
    subprocess.run([str(binary)], check=True)
    (path / 'SdFat.h').write_text(storage_header)
    (path / 'SDCardManager.h').write_text('#include "SdFat.h"\n')
    (path / 'Arduino.h').write_text('#pragma once\ninline void yield() {}\ninline unsigned long millis(){return 0;}\n')
    (path / 'HardwareSerial.h').write_text(
        '#pragma once\n#include "Arduino.h"\nstruct Logger {template<class... T> void printf(const char*,T...)const{}};\ninline Logger Serial;\n')
    (path / 'storage.cpp').write_text(storage_code)
    for metalio in (0, 1):
        binary = path / ('storage-' + str(metalio))
        subprocess.run([*common, '-Wno-unused-function', '-DINX_SIMULATOR_WEB_ONLY=1', '-DINX_SERIAL=Serial',
                        '-DFREEINK_DEVICE_METALIO_EINK4_PLUS=' + str(metalio),
                        '-I' + str(path), '-I' + str(root / 'lib/Serialization'),
                        str(root / 'src/state/ReaderSetting.cpp'), str(path / 'storage.cpp'),
                        '-o', str(binary)], check=True)
        subprocess.run([str(binary)], check=True)
