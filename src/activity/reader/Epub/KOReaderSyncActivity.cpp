/**
 * @file KOReaderSyncActivity.cpp
 * @brief Definitions for KOReaderSyncActivity.
 */

#include "KOReaderSyncActivity.h"

#include <GfxRenderer.h>
#include <WiFi.h>
#include <esp_heap_caps.h>
#include <esp_sntp.h>

#include <algorithm>

#include "KOReaderCredentialStore.h"
#include "KOReaderDocumentId.h"
#include "activity/network/WifiSelectionActivity.h"
#include "activity/page/components/global/Button.h"
#include "activity/page/SubPage.h"
#include "images/Computer.h"
#include "images/Download.h"
#include "images/Phone.h"
#include "images/Transfer.h"
#include "system/Fonts.h"
#include "system/LanguageManager.h"
#include "system/MappedInputManager.h"
#include "system/TimeZoneAutoDetect.h"

namespace {




constexpr uint32_t kDisplayTaskStack = 8192;

ButtonBounds startButtonBounds(const GfxRenderer& renderer, const int font) {
  const int width = Button::width(renderer, LanguageManager::translateText("Start Sync"), font);
  return {(renderer.getScreenWidth() - width) / 2, renderer.getScreenHeight() - Button::height - 30, width,
          Button::height};
}

int syncContentTop() {
  constexpr int headerTop = FREEINK_DEVICE_X4PRO ? 20 : 10;
  return headerTop + 40 + 20;
}

struct SyncActionButtons {
  ButtonBounds upload;
  ButtonBounds download;
};

constexpr int kSyncActionIconSize = 40;
constexpr int kSyncActionRightMargin = 20;
constexpr int kSyncActionBottomMargin = 20;
constexpr int kSyncIconSize = 72;
constexpr int kSyncIconGap = 28;
constexpr int kResultLabelHeight = 26;
constexpr int kResultLabelBottomMargin = 20;
constexpr int kResultDetailSpacing = 30;

SyncActionButtons syncActionButtons(const GfxRenderer& renderer, const int remoteY, const int localY) {
  const int width = renderer.getScreenWidth() - kSyncActionRightMargin * 2;
  const int bottom = renderer.getScreenHeight() - kSyncActionBottomMargin;
  return {{kSyncActionRightMargin, localY - 12, width, std::max(0, bottom - (localY - 12))},
          {kSyncActionRightMargin, remoteY, width, std::max(0, localY - 12 - remoteY)}};
}

ButtonBounds singleUploadButton(const GfxRenderer& renderer, const int font) {
  (void)font;
  return {renderer.getScreenWidth() - kSyncActionRightMargin - kSyncActionIconSize,
          renderer.getScreenHeight() - kSyncActionBottomMargin - kSyncActionIconSize, kSyncActionIconSize,
          kSyncActionIconSize};
}

void renderSyncActionIcon(const GfxRenderer& renderer, const ButtonBounds& bounds,
                          const BitmapRender::Orientation iconOrientation, const int yOffset = 0) {
  const int iconX = bounds.x + bounds.width - kSyncActionRightMargin - kSyncActionIconSize;
  const int iconY = bounds.y + std::max(0, (bounds.height - kSyncActionIconSize) / 2) + yOffset;
  renderer.bitmap.icon(Download, iconX, iconY, kSyncActionIconSize, kSyncActionIconSize, iconOrientation);
}

bool touchPointInBounds(MappedInputManager& input, const GfxRenderer& renderer, const ButtonBounds& bounds, int& x,
                        int& y) {
  if (!input.hasTouch()) return false;

  float tapX = 0.0f;
  float tapY = 0.0f;
  if (!input.wasTouchTapInScreen(renderer, tapX, tapY)) return false;

  x = static_cast<int>(tapX * renderer.getScreenWidth());
  y = static_cast<int>(tapY * renderer.getScreenHeight());
  return x >= bounds.x && x < bounds.x + bounds.width && y >= bounds.y && y < bounds.y + bounds.height;
}

void wifiOff() {
  if (esp_sntp_enabled()) {
    esp_sntp_stop();
  }
  WiFi.disconnect(false);
  delay(100);
  WiFi.mode(WIFI_OFF);
  delay(100);
}

void syncTimeWithNTP() {
  const unsigned long startedAt = millis();
#if FREEINK_DEVICE_PICCO
  INX_SERIAL.printf("[%lu] [PICCO][KOSYNC] ntp start wifi_status=%d ip=%s heap=%u\n", startedAt,
                    static_cast<int>(WiFi.status()), WiFi.localIP().toString().c_str(),
                    static_cast<unsigned>(ESP.getFreeHeap()));
#endif
  if (esp_sntp_enabled()) {
    esp_sntp_stop();
  }

  esp_sntp_setoperatingmode(ESP_SNTP_OPMODE_POLL);
  esp_sntp_setservername(0, "pool.ntp.org");
  esp_sntp_init();

  int retry = 0;
  const int maxRetries = 50;
  while (sntp_get_sync_status() != SNTP_SYNC_STATUS_COMPLETED && retry < maxRetries) {
    vTaskDelay(100 / portTICK_PERIOD_MS);
    retry++;
  }

  if (retry < maxRetries) {
    INX_SERIAL.printf("[%lu] [KOSync] NTP time synced\n", millis());
#if FREEINK_DEVICE_PICCO
    INX_SERIAL.printf("[%lu] [PICCO][KOSYNC] ntp done elapsed=%lu retries=%d\n", millis(), millis() - startedAt, retry);
#endif
    autoDetectTimeZone();
  } else {
    INX_SERIAL.printf("[%lu] [KOSync] NTP sync timeout, using fallback\n", millis());
#if FREEINK_DEVICE_PICCO
    INX_SERIAL.printf("[%lu] [PICCO][KOSYNC] ntp timeout elapsed=%lu retries=%d\n", millis(), millis() - startedAt,
                      retry);
#endif
  }
}

int renderSyncChrome(const GfxRenderer& renderer) {
  const int contentTop = SubPage::header(renderer, "KOReader Sync");
  const int iconGroupWidth = kSyncIconSize * 3 + kSyncIconGap * 2;
  const int iconX = (renderer.getScreenWidth() - iconGroupWidth) / 2;
  const int iconY = contentTop + 58;

  renderer.bitmap.icon(Phone, iconX, iconY, kSyncIconSize, kSyncIconSize);
  renderer.bitmap.icon(Transfer, iconX + kSyncIconSize + kSyncIconGap, iconY, kSyncIconSize, kSyncIconSize);
  renderer.bitmap.icon(Computer, iconX + (kSyncIconSize + kSyncIconGap) * 2, iconY, kSyncIconSize, kSyncIconSize);
  renderer.text.centered(systemFontIdForPointSize(8), iconY + kSyncIconSize + 12, "KOREADER", true,
                         EpdFontFamily::BOLD);
  return iconY + kSyncIconSize + 12;
}

void renderCenteredListRow(const GfxRenderer& renderer, const int y, const int height, const int font,
                           const char* text, const bool bold = false) {
  const int textY = y + (height - renderer.text.getLineHeight(font)) / 2;
  renderer.text.centered(font, textY, text, true, bold ? EpdFontFamily::BOLD : EpdFontFamily::REGULAR);
}

constexpr int kResultLeft = 20;
void renderLeftListRow(const GfxRenderer& renderer, const int y, const int height, const int font,
                       const char* text, const bool bold = false) {
  const int textY = y + (height - renderer.text.getLineHeight(font)) / 2;
  renderer.text.render(font, kResultLeft, textY, text, true,
                       bold ? EpdFontFamily::BOLD : EpdFontFamily::REGULAR);
}
}

