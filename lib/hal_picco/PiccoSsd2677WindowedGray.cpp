#define private public
#include <EInkDisplay.h>
#undef private

#include "PiccoSsd2677WindowedGray.h"
#include "PiccoLuts.h"

#include <BoardConfig.h>
#include <esp_heap_caps.h>

#include <algorithm>
#include <cstring>

#define private public
#include "../../freeink-sdk/libs/display/FreeInkDisplay/src/driver/Ssd2677Driver.h"
#undef private
#include "../../freeink-sdk/libs/display/FreeInkDisplay/src/lut/Ssd2677Luts.h"

namespace {
constexpr uint8_t kPanelWindow = 0x83;
constexpr uint8_t kData = 0x10;
constexpr uint8_t kLut = 0x20;
constexpr uint8_t kPowerOn = 0x04;
constexpr uint8_t kRefresh = 0x12;
constexpr uint16_t kGateOffset = 0x00C8;
constexpr uint16_t kLutLength = 535;

inline void packPixels(const uint8_t msb, const uint8_t lsb, uint8_t* out) {
  uint16_t packed = 0;
  for (int bit = 7; bit >= 0; --bit) {
    packed = static_cast<uint16_t>((packed << 2) | (((msb >> bit) & 1u) << 1) | ((lsb >> bit) & 1u));
  }
  out[0] = static_cast<uint8_t>(packed >> 8);
  out[1] = static_cast<uint8_t>(packed);
}
}

PiccoSsd2677WindowedGray::PiccoSsd2677WindowedGray(freeink::FreeInkDisplay& display) : _display(display) {}

PiccoSsd2677WindowedGray::~PiccoSsd2677WindowedGray() {
  finishRefresh();
  if (_lsb) heap_caps_free(_lsb);
  if (_msb) heap_caps_free(_msb);
}

bool PiccoSsd2677WindowedGray::supports() const {
  return BoardConfig::ACTIVE.board == BoardConfig::Board::Picco && _display.getControllerName() != nullptr &&
         std::strcmp(_display.getControllerName(), "SSD2677") == 0;
}

void PiccoSsd2677WindowedGray::installDriver(freeink::PiccoSsd2677Driver& driver) {
  if (!supports()) return;
  _display._driver = &driver;
  driver.begin(_display._bus);
}

bool PiccoSsd2677WindowedGray::supportsAsyncRefresh() const {
  return supports() && _display._driver != nullptr && _display.frameBuffer != nullptr;
}

bool PiccoSsd2677WindowedGray::startRefresh(const EInkDisplay::RefreshMode mode) {
  if (!supportsAsyncRefresh()) return false;
  // The known-good driver finishes any refresh started through the facade
  // before loading the next frame. The local copy must drain that state too;
  // otherwise a fallback/vendor refresh can still own the SPI bus here.
  _display.syncPendingAsync();
  if (_bwRefreshPending) finishRefresh();

  auto* driver = static_cast<freeink::PiccoSsd2677Driver*>(_display._driver);
  const uint8_t* frame = _display.frameBuffer;
  if (!driver || !frame) return false;

  _display.cancelGrayscalePass();
  _display._grayscaleMode = freeink::GrayscaleMode::Overlay;
  _display._grayRows[0] = _display._grayRows[1] = 0;
  _display._grayPassFailed = false;
  _display._shadowValid = false;
  _display._inversionDirty = false;

  const EInkDisplay::RefreshMode effectiveMode =
      driver->_needsInitialFull ? EInkDisplay::RefreshMode::FULL_REFRESH : mode;
  driver->sendPacked(_display._bus, driver->_old, frame);
  _display._bus.cmd(kLut);
  _display._bus.data(effectiveMode == EInkDisplay::RefreshMode::FAST_REFRESH ? lut_picco_se0400_fast
                                                                                : lut_picco_se0400_full,
                    kLutLength);
  driver->powerOn(_display._bus);
  _display._bus.cmd(kRefresh);
  _display._bus.data(0x00);

#ifndef EINK_DISPLAY_SINGLE_BUFFER_MODE
  _display.swapBuffers();
#endif
  _bwFrame = frame;
  _bwRefreshStartedAt = millis();
  _bwRefreshPending = true;
  driver->_needsInitialFull = false;
  return true;
}

