#include "HalGPIO.h"

#include <BatteryMonitor.h>
#include <BoardConfig.h>
#include <MetalioEInk4PlusBoard.h>
#include <MetalioPlusEpdBoard.h>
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

bool sleepUntilMetalioPowerButton() {
  using namespace freeink::metalioplus;
  if (!ensureBooted()) return false;

  // GPIO2 is wired-AND between the TCA9555 INT and the SC7A20H INT1. The
  // vendor disables/releases the accelerometer interrupt before arming EXT1;
  // otherwise an accelerometer edge is indistinguishable from a power wake.
  // Initialize it here even when motion gestures are disabled so the sleep
  // path owns the interrupt line deterministically.
  if (motionSensor().begin()) {
    (void)motionSensor().sleep();
  }

  for (uint8_t attempt = 0; attempt < 5; ++attempt) {
    // Do not arm wake while the button that requested sleep is still down.
    // Reading the port also clears a pending TCA9555 interrupt.
    uint16_t inputs = 0;
    for (uint8_t sample = 0; sample < 50; ++sample) {
      if (!readInputs(inputs)) return false;
      if ((~inputs & (1u << PIN_POWER_KEY)) == 0) break;
      delay(10);
    }
    if (!readInputs(inputs) || ((~inputs & (1u << PIN_POWER_KEY)) != 0)) {
      INX_SERIAL.println("[METALIO][SLEEP] power key still held; wake not armed");
      return false;
    }

    gpio_set_direction(EXPANDER_INT_GPIO, GPIO_MODE_INPUT);
    gpio_pullup_en(EXPANDER_INT_GPIO);
    gpio_pulldown_dis(EXPANDER_INT_GPIO);

    // GPIO2 is shared with the accelerometer. Match the vendor's
    // WaitIntLineHigh() admission check instead of entering sleep on a stale
    // interrupt level.
    bool intHigh = false;
    for (uint8_t sample = 0; sample < 30; ++sample) {
      (void)readInputs(inputs);
      if (gpio_get_level(EXPANDER_INT_GPIO) != 0) {
        intHigh = true;
        break;
      }
      delay(20);
    }
    if (!intHigh) {
      INX_SERIAL.println("[METALIO][SLEEP] GPIO2 remained low; wake not armed");
      return false;
    }

    const uint64_t wakeMask = 1ULL << static_cast<unsigned>(EXPANDER_INT_GPIO);
    if (!esp_sleep_is_valid_wakeup_gpio(EXPANDER_INT_GPIO)) {
      INX_SERIAL.println("[METALIO][SLEEP] GPIO2 is not valid for EXT1 wake");
      return false;
    }
    esp_sleep_disable_wakeup_source(ESP_SLEEP_WAKEUP_ALL);
    const esp_err_t wakeErr = esp_sleep_enable_ext1_wakeup_io(wakeMask, ESP_EXT1_WAKEUP_ANY_LOW);
    if (wakeErr != ESP_OK) {
      INX_SERIAL.printf("[METALIO][SLEEP] EXT1 wake setup failed=%d\n", static_cast<int>(wakeErr));
      return false;
    }

    const uint32_t armedAt = millis();
    INX_SERIAL.printf("[METALIO][SLEEP] light sleep armed GPIO2/TCA power key attempt=%u\n", attempt + 1);
    const esp_err_t sleepErr = esp_light_sleep_start();
    const uint32_t sleptMs = millis() - armedAt;
    const esp_sleep_wakeup_cause_t cause = esp_sleep_get_wakeup_cause();
    esp_sleep_disable_wakeup_source(ESP_SLEEP_WAKEUP_EXT1);
    uint16_t wakeInputs = 0;
    const bool wakeInputsValid = readInputs(wakeInputs);
    const bool powerWake = wakeInputsValid && ((~wakeInputs & (1u << PIN_POWER_KEY)) != 0);
    INX_SERIAL.printf("[METALIO][SLEEP] light wake result=%d cause=%d elapsed=%lu ms power=%d gpio2=%d\n",
                      static_cast<int>(sleepErr), static_cast<int>(cause), static_cast<unsigned long>(sleptMs),
                      powerWake ? 1 : 0, gpio_get_level(EXPANDER_INT_GPIO));

    // The first Plus interrupt can be the TCA/accelerometer edge that was
    // already pending when sleep was requested. Do not turn that stale wake
    // into an esp_restart; clear it and arm the real button wake again.
    if (sleepErr == ESP_OK && cause == ESP_SLEEP_WAKEUP_EXT1 && sleptMs >= 30 && powerWake) return true;
    if (sleepErr != ESP_OK || cause != ESP_SLEEP_WAKEUP_EXT1) return false;
    INX_SERIAL.println("[METALIO][SLEEP] GPIO2 wake was not the power key; re-arming");
    delay(25);
  }

  INX_SERIAL.println("[METALIO][SLEEP] repeated stale GPIO2 wake; hard-off fallback");
  return false;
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
  sideButtonPressed = BoardConfig::ACTIVE.input.confirm >= 0 &&
                      digitalRead(BoardConfig::ACTIVE.input.confirm) == LOW;
  const bool buffered = inputMgr.beginBufferedTouch();
  if (buffered) {
    inputMgr.discardInitialPowerButtonGesture();
    INX_SERIAL.println("[METALIO_PLUS][INPUT] boot power gesture discarded; short wake re-armed");
  }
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
  // reports that as a home-key event rather than a normal touch contact.  The
  // application dispatches this key through the Metalio-only Ai Button
  // setting, so it must not also be injected as an unconditional Back edge.
  if (inputMgr.wasHomeKeyPressed()) {
    INX_SERIAL.printf("[%lu] [METALIO_PLUS][INPUT] bezel Ai Button pressed\n", millis());
  }
  if (inputMgr.wasHomeKeyTapped()) {
    INX_SERIAL.printf("[%lu] [METALIO_PLUS][INPUT] bezel Ai Button released\n", millis());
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
  updateSideButton();
  const auto& touch = BoardConfig::ACTIVE.touch;
  touchGesture.update(inputMgr, touch.rawMaxX - touch.rawMinX, touch.rawMaxY - touch.rawMinY);
  serviceTouchGestures();
}

void HalGPIO::updateSideButton() {
  sideButtonPressedEvent = false;
  sideButtonReleasedEvent = false;
  if (BoardConfig::ACTIVE.input.confirm < 0) return;

  const bool pressed = digitalRead(BoardConfig::ACTIVE.input.confirm) == LOW;
  if (pressed == sideButtonPressed) return;
  sideButtonPressed = pressed;
  if (pressed) {
    sideButtonPressAtMs = millis();
    sideButtonPressedEvent = true;
  } else {
    sideButtonHeldMs = millis() - sideButtonPressAtMs;
    sideButtonReleasedEvent = true;
  }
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
bool HalGPIO::wasHomeKeyTapped() const { return inputMgr.wasHomeKeyTapped(); }
bool HalGPIO::isFrontRightPressed() const {
  return (inputMgr.capacitivePageButtonMask() & (1u << BTN_DOWN)) != 0;
}
bool HalGPIO::isVolumeUpPressed() const {
  return (freeink::metalioplus::readPressedKeys() & (1u << freeink::metalioplus::PIN_VOLUME_UP)) != 0;
}
bool HalGPIO::isVolumeDownPressed() const {
  return (freeink::metalioplus::readPressedKeys() & (1u << freeink::metalioplus::PIN_VOLUME_DOWN)) != 0;
}
bool HalGPIO::touchSwipeStart(float& x, float& y) const {
  if (touchSwipeDirection == TouchSwipe::None) return false;
  x = touchSwipeStartNx; y = touchSwipeStartNy; return true;
}
void HalGPIO::injectOneShotPress(uint8_t) {}
bool HalGPIO::isPressed(uint8_t i) const {
  if (i == BTN_AI) return inputMgr.isHomeKeyDown();
  if (i == BTN_SIDE) return sideButtonPressed;
  return inputMgr.isPressed(i);
}
bool HalGPIO::wasPressed(uint8_t i) const {
  if (i == BTN_AI) return inputMgr.wasHomeKeyPressed();
  if (i == BTN_SIDE) return sideButtonPressedEvent;
  return inputMgr.wasPressed(i) || ((touchPressedEvents >> i) & 1);
}
bool HalGPIO::wasAnyPressed() const {
  return inputMgr.wasAnyPressed() || inputMgr.wasHomeKeyPressed() || sideButtonPressedEvent || touchPressedEvents != 0;
}
bool HalGPIO::wasReleased(uint8_t i) const {
  if (i == BTN_AI) return inputMgr.wasHomeKeyTapped();
  if (i == BTN_SIDE) return sideButtonReleasedEvent;
  return inputMgr.wasReleased(i) || ((touchReleasedEvents >> i) & 1);
}
bool HalGPIO::wasAnyReleased() const {
  return inputMgr.wasAnyReleased() || inputMgr.wasHomeKeyTapped() || sideButtonReleasedEvent || touchReleasedEvents != 0;
}
unsigned long HalGPIO::getHeldTime() const {
  // Metalio's buffered TCA9555 power sampler records its own press/release
  // timestamps while the shared InputManager duration fields belong to the
  // foreground button state.  Use the power duration whenever this frame is
  // a power press/release; otherwise preserve the normal duration used by
  // reader navigation and the other buttons.
  if (inputMgr.isPressed(InputManager::BTN_POWER) || inputMgr.wasReleased(InputManager::BTN_POWER)) {
    return inputMgr.getPowerButtonHeldTime();
  }
  if (sideButtonPressed || sideButtonReleasedEvent) return sideButtonPressed ? millis() - sideButtonPressAtMs : sideButtonHeldMs;
  return inputMgr.getHeldTime();
}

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
  // The Plus vendor implementation uses light sleep for the normal sleep
  // action.  GPIO2 is the TCA9555 shared INT line, and the TCA power key is
  // armed through EXT1 so a short press wakes the running S31 immediately.
  // Reboot after the wake because the caller already parked the display and
  // SD card before reaching this HAL boundary.
  // The Plus touch worker samples the same TCA9555 that drives GPIO2. Stop it
  // before the vendor-style input-port clear and EXT1 wake admission sequence;
  // otherwise its last read can retrigger the shared interrupt during sleep
  // entry.
  inputMgr.endBufferedTouch();
  // The raw Plus panel has no controller sleep command. Park the complete
  // LCD_CAM/EPD bus after display.deepSleep() and before light sleep; XSTL
  // alone is insufficient and allows the unpowered glass to drift gray.
  freeink::metalioplus::holdPanelBusForSleep();
  if (sleepUntilMetalioPowerButton()) {
    INX_SERIAL.println("[METALIO_PLUS][SLEEP] short wake received; restarting runtime");
    esp_restart();
  }

  // Keep the proven vendor hard-off sequence as a safety fallback if the
  // shared INT line or expander cannot be admitted for light sleep.
  INX_SERIAL.println("[METALIO_PLUS][SLEEP] light sleep unavailable; using hard-off fallback");
  freeink::metalioplus::powerOff();
}

void HalGPIO::startPowerOff() {
  // This is deliberately separate from startDeepSleep(): Quick Wake uses the
  // S31 light-sleep path above, while Deep sleep must remove the board rails
  // with the vendor's repeated power-pulse sequence.
  inputMgr.endBufferedTouch();
  freeink::metalioplus::holdPanelBusForSleep();
  INX_SERIAL.println("[METALIO_PLUS][SLEEP] deep sleep: vendor hard power-off");
  freeink::metalioplus::powerOff();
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
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
  // On the Plus, a normal side-key power-on is still reported as
  // ESP_RST_POWERON.  With the USB Serial/JTAG monitor attached,
  // isUsbConnected() is also true, so the generic USB-power heuristic would
  // misclassify this boot as charger-only and immediately call startDeepSleep
  // before the first UI frame.  USB is not a wake reason on this board.
  if (cause == ESP_SLEEP_WAKEUP_UNDEFINED && reset == ESP_RST_POWERON) return WakeupReason::Other;
#endif
  if (cause == ESP_SLEEP_WAKEUP_UNDEFINED && reset == ESP_RST_UNKNOWN && isUsbConnected()) return WakeupReason::AfterFlash;
  if (cause == ESP_SLEEP_WAKEUP_UNDEFINED && reset == ESP_RST_POWERON && isUsbConnected()) return WakeupReason::AfterUSBPower;
  return WakeupReason::Other;
}
bool HalGPIO::getTemperatureAndHumidity(float& t, float& h) const { (void)t; (void)h; return false; }
bool suppressBottomEdgeTap(float, unsigned long) { return false; }
