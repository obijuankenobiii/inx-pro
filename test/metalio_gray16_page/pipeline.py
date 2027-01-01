#!/usr/bin/env python3
"""Exercise native image decode/cache composition and both EPUB submission paths."""
from pathlib import Path
import subprocess
import tempfile
root=Path(__file__).resolve().parents[2]
image=(root/'lib/GfxRenderer/ImageRender.cpp').read_text()
epub=(root/'src/activity/reader/Epub/EpubActivity.cpp').read_text()
page=(root/'lib/Epub/Epub/Page.cpp').read_text()

def function(source, signature):
    begin=source.index(signature);end=source.index('{',begin)+1;depth=1
    while depth:
        depth+=(source[end]=='{')-(source[end]=='}');end+=1
    return source[begin:end]+'\n'

normal=epub[epub.index('  bool combinedQualityPage = false;'):]
normal=normal[:normal.index('  if (combinedQualityPage) {\n    // The full native page')]
present=epub[epub.index('  if (FREEINK_DEVICE_METALIO_EINK4_PLUS && (presented.highQuality'):]
present=present[:present.index('  if (tracePageTurn)')]
finish=epub[epub.index('  const bool combinedTextAaBase ='):]
finish=finish[:finish.index('  if (highQuality) {')]
code=r'''
#include <algorithm>
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <string>
#include <vector>
constexpr int MALLOC_CAP_SPIRAM=1,MALLOC_CAP_8BIT=2,TAG_PageImage=1;
static bool cacheHit=false,directOk=true,decodeOk=true,allocationOk=true;
static int stores=0;
void* heap_caps_calloc(size_t n,size_t size,int){return allocationOk?calloc(n,size):nullptr;}
void heap_caps_free(void* p){free(p);}
uint8_t cacheCropAnchor(float){return 128;}
struct Logger{template<class... A>void printf(const char*,A...) {}} logger;
#define INX_SERIAL logger
unsigned long millis(){return 1;}
enum class ImageRenderMode{OneBit,TwoBit};
struct HalDisplay{enum RefreshMode{FAST_REFRESH,HALF_REFRESH,FULL_REFRESH};};
struct GfxRenderer {
 enum Mode{BW,NATIVE_GRAY16};Mode state=BW;
 struct Text{}text;
 bool snapshot=true,canBegin=true,canCommit=true;
 int full=0,base=0,window=0,syncs=0,freed=0,copied=0;std::string events;
 uint8_t native[128]={};
 struct Rect {GfxRenderer* owner;void fill(int,int,int,int,bool){assert(owner->state==NATIVE_GRAY16);}} rectangle{this};
 Mode getRenderMode()const{return state;}
 bool copyStoredBwToFramebuffer(){++copied;return snapshot;}
 bool beginGrayscale16(bool=false){if(!canBegin)return false;state=NATIVE_GRAY16;return true;}
 void cancelGrayscale16(){state=BW;}
 void drawGrayscale16Pixel(int x,int y,uint8_t level){assert(state==NATIVE_GRAY16);if(x>=0&&x<16&&y>=0&&y<16)native[(y*16+x)/2]=level;}
 const uint8_t* getGrayscale16Buffer()const{return native;}
 uint8_t animation=0,speed=0;bool reverse=false,pageTextAa=false;
 struct DisplayRegion{int x,y,width,height;};int quantized=0;
 void quantizeGrayscale16Image(DisplayRegion){++quantized;}
 bool commitGrayscale16Page(uint8_t mode=0,bool rev=false,uint8_t rate=1,bool textAa=false){animation=mode;pageTextAa=textAa;reverse=rev;speed=rate;assert(state==NATIVE_GRAY16);++full;state=BW;events+='Q';return canCommit;}
 void freeBwBufferChunks(){snapshot=false;++freed;}
 bool storeBwBuffer(){return snapshot=true;}
 void syncWriteBufferFromActive(){++syncs;}
 void displayBufferAsync(HalDisplay::RefreshMode){++base;events+='B';}
 void displayGrayscaleBase(HalDisplay::RefreshMode){++base;events+='B';}
};
struct ImageDisplayCacheOptions {
 bool cropToFill=false,quality=false;uint8_t cropAnchor=128,cropAnchorY=128,cacheVariant=0;
 int roundedOutside=0,cacheNamespace=0;
};
struct ImageDisplayCache {
 static bool renderGray16IfAvailable(GfxRenderer& r,const std::string&,int,int,int,int,const ImageDisplayCacheOptions&,bool fast,bool compose) {
   assert(compose && !fast && r.state==GfxRenderer::NATIVE_GRAY16);
   if(cacheHit){r.events+='C';r.native[12]=9;}return cacheHit;
 }
 static bool storeGray16(GfxRenderer& r,const std::string&,int,int,int,int,const ImageDisplayCacheOptions&,const uint8_t*) {
   assert(r.state==GfxRenderer::NATIVE_GRAY16);++stores;return true;
 }
};
struct JpegLevelCapture {
 uint8_t* gray16Values=nullptr;size_t gray16Capacity=0;
 bool gray16Captured=false;int width=0,height=0,drawOffsetX=0,drawOffsetY=0;
};
struct JpegRender {
 GfxRenderer& renderer;
 explicit JpegRender(GfxRenderer& r):renderer(r){}
 bool fromPathNativeGray16(const std::string&,int x,int y,int,int,bool,float,float) {
   assert(renderer.state==GfxRenderer::NATIVE_GRAY16);
   if(directOk){renderer.drawGrayscale16Pixel(x,y,7);renderer.events+='J';}return directOk;
 }
};
struct ImageRender {
 enum class Format{Jpeg,Png,Gif,Bitmap};
 struct Options {
   bool cropToFill=false,quality=true,fastQuality=false,useDisplayCache=true;
   ImageRenderMode mode=ImageRenderMode::TwoBit;float cropAnchorX=0.5,cropAnchorY=0.5;
   uint8_t cacheVariant=1;int roundedOutside=0,cacheNamespace=0;
 };
 GfxRenderer& renderer_;std::string path_="fixture";Format format_;
 bool composeNativeGrayscale(int,int,int,int,const Options&)const;
 bool render(int x,int y,int w,int h,const Options& options,JpegLevelCapture* capture)const {
   assert(!options.quality && !options.fastQuality && !options.useDisplayCache);
   if(!decodeOk)return false;
   capture->width=w-1;capture->height=h-1;capture->drawOffsetX=x+1;capture->drawOffsetY=y+1;
   capture->gray16Captured=true;
   for(int i=0;i<capture->width*capture->height;++i) {
     uint8_t& b=capture->gray16Values[i/2];int level=i%16;
     b=(i&1)?uint8_t((b&240)|level):uint8_t((b&15)|(level<<4));
   }
   renderer_.events+='P';return true;
 }
};
'''+function(image,'bool ImageRender::composeNativeGrayscale(')+r'''
struct Element {virtual ~Element()=default;virtual int getTag()const{return TAG_PageImage;}};
namespace StringUtils {bool checkFileExtension(const std::string& path,const char* ext){return path==ext;}}
struct PageImage:Element {
 bool gray=true;ImageRender::Format format=ImageRender::Format::Jpeg;
 std::string getPath()const{return format==ImageRender::Format::Png?".png":".jpg";}
 bool renderNativeQualityWindow(GfxRenderer& renderer,int,int,int,bool,bool quality=true)const {
   ImageRender::Options options;options.quality=quality;
   return ImageRender{renderer,"fixture",format}.composeNativeGrayscale(1,2,6,5,options);
 }
};
bool needsGrayscalePass(const PageImage& image){return image.gray && image.format!=ImageRender::Format::Png;}
struct Page {
 std::vector<std::unique_ptr<Element>> elements;
 void render(GfxRenderer& renderer,int,int,int,int,bool skip,ImageRenderMode) {
   assert(skip && renderer.state==GfxRenderer::NATIVE_GRAY16);renderer.native[0]=5;renderer.events+='T';
 }
 bool renderNativeQualityImages(GfxRenderer&,int,int,int,bool,bool,bool=true)const;
};
'''+function(page,'bool Page::renderNativeQualityImages(')+r'''
struct TextTranslationGuard {TextTranslationGuard(GfxRenderer::Text&,bool){}~TextTranslationGuard(){}};
struct {uint8_t textAaAnimation=2,textAaAnimationSpeed=2;}READER_SETTINGS;
struct EpubActivity {
 bool lastPageTurnForward_=true;
 GfxRenderer renderer;
 struct Annotation {
   std::vector<int> ranges;
   const std::vector<int>& storedRanges()const{return ranges;}
   void drawStoredOverlay(EpubActivity& a){assert(a.renderer.state==GfxRenderer::NATIVE_GRAY16);a.renderer.native[1]=8;}
 }annUi_;
 bool searchNavigationActive_=false;
 int pagesUntilFullRefresh=0;
 bool renderCombinedQualityPage(Page*,int,int,int,int,bool=true);
 bool normal(Page* page,bool enabled,bool medium=false) {
   const bool nativeTextAa=enabled,displayWithQualityPass=enabled&&!medium,bwStored=true,mediumImageGrayscale=medium,highQuality=enabled&&!medium;
   const bool skipBasePageRefresh=false,skipPiccoBasePageRefresh=false,combineTextAaBase=false;
   const int fontId=0,headerFontId=0,orientedMarginLeft=0,orientedMarginTop=0,periodicRefreshPages=10;
   auto displayPageBuffer=[&]{renderer.displayBufferAsync(HalDisplay::FAST_REFRESH);};
'''+normal+r'''
   return combinedQualityPage;
 }
 struct Prepared {
   bool highQuality=true,textAntiAlias=true,hasSlowImages=false,hasImages=true,mediumImageGrayscale=false;
   int refreshMode=HalDisplay::FAST_REFRESH;
 };
 bool prepared(Page* page,const Prepared& presented) {
   const auto turnRefresh=HalDisplay::FAST_REFRESH;const bool combineTextAaBase=false;
'''+present+r'''
   const Prepared& prepared=presented;
   const bool highQuality=prepared.highQuality,nativeTextAa=prepared.textAntiAlias,mediumImageGrayscale=prepared.mediumImageGrayscale;
   const bool pageHasImages=true;
   const int fontId=0,headerFontId=0;
   struct {int totalMarginLeft=0,totalMarginTop=0;}info;
'''+finish+r'''
   return false;
 }
};
namespace ScreenComponents {void drawReaderSearchButtons(GfxRenderer& r){assert(r.state==GfxRenderer::NATIVE_GRAY16);r.native[2]=15;}}
'''+function(epub,'bool EpubActivity::renderCombinedQualityPage(')+r'''
int main() {
 Page page;page.elements.emplace_back(new PageImage);auto png=new PageImage;png->format=ImageRender::Format::Png;page.elements.emplace_back(png);
 for(int prepared=0;prepared<2;++prepared)for(int cached=0;cached<2;++cached) {
   EpubActivity activity;cacheHit=cached;activity.annUi_.ranges.push_back(1);activity.searchNavigationActive_=true;
   const bool shown=prepared?activity.prepared(&page,{}):activity.normal(&page,true);
   assert(shown && activity.renderer.full==1 && activity.renderer.base==0 && activity.renderer.window==0);
   assert(activity.renderer.native[0]==5 && activity.renderer.native[1]==8 && activity.renderer.native[2]==15);
   assert(activity.renderer.freed==1 && !activity.renderer.snapshot && activity.renderer.syncs==0);
   assert(activity.renderer.events.back()=='Q');
 }
 // Mixed Medium image page must keep native AA and the selected style/rate,
 // on direct and prepared paths, with and without a cached ornament.
 for(int prepared=0;prepared<2;++prepared)for(int cached=0;cached<2;++cached)
 for(uint8_t style=0;style<=2;++style)for(uint8_t speed=0;speed<=2;++speed) {
   cacheHit=cached;READER_SETTINGS.textAaAnimation=style;READER_SETTINGS.textAaAnimationSpeed=speed;
   EpubActivity activity;activity.lastPageTurnForward_=false;
   EpubActivity::Prepared medium;medium.highQuality=false;medium.mediumImageGrayscale=true;
   assert(prepared?activity.prepared(&page,medium):activity.normal(&page,true,true));
   assert(activity.renderer.full==1 && !activity.renderer.base && !activity.renderer.window);
   assert(activity.renderer.pageTextAa && activity.renderer.animation==style && activity.renderer.speed==speed && activity.renderer.reverse);
   assert(activity.renderer.quantized==1 && activity.renderer.native[0]==5);
   assert(activity.renderer.state==GfxRenderer::BW && activity.renderer.freed==1);
 }
 // Prologue regression: a JPEG spacer with no grayscale pass still retains
 // the page's native AA and chosen left-to-right animation, in both paths.
 for(int prepared=0;prepared<2;++prepared) {
   Page spacer;auto tiny=new PageImage;tiny->gray=false;spacer.elements.emplace_back(tiny);
   EpubActivity activity;EpubActivity::Prepared medium;medium.highQuality=false;medium.mediumImageGrayscale=true;
   READER_SETTINGS.textAaAnimation=2;READER_SETTINGS.textAaAnimationSpeed=1;
   assert(prepared?activity.prepared(&spacer,medium):activity.normal(&spacer,true,true));
   assert(activity.renderer.full==1 && !activity.renderer.base && activity.renderer.animation==2);
   assert(activity.renderer.native[0]==5 && activity.renderer.quantized==0);
 }
 // Palette GIF illustrations must use the same native capture/composition
 // route, including cached redraws and prepared Medium/Ultra AA pages.
 for(int prepared=0;prepared<2;++prepared)for(int cached=0;cached<2;++cached)
 for(int quality=0;quality<2;++quality) {
   Page gifs;auto gif=new PageImage;gif->format=ImageRender::Format::Gif;gifs.elements.emplace_back(gif);
   cacheHit=cached;directOk=true;decodeOk=true;
   EpubActivity activity;EpubActivity::Prepared options;options.highQuality=quality;options.mediumImageGrayscale=!quality;
   assert(prepared?activity.prepared(&gifs,options):activity.normal(&gifs,true,!quality));
   assert(activity.renderer.full==1 && !activity.renderer.base && !activity.renderer.window);
   assert(cached || activity.renderer.events.find('P')!=std::string::npos);
   assert(activity.renderer.events.find('J')==std::string::npos);
 }
 cacheHit=false;directOk=false;decodeOk=true;
 EpubActivity progressive;assert(progressive.normal(&page,true) && progressive.renderer.full==1);
 decodeOk=false;
 EpubActivity failed;assert(!failed.normal(&page,true));
 assert(failed.renderer.full==0 && failed.renderer.base==1 && failed.renderer.state==GfxRenderer::BW && failed.renderer.snapshot);
 decodeOk=true;directOk=true;png->format=ImageRender::Format::Bitmap;
 EpubActivity mixed;assert(!mixed.normal(&page,true) && mixed.renderer.full==0 && mixed.renderer.base==1);
 EpubActivity beginFailed;beginFailed.renderer.canBegin=false;assert(!beginFailed.normal(&page,true) && beginFailed.renderer.full==0);
 png->format=ImageRender::Format::Png;EpubActivity submitFailed;submitFailed.renderer.canCommit=false;
 assert(!submitFailed.normal(&page,true) && submitFailed.renderer.full==1 && submitFailed.renderer.base==1 && submitFailed.renderer.snapshot);
 puts("Combined EPUB: normal/prepared turns, cached/JPEG/PNG/progressive images, AA/marks and one full-page commit; incomplete pages fail before submission and preserve fallback buffers");
}
'''
with tempfile.TemporaryDirectory(prefix='metalio-gray16-pipeline-') as directory:
    path=Path(directory);(path/'test.cpp').write_text(code)
    subprocess.run(['c++','-std=c++17','-O1','-Wall','-Wextra','-Werror',
                    '-DFREEINK_DEVICE_METALIO_EINK4_PLUS=1','-DFREEINK_DEVICE_EEGO_A4=0','-DFREEINK_DEVICE_PICCO=0',
                    '-fsanitize=address,undefined',str(path/'test.cpp'),'-o',str(path/'test')],check=True)
    subprocess.run([str(path/'test')],check=True)
