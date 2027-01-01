#!/usr/bin/env python3
"""Compile the production perspective compositor under ASan/UBSan."""
from pathlib import Path
import argparse
import subprocess
import tempfile

parser = argparse.ArgumentParser()
parser.add_argument('--panorama-only', action='store_true', help='Focus the raster matrix on Panorama')
parser.add_argument('--responsive-only', action='store_true', help='Focus on responsive Panorama and Stack')
parser.add_argument('--front-only', action='store_true', help='Focus on adaptive Slide Front and its three/four-cover rows')
parser.add_argument('--three-only', action='store_true', help='Focus on half-height Panorama with three visible covers')
parser.add_argument('--stack-only', action='store_true', help='Focus on Stack spread and clipping')
args = parser.parse_args()
root = Path(__file__).resolve().parents[2]
widget = root / "src/activity/page/components/widget"
with tempfile.TemporaryDirectory(prefix="inx-slide-") as directory:
    p = Path(directory)
    (p / "state").mkdir()
    (p / "state/SystemSetting.h").write_text(
        "#pragma once\nstruct Settings {int bitmapRoundedCorners=0;}; inline Settings SETTINGS;\n")
    (p / "esp_heap_caps.h").write_text("""#pragma once
#include <cstdlib>
inline unsigned long millis(){return 0;}
struct TestSerial {template<class... Args>void printf(const char*,Args...){} };
inline TestSerial testSerial;
#define INX_SERIAL testSerial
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
 for(int width:{48,200,480,800})for(int height:{28,90,340})for(int books:{0,1,2,3,4,5,6,10})
 for(bool full:{false,true})for(int rounding:{0,1,2})for(bool dark:{false,true})for(bool three:{false,true})
#if FRONT_ONLY
 for(int style:{1,6,7}){
#elif THREE_ONLY
 for(int style:{5}){
#elif STACK_ONLY
 for(int style:{2}){
#elif PANORAMA_ONLY
 for(int style:{3,4,5}){
#elif RESPONSIVE_ONLY
 for(int style:{2,3,4,5}){
#else
 for(int style:{0,1,2,3,4,5}){
#endif
  if(style>=2&&three)continue; // Adaptive styles deliberately ignore the row-count hint.
  const bool front=style==1||style==6||style==7,stack=style==2,panorama=style>=3&&!front;
  GfxRenderer renderer(width+26,height+54);renderer.dark=dark;SETTINGS.bitmapRoundedCorners=rounding;
  for(size_t i=0;i<renderer.pixels.size();++i)renderer.pixels[i]=(i%7)==0;
  const auto original=renderer.pixels;
  auto layout=projectedCarouselLayout(13,27,width,height,books,full,(style==4||style==6)?4:(style==5||style==7)?3:front?0:three?3:5,
      panorama?HomeTheme::CarouselStyle::Panorama:stack?HomeTheme::CarouselStyle::Stack:front?HomeTheme::CarouselStyle::SlideFront:HomeTheme::CarouselStyle::Slide);
  std::set<int> offsets;
  for(int i=0;i<layout.count;++i){
   const auto& c=layout.cards[i];assert(offsets.insert(c.offset).second);
   if((!front&&!eego&&!panorama)||c.offset==0)assert(c.x>=13&&c.x+c.width<=13+width);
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
  if(panorama||front||stack)assert(layout.count>=int(books>0)&&layout.count<=std::min(stack?6:10,books));
  else assert(layout.count==(books==0?0:books==1?1:books==2?2:books<5||(three&&!eego)||front?3:5));
  if((panorama||front)&&books){
   const auto& center=layout.cards[layout.count-1];
   for(int i=0;i<layout.count-1;++i)assert(layout.cards[i].height>=center.height);
   std::vector<SlideCarouselCard> ordered(layout.cards.begin(),layout.cards.begin()+layout.count);
   std::sort(ordered.begin(),ordered.end(),[](auto a,auto b){return a.x<b.x;});
   if(((style==4||style==6)&&books>=4&&width>=72)||(front&&layout.count==4)){
    assert(layout.count==4);
    assert((ordered[0].tilt>0)==!front&&(ordered[3].tilt<0)==!front);
    assert(ordered[1].tilt==0&&ordered[2].tilt==0);
    assert(ordered[1].width==ordered[2].width&&ordered[1].sourceWidth==ordered[2].sourceWidth);
   }
   for(int i=1;i<layout.count;++i){
    assert(ordered[i].x-ordered[i-1].x-ordered[i-1].width==20);
    assert(SlideCarousel::hitTest(layout,ordered[i].x-10,center.y+center.height/2,rounding)==100);
   }
   if(center.height>=6)assert(std::abs(center.height*2-center.width*3)<=2);
  }
  if(stack&&books){
   const auto& top=layout.cards[layout.count-1];
   assert(top.offset==0&&top.tilt==0);
   const int inset=std::min(UiLayout::PAGE_INSET,(width-4)/2);
   if(layout.count>1){
    assert(layout.cards[0].x==13+inset);
    assert(top.x+top.width==13+width-inset);
    const int spread=width-2*inset-top.width;
    for(int i=0;i<layout.count-1;++i)
     assert(layout.cards[i].x==13+inset+spread*i/(layout.count-1));
   }
   for(int i=0;i<layout.count-1;++i){const auto& c=layout.cards[i];
    assert(c.offset==i-layout.count+1&&c.x<layout.cards[i+1].x);
    assert(c.height<=top.height&&c.y>=top.y&&c.tilt>0);
    const int visibleEnd=std::min(c.x+c.width,layout.cards[i+1].x);
    assert(SlideCarousel::hitTest(layout,(c.x+visibleEnd)/2,c.y+c.height/2,rounding)==c.offset);
   }
  }
  if(front&&books>=3&&layout.count==3){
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
     expected=(edge||texture(c.offset,sx,sy,c.sourceWidth,c.height))^dark;hit=c.offset;

    }}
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
  auto front=slideFrontCarouselLayout(13,27,width,height,10,full,3);
  if(width<52){assert(front.count>=1);continue;} // Three 4px covers plus 20px gaps cannot fit.
  assert(front.count==3);
  const auto& left=front.cards[0];const auto& right=front.cards[1];const auto& center=front.cards[2];
  const int inset=std::min(full?10:20,(height-4)/2);
  const int desired=height-inset*2;
  assert(center.width<=width&&center.height==std::min(desired,center.width*3/2));
  assert(center.width<=width&&center.height<=desired&&std::abs(center.height*2-center.width*3)<=2);
  assert(left.height==center.height&&right.height==center.height);
  assert(center.x-(left.x+left.width)==20&&right.x-(center.x+center.width)==20);
  assert(left.x+left.width<center.x&&center.x+center.width<right.x);
 }
 auto overflowing=slideFrontCarouselLayout(0,0,684,550,10,true,3);
 assert(overflowing.cards[0].x<0&&overflowing.cards[1].x+overflowing.cards[1].width>684);
 for(int value=0;value<=7;++value){
  assert(HomeTheme::isSlideCarouselStyle(static_cast<HomeTheme::CarouselStyle>(value))==(value>=3&&value<=4));
  assert(HomeTheme::isProjectedCarouselStyle(static_cast<HomeTheme::CarouselStyle>(value))==(value>=3&&value<=6));
 }
 const unsigned fourRows[31]={0,0,0,0,7,6,5,3,0,0,0,0,0,0,2,4,1,4,1,2,0,0,0,0,0,3,5,9,6,10,12};
 const unsigned fortyRows[31]={0,0,0,0,0,1,2,4,0,0,0,3,5,6,0,0,0,0,0,0,0,1,2,4,8,0,0,0,0,0,0};
 for(int value=0;value<=30;++value)for(int slot=0;slot<4;++slot){
  auto layout=static_cast<HomeTheme::Layout>(value);
  const int expected=slideUsesThreeCards(layout,slot)?3:(fourRows[value]&(1u<<slot))?4:0;
  assert(projectedCarouselCardCount(layout,slot,HomeTheme::CarouselStyle::Stack)==0);
  assert(projectedCarouselCardCount(layout,slot,HomeTheme::CarouselStyle::Panorama)==
         ((eego&&(fortyRows[value]&(1u<<slot)))?4:expected));
  assert(projectedCarouselCardCount(layout,slot,HomeTheme::CarouselStyle::Slide)==(slideUsesThreeCards(layout,slot)?3:5));
  assert(projectedCarouselCardCount(layout,slot,HomeTheme::CarouselStyle::SlideFront)==
         ((eego&&(fortyRows[value]&(1u<<slot)))?4:expected));
  if(eego&&(fortyRows[value]&(1u<<slot))){
   const int hint=projectedCarouselCardCount(layout,slot,HomeTheme::CarouselStyle::SlideFront);
   auto row=projectedCarouselLayout(0,0,552,260,5,true,hint,HomeTheme::CarouselStyle::SlideFront);
   assert(row.count==4&&row.cards[2].tilt==0&&row.cards[3].tilt==0);
   GfxRenderer renderer(552,260);std::set<int> drawn;
   SlideCarousel::render(renderer,row,HomeTheme::CarouselShadowStyle::None,
    [&](int offset,int x,int y,int w,int h){drawn.insert(offset);renderer.drawPixel(x+w/2,y+h/2,true);});
   assert(drawn==std::set<int>({-2,-1,0,1}));
  }
 }
 // Width, not theme percentage or count hints, controls these layouts.
 const int widths[]={200,400,600,800,1000};
 const int panoramaCounts[]={1,3,4,5,6};
 for(int i=0;i<5;++i){
  auto p=panoramaCarouselLayout(13,27,widths[i],300,10,true);
  assert(p.count==panoramaCounts[i]);
  if(p.count==4){
   std::vector<SlideCarouselCard> row(p.cards.begin(),p.cards.begin()+p.count);
   std::sort(row.begin(),row.end(),[](auto a,auto b){return a.x<b.x;});
   assert(row[1].tilt==0&&row[2].tilt==0&&row[1].width==row[2].width);
   assert(row[0].tilt>0&&row[3].tilt<0);
  }
  auto front=slideFrontCarouselLayout(13,27,widths[i],300,10,true);
  assert(front.count==panoramaCounts[i]);
  if(front.count==4){
   std::vector<SlideCarouselCard> row(front.cards.begin(),front.cards.begin()+front.count);
   std::sort(row.begin(),row.end(),[](auto a,auto b){return a.x<b.x;});
   assert(row[1].tilt==0&&row[2].tilt==0&&row[1].width==row[2].width);
   assert(row[0].tilt<0&&row[3].tilt>0);
  }
  auto fixed=panoramaCarouselLayout(13,27,widths[i],300,10,true,4);
  assert(fixed.count==4);
 }
 // Regress the real 50% portrait sizes that previously selected only one or two cards.
 for(auto dimensions:{std::pair<int,int>{684,550},{480,340},{800,600},{960,620},{1216,340}})
 for(bool full:{false,true})for(int books:{1,2,3,5,10}){
  const int width=dimensions.first,height=dimensions.second;
  auto p=panoramaCarouselLayout(13,27,width,height,books,full,3);
  assert(p.count==std::min(3,books));
  const auto& center=p.cards[p.count-1];
  assert(center.offset==0&&center.tilt==0&&center.x==13+(width-center.width)/2);
  assert(center.y>=27+(full?10:20)&&center.y+center.height<=27+height-(full?10:20));
  std::vector<SlideCarouselCard> ordered(p.cards.begin(),p.cards.begin()+p.count);
  std::sort(ordered.begin(),ordered.end(),[](auto a,auto b){return a.x<b.x;});
  for(int i=0;i<p.count;++i){
   const auto& c=ordered[i];
   assert(c.x<13+width&&c.x+c.width>13);
   if(i)assert(c.x-ordered[i-1].x-ordered[i-1].width==20);
   const int l=std::max(13,c.x),r=std::min(13+width,c.x+c.width);
   if(c.offset)assert(r-l>=std::min(UiLayout::PAGE_INSET,width/6));
   assert(SlideCarousel::hitTest(p,(l+r)/2,c.y+c.height/2,1)==c.offset);
  }
 }
 assert(stackCarouselLayout(0,0,200,300,10,true).count==1);
 assert(stackCarouselLayout(0,0,300,300,10,true).count==1+(300-2*UiLayout::PAGE_INSET-186)/20);
 assert(stackCarouselLayout(0,0,400,300,10,true).count==std::min(6,1+(400-2*UiLayout::PAGE_INSET-186)/20));
 assert(stackCarouselLayout(0,0,1000,180,100,true).count==6);
 for(int width:{200,300,480,552,684,768,1000})for(int height:{180,300,550})for(bool full:{false,true}){
  for(bool stack:{false,true}){
   auto p=stack?stackCarouselLayout(0,0,width,height,10,full):panoramaCarouselLayout(0,0,width,height,10,full);
   const auto& center=p.cards[p.count-1];const int inset=full?10:20;
   assert(center.y>=inset&&center.y+center.height<=height-inset);
   assert(std::abs(center.height*2-center.width*3)<=2);
   for(int i=0;i<p.count;++i){const auto& c=p.cards[i];
    assert(c.y>=inset&&c.y+c.height<=height-inset);
    assert(c.x<width&&c.x+c.width>0);
    int l=std::max(0,c.x),r=std::min(width,c.x+c.width);
    for(int j=i+1;j<p.count;++j){const auto& n=p.cards[j];
     if(n.x>=c.x)r=std::min(r,n.x);else l=std::max(l,n.x+n.width);
    }
    assert(l<r);
    assert(SlideCarousel::hitTest(p,(l+r)/2,c.y+c.height/2,1)==c.offset);
   }
  }
 }
 GfxRenderer renderer(480,800);auto layout=slideCarouselLayout(0,0,480,340,5,false);
 failAllocation=true;int draws=0;
 SlideCarousel::render(renderer,layout,HomeTheme::CarouselShadowStyle::Gray,
  [&](int offset,int,int,int,int){assert(offset==0);++draws;});
 assert(draws==1&&!renderer.isImageRendering());
 printf("%u Slide cases: perspective, unique sparse books, rounding settings, layering/taps, background preservation, dark mode and allocation failure passed\n",cases);
}
''')
    for device in ('default', 'metalio', 'eego'):
        executable = p / f"slide-{device}"
        subprocess.run(["c++", "-std=c++17", "-O2", "-Wall", "-Wextra", "-Werror",
                        f"-DFREEINK_DEVICE_EEGO_A4={int(device=='eego')}",
                        f"-DFREEINK_DEVICE_METALIO_EINK4_PLUS={int(device=='metalio')}",
                        f"-DPANORAMA_ONLY={int(args.panorama_only)}",
                        f"-DRESPONSIVE_ONLY={int(args.responsive_only)}",
                        f"-DSTACK_ONLY={int(args.stack_only)}",
                        f"-DTHREE_ONLY={int(args.three_only)}",
                        f"-DFRONT_ONLY={int(args.front_only)}",
                        "-fsanitize=address,undefined", "-I" + str(p), "-I" + str(widget),
                        "-I" + str(root / "src"), str(widget / "SlideCarousel.cpp"),
                        str(p / "main.cpp"), "-o", str(executable)], check=True)
        subprocess.run([str(executable)], check=True)
