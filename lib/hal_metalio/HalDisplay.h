#pragma once







#include <Arduino.h>
#include <EInkDisplay.h>

class HalDisplay {
 public:
  HalDisplay();
  ~HalDisplay();

  enum RefreshMode { FULL_REFRESH, HALF_REFRESH, FAST_REFRESH, STRONG_FAST_REFRESH, MANUAL_REFRESH };

  void begin();



  static constexpr uint16_t DISPLAY_WIDTH = 1216;
  static constexpr uint16_t DISPLAY_HEIGHT = 684;
  static constexpr uint16_t DISPLAY_WIDTH_BYTES = DISPLAY_WIDTH / 8;
  static constexpr uint32_t BUFFER_SIZE = DISPLAY_WIDTH_BYTES * DISPLAY_HEIGHT;

  void clearScreen(uint8_t color = 0xFF) const;
  void clearBothBuffers(uint8_t color = 0xFF) const;
  void finishPendingRefresh() const;
  void drawImage(const uint8_t* imageData, uint16_t x, uint16_t y, uint16_t w, uint16_t h,
                 bool fromProgmem = false) const;

  void displayBuffer(RefreshMode mode = FAST_REFRESH);
  void displayWindow(uint16_t x, uint16_t y, uint16_t w, uint16_t h, RefreshMode mode = FAST_REFRESH);
  void displayBufferAsync(RefreshMode mode = FAST_REFRESH);
  void serviceIdle();
  bool refreshBusy();
  void refreshDisplay(RefreshMode mode = FAST_REFRESH, bool turnOffScreen = false);
  void syncWriteBufferFromActive() const;
  void deepSleep();

  uint8_t* getFrameBuffer() const;

  void copyGrayscaleBuffers(const uint8_t* lsbBuffer, const uint8_t* msbBuffer);
  void copyGrayscaleLsbBuffers(const uint8_t* lsbBuffer);
  void copyGrayscaleMsbBuffers(const uint8_t* msbBuffer);
  void cleanupGrayscaleBuffers(const uint8_t* bwBuffer);
  void displayGrayBuffer(bool quality = false, bool trackForRevert = true);
  void displayGrayBufferWindow(uint16_t x, uint16_t y, uint16_t w, uint16_t h, bool quality = false,
                               bool fastQuality = false);
  bool supportsWindowedQuality() const;
  void displayGrayBufferFastQuality();
  void displayGrayscaleBase(RefreshMode fallback = HALF_REFRESH, bool turnOffScreen = false);
  void prepareQualityGrayscale();
  void prepareQualityGrayscaleWindow(uint16_t x, uint16_t y, uint16_t w, uint16_t h);
  void forceGrayWaveformVariant(uint8_t variant);
  void setTextAaAnimation(uint8_t mode, bool reverse = false);
  void setTextAaAnimationSpeed(uint8_t speed);
  bool supportsGray16Image() const;
  bool displayGray16Image(const uint8_t* levels, bool turnOffScreen = true, bool fast = false);
  bool displayGray16ImageWindow(const uint8_t* levels, uint16_t x, uint16_t y, uint16_t w, uint16_t h,
                                bool turnOffScreen = true, bool fast = false);
  bool setGray16Levels(const uint8_t (*paths)[3]);
  bool getGray16Levels(uint8_t (*paths)[3]) const;

  uint16_t getDisplayWidth() const;
  uint16_t getDisplayHeight() const;
  uint16_t getDisplayWidthBytes() const;
  uint32_t getBufferSize() const;

 private:
  EInkDisplay display;
  unsigned long asyncRefreshStartedAt = 0;
};
