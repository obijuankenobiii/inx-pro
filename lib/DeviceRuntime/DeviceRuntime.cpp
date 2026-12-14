#include "DeviceRuntime.h"

#include <HalDisplay.h>
#include <HalGPIO.h>
#include <BatteryMonitor.h>

#include <GfxRenderer.h>

#include "state/SystemSetting.h"
#include "system/MappedInputManager.h"
#include "system/Frontlight.h"

#if FREEINK_DEVICE_METALIO_EINK4_PLUS
#include <esp32-hal-cpu.h>
#endif

#if FREEINK_DEVICE_X4PRO
#include <XteinkDetect.h>
#endif

#if FREEINK_DEVICE_X4PRO || FREEINK_DEVICE_MURPHY_M4 || FREEINK_DEVICE_PICCO || FREEINK_DEVICE_LILYGO || \
    FREEINK_DEVICE_EEGO_A4 || FREEINK_DEVICE_METALIO_EINK4_PLUS
FrontlightManager frontlight;
#endif

namespace DeviceRuntime {

void earlyBoot() {
#if FREEINK_DEVICE_PICCO && !defined(SIMULATOR)
  HalGPIO::handleSliderLockWake();
#endif
}

void initialize(HalGPIO& gpio) {
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
  // The Metalio E-Ink4 Plus raw 1216x684 stream is timing-sensitive. The
  // reference EPDiy driver requires the S31 to run at 320 MHz while drawing;
  // at 240 MHz LCD_CAM cannot keep both line producers fed and the panel can
  // stay completely black.
  setCpuFrequencyMhz(320);
  INX_SERIAL.printf("[METALIO_PLUS][CPU] frequency=%luMHz\n",
                    static_cast<unsigned long>(getCpuFrequencyMhz()));
#endif

#if FREEINK_DEVICE_X4PRO
  freeink::applyXteinkDisplayController();
#endif

#if FREEINK_DEVICE_X4PRO || FREEINK_DEVICE_MURPHY_M4 || FREEINK_DEVICE_PICCO || FREEINK_DEVICE_LILYGO || \
    FREEINK_DEVICE_METALIO_EINK4_PLUS || FREEINK_DEVICE_EEGO_A4
  frontlight.begin();
#endif

#if FREEINK_DEVICE_PICCO
  gpio.restoreTouchBusSettings();
#endif

#if !defined(SIMULATOR)

#if FREEINK_DEVICE_PICCO
  if (!gpio.hasAlternateCharger() && BatteryMonitor::configureCharger()) INX_SERIAL.println("[PWR] Charger configured");
#else
  if (BatteryMonitor::configureCharger()) INX_SERIAL.println("[PWR] Charger configured");
#endif
#endif
}

void beforeActivitySwitch(HalDisplay& display, GfxRenderer& renderer, MappedInputManager& input) {
#if FREEINK_DEVICE_MURPHY_M4


  display.finishPendingRefresh();
  renderer.syncWriteBufferFromActive();
#endif

#if FREEINK_DEVICE_X4PRO || FREEINK_DEVICE_MURPHY_M4 || FREEINK_DEVICE_LILYGO || FREEINK_DEVICE_PICCO || \
    FREEINK_DEVICE_METALIO_EINK4 || FREEINK_DEVICE_METALIO_EINK4_PLUS
  input.discardPendingTouchTap();
  input.discardPendingSwipe();
  input.ignoreCurrentTouch();
#endif

  (void)display;
  (void)renderer;
  (void)input;
}

void startDeepSleep(HalGPIO& gpio) {
#if FREEINK_DEVICE_PICCO
  if (SETTINGS.piccoToggleMode == SystemSetting::PICCO_TOGGLE_LOCK && gpio.hasToggleSwitch()) {
    gpio.startSliderLockDeepSleep();
    return;
  }
  gpio.startDeepSleep(SETTINGS.piccoToggleMode == SystemSetting::PICCO_TOGGLE_POWER && gpio.hasToggleSwitch() &&
                      !gpio.isToggleSwitchOn());
#else
  gpio.startDeepSleep();
#endif
}

void startPowerOff(HalGPIO& gpio) {
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
  gpio.startPowerOff();
#else
  // Other boards already use their hardware deep-sleep implementation for
  // power-off; keep their existing behavior unchanged.
  startDeepSleep(gpio);
#endif
}

void refreshAfterPowerButton(HalDisplay& display, GfxRenderer& renderer) {
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
  // The inactive buffer may already hold a prepared EPUB page. Native
  // refresh uses the displayed 4-bpp frame and must not overwrite that page.
  (void)renderer;
#else
  renderer.syncWriteBufferFromActive();
#endif
#if FREEINK_DEVICE_X4PRO || FREEINK_DEVICE_MURPHY_M4
  display.displayBuffer(HalDisplay::FULL_REFRESH);
#elif FREEINK_DEVICE_METALIO_EINK4_PLUS
  display.displayBuffer(HalDisplay::MANUAL_REFRESH);
#else
  display.displayBuffer(HalDisplay::HALF_REFRESH);
#endif
}

void poll(HalGPIO& gpio, HalDisplay& display, GfxRenderer& renderer,
          const std::function<void()>& enterDeepSleep) {
#if FREEINK_DEVICE_PICCO
  static bool synchronized = false;
  static uint8_t lastMode = 0xff;
  if (!gpio.hasToggleSwitch()) return;

  const bool modeChanged = lastMode != SETTINGS.piccoToggleMode;
  const bool switchChanged = gpio.wasToggleSwitchChanged();
  if (SETTINGS.piccoToggleMode == SystemSetting::PICCO_TOGGLE_POWER) {
    if (!gpio.isToggleSwitchOn()) {
      INX_SERIAL.println("[INPUT][POWER-SWITCH] off -> deep sleep");
      enterDeepSleep();
      return;
    }
    if (!synchronized || modeChanged || switchChanged) {
      INX_SERIAL.println("[INPUT][POWER-SWITCH] on");
    }
    synchronized = true;
    lastMode = SETTINGS.piccoToggleMode;
    return;
  }

  if (synchronized && !switchChanged && !modeChanged) return;

  const bool switchOn = gpio.isToggleSwitchOn();
  switch (SETTINGS.piccoToggleMode) {
    case SystemSetting::PICCO_TOGGLE_DARK_MODE:
      {
        const bool darkMode = switchOn;
        const bool rendererNeedsUpdate = renderer.isDarkMode() != darkMode;
        SETTINGS.darkMode = darkMode ? 1 : 0;
        renderer.setDarkMode(darkMode);
        if (rendererNeedsUpdate) {
          renderer.syncWriteBufferFromActive();
          renderer.invertScreen();
          display.displayBuffer(HalDisplay::FAST_REFRESH);
        }
      }
      SETTINGS.saveToFile();
      INX_SERIAL.printf("[INPUT][DARK-MODE-SWITCH] %s\n", switchOn ? "on" : "off");
      break;
    case SystemSetting::PICCO_TOGGLE_FLICK_PAGE:
      SETTINGS.shakePageTurn = switchOn ? 1 : 0;
      SETTINGS.saveToFile();
      INX_SERIAL.printf("[INPUT][FLICK-SWITCH] %s\n", switchOn ? "on" : "off");
      break;
    case SystemSetting::PICCO_TOGGLE_LOCK:
      // Awake, Lock mode is a light switch; the slider position only becomes the lock
      // when the device goes to sleep (down/on = locked, see startDeepSleep()).
    case SystemSetting::PICCO_TOGGLE_LIGHT:
    default:
      if (switchOn) {
        frontlight.on();
      } else {
        frontlight.off();
      }
      frontlight_ui::persist();
      INX_SERIAL.printf("[INPUT][LIGHT-SWITCH] %s\n", switchOn ? "on" : "off");
      break;
  }
  synchronized = true;
  lastMode = SETTINGS.piccoToggleMode;
#else
  (void)gpio;
  (void)enterDeepSleep;
#endif
}

}
