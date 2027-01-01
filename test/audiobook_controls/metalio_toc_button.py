#!/usr/bin/env python3
"""Verify the production Metalio key source and audiobook TOC dispatch."""
from pathlib import Path
import subprocess
import tempfile
root=Path(__file__).resolve().parents[2]
def method(text, signature):
    start=text.index(signature);end=text.index('{',start)+1;depth=1
    while depth:
        if text[end]=='{':depth+=1
        elif text[end]=='}':depth-=1
        end+=1
    return text[start:end]
hal=(root/'lib/hal_metalio/HalGPIO.cpp').read_text()
reader=(root/'src/activity/reader/Mp3ReaderActivity.cpp').read_text()
start=reader.index('void Mp3ReaderActivity::loop() {')
key=reader.index('const bool frontRightHeld = gpio.isFrontRightPressed();',start)
start=reader.rfind('#if FREEINK_DEVICE_METALIO_EINK4_PLUS\n',start,key)
prefix='void Mp3ReaderActivity::loop() {\n'+reader[start:reader.index('#endif',start)+len('#endif')]
code=r'''
#include <algorithm>
#include <cassert>
#include <cstdint>
#include <cstdio>
namespace freeink::metalioplus {
uint16_t keys=0;constexpr uint8_t PIN_VOLUME_UP=0,PIN_VOLUME_DOWN=1;
uint16_t readPressedKeys(){return keys;}
}
struct HalGPIO {
  static constexpr uint8_t BTN_DOWN=5;
  struct Input {uint8_t mask=0; uint8_t capacitivePageButtonMask()const{return mask;}} inputMgr;
  bool isFrontRightPressed()const;
  bool isVolumeUpPressed()const;
  bool isVolumeDownPressed()const;
} gpio;
struct Mp3ReaderActivity {
  bool frontRightHeld_=false,metadataVisible_=true,volumePopupVisible_=true,tocDrawerVisible_=false,embeddedToc_=true;
  int tocScroll_=0;unsigned renders=0,fallsThrough=0;
  int currentEmbeddedChapter()const{return 7;}
  int currentTocEntry()const{return 7;}
  void renderTocDrawer(){++renders;}
  void loop();
};
'''
code+=method(hal,'bool HalGPIO::isFrontRightPressed() const')
code+=method(hal,'bool HalGPIO::isVolumeUpPressed() const')
code+=method(hal,'bool HalGPIO::isVolumeDownPressed() const')
code+='\n'+prefix+'\n++fallsThrough;\n}\n'
code+=r'''
int main() {
  gpio.inputMgr.mask=(1u<<4)|(1u<<5);
  assert(!gpio.isVolumeUpPressed() && !gpio.isVolumeDownPressed());
  freeink::metalioplus::keys=1;assert(gpio.isVolumeUpPressed() && !gpio.isVolumeDownPressed());
  freeink::metalioplus::keys=2;assert(!gpio.isVolumeUpPressed() && gpio.isVolumeDownPressed());
  freeink::metalioplus::keys=0;gpio.inputMgr.mask=0;
  Mp3ReaderActivity reader;
  // A side volume-down event has no capacitive mask and must not open the TOC.
  reader.loop();assert(!reader.tocDrawerVisible_ && reader.renders==0);
  // Neither the other bezel key nor the HOME key is the front-right key.
  gpio.inputMgr.mask=1u<<4;reader.loop();assert(!reader.tocDrawerVisible_);
  gpio.inputMgr.mask=1u<<HalGPIO::BTN_DOWN;reader.loop();
  assert(reader.tocDrawerVisible_ && reader.tocScroll_==7 && reader.renders==1);
  assert(!reader.metadataVisible_ && !reader.volumePopupVisible_);
  reader.loop();reader.loop();assert(reader.renders==1); // Holding doesn't repeat.
  gpio.inputMgr.mask=0;reader.loop();
  gpio.inputMgr.mask=1u<<HalGPIO::BTN_DOWN;reader.loop();assert(reader.renders==2);
  puts("Metalio capacitive front-right TOC dispatch, held-key suppression and side-volume separation passed");
}
'''
with tempfile.TemporaryDirectory(prefix='inx-metalio-toc-') as temp:
    cpp=Path(temp)/'test.cpp';cpp.write_text(code);binary=Path(temp)/'test'
    subprocess.run(['c++','-std=c++17','-Wall','-Wextra','-Werror','-DFREEINK_DEVICE_METALIO_EINK4_PLUS=1',
                    '-fsanitize=address,undefined',str(cpp),'-o',str(binary)],check=True)
    subprocess.run([str(binary)],check=True)
