#include "HalDisplay.h"

#include <BoardConfig.h>
#include <HalGPIO.h>

namespace {
EInkDisplay::RefreshMode convertMode(const HalDisplay::RefreshMode mode) {
  switch (mode) {
    case HalDisplay::FULL_REFRESH: return EInkDisplay::FULL_REFRESH;
    case HalDisplay::HALF_REFRESH:
    case HalDisplay::MANUAL_REFRESH: return EInkDisplay::HALF_REFRESH;
    case HalDisplay::STRONG_FAST_REFRESH:
    case HalDisplay::FAST_REFRESH:
    default: return EInkDisplay::FAST_REFRESH;
  }
}
}

HalDisplay::HalDisplay() : display(-1, -1, -1, -1, -1, -1) {}
HalDisplay::~HalDisplay() = default;

void HalDisplay::begin() {
  // EPDiy gets all pins from BoardConfig::METALIO_EINK4_PLUS.  No SPI.begin()
  // belongs here: the panel is the S31 LCD_CAM peripheral, not SPI.
  display.begin();
  INX_SERIAL.printf("[METALIO_PLUS][DISPLAY] controller=%s size=%ux%u\n",
                    display.getControllerName() ? display.getControllerName() : "unknown",
                    display.getDisplayWidth(), display.getDisplayHeight());
  // Do not request a boot-time resync here. EPDiy promotes the next buffer
  // submission to a HALF_REFRESH when resync is armed, which causes the
  // second page/frame after boot to flash. The first normal FAST_REFRESH is
  // already the correct baseline for Metalio's dual-buffer driver.
}

void HalDisplay::clearScreen(const uint8_t color) const { display.clearScreen(color); }
void HalDisplay::clearBothBuffers(const uint8_t color) const { display.clearScreen(color); }
void HalDisplay::finishPendingRefresh() const { const_cast<EInkDisplay&>(display).waitRefreshComplete(); }
void HalDisplay::drawImage(const uint8_t* imageData, const uint16_t x, const uint16_t y, const uint16_t w,
                           const uint16_t h, const bool fromProgmem) const {
  display.drawImage(imageData, x, y, w, h, fromProgmem);
}

void HalDisplay::displayBuffer(const RefreshMode mode) {
  if (mode == MANUAL_REFRESH) {
    // Preserve the displayed native AA levels and both host buffer roles.
    if (display.refreshRetainedFrame()) return;
    // Unknown/incomplete native state needs the ordinary cleanup fallback.
    display.syncWriteBufferFromActive();
    display.requestResync();
  }
  display.displayBuffer(convertMode(mode));
}
void HalDisplay::displayWindow(const uint16_t x, const uint16_t y, const uint16_t w, const uint16_t h,
                               const RefreshMode mode) {
  (void)x; (void)y; (void)w; (void)h;
  // EPDiy refreshes the raw panel as a complete image.  Keep the call in the
  // HAL so callers do not accidentally use an SSD1677 window protocol.
  display.displayBuffer(convertMode(mode));
}
void HalDisplay::displayBufferAsync(const RefreshMode mode) {
  const unsigned long started = millis();
  INX_SERIAL.printf("[%lu] [METALIO_PLUS][DISPLAY-TIMING] async-submit mode=%d\n", started, static_cast<int>(mode));
  display.displayBufferAsync(convertMode(mode));
  asyncRefreshStartedAt = millis();
  INX_SERIAL.printf("[%lu] [METALIO_PLUS][DISPLAY-TIMING] async-return mode=%d elapsed=%lu ms\n", millis(),
                    static_cast<int>(mode), millis() - started);
}

void HalDisplay::serviceIdle() {
  if (!display.isRefreshPending() || millis() - asyncRefreshStartedAt < 30 || display.refreshBusy()) return;
  const unsigned long refreshAge = millis() - asyncRefreshStartedAt;
  const unsigned long finishStartedAt = millis();
  display.waitRefreshComplete();
  INX_SERIAL.printf("[%lu] [METALIO_PLUS][DISPLAY-TIMING] async-complete age=%lu ms finish=%lu ms total=%lu ms\n",
                    millis(), refreshAge, static_cast<unsigned long>(millis() - finishStartedAt),
                    static_cast<unsigned long>(millis() - asyncRefreshStartedAt));
}
bool HalDisplay::refreshBusy() { return display.refreshBusy(); }
void HalDisplay::refreshDisplay(const RefreshMode mode, const bool turnOffScreen) {
  display.refreshDisplay(convertMode(mode), turnOffScreen);
}
void HalDisplay::syncWriteBufferFromActive() const { display.syncWriteBufferFromActive(); }
void HalDisplay::deepSleep() { display.deepSleep(); }
uint8_t* HalDisplay::getFrameBuffer() const { return display.getFrameBuffer(); }

