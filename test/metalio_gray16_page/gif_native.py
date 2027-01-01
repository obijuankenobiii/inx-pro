#!/usr/bin/env python3
"""Run GIF file callbacks, decode task and production renderer on host fixtures."""
from pathlib import Path
from zipfile import ZipFile
import argparse
import subprocess
import tempfile

root = Path(__file__).resolve().parents[2]
source = (root/'lib/GfxRenderer/JpegRender.cpp').read_text()


def function(signature):
    start = source.index(signature)
    end = source.index('{', start) + 1
    depth = 1
    while depth:
        depth += (source[end] == '{') - (source[end] == '}')
        end += 1
    return source[start:end] + '\n'


code = r'''
#define FREEINK_DEVICE_METALIO_EINK4_PLUS 1
#define STBI_ONLY_GIF
#define STB_IMAGE_IMPLEMENTATION
#include "stb_image.h"
#include <algorithm>
#include <cassert>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <memory>
#include <vector>
#include <string>
namespace ProgressiveCoverCache {std::string prepare(const std::string& path,int,int){return path;}}
#include "BitmapUtil.h"
#include "JpegRender.h"
struct Logger{template<class... Args>void printf(const char*,Args...)const{}};
#define INX_SERIAL Logger{}
constexpr int MALLOC_CAP_SPIRAM=1,MALLOC_CAP_8BIT=2,MALLOC_CAP_INTERNAL=4;
size_t heap_caps_get_largest_free_block(int caps){return caps&MALLOC_CAP_INTERNAL?8192:8*1024*1024;}
uint32_t millis(){return 0;}
void yield(){}void esp_task_wdt_reset(){}
struct ImageServiceBudget{void service(){}};
class FsFile{
 FILE* file=nullptr;
 public:
 FsFile()=default;
 explicit FsFile(const char* path){assert(open(path));}
 bool open(const char* path){file=std::fopen(path,"rb");return file;}
 void close(){if(file)std::fclose(file);file=nullptr;}
 ~FsFile(){close();}
 size_t read(uint8_t* data,size_t bytes){return std::fread(data,1,bytes,file);}
 void seek(uint32_t offset){assert(std::fseek(file,offset,SEEK_SET)==0);}
 size_t position(){return std::ftell(file);}
 size_t size(){auto pos=position();std::fseek(file,0,SEEK_END);auto end=position();seek(pos);return end;}
};
namespace ProgressiveJpegDecode {
uint8_t* load(FsFile&, int*, int*) { return nullptr; } // GIF continues through stb.
}
// Execute the production decode-task body synchronously on the host. Task
// scheduling and the physical display still require an on-device capture.
using TaskHandle_t=void*;using BaseType_t=int;
constexpr int pdPASS=1,pdTRUE=1,portMAX_DELAY=-1,ARDUINO_RUNNING_CORE=0;
TaskHandle_t xTaskGetCurrentTaskHandle(){return reinterpret_cast<void*>(1);}
void xTaskNotifyGive(TaskHandle_t){assert(!"decoder must not use display notifications");}
void vTaskDelete(void*){assert(!"PSRAM stack requires caps-aware deletion");}
void vTaskDeleteWithCaps(void*){}
int ulTaskNotifyTake(int,int){assert(!"pending display notifications must not complete decode");return 1;}
struct StaticSemaphore_t{bool ready=false;};using SemaphoreHandle_t=StaticSemaphore_t*;
SemaphoreHandle_t xSemaphoreCreateBinaryStatic(StaticSemaphore_t* s){s->ready=false;return s;}
void xSemaphoreGive(SemaphoreHandle_t s){s->ready=true;}
int xSemaphoreTake(SemaphoreHandle_t s,int){assert(s->ready);s->ready=false;return pdTRUE;}
void vSemaphoreDelete(SemaphoreHandle_t){}
static bool failCreation=false;
BaseType_t xTaskCreatePinnedToCore(void(*)(void*),const char*,uint32_t,void*,int,TaskHandle_t*,int){return 0;}
BaseType_t xTaskCreatePinnedToCoreWithCaps(void(*entry)(void*),const char*,uint32_t bytes,void* arg,int,TaskHandle_t*,int,int caps){
 assert(bytes==48*1024 && caps==(MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT));
 if(failCreation)return 0;entry(arg);return pdPASS;
}
class GfxRenderer{
 public:
 enum RenderMode{BW,NATIVE_GRAY16};
 RenderMode state=NATIVE_GRAY16;
 bool deferred=false;uint32_t deferredCount=0;
 int width=0,height=0;
 std::vector<uint8_t> native;
 GfxRenderer(int w=1,int h=1):width(w),height(h),native((size_t(w)*h+1)/2,0xFF){}
 RenderMode getRenderMode()const{return state;}
 bool isDarkMode()const{return false;}
 bool shouldDeferImageDecode()const{return deferred;}
 void noteDeferredImageDecode(){assert(deferred);++deferredCount;}
 void drawGrayscale16Pixel(int x,int y,uint8_t level){
  assert(state==NATIVE_GRAY16 && x>=0 && x<width && y>=0 && y<height);
  const size_t i=size_t(y)*width+x;
  native[i/2]=(i&1)?(native[i/2]&0xF0)|level:(native[i/2]&0x0F)|(level<<4);
 }
 uint8_t ink(int x,int y)const{size_t i=size_t(y)*width+x;return (native[i/2]>>((i&1)?0:4))&15;}
 const uint8_t* getGrayscale16Buffer()const{return native.data();}
 struct Region{int x,y,width,height;};
 void quantizeGrayscale16Image(Region r){for(int y=r.y;y<r.y+r.height;++y)for(int x=r.x;x<r.x+r.width;++x)drawGrayscale16Pixel(x,y,((ink(x,y)+2)/5)*5);}
 struct Rectangle{
  GfxRenderer& r;
  void fill(int x,int y,int w,int h,bool black){for(int row=y;row<y+h;++row)for(int col=x;col<x+w;++col)r.drawGrayscale16Pixel(col,row,black?15:0);}
 }rectangle{*this};
 struct BitmapMethods{template<class... Args>void render(Args...){assert(false);}template<class... Args>void maskRoundedOutside(Args...){assert(false);}}bitmap;
 void drawPixel(int,int,bool)const{assert(!"capture must not draw a partial frame");}
 void drawPackedRow1bpp(int,int,int,const uint8_t*)const{assert(!"capture must not write B/W rows");}
};
constexpr int kJpegDitherSolidBlackMax=20,kJpegDitherSolidWhiteMin=255;
constexpr int kJpegTwoBitSolidBlackMax=10,kJpegTwoBitSolidWhiteMin=224;
int adjustOneBitPixel(int x){return x;}
int jpegTone(int x,int,int,int,int,bool){return x;}
uint8_t adjustTwoBitImageLevelForDisplay(uint8_t x){return x;}
void drawPixelForLevel(const GfxRenderer&,int,int,uint8_t){assert(!"native capture must precede legacy planes");}
int darkenOneBitJpegGray(int x){return x;}
'''
for signature in ('int gray16Tone(', 'uint8_t gray16Level(', 'void storeGray16('):
    code += function(signature)
