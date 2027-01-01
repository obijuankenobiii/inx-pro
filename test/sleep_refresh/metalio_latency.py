#!/usr/bin/env python3
"""Sleep exit propagation and native-cache preflight use production methods."""
from pathlib import Path
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[2]


def function(path, signature):
    source = (ROOT / path).read_text()
    begin = source.index(signature)
    end = source.index('{', begin) + 1
    depth = 1
    while depth:
        depth += (source[end] == '{') - (source[end] == '}')
        end += 1
    return source[begin:end] + '\n'


epub = (ROOT / 'src/activity/reader/Epub/EpubActivity.cpp').read_text()
begin = epub.index('  const bool clearImagePageOnExit =')
condition = epub[begin:epub.index(';', begin) + 1]
exit_code = r'''
#include <cassert>
#include <cstdio>
class GfxRenderer {
 public:
    int clears=0, scans=0;
    void clearScreen(int) { ++clears; }
    void displayBuffer(int) { ++scans; }
};
class MappedInputManager {};
#include "activity/ActivityWithSubactivity.h"
namespace HalDisplay { enum { FULL_REFRESH, HALF_REFRESH }; }
namespace ScreenComponents { void resetPageHeaderBackButton() {} }
''' + ''.join(function('src/activity/ActivityWithSubactivity.cpp', sig) for sig in (
    'void ActivityWithSubactivity::exitActivity()',
    'void ActivityWithSubactivity::loop()',
    'void ActivityWithSubactivity::onExit()')) + r'''
int saves=0;
struct EpubActivity : ActivityWithSubactivity {
    bool exitingForSleep_=false,lastPageHadImages=true,lastPageHadHighQualityImage=true;
    using ActivityWithSubactivity::ActivityWithSubactivity;
''' + function('src/activity/reader/Epub/EpubActivity.h', 'void prepareForSleep() override') + r'''
    void onExit() override {
        ++saves;
''' + condition + function('src/activity/reader/Epub/EpubActivity.cpp', 'if (clearImagePageOnExit)') + r'''
    }
};
struct Reader : ActivityWithSubactivity {
    using ActivityWithSubactivity::ActivityWithSubactivity;
    void adopt(Activity* child) { subActivity.reset(child); }
};
int main() {
    GfxRenderer renderer; MappedInputManager input;
    for (bool sleep : {false,true}) for (bool images : {false,true}) for (bool hq : {false,true}) {
        renderer.clears=renderer.scans=0; const int saved=saves;
        Reader parent("Reader",renderer,input);
        auto* child=new EpubActivity("Epub",renderer,input);
        child->lastPageHadImages=images; child->lastPageHadHighQualityImage=hq;
        parent.adopt(child);
        if(sleep) parent.prepareForSleep();
        assert(child->exitingForSleep_==sleep);
        parent.onExit();
        const int scans=images && hq && !(FREEINK_DEVICE_METALIO_EINK4_PLUS && sleep);
        assert(renderer.scans==scans && renderer.clears==scans && saves==saved+1);
    }
    puts("Reader exit: sleep reaches EPUB through parent; Metalio skips only sleep cleanup; normal exits, other boards and exit saves preserved");
}
'''