void HalDisplay::copyGrayscaleBuffers(const uint8_t* lsbBuffer, const uint8_t* msbBuffer) {
  display.copyGrayscaleBuffers(lsbBuffer, msbBuffer);
}
void HalDisplay::copyGrayscaleLsbBuffers(const uint8_t* lsbBuffer) { display.copyGrayscaleLsbBuffers(lsbBuffer); }
void HalDisplay::copyGrayscaleMsbBuffers(const uint8_t* msbBuffer) { display.copyGrayscaleMsbBuffers(msbBuffer); }
void HalDisplay::cleanupGrayscaleBuffers(const uint8_t* bwBuffer) {
  display.cleanupGrayscaleBuffers(bwBuffer);
  // EPDiy keeps the displayed 4bpp image in its own front buffer. Once the
  // facade is restored to the current page's B/W frame, make that frame the
  // host-side active baseline too; otherwise a manual half-refresh copies the
  // pre-Ultra page back into the write buffer before the next page turn.
  display.syncActiveFromWriteBuffer();
}

void HalDisplay::displayGrayBuffer(const bool quality, const bool trackForRevert) {
  (void)trackForRevert;
  display.displayGrayBuffer(false, nullptr, quality);
}
void HalDisplay::displayGrayBufferWindow(const uint16_t x, const uint16_t y, const uint16_t w, const uint16_t h,
                                         const bool quality, const bool fastQuality) {
  if (quality && display.canUpdateGrayBufferWindow() &&
      // FreeInkDisplay's final flag selects its quality/factory waveform.
      // GfxRenderer's fastQuality flag has the opposite meaning.
      display.displayGrayBufferWindow(x, y, w, h, false, nullptr, !fastQuality)) {
    return;
  }
  displayGrayBuffer(quality, false);
}
bool HalDisplay::supportsWindowedQuality() const { return display.canUpdateGrayBufferWindow(); }
void HalDisplay::displayGrayBufferFastQuality() { display.displayGrayBuffer(false, nullptr, false); }
void HalDisplay::displayGrayscaleBase(const RefreshMode fallback, const bool turnOffScreen) {
  display.displayGrayscaleBase(convertMode(fallback), turnOffScreen);
}
void HalDisplay::prepareQualityGrayscale() {}
void HalDisplay::prepareQualityGrayscaleWindow(const uint16_t, const uint16_t, const uint16_t, const uint16_t) {}
void HalDisplay::forceGrayWaveformVariant(const uint8_t) {}
bool HalDisplay::supportsGray16Image() const { return display.supportsGray16Image(); }
bool HalDisplay::displayGray16Image(const uint8_t* levels, const bool turnOffScreen, const bool fast) {
  return display.displayGray16Image(levels, turnOffScreen, fast);
}
bool HalDisplay::displayGray16ImageWindow(const uint8_t* levels, const uint16_t x, const uint16_t y,
                                          const uint16_t w, const uint16_t h, const bool turnOffScreen,
                                          const bool fast) {
  return display.displayGray16ImageWindow(levels, x, y, w, h, turnOffScreen, fast);
}
bool HalDisplay::setGray16Levels(const uint8_t (*paths)[3]) { return display.setGray16Levels(paths); }
bool HalDisplay::getGray16Levels(uint8_t (*paths)[3]) const { return display.getGray16Levels(paths); }

uint16_t HalDisplay::getDisplayWidth() const { return display.getDisplayWidth(); }
uint16_t HalDisplay::getDisplayHeight() const { return display.getDisplayHeight(); }
uint16_t HalDisplay::getDisplayWidthBytes() const { return display.getDisplayWidthBytes(); }
uint32_t HalDisplay::getBufferSize() const { return display.getBufferSize(); }