void PiccoSsd2677WindowedGray::finishRefresh() {
  if (!_bwRefreshPending) return;
  auto* driver = static_cast<freeink::PiccoSsd2677Driver*>(_display._driver);
  if (!driver) {
    _bwRefreshPending = false;
    _bwFrame = nullptr;
    return;
  }

  const bool settled = millis() - _bwRefreshStartedAt >= 30 && !_display._bus.isBusy();
  if (!settled) _display._bus.waitRefreshComplete("refresh");
  if (driver->_old && _bwFrame) memcpy(driver->_old, _bwFrame, _display.getBufferSize());
  _bwRefreshPending = false;
  _bwRefreshStartedAt = 0;
  _bwFrame = nullptr;
}

bool PiccoSsd2677WindowedGray::refreshBusy() const {
  return _bwRefreshPending && _display._bus.isBusy();
}

void PiccoSsd2677WindowedGray::powerOffBetweenFrames() {
  finishRefresh();
  auto* driver = static_cast<freeink::PiccoSsd2677Driver*>(_display._driver);
  if (driver) driver->powerOffBetweenFrames(_display._bus);
}

bool PiccoSsd2677WindowedGray::beginGrayscale(const freeink::GrayscaleMode mode,
                                              const EInkDisplay::RefreshMode fallback) {
  if (!supports()) return false;
  _display.syncPendingAsync();
  finishRefresh();
  auto* driver = static_cast<freeink::PiccoSsd2677Driver*>(_display._driver);
  if (!driver) return false;

  driver->_absoluteGray = mode == freeink::GrayscaleMode::Absolute;
  if (driver->_absoluteGray) {
    if (!driver->_old || !driver->ensureLsb()) {
      if (!startRefresh(EInkDisplay::FULL_REFRESH)) return false;
      finishRefresh();
      driver->_absoluteGray = true;
    }
  } else {
    if (fallback == EInkDisplay::RefreshMode::FAST_REFRESH && !driver->_needsInitialFull && driver->_old) {
      const uint32_t size = _display.getBufferSize();
      for (uint32_t i = 0; i < size; ++i) driver->_old[i] |= static_cast<uint8_t>(~_display.frameBuffer[i]);
    }
    if (!startRefresh(fallback)) return false;
    finishRefresh();
  }
  _display._grayscaleMode = mode;
  _display._grayRows[0] = _display._grayRows[1] = 0;
  _display._grayPassFailed = false;
  _display._shadowValid = false;
  return true;
}

bool PiccoSsd2677WindowedGray::displayGrayscaleBuffer() {
  if (!supports()) return false;
  _display.syncPendingAsync();
  finishRefresh();
  auto* driver = static_cast<freeink::PiccoSsd2677Driver*>(_display._driver);
  if (!driver) return false;

  // Match FreeInkDisplay::displayGrayBuffer's guard behavior before running
  // the driver-local equivalent. A failed or incomplete pass must not send
  // stale planes to the panel.
  if (_display._inverted || _display._grayPassFailed) return false;
  if (_display._grayscaleMode != freeink::GrayscaleMode::Overlay &&
      (_display._grayRows[0] != _display.getDisplayHeight() ||
       _display._grayRows[1] != _display.getDisplayHeight())) {
    _display.cancelGrayscalePass();
    return false;
  }

  // The vendored Picco implementation falls back to its own full-frame
  // display when the grayscale planes were not staged. Keep that fallback on
  // the local path so it retains the same no-power-off behavior.
  if (!driver->_lsb) {
    if (!startRefresh(EInkDisplay::FULL_REFRESH)) return false;
    finishRefresh();
    return true;
  }

  if (driver->_absoluteGray) {
    driver->_absoluteGray = false;
    if (!driver->_old) return false;
    driver->powerOn(_display._bus);
    driver->sendPacked(_display._bus, driver->_old, driver->_lsb);
    driver->refreshWith(_display._bus, lut_picco_se0400_image, false);
    driver->_needsInitialFull = true;
  } else {
    driver->refreshWith(_display._bus, lut_picco_se0400_gray, false);
  }
  _display._shadowValid = false;
  _display._redRamSynced = false;
  if (_display._grayscaleMode != freeink::GrayscaleMode::Overlay) _display.cancelGrayscalePass();
  return true;
}

