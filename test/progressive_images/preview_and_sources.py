#!/usr/bin/env python3
"""Check simulator quality colors/window bounds and legacy-thumbnail source selection."""
from pathlib import Path
import runpy,subprocess,tempfile
root=Path(__file__).resolve().parents[2]
def function(source,signature):
 a=source.index(signature);b=source.index('{',a)+1;depth=1
 while depth:depth+=(source[b]=='{')-(source[b]=='}');b+=1
 return source[a:b]+'\n'
patch=runpy.run_path(str(root/'scripts/simulator_preview.py'))['patch_quality_preview']
renderer=root/'.pio/libdeps/simulator/simulator/src/HalDisplay.cpp'
source=renderer.read_text();source=patch(source);assert patch(source)==source
code=r'''
#include <array>
#include <atomic>
#include <cassert>
#include <cstdint>
#include <cstdio>
struct HalDisplay{static constexpr int DISPLAY_WIDTH=8,DISPLAY_HEIGHT=1,BUFFER_SIZE=1;};
constexpr uint8_t kGrayWhite=255,kGrayLight=200,kGrayDark=96,kGrayBlack=0;
struct State{std::array<uint8_t,1> bwBase{},lsbPlane{},msbPlane{};bool bwBaseValid=true,lsbValid=true,msbValid=true;}grayscalePreviewState;
uint32_t pixelBuf[8];std::atomic<bool> pendingPresent{false};
struct Display{bool inverted=false;bool isInverted()const{return inverted;}const uint8_t* getFrameBuffer()const{return grayscalePreviewState.bwBase.data();}}display;
bool getBit(const uint8_t* p,int x,int){return p[0]&(0x80>>x);}
uint32_t argbGray(uint8_t g){return 0xff000000u|(uint32_t(g)*0x010101u);}
'''+function(source,'void composeGrayscalePreview(')+r'''
int main(){
 auto& s=grayscalePreviewState;s.bwBase[0]=255;s.lsbPlane[0]=0x50;s.msbPlane[0]=0x30;
 composeGrayscalePreview(true);unsigned want[]={255,96,200,0};
 for(int x=0;x<4;++x)assert((pixelBuf[x]&255)==want[x]); // visible even with an all-white B/W base
 for(auto& p:pixelBuf)p=0xff123456u;
 composeGrayscalePreview(true,1,0,2,1);
 assert((pixelBuf[1]&255)==96 && (pixelBuf[2]&255)==200);
 for(int x:{0,3,4,5,6,7})assert(pixelBuf[x]==0xff123456u); // retain text/other images outside window
 display.inverted=true;composeGrayscalePreview(true);
 for(int x=0;x<4;++x)assert((pixelBuf[x]&255)==255-want[x]);
 display.inverted=false;
 for(int base:{0,255})for(int lsb:{0,255})for(int msb:{0,255}){
  s.bwBase[0]=base;s.lsbPlane[0]=lsb;s.msbPlane[0]=msb;composeGrayscalePreview(false);
  int expected=base?255:msb?(lsb?96:200):lsb?96:0;
  for(auto p:pixelBuf)assert((p&255)==unsigned(expected));
 }
 puts("Simulator: absolute quality tones on white base, preserved pixels outside quality window, inversion and legacy overlay mapping");
}
'''
with tempfile.TemporaryDirectory(prefix='progressive-preview-') as directory:
 p=Path(directory)
 for name,content in [('preview',code)]:
  cpp=p/(name+'.cpp');cpp.write_text(content)
  subprocess.run(['c++','-std=c++17','-Wall','-Wextra','-Werror','-Wno-unused-variable','-fsanitize=address,undefined',str(cpp),'-o',str(p/name)],check=True)
  subprocess.run([str(p/name)],check=True)

subprocess.run(['python3',str(root/'test/progressive_images/cover_cache.py')],check=True)
