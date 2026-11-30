#pragma once

/**
 * @file KOReaderAuthActivity.h
 * @brief Public interface and types for KOReaderAuthActivity.
 */

#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <freertos/task.h>

#include <functional>
#include <atomic>

#include "activity/ActivityWithSubactivity.h"

/**
 * Activity for testing KOReader credentials.
 * Connects to WiFi and authenticates with the KOReader sync server.
 */
class KOReaderAuthActivity final : public ActivityWithSubactivity {
 public:
  enum class Mode { AUTHENTICATE, SIGN_UP };

  explicit KOReaderAuthActivity(GfxRenderer& renderer, MappedInputManager& mappedInput,
                                const std::function<void()>& onComplete,
                                Mode mode = Mode::AUTHENTICATE)
      : ActivityWithSubactivity("KOReaderAuth", renderer, mappedInput), onComplete(onComplete), mode(mode) {}

  void onEnter() override;
  void onExit() override;
  void loop() override;
  bool preventAutoSleep() override { return state == CONNECTING || state == AUTHENTICATING; }

 private:
  enum State { WIFI_SELECTION, CONNECTING, AUTHENTICATING, SUCCESS, FAILED };

  TaskHandle_t displayTaskHandle = nullptr;
  SemaphoreHandle_t renderingMutex = nullptr;
  std::atomic<bool> updateRequired{false};

  State state = WIFI_SELECTION;
  std::string statusMessage;
  std::string errorMessage;

  const std::function<void()> onComplete;
  const Mode mode;

  void onWifiSelectionComplete(bool success);
  void performAuthentication();
  void requestRender();
  void presentPendingStateNow();

  static void taskTrampoline(void* param);
  [[noreturn]] void displayTaskLoop();
  void render();
};
