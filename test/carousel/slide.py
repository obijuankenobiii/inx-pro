#!/usr/bin/env python3
"""Compile the production perspective compositor under ASan/UBSan."""
from pathlib import Path
import subprocess
import tempfile

root = Path(__file__).resolve().parents[2]
widget = root / "src/activity/page/components/widget"
with tempfile.TemporaryDirectory(prefix="inx-slide-") as directory:
    p = Path(directory)
    (p / "state").mkdir()
    (p / "state/SystemSetting.h").write_text(
        "#pragma once\nstruct Settings {int bitmapRoundedCorners=0;}; inline Settings SETTINGS;\n")
    (p / "esp_heap_caps.h").write_text("""#pragma once
#include <cstdlib>
inline bool failAllocation=false;
constexpr int MALLOC_CAP_SPIRAM=1,MALLOC_CAP_8BIT=2;
inline void* heap_caps_malloc(size_t n,int){return failAllocation?nullptr:malloc(n);}
inline void heap_caps_free(void* p){free(p);}
""")
    (p / "GfxRenderer.h").write_text("""#pragma once
#include <cstdint>
#include <cstring>
#include <vector>
class GfxRenderer {public:
 int width,height;bool dark=false,image=false;std::vector<uint8_t> pixels;
 GfxRenderer(int w,int h):width(w),height(h),pixels(w*h){}
 int getScreenWidth()const{return width;}
 bool isImageRendering()const{return image;}
 void setImageRendering(bool v){image=v;}
 void drawPixel(int x,int y,bool ink){if(x>=0&&y>=0&&x<width&&y<height)pixels[y*width+x]=ink^(dark&&!image);}
 bool readPackedRow1bpp(int x,int y,int w,uint8_t* row){
  memset(row,0,(w+7)/8);for(int i=0;i<w;++i)if(x+i>=0&&x+i<width&&y>=0&&y<height&&pixels[y*width+x+i])row[i/8]|=0x80>>(i%8);return true;}
 void drawPackedRow1bpp(int x,int y,int w,const uint8_t* row){for(int i=0;i<w;++i)drawPixel(x+i,y,row[i/8]&(0x80>>(i%8)));}
};
""")
    (p / "main.cpp").write_text(r'''
#include "SlideCarousel.h"
#include <GfxRenderer.h>
#include <esp_heap_caps.h>
#include "state/SystemSetting.h"
#include <cassert>
#include <cstdio>
#include <set>
bool texture(int offset,int x,int y,int w,int h){return x==0||y==0||x==w-1||y==h-1||((x/3+y/5+offset+20)%3)==0;}
int main(){
#if defined(FREEINK_DEVICE_EEGO_A4) && FREEINK_DEVICE_EEGO_A4
 constexpr bool eego=true;
#else
 constexpr bool eego=false;
#endif
 unsigned cases=0;
 for(int width:{48,200,480,800})for(int height:{28,90,340})for(int books:{0,1,2,3,4,5,10})
 for(bool full:{false,true})for(int rounding:{0,1,2})for(bool dark:{false,true})for(bool three:{false,true})for(bool front:{false,true}){
  GfxRenderer renderer(width+26,height+54);renderer.dark=dark;SETTINGS.bitmapRoundedCorners=rounding;
  for(size_t i=0;i<renderer.pixels.size();++i)renderer.pixels[i]=(i%7)==0;
  const auto original=renderer.pixels;
  auto layout=slideCarouselLayout(13,27,width,height,books,full,three,front);
  std::set<int> offsets;
  for(int i=0;i<layout.count;++i){
   const auto& c=layout.cards[i];assert(offsets.insert(c.offset).second);
   if((!front&&!eego)||c.offset==0)assert(c.x>=13&&c.x+c.width<=13+width);
   assert(c.y>=27&&c.y+c.height<=27+height);
   int sx,sy;
   assert(c.sourceAt(c.x+c.width/2,c.y+c.height/2,sx,sy,rounding));
   assert(sx>=0&&sx<c.sourceWidth&&sy>=0&&sy<c.height);
   if(c.tilt){
    // Front reverses the receding edge without mirroring the cover texture.
    assert((c.tilt>0)==((c.offset<0)!=front));
    assert(!c.sourceAt(c.tilt>0?c.x+c.width-1:c.x,c.y,sx,sy));
    assert(c.sourceAt(c.tilt>0?c.x:c.x+c.width-1,c.y,sx,sy));
   }
  }
  assert(layout.count==(books==0?0:books==1?1:books==2?2:books<5||(three&&!eego)||front?3:5));
  if(front&&books>=3){
   const auto& left=layout.cards[0];const auto& right=layout.cards[1];const auto& center=layout.cards[2];
   assert(left.offset==-1&&center.offset==0&&right.offset==1);
   assert(left.x+left.width<center.x&&center.x+center.width<right.x);
   assert(center.x-(left.x+left.width)==20&&right.x-(center.x+center.width)==20);
   assert(SlideCarousel::hitTest(layout,left.x+left.width,center.y+center.height/2,rounding)==100);
   assert(SlideCarousel::hitTest(layout,center.x+center.width,center.y+center.height/2,rounding)==100);
  }
  int draws=0;
  SlideCarousel::render(renderer,layout,HomeTheme::CarouselShadowStyle::None,
   [&](int offset,int x,int y,int w,int h){++draws;for(int row=0;row<h;++row)for(int col=0;col<w;++col)renderer.drawPixel(x+col,y+row,texture(offset,col,row,w,h));});
  assert(draws==layout.count&&!renderer.isImageRendering());
  for(int y=0;y<renderer.height;++y)for(int x=0;x<renderer.width;++x){
   bool expected=original[y*renderer.width+x];int hit=100;
   for(int i=0;i<layout.count;++i){int sx,sy;const auto& c=layout.cards[i];
    if(x>=13&&x<13+width&&y>=27&&y<27+height&&c.sourceAt(x,y,sx,sy,rounding)){
     int a,b;bool edge=!c.sourceAt(x-1,y,a,b,rounding)||!c.sourceAt(x+1,y,a,b,rounding)||!c.sourceAt(x,y-1,a,b,rounding)||!c.sourceAt(x,y+1,a,b,rounding);
     expected=(edge||texture(c.offset,sx,sy,c.sourceWidth,c.height))^dark;hit=c.offset;}}
   assert(renderer.pixels[y*renderer.width+x]==expected);
   assert(SlideCarousel::hitTest(layout,x,y,rounding)==hit);
  }
  ++cases;
 }
 for(int value=0;value<=30;++value)for(int slot=0;slot<4;++slot){
  using L=HomeTheme::Layout;auto layout=static_cast<L>(value);
  bool expected=value==1 || (value==8&&slot==0)||(value==9&&slot==1)||(value==10&&slot==2)
    || ((value==14||value==15)&&slot==0)||((value==16||value==17)&&slot==1)||((value==18||value==19)&&slot==2);
  assert(slideUsesThreeCards(layout,slot)==expected);
 }
 auto five=slideCarouselLayout(0,0,480,700,10,false);
 auto three=slideCarouselLayout(0,0,480,700,10,false,true);
 if(eego) {
  assert(three.count==5&&three.cards[4].width==five.cards[4].width);
  for(int height:{230,276,552})for(bool full:{false,true}) {
   auto wide=slideCarouselLayout(0,0,768,height,10,full,true);
   assert(wide.count==5);
   for(int i=0;i<wide.count;++i){const auto& c=wide.cards[i];
    assert(c.x<768&&c.x+c.width>0); // Every cover has a visible portion.
   }
  }
  auto wide=slideCarouselLayout(0,0,768,552,10,true,true);
  assert(wide.cards[0].x<0&&wide.cards[1].x+wide.cards[1].width>768);
  assert(SlideCarousel::hitTest(wide,1,276,0)==-2);
  assert(SlideCarousel::hitTest(wide,766,276,0)==2);
  assert(SlideCarousel::hitTest(wide,-1,276,0)==100&&SlideCarousel::hitTest(wide,768,276,0)==100);
 } else assert(three.count==3&&three.cards[2].width>five.cards[4].width);
 for(int width:{48,200,480,684,960})for(int height:{90,340,700,1216})for(bool full:{false,true}){
  auto front=slideCarouselLayout(13,27,width,height,10,full,false,true);
  assert(front.count==3);
  const auto& left=front.cards[0];const auto& right=front.cards[1];const auto& center=front.cards[2];
  const int inset=std::min(full?10:20,(height-4)/2);
  const int desired=height-inset*2;
  assert(center.width<=width&&center.height==std::min(desired,center.width*3/2));
  assert(center.width==std::min(width,std::max(4,(desired*2+1)/3)));
  assert(left.height==center.height&&right.height==center.height);
  assert(center.x-(left.x+left.width)==20&&right.x-(center.x+center.width)==20);
  assert(left.x+left.width<center.x&&center.x+center.width<right.x);
 }
 auto overflowing=slideCarouselLayout(0,0,684,550,10,true,false,true);
 assert(overflowing.cards[0].x<0&&overflowing.cards[1].x+overflowing.cards[1].width>684);
 for(int value=0;value<=4;++value)
  assert(HomeTheme::isSlideCarouselStyle(static_cast<HomeTheme::CarouselStyle>(value))==(value>=3));
 GfxRenderer renderer(480,800);auto layout=slideCarouselLayout(0,0,480,340,5,false);
 failAllocation=true;int draws=0;
 SlideCarousel::render(renderer,layout,HomeTheme::CarouselShadowStyle::Gray,
  [&](int offset,int,int,int,int){assert(offset==0);++draws;});
 assert(draws==1&&!renderer.isImageRendering());
 printf("%u Slide cases: perspective, unique sparse books, rounding settings, layering/taps, background preservation, dark mode and allocation failure passed\n",cases);
}
''')
    for eego in (0, 1):
        executable = p / f"slide-{eego}"
        subprocess.run(["c++", "-std=c++17", "-O2", "-Wall", "-Wextra", "-Werror",
                        f"-DFREEINK_DEVICE_EEGO_A4={eego}",
                        "-fsanitize=address,undefined", "-I" + str(p), "-I" + str(widget),
                        "-I" + str(root / "src"), str(widget / "SlideCarousel.cpp"),
                        str(p / "main.cpp"), "-o", str(executable)], check=True)
        subprocess.run([str(executable)], check=True)
