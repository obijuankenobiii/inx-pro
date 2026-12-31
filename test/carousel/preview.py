#!/usr/bin/env python3
"""Builder projection previews: no bitmap reads, image rendering or heap allocations."""
from pathlib import Path
import subprocess,tempfile
ROOT=Path(__file__).resolve().parents[2]
WIDGET=ROOT/'src/activity/page/components/widget'
def function(source,signature):
 start=source.index(signature);end=source.index('{',start)+1;depth=1
 while depth:
  depth+=(source[end]=='{')-(source[end]=='}');end+=1
 return source[start:end]
for name in ['Carousel','Favorites']:
 source=(WIDGET/(name+'.cpp')).read_text()
 body=function(source,'void '+name+'::preview(')
 assert 'SlideCarousel::preview(' in body and 'SlideCarousel::render(' not in body
 assert 'SlideCarousel::render(' in function(source,'void '+name+'::render(')

with tempfile.TemporaryDirectory(prefix='inx-projected-preview-') as directory:
 p=Path(directory);(p/'state').mkdir()
 (p/'state/SystemSetting.h').write_text('#pragma once\nstruct Settings {int bitmapRoundedCorners=0;};inline Settings SETTINGS;\n')
 (p/'GfxRenderer.h').write_text(r'''#pragma once
#include <vector>
#include <cstdint>
#include <cassert>
class GfxRenderer {public:
 int width,height,left,top,right,bottom;bool dark=false;size_t pixelsDrawn=0;
 std::vector<uint8_t> pixels;
 GfxRenderer(int w,int h):width(w),height(h),left(0),top(0),right(w),bottom(h),pixels(w*h){}
 int getScreenWidth()const{return width;}
 void drawPixel(int x,int y,bool ink){
  assert(x>=left&&x<right&&y>=top&&y<bottom);
  pixels[y*width+x]=ink^dark;++pixelsDrawn;
 }
 // These paths must never be used by the builder.
 bool readPackedRow1bpp(int,int,int,uint8_t*){assert(false);return false;}
 void drawPackedRow1bpp(int,int,int,const uint8_t*){assert(false);}
};
''')
 (p/'main.cpp').write_text(r'''
#include "SlideCarousel.h"
#include <GfxRenderer.h>
#include "state/SystemSetting.h"
#include <cstdlib>
#include <new>
#include <cassert>
#include <cstdio>
#include <set>
#include <chrono>
bool monitor=false;size_t allocations=0;
void* operator new(size_t n){if(monitor)++allocations;if(void* p=std::malloc(n))return p;throw std::bad_alloc();}
void operator delete(void* p)noexcept{std::free(p);}
void operator delete(void* p,size_t)noexcept{std::free(p);}
uint64_t hash(const std::vector<uint8_t>& pixels){uint64_t result=1469598103934665603ULL;for(auto bit:pixels)result=(result^bit)*1099511628211ULL;return result;}
int main(){
 unsigned cases=0;std::set<uint64_t> roundingHashes;
 auto start=std::chrono::steady_clock::now();
 for(auto style:{HomeTheme::CarouselStyle::Stack,HomeTheme::CarouselStyle::Slide,HomeTheme::CarouselStyle::SlideFront,HomeTheme::CarouselStyle::Panorama})
 for(auto dimensions:{std::pair<int,int>{48,28},{200,90},{480,340},{684,550},{1216,800}})
 for(bool full:{false,true})for(int rounding:{0,1,2})for(bool dark:{false,true})
 for(auto shadow:{HomeTheme::CarouselShadowStyle::None,HomeTheme::CarouselShadowStyle::Black,HomeTheme::CarouselShadowStyle::Gray}){
  const int width=dimensions.first,height=dimensions.second;
  GfxRenderer renderer(width+26,height+54);renderer.dark=dark;
  for(size_t i=0;i<renderer.pixels.size();++i)renderer.pixels[i]=(i%7==0);
  const auto original=renderer.pixels;
  renderer.left=13;renderer.top=27;renderer.right=width+13;renderer.bottom=height+27;
  SETTINGS.bitmapRoundedCorners=rounding;
  auto layout=projectedCarouselLayout(13,27,width,height,10,full,3,style);
  allocations=0;monitor=true;
  SlideCarousel::preview(renderer,layout,shadow);
  monitor=false;
  assert(allocations==0&&renderer.pixels!=original);
  assert(renderer.pixelsDrawn<=size_t(width)*height*3); // hidden layers do not repaint the full stack
  for(int y=0;y<renderer.height;++y)for(int x=0;x<renderer.width;++x)
   if(x<13||x>=width+13||y<27||y>=height+27)assert(renderer.pixels[y*renderer.width+x]==original[y*renderer.width+x]);
  if(style==HomeTheme::CarouselStyle::Stack&&width==480&&full&&!dark&&shadow==HomeTheme::CarouselShadowStyle::None)
   roundingHashes.insert(hash(renderer.pixels));
  ++cases;
 }
 assert(roundingHashes.size()==3);
 // Check the actual painted top/bottom edges of both middle placeholders.
 // EEGO 40% requests four; adaptive four-cover rows share the same geometry.
 for(auto style:{HomeTheme::CarouselStyle::Panorama,HomeTheme::CarouselStyle::SlideFront})for(int hint:{0,4}){
  GfxRenderer preview(626,354);
  SETTINGS.bitmapRoundedCorners=0;
  auto row=projectedCarouselLayout(13,27,600,300,10,true,hint,style);
  assert(row.count==4);
  SlideCarousel::preview(preview,row,HomeTheme::CarouselShadowStyle::None);
  for(const auto& card:row.cards){
   if(card.tilt||card.width==0)continue;
   for(int x:{card.x+2,card.x+card.width/2,card.x+card.width-3}){
    assert(preview.pixels[card.y*preview.width+x]==1);
    assert(preview.pixels[(card.y+card.height-1)*preview.width+x]==1);
    assert(preview.pixels[(card.y-1)*preview.width+x]==0);
   }
  }
  assert(row.cards[2].tilt==0&&row.cards[3].tilt==0);
 }
 GfxRenderer renderer(200,100);auto before=renderer.pixels;
 SlideCarousel::preview(renderer,SlideCarouselLayout{},HomeTheme::CarouselShadowStyle::Gray);
 assert(renderer.pixels==before&&renderer.pixelsDrawn==0);
 printf("%u preview cases: no allocations/bitmap staging, clipped bounds, bounded visible paint, rounding, dark mode and all shadows passed (host %.0f ms)\n",cases,
        std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-start).count());
}
''')
 for device in ['default','metalio','eego']:
  exe=p/device
  subprocess.run(['c++','-O2','-std=c++17','-Wall','-Wextra','-Werror','-fsanitize=address,undefined',
    '-DFREEINK_DEVICE_METALIO_EINK4_PLUS='+str(int(device=='metalio')),
    '-DFREEINK_DEVICE_EEGO_A4='+str(int(device=='eego')),'-I'+str(p),'-I'+str(WIDGET),'-I'+str(ROOT/'src'),
    str(WIDGET/'SlideCarouselPreview.cpp'),str(p/'main.cpp'),'-o',str(exe)],check=True)
  subprocess.run([str(exe)],check=True)
