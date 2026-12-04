#include "HalGPIO.h"

#include <BatteryMonitor.h>
#include <BoardConfig.h>
#include <MetalioEInk4PlusBoard.h>
#include <PowerManager.h>
#include <Rtc.h>
#include <Imu.h>
#include <HWCDC.h>
#include <driver/gpio.h>
#include <esp_sleep.h>
#include <esp_system.h>

#include <cmath>
#include <ctime>

namespace {
constexpr unsigned long RTC_CACHE_MS = 1000;
constexpr unsigned long RTC_RETRY_MS = 5000;
constexpr unsigned long USB_POWER_CACHE_MS = 1500;
constexpr unsigned long USB_POWER_RETRY_MS = 5000;

uint8_t weekdayFromDate(const uint16_t year, const uint8_t month, const uint8_t day) {
  if (year < 1900 || month < 1 || month > 12 || day < 1 || day > 31) return 0;
  static constexpr uint8_t offsets[] = {0, 3, 2, 5, 0, 3, 5, 1, 4, 6, 2, 4};
  uint16_t y = year;
  if (month < 3) --y;
  const uint8_t sundayZero = static_cast<uint8_t>((y + y / 4 - y / 100 + y / 400 + offsets[month - 1] + day) % 7);
  return static_cast<uint8_t>(sundayZero == 0 ? 7 : sundayZero);
}

freeink::Imu& motionSensor() {
  static freeink::Imu imu;
  return imu;
}
}

void HalGPIO::begin() {
  INX_SERIAL.begin(115200);
  INX_SERIAL.printf("[METALIO_PLUS][BOOT] reset_reason=%d\n", static_cast<int>(esp_reset_reason()));
  BoardConfig::holdPowerRails();
  // InputManager owns the Plus FT6336U/TCA9555 dispatch.  Its buffered path
  // captures contacts at 100 Hz while EPDiy is busy, preventing long refreshes
  // from losing a swipe or releasing it into the next activity.
  inputMgr.begin();
  const bool buffered = inputMgr.beginBufferedTouch();
  INX_SERIAL.printf("[METALIO_PLUS] touch=%d buffered=%d raw=x:%u..%u y:%u..%u\n", inputMgr.hasTouch() ? 1 : 0,
                    buffered ? 1 : 0, BoardConfig::ACTIVE.touch.rawMinX, BoardConfig::ACTIVE.touch.rawMaxX,
                    BoardConfig::ACTIVE.touch.rawMinY, BoardConfig::ACTIVE.touch.rawMaxY);
}

void HalGPIO::serviceTouchGestures() {
  touchPressedEvents = 0;
  touchReleasedEvents = 0;
  touchSwipeDirection = TouchSwipe::None;
  touchSwipeStartNx = touchSwipeStartNy = 0.0f;
  if (suppressTouchUntilRelease) {
    if (!inputMgr.isTouchPressed()) suppressTouchUntilRelease = false;
    return;
  }

  // Metalio E-Ink4 Plus exposes its first bezel key through the FT6336U
  // outside-panel virtual-key coordinate (HOME, x~100/y~1600).  The SDK
  // reports that as a home-key event rather than a normal touch contact.  Map
  // it to the application's Back button so every activity receives the same
  // press/release edges as the other devices.
  if (inputMgr.wasHomeKeyPressed()) {
    touchPressedEvents |= (1u << BTN_BACK);
    INX_SERIAL.printf("[%lu] [METALIO_PLUS][INPUT] bezel back pressed\n", millis());
  }
  if (inputMgr.wasHomeKeyTapped()) {
    touchReleasedEvents |= (1u << BTN_BACK);
    INX_SERIAL.printf("[%lu] [METALIO_PLUS][INPUT] bezel back released\n", millis());
  }

  if (!inputMgr.hasTouch() || !inputMgr.wasTouchReleased()) return;
  float sx = 0.0f, sy = 0.0f, ex = 0.0f, ey = 0.0f;
  if (!touchGesture.wasSwipe(sx, sy, ex, ey)) return;
  touchSwipeStartNx = sx;
  touchSwipeStartNy = sy;
  const float dx = ex - sx, dy = ey - sy;
  if (std::fabs(dy) > std::fabs(dx)) {
    touchSwipeDirection = dy < 0.0f ? TouchSwipe::Up : TouchSwipe::Down;
  } else {
    touchSwipeDirection = dx < 0.0f ? TouchSwipe::Left : TouchSwipe::Right;
  }
  INX_SERIAL.printf("[METALIO_PLUS][TOUCH] SWIPE %s\n",
                    touchSwipeDirection == TouchSwipe::Up ? "up" :
                    touchSwipeDirection == TouchSwipe::Down ? "down" :
                    touchSwipeDirection == TouchSwipe::Left ? "left" : "right");
}

void HalGPIO::update() {
  if (touchSwipeLatchedDuringDisplay) { touchSwipeLatchedDuringDisplay = false; return; }
  inputMgr.update();
  const auto& touch = BoardConfig::ACTIVE.touch;
  touchGesture.update(inputMgr, touch.rawMaxX - touch.rawMinX, touch.rawMaxY - touch.rawMinY);
  serviceTouchGestures();
}