void KOReaderSyncActivity::taskTrampoline(void* param) {
  auto* self = static_cast<KOReaderSyncActivity*>(param);
  self->displayTaskLoop();
}

void KOReaderSyncActivity::requestRender() {
  updateRequired.store(true, std::memory_order_release);
  if (displayTaskHandle) {
    xTaskNotifyGive(displayTaskHandle);
  }
}

void KOReaderSyncActivity::presentPendingStateNow() {
  if (subActivity || !renderingMutex || xSemaphoreTake(renderingMutex, 0) != pdTRUE) {
    return;
  }

  if (updateRequired.exchange(false, std::memory_order_acq_rel)) {
#if FREEINK_DEVICE_PICCO
    INX_SERIAL.printf("[%lu] [PICCO][KOSYNC] direct-state-present state=%d\n", millis(), static_cast<int>(state));
#endif
    render();
  }
  xSemaphoreGive(renderingMutex);
}

void KOReaderSyncActivity::onWifiSelectionComplete(const bool success) {
  exitActivity();

#if FREEINK_DEVICE_PICCO
  INX_SERIAL.printf("[%lu] [PICCO][KOSYNC] wifi-complete success=%d status=%d ip=%s heap=%u\n", millis(),
                    success ? 1 : 0, static_cast<int>(WiFi.status()), WiFi.localIP().toString().c_str(),
                    static_cast<unsigned>(ESP.getFreeHeap()));
#endif

  if (!success) {
    INX_SERIAL.printf("[%lu] [KOSync] WiFi connection failed, exiting\n", millis());
    onCancel();
    return;
  }

  INX_SERIAL.printf("[%lu] [KOSync] WiFi connected, starting sync\n", millis());

  xSemaphoreTake(renderingMutex, portMAX_DELAY);
  state = SYNCING;
  statusMessage = "Syncing time...";
  xSemaphoreGive(renderingMutex);
  requestRender();

  syncTimeWithNTP();

  xSemaphoreTake(renderingMutex, portMAX_DELAY);
  statusMessage = "Calculating document hash...";
  xSemaphoreGive(renderingMutex);
  requestRender();

  performSync();
}

