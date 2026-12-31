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
image=(root/'lib/GfxRenderer/ImageRender.cpp').read_text()
select=r'''
#include <cassert>
#include <cstdio>
#include <set>
#include <string>
struct GfxRenderer{};
struct Files{std::set<std::string> paths;bool exists(const char* p){return paths.count(p);}}SdMan;
struct JpegRender{static std::set<std::string> progressive;static bool isProgressive(const std::string& p){return progressive.count(p);}};
std::set<std::string> JpegRender::progressive;
namespace SdIoMutex{struct Lock{};}
struct ImageRender{
 enum class Format{Jpeg,Other};std::string path;Format format;
 ImageRender(GfxRenderer&,std::string p,Format f):path(p),format(f){}
 static Format detectFormat(const std::string&){return Format::Other;}
 static ImageRender create(GfxRenderer&,const std::string&);
};
'''+function(image,'ImageRender ImageRender::create(')+r'''
int main(){GfxRenderer r;std::string original="/.metadata/epub/123/cover.jpg",thumb="/.metadata/epub/123/thumb.jpg";
 SdMan.paths.insert(original);JpegRender::progressive.insert(original);
 assert(ImageRender::create(r,thumb).path==original);
 JpegRender::progressive.clear();assert(ImageRender::create(r,thumb).path==thumb);
 JpegRender::progressive.insert(original);SdMan.paths.clear();assert(ImageRender::create(r,thumb).path==thumb);
 assert(ImageRender::create(r,"/books/thumb.jpg").path=="/books/thumb.jpg");
 assert(ImageRender::create(r,"/.metadata/pdf/123/thumb.jpg").path=="/.metadata/pdf/123/thumb.jpg");
 assert(ImageRender::create(r,"/.metadata/epub/123/thumb.png").path=="/.metadata/epub/123/thumb.png");
 puts("Legacy progressive cover uses retained original; baseline/missing originals, PNGs and unrelated paths unchanged");}
'''
with tempfile.TemporaryDirectory(prefix='progressive-preview-') as directory:
 p=Path(directory)
 for name,content in [('preview',code),('sources',select)]:
  cpp=p/(name+'.cpp');cpp.write_text(content)
  subprocess.run(['c++','-std=c++17','-Wall','-Wextra','-Werror','-Wno-unused-variable','-fsanitize=address,undefined',str(cpp),'-o',str(p/name)],check=True)
  subprocess.run([str(p/name)],check=True)