bool PiccoSsd2677WindowedGray::ensureBuffers(const size_t bytes) {
  if (_lsb && _msb && _bufferBytes >= bytes) return true;
  if (_lsb) {
    heap_caps_free(_lsb);
    _lsb = nullptr;
  }
  if (_msb) {
    heap_caps_free(_msb);
    _msb = nullptr;
  }
  _bufferBytes = 0;
  if (!_lsb) _lsb = static_cast<uint8_t*>(heap_caps_malloc(bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
  if (!_msb) _msb = static_cast<uint8_t*>(heap_caps_malloc(bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
  if (_lsb && _msb) {
    _bufferBytes = bytes;
    return true;
  }
  if (_lsb) {
    heap_caps_free(_lsb);
    _lsb = nullptr;
  }
  if (_msb) {
    heap_caps_free(_msb);
    _msb = nullptr;
  }
  return false;
}

void PiccoSsd2677WindowedGray::prepare(const uint16_t x, const uint16_t y, const uint16_t w, const uint16_t h) {
  _armed = false;
  _completedWindow = false;
  if (!supports() || !w || !h || x >= _display.getDisplayWidth() || y >= _display.getDisplayHeight()) return;

  const uint16_t endX = static_cast<uint16_t>(std::min<uint32_t>(_display.getDisplayWidth(),
                                                                  static_cast<uint32_t>(x) + w));
  const uint16_t endY = static_cast<uint16_t>(std::min<uint32_t>(_display.getDisplayHeight(),
                                                                  static_cast<uint32_t>(y) + h));
  const uint16_t alignedX = static_cast<uint16_t>(x & ~7u);
  const uint16_t alignedEndX = static_cast<uint16_t>((static_cast<uint32_t>(endX) + 7u) & ~7u);
  if (alignedEndX > _display.getDisplayWidth() || endY <= y) return;

  _windowX = alignedX;
  _windowY = y;
  _windowW = static_cast<uint16_t>(alignedEndX - alignedX);
  _windowH = static_cast<uint16_t>(endY - y);
  _rowBytes = static_cast<uint16_t>(_windowW / 8);




  if (!_rowBytes || !_windowH || !ensureBuffers(_display.getBufferSize())) return;

  _display.syncPendingAsync();
  _armed = true;
  Serial.printf("[PICCO][HQ-WINDOW] arm x=%u y=%u w=%u h=%u bytes=%u\n", _windowX, _windowY, _windowW, _windowH,
                static_cast<unsigned>(_rowBytes * _windowH));
}

void PiccoSsd2677WindowedGray::copyLsb(const uint8_t* plane) {
  if (!_armed || !plane) return;
  memcpy(_lsb, plane, _display.getBufferSize());
}

void PiccoSsd2677WindowedGray::copyMsb(const uint8_t* plane) {
  if (!_armed || !plane) return;
  memcpy(_msb, plane, _display.getBufferSize());
}

void PiccoSsd2677WindowedGray::setPartialWindow() {
  const uint16_t xEnd = static_cast<uint16_t>(_windowX + _windowW - 1);
  const uint16_t yStart = static_cast<uint16_t>(kGateOffset + _windowY);
  const uint16_t yEnd = static_cast<uint16_t>(yStart + _windowH - 1);
  const uint8_t data[9] = {
      static_cast<uint8_t>(_windowX >> 8), static_cast<uint8_t>(_windowX),
      static_cast<uint8_t>(xEnd >> 8), static_cast<uint8_t>(xEnd),
      static_cast<uint8_t>(yStart >> 8), static_cast<uint8_t>(yStart),
      static_cast<uint8_t>(yEnd >> 8), static_cast<uint8_t>(yEnd), 0x01};
  _display._bus.cmd(kPanelWindow);
  _display._bus.data(data, sizeof(data));
}

void PiccoSsd2677WindowedGray::restoreFullWindow() {


  static constexpr uint8_t fullWindow[9] = {0x00, 0x00, 0x03, 0x1F, 0x00, 0xC8, 0x02, 0xA8, 0x01};
  _display._bus.cmd(kPanelWindow);
  _display._bus.data(fullWindow, sizeof(fullWindow));
}

void PiccoSsd2677WindowedGray::writePackedWindow() {
  static uint8_t chunk[1024];
  _display._bus.cmd(kData);
  auto transaction = _display._bus.beginTxn();
  uint16_t used = 0;
  const uint16_t fullRowBytes = _display.getDisplayWidthBytes();
  const uint16_t fullHeight = _display.getDisplayHeight();
  for (uint16_t row = 0; row < fullHeight; ++row) {
    const uint8_t* msb = _msb + static_cast<size_t>(row) * fullRowBytes;
    const uint8_t* lsb = _lsb + static_cast<size_t>(row) * fullRowBytes;
    for (uint16_t column = 0; column < fullRowBytes; ++column) {
      packPixels(msb[column], lsb[column], &chunk[used]);
      used = static_cast<uint16_t>(used + 2);
      if (used == sizeof(chunk)) {
        transaction.writeBytes(chunk, used);
        used = 0;
      }
    }
  }
  if (used) transaction.writeBytes(chunk, used);
}

void PiccoSsd2677WindowedGray::uploadImageLut(const bool fastQuality) {
  _display._bus.cmd(kLut);
  _display._bus.data(fastQuality ? picco_se0400_image_fast_lut.data() : picco_se0400_image_lut, kLutLength);
}

void PiccoSsd2677WindowedGray::finishDriverState() {
  auto* driver = static_cast<freeink::PiccoSsd2677Driver*>(_display._driver);
  if (driver) {
    driver->_needsPowerOn = false;
    driver->_needsInitialFull = true;
    driver->_absoluteGray = false;
  }
  _display._shadowValid = false;
  _display._redRamSynced = false;
}

bool PiccoSsd2677WindowedGray::takeCompletedWindow() {
  const bool completed = _completedWindow;
  _completedWindow = false;
  return completed;
}

void PiccoSsd2677WindowedGray::syncDualBufferBaseline() {
#ifndef EINK_DISPLAY_SINGLE_BUFFER_MODE




  if (_display.frameBuffer && _display.frameBufferActive && _display.bufferSize) {
    memcpy(_display.frameBufferActive, _display.frameBuffer, _display.bufferSize);
    Serial.printf("[PICCO][HQ-WINDOW] dual-buffer baseline synced bytes=%u\n",
                  static_cast<unsigned>(_display.bufferSize));
  }
#endif
}

bool PiccoSsd2677WindowedGray::displayWindow(const uint16_t x, const uint16_t y, const uint16_t w,
                                             const uint16_t h, const bool fastQuality) {
  if (!_armed || x != _windowX || y != _windowY || w != _windowW || h != _windowH) {
    _armed = false;
    return false;
  }

  const unsigned long startedAt = millis();
  _display.syncPendingAsync();
  const unsigned long syncMs = millis() - startedAt;





  restoreFullWindow();
  const unsigned long fullWindowMs = millis() - startedAt - syncMs;
  writePackedWindow();
  const unsigned long ramStageMs = millis() - startedAt - syncMs - fullWindowMs;
  setPartialWindow();
  const unsigned long partialWindowMs = millis() - startedAt - syncMs - fullWindowMs - ramStageMs;


  uploadImageLut(fastQuality);
  const unsigned long lutMs = millis() - startedAt - syncMs - fullWindowMs - ramStageMs - partialWindowMs;
  _display._bus.cmd(kPowerOn);
  _display._bus.data(0x00);
  _display._bus.waitBusy("picco_gray_window_power_on");
  const unsigned long powerOnMs = millis() - startedAt - syncMs - fullWindowMs - ramStageMs - partialWindowMs - lutMs;
  _display._bus.cmd(kRefresh);
  _display._bus.data(0x00);
  _display._bus.waitRefreshComplete("picco_gray_window");
  const unsigned long refreshMs = millis() - startedAt - syncMs - fullWindowMs - ramStageMs - partialWindowMs - lutMs - powerOnMs;
  restoreFullWindow();
  finishDriverState();
  const unsigned long finishMs = millis() - startedAt - syncMs - fullWindowMs - ramStageMs - partialWindowMs - lutMs - powerOnMs - refreshMs;
  _armed = false;
  _completedWindow = true;
  Serial.printf("[PICCO][HQ-WINDOW] refresh window x=%u y=%u w=%u h=%u full-stage=%ux%u bytes=%u\n", x, y, w, h,
                _display.getDisplayWidth(), _display.getDisplayHeight(), static_cast<unsigned>(_display.getBufferSize()));
  INX_SERIAL.printf(
      "[PICCO][HQ-TIMING] window fast=%d sync=%lu ms full_window=%lu ms ram_stage=%lu ms partial_window=%lu ms lut=%lu ms power_on=%lu ms refresh=%lu ms finish=%lu ms total=%lu ms\n",
      fastQuality ? 1 : 0, syncMs, fullWindowMs, ramStageMs, partialWindowMs, lutMs, powerOnMs, refreshMs, finishMs,
      millis() - startedAt);
  return true;
}
