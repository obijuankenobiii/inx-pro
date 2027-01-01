#!/usr/bin/env python3
"""Actual cover migration and actual ImageRender ownership under ASan/UBSan."""
from pathlib import Path
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[2]
def function(source, signature):
    start = source.index(signature)
    end = source.index('{', start) + 1
    depth = 1
    while depth:
        depth += (source[end] == '{') - (source[end] == '}')
        end += 1
    return source[start:end] + '\n'

with tempfile.TemporaryDirectory(prefix='cover-cache-') as directory:
    root = Path(directory)
    lib = root / 'lib/GfxRenderer'
    lib.mkdir(parents=True)
    (root / 'src/util').mkdir(parents=True)
    (root / 'src/util/SdIoMutex.h').write_text((ROOT / 'src/util/SdIoMutex.h').read_text())
    for name in ['ProgressiveCoverCache.cpp', 'ProgressiveCoverCache.h', 'ImageRender.h']:
        (lib / name).write_text((ROOT / 'lib/GfxRenderer' / name).read_text())
    (lib / 'Bitmap.h').write_text('#pragma once\n')
    (lib / 'BitmapRender.h').write_text('#pragma once\nstruct BitmapRender{enum class RoundedOutside{None};};\n')
    (lib / 'ImageDisplayCache.h').write_text('#pragma once\nenum class ImageDisplayCacheNamespace{Default};\n')
    (lib / 'ImageRenderMode.h').write_text('#pragma once\nenum class ImageRenderMode{OneBit};\n')
    (lib / 'GfxRenderer.h').write_text('#pragma once\nstruct GfxRenderer{struct DisplayRegion{};};\n')
    (lib / 'Arduino.h').write_text('''#pragma once
#include <cstdint>
inline uint32_t millis(){return 1;}
struct Serial{template<class... A>void printf(const char*,A...){};};inline Serial serial;
#define INX_SERIAL serial
''')
    (lib / 'SDCardManager.h').write_text('''#pragma once
#include <string>
#include <map>
inline std::map<std::string,std::string> files;
inline bool failWrite=false,failSync=false,failPublish=false,failEncode=false,failOutput=false;
inline int reads=0,probes=0,decodes=0,stats=0;
struct Print{virtual ~Print()=default;virtual size_t write(uint8_t)=0;};
struct FsFile:Print{std::string path;bool sync(){return !failSync;}size_t size()const{return files.at(path).size();}void close(){}
 size_t write(uint8_t byte)override{if(failOutput)return 0;files[path].push_back(byte);return 1;}
 size_t write(const uint8_t* bytes,size_t count){if(failOutput)return 0;files[path].append(reinterpret_cast<const char*>(bytes),count);return count;}};
struct Files{
 bool exists(const char* p){++stats;return files.count(p);}
 void remove(const char* p){files.erase(p);}
 bool openFileForRead(const char*,const std::string& p,FsFile& f){++reads;if(!files.count(p))return false;f.path=p;return true;}
 bool openFileForWrite(const char*,const std::string& p,FsFile& f){if(failWrite)return false;f.path=p;files[p]="";return true;}
};inline Files SdMan;
''')
    (lib / 'JpegRender.h').write_text('''#pragma once
#include "SDCardManager.h"
struct JpegRender {
 static bool isProgressive(const std::string& p){++probes;return files.count(p)&&files.at(p)=="PROGRESSIVE";}
 static bool writeProgressiveThumbnailJpeg(FsFile&,Print& output,int w,int h,int quality){
  ++decodes;if(w!=480||h!=720||quality!=95)return false;
  for(uint8_t b:std::string(failEncode?"PARTIAL":"SHARP-BASELINE"))output.write(b);return !failEncode;}
};
''')
    factory = function((ROOT/'lib/GfxRenderer/ImageRender.cpp').read_text(), 'ImageRender ImageRender::create(')
    main = r'''
#include <cassert>
#include <cstdio>
#include <type_traits>
#include <string>
#include "SDCardManager.h"
#include "ProgressiveCoverCache.h"
#include "../../src/util/SdIoMutex.h"
#define private public
#include "ImageRender.h"
#undef private
namespace SdIoMutex {
void lock(){}void unlock(){}
bool publishFile(const char* from,const char* to){if(failPublish)return false;files[to]=files.at(from);files.erase(from);return true;}
}
ImageRender::Format ImageRender::detectFormat(const std::string&){return Format::Jpeg;}
''' + factory + r'''
int main(){
 using namespace ProgressiveCoverCache;
 const std::string folder="/.metadata/epub/12345678901234567890/";
 const std::string original=folder+"cover.jpg",thumb=folder+"thumb.jpg",sharp=folder+"thumb-detail-v1.jpg",temp=sharp+".tmp";
 files[original]="PROGRESSIVE";files[thumb]="OLD-DC-PREVIEW";GfxRenderer renderer;
 auto image=ImageRender::create(renderer,std::string(thumb));
 static_assert(std::is_same_v<decltype(image.path_),std::string>,"renderer must own factory and caller paths");
 assert(image.path_==original); // factory's resolved local has already been destroyed
 for(int i=0;i<100;++i){std::string churn(500,'x');assert(image.path_==original);}
 std::string caller=original;auto retained=ImageRender::create(renderer,caller);caller.assign(500,'y');assert(retained.path_==original);
 auto copy=image;assert(copy.path_==original);
 assert(decodes==0); // create/cache-only probe must not start a decoder
 assert(prepare(original,481,720)==original&&prepare(original,480,721)==original&&decodes==0);
 assert(prepare("/book/image.jpg",200,300)=="/book/image.jpg"&&decodes==0);
 assert(prepare(folder+"images/cover.jpg",200,300)==folder+"images/cover.jpg"&&decodes==0);
 assert(sourceForThumbnail(folder+"images/thumb.jpg")==folder+"images/thumb.jpg");
 assert(prepare(original,0,200)==original&&decodes==0);
 files[original]="BASELINE";invalidate(folder.substr(0,folder.size()-1));assert(sourceForThumbnail(thumb)==thumb);
 int baselineStats=stats,baselineProbes=probes;
 for(int i=0;i<100;++i)assert(sourceForThumbnail(thumb)==thumb);
 assert(stats==baselineStats&&probes==baselineProbes);
 assert(prepare(original,200,300)==original&&decodes==0);
 files[original]="PROGRESSIVE";
 invalidate(folder.substr(0,folder.size()-1));assert(sourceForThumbnail(thumb)==original);
 for(int failure=0;failure<5;++failure){
  failWrite=failure==0;failEncode=failure==1;failSync=failure==2;failPublish=failure==3;
  failOutput=failure==4;
  assert(prepare(original,200,300)==original);
  assert(!files.count(sharp)&&!files.count(temp));
  assert(files[original]=="PROGRESSIVE"&&files[thumb]=="OLD-DC-PREVIEW");
 }
 failWrite=failEncode=failSync=failPublish=failOutput=false;
 assert(prepare(original,200,300)==sharp&&files[sharp]=="SHARP-BASELINE");
 int coldDecodes=decodes,coldReads=reads,coldProbes=probes;
 int coldStats=stats;
 for(int i=0;i<100;++i){
  assert(ImageRender::create(renderer,thumb).path_==original);
 }
 assert(decodes==coldDecodes&&reads==coldReads&&probes==coldProbes&&stats==coldStats);
 // A cold resolution after restart/invalidation must retain the same display
 // cache key as the first decode, even with a prepared JPEG now on disk.
 invalidate(folder.substr(0,folder.size()-1));
 assert(sourceForThumbnail(thumb)==original&&probes==coldProbes);
 assert(prepare(original,200,300)==sharp&&decodes==coldDecodes);
 assert(sourceForThumbnail("/.metadata/pdf/123/thumb.jpg")=="/.metadata/pdf/123/thumb.jpg");
 assert(sourceForThumbnail("/.metadata/epub/123/thumb.png")=="/.metadata/epub/123/thumb.png");
 assert(sourceForThumbnail("/books/thumb.jpg")=="/books/thumb.jpg");
 files.erase(original);files.erase(sharp);invalidate(folder.substr(0,folder.size()-1));
 assert(sourceForThumbnail(thumb)==thumb);
 int missingStats=stats;
 for(int i=0;i<100;++i)assert(sourceForThumbnail(thumb)==thumb);
 assert(stats==missingStats);
 // Bounded replacement must reclassify evicted entries rather than aliasing
 // another book, and invalidating one book must preserve all others.
 for(int i=0;i<70;++i){
  std::string p="/.metadata/epub/"+std::to_string(i)+"/thumb.jpg";
  assert(sourceForThumbnail(p)==p);
 }
 const std::string newest="/.metadata/epub/69/thumb.jpg";
 invalidate("/.metadata/epub/68");missingStats=stats;
 assert(sourceForThumbnail(newest)==newest&&stats==missingStats);
 files[original]="PROGRESSIVE";
 assert(sourceForThumbnail(thumb)==original&&stats>missingStats);
 puts("Owned paths; stable display-cache identity before/after preparation; 100 warm progressive/baseline/missing redraws use zero SD probes; bounded classification and book invalidation; failure cleanup passed");
}
'''
    (lib / 'main.cpp').write_text(main)
    binary = root / 'test'
    subprocess.run(['c++','-std=c++17','-Wall','-Wextra','-Werror','-Wno-unused-private-field',
                    '-fsanitize=address,undefined','-I'+str(lib),str(lib/'main.cpp'),
                    str(lib/'ProgressiveCoverCache.cpp'),'-o',str(binary)], check=True)
    subprocess.run([str(binary)], check=True)