void KOReaderSyncActivity::performSync() {
  const unsigned long startedAt = millis();
#if FREEINK_DEVICE_PICCO
  INX_SERIAL.printf("[%lu] [PICCO][KOSYNC] sync start path=%s match_method=%d heap=%u\n", startedAt, epubPath.c_str(),
                    static_cast<int>(KOREADER_STORE.getMatchMethod()), static_cast<unsigned>(ESP.getFreeHeap()));
#endif
  if (KOREADER_STORE.getMatchMethod() == DocumentMatchMethod::FILENAME) {
    documentHash = KOReaderDocumentId::calculateFromFilename(epubPath);
  } else {
    documentHash = KOReaderDocumentId::calculate(epubPath);
  }
  if (documentHash.empty()) {
#if FREEINK_DEVICE_PICCO
    INX_SERIAL.printf("[%lu] [PICCO][KOSYNC] hash failed elapsed=%lu\n", millis(), millis() - startedAt);
#endif
    xSemaphoreTake(renderingMutex, portMAX_DELAY);
    state = SYNC_FAILED;
    statusMessage = "Failed to calculate document hash";
    xSemaphoreGive(renderingMutex);
    requestRender();
    return;
  }

  INX_SERIAL.printf("[%lu] [KOSync] Document hash: %s\n", millis(), documentHash.c_str());
#if FREEINK_DEVICE_PICCO
  INX_SERIAL.printf("[%lu] [PICCO][KOSYNC] hash ready elapsed=%lu hash_bytes=%u\n", millis(), millis() - startedAt,
                    static_cast<unsigned>(documentHash.size()));
#endif

  xSemaphoreTake(renderingMutex, portMAX_DELAY);
  statusMessage = "Fetching remote progress...";
  xSemaphoreGive(renderingMutex);
  requestRender();
  vTaskDelay(10 / portTICK_PERIOD_MS);

  const unsigned long requestStartedAt = millis();
  const auto result = KOReaderSyncClient::getProgress(documentHash, remoteProgress);
#if FREEINK_DEVICE_PICCO
  INX_SERIAL.printf("[%lu] [PICCO][KOSYNC] remote-progress done elapsed=%lu result=%d http=%d total=%lu heap=%u\n", millis(),
                    millis() - requestStartedAt, static_cast<int>(result), KOReaderSyncClient::lastHttpCode,
                    millis() - startedAt, static_cast<unsigned>(ESP.getFreeHeap()));
#endif

  if (result == KOReaderSyncClient::NOT_FOUND) {
    xSemaphoreTake(renderingMutex, portMAX_DELAY);
    state = NO_REMOTE_PROGRESS;
    hasRemoteProgress = false;
    xSemaphoreGive(renderingMutex);
    requestRender();
    return;
  }

  if (result != KOReaderSyncClient::OK) {
    xSemaphoreTake(renderingMutex, portMAX_DELAY);
    state = SYNC_FAILED;
    statusMessage = KOReaderSyncClient::errorString(result);
    xSemaphoreGive(renderingMutex);
    requestRender();
    return;
  }

  hasRemoteProgress = true;
  KOReaderPosition koPos = {remoteProgress.progress, remoteProgress.percentage};
  remotePosition = ProgressMapper::toCrossPoint(epub, koPos, currentSpineIndex, totalPagesInSpine);

  xSemaphoreTake(renderingMutex, portMAX_DELAY);
  state = SHOWING_RESULT;

  if (localProgress.percentage > remoteProgress.percentage) {
    selectedOption = 1;
  } else {
    selectedOption = 0;
  }
  xSemaphoreGive(renderingMutex);
#if FREEINK_DEVICE_PICCO
  INX_SERIAL.printf("[%lu] [PICCO][KOSYNC] result-ready state=%d subactivity=%d\n", millis(), static_cast<int>(state),
                    subActivity ? 1 : 0);
#endif
  requestRender();

  // The fetch can finish while the display task is asleep or still draining
  // the previous progress frame. Present the result directly when the parent
  // owns the screen so the state transition cannot remain visually stale.
  presentPendingStateNow();
}