void HalGPIO::updateDuringDisplay() {
  if (touchSwipeLatchedDuringDisplay) return;
  update();
  touchSwipeLatchedDuringDisplay = touchSwipeDirection != TouchSwipe::None;
}

bool HalGPIO::hasTouch() const { return inputMgr.hasTouch(); }
bool HalGPIO::isTouchPressed() const { return inputMgr.isTouchPressed(); }
bool HalGPIO::wasTouchPressedAt(float& x, float& y) const { return inputMgr.wasTouchPressedAt(x, y); }
bool HalGPIO::isTouchHeldAt(float& x, float& y) const { return inputMgr.isTouchHeldAt(x, y); }
bool HalGPIO::wasTouchActivity() const { return inputMgr.wasTouchActivity(); }
bool HalGPIO::wasTouchTap(float& x, float& y) const {
  if (suppressTouchUntilRelease) return false;
  return touchGesture.wasTap(x, y);
}
unsigned long HalGPIO::lastTouchHeldMs() const { return inputMgr.lastTouchHeldMs(); }
bool HalGPIO::touchSwipeStart(float& x, float& y) const {
  if (touchSwipeDirection == TouchSwipe::None) return false;
  x = touchSwipeStartNx; y = touchSwipeStartNy; return true;
}
void HalGPIO::injectOneShotPress(uint8_t) {}
bool HalGPIO::isPressed(uint8_t i) const { return inputMgr.isPressed(i); }
bool HalGPIO::wasPressed(uint8_t i) const { return inputMgr.wasPressed(i) || ((touchPressedEvents >> i) & 1); }
bool HalGPIO::wasAnyPressed() const { return inputMgr.wasAnyPressed() || touchPressedEvents != 0; }
bool HalGPIO::wasReleased(uint8_t i) const { return inputMgr.wasReleased(i) || ((touchReleasedEvents >> i) & 1); }
bool HalGPIO::wasAnyReleased() const { return inputMgr.wasAnyReleased() || touchReleasedEvents != 0; }
unsigned long HalGPIO::getHeldTime() const { return inputMgr.getHeldTime(); }

void HalGPIO::ignoreCurrentTouchUntilRelease() {
  if (!inputMgr.isTouchPressed()) return;
  inputMgr.suppressTouchContact();
  touchGesture = {};
  suppressTouchUntilRelease = true;
  discardTouchSwipe();
}
void HalGPIO::discardTouchSwipe() {
  touchSwipeDirection = TouchSwipe::None;
  touchPressedEvents = touchReleasedEvents = 0;
}

HalGPIO::MotionGesture HalGPIO::readMotionGesture(const uint8_t orientation, const uint8_t mode,
                                                   const uint8_t sensitivity) {
  if (mode == 0 && !motionSensorInitialized) return MotionGesture::None;
  const unsigned long now = millis();
  if (motionLastPollMs != 0 && now - motionLastPollMs < 50) return MotionGesture::None;
  motionLastPollMs = now;
  if (!motionSensorInitialized) {
    if (!motionSensor().begin()) return MotionGesture::None;
    motionSensorInitialized = true; motionSensorStartedMs = now; motionLastGestureMs = now;
  }
  if (mode == 0) {
    motionSensor().sleep(); motionSensorInitialized = false; motionGestureInProgress = false; return MotionGesture::None;
  }
  freeink::Imu::Sample sample{};
  if (!motionSensor().read(sample) || now - motionSensorStartedMs < 300) return MotionGesture::None;
  float axis = orientation == 1 ? -sample.gy : orientation == 2 ? -sample.gx : orientation == 3 ? sample.gy : sample.gx;
  if (mode == 2) axis = -axis;
  if (motionGestureInProgress) { if (std::fabs(axis) < 50.0f) motionGestureInProgress = false; return MotionGesture::None; }
  if (now - motionLastGestureMs < 600) return MotionGesture::None;
  const float trigger = sensitivity >= 2 ? 180.0f : sensitivity == 0 ? 360.0f : 270.0f;
  if (axis > trigger) { motionGestureInProgress = true; motionLastGestureMs = now; return MotionGesture::Next; }
  if (axis < -trigger) { motionGestureInProgress = true; motionLastGestureMs = now; return MotionGesture::Previous; }
  return MotionGesture::None;
}

void HalGPIO::startDeepSleep() {
  freeink::metalioplus::powerOff();
  freeink::PowerManager::deepSleepUntilPowerButton();
}

