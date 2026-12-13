#include "HalGPIO.h"

#include <BatteryMonitor.h>
#include <BoardConfig.h>
#include <PowerManager.h>
#include <Rtc.h>
#include <driver/gpio.h>
#include <esp_sleep.h>
#include <esp_system.h>

#include <cmath>

#include "state/SystemSetting.h"

namespace {

uint8_t weekdayFromCalendarDate(const uint16_t year, const uint8_t month, const uint8_t day) {
  if (year < 1900 || month < 1 || month > 12 || day < 1 || day > 31) return 0;
  static constexpr uint8_t offsets[] = {0, 3, 2, 5, 0, 3, 5, 1, 4, 6, 2, 4};
  uint16_t adjustedYear = year;
  if (month < 3) --adjustedYear;
  const uint8_t sundayZero = static_cast<uint8_t>(
      (adjustedYear + adjustedYear / 4 - adjustedYear / 100 + adjustedYear / 400 + offsets[month - 1] + day) % 7);
  return static_cast<uint8_t>(sundayZero == 0 ? 7 : sundayZero);
}

}  // namespace

void HalGPIO::begin() {
  INX_SERIAL.begin(115200);
  INX_SERIAL.printf("[EEGO_A4][BOOT] reset_reason=%d\n", static_cast<int>(esp_reset_reason()));
  BoardConfig::holdPowerRails();
  inputMgr.begin();
  INX_SERIAL.printf("[EEGO_A4][INPUT] touch=%d ranges=x:%u..%u y:%u..%u\n", inputMgr.hasTouch() ? 1 : 0,
                    BoardConfig::ACTIVE.touch.rawMinX, BoardConfig::ACTIVE.touch.rawMaxX,
                    BoardConfig::ACTIVE.touch.rawMinY, BoardConfig::ACTIVE.touch.rawMaxY);
}

void HalGPIO::serviceTouchGestures() {
  touchPressedEvents = 0;
  touchReleasedEvents = 0;
  touchSwipeDirection = TouchSwipe::None;
  touchSwipeStartNx = 0.0f;
  touchSwipeStartNy = 0.0f;
  touchSwipeEndNx = 0.0f;
  touchSwipeEndNy = 0.0f;
  if (suppressTouchUntilRelease) {
    if (!inputMgr.isTouchPressed()) suppressTouchUntilRelease = false;
    return;
  }
  if (!inputMgr.hasTouch()) return;

  float sx = 0.0f, sy = 0.0f, ex = 0.0f, ey = 0.0f;
  if (!touchGesture.wasSwipe(sx, sy, ex, ey)) return;
  touchSwipeStartNx = sx;
  touchSwipeStartNy = sy;
  touchSwipeEndNx = ex;
  touchSwipeEndNy = ey;
  suppressPostSwipeTap = true;
  swipeDetectedAtMs = millis();
  const float dx = ex - sx;
  const float dy = ey - sy;
  if (std::fabs(dy) > std::fabs(dx)) {
    touchSwipeDirection = dy < 0.0f ? TouchSwipe::Up : TouchSwipe::Down;
    INX_SERIAL.printf("[EEGO_A4][TOUCH] SWIPE %s\n", dy < 0.0f ? "up" : "down");
  } else {
    touchSwipeDirection = dx < 0.0f ? TouchSwipe::Left : TouchSwipe::Right;
    INX_SERIAL.printf("[EEGO_A4][TOUCH] SWIPE %s\n", dx < 0.0f ? "left" : "right");
  }
}

void HalGPIO::updateHomeKeyTapEvents() {
  homeKeyTapEvent = false;
  homeKeyDoubleTapEvent = false;

  const bool rawTap = inputMgr.wasHomeKeyTapped();
  if (SETTINGS.x4proHomeDoubleTap == SystemSetting::X4PRO_HOME_DOUBLE_TAP_NONE) {
    homeKeyTapPending = false;
    homeKeyTapEvent = rawTap;
    return;
  }

  const unsigned long now = millis();
  if (rawTap) {
    if (homeKeyTapPending && now - homeKeyTapPendingAtMs <= HOME_DOUBLE_TAP_WINDOW_MS) {
      homeKeyTapPending = false;
      homeKeyDoubleTapEvent = true;
      INX_SERIAL.printf("[%lu] [INPUT][HOME] EEGO double tap\n", now);
    } else {
      homeKeyTapPending = true;
      homeKeyTapPendingAtMs = now;
    }
  }

  if (homeKeyTapPending && now - homeKeyTapPendingAtMs > HOME_DOUBLE_TAP_WINDOW_MS) {
    homeKeyTapPending = false;
    homeKeyTapEvent = true;
  }
}

