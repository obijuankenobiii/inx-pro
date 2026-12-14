#pragma once

// Metalio E-Ink4 Plus input/power HAL.  The Plus has FT6336U touch, TCA9555
// bezel/power keys, SC7A20H motion sensing, BQ27220/PCF8563 and S31 power
// switching.  Board-specific electrical setup remains in the FreeInk SDK;
// this class only adapts it to the application HAL.

#include <Arduino.h>
#include <InputManager.h>
#include "system/TouchGestureClassifier.h"

class HalGPIO {
 public:
  struct DateTime {
    uint16_t year = 0; uint8_t month = 0; uint8_t day = 0;
    uint8_t hour = 0; uint8_t minute = 0; uint8_t second = 0; uint8_t weekday = 0;
  };
  HalGPIO() = default;

  void begin();
  void updateDuringDisplay();
  void update();
  void injectOneShotPress(uint8_t buttonIndex);
  bool isPressed(uint8_t buttonIndex) const;
  bool wasPressed(uint8_t buttonIndex) const;
  bool wasAnyPressed() const;
  bool wasReleased(uint8_t buttonIndex) const;
  bool wasAnyReleased() const;
  unsigned long getHeldTime() const;
  void discardTouchSwipe();
  void ignoreCurrentTouchUntilRelease();

  bool hasTouch() const;
  bool isTouchPressed() const;
  bool wasTouchPressedAt(float& nx, float& ny) const;
  bool isTouchHeldAt(float& nx, float& ny) const;
  bool wasTouchActivity() const;
  bool wasTouchTap(float& nx, float& ny) const;
  unsigned long lastTouchHeldMs() const;
  /** One-shot release edge for Metalio's bezel HOME/AI key. */
  bool wasHomeKeyTapped() const;
  /** Rightmost capacitive bezel key only; excludes the side volume-down key. */
  bool isFrontRightPressed() const;
  bool isVolumeUpPressed() const;
  bool isVolumeDownPressed() const;

  enum class TouchSwipe : uint8_t { None, Up, Down, Left, Right };
  TouchSwipe touchSwipe() const { return touchSwipeDirection; }
  bool touchSwipeStart(float& nx, float& ny) const;
  enum class MotionGesture : uint8_t { None, Previous, Next };
  MotionGesture readMotionGesture(uint8_t orientation, uint8_t mode, uint8_t sensitivity);

  void startDeepSleep();
  /** Turn off the board rails using the vendor hard power-off pulse sequence. */
  void startPowerOff();
  int getBatteryPercentage() const;
  bool isCharging() const;
  bool isUsbConnected() const;
  bool isUsbSerialConnected() const;
  bool readDateTime(DateTime& out) const;
  bool writeDateTime(const DateTime& dateTime) const;
  bool syncRtcFromSystemTime() const;

  enum class WakeupReason { PowerButton, AfterFlash, AfterUSBPower, Other };
  WakeupReason getWakeupReason() const;
  bool getTemperatureAndHumidity(float& outTempC, float& outHumidityPct) const;

  static constexpr uint8_t BTN_BACK = 0, BTN_CONFIRM = 1, BTN_LEFT = 2, BTN_RIGHT = 3;
  static constexpr uint8_t BTN_UP = 4, BTN_DOWN = 5, BTN_POWER = 6, BTN_AI = 7, BTN_SIDE = 8;

 private:
  InputManager inputMgr;
  TouchGestureClassifier touchGesture;
  uint8_t touchPressedEvents = 0, touchReleasedEvents = 0;
  TouchSwipe touchSwipeDirection = TouchSwipe::None;
  float touchSwipeStartNx = 0.0f, touchSwipeStartNy = 0.0f;
  bool suppressTouchUntilRelease = false;
  bool touchSwipeLatchedDuringDisplay = false;
  bool sideButtonPressed = false;
  bool sideButtonPressedEvent = false;
  bool sideButtonReleasedEvent = false;
  unsigned long sideButtonPressAtMs = 0;
  unsigned long sideButtonHeldMs = 0;
  mutable int batteryCachedPercent = 0;
  mutable unsigned long batteryLastPollMs = 0;
  mutable bool usbPowerCached = false;
  mutable bool usbPowerCacheValid = false;
  mutable unsigned long usbPowerSampledAtMs = 0;
  mutable unsigned long usbPowerRetryAfterMs = 0;
  bool motionSensorInitialized = false, motionGestureInProgress = false;
  unsigned long motionLastPollMs = 0, motionSensorStartedMs = 0, motionLastGestureMs = 0;
  void serviceTouchGestures();
  void updateSideButton();
};

extern HalGPIO gpio;
bool suppressBottomEdgeTap(float ny, unsigned long heldMs);
