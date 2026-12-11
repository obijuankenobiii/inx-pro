#!/usr/bin/env python3
"""Check the production button-to-driver manual resync path."""
from pathlib import Path
import subprocess
import tempfile

root = Path(__file__).resolve().parents[2]
hal = (root / 'lib/hal_metalio/HalDisplay.cpp').read_text()
runtime = (root / 'lib/DeviceRuntime/DeviceRuntime.cpp').read_text()


def function(source, signature):
    start = source.index(signature)
    end = source.index('{', start) + 1
    depth = 1
    while depth:
        depth += (source[end] == '{') - (source[end] == '}')
        end += 1
    return source[start:end] + '\n'


code = r'''
#include <cassert>
#include <cstdio>
#include <string>
static std::string calls;
static bool retained=true;
static int activePage=1, writePage=2;
struct EInkDisplay {
    enum RefreshMode { FAST_REFRESH, HALF_REFRESH, FULL_REFRESH };
    void requestResync() { calls+='R'; }
    bool refreshRetainedFrame() { calls+='N';return retained; }
    void syncWriteBufferFromActive() { calls+='S';writePage=activePage; }
    void displayBuffer(RefreshMode mode) {
        calls+=mode==FAST_REFRESH ? 'F' : mode==HALF_REFRESH ? 'H' : 'U';
    }
};
struct HalDisplay {
    enum RefreshMode { FAST_REFRESH, HALF_REFRESH, FULL_REFRESH, MANUAL_REFRESH, STRONG_FAST_REFRESH };
    EInkDisplay display;
    void displayBuffer(RefreshMode);
};
struct GfxRenderer { void syncWriteBufferFromActive() { calls+='S';writePage=activePage; } };
''' + function(hal, 'EInkDisplay::RefreshMode convertMode(') + function(hal, 'void HalDisplay::displayBuffer(') + function(runtime, 'void refreshAfterPowerButton(') + r'''
int main() {
    HalDisplay display;GfxRenderer renderer;
    display.displayBuffer(HalDisplay::MANUAL_REFRESH);assert(calls=="N");
    retained=false;calls.clear();display.displayBuffer(HalDisplay::MANUAL_REFRESH);
    assert(calls=="NSRH"); // Unknown native state still has the ordinary cleanup fallback.
    retained=true;
    calls.clear();display.displayBuffer(HalDisplay::FAST_REFRESH);assert(calls=="F");
    calls.clear();display.displayBuffer(HalDisplay::HALF_REFRESH);assert(calls=="H");
    calls.clear();display.displayBuffer(HalDisplay::FULL_REFRESH);assert(calls=="U");
    calls.clear();writePage=2;refreshAfterPowerButton(display,renderer);
#if FREEINK_DEVICE_X4PRO || FREEINK_DEVICE_MURPHY_M4
    assert(calls=="SU");
#elif FREEINK_DEVICE_METALIO_EINK4_PLUS
    assert(calls=="N" && activePage==1 && writePage==2);
    // The current page is cleaned without clobbering the prepared next page.
#else
    assert(calls=="SH");
#endif
    puts("Manual refresh: retained native AA redraw; unknown-state fallback; normal modes and other boards preserved");
}
'''
with tempfile.TemporaryDirectory(prefix='metalio-manual-refresh-') as tmp:
    path = Path(tmp)
    (path / 'test.cpp').write_text(code)
    for flags in (['-DFREEINK_DEVICE_METALIO_EINK4_PLUS=1'], [], ['-DFREEINK_DEVICE_X4PRO=1']):
        subprocess.run(['c++', '-std=c++17', '-Wall', '-Wextra', '-Werror',
                        '-fsanitize=address,undefined', *flags,
                        str(path / 'test.cpp'), '-o', str(path / 'test')], check=True)
        subprocess.run([str(path / 'test')], check=True)
