#pragma once

#include <Arduino.h>
#include <EInkDisplay.h>

#define private public
#include "PiccoSsd2677Driver.h"
#undef private


class PiccoSsd2677WindowedGray {
 public:
  explicit PiccoSsd2677WindowedGray(freeink::FreeInkDisplay& display);
  ~PiccoSsd2677WindowedGray();

  bool supports() const;
  void installDriver(freeink::PiccoSsd2677Driver& driver);
  bool supportsAsyncRefresh() const;
  bool startRefresh(EInkDisplay::RefreshMode mode);
  void finishRefresh();
  bool isRefreshPending() const { return _bwRefreshPending; }
  bool refreshBusy() const;
  void powerOffBetweenFrames();
  bool beginGrayscale(freeink::GrayscaleMode mode, EInkDisplay::RefreshMode fallback);
  bool displayGrayscaleBuffer();
  void prepare(uint16_t x, uint16_t y, uint16_t w, uint16_t h);
  void copyLsb(const uint8_t* plane);
  void copyMsb(const uint8_t* plane);
  bool displayWindow(uint16_t x, uint16_t y, uint16_t w, uint16_t h, bool fastQuality);
  bool takeCompletedWindow();
  void syncDualBufferBaseline();
  bool isArmed() const { return _armed; }

 private:
  bool ensureBuffers(size_t bytes);
  void setPartialWindow();
  void restoreFullWindow();
  void writePackedWindow();
  void uploadImageLut(bool fastQuality);
  void finishDriverState();

  freeink::FreeInkDisplay& _display;
  uint16_t _windowX = 0;
  uint16_t _windowY = 0;
  uint16_t _windowW = 0;
  uint16_t _windowH = 0;
  uint16_t _rowBytes = 0;
  size_t _bufferBytes = 0;
  uint8_t* _lsb = nullptr;
  uint8_t* _msb = nullptr;
  bool _armed = false;
  bool _completedWindow = false;
  bool _bwRefreshPending = false;
  unsigned long _bwRefreshStartedAt = 0;
  const uint8_t* _bwFrame = nullptr;
};
