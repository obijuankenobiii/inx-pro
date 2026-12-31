#!/usr/bin/env python3
"""Run the production sleep entry against a recording renderer."""
from pathlib import Path
import subprocess
import tempfile

root = Path(__file__).resolve().parents[2]
source = (root / 'src/activity/system/SleepActivity.cpp').read_text()


def function(signature):
    start = source.index(signature)
    end = source.index('{', start) + 1
    depth = 1
    while depth:
        depth += (source[end] == '{') - (source[end] == '}')
        end += 1
    return source[start:end] + '\n'


code = r'''
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <string>
#define INX_GRAY_OVERLAY 0
#define FREEINK_DEVICE_PICCO 0
struct SystemSetting {
    enum SLEEP_SCREEN_MODE { TRANSPARENT, BLANK, CUSTOM, COVER, WIDGET };
    enum { SLEEP_IMAGE_LOW, SLEEP_IMAGE_MEDIUM, SLEEP_IMAGE_HIGH };
};
struct Settings {
    uint8_t sleepScreen, sleepImageQuality;
    void setSleepCustomBmpFromInput(const char*) {}
} SETTINGS;
struct Theme { uint8_t sleepScreenMode, sleepImageQuality; const char* sleepCustomBmp=""; } theme;
namespace HomeTheme { static const Theme& sleep() { return theme; } }
namespace BoardConfig {
    enum class DisplayController { UC8179, EPDIY, OTHER };
    struct Board { DisplayController displayController; } ACTIVE;
    static bool metalio;
    [[maybe_unused]] static bool isMetalioEInk4Plus() { return metalio; }
}
static std::string calls;
namespace HalDisplay { enum RefreshMode { HALF_REFRESH, FAST_REFRESH }; }
struct GfxRenderer {
    void displayBuffer(HalDisplay::RefreshMode = HalDisplay::HALF_REFRESH) { calls+='R'; }
    void displayGrayscaleBase(HalDisplay::RefreshMode mode) {
        assert(mode==HalDisplay::HALF_REFRESH);calls+='S';
    }
};
static void prepareSleepImageBuffer(GfxRenderer&) { calls+='P'; }
struct Activity { void onEnter() {} };
struct SleepActivity : Activity {
    GfxRenderer renderer;
    void onEnter();
    void renderTransparentSleepScreen() { calls+='T'; }
    void renderBlankSleepScreen() { calls+='B'; }
    void renderCustomSleepScreen() { calls+='C'; }
    void renderCoverSleepScreen() { calls+='V'; }
    void renderWidgetSleepScreen() { calls+='W'; }
    void renderDefaultSleepScreen() { calls+='D'; }
};
''' + function('bool sleepImageQualityEnabled()') + function('void submitSleepBitmapBase(') + function('void SleepActivity::onEnter()') + r'''
static void enter(uint8_t mode, uint8_t quality, bool metalio,
                  BoardConfig::DisplayController controller) {
    SETTINGS.sleepScreen=theme.sleepScreenMode=mode;
    SETTINGS.sleepImageQuality=theme.sleepImageQuality=quality;
    BoardConfig::metalio=metalio;
    BoardConfig::ACTIVE.displayController=controller;
    calls.clear();
    SleepActivity{}.onEnter();
}
int main() {
    using C=BoardConfig::DisplayController;
    for (auto mode : {SystemSetting::CUSTOM, SystemSetting::COVER}) {
        const std::string image=mode==SystemSetting::CUSTOM ? "C" : "V";
        enter(mode,SystemSetting::SLEEP_IMAGE_HIGH,true,C::EPDIY);
#if defined(SIMULATOR)
        assert(calls==image);
#else
        assert(calls==image); // EPDIY sleep paths own their image waveform.
#endif
        for (auto quality : {SystemSetting::SLEEP_IMAGE_LOW,SystemSetting::SLEEP_IMAGE_MEDIUM}) {
            enter(mode,quality,true,C::EPDIY);
#if defined(SIMULATOR)
            assert(calls==image);
#else
            assert(calls==image); // No separate EPDIY preclear.
#endif
        }
        enter(mode,SystemSetting::SLEEP_IMAGE_HIGH,false,C::UC8179);
        assert(calls=="PR"+image); // Other panel policy stays intact.
        enter(mode,SystemSetting::SLEEP_IMAGE_HIGH,false,C::OTHER);
        assert(calls==image);
    }
    enter(SystemSetting::BLANK,SystemSetting::SLEEP_IMAGE_HIGH,true,C::EPDIY);
    assert(calls=="B");
    enter(SystemSetting::WIDGET,SystemSetting::SLEEP_IMAGE_HIGH,true,C::EPDIY);
    assert(calls=="W");
    enter(SystemSetting::TRANSPARENT,SystemSetting::SLEEP_IMAGE_HIGH,true,C::EPDIY);
    assert(calls=="T");
    GfxRenderer renderer;
    calls.clear();SETTINGS.sleepImageQuality=SystemSetting::SLEEP_IMAGE_HIGH;
    submitSleepBitmapBase(renderer,true);
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
    assert(calls=="S"); // HQ bitmap base is staged, not separately scanned.
#else
    assert(calls=="R");
#endif
    calls.clear();submitSleepBitmapBase(renderer,false);assert(calls=="R");
    calls.clear();SETTINGS.sleepImageQuality=SystemSetting::SLEEP_IMAGE_LOW;
    submitSleepBitmapBase(renderer,true);assert(calls=="R");
    puts("Sleep entry: controller-specific preclear, bitmap base staging and other sleep modes preserved");
}
'''
with tempfile.TemporaryDirectory(prefix='sleep-refresh-') as tmp:
    path = Path(tmp)
    (path / 'test.cpp').write_text(code)
    for flags in (['-DFREEINK_DEVICE_METALIO_EINK4_PLUS=1'],
                  ['-DFREEINK_DEVICE_METALIO_EINK4_PLUS=0'],
                  ['-DSIMULATOR', '-DFREEINK_DEVICE_METALIO_EINK4_PLUS=0']):
        command = ['c++', '-std=c++17', '-Wall', '-Wextra', '-Werror',
                   '-fsanitize=address,undefined']
        command += flags
        subprocess.run(command + [str(path / 'test.cpp'), '-o', str(path / 'test')], check=True)
        subprocess.run([str(path / 'test')], check=True)
