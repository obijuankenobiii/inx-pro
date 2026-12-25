#include "SdIoMutex.h"

#include <SDCardManager.h>

#if defined(ARDUINO_ARCH_ESP32)

#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>

namespace {
StaticSemaphore_t gStorage;
SemaphoreHandle_t gMutex = nullptr;
portMUX_TYPE gInitMux = portMUX_INITIALIZER_UNLOCKED;

void ensureMutex() {
  if (gMutex != nullptr) return;
  portENTER_CRITICAL(&gInitMux);
  if (gMutex == nullptr) {
    gMutex = xSemaphoreCreateRecursiveMutexStatic(&gStorage);
  }
  portEXIT_CRITICAL(&gInitMux);
}
}

namespace SdIoMutex {
void lock() {
  ensureMutex();
  if (gMutex != nullptr) xSemaphoreTakeRecursive(gMutex, portMAX_DELAY);
}

bool tryLock() {
  ensureMutex();
  return gMutex != nullptr && xSemaphoreTakeRecursive(gMutex, 0) == pdTRUE;
}

void unlock() {
  if (gMutex != nullptr) xSemaphoreGiveRecursive(gMutex);
}

bool publishFile(const char* temporaryPath, const char* destinationPath) {
#if defined(SIMULATOR)
  // The host-backed simulator has no SDCardManager::replaceFile helper, but
  // the same closed-temp publication is sufficient for its filesystem.
  if (SdMan.exists(destinationPath) && !SdMan.remove(destinationPath)) return false;
  return SdMan.rename(temporaryPath, destinationPath);
#else
  return SdMan.replaceFile(temporaryPath, destinationPath);
#endif
}

bool syncFilesystem() {
#if defined(SIMULATOR)
  return true;
#else
  return SdMan.syncFilesystem();
#endif
}
}

#else

namespace SdIoMutex {
void lock() {}
bool tryLock() { return true; }
void unlock() {}
bool publishFile(const char* temporaryPath, const char* destinationPath) {
  if (SdMan.exists(destinationPath) && !SdMan.remove(destinationPath)) return false;
  return SdMan.rename(temporaryPath, destinationPath);
}
bool syncFilesystem() { return true; }
}

#endif
