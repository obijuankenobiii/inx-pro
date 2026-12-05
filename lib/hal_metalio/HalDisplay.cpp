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
  const auto wake = gpio.getWakeupReason();
  if (wake == HalGPIO::WakeupReason::PowerButton || wake == HalGPIO::WakeupReason::AfterFlash ||
      wake == HalGPIO::WakeupReason::Other) {
    display.requestResync();
  }
}

void HalDisplay::clearScreen(const uint8_t color) const { display.clearScreen(color); }
void HalDisplay::clearBothBuffers(const uint8_t color) const { display.clearScreen(color); }
void HalDisplay::finishPendingRefresh() const { const_cast<EInkDisplay&>(display).waitRefreshComplete(); }
void HalDisplay::drawImage(const uint8_t* imageData, const uint16_t x, const uint16_t y, const uint16_t w,
                           const uint16_t h, const bool fromProgmem) const {
  display.drawImage(imageData, x, y, w, h, fromProgmem);
}

void HalDisplay::displayBuffer(const RefreshMode mode) {
  const unsigned long started = millis();
  INX_SERIAL.printf("[%lu] [METALIO_PLUS][DISPLAY-TIMING] blocking-start mode=%d\n", started, static_cast<int>(mode));
  display.displayBuffer(convertMode(mode));
  INX_SERIAL.printf("[%lu] [METALIO_PLUS][DISPLAY-TIMING] blocking-complete mode=%d elapsed=%lu ms\n", millis(),
                    static_cast<int>(mode), millis() - started);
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
  INX_SERIAL.printf("[%lu] [METALIO_PLUS][DISPLAY-TIMING] async-request mode=%d\n", started, static_cast<int>(mode));
  display.displayBufferAsync(convertMode(mode));
  // EPDiy expands into its PSRAM frame and hands the waveform to the driver's
  // refresh worker. The return time is submission latency; the worker emits
  // the actual waveform timing when the panel scan completes.
  INX_SERIAL.printf("[%lu] [METALIO_PLUS][DISPLAY-TIMING] async-return mode=%d elapsed=%lu ms\n", millis(),
                    static_cast<int>(mode), millis() - started);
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
void HalDisplay::cleanupGrayscaleBuffers(const uint8_t* bwBuffer) { display.cleanupGrayscaleBuffers(bwBuffer); }

void HalDisplay::displayGrayBuffer(const bool quality, const bool trackForRevert) {
  (void)trackForRevert;
  const unsigned long started = millis();
  INX_SERIAL.printf("[%lu] [METALIO_PLUS][DISPLAY-TIMING] gray-start quality=%d\n", started, quality ? 1 : 0);
  display.displayGrayBuffer(false, nullptr, quality);
  INX_SERIAL.printf("[%lu] [METALIO_PLUS][DISPLAY-TIMING] gray-complete quality=%d elapsed=%lu ms\n", millis(),
                    quality ? 1 : 0, millis() - started);
}
void HalDisplay::displayGrayBufferWindow(const uint16_t x, const uint16_t y, const uint16_t w, const uint16_t h,
                                         const bool quality, const bool fastQuality) {
  (void)fastQuality;
  if (quality && display.canUpdateGrayBufferWindow() &&
      display.displayGrayBufferWindow(x, y, w, h, false, nullptr, quality)) {
    return;
  }
  displayGrayBuffer(quality, false);
}
bool HalDisplay::supportsWindowedQuality() const { return display.canUpdateGrayBufferWindow(); }
void HalDisplay::displayGrayBufferFastQuality() { display.displayGrayBuffer(false, nullptr, false); }
void HalDisplay::displayGrayscaleBase(const RefreshMode fallback, const bool turnOffScreen) {
  INX_SERIAL.printf("[%lu] [METALIO_PLUS][DISPLAY-TIMING] gray-base-stage fallback=%d\n", millis(),
                    static_cast<int>(fallback));
  display.displayGrayscaleBase(convertMode(fallback), turnOffScreen);
}
void HalDisplay::prepareQualityGrayscale() {}
void HalDisplay::prepareQualityGrayscaleWindow(const uint16_t, const uint16_t, const uint16_t, const uint16_t) {}
void HalDisplay::forceGrayWaveformVariant(const uint8_t) {}

uint16_t HalDisplay::getDisplayWidth() const { return display.getDisplayWidth(); }
uint16_t HalDisplay::getDisplayHeight() const { return display.getDisplayHeight(); }
uint16_t HalDisplay::getDisplayWidthBytes() const { return display.getDisplayWidthBytes(); }
uint32_t HalDisplay::getBufferSize() const { return display.getBufferSize(); }