void KOReaderSyncActivity::performUpload() {
  const unsigned long startedAt = millis();
#if FREEINK_DEVICE_PICCO
  INX_SERIAL.printf("[%lu] [PICCO][KOSYNC] upload start hash_bytes=%u heap=%u\n", startedAt,
                    static_cast<unsigned>(documentHash.size()), static_cast<unsigned>(ESP.getFreeHeap()));
#endif
  xSemaphoreTake(renderingMutex, portMAX_DELAY);
  state = UPLOADING;
  statusMessage = "Uploading progress...";
  xSemaphoreGive(renderingMutex);
  requestRender();
  vTaskDelay(10 / portTICK_PERIOD_MS);

  KOReaderProgress progress;
  progress.document = documentHash;
  progress.progress = localProgress.xpath;
  progress.percentage = localProgress.percentage;
  progress.title = epub->getTitle();
  progress.authors = epub->getAuthor();
  const size_t slash = epubPath.rfind('/');
  progress.filename = (slash == std::string::npos) ? epubPath : epubPath.substr(slash + 1);

  const unsigned long requestStartedAt = millis();
  const auto result = KOReaderSyncClient::updateProgress(progress);
#if FREEINK_DEVICE_PICCO
  INX_SERIAL.printf("[%lu] [PICCO][KOSYNC] upload request done elapsed=%lu result=%d http=%d total=%lu heap=%u\n", millis(),
                    millis() - requestStartedAt, static_cast<int>(result), KOReaderSyncClient::lastHttpCode,
                    millis() - startedAt, static_cast<unsigned>(ESP.getFreeHeap()));
#endif

  if (result != KOReaderSyncClient::OK) {
    wifiOff();
    xSemaphoreTake(renderingMutex, portMAX_DELAY);
    state = SYNC_FAILED;
    statusMessage = KOReaderSyncClient::errorString(result);
    xSemaphoreGive(renderingMutex);
    requestRender();
    presentPendingStateNow();
    return;
  }

  wifiOff();
  xSemaphoreTake(renderingMutex, portMAX_DELAY);
  state = UPLOAD_COMPLETE;
  xSemaphoreGive(renderingMutex);
  requestRender();
  presentPendingStateNow();
}

