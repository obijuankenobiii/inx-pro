#!/usr/bin/env python3
"""Full-resolution production luma adapter: refinement detail, memory and errors."""
from pathlib import Path
from zipfile import ZipFile
import argparse,os,subprocess,tempfile
from PIL import Image,ImageDraw
root=Path(__file__).resolve().parents[2]
parser=argparse.ArgumentParser();parser.add_argument('--epub',type=Path);args=parser.parse_args()
with tempfile.TemporaryDirectory(prefix='inx-progressive-images-') as directory:
 p=Path(directory);(p/'freertos').mkdir()
 (p/'Arduino.h').write_text('#pragma once\n#include <cstdint>\nuint32_t millis();\n')
 (p/'SDCardManager.h').write_text('''#pragma once
#include <cstdio>
#include <cstdint>
class FsFile {FILE* f;public:size_t readCalls=0,maxRead=0;
explicit FsFile(const char* path):f(fopen(path,"rb")){}~FsFile(){if(f)fclose(f);}
size_t size(){long p=ftell(f);fseek(f,0,SEEK_END);long n=ftell(f);fseek(f,p,SEEK_SET);return n;}
size_t read(uint8_t* dst,size_t n){++readCalls;if(n>maxRead)maxRead=n;return fread(dst,1,n,f);}
bool seek(uint32_t pos){return fseek(f,pos,SEEK_SET)==0;}};
''')
 (p/'esp_heap_caps.h').write_text('''#pragma once
#include <cstddef>
constexpr int MALLOC_CAP_SPIRAM=1,MALLOC_CAP_8BIT=2;
void* heap_caps_malloc(size_t,int);void* heap_caps_calloc(size_t,size_t,int);void heap_caps_free(void*);
''')
 (p/'esp_task_wdt.h').write_text('#pragma once\ninline void esp_task_wdt_reset(){}\n')
 (p/'freertos/FreeRTOS.h').write_text('#pragma once\n#define pdMS_TO_TICKS(n) (n)\n')
 (p/'freertos/task.h').write_text('#pragma once\nvoid vTaskDelay(unsigned);\n')
 (p/'main.cpp').write_text(r'''
#include "ProgressiveJpegDecode.h"
#include <SDCardManager.h>
#include <esp_heap_caps.h>
#include <algorithm>
#include <cassert>
#include <cstdlib>
#include <cstdio>
#include <unordered_map>
#include <vector>
static std::unordered_map<void*,size_t> allocations;
static size_t used=0,peak=0,limit=8*1024*1024;static unsigned yields=0;static bool failReadBuffer=false;
uint32_t millis(){static uint32_t now=0;return ++now;}
void vTaskDelay(unsigned ticks){assert(ticks>=1);++yields;}
void* heap_caps_malloc(size_t n,int caps){assert(caps==3);if((failReadBuffer&&n==16384)||n>limit-used)return nullptr;void* out=malloc(n);if(out){allocations[out]=n;used+=n;peak=std::max(peak,used);}return out;}
void* heap_caps_calloc(size_t count,size_t size,int caps){void* out=heap_caps_malloc(count*size,caps);if(out)std::fill_n((uint8_t*)out,count*size,0);return out;}
void heap_caps_free(void* ptr){if(!ptr)return;assert(allocations.count(ptr));used-=allocations.at(ptr);allocations.erase(ptr);free(ptr);}
int main(int argc,char** argv){assert(argc==3);int w=-1,h=-1;FsFile file(argv[1]);
 auto* gray=ProgressiveJpegDecode::load(file,&w,&h);
 if(!gray){assert(w==0 && h==0 && used==0);return 2;}
 assert(used==size_t(w)*h && peak<=size_t(w+16)*(h+16)*3+16384);assert(yields>0);
 assert(file.maxRead==16384 && file.readCalls<=2*((file.size()+16383)/16384)+4);
 size_t bufferedCalls=file.readCalls;
 FILE* out=fopen(argv[2],"wb");assert(out);fprintf(out,"P5\n%d %d\n255\n",w,h);fwrite(gray,1,size_t(w)*h,out);fclose(out);
 // Keep the reference outside the simulated PSRAM budget before a second decode.
 const size_t firstPeak=peak;
 std::vector<uint8_t> expected(gray,gray+size_t(w)*h);heap_caps_free(gray);
 // If read-ahead cannot be allocated, the exact same pixels must be emitted.
 failReadBuffer=true;int rw=0,rh=0;auto* fallback=ProgressiveJpegDecode::load(file,&rw,&rh);
 assert(fallback&&rw==w&&rh==h&&std::equal(expected.begin(),expected.end(),fallback));
 heap_caps_free(fallback);failReadBuffer=false;
 assert(used==0);
 // Refusing the coefficient store must leave no result or allocation behind.
 const int decodedW=w,decodedH=h;limit=0;w=h=-1;assert(!ProgressiveJpegDecode::load(file,&w,&h));assert(w==0 && h==0 && used==0);
 printf("%dx%d full luma; peak tracked PSRAM=%zu bytes; buffered SD reads=%zu, read-ahead failure preserves pixels, allocation cleanup passed\n",decodedW,decodedH,firstPeak,bufferedCalls);
}
''')
 exe=p/'decode';sdk=root/'freeink-sdk/libs/assets/ProgressiveJpeg'
 subprocess.run(['c++','-std=c++17','-O2','-Wall','-Wextra','-Werror','-fsanitize=address,undefined',
  '-I'+str(p),'-I'+str(root/'lib/GfxRenderer'),'-I'+str(sdk/'include'),
  str(root/'lib/GfxRenderer/ProgressiveJpegDecode.cpp'),str(sdk/'src/ProgressiveJpeg.cpp'),str(p/'main.cpp'),'-o',str(exe)],check=True)
 im=Image.new('RGB',(471,703),'white');d=ImageDraw.Draw(im)
 for x in range(10,460,4):d.line((x,15,x,680),fill='black',width=1)
 d.text((20,40),'Fine progressive detail',fill='black');im.save(p/'detail.jpg',progressive=True,quality=95)
 fixtures=[p/'detail.jpg']
 if args.epub:
  with ZipFile(args.epub) as z:
   for name in z.namelist():
    if name.lower().endswith(('.jpg','.jpeg')):
     dst=p/Path(name).name;dst.write_bytes(z.read(name));fixtures.append(dst)
 for i,fixture in enumerate(fixtures):
  got=p/f'{i}.pgm';result=subprocess.run([str(exe),str(fixture),str(got)],text=True,capture_output=True)
  if result.returncode==2:
   assert not Image.open(fixture).info.get('progressive');continue
  assert result.returncode==0,result.stdout+result.stderr
  ref=p/f'{i}.ref.pgm'
  with ref.open('wb') as f:subprocess.run(['djpeg','-grayscale','-dct','float','-pnm',str(fixture)],stdout=f,stderr=subprocess.DEVNULL,check=True)
  a=Image.open(got);b=Image.open(ref);assert a.size==b.size
  diffs=[abs(x-y) for x,y in zip(a.tobytes(),b.tobytes())];assert max(diffs)<=2
  print(f'{fixture.name}: {a.size}, peak luma difference {max(diffs)}; '+result.stdout.strip())
 im.save(p/'baseline.jpg');r=subprocess.run([str(exe),str(p/'baseline.jpg'),str(p/'unused.pgm')]);assert r.returncode==2
 print('Full-detail progressive adapter matched reference; no DC-preview expansion or leaked allocation.')
