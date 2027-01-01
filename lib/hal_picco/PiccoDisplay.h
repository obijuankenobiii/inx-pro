#pragma once

#include <Arduino.h>
#include <EInkDisplay.h>

#include "PiccoSsd2677Driver.h"
#include "PiccoSsd2677WindowedGray.h"

/**
 * Picco display adapter.
 *
 * This deliberately talks to FreeInkDisplay directly. The Picco has its own
 * SSD1677/SSD2677 panel selection and waveform path in the FreeInk SDK; it
 * must not inherit Sticky's custom LUT wrapper or Sticky's refresh policy.
 */
class PiccoDisplay final {
 public:
  using RefreshMode = EInkDisplay::RefreshMode;

  PiccoDisplay();

  void begin();
  void clearScreen(uint8_t color) const;
  void drawImage(const uint8_t* imageData, uint16_t x, uint16_t y, uint16_t w, uint16_t h,
                 bool fromProgmem) const;
  void displayBuffer(RefreshMode mode);
  void manualRefresh();
  void displayWindow(uint16_t x, uint16_t y, uint16_t w, uint16_t h);
  void displayBufferAsync(RefreshMode mode);
  void finishPendingRefresh() const;
  void serviceIdle();
  bool refreshBusy();
  void refreshDisplay(RefreshMode mode, bool turnOffScreen);
  void syncWriteBufferFromActive() const;
  void deepSleep();
  uint8_t* getFrameBuffer() const;
  void copyGrayscaleBuffers(const uint8_t* lsbBuffer, const uint8_t* msbBuffer);
  void copyGrayscaleLsbBuffers(const uint8_t* lsbBuffer);
  void copyGrayscaleMsbBuffers(const uint8_t* msbBuffer);
  void cleanupGrayscaleBuffers(const uint8_t* bwBuffer);
  void displayGrayBuffer(bool quality);
  void displayGrayBufferFastQuality();
  void displayGrayBufferWindow(uint16_t x, uint16_t y, uint16_t w, uint16_t h, bool quality, bool fastQuality);
  bool supportsWindowedGray() const;
  void displayGrayscaleBase(RefreshMode mode, bool turnOffScreen);
  void prepareQualityGrayscale();
  void prepareGrayscaleWindow(uint16_t x, uint16_t y, uint16_t w, uint16_t h);
  uint16_t getDisplayWidth() const;
  uint16_t getDisplayHeight() const;
  uint16_t getDisplayWidthBytes() const;
  uint32_t getBufferSize() const;

 private:
  EInkDisplay display;
  freeink::PiccoSsd2677Driver copiedDriver;
  PiccoSsd2677WindowedGray windowedGray;

  mutable bool writeBufferDirty_ = false;
  unsigned long lastDisplayMs_ = 0;
  unsigned long asyncRefreshStartedAt_ = 0;
  bool deferredDisplay_ = false;
  RefreshMode deferredDisplayMode_ = RefreshMode::FAST_REFRESH;
};
