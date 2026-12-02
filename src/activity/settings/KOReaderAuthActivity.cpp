/**
 * @file KOReaderAuthActivity.cpp
 * @brief Definitions for KOReaderAuthActivity.
 */

#include "KOReaderAuthActivity.h"

#include <GfxRenderer.h>
#include <WiFi.h>
#include <esp_heap_caps.h>

#include "activity/page/SubPage.h"
#include "KOReaderCredentialStore.h"
#include "KOReaderSyncClient.h"
#include "activity/network/WifiSelectionActivity.h"
#include "system/Fonts.h"
#include "system/LanguageManager.h"
#include "system/MappedInputManager.h"

namespace {
constexpr uint32_t kDisplayTaskStack = 8192;
constexpr uint32_t kAuthTaskStack = 8192;
}

void KOReaderAuthActivity::taskTrampoline(void* param) {
  auto* self = static_cast<KOReaderAuthActivity*>(param);
  self->displayTaskLoop();
}

void KOReaderAuthActivity::requestRender() {
  updateRequired.store(true, std::memory_order_release);
  if (displayTaskHandle) {
    xTaskNotifyGive(displayTaskHandle);
  }
}

void KOReaderAuthActivity::presentPendingStateNow() {
  if (subActivity || !renderingMutex || xSemaphoreTake(renderingMutex, 0) != pdTRUE) {
    return;
  }

  if (updateRequired.exchange(false, std::memory_order_acq_rel)) {
#if FREEINK_DEVICE_PICCO
    INX_SERIAL.printf("[%lu] [PICCO][KOAUTH] direct-state-present state=%d\n", millis(), static_cast<int>(state));
#endif
    render();
  }
  xSemaphoreGive(renderingMutex);
}

void KOReaderAuthActivity::onWifiSelectionComplete(const bool success) {
  exitActivity();

#if FREEINK_DEVICE_PICCO
  INX_SERIAL.printf("[%lu] [PICCO][KOAUTH] wifi-complete success=%d status=%d ip=%s heap=%u\n", millis(),
                    success ? 1 : 0, static_cast<int>(WiFi.status()), WiFi.localIP().toString().c_str(),
                    static_cast<unsigned>(ESP.getFreeHeap()));
#endif

  if (!success) {
    xSemaphoreTake(renderingMutex, portMAX_DELAY);
    state = FAILED;
    errorMessage = "WiFi connection failed";
    xSemaphoreGive(renderingMutex);
    requestRender();
    presentPendingStateNow();
    return;
  }

  xSemaphoreTake(renderingMutex, portMAX_DELAY);
  state = AUTHENTICATING;
  statusMessage = mode == Mode::SIGN_UP ? "Creating account..." : "Authenticating...";
  xSemaphoreGive(renderingMutex);
  requestRender();

  performAuthentication();
}

void KOReaderAuthActivity::performAuthentication() {
  const unsigned long startedAt = millis();
#if FREEINK_DEVICE_PICCO
  INX_SERIAL.printf("[%lu] [PICCO][KOAUTH] request start mode=%s wifi_status=%d ip=%s heap=%u\n", startedAt,
                    mode == Mode::SIGN_UP ? "signup" : "authenticate", static_cast<int>(WiFi.status()),
                    WiFi.localIP().toString().c_str(), static_cast<unsigned>(ESP.getFreeHeap()));
#endif
  const auto result = mode == Mode::SIGN_UP ? KOReaderSyncClient::createUser() : KOReaderSyncClient::authenticate();

#if FREEINK_DEVICE_PICCO
  INX_SERIAL.printf("[%lu] [PICCO][KOAUTH] request done elapsed=%lu result=%d http=%d wifi_status=%d heap=%u\n", millis(),
                    millis() - startedAt, static_cast<int>(result), KOReaderSyncClient::lastHttpCode,
                    static_cast<int>(WiFi.status()), static_cast<unsigned>(ESP.getFreeHeap()));
#endif

  xSemaphoreTake(renderingMutex, portMAX_DELAY);
  if (result == KOReaderSyncClient::OK) {
    state = SUCCESS;
    statusMessage = mode == Mode::SIGN_UP ? "Account created!" : "Successfully authenticated!";
  } else {
    state = FAILED;
    errorMessage = result == KOReaderSyncClient::USER_EXISTS ? "Username is already registered"
                                                              : KOReaderSyncClient::errorString(result);
  }
  xSemaphoreGive(renderingMutex);
  requestRender();
  presentPendingStateNow();
}