void KOReaderSyncActivity::onEnter() {
  ActivityWithSubactivity::onEnter();

  renderingMutex = xSemaphoreCreateMutex();

  const BaseType_t taskResult = xTaskCreateWithCaps(&KOReaderSyncActivity::taskTrampoline, "KOSyncTask",
                                                    kDisplayTaskStack, this, 1, &displayTaskHandle,
                                                    MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);

#if FREEINK_DEVICE_PICCO
  INX_SERIAL.printf("[%lu] [PICCO][KOSYNC] enter credentials=%d wifi_status=%d ssid=%s ip=%s heap=%u\n", millis(),
                    KOREADER_STORE.hasCredentials() ? 1 : 0, static_cast<int>(WiFi.status()), WiFi.SSID().c_str(),
                    WiFi.localIP().toString().c_str(), static_cast<unsigned>(ESP.getFreeHeap()));
  INX_SERIAL.printf("[%lu] [PICCO][KOSYNC] display-task result=%d handle=%p\n", millis(), static_cast<int>(taskResult),
                    displayTaskHandle);
#endif

  if (!KOREADER_STORE.hasCredentials()) {
    state = NO_CREDENTIALS;
    requestRender();
    return;
  }

  state = IDLE;
  requestRender();
}

void KOReaderSyncActivity::startSync() {
  if (!KOREADER_STORE.hasCredentials() || state != IDLE) {
    return;
  }

  INX_SERIAL.printf("[%lu] [KOSync] Turning on WiFi...\n", millis());
  WiFi.mode(WIFI_STA);

#if FREEINK_DEVICE_PICCO
  INX_SERIAL.printf("[%lu] [PICCO][KOSYNC] start-sync wifi_status=%d ssid=%s ip=%s sleep=%d heap=%u\n", millis(),
                    static_cast<int>(WiFi.status()), WiFi.SSID().c_str(), WiFi.localIP().toString().c_str(),
                    static_cast<int>(WiFi.getSleep()), static_cast<unsigned>(ESP.getFreeHeap()));
#endif

  if (WiFi.status() == WL_CONNECTED) {
    INX_SERIAL.printf("[%lu] [KOSync] Already connected to WiFi\n", millis());
    state = SYNCING;
    statusMessage = "Syncing time...";
  requestRender();

      xTaskCreateWithCaps(
        [](void* param) {
          auto* self = static_cast<KOReaderSyncActivity*>(param);

          syncTimeWithNTP();
          xSemaphoreTake(self->renderingMutex, portMAX_DELAY);
          self->statusMessage = "Calculating document hash...";
          xSemaphoreGive(self->renderingMutex);
          self->requestRender();
          self->performSync();
          vTaskDelete(nullptr);
        },
        "SyncTask", 4096, this, 1, nullptr, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    return;
  }

  INX_SERIAL.printf("[%lu] [KOSync] Launching WifiSelectionActivity...\n", millis());
  enterNewActivity(new WifiSelectionActivity(renderer, mappedInput,
                                             [this](const bool connected) { onWifiSelectionComplete(connected); }));
}

void KOReaderSyncActivity::onExit() {
  ActivityWithSubactivity::onExit();

#if FREEINK_DEVICE_PICCO
  INX_SERIAL.printf("[%lu] [PICCO][KOSYNC] exit state=%d wifi_status=%d heap=%u\n", millis(), static_cast<int>(state),
                    static_cast<int>(WiFi.status()), static_cast<unsigned>(ESP.getFreeHeap()));
#endif

  wifiOff();

  xSemaphoreTake(renderingMutex, portMAX_DELAY);
  if (displayTaskHandle) {
    vTaskDeleteWithCaps(displayTaskHandle);
    displayTaskHandle = nullptr;
  }
  vSemaphoreDelete(renderingMutex);
  renderingMutex = nullptr;
}

void KOReaderSyncActivity::displayTaskLoop() {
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

void KOReaderSyncActivity::render() {
#if FREEINK_DEVICE_PICCO
  INX_SERIAL.printf("[%lu] [PICCO][KOSYNC] render state=%d subactivity=%d\n", millis(), static_cast<int>(state),
                    subActivity ? 1 : 0);
#endif
  if (subActivity) {
    updateRequired.store(true, std::memory_order_release);
    return;
  }

  // Picco uses a dual framebuffer.  Re-seed the write buffer from the frame
  // currently shown before replacing it, then submit the result asynchronously
  // so the main loop can drain the panel refresh and present the new state.
  renderer.syncWriteBufferFromActive();
  renderer.clearScreen();
  const int chromeBottom = renderSyncChrome(renderer);
  const int font = systemFontId();
  const int pageWidth = renderer.getScreenWidth();
  const int pageHeight = renderer.getScreenHeight();
  const int contentCenterY = chromeBottom + (pageHeight - chromeBottom) / 2;

  if (state == NO_CREDENTIALS) {
    renderer.text.centered(font, contentCenterY - 20, "No credentials configured", true,
                           EpdFontFamily::BOLD);
    renderer.text.centered(font, contentCenterY + 20, "Set up KOReader account in Settings");

    const auto labels = mappedInput.mapLabels("Back", "", "", "");
    renderer.displayBuffer();
    return;
  }

  if (state == IDLE) {
    renderer.text.centered(font, contentCenterY - 30, "Ready to sync this book", true,
                           EpdFontFamily::BOLD);
    Button::render(renderer, startButtonBounds(renderer, font), LanguageManager::translateText("Start Sync"), true,
                   font);
    renderer.displayBuffer();
    return;
  }

  if (state == SYNCING || state == UPLOADING) {
    const int rowY = contentCenterY - 33;
    renderCenteredListRow(renderer, rowY, 66, font, LanguageManager::translateText(statusMessage.c_str()), true);
    renderer.displayBuffer();
    return;
  }

  if (state == SHOWING_RESULT) {
    const int remoteTocIndex = epub->getTocIndexForSpineIndex(remotePosition.spineIndex);
    const std::string remoteChapter = (remoteTocIndex >= 0)
                                          ? epub->getTocItem(remoteTocIndex).title
                                          : ("Section " + std::to_string(remotePosition.spineIndex + 1));
    const std::string localChapter =
        !localChapterName.empty() ? localChapterName : ("Section " + std::to_string(currentSpineIndex + 1));

    const bool hasDevice = !remoteProgress.device.empty();
    const int localOffset = hasDevice ? 169 : 149;
    const int localContentHeight = kResultLabelHeight + kResultLabelBottomMargin +
                                   kResultDetailSpacing * 3 + renderer.text.getLineHeight(font);
    const int blockHeight = localOffset + localContentHeight;
    const int sectionsBottom = renderer.getScreenHeight() - kSyncActionBottomMargin;
    const int available = sectionsBottom - chromeBottom;
    const int remoteY = chromeBottom + (available > blockHeight ? (available - blockHeight) / 2 : 24);
    const int downloadY = remoteY - kResultLabelBottomMargin;

    renderLeftListRow(renderer, downloadY, kResultLabelHeight, font, "Download", true);
    renderer.text.render(font, kResultLeft, downloadY + kResultLabelHeight + kResultLabelBottomMargin,
                         remoteChapter.c_str(), true);
    char remotePageStr[64];
    snprintf(remotePageStr, sizeof(remotePageStr), "Page %d", remotePosition.pageNumber + 1);
    const int remotePageY = downloadY + kResultLabelHeight + kResultLabelBottomMargin + kResultDetailSpacing;
    renderer.text.render(font, kResultLeft, remotePageY, remotePageStr, true);
    char remotePercentStr[64];
    snprintf(remotePercentStr, sizeof(remotePercentStr), "%.2f%% overall", remoteProgress.percentage * 100);
    renderer.text.render(font, kResultLeft, remotePageY + kResultDetailSpacing, remotePercentStr, true);

    if (hasDevice) {
      char deviceStr[64];
      snprintf(deviceStr, sizeof(deviceStr), "From: %s", remoteProgress.device.c_str());
      renderer.text.render(font, kResultLeft, remotePageY + kResultDetailSpacing * 2, deviceStr, true);
    }

    const int localY = remoteY + localOffset;
    const int dividerY = localY - 12;
    renderer.line.render(20, dividerY, pageWidth - 20, dividerY, true, LineRender::Style::Dotted);
    renderer.line.render(20, dividerY + 1, pageWidth - 20, dividerY + 1, true, LineRender::Style::Dotted);
    renderLeftListRow(renderer, localY, kResultLabelHeight, font, "Upload", true);
    renderer.text.render(font, kResultLeft, localY + kResultLabelHeight + kResultLabelBottomMargin,
                         localChapter.c_str(), true);
    char localPageStr[64];
    snprintf(localPageStr, sizeof(localPageStr), "Page %d/%d", currentPage + 1, totalPagesInSpine);
    const int localPageY = localY + kResultLabelHeight + kResultLabelBottomMargin + kResultDetailSpacing;
    renderer.text.render(font, kResultLeft, localPageY, localPageStr, true);
    char localPercentStr[64];
    snprintf(localPercentStr, sizeof(localPercentStr), "%.2f%% overall", localProgress.percentage * 100);
    renderer.text.render(font, kResultLeft, localPageY + kResultDetailSpacing, localPercentStr, true);
    renderer.text.render(font, kResultLeft, localPageY + kResultDetailSpacing * 2,
                         "From: Current Progress", true);

    const SyncActionButtons actions = syncActionButtons(renderer, downloadY, localY);
    const int uploadContentIconY = localY + (localContentHeight - kSyncActionIconSize) / 2;
    const int uploadDefaultIconY = actions.upload.y +
                                   std::max(0, (actions.upload.height - kSyncActionIconSize) / 2);
    renderSyncActionIcon(renderer, actions.upload, BitmapRender::Orientation::Rotate180,
                         uploadContentIconY - uploadDefaultIconY);
    renderSyncActionIcon(renderer, actions.download, BitmapRender::Orientation::None);

    const auto labels = mappedInput.mapLabels("Back", "Select", "Dir Up", "Dir Down");
#if FREEINK_DEVICE_PICCO
    INX_SERIAL.printf("[%lu] [PICCO][KOSYNC] present result async state=%d\n", millis(), static_cast<int>(state));
#endif
    renderer.displayBufferAsync(HalDisplay::FAST_REFRESH);
    return;
  }

  if (state == NO_REMOTE_PROGRESS) {
    renderer.text.centered(font, contentCenterY - 20, "No remote progress found", true,
                           EpdFontFamily::BOLD);
    renderer.text.centered(font, contentCenterY + 20, "Upload current position?");
    renderSyncActionIcon(renderer, singleUploadButton(renderer, font), BitmapRender::Orientation::Rotate180);

    const auto labels = mappedInput.mapLabels("Cancel", "Upload", "", "");
    renderer.displayBuffer();
    return;
  }

  if (state == UPLOAD_COMPLETE) {
    renderer.text.centered(font, contentCenterY, "Progress uploaded!", true, EpdFontFamily::BOLD);

    const auto labels = mappedInput.mapLabels("Back", "", "", "");
    renderer.displayBuffer();
    return;
  }

  if (state == SYNC_FAILED) {
    renderer.text.centered(font, contentCenterY - 20, "Sync failed", true, EpdFontFamily::BOLD);
    renderer.text.centered(font, contentCenterY + 20, statusMessage.c_str());

    const auto labels = mappedInput.mapLabels("Back", "", "", "");
    renderer.displayBuffer();
    return;
  }
}

void KOReaderSyncActivity::loop() {
  if (subActivity) {
    subActivity->loop();
    return;
  }

  if (SubPage::closeInput(renderer, mappedInput, onCancel)) {
    return;
  }

  if (state == IDLE) {
    bool start = mappedInput.wasReleased(MappedInputManager::Button::Confirm);
    int tapX = 0;
    int tapY = 0;
    if (!start) start = touchPointInBounds(mappedInput, renderer, startButtonBounds(renderer, systemFontId()), tapX, tapY);
    if (start) {
      startSync();
      return;
    }
    if (mappedInput.wasReleased(MappedInputManager::Button::Back)) {
      onCancel();
    }
    return;
  }

  if (state == NO_CREDENTIALS || state == SYNC_FAILED || state == UPLOAD_COMPLETE) {
    if (mappedInput.wasReleased(MappedInputManager::Button::Back)) {
      onCancel();
    }
    return;
  }

  if (state == SHOWING_RESULT) {
    const int chromeBottom = syncContentTop() + 92;
    const int font = systemFontId();
    const bool hasDevice = !remoteProgress.device.empty();
    const int localOffset = hasDevice ? 169 : 149;
    const int blockHeight = localOffset + 106 + renderer.text.getLineHeight(font);
    const int sectionsBottom = renderer.getScreenHeight() - kSyncActionBottomMargin;
    const int available = sectionsBottom - chromeBottom;
    const int remoteY = chromeBottom + (available > blockHeight ? (available - blockHeight) / 2 : 24);
    const int downloadY = remoteY - kResultLabelBottomMargin;
    const int localY = remoteY + localOffset;
    const SyncActionButtons actions = syncActionButtons(renderer, downloadY, localY);
    if (mappedInput.hasTouch()) {
      float tapNx = 0.0f;
      float tapNy = 0.0f;
      if (mappedInput.wasTouchTapInScreen(renderer, tapNx, tapNy)) {
        const int tapX = static_cast<int>(tapNx * renderer.getScreenWidth());
        const int tapY = static_cast<int>(tapNy * renderer.getScreenHeight());
        const auto inside = [tapX, tapY](const ButtonBounds& bounds) {
          return tapX >= bounds.x && tapX < bounds.x + bounds.width && tapY >= bounds.y &&
                 tapY < bounds.y + bounds.height;
        };
        if (inside(actions.download)) {
          selectedOption = 0;
          onSyncComplete(remotePosition.spineIndex, remotePosition.pageNumber);
          return;
        }
        if (inside(actions.upload)) {
          selectedOption = 1;
          performUpload();
          return;
        }
      }
    }

    if (mappedInput.wasReleased(MappedInputManager::Button::Up) ||
        mappedInput.wasReleased(MappedInputManager::Button::Left) ||
        mappedInput.wasReleased(MappedInputManager::Button::Down) ||
        mappedInput.wasReleased(MappedInputManager::Button::Right)) {
      selectedOption = (selectedOption + 1) % 2;
      requestRender();
    }

    if (mappedInput.wasReleased(MappedInputManager::Button::Confirm)) {
      if (selectedOption == 0) {
        onSyncComplete(remotePosition.spineIndex, remotePosition.pageNumber);
      } else {
        performUpload();
      }
    }

    if (mappedInput.wasReleased(MappedInputManager::Button::Back)) {
      onCancel();
    }
    return;
  }

  if (state == NO_REMOTE_PROGRESS) {
    int tapX = 0;
    int tapY = 0;
    const ButtonBounds uploadBounds = singleUploadButton(renderer, systemFontId());
    const bool upload = touchPointInBounds(mappedInput, renderer, uploadBounds, tapX, tapY);
    if (mappedInput.wasReleased(MappedInputManager::Button::Confirm)) {
      if (documentHash.empty()) {
        if (KOREADER_STORE.getMatchMethod() == DocumentMatchMethod::FILENAME) {
          documentHash = KOReaderDocumentId::calculateFromFilename(epubPath);
        } else {
          documentHash = KOReaderDocumentId::calculate(epubPath);
        }
      }
      performUpload();
    } else if (upload) {
      if (documentHash.empty()) {
        if (KOREADER_STORE.getMatchMethod() == DocumentMatchMethod::FILENAME) {
          documentHash = KOReaderDocumentId::calculateFromFilename(epubPath);
        } else {
          documentHash = KOReaderDocumentId::calculate(epubPath);
        }
      }
      performUpload();
    }

    if (mappedInput.wasReleased(MappedInputManager::Button::Back)) {
      onCancel();
    }
    return;
  }
}
