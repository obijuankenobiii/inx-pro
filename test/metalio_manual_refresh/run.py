#!/usr/bin/env python3
"""Check the production button-to-driver manual resync path."""
from pathlib import Path
import subprocess
import tempfile

root = Path(__file__).resolve().parents[2]
hal = (root / 'lib/hal_metalio/HalDisplay.cpp').read_text()
runtime = (root / 'lib/DeviceRuntime/DeviceRuntime.cpp').read_text()
bindings = (root / 'src/activity/reader/Epub/ReaderButtonBindings.cpp').read_text()
refresh_case = bindings[bindings.index('    case SystemSetting::BTN_ACTION_PAGE_REFRESH:'):]
refresh_case = refresh_case[:refresh_case.index('    case SystemSetting::BTN_ACTION_CHAPTER_SKIP_NEXT:')]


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
#ifndef FREEINK_DEVICE_X4PRO
#define FREEINK_DEVICE_X4PRO 0
#endif
#ifndef FREEINK_DEVICE_MURPHY_M4
#define FREEINK_DEVICE_MURPHY_M4 0
#endif
static std::string calls;
static bool retained=true;
static int activePage=1, writePage=2, nativePage=3, shownPage=3;
struct EInkDisplay {
    enum RefreshMode { FAST_REFRESH, HALF_REFRESH, FULL_REFRESH };
    void requestResync() { calls+='R'; }
    bool refreshRetainedFrame() { calls+='N';if(retained)shownPage=nativePage;return retained; }
    void syncWriteBufferFromActive() { calls+='S';writePage=activePage; }
    void displayBuffer(RefreshMode mode) {
        calls+=mode==FAST_REFRESH ? 'F' : mode==HALF_REFRESH ? 'H' : 'U';
        shownPage=writePage;
    }
};
struct HalDisplay {
    enum RefreshMode { FAST_REFRESH, HALF_REFRESH, FULL_REFRESH, MANUAL_REFRESH, STRONG_FAST_REFRESH };
    EInkDisplay display;
    void displayBuffer(RefreshMode);
    void displayBufferAsync(RefreshMode mode) { display.displayBuffer(convert(mode)); }
    static EInkDisplay::RefreshMode convert(RefreshMode mode) { return mode == FAST_REFRESH || mode == STRONG_FAST_REFRESH ? EInkDisplay::FAST_REFRESH : EInkDisplay::FULL_REFRESH; }
};
struct GfxRenderer {
    HalDisplay* display=nullptr;
    void syncWriteBufferFromActive() { calls+='S';writePage=activePage; }
    void displayBuffer(HalDisplay::RefreshMode mode) { assert(display);display->displayBuffer(mode); }
};
struct SystemSetting { enum { BTN_ACTION_PAGE_REFRESH }; };
struct Activity {
    GfxRenderer renderer;
    bool updateRequired=false,prepared=true;
    void invalidatePreparedPage() { prepared=false;calls+='I'; }
};
void mappedRefresh(Activity& act) {
    switch(SystemSetting::BTN_ACTION_PAGE_REFRESH) {
''' + refresh_case + r'''
    }
}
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
    assert(calls=="N" && activePage==1 && writePage==2 && shownPage==nativePage);
    // The current page is cleaned without clobbering the prepared next page.
    Activity activity;activity.renderer.display=&display;
    calls.clear();shownPage=0;mappedRefresh(activity);
    assert(calls=="IN" && shownPage==nativePage && activePage==1 && writePage==2);
    assert(!activity.prepared && !activity.updateRequired);
#else
    assert(calls=="SH");
#endif
    puts("Button refresh: power and mapped refresh redraw current native AA frame; stale/prepared buffers preserved; fallback and other boards unchanged");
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