void HalGPIO::update() {
  if (touchSwipeLatchedDuringDisplay) {
    touchSwipeLatchedDuringDisplay = false;
    return;
  }
  inputMgr.update();
  updateHomeKeyTapEvents();
  const auto& touch = BoardConfig::ACTIVE.touch;
  touchGesture.update(inputMgr, touch.rawMaxX - touch.rawMinX, touch.rawMaxY - touch.rawMinY);
  serviceTouchGestures();

  // serviceTouchGestures() resets the synthesized edge latches at its start,
  // so publish the GSLX680 screen-key mapping after it has finished. This
  // keeps the configured Back action visible to every activity for this loop.
  if (SETTINGS.x4proHomeButton == SystemSetting::X4PRO_HOME_BUTTON_BACK &&
      ((SETTINGS.x4proHomeDoubleTap == SystemSetting::X4PRO_HOME_DOUBLE_TAP_NONE &&
        inputMgr.wasHomeKeyPressed()) || homeKeyTapEvent)) {
    touchPressedEvents |= static_cast<uint8_t>(1u << BTN_BACK);
  }
  if (SETTINGS.x4proHomeButton == SystemSetting::X4PRO_HOME_BUTTON_BACK &&
      ((SETTINGS.x4proHomeDoubleTap == SystemSetting::X4PRO_HOME_DOUBLE_TAP_NONE &&
        inputMgr.wasHomeKeyTapped()) || homeKeyTapEvent)) {
    touchReleasedEvents |= static_cast<uint8_t>(1u << BTN_BACK);
    INX_SERIAL.println("[EEGO_A4][INPUT] screen back tapped");
  }
}

void HalGPIO::updateDuringDisplay() {
  if (touchSwipeLatchedDuringDisplay) return;
  update();
  touchSwipeLatchedDuringDisplay = touchSwipeDirection != TouchSwipe::None;
}

bool HalGPIO::hasTouch() const { return inputMgr.hasTouch(); }
bool HalGPIO::isTouchPressed() const { return inputMgr.isTouchPressed(); }
bool HalGPIO::wasTouchPressedAt(float& nx, float& ny) const { return inputMgr.wasTouchPressedAt(nx, ny); }
bool HalGPIO::isTouchHeldAt(float& nx, float& ny) const { return inputMgr.isTouchHeldAt(nx, ny); }
bool HalGPIO::wasTouchActivity() const { return inputMgr.wasTouchActivity(); }
unsigned long HalGPIO::lastTouchHeldMs() const { return inputMgr.lastTouchHeldMs(); }

bool HalGPIO::wasTouchTap(float& nx, float& ny) const {
  if (suppressTouchUntilRelease || inputMgr.isTouchPressed() || !inputMgr.wasTouchReleased()) return false;
  const bool tapped = touchGesture.wasTap(nx, ny);
  if (!tapped) return false;
  const unsigned long now = millis();
  const unsigned long heldMs = inputMgr.lastTouchHeldMs();
  const bool sameStart = std::fabs(nx - touchSwipeStartNx) <= 0.05f && std::fabs(ny - touchSwipeStartNy) <= 0.05f;
  if (heldMs <= 300 && suppressPostSwipeTap && now - swipeDetectedAtMs <= 3000 && sameStart) {
    suppressPostSwipeTap = false;
    postSwipeDuplicateBlockedUntilMs = now + 500;
    return false;
  }
  if (heldMs <= 300 && now < postSwipeDuplicateBlockedUntilMs) return false;
  suppressPostSwipeTap = false;
  return true;
}

bool HalGPIO::touchSwipeStart(float& nx, float& ny) const {
  if (touchSwipeDirection == TouchSwipe::None) return false;
  nx = touchSwipeStartNx;
  ny = touchSwipeStartNy;
  return true;
}

bool HalGPIO::touchSwipeEnd(float& nx, float& ny) const {
  if (touchSwipeDirection == TouchSwipe::None) return false;
  nx = touchSwipeEndNx;
  ny = touchSwipeEndNy;
  return true;
}

void HalGPIO::injectOneShotPress(uint8_t) {}
bool HalGPIO::isPressed(uint8_t i) const { return inputMgr.isPressed(i); }
bool HalGPIO::wasPressed(uint8_t i) const { return inputMgr.wasPressed(i) || ((touchPressedEvents >> i) & 1); }
bool HalGPIO::wasAnyPressed() const { return inputMgr.wasAnyPressed() || touchPressedEvents != 0; }
bool HalGPIO::wasReleased(uint8_t i) const { return inputMgr.wasReleased(i) || ((touchReleasedEvents >> i) & 1); }
bool HalGPIO::wasAnyReleased() const { return inputMgr.wasAnyReleased() || touchReleasedEvents != 0; }
unsigned long HalGPIO::getHeldTime() const { return inputMgr.getHeldTime(); }

void HalGPIO::discardTouchSwipe() {
  touchSwipeDirection = TouchSwipe::None;
  touchPressedEvents = 0;
  touchReleasedEvents = 0;
}

void HalGPIO::ignoreCurrentTouchUntilRelease() {
  if (!inputMgr.isTouchPressed()) return;
  inputMgr.suppressTouchContact();
  touchGesture = {};
  suppressTouchUntilRelease = true;
  discardTouchSwipe();
}

