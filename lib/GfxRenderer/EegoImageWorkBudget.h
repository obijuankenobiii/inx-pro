#pragma once

#if defined(FREEINK_DEVICE_EEGO_A4) && FREEINK_DEVICE_EEGO_A4 && !defined(SIMULATOR)
#include <Arduino.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include "../../src/system/TaskWatchdogCompat.h"

// Keep image work cooperative without inserting a full FreeRTOS tick of idle
// time into every decode.  EEGO thumbnails were noticeably slower than the
// other S3 boards because this budget added ~1 ms every 16 ms of JPEG work.
class EegoImageWorkBudget {
 public:
  void service() {
    if (static_cast<uint32_t>(millis() - lastServiceAt_) < 16u) return;
    inxTaskWdtReset();
    yield();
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