void KOReaderAuthActivity::onEnter() {
  ActivityWithSubactivity::onEnter();

  renderingMutex = xSemaphoreCreateMutex();

  xTaskCreateWithCaps(&KOReaderAuthActivity::taskTrampoline, "KOAuthTask", kDisplayTaskStack, this, 1,
                      &displayTaskHandle, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);

#if FREEINK_DEVICE_PICCO
  INX_SERIAL.printf("[%lu] [PICCO][KOAUTH] enter mode=%s credentials=%d wifi_status=%d ssid=%s ip=%s heap=%u\n", millis(),
                    mode == Mode::SIGN_UP ? "signup" : "authenticate", KOREADER_STORE.hasCredentials() ? 1 : 0,
                    static_cast<int>(WiFi.status()), WiFi.SSID().c_str(), WiFi.localIP().toString().c_str(),
                    static_cast<unsigned>(ESP.getFreeHeap()));
#endif

  WiFi.mode(WIFI_STA);

  if (WiFi.status() == WL_CONNECTED) {
#if FREEINK_DEVICE_PICCO
    INX_SERIAL.printf("[%lu] [PICCO][KOAUTH] existing-wifi path\n", millis());
#endif
    state = AUTHENTICATING;
    statusMessage = mode == Mode::SIGN_UP ? "Creating account..." : "Authenticating...";
    requestRender();

    xTaskCreateWithCaps(
        [](void* param) {
          auto* self = static_cast<KOReaderAuthActivity*>(param);
          self->performAuthentication();
          vTaskDeleteWithCaps(nullptr);
        },
        "AuthTask", kAuthTaskStack, this, 1, nullptr, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    return;
  }

  enterNewActivity(new WifiSelectionActivity(renderer, mappedInput,
                                             [this](const bool connected) { onWifiSelectionComplete(connected); }));
}

void KOReaderAuthActivity::onExit() {
  ActivityWithSubactivity::onExit();

#if FREEINK_DEVICE_PICCO
  INX_SERIAL.printf("[%lu] [PICCO][KOAUTH] exit state=%d wifi_status=%d heap=%u\n", millis(), static_cast<int>(state),
                    static_cast<int>(WiFi.status()), static_cast<unsigned>(ESP.getFreeHeap()));
#endif

  WiFi.disconnect(false);
  delay(100);
  WiFi.mode(WIFI_OFF);
  delay(100);

  xSemaphoreTake(renderingMutex, portMAX_DELAY);
  if (displayTaskHandle) {
    vTaskDeleteWithCaps(displayTaskHandle);
    displayTaskHandle = nullptr;
  }
  vSemaphoreDelete(renderingMutex);
  renderingMutex = nullptr;
}

void KOReaderAuthActivity::displayTaskLoop() {
  while (true) {
    ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(10));
    if (updateRequired.exchange(false, std::memory_order_acq_rel)) {
      if (subActivity) {
        updateRequired.store(true, std::memory_order_release);
        continue;
      }
      xSemaphoreTake(renderingMutex, portMAX_DELAY);
      render();
      xSemaphoreGive(renderingMutex);
    }
  }
}

void KOReaderAuthActivity::render() {
#if FREEINK_DEVICE_PICCO
  INX_SERIAL.printf("[%lu] [PICCO][KOAUTH] render state=%d subactivity=%d\n", millis(), static_cast<int>(state),
                    subActivity ? 1 : 0);
#endif
  if (subActivity) {
    updateRequired.store(true, std::memory_order_release);
    return;
  }

  renderer.clearScreen();
  SubPage::header(renderer, mode == Mode::SIGN_UP ? "KOReader Sign Up" : "KOReader Auth");

  if (state == AUTHENTICATING) {
    renderer.text.centered(systemFontId(), 300, statusMessage.c_str(), true, EpdFontFamily::BOLD);
    renderer.displayBuffer();
    return;
  }

  if (state == SUCCESS) {
    renderer.text.centered(systemFontId(), 280, mode == Mode::SIGN_UP ? "Account created!" : "Success!", true,
                           EpdFontFamily::BOLD);
    renderer.text.centered(systemFontId(), 320, "KOReader sync is ready to use");

    const auto labels = mappedInput.mapLabels("Done", "", "", "");
    renderer.displayBuffer();
    return;
  }

  if (state == FAILED) {
    renderer.text.centered(systemFontId(), 280, mode == Mode::SIGN_UP ? "Sign-up failed" : "Authentication Failed",
                           true, EpdFontFamily::BOLD);
    renderer.text.centered(systemFontId(), 320, LanguageManager::translateText(errorMessage.c_str()));

    const auto labels = mappedInput.mapLabels("Back", "", "", "");
    renderer.displayBuffer();
    return;
  }
}

void KOReaderAuthActivity::loop() {
  if (subActivity) {
    subActivity->loop();
    return;
  }

  if (SubPage::closeInput(renderer, mappedInput, onComplete)) return;

  if ((state == SUCCESS || state == FAILED) && mappedInput.hasTouch()) {
    float tapNx = 0.0f;
    float tapNy = 0.0f;
    if (mappedInput.wasTouchTapInScreen(renderer, tapNx, tapNy)) {
      onComplete();
      return;
    }
  }

  if (state == SUCCESS || state == FAILED) {
    if (mappedInput.wasPressed(MappedInputManager::Button::Back) ||
        mappedInput.wasPressed(MappedInputManager::Button::Confirm)) {
      onComplete();
    }
  }
}