start = source.index('struct ProgressiveRenderOutput {')
end = source.index('\n};', start) + 3
code += source[start:end] + '\n'
start = source.index('struct StbiFileContext {')
end = source.index('bool renderGrayscaleBuffer(', start)
code += source[start:end]
code += function('bool renderProgressiveJpegFull(')
code += r'''
namespace StbImageDecode {
'''
code += function('bool render(FsFile& file, GfxRenderer& renderer,')
code += function('bool getDimensions(FsFile& file, int* outW, int* outH)')
code += '}\n'
gif = (root/'lib/GfxRenderer/GifRender.cpp').read_text()
start = gif.index('bool GifRender::render(')
end = gif.index('\nbool GifRender::fromPath(', start)
code += r'''
class GifRender{
 GfxRenderer& renderer_;
 public:
 explicit GifRender(GfxRenderer& r):renderer_(r){}
 bool render(FsFile&,int,int,int,int,bool,ImageRenderMode,bool,JpegLevelCapture*,float,float);
};
'''+gif[start:end]
code += r'''
void* heap_caps_calloc(size_t count,size_t bytes,int){return std::calloc(count,bytes);}
void heap_caps_free(void* p){std::free(p);}
struct SdIoMutex{struct Lock{Lock(){}~Lock(){}};};
struct SdManager{bool openFileForRead(const char*,const std::string& path,FsFile& f){return f.open(path.c_str());}}SdMan;
struct ImageRenderScope{explicit ImageRenderScope(GfxRenderer&){}};
enum class BmpReaderError{Ok};
class Bitmap{public:explicit Bitmap(FsFile&){}BmpReaderError parseHeaders(){assert(false);return BmpReaderError::Ok;}int getWidth()const{return 1;}int getHeight()const{return 1;}};
struct BitmapRender{enum class RoundedOutside{None};};
struct ImageDisplayCacheOptions{
 bool cropToFill=false,quality=false;uint8_t cropAnchor=128,cropAnchorY=128,cacheVariant=0,renderPlane=0;
 ImageRenderMode mode=ImageRenderMode::OneBit;BitmapRender::RoundedOutside roundedOutside=BitmapRender::RoundedOutside::None;
 int cacheNamespace=0;
};
struct ImageDisplayCache{
 template<class... Args>static bool renderIfAvailable(Args...){return false;}
 template<class... Args>static bool renderGray16IfAvailable(Args...){return false;}
 template<class... Args>static void store(Args...){}
 template<class... Args>static void storeAsync(Args...){}
 template<class... Args>static void storeGray16(Args...){}
};
template<class... Args>bool renderBookThumbnailCache(Args...){return false;}
uint8_t cacheCropAnchor(float v){return static_cast<uint8_t>(std::lround(std::clamp(v,0.f,1.f)*255.f));}
struct PngRender{explicit PngRender(GfxRenderer&){}template<class... Args>bool fromPath(Args...){assert(false);return false;}};
bool JpegRender::fromPath(const std::string&,int,int,int,int,bool,ImageRenderMode,bool,JpegLevelCapture*,float,float,bool)const{assert(false);return false;}
bool JpegRender::fromPathNativeGray16(const std::string&,int,int,int,int,bool,float,float)const{assert(false);return false;}
void JpegRender::replayCapture(const JpegLevelCapture&,ImageRenderMode)const{assert(false);}
class ImageRender{
 public:
 enum class Format{Bitmap,Jpeg,Png,Gif};
 struct Options{
  ImageRenderMode mode=ImageRenderMode::OneBit;
  bool cropToFill=false,quality=false,fastQuality=false,useDisplayCache=true,asyncDisplayCache=false,preserveTransparency=false;
  BitmapRender::RoundedOutside roundedOutside=BitmapRender::RoundedOutside::None;
  uint8_t cacheVariant=0;float cropAnchorX=.5f,cropAnchorY=.5f;int cacheNamespace=0;
 };
 GfxRenderer& renderer_;std::string path_;Format format_=Format::Gif;
 ImageRender(GfxRenderer& r,const char* path):renderer_(r),path_(path){}
 bool render(int,int,int,int,const Options&,JpegLevelCapture*)const;
 bool composeNativeGrayscale(int,int,int,int,const Options&)const;
};
'''
image_source = (root/'lib/GfxRenderer/ImageRender.cpp').read_text()
decoder_source = source
source = image_source
code += function('bool ImageRender::render(int x, int y, int width, int height, const Options& options,')
code += function('bool ImageRender::composeNativeGrayscale(')
source = decoder_source
code += r'''
int main(int argc,char** argv){
 assert(argc>1);
 GfxRenderer deferred;deferred.deferred=true;
 ImageRender missing(deferred,argv[1]);
 assert(!missing.render(0,0,8,8,ImageRender::Options{},nullptr));
 assert(deferred.deferredCount==1);
 for(int file=1;file<argc;++file){
  int w=0,h=0,c=0;stbi_uc* gray=stbi_load(argv[file],&w,&h,&c,1);assert(gray && w>0 && h>0);
  FsFile stream(argv[file]);int infoW=0,infoH=0;
  assert(StbImageDecode::getDimensions(stream,&infoW,&infoH) && infoW==w && infoH==h);
  int light=0,dark=0;
  for(int i=0;i<w*h;++i){light+=gray[i]>=218;dark+=gray[i]<128;}
  assert(light && dark); // Original assets are neither all-black nor all-white.
  for(int shape=0;shape<3;++shape){
   int tw=shape==0?w:shape==1?w/2:684,th=shape==0?h:shape==1?h/2:1000;
   const size_t bytes=(size_t(tw)*th+1)/2;
   std::vector<uint8_t> pixels(bytes+16,0xA5);JpegLevelCapture cap;
   cap.gray16Values=pixels.data();cap.gray16Capacity=bytes;
   GfxRenderer renderer;
   assert(GifRender(renderer).render(stream,3,7,tw,th,shape==2,ImageRenderMode::OneBit,false,&cap,.5,.5));
   assert(cap.gray16Captured && cap.width>0 && cap.height>0 && cap.width<=tw && cap.height<=th);
   assert(cap.drawOffsetX>=3 && cap.drawOffsetY>=7);
   int white=0,black=0;
   for(int i=0;i<cap.width*cap.height;++i){
    int ink=(pixels[i/2]>>((i&1)?0:4))&15;white+=ink==0;black+=ink>=8;
    if(shape==0)assert(ink==gray16Level(gray[i]));
   }
   assert(white && black);for(size_t i=bytes;i<pixels.size();++i)assert(pixels[i]==0xA5);
   // Continue through the real ImageRender dispatch and native page composer.
   // A black initial placeholder must be replaced, including white letterboxing.
   for(bool quality:{false,true}){
    GfxRenderer page(tw+6,th+14);ImageRender image(page,argv[file]);ImageRender::Options opts;
    opts.quality=quality;opts.cropToFill=shape==2;
    assert(image.composeNativeGrayscale(3,7,tw,th,opts));
    for(int y=0;y<th;++y)for(int x=0;x<tw;++x){
     const int sx=x-(cap.drawOffsetX-3),sy=y-(cap.drawOffsetY-7);
     int expected=0;
     if(sx>=0 && sx<cap.width && sy>=0 && sy<cap.height){
      const size_t i=size_t(sy)*cap.width+sx;
      expected=(pixels[i/2]>>((i&1)?0:4))&15;
      if(!quality)expected=((expected+2)/5)*5;
     }
     assert(page.ink(x+3,y+7)==expected);
    }
    assert(page.ink(0,0)==15); // Preserve pixels outside the image rectangle.
   }
  }
  std::printf("GIF full render: %dx%d palette source, FsFile callbacks/task/dispatch, scaled/cropped bounds, white background and dark artwork retained\n",w,h);
  failCreation=true;GfxRenderer failed(w,h);ImageRender failedImage(failed,argv[file]);ImageRender::Options opts;
  assert(!failedImage.composeNativeGrayscale(0,0,w,h,opts));failCreation=false;
  stbi_image_free(gray);
 }
}
'''
parser = argparse.ArgumentParser()
parser.add_argument('--epub', type=Path)
args = parser.parse_args()
with tempfile.TemporaryDirectory(prefix='gif-native-') as directory:
    path = Path(directory)
    # Optional user book stays in temporary storage; no protected asset is committed.
    if args.epub:
        with ZipFile(args.epub) as book:
            fixtures = []
            for name in book.namelist():
                if name.lower().endswith('.gif'):
                    target = path/Path(name).name
                    target.write_bytes(book.read(name))
                    fixtures.append(target)
    else:
        from PIL import Image
        image = Image.new('P', (33, 25))
        image.putpalette([v for gray in range(256) for v in (gray,gray,gray)])
        image.putdata([255 if y%8==0 else 0 if y%8==1 else (x*255)//32 for y in range(25) for x in range(33)])
        target = path/'palette.gif'
        image.save(target)
        fixtures = [target]
    assert fixtures
    (path/'test.cpp').write_text(code)
    subprocess.run(['c++','-std=c++17','-O1','-Wall','-Wextra','-Werror',
                    '-Wno-unused-function','-Wno-unused-parameter','-Wno-unknown-pragmas','-fsanitize=address,undefined',
                    '-I'+str(root/'.pio/libdeps/metalio/stb'),'-I'+str(root/'lib/GfxRenderer'),
                    str(path/'test.cpp'),str(root/'lib/GfxRenderer/ImageToneDither.cpp'),
                    '-o',str(path/'test')],check=True)
    subprocess.run([str(path/'test'),*[str(p) for p in fixtures]],check=True)
