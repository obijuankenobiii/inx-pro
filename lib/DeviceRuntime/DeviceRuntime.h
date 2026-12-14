#pragma once

#include <functional>

class GfxRenderer;
class HalDisplay;
class HalGPIO;
class MappedInputManager;

/** Device-family lifecycle hooks kept out of the application entry point. */
namespace DeviceRuntime {

/** Runs first in setup(); may finish a silent wake and re-enter deep sleep without returning. */
void earlyBoot();
void initialize(HalGPIO& gpio);
void beforeActivitySwitch(HalDisplay& display, GfxRenderer& renderer, MappedInputManager& input);
void startDeepSleep(HalGPIO& gpio);
void startPowerOff(HalGPIO& gpio);
void refreshAfterPowerButton(HalDisplay& display, GfxRenderer& renderer);
void poll(HalGPIO& gpio, HalDisplay& display, GfxRenderer& renderer,
          const std::function<void()>& enterDeepSleep);

}
