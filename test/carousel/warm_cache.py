#!/usr/bin/env python3
"""Exercise production RAM-cache aliases and Home's decode warmup decision."""
from pathlib import Path
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[2]
cache = (ROOT / 'lib/GfxRenderer/ImageDisplayCache.cpp').read_text()
renderer = (ROOT / 'lib/GfxRenderer/GfxRenderer.h').read_text()
home = (ROOT / 'src/activity/page/Home.cpp').read_text()


def fragment(source, signature):
    start = source.index(signature)
    end = source.index('{', start) + 1
    depth = 1
    while depth:
        depth += (source[end] == '{') - (source[end] == '}')
        end += 1
    return source[start:end] + '\n'


code = r'''
#include <algorithm>
#include <array>
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <string>
#include <vector>
struct Logger{template<class... A>void printf(const char*,A...){};}INX_SERIAL;
unsigned millis(){return 0;}unsigned micros(){return 0;}
struct BitmapRender{enum class RoundedOutside{None,PaperOutside};};
enum class ImageDisplayCacheNamespace{Default,Library,Widgets};
struct ImageDisplayCacheOptions{
 BitmapRender::RoundedOutside roundedOutside=BitmapRender::RoundedOutside::None;
 ImageDisplayCacheNamespace cacheNamespace=ImageDisplayCacheNamespace::Widgets;
 int cacheVariant=0;
};
struct GfxRenderer{
 bool deferImageDecode=false;uint32_t deferredImageDecodeCount_=0;
 std::vector<uint8_t> drawn;unsigned masks=0;
 void drawPackedRow1bpp(int,int,int width,const uint8_t* row){drawn.insert(drawn.end(),row,row+(width+7)/8);}
 struct Mask{GfxRenderer* renderer;void maskRoundedOutside(int,int,int,int,BitmapRender::RoundedOutside){++renderer->masks;}}bitmap{this};
'''
for signature in ('void setDeferImageDecode(', 'bool shouldDeferImageDecode()',
                  'void noteDeferredImageDecode()', 'uint32_t deferredImageDecodeCount()'):
    code += fragment(renderer, signature)
code += '};\n'
for signature in ('struct CacheHeader {', 'struct VisibleRect {', 'struct RamCacheEntry {',
                  'struct SourceSizeCacheEntry {'):
    code += fragment(cache, signature) + ';\n'
code += r'''
using SemaphoreHandle_t=void*;
constexpr size_t kRamCacheSlots=2,kRamCacheByteBudget=8,kSourceSizeCacheSlots=2;
constexpr bool kPreferRamDisplayCache=true;
'''+fragment(cache, 'struct CacheState {')+r''';
CacheState state;CacheState* cacheState(){return &state;}
bool lockRamCache(){return true;}void unlockRamCache(){}
bool failAllocation=false;
uint8_t* allocateCacheRows(size_t bytes){return failAllocation?nullptr:static_cast<uint8_t*>(malloc(bytes));}
void freeCacheRows(uint8_t* rows){free(rows);}
'''
for signature in ('bool matchesRamCachePath(', 'bool packedRowsAllInk(', 'void clearRamEntry(',
                  'void rememberRamCacheLookup(', 'bool drawRamCache(', 'bool hasRamCache(',
                  'void putRamCache(', 'bool copyRamCacheRows('):
    code += fragment(cache, signature)
code += r'''
unsigned sdProbes=0,legacyLookups=0;
std::map<std::string,std::vector<uint8_t>> disk;
bool visibleBounds(GfxRenderer&,int x,int y,int w,int h,VisibleRect& v){v={x,y,w,h,0,0};return w>0&&h>0;}
CacheHeader header(int w=8,int h=2){return {0,0,sizeof(CacheHeader),uint16_t(w),uint16_t(h),uint16_t((w+7)/8),0};}
bool loadSdCacheIntoRam(const std::string& path,const VisibleRect& v,const ImageDisplayCacheOptions&){
 ++sdProbes;auto f=disk.find(path);if(f==disk.end())return false;
 putRamCache(path,header(v.width,v.height),f->second.data());return hasRamCache(path);
}
bool renderSdCacheDirect(GfxRenderer&,const std::string&,const VisibleRect&){++sdProbes;return false;}
struct SdIoMutex{struct Lock{Lock(){}~Lock(){}};};
struct AsyncCacheJob{uint8_t* rows;};void* gAsyncCacheQueue=nullptr;unsigned gCacheGeneration=0;
constexpr int pdTRUE=1;int xQueueReceive(void*,AsyncCacheJob**,int){return 0;}
struct ImageDisplayCache{
 static std::string pathFor(GfxRenderer&,const std::string& p,int,int,int w,int h,const ImageDisplayCacheOptions& o){
  return p+"/new-"+std::to_string(w)+"x"+std::to_string(h)+"-"+std::to_string(o.cacheVariant);
 }
 static std::string legacyPathFor(GfxRenderer&,const std::string& p,int,int,int,int,const ImageDisplayCacheOptions&){++legacyLookups;return p+"/legacy";}
 static bool renderIfAvailable(GfxRenderer&,const std::string&,int,int,int,int,const ImageDisplayCacheOptions&);
 static bool preloadIfAvailable(GfxRenderer&,const std::string&,int,int,int,int,const ImageDisplayCacheOptions&);
 static void invalidate();
};
'''
for signature in ('bool ImageDisplayCache::renderIfAvailable(', 'bool ImageDisplayCache::preloadIfAvailable(',
                  'void ImageDisplayCache::invalidate()'):
    code += fragment(cache, signature)