HalGPIO::MotionGesture HalGPIO::readMotionGesture(uint8_t, uint8_t, uint8_t) { return MotionGesture::None; }

void HalGPIO::startDeepSleep() {
  const auto& power = BoardConfig::ACTIVE.power;
  if (power.latch0 >= 0) {
    const auto pin = static_cast<gpio_num_t>(power.latch0);
    gpio_hold_dis(pin);
    pinMode(power.latch0, OUTPUT);
    digitalWrite(power.latch0, HIGH);
    gpio_hold_en(pin);
  }
  if (power.latch1 >= 0) {
    const auto pin = static_cast<gpio_num_t>(power.latch1);
    gpio_hold_dis(pin);
    pinMode(power.latch1, OUTPUT);
    digitalWrite(power.latch1, HIGH);
    gpio_hold_en(pin);
  }
  freeink::PowerManager::powerDownRailsForSleep();
  freeink::PowerManager::deepSleepUntilPowerButton();
}

int HalGPIO::getBatteryPercentage() const {
  const unsigned long now = millis();
  if (batteryLastPollMs != 0 && now - batteryLastPollMs < BATTERY_POLL_MS) return batteryCachedPercent;
  static const BatteryMonitor battery;
  uint16_t percent = 0;
  if (battery.readPercentageChecked(percent)) batteryCachedPercent = percent;
  batteryLastPollMs = now;
  return batteryCachedPercent;
}

bool HalGPIO::isCharging() const {
  static const BatteryMonitor battery;
  return battery.isCharging();
}

bool HalGPIO::isUsbConnected() const {
  if (BoardConfig::ACTIVE.usbDetect >= 0) return digitalRead(BoardConfig::ACTIVE.usbDetect) == HIGH;
  static const BatteryMonitor battery;
  bool known = false;
  const bool present = battery.isExternalPowerPresent(&known);
  return known ? present : battery.isCharging();
}

bool HalGPIO::readDateTime(DateTime& out) const {
  freeink::Rtc rtc;
  if (!rtc.begin()) return false;
  freeink::Rtc::DateTime dt;
  if (!rtc.now(dt)) return false;
  out.year = dt.year; out.month = dt.month; out.day = dt.day;
  out.hour = dt.hour; out.minute = dt.minute; out.second = dt.second;
  out.weekday = weekdayFromCalendarDate(dt.year, dt.month, dt.day);
  return out.weekday != 0;
}

bool HalGPIO::writeDateTime(const DateTime& in) const {
  freeink::Rtc rtc;
  if (!rtc.begin()) return false;
  freeink::Rtc::DateTime dt;
  dt.year = in.year; dt.month = in.month; dt.day = in.day;
  dt.hour = in.hour; dt.minute = in.minute; dt.second = in.second;
  dt.weekday = static_cast<uint8_t>(in.weekday == 7 ? 0 : in.weekday);
  return rtc.set(dt);
}

bool HalGPIO::syncRtcFromSystemTime() const {
  const time_t now = time(nullptr);
  if (now < 1704067200) return false;
  struct tm localTime {};
  if (!localtime_r(&now, &localTime)) return false;
  DateTime dt;
  dt.year = static_cast<uint16_t>(localTime.tm_year + 1900);
  dt.month = static_cast<uint8_t>(localTime.tm_mon + 1);
  dt.day = static_cast<uint8_t>(localTime.tm_mday);
  dt.hour = static_cast<uint8_t>(localTime.tm_hour);
  dt.minute = static_cast<uint8_t>(localTime.tm_min);
  dt.second = static_cast<uint8_t>(localTime.tm_sec);
  dt.weekday = static_cast<uint8_t>(localTime.tm_wday == 0 ? 7 : localTime.tm_wday);
  return writeDateTime(dt);
}

HalGPIO::WakeupReason HalGPIO::getWakeupReason() const {
  const auto wakeupCause = esp_sleep_get_wakeup_cause();
  const auto resetReason = esp_reset_reason();
  const bool usbConnected = isUsbConnected();
  if (resetReason == ESP_RST_DEEPSLEEP &&
      (wakeupCause == ESP_SLEEP_WAKEUP_GPIO || wakeupCause == ESP_SLEEP_WAKEUP_EXT1))
    return WakeupReason::PowerButton;
  if (wakeupCause == ESP_SLEEP_WAKEUP_UNDEFINED && resetReason == ESP_RST_UNKNOWN && usbConnected)
    return WakeupReason::AfterFlash;
  if (wakeupCause == ESP_SLEEP_WAKEUP_UNDEFINED && resetReason == ESP_RST_POWERON && usbConnected)
    return WakeupReason::AfterUSBPower;
  return WakeupReason::Other;
}

bool HalGPIO::getTemperatureAndHumidity(float&, float&) const { return false; }

bool suppressBottomEdgeTap(const float ny, const unsigned long heldMs) {
  return ny >= 0.97f && heldMs >= 600;
}

