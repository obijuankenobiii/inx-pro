#pragma once























#include <BoardConfig.h>

#include "../../freeink-sdk/libs/display/FreeInkDisplay/src/driver/PanelDriver.h"
#include "../../freeink-sdk/libs/display/FreeInkDisplay/src/driver/X4ProTextAa.h"

namespace freeink {

class PiccoSsd2677Driver : public PanelDriver {
 public:
  const char* controllerName() const override { return "SSD2677"; }
  uint32_t spiHz() const override;
  BusyPolarity busyPolarity() const override {
    return BoardConfig::ACTIVE.board == BoardConfig::Board::Sticky ? BusyPolarity::ActiveLowReady
                                                                   : BusyPolarity::ActiveLow;
  }
  PanelGeometry geometry() const override;

  void begin(EpdBus& bus) override;
  void deepSleep(EpdBus& bus) override;
  void powerOffBetweenFrames(EpdBus& bus) override;
  void display(EpdBus& bus, const uint8_t* fb, const uint8_t* prev, RefreshMode mode, bool turnOff) override;
  bool displayStart(EpdBus& bus, const uint8_t* fb, const uint8_t* prev, RefreshMode mode, bool turnOff) override;
  void displayFinish(EpdBus& bus, const uint8_t* fb) override;
  bool supportsAsyncDisplay() const override { return BoardConfig::ACTIVE.board == BoardConfig::Board::Picco; }
  void setReaderRefresh(bool reading) override { _readerRefresh = reading; }




  GrayscaleCapabilities grayscaleCapabilities(GrayscaleMode mode = GrayscaleMode::Overlay) const override {
    if (mode == GrayscaleMode::Overlay && _readerRefresh && _textAa.ready())
      return {GrayscaleEncoding::OverlayMasks, GrayscaleBase::Combined, false, false, false};
    if (mode == GrayscaleMode::Overlay)
      return {GrayscaleEncoding::OverlayMasks, GrayscaleBase::Separate, false, false, false};
    if (mode == GrayscaleMode::Absolute)
      return {GrayscaleEncoding::AbsolutePlanes, GrayscaleBase::Combined, false, false, false};
    return {};
  }
  void requestResync(uint8_t) override {
    _textAa.invalidate();
    _absoluteGray = false;
    _grayPending = false;
    _needsInitialFull = true;
  }
  void beginGrayscale(EpdBus& bus, const uint8_t* fb, GrayscaleMode mode, RefreshMode fallback, bool turnOff) override;
  void copyGrayscaleLsb(EpdBus& bus, const uint8_t* lsb) override;
  void copyGrayscaleMsb(EpdBus& bus, const uint8_t* msb) override;
  void displayGray(EpdBus& bus, const uint8_t* fb, bool turnOff, const unsigned char* lut, bool factoryMode) override;
  void cleanupGrayscaleBuffers(EpdBus& bus, const uint8_t* bw) override;

 private:
  void initPanel(EpdBus& bus);
  void latchOtpWaveform(EpdBus& bus, uint8_t code);
  void sendPacked(EpdBus& bus, const uint8_t* hi, const uint8_t* lo, bool exclusive = false);
  bool ensureLsb();
  void powerOn(EpdBus& bus);
  void powerAndRefresh(EpdBus& bus, bool turnOff);
  void refreshWith(EpdBus& bus, const unsigned char* lut, bool turnOff);
  void startRefresh(EpdBus& bus, const unsigned char* lut, bool turnOff);
  void finishRefresh(EpdBus& bus, const uint8_t* fb);

  bool _needsPowerOn = true;
  bool _needsInitialFull = true;
  uint8_t _latchedWaveform = 0;
  bool _absoluteGray = false;
  bool _readerRefresh = false;
  bool _afterReader = false;
  bool _grayPending = false;
  bool _grayMaskReady = false;
  X4ProTextAa _textAa;
  uint8_t* _lsb = nullptr;
  uint8_t* _old = nullptr;

  bool _pendingRefresh = false;
  bool _pendingTurnOff = false;
  unsigned long _pendingRefreshStartedAt = 0;
};

PanelDriver& piccoSsd2677Driver();

}