int HalGPIO::getBatteryPercentage() const {
  const unsigned long now = millis();
  if (batteryLastPollMs != 0 && now - batteryLastPollMs < 1500) return batteryCachedPercent;
  static const BatteryMonitor battery;
  uint16_t percent = 0;
  if (battery.readPercentageChecked(percent)) batteryCachedPercent = percent;
  batteryLastPollMs = now; return batteryCachedPercent;
}
bool HalGPIO::isCharging() const {
  if (HWCDC::isPlugged()) return true;
  static const BatteryMonitor battery; return battery.isCharging();
}
bool HalGPIO::isUsbConnected() const {
  if (HWCDC::isPlugged()) {
    usbPowerCached = true;
    usbPowerCacheValid = true;
    usbPowerSampledAtMs = millis();
    usbPowerRetryAfterMs = 0;
    return true;
  }

  const unsigned long now = millis();
  if (usbPowerCacheValid && now - usbPowerSampledAtMs < USB_POWER_CACHE_MS) return usbPowerCached;
  if (usbPowerRetryAfterMs != 0 && static_cast<long>(now - usbPowerRetryAfterMs) < 0) {
    return usbPowerCacheValid ? usbPowerCached : false;
  }

  static const BatteryMonitor battery;
  bool known = false;
  const bool present = battery.isExternalPowerPresent(&known);
  usbPowerSampledAtMs = now;
  if (!known) {
    // Do not turn a transient charger-I2C failure into a fake USB disconnect;
    // UiPage treats a power-state transition as a reason to redraw the EPD.
    usbPowerRetryAfterMs = now + USB_POWER_RETRY_MS;
    return usbPowerCacheValid ? usbPowerCached : false;
  }
  usbPowerCached = present;
  usbPowerCacheValid = true;
  usbPowerRetryAfterMs = 0;
  return usbPowerCached;
}

bool HalGPIO::isUsbSerialConnected() const { return HWCDC::isPlugged(); }

bool HalGPIO::readDateTime(DateTime& out) const {
  // Clock text can be drawn by several UI components during one frame. Keep one
  // RTC object alive so begin() does not re-probe/reconfigure PCF8563 (0x51) on
  // every draw, and back off when the shared bus or RTC is unavailable.
  static freeink::Rtc rtc;
  static bool initialized = false;
  static unsigned long retryAtMs = 0;
  static unsigned long cachedAtMs = 0;
  static DateTime cached{};
  static bool cachedValid = false;

  const unsigned long nowMs = millis();
  if (cachedValid && nowMs - cachedAtMs < RTC_CACHE_MS) {
    out = cached;
    return true;
  }
  if (retryAtMs != 0 && static_cast<long>(nowMs - retryAtMs) < 0) {
    if (cachedValid) out = cached;
    return cachedValid;
  }

  if (!initialized) {
    if (!rtc.begin()) {
      retryAtMs = nowMs + RTC_RETRY_MS;
      if (cachedValid) out = cached;
      return cachedValid;
    }
    initialized = true;
  }

  freeink::Rtc::DateTime dt;
  if (!rtc.now(dt)) {
    initialized = false;
    retryAtMs = nowMs + RTC_RETRY_MS;
    if (cachedValid) out = cached;
    return cachedValid;
  }

  out.year = dt.year;
  out.month = dt.month;
  out.day = dt.day;
  out.hour = dt.hour;
  out.minute = dt.minute;
  out.second = dt.second;
  out.weekday = weekdayFromDate(dt.year, dt.month, dt.day);
  cached = out;
  cachedAtMs = nowMs;
  cachedValid = true;
  retryAtMs = 0;
  return true;
}
bool HalGPIO::writeDateTime(const DateTime& in) const {
  freeink::Rtc rtc; if (!rtc.begin()) return false; freeink::Rtc::DateTime dt{};
  dt.year=in.year; dt.month=in.month; dt.day=in.day; dt.hour=in.hour; dt.minute=in.minute; dt.second=in.second;
  dt.weekday = static_cast<uint8_t>(in.weekday == 7 ? 0 : in.weekday); return rtc.set(dt);
}
bool HalGPIO::syncRtcFromSystemTime() const {
  const time_t now = time(nullptr); if (now < 1704067200) return false; struct tm local{};
  if (!localtime_r(&now, &local)) return false; DateTime dt{};
  dt.year=local.tm_year+1900; dt.month=local.tm_mon+1; dt.day=local.tm_mday; dt.hour=local.tm_hour; dt.minute=local.tm_min; dt.second=local.tm_sec;
  dt.weekday=local.tm_wday == 0 ? 7 : local.tm_wday; return writeDateTime(dt);
}

HalGPIO::WakeupReason HalGPIO::getWakeupReason() const {
  const auto cause = esp_sleep_get_wakeup_cause();
  const auto reset = esp_reset_reason();
  if (reset == ESP_RST_DEEPSLEEP && (cause == ESP_SLEEP_WAKEUP_GPIO || cause == ESP_SLEEP_WAKEUP_EXT1)) return WakeupReason::PowerButton;
  if (cause == ESP_SLEEP_WAKEUP_UNDEFINED && reset == ESP_RST_UNKNOWN && isUsbConnected()) return WakeupReason::AfterFlash;
  if (cause == ESP_SLEEP_WAKEUP_UNDEFINED && reset == ESP_RST_POWERON && isUsbConnected()) return WakeupReason::AfterUSBPower;
  return WakeupReason::Other;
}
bool HalGPIO::getTemperatureAndHumidity(float& t, float& h) const { (void)t; (void)h; return false; }
bool suppressBottomEdgeTap(float, unsigned long) { return false; }
