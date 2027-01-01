#!/usr/bin/env python3
"""Check native glyph overlap using production text/pixel rendering."""
from pathlib import Path
import subprocess,tempfile
root=Path(__file__).resolve().parents[2]

def function(source,signature):
 a=source.index(signature);b=source.index('{',a)+1;depth=1
 while depth:depth+=(source[b]=='{')-(source[b]=='}');b+=1
 return source[a:b]+'\n'

gfx=(root/'lib/GfxRenderer/GfxRenderer.cpp').read_text()
text=(root/'lib/GfxRenderer/TextRender.cpp').read_text()
code = r'''
#define FREEINK_DEVICE_METALIO_EINK4_PLUS 1
#include <algorithm>
#include <cassert>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <cstdio>
#include <vector>
static int allocationCalls=0,failAt=0;
uint8_t* allocateBwSnapshotChunk(size_t n){return ++allocationCalls==failAt?nullptr:static_cast<uint8_t*>(malloc(n));}
void freeBwSnapshotChunk(void* p){free(p);}
struct Logger{template<class... T>void printf(const char*,T...)const{}} INX_SERIAL;
unsigned long millis(){return 0;}
struct EpdGlyph{uint8_t width=0,height=0;int16_t left=0,top=0,advanceX=0;uint32_t dataOffset=0,dataLength=0;};
struct EpdFontData{bool is4Bit=true,is2Bit=false;const uint8_t* bitmap=nullptr;size_t bitmapSize=0;};
struct EpdFontFamily{
 enum Style{REGULAR,ITALIC};EpdFontData data;EpdGlyph e,f;
 const EpdFontData* getData(Style)const{return &data;}
 const EpdGlyph* getGlyph(uint32_t cp,Style)const{return cp=='f'?&f:&e;}
};
static const uint32_t REPLACEMENT_GLYPH=0xFFFD;
struct ExternalFont{
 const EpdFontFamily* family;const std::vector<uint8_t>* bytes;
 bool getGlyphMetadata(uint32_t cp,EpdGlyph& glyph){glyph=*family->getGlyph(cp,EpdFontFamily::ITALIC);return true;}
 bool getGlyphBitmap(uint32_t off,size_t n,uint8_t* out){assert(off+n<=bytes->size());memcpy(out,bytes->data()+off,n);return true;}
};
struct GfxRenderer{
 enum Orientation{Portrait,LandscapeClockwise,PortraitInverted,LandscapeCounterClockwise};
 enum RenderMode{BW,NATIVE_GRAY16,GRAYSCALE_LSB,GRAYSCALE_MSB,GRAY2_LSB,GRAY2_MSB};
 int panelWidth=256,panelHeight=64,panelWidthBytes=32;size_t frameBufferSize=2048,gray16BufferSize_=8192;
 uint8_t* gray16Buffer_=nullptr;uint8_t* gray16TextMask_=nullptr;
 Orientation orientation=LandscapeCounterClockwise;RenderMode renderMode=BW;
 ExternalFont* stream=nullptr;
 struct Display{std::vector<uint8_t> bw=std::vector<uint8_t>(2048,255);bool supportsGray16Image(){return true;}const uint8_t* getFrameBuffer(){return bw.data();}}display;
 ~GfxRenderer(){free(gray16Buffer_);free(gray16TextMask_);}
 int getScreenWidth()const{return orientation==Portrait||orientation==PortraitInverted?panelHeight:panelWidth;}
 int getFullScreenHeight()const{return orientation==Portrait||orientation==PortraitInverted?panelWidth:panelHeight;}
 RenderMode getRenderMode()const{return renderMode;}
 void rotateCoordinates(int,int,int*,int*)const;
 bool beginGrayscale16(bool textLayer=false);
 void drawGrayscale16Pixel(int,int,uint8_t)const;
 void drawGrayscale16TextPixel(int,int,uint8_t)const;
 void drawPixel(int x,int y,bool black)const{drawGrayscale16Pixel(x,y,black?15:0);}
};
struct TextRender{const GfxRenderer& gfx;void renderChar(const EpdFontFamily&,uint32_t,int*,const int*,bool,EpdFontFamily::Style,bool=false)const;};
ExternalFont* findStreamingFont(const GfxRenderer& gfx,const EpdFontData*){return gfx.stream;}
bool embeddedGlyphBitmapIsValid(const EpdFontData* data,const EpdGlyph* g){return g && g->dataOffset+g->dataLength<=data->bitmapSize;}
uint8_t mapQualityGray2Level(uint8_t x){return x&3;}
bool mediumTextPlaneShouldClear(const GfxRenderer&,uint8_t){return false;}
'''
for n in ['void GfxRenderer::rotateCoordinates(', 'bool GfxRenderer::beginGrayscale16(', 'void GfxRenderer::drawGrayscale16Pixel(', 'void GfxRenderer::drawGrayscale16TextPixel(']:code+=function(gfx,n)
for n in ['int glyphAdvanceX(', 'uint8_t imageLevelFromFontBmpVal(', 'uint8_t nativeTextCoverageLevel(', 'void renderMediumTextPlanePixel(', 'void renderSolidTextPixel(', 'bool read1BitGlyphPixel(', 'bool read1BitRowPixel(', 'uint8_t read2BitRowPixel(', 'void TextRender::renderChar(']:code+=function(text,n)
code += r'''
static int coverage(const EpdGlyph& g,int x,int y){
 if(x<g.width/2)return (x+y)%3==0?0:((x*3+y*5)%15+1);
 return (x+y)%4==0?0:((x*7+y*3)%15+1);
}
static void run(int rotation,int streamed,int large,bool textLayer){
 GfxRenderer gfx;gfx.orientation=static_cast<GfxRenderer::Orientation>(rotation);
 EpdFontFamily family;family.e={7,9,0,9,6,0,0};family.f={uint8_t(large?129:7),uint8_t(large?40:11),-3,11,5,0,0};
 std::vector<uint8_t> bitmap;
 for(auto* g:{&family.e,&family.f}){
  g->dataOffset=bitmap.size();g->dataLength=((g->width+1)/2)*g->height;
  bitmap.resize(bitmap.size()+g->dataLength,0);
  for(int y=0;y<g->height;++y)for(int x=0;x<g->width;++x)
   bitmap[g->dataOffset+y*((g->width+1)/2)+x/2]|=coverage(*g,x,y)<<((x&1)?0:4);
 }
 family.data.bitmap=streamed?nullptr:bitmap.data();family.data.bitmapSize=bitmap.size();
 ExternalFont stream{&family,&bitmap};if(streamed)gfx.stream=&stream;
 std::vector<uint8_t> expected(gfx.panelWidth*gfx.panelHeight,0);
 const int baseX=5,baseline=15;
 int pen=baseX;
 for(auto* g:{&family.e,&family.f}){
  for(int y=0;y<g->height;++y)for(int x=0;x<g->width;++x){
   int sx=pen+g->left+x,sy=baseline-g->top+y;
   if(sx<0||sy<0||sx>=gfx.getScreenWidth()||sy>=gfx.getFullScreenHeight())continue;
   int nx,ny;gfx.rotateCoordinates(sx,sy,&nx,&ny);int pixel=ny*gfx.panelWidth+nx;
   expected[pixel]=std::max<int>(expected[pixel],coverage(*g,x,y));
  }
  pen+=g->advanceX;
 }
 // Seed the same union as the prior B/W page. Its AA edge placeholders are
 // black, so blindly MAX-blending with the initial page would also fail.
 for(size_t p=0;p<expected.size();++p)if(expected[p])gfx.display.bw[p/8]&=~(0x80>>(p&7));
 assert(gfx.beginGrayscale16(textLayer));
 TextRender tr{gfx};pen=baseX;
 tr.renderChar(family,'e',&pen,&baseline,true,EpdFontFamily::ITALIC);
 tr.renderChar(family,'f',&pen,&baseline,true,EpdFontFamily::ITALIC);
 assert(pen==baseX+family.e.advanceX+family.f.advanceX);
 int wrong=0;
 for(size_t p=0;p<expected.size();++p){
  int actual=(gfx.gray16Buffer_[p/2]>>((p&1)?0:4))&15;
  wrong+=actual!=expected[p];
 }
 if(textLayer)assert(!wrong);else assert(wrong); // Reproduce the original cut-off.
 if(textLayer){
  // Every coverage pair composites correctly after replacing the B/W base.
  for(int prior=0;prior<16;++prior)for(int next=0;next<16;++next){
   assert(gfx.beginGrayscale16(true));
   gfx.drawGrayscale16TextPixel(2,2,prior);gfx.drawGrayscale16TextPixel(2,2,next);
   int nx,ny;gfx.rotateCoordinates(2,2,&nx,&ny);int p=ny*gfx.panelWidth+nx;
   assert(((gfx.gray16Buffer_[p/2]>>((p&1)?0:4))&15)==std::max(prior,next));
   // The image/clear API remains absolute, including white.
   gfx.drawGrayscale16Pixel(2,2,0);assert(((gfx.gray16Buffer_[p/2]>>((p&1)?0:4))&15)==0);
   gfx.drawGrayscale16TextPixel(2,2,15);renderSolidTextPixel(gfx,2,2,false);
   assert(((gfx.gray16Buffer_[p/2]>>((p&1)?0:4))&15)==0);
  }
 }
}
int main(){
 for(int r=0;r<4;++r)for(int stream=0;stream<2;++stream)for(int large=0;large<2;++large){run(r,stream,large,false);run(r,stream,large,true);}
 GfxRenderer image;int before=allocationCalls;assert(image.beginGrayscale16());assert(allocationCalls==before+1 && !image.gray16TextMask_);
 GfxRenderer noMask;failAt=allocationCalls+2;assert(!noMask.beginGrayscale16(true) && noMask.renderMode==GfxRenderer::BW);failAt=0;
 assert(noMask.beginGrayscale16(true));
 puts("Native italic overhang: original e/f cutoff reproduced; embedded/streamed/oversized row glyphs, all rotations and coverage pairs preserve neighbors and AA; advances unchanged; image writes remain absolute; mask failure is safe");
}
'''
with tempfile.TemporaryDirectory(prefix='native-text-overlap-') as d:
 p=Path(d);(p/'test.cpp').write_text(code)
 subprocess.run(['c++','-std=c++20','-O2','-Wall','-Wextra','-Werror','-fsanitize=address,undefined',str(p/'test.cpp'),'-o',str(p/'test')],check=True)
 subprocess.run([str(p/'test')],check=True)
