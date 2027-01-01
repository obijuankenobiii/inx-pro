/**
 * @file MetalioTaskMemory.cpp
 * @brief Keep Metalio's persistent application stack in external RAM.
 */
#if FREEINK_DEVICE_METALIO_EINK4_PLUS && !defined(SIMULATOR)
#include <Arduino.h>
#include <cstring>
#include <esp_heap_caps.h>
#include <freertos/idf_additions.h>
#include "system/MetalioBluetoothAudio.h"

extern "C" BaseType_t __real_xTaskCreateUniversal(
    TaskFunction_t entry, const char* name, uint32_t bytes, void* context,
    UBaseType_t priority, TaskHandle_t* handle, BaseType_t core);

extern "C" BaseType_t __wrap_xTaskCreateUniversal(
    TaskFunction_t entry, const char* name, uint32_t bytes, void* context,
    UBaseType_t priority, TaskHandle_t* handle, BaseType_t core) {
  // Arduino's application loop lives for the whole boot; it is never deleted.
  // Keep core/priority/stack size intact and leave driver/system tasks alone.
  if (name && std::strcmp(name, "loopTask") == 0) {
    // NVS may disable the flash cache even for reads. Migrate old settings on
    // Arduino's existing startup stack, before switching the UI to PSRAM.
    bluetooth_audio::loadLegacyPreferencesAtBoot();
    if (psramFound()) {
      const BaseType_t created = xTaskCreatePinnedToCoreWithCaps(
          entry, name, bytes, context, priority, handle, core,
          MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
      if (created == pdPASS) return created;
    }
  }
  // A missing/full PSRAM pool must still permit normal boot.
  return __real_xTaskCreateUniversal(entry, name, bytes, context, priority, handle, core);
}
#endif
