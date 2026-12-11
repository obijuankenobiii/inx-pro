#pragma once

#if defined(FREEINK_DEVICE_EEGO_A4) && FREEINK_DEVICE_EEGO_A4 && !defined(SIMULATOR)
#include <Arduino.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include "../../src/system/TaskWatchdogCompat.h"

// yield() leaves loopTask ready, so it need not let lower-priority IDLE0 run.
// Block for one real tick at bounded intervals during EEGO image work.
class EegoImageWorkBudget {
 public:
  void service() {
    if (static_cast<uint32_t>(millis() - lastServiceAt_) < 16u) return;
    inxTaskWdtReset();
    vTaskDelay(1);
    lastServiceAt_ = millis();
  }

 private:
  uint32_t lastServiceAt_ = millis();
};
#else
// Compile away on the other devices: no timing state, clock reads or delays.
class EegoImageWorkBudget {
 public:
  void service() const {}
};
#endif