code += r'''
struct HomeTheme{static int active(){return 0;}};
struct Widgets{
 GfxRenderer& renderer;bool missing=false;unsigned passes=0;
 void render(int,int,int,int,int,int){++passes;if(missing&&renderer.shouldDeferImageDecode())renderer.noteDeferredImageDecode();}
};
struct Home{
 GfxRenderer& renderer;Widgets widgetLayout;
 bool deferThumbnailDecode_=true,thumbnailWarmupPending_=false;
 int carouselIndex=0,favoriteIndex=0,widgetPageIndex=0,recentGridPageIndex=0,flowIndex=0,popupBook=-1;
 bool favoritePopupOpen=false,statisticsPopupOpen=false,heatmapPopupOpen=false;
 explicit Home(GfxRenderer& r):renderer(r),widgetLayout{r}{}
 void popup(){}void content();
};
'''+fragment(home, 'void Home::content()')+r'''
int main(){
 GfxRenderer renderer;ImageDisplayCacheOptions options;
 options.roundedOutside=BitmapRender::RoundedOutside::PaperOutside;
 const uint8_t original[]={0xAA,0x55},replacement[]={0x11,0x22};
 putRamCache("book/legacy",header(),original);
 assert(ImageDisplayCache::renderIfAvailable(renderer,"book",0,0,8,2,options));
 unsigned probes=sdProbes,lookups=legacyLookups;
 for(int i=0;i<1000;++i){
  renderer.drawn.clear();
  assert(ImageDisplayCache::renderIfAvailable(renderer,"book",0,0,8,2,options));
  assert(renderer.drawn==std::vector<uint8_t>({0xAA,0x55}));
  assert(ImageDisplayCache::preloadIfAvailable(renderer,"book",0,0,8,2,options));
 }
 assert(sdProbes==probes && legacyLookups==lookups && renderer.masks==1001);
 assert(state.ramCacheBytes==2 && !hasRamCache("")); // Alias shares the existing pixels.
 const std::string key=ImageDisplayCache::pathFor(renderer,"book",0,0,8,2,options);
 uint8_t* copy=nullptr;assert(copyRamCacheRows(key,{0,0,8,2,0,0},&copy));
 assert(memcmp(copy,original,2)==0);freeCacheRows(copy);
 assert(!drawRamCache(renderer,key,{0,0,16,2,0,0})); // Geometry remains validated.
 putRamCache(key,header(),replacement); // A freshly produced entry supersedes its legacy alias.
 assert(state.ramCacheBytes==2 && !hasRamCache("book/legacy"));
 renderer.drawn.clear();assert(drawRamCache(renderer,key,{0,0,8,2,0,0}));
 assert(renderer.drawn==std::vector<uint8_t>({0x11,0x22}));
 ImageDisplayCache::invalidate();assert(state.ramCacheBytes==0 && !hasRamCache(key));
 disk["book/legacy"]={0xAA,0x55};
 assert(ImageDisplayCache::preloadIfAvailable(renderer,"book",0,0,8,2,options));
 probes=sdProbes;lookups=legacyLookups;
 assert(ImageDisplayCache::renderIfAvailable(renderer,"book",0,0,8,2,options));
 assert(sdProbes==probes && legacyLookups==lookups);
 putRamCache("second",header(),original);putRamCache("third",header(),original);
 assert(!hasRamCache(key)); // Eviction removes aliases with their owning rows.
 assert(ImageDisplayCache::renderIfAvailable(renderer,"book",0,0,8,2,options));
 assert(sdProbes>probes);ImageDisplayCache::invalidate();
 failAllocation=true;putRamCache("book/legacy",header(),original);
 rememberRamCacheLookup("book/legacy",key);assert(!hasRamCache(key));failAllocation=false;
 Home warm(renderer);warm.content();
 assert(!warm.thumbnailWarmupPending_ && !warm.deferThumbnailDecode_ && warm.widgetLayout.passes==1);
 Home cold(renderer);cold.widgetLayout.missing=true;cold.content();
 assert(cold.thumbnailWarmupPending_ && !cold.deferThumbnailDecode_);
 const uint32_t misses=renderer.deferredImageDecodeCount();cold.content();
 assert(renderer.deferredImageDecodeCount()==misses && !renderer.shouldDeferImageDecode());
 puts("1000 warm cover redraws/preloads: zero SD or legacy lookups, identical pixels/masks; bounded aliases share rows and expire on replacement/eviction/invalidation; Home skips warm decode pass and retains cold warmup");
}
'''
with tempfile.TemporaryDirectory(prefix='carousel-warm-cache-') as directory:
    path = Path(directory)
    (path / 'check.cpp').write_text(code)
    subprocess.run(['c++', '-std=c++17', '-Wall', '-Wextra', '-Werror', '-fsanitize=address,undefined',
                    str(path / 'check.cpp'), '-o', str(path / 'check')], check=True)
    subprocess.run([str(path / 'check')], check=True)