cache_code = r'''
#include <cassert>
#include <cstdio>
#include <cstdint>
#include <string>
#include <set>
enum class ImageRenderMode { OneBit,TwoBit };
enum class ImageDisplayCacheNamespace { Default,Library,Widgets };
struct ImageDisplayCacheOptions {
    bool cropToFill=false,quality=false; ImageRenderMode mode=ImageRenderMode::OneBit;
    uint8_t renderPlane=0;
    int roundedOutside=0,cacheVariant=0,cropAnchor=128,cropAnchorY=128;
    ImageDisplayCacheNamespace cacheNamespace=ImageDisplayCacheNamespace::Default;
};
struct VisibleRect { int sourceOffsetX=0,sourceOffsetY=0,width,height; };
struct GfxRenderer { bool native=true; bool supportsGray16Image() const { return native; } };
bool visibleBounds(GfxRenderer&,int,int,int w,int h,VisibleRect& v) {v.width=w;v.height=h;return w>0 && h>0;}
const char* kCacheDir="/.system/cache";
constexpr uint8_t kWidgetCacheContentVersion=4;
namespace SdIoMutex { struct Lock {}; }
struct Files { std::set<std::string> files; int probes=0; bool exists(const char* p) {++probes;return files.count(p);} } SdMan;
uint32_t sourceSize(const std::string&) { return 1112009; }
''' + ''.join(function('lib/GfxRenderer/ImageDisplayCache.cpp', sig) for sig in (
    'uint32_t fnv1aAdd(uint32_t hash, const uint8_t byte)',
    'uint32_t fnv1aAddUint32(uint32_t hash, const uint32_t value)', 'uint32_t cacheHashFor(',
    'std::string gray16CachePath(')) + r'''
struct ImageDisplayCache {
    static bool hasGray16(GfxRenderer&,const std::string&,int,int,int,int,const ImageDisplayCacheOptions&);
    static bool combined;
    static bool hasCombinedTwoBit(GfxRenderer&,const std::string&,int,int,int,int,const ImageDisplayCacheOptions&) {return combined;}
};
bool ImageDisplayCache::combined=false;
''' + function('lib/GfxRenderer/ImageDisplayCache.cpp', 'bool ImageDisplayCache::hasGray16(') + r'''
uint8_t cacheCropAnchor(float n) { return uint8_t(n*256); }
struct ImageRender {
    enum class Format {Bitmap,Jpeg,Png,Gif};
    struct Options {
        bool useDisplayCache=true,fastQuality=false,cropToFill=true;
        int roundedOutside=2,cacheVariant=3;float cropAnchorX=.5f,cropAnchorY=.5f;
        ImageDisplayCacheNamespace cacheNamespace=ImageDisplayCacheNamespace::Default;
    };
    GfxRenderer& renderer_; std::string path_="cover.jpg"; Format format_=Format::Jpeg;
    bool hasCachedGrayscale(int,int,int,int,const Options&,bool) const;
};
''' + function('lib/GfxRenderer/ImageRender.cpp', 'bool ImageRender::hasCachedGrayscale(') + r'''
int main() {
    GfxRenderer renderer; ImageRender image{renderer}; ImageRender::Options options;
    ImageDisplayCacheOptions key;
    key.cropToFill=options.cropToFill;key.roundedOutside=options.roundedOutside;
    key.cacheVariant=options.cacheVariant;key.cacheNamespace=options.cacheNamespace;key.quality=true;
    const auto native=gray16CachePath(renderer,image.path_,0,0,684,1216,key);
    assert(native.find(".irdc4")!=std::string::npos);SdMan.files.insert(native);
    for(auto format:{ImageRender::Format::Jpeg,ImageRender::Format::Png,ImageRender::Format::Gif}) {
        image.format_=format;
        assert(image.hasCachedGrayscale(0,0,684,1216,options,true)==bool(FREEINK_DEVICE_METALIO_EINK4_PLUS));
    }
    image.format_=ImageRender::Format::Jpeg;
    assert(!image.hasCachedGrayscale(0,0,1216,684,options,true));
    assert(!image.hasCachedGrayscale(0,0,684,1216,options,false));
    options.fastQuality=true;assert(!image.hasCachedGrayscale(0,0,684,1216,options,true));
    options.fastQuality=false;options.useDisplayCache=false;int probes=SdMan.probes;
    assert(!image.hasCachedGrayscale(0,0,684,1216,options,true) && probes==SdMan.probes);
    options.useDisplayCache=true;renderer.native=false;
    assert(!image.hasCachedGrayscale(0,0,684,1216,options,true));
    ImageDisplayCache::combined=true;
    assert(image.hasCachedGrayscale(0,0,684,1216,options,true));
    puts("Cache preflight: native-only .irdc4 hit for JPEG/PNG/GIF, actual native hash, no render/decode, geometry/quality/disable guards and two-bit fallback preserved");
}
'''
with tempfile.TemporaryDirectory(prefix='metalio-sleep-latency-') as directory:
    tmp = Path(directory)
    (tmp / 'HardwareSerial.h').write_text('#pragma once\n')
    for name, code in [('exit', exit_code), ('cache', cache_code)]:
        cpp = tmp / (name + '.cpp')
        cpp.write_text(code)
        for metalio in [0, 1]:
            exe = tmp / (name + str(metalio))
            subprocess.run(['c++', '-std=c++17', '-Wall', '-Wextra', '-Werror',
                '-Wno-missing-field-initializers', '-Wno-unused-variable',
                '-fsanitize=address,undefined', '-DFREEINK_DEVICE_X4PRO=0',
                '-DFREEINK_DEVICE_MURPHY_M4=0', '-DFREEINK_DEVICE_PICCO=0',
                f'-DFREEINK_DEVICE_METALIO_EINK4_PLUS={metalio}',
                '-I'+str(tmp), '-I'+str(ROOT/'src'), str(cpp), '-o', str(exe)], check=True)
            subprocess.run([str(exe)], check=True)
