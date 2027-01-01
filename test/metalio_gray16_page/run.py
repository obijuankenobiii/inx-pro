#!/usr/bin/env python3
"""Check real native-window packing and composed full-page presentation."""
from pathlib import Path
import subprocess
import tempfile
root = Path(__file__).resolve().parents[2]
source = (root/'lib/GfxRenderer/GfxRenderer.cpp').read_text()
sdk = (root/'freeink-sdk/libs/display/FreeInkDisplay/src/FreeInkDisplay.cpp').read_text()

def function(source, signature):
    begin=source.index(signature);end=source.index('{',begin)+1;depth=1
    while depth:
        depth+=(source[end]=='{')-(source[end]=='}');end+=1
    return source[begin:end]+'\n'

code=r'''
#define FREEINK_DEVICE_METALIO_EINK4_PLUS 1
#include <algorithm>
#include <cassert>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <cstdio>
#include <vector>
static bool allocationFails=false;
uint8_t* allocateBwSnapshotChunk(size_t bytes) { return allocationFails?nullptr:static_cast<uint8_t*>(malloc(bytes)); }
void freeBwSnapshotChunk(uint8_t* p) { free(p); }
struct GfxRenderer {
 enum Orientation {Portrait,LandscapeClockwise,PortraitInverted,LandscapeCounterClockwise};
 enum RenderMode {BW,NATIVE_GRAY16};
 struct DisplayRegion {int x,y,width,height;};
 int panelWidth=32,panelHeight=16;size_t frameBufferSize=64;
 Orientation orientation=LandscapeCounterClockwise;RenderMode renderMode=NATIVE_GRAY16;
 std::vector<uint8_t> native=std::vector<uint8_t>(256,0x56);
 uint8_t* gray16Buffer_=native.data();
 struct Display {
   int full=0,windows=0,cleanups=0,aa=-1;bool succeeds=true;
   uint16_t x=0,y=0,w=0,h=0;
   uint8_t bw[64]={},active[64]={};std::vector<uint8_t> shown;
   void setTextAaAnimation(uint8_t mode,bool) { aa=mode; }
   bool displayGray16Image(const uint8_t* p,bool off,bool fast) {
     assert(off && !fast && aa==0);++full;shown.assign(p,p+256);return succeeds;
   }
   bool displayGray16ImageWindow(const uint8_t* p,uint16_t px,uint16_t py,uint16_t pw,uint16_t ph,bool,bool) {
     ++windows;x=px;y=py;w=pw;h=ph;shown.assign(p,p+pw/2*ph);return succeeds;
   }
   uint8_t* getFrameBuffer() { return bw; }
   void cleanupGrayscaleBuffers(const uint8_t* p) { ++cleanups;memcpy(active,p,sizeof(active)); }
 } mutable display;
 int getScreenWidth() const { return orientation==Portrait || orientation==PortraitInverted?panelHeight:panelWidth; }
 int getFullScreenHeight() const { return orientation==Portrait || orientation==PortraitInverted?panelWidth:panelHeight; }
 void rotateCoordinates(int,int,int*,int*) const;
 void setTextAaAnimation(uint8_t,bool=false)const;
 bool mapDisplayRegion(const DisplayRegion&,uint16_t*,uint16_t*,uint16_t*,uint16_t*) const;
 bool displayGray16ImageWindow(const uint8_t*,const DisplayRegion&,bool,bool) const;
 bool composeGrayscale16Image(const uint8_t*,const DisplayRegion&);
 bool commitGrayscale16Page(uint8_t animationMode=0,bool reverse=false,uint8_t animationSpeed=1,bool textAa=false);
 uint8_t animatedMode=0,animatedSpeed=0;bool animatedReverse=false;int textCommits=0;
 bool commitGrayscale16Text(uint8_t mode,bool reverse,uint8_t speed){++textCommits;animatedMode=mode;animatedSpeed=speed;animatedReverse=reverse;display.aa=0;bool shown=display.displayGray16Image(gray16Buffer_,true,false);renderMode=BW;return shown;}
 void drawGrayscale16Pixel(int x,int y,uint8_t value)const {int nx,ny;rotateCoordinates(x,y,&nx,&ny);auto& b=gray16Buffer_[ny*16+nx/2];b=(nx&1)?uint8_t((b&240)|value):uint8_t((b&15)|(value<<4));}
 void quantizeGrayscale16Image(const DisplayRegion&);
};
'''
for signature in ['void GfxRenderer::rotateCoordinates(', 'bool GfxRenderer::mapDisplayRegion(',
                  'bool GfxRenderer::displayGray16ImageWindow(', 'bool GfxRenderer::composeGrayscale16Image(',
                  'bool GfxRenderer::commitGrayscale16Page(', 'void GfxRenderer::quantizeGrayscale16Image(',
                  'void GfxRenderer::setTextAaAnimation(']:
    code+=function(source,signature)
