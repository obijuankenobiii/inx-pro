#!/usr/bin/env python3
"""Exercise production JPEG callbacks/cache capture with a simulated idle task."""
from pathlib import Path
import subprocess
import tempfile

root = Path(__file__).resolve().parents[2]
jpeg = (root / 'lib/GfxRenderer/JpegRender.cpp').read_text()
cache = (root / 'lib/GfxRenderer/ImageDisplayCache.cpp').read_text()


def function(source, signature):
    start = source.index(signature)
    end = source.index('{', start) + 1
    depth = 1
    while depth:
        depth += (source[end] == '{') - (source[end] == '}')
        end += 1
    return source[start:end] + '\n'


start = jpeg.index('struct JpegDecRenderContext {')
context = jpeg[start:jpeg.index('\n};', start) + 3]
code = r'''
#include <algorithm>
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>
static uint32_t nowMs, lastIdleAt, largestIdleGap;
static unsigned blocks, clockReads, wdtResets;
uint32_t millis() { ++clockReads;return nowMs; }
void vTaskDelay(uint32_t ticks) {
    assert(ticks>=1); // A zero-tick delay would still starve the idle task.
    nowMs+=ticks*TICK_MS;
    largestIdleGap=std::max(largestIdleGap,static_cast<uint32_t>(nowMs-lastIdleAt));
    lastIdleAt=nowMs;++blocks;
}
#include "EegoImageWorkBudget.h"
struct JPEGDRAW { void* pUser;void* pPixels;int x,y,iWidthUsed,iHeight,iWidth; };
''' + context + function(jpeg, 'int jpegDecDraw(') + r'''
struct GfxRenderer {
    void readPackedRow1bpp(int,int row,int width,uint8_t* out) {
        nowMs+=3;
        for(int i=0;i<(width+7)/8;++i)out[i]=static_cast<uint8_t>(row*17+i*31);
    }
};
struct VisibleRect { int x,y,width,height; };
static bool visibleBounds(GfxRenderer&,int x,int y,int w,int h,VisibleRect& out) {
    out={x,y,w,h};return w>0 && h>0;
}
namespace SdIoMutex { struct Lock {}; }
struct Capture {
    int width=0,height=0,rowBytes=0;bool haveLsb=false,haveMsb=false;
    uint8_t* lsbRows=nullptr;uint8_t* msbRows=nullptr;
} gCombinedCapture;
static void resetCombinedCapture() {
    free(gCombinedCapture.lsbRows);free(gCombinedCapture.msbRows);gCombinedCapture={};
}
static uint8_t* allocateCacheRows(size_t n) { return static_cast<uint8_t*>(malloc(n)); }
struct ImageDisplayCache {
    static bool captureTwoBitPlane(GfxRenderer&,int,int,int,int,bool);
};
''' + function(cache, 'bool ImageDisplayCache::captureTwoBitPlane(') + r'''
static void resetClock() { nowMs=lastIdleAt=largestIdleGap=0;blocks=clockReads=wdtResets=0; }
static void checkIdle() {
#if FREEINK_DEVICE_EEGO_A4
    assert(blocks>0 && wdtResets==blocks && largestIdleGap<=40);
#else
    assert(blocks==0 && clockReads==0 && wdtResets==0);
#endif
}
int main() {
    resetClock();
    std::vector<uint8_t> decoded(32*16,0), pixels(32*16);
    for(size_t i=0;i<pixels.size();++i)pixels[i]=static_cast<uint8_t>(i*37);
    JpegDecRenderContext context{decoded.data(),32,16};
    JPEGDRAW draw{&context,pixels.data(),0,0,32,16,32};
    for(int i=0;i<5000;++i) { nowMs+=5;assert(jpegDecDraw(&draw)==1); }
    assert(decoded==pixels);checkIdle(); // 25 seconds of sustained decoder work.
    resetClock();GfxRenderer renderer;
    assert(ImageDisplayCache::captureTwoBitPlane(renderer,0,0,552,768,false));
    assert(ImageDisplayCache::captureTwoBitPlane(renderer,0,0,552,768,true));
    for(int row=0;row<768;++row)for(int i=0;i<69;++i) {
        uint8_t expected=static_cast<uint8_t>(row*17+i*31);
        assert(gCombinedCapture.lsbRows[row*69+i]==expected);
        assert(gCombinedCapture.msbRows[row*69+i]==expected);
    }
    checkIdle();resetCombinedCapture();
#if FREEINK_DEVICE_EEGO_A4
    resetClock();nowMs=UINT32_MAX-8;EegoImageWorkBudget rollover;
    nowMs+=24;rollover.service();assert(blocks==1);
#endif
    puts("Image work: JPEG/cache pixels unchanged; EEGO idle task serviced; other devices have no scheduling calls");
}
'''
with tempfile.TemporaryDirectory(prefix='eego-image-watchdog-') as tmp:
    path = Path(tmp)
    (path / 'freertos').mkdir()
    (path / 'Arduino.h').write_text('#pragma once\n#include <cstdint>\nuint32_t millis();\n')
    (path / 'freertos/FreeRTOS.h').write_text('#pragma once\n#include <cstdint>\nusing TickType_t=uint32_t;\n')
    (path / 'freertos/task.h').write_text('#pragma once\nvoid vTaskDelay(uint32_t);\n')
    (path / 'esp_task_wdt.h').write_text('''#pragma once
using esp_err_t=int;
constexpr esp_err_t ESP_OK=0,ESP_ERR_NOT_FOUND=1;
inline esp_err_t esp_task_wdt_status(void*) { return ESP_OK; }
inline esp_err_t esp_task_wdt_reset() { ++wdtResets;return ESP_OK; }
''')
    (path / 'test.cpp').write_text(code)
    for flags in (['-DFREEINK_DEVICE_EEGO_A4=1','-DTICK_MS=1'],
                  ['-DFREEINK_DEVICE_EEGO_A4=1','-DTICK_MS=10'],
                  ['-DFREEINK_DEVICE_EEGO_A4=0','-DFREEINK_DEVICE_METALIO_EINK4_PLUS=1','-DTICK_MS=1']):
        subprocess.run(['c++','-std=c++17','-O2','-Wall','-Wextra','-Werror',
                        '-Wno-unused-variable','-fsanitize=address,undefined',*flags,
                        '-I'+str(path),'-I'+str(root/'lib/GfxRenderer'),
                        str(path/'test.cpp'),'-o',str(path/'test')],check=True)
        subprocess.run([str(path/'test')],check=True)
