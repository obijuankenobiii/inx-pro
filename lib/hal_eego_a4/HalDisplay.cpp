#include "HalDisplay.h"

#include <BoardConfig.h>
#include <HalGPIO.h>

namespace {

const BoardConfig::DisplayPins& panelPins() { return BoardConfig::ACTIVE.display; }

bool eegoBusyWaitSlice(const int8_t busyPin, const uint8_t busyLevel) {
  (void)busyPin;
  (void)busyLevel;
  gpio.updateDuringDisplay();
  // Keep the CPU scheduler/input service point, but do not add a fixed 1 ms
  // sleep to every BUSY poll.  EEGO refreshes run hundreds of polls long;
  // delay(1) made touch and button actions feel needlessly sluggish after a
  // refresh.  delay(0) yields to IDLE/WiFi without imposing that latency.
  delay(0);
  return true;
}

EInkDisplay::RefreshMode convertRefreshMode(const HalDisplay::RefreshMode mode) {
  switch (mode) {
    case HalDisplay::FULL_REFRESH: return EInkDisplay::FULL_REFRESH;
    case HalDisplay::HALF_REFRESH:
    case HalDisplay::MANUAL_REFRESH: return EInkDisplay::HALF_REFRESH;
    case HalDisplay::STRONG_FAST_REFRESH:
    case HalDisplay::FAST_REFRESH:
    default: return EInkDisplay::FAST_REFRESH;
  }
}

}  // namespace

HalDisplay::HalDisplay()
    : display(panelPins().sclk, panelPins().mosi, panelPins().cs, panelPins().dc, panelPins().rst,
              panelPins().busy) {}

HalDisplay::~HalDisplay() = default;

void HalDisplay::begin() {
  display.setBusyWaitSliceHook(eegoBusyWaitSlice);
  display.begin();
  INX_SERIAL.printf("[EEGO_A4][DISPLAY] controller=%s size=%ux%u\n", display.getControllerName(),
                    display.getDisplayWidth(), display.getDisplayHeight());

  const auto wakeupReason = gpio.getWakeupReason();
  if (wakeupReason == HalGPIO::WakeupReason::PowerButton ||
      wakeupReason == HalGPIO::WakeupReason::AfterFlash ||
      wakeupReason == HalGPIO::WakeupReason::Other) {
    display.requestResync();
  }
}

void HalDisplay::serviceIdle() {
  if (!display.isRefreshPending() || millis() - asyncRefreshStartedAt < 30 || display.refreshBusy()) return;
  display.waitRefreshComplete();
}

void HalDisplay::clearScreen(const uint8_t color) const { display.clearScreen(color); }

void HalDisplay::clearBothBuffers(const uint8_t color) const {
  display.clearScreen(color);
  const_cast<EInkDisplay&>(display).waitRefreshComplete();
  display.syncWriteBufferFromActive();
}

void HalDisplay::finishPendingRefresh() const { const_cast<EInkDisplay&>(display).waitRefreshComplete(); }

void HalDisplay::drawImage(const uint8_t* imageData, const uint16_t x, const uint16_t y, const uint16_t w,
                           const uint16_t h, const bool fromProgmem) const {
  display.drawImage(imageData, x, y, w, h, fromProgmem);
}

void HalDisplay::displayBuffer(const RefreshMode mode) { display.displayBuffer(convertRefreshMode(mode)); }

void HalDisplay::displayWindow(const uint16_t x, const uint16_t y, const uint16_t w, const uint16_t h,
                               const RefreshMode mode) {
  (void)mode;
  display.displayWindow(x, y, w, h);
}

void HalDisplay::displayBufferAsync(const RefreshMode mode) {
  display.displayBufferAsync(convertRefreshMode(mode));
  asyncRefreshStartedAt = millis();
}

bool HalDisplay::refreshBusy() { return display.refreshBusy(); }

void HalDisplay::refreshDisplay(const RefreshMode mode, const bool turnOffScreen) {
  display.refreshDisplay(convertRefreshMode(mode), turnOffScreen);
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
  // UC8279C owns the grayscale waveform selection.  The application quality
  // flag is passed as the driver's factory/quality selector without injecting
  // an EEGO-specific LUT from the app layer.
  display.displayGrayBuffer(false, nullptr, quality);
}

void HalDisplay::displayGrayBufferFastQuality() { display.displayGrayBuffer(false, nullptr, false); }

void HalDisplay::displayGrayBufferWindow(const uint16_t x, const uint16_t y, const uint16_t w, const uint16_t h,
                                         const bool quality, const bool fastQuality) {
  if (!display.displayGrayBufferWindow(x, y, w, h, false, nullptr, quality || fastQuality)) {
    display.displayGrayBuffer(false, nullptr, quality || fastQuality);
  }
}

void HalDisplay::displayGrayscaleBase(const RefreshMode fallback, const bool turnOffScreen) {
  display.displayGrayscaleBase(convertRefreshMode(fallback), turnOffScreen);
}

void HalDisplay::prepareQualityGrayscale() {
  // EEGO's UC8279C quality path is the controller's direct four-gray mode.
  // Selecting it here is required before the two rendered planes are copied;
  // merely calling prepareGrayscaleTarget() leaves FreeInkDisplay in the
  // overlay/Gray3 mode used by text anti-aliasing, so image quality requests
  // are interpreted as masks instead of absolute image planes.
  display.displayGrayscaleBase(freeink::GrayscaleMode::Direct, EInkDisplay::HALF_REFRESH, false);
}

void HalDisplay::prepareQualityGrayscaleWindow(const uint16_t x, const uint16_t y, const uint16_t w,
                                               const uint16_t h) {
  (void)x;
  (void)y;
  (void)w;
  (void)h;
  prepareQualityGrayscale();
}

bool HalDisplay::supportsWindowedQuality() const {
  // The EEGO window implementation is the retained Gray3 overlay path. HQ
  // images use the direct four-gray path above and must be sent as a complete
  // image, not mixed with the overlay window protocol.
  return false;
}

void HalDisplay::forceGrayWaveformVariant(const uint8_t variant) {
  BoardConfig::ACTIVE.displayControllerVariant = variant;
  INX_SERIAL.printf("[EEGO_A4][DISPLAY] waveform variant forced to 0x%02X\n", variant);
}

uint16_t HalDisplay::getDisplayWidth() const { return display.getDisplayWidth(); }
uint16_t HalDisplay::getDisplayHeight() const { return display.getDisplayHeight(); }
uint16_t HalDisplay::getDisplayWidthBytes() const { return display.getDisplayWidthBytes(); }
uint32_t HalDisplay::getBufferSize() const { return display.getBufferSize(); }