code+=r'''
struct EpdBus{};struct DisplayPmLock{DisplayPmLock(){}~DisplayPmLock(){}};
struct Driver {
 bool displayGray16ImageWindow(EpdBus&,const uint8_t* p,bool,bool,uint16_t,uint16_t,uint16_t w,uint16_t h) {
   assert(w==3 && h==3);for(int i=0;i<5;++i)assert(p[i]==uint8_t(0xAF));return true;
 }
};
struct FreeInkDisplay {
 Driver driver,*_driver=&driver;EpdBus _bus;
 bool _inverted=true,_inversionDirty=false,_shadowValid=true,_redRamSynced=true;
 int getDisplayWidth() const { return 1216; }int getDisplayHeight() const { return 684; }
 bool supportsGray16Image() const {return true;}
 void cancelGrayscalePass(){}void syncPendingAsync(){}
 static void invertBytes(uint8_t* p,size_t bytes) {for(size_t i=0;i<bytes;++i)p[i]=~p[i];}
 bool displayGray16ImageWindow(const uint8_t*,uint16_t,uint16_t,uint16_t,uint16_t,bool,bool);
};
'''+function(sdk,'bool FreeInkDisplay::displayGray16ImageWindow(')+r'''
int main() {
 std::vector<uint8_t> image(256);for(size_t i=0;i<image.size();++i)image[i]=uint8_t(i*7+3);
 for(int rotation=0;rotation<4;++rotation)for(auto region : {GfxRenderer::DisplayRegion{3,2,9,7},{-2,-1,11,9},{0,0,1,1}}) {
   GfxRenderer renderer;renderer.orientation=static_cast<GfxRenderer::Orientation>(rotation);
   for(uint8_t style=0;style<=3;++style){
     renderer.setTextAaAnimation(style,true);
     const bool landscape=rotation==GfxRenderer::LandscapeClockwise || rotation==GfxRenderer::LandscapeCounterClockwise;
     const int expected=landscape && (style==1 || style==2)?3-style:style;
     assert(renderer.display.aa==expected);
   }
   assert(renderer.displayGray16ImageWindow(image.data(),region,true,false));
   const auto& d=renderer.display;
   assert(d.windows==1 && d.full==0 && d.shown.size()==size_t(d.w/2*d.h));
   for(int row=0;row<d.h;++row)for(int col=0;col<d.w/2;++col)
     assert(d.shown[row*d.w/2+col]==image[(d.y+row)*16+d.x/2+col]);
   assert(renderer.composeGrayscale16Image(image.data(),region));
   for(int y=0;y<renderer.getFullScreenHeight();++y)for(int x=0;x<renderer.getScreenWidth();++x) {
     int nx=0,ny=0;renderer.rotateCoordinates(x,y,&nx,&ny);const int pixel=ny*32+nx;
     const bool inside=x>=region.x && y>=region.y && x<region.x+region.width && y<region.y+region.height;
     const uint8_t expected=inside?image[pixel/2]:0x56;
     const int shift=(pixel&1)?0:4;
     assert(((renderer.native[pixel/2]>>shift)&15)==((expected>>shift)&15));
   }
   const auto expected=renderer.native;
   assert(renderer.commitGrayscale16Page() && renderer.display.full==1 && renderer.renderMode==GfxRenderer::BW);
   assert(renderer.display.shown==expected && renderer.display.cleanups==1);
   assert(memcmp(renderer.display.bw,renderer.display.active,64)==0);
   for(int pixel=0;pixel<512;++pixel) {
     const int ink=(expected[pixel/2]>>((pixel&1)?0:4))&15;
     assert(bool(renderer.display.bw[pixel/8]&(0x80>>(pixel&7)))==(ink<8));
   }
   assert(!renderer.commitGrayscale16Page() && renderer.display.full==1);
   renderer.renderMode=GfxRenderer::NATIVE_GRAY16;renderer.native=expected;
   renderer.quantizeGrayscale16Image(region);
   for(int y=0;y<renderer.getFullScreenHeight();++y)for(int x=0;x<renderer.getScreenWidth();++x) {
     int nx=0,ny=0;renderer.rotateCoordinates(x,y,&nx,&ny);const int pixel=ny*32+nx,shift=(pixel&1)?0:4;
     int want=(expected[pixel/2]>>shift)&15;
     const bool inside=x>=region.x && y>=region.y && x<region.x+region.width && y<region.y+region.height;
     if(inside)want=((want*3+7)/15)*5;
     assert(((renderer.native[pixel/2]>>shift)&15)==want);
   }
   assert(renderer.commitGrayscale16Page(2,true,2));
   assert(renderer.animatedMode==2 && renderer.animatedSpeed==2 && renderer.animatedReverse);
   assert(renderer.display.full==2 && renderer.display.cleanups==2);
   renderer.renderMode=GfxRenderer::NATIVE_GRAY16;
   assert(renderer.commitGrayscale16Page(0,false,1,true));
   assert(renderer.animatedMode==0 && renderer.textCommits==2);
   assert(renderer.display.full==3 && renderer.display.cleanups==3);
 }
 GfxRenderer renderer;allocationFails=true;
 assert(!renderer.displayGray16ImageWindow(image.data(),{3,2,9,7},true,false) && renderer.display.windows==0);
 allocationFails=false;assert(!renderer.composeGrayscale16Image(image.data(),{50,50,2,2}));
 renderer.display.succeeds=false;assert(!renderer.commitGrayscale16Page() && renderer.display.cleanups==0);
 FreeInkDisplay facade;uint8_t tight[5];memset(tight,0x50,sizeof(tight));
 assert(facade.displayGray16ImageWindow(tight,8,5,3,3,true,false));
 for(uint8_t value:tight)assert(value==0x50);
 puts("Ultra windows: correct full-panel crop/stride in every rotation; composed page uses one full quality run and syncs BW image baseline; tight inverted windows stay in bounds");
}
'''
with tempfile.TemporaryDirectory(prefix='metalio-gray16-page-') as directory:
    path=Path(directory);(path/'test.cpp').write_text(code)
    subprocess.run(['c++','-std=c++17','-O1','-Wall','-Wextra','-Werror','-fsanitize=address,undefined',
                    str(path/'test.cpp'),'-o',str(path/'test')],check=True)
    subprocess.run([str(path/'test')],check=True)
