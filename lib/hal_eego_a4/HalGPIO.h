#pragma once

// EEGO Reader A4 input/power HAL.  EEGO uses FreeInk's GSLX680 touch driver,
// three active-level-correct physical buttons, PCF8563 RTC and the profile's
// battery/power services.

#include <Arduino.h>
#include <InputManager.h>

#include "system/TouchGestureClassifier.h"

class HalGPIO {
 public:
  struct DateTime {
    uint16_t year = 0;
    uint8_t month = 0;
    uint8_t day = 0;
    uint8_t hour = 0;
    uint8_t minute = 0;
    uint8_t second = 0;
    uint8_t weekday = 0;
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

  // EEGO's screen key supports the same configurable single/double-tap
  // behavior as the X4 Pro home key.
  bool wasHomeKeyTapped() const { return homeKeyTapEvent; }
  bool wasHomeKeyDoubleTapped() const { return homeKeyDoubleTapEvent; }

  enum class TouchSwipe : uint8_t { None, Up, Down, Left, Right };
  TouchSwipe touchSwipe() const { return touchSwipeDirection; }
  bool touchSwipeStart(float& nx, float& ny) const;
  bool touchSwipeEnd(float& nx, float& ny) const;

  enum class MotionGesture : uint8_t { None, Previous, Next };
  MotionGesture readMotionGesture(uint8_t orientation, uint8_t mode, uint8_t sensitivity);

  void startDeepSleep();
  int getBatteryPercentage() const;
  bool isCharging() const;
  bool isUsbConnected() const;
  bool readDateTime(DateTime& outDateTime) const;
  bool writeDateTime(const DateTime& dateTime) const;
  bool syncRtcFromSystemTime() const;

  enum class WakeupReason { PowerButton, AfterFlash, AfterUSBPower, Other };
  WakeupReason getWakeupReason() const;
  bool getTemperatureAndHumidity(float& outTempC, float& outHumidityPct) const;

  static constexpr uint8_t BTN_BACK = 0;
  static constexpr uint8_t BTN_CONFIRM = 1;
  static constexpr uint8_t BTN_LEFT = 2;
  static constexpr uint8_t BTN_RIGHT = 3;
  static constexpr uint8_t BTN_UP = 4;
  static constexpr uint8_t BTN_DOWN = 5;
  static constexpr uint8_t BTN_POWER = 6;

 private:
  InputManager inputMgr;
  TouchGestureClassifier touchGesture;
  uint8_t touchPressedEvents = 0;
  uint8_t touchReleasedEvents = 0;
  TouchSwipe touchSwipeDirection = TouchSwipe::None;
  float touchSwipeStartNx = 0.0f;
  float touchSwipeStartNy = 0.0f;
  float touchSwipeEndNx = 0.0f;
  float touchSwipeEndNy = 0.0f;
  bool suppressTouchUntilRelease = false;
  bool touchSwipeLatchedDuringDisplay = false;
  mutable bool suppressPostSwipeTap = false;
  unsigned long swipeDetectedAtMs = 0;
  mutable unsigned long postSwipeDuplicateBlockedUntilMs = 0;
  mutable int batteryCachedPercent = 0;
  mutable unsigned long batteryLastPollMs = 0;
  static constexpr unsigned long BATTERY_POLL_MS = 1500;

  void serviceTouchGestures();
  void updateHomeKeyTapEvents();

  bool homeKeyTapEvent = false;
  bool homeKeyDoubleTapEvent = false;
  bool homeKeyTapPending = false;
  unsigned long homeKeyTapPendingAtMs = 0;
  static constexpr unsigned long HOME_DOUBLE_TAP_WINDOW_MS = 400;
};

extern HalGPIO gpio;

bool suppressBottomEdgeTap(float ny, unsigned long heldMs);

