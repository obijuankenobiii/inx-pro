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
#include <utility>

#include "KOReaderCredentialStore.h"
#include "KOReaderDocumentId.h"
#include "EpubAnnotations.h"
#include "EpubAnnotationStorage.h"
#include "activity/network/WifiSelectionActivity.h"
#include "activity/page/components/global/Button.h"
#include "activity/page/components/widget/BaseCarousel.h"
#include "activity/page/SubPage.h"
#include "activity/page/navigation/Menu.h"
#include "images/ArrowLeft.h"
#include "images/Download.h"
#include "system/Fonts.h"
#include "system/FontManager.h"
#include "system/Bluetooth.h"
#include "system/LanguageManager.h"
#include "system/MappedInputManager.h"
#include "system/TimeZoneAutoDetect.h"
#include "state/Statistics.h"
#include "state/HomeTheme.h"

#if FREEINK_DEVICE_X4PRO
#include "images/X4ProWifiTransferSetup.h"
#elif FREEINK_DEVICE_STICKY || FREEINK_DEVICE_MURPHY_M4
#include "images/MurphyStickyWifiTransferSetup.h"
#else
#include "images/WifiTransferSetup.h"
#endif

namespace {




constexpr uint32_t kDisplayTaskStack = 8192;
constexpr int kSyncImageWidth = 400;
constexpr int kSyncImageHeight = 200;
constexpr int kSyncImageGap = 15;
constexpr int kSyncCardPadding = 20;
constexpr int kSyncCardBottomMargin = 20;
constexpr int kSyncActionRightMargin = 20;
constexpr int kSyncStateLineGap = 8;
constexpr uint32_t kSyncFontTrimHeapThreshold = 70000;

#if FREEINK_DEVICE_X4PRO
const uint8_t* const kSyncSetupImage = X4ProWifiTransferSetup;
#elif FREEINK_DEVICE_STICKY || FREEINK_DEVICE_MURPHY_M4
const uint8_t* const kSyncSetupImage = MurphyStickyWifiTransferSetup;
#else
const uint8_t* const kSyncSetupImage = WifiTransferSetup;
#endif

struct SyncCardLayout {
  int x;
  int y;
  int width;
  int height;
};

int syncContentTop();
bool landscapeSync(const GfxRenderer& renderer) {
  return renderer.getScreenWidth() > renderer.getScreenHeight();
}

int syncArtworkHeight(const GfxRenderer& renderer) {
  return landscapeSync(renderer) ? std::min(100, renderer.getScreenHeight() / 6) : kSyncImageHeight;
}

int syncArtworkBottom(const GfxRenderer& renderer) { return syncContentTop() + syncArtworkHeight(renderer); }

void trimFontsBeforeTls(SemaphoreHandle_t renderingMutex) {
  if (FontManager::getLoadedFontCount() == 0 ||
      heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT) >= kSyncFontTrimHeapThreshold) {
    return;
  }

  // Language fallback fonts and reader SD fonts keep small control structures in
  // internal DRAM. TLS cannot use PSRAM for those allocations, so release them
  // while the sync request is in flight. The reader reloads its selected font
  // when the book is drawn again.
  if (renderingMutex) {
    xSemaphoreTake(renderingMutex, portMAX_DELAY);
  }
  INX_SERIAL.printf("[%lu] [KOSYNC][RAM] trimming %d SD fonts before TLS internal=%u psram=%u\n", millis(),
                    FontManager::getLoadedFontCount(),
                    static_cast<unsigned>(heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT)),
                    static_cast<unsigned>(heap_caps_get_free_size(MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT)));
  FontManager::unloadAllSDFonts();
  if (renderingMutex) {
    xSemaphoreGive(renderingMutex);
  }
}

int syncFooterTop(const GfxRenderer& renderer) {
  return renderer.getScreenHeight() - kSyncCardBottomMargin - Button::height - kSyncCardPadding;
}

SyncCardLayout syncCardLayout(const GfxRenderer& renderer) {
  const int panelY = syncArtworkBottom(renderer) + kSyncImageGap;
  const int x = kSyncCardPadding;
  const int y = panelY + kSyncCardPadding;
  const int width = renderer.getScreenWidth() - kSyncCardPadding * 2;
  const int bottom = renderer.getScreenHeight() - kSyncCardBottomMargin;
  return {x, y, width, std::max(1, bottom - y)};
}

SyncCardLayout syncStatusCardLayout(const GfxRenderer& renderer, const bool multiline) {
  const int panelY = syncArtworkBottom(renderer) + kSyncImageGap;
  const int panelBottom = syncFooterTop(renderer);
  const int width = renderer.getScreenWidth() - kSyncCardPadding * 2;
  const int y = panelY + kSyncCardPadding;
  const int lineHeight = renderer.text.getLineHeight(systemFontId());
  const int contentHeight = lineHeight * (multiline ? 2 : 1) + (multiline ? kSyncStateLineGap : 0);
  const int desiredHeight = contentHeight + kSyncCardPadding * 2;
  const int height = std::min(desiredHeight, std::max(1, panelBottom - y));
  return {kSyncCardPadding, y, width, height};
}

struct SyncResultCardLayouts {
  SyncCardLayout download;
  SyncCardLayout upload;
};

SyncResultCardLayouts syncResultCardLayouts(const GfxRenderer& renderer) {
  const int panelY = syncArtworkBottom(renderer) + kSyncImageGap;
  const int top = panelY + kSyncCardPadding;
  const int bottom = syncFooterTop(renderer);
  const int width = renderer.getScreenWidth() - kSyncCardPadding * 2;
  const int gap = 12;
  if (landscapeSync(renderer)) {
    const int columnWidth = std::max(1, (width - gap) / 2);
    const int height = std::max(1, bottom - top);
    return {{kSyncCardPadding, top, columnWidth, height},
            {kSyncCardPadding + columnWidth + gap, top, width - columnWidth - gap, height}};
  }
  const int height = std::max(1, (bottom - top - gap) / 2);
  return {{kSyncCardPadding, top, width, height},
          {kSyncCardPadding, top + height + gap, width, height}};
}

void renderSyncPanelBackdrop(GfxRenderer& renderer) {
  const int panelY = syncArtworkBottom(renderer) + kSyncImageGap;
  const int footerTop = syncFooterTop(renderer);
  for (int py = panelY; py < footerTop; py += 2) {
    const int offset = ((py - panelY) & 2) != 0 ? 0 : 1;
    for (int px = offset; px < renderer.getScreenWidth(); px += 2) renderer.drawPixel(px, py, true);
  }
  renderer.rectangle.fill(0, footerTop, renderer.getScreenWidth(), renderer.getScreenHeight() - footerTop, false, false);
}

void renderSyncCard(GfxRenderer& renderer, const SyncCardLayout& card) {
  const bool rounded = SETTINGS.bitmapRoundedCorners != 0;
  BaseCarousel::renderShadow(renderer, card.x + 4, card.y + 4, card.width, card.height,
                             HomeTheme::CarouselShadowStyle::Gray);
  renderer.rectangle.fill(card.x, card.y, card.width, card.height, false, rounded);
  renderer.rectangle.render(card.x, card.y, card.width, card.height, true, rounded);
}

ButtonBounds startButtonBounds(const GfxRenderer& renderer, const int font) {
  const int width = Button::width(renderer, LanguageManager::translateText("Start Sync"), font);
  return {renderer.getScreenWidth() - kSyncActionRightMargin - width,
          renderer.getScreenHeight() - kSyncCardBottomMargin - Button::height, width, Button::height};
}

ButtonBounds cancelButtonBounds(const GfxRenderer& renderer, const int font) {
  const int width = Button::width(renderer, LanguageManager::translateText("Cancel"), font);
  return {renderer.getScreenWidth() - kSyncActionRightMargin - width,
          renderer.getScreenHeight() - kSyncCardBottomMargin - Button::height, width, Button::height};
}

int syncContentTop() {
  return navigation::Menu::topPadding + navigation::Menu::iconSize + 20;
}

struct SyncActionButtons {
  ButtonBounds upload;
  ButtonBounds download;
};

constexpr int kSyncActionIconSize = 40;

SyncActionButtons syncActionButtons(const SyncResultCardLayouts& cards) {
  return {{cards.upload.x, cards.upload.y, cards.upload.width, cards.upload.height},
          {cards.download.x, cards.download.y, cards.download.width, cards.download.height}};
}

ButtonBounds singleUploadButton(const GfxRenderer& renderer, const int font) {
  (void)font;
  return {renderer.getScreenWidth() - kSyncActionRightMargin - kSyncActionIconSize,
          renderer.getScreenHeight() - kSyncCardBottomMargin - kSyncActionIconSize, kSyncActionIconSize,
          kSyncActionIconSize};
}

void renderSyncActionIcon(const GfxRenderer& renderer, const ButtonBounds& bounds,
                          const BitmapRender::Orientation iconOrientation, const int yOffset = 0) {
  const int iconX = bounds.x + bounds.width - kSyncActionRightMargin - kSyncActionIconSize;
  const int iconY = bounds.y + std::max(0, (bounds.height - kSyncActionIconSize) / 2) + yOffset;
  renderer.bitmap.icon(Download, iconX, iconY, kSyncActionIconSize, kSyncActionIconSize, iconOrientation);
}

void renderSyncResultArrow(const GfxRenderer& renderer, const SyncCardLayout& card, const bool pointsUp) {
  constexpr int radius = 35;
  const int centerX = card.x + card.width - kSyncCardPadding - radius;
  const int centerY = card.y + card.height / 2;
  renderer.circle.render(centerX, centerY, radius, true);
  renderer.circle.render(centerX, centerY, radius - 2, false);
  const auto orientation = pointsUp ? BitmapRender::Orientation::Rotate90CW
                                   : BitmapRender::Orientation::Rotate270CW;
  renderer.bitmap.icon(ArrowLeft, centerX - 20, centerY - 20, 40, 40, orientation, false);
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
  const int contentTop = SubPage::header(renderer, LanguageManager::translateText("KOReader Sync"));
  const int imageHeight = syncArtworkHeight(renderer);
  const int imageWidth = imageHeight * kSyncImageWidth / kSyncImageHeight;
  const int imageX = (renderer.getScreenWidth() - imageWidth) / 2;
  renderer.bitmap.iconScaled(kSyncSetupImage, imageX, contentTop, kSyncImageWidth, kSyncImageHeight,
                             imageWidth, imageHeight);
  return contentTop + imageHeight;
}

void renderStatusCardLine(const GfxRenderer& renderer, const SyncCardLayout& card, const int font,
                          const char* text, const int y, const bool bold = false) {
  const int contentX = card.x + kSyncCardPadding;
  const int contentWidth = card.width - kSyncCardPadding * 2;
  const char* localized = LanguageManager::translateText(text);
  const std::string shown = renderer.text.truncateUntranslated(font, localized, contentWidth,
                                                               bold ? EpdFontFamily::BOLD : EpdFontFamily::REGULAR);
  renderer.text.renderUntranslated(font, contentX, y, shown.c_str(), true,
                                   bold ? EpdFontFamily::BOLD : EpdFontFamily::REGULAR);
}

void renderStatusCardLineCenteredVertically(const GfxRenderer& renderer, const SyncCardLayout& card, const int font,
                                            const char* text, const bool bold = false) {
  renderStatusCardLine(renderer, card, font, text, card.y + (card.height - renderer.text.getLineHeight(font)) / 2,
                       bold);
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
  presentPendingStateNow();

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

  trimFontsBeforeTls(renderingMutex);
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

  trimFontsBeforeTls(renderingMutex);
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

  beginExtendedSync(false);
}

void KOReaderSyncActivity::beginExtendedSync(const bool returnToBook) {
  extendedSyncReturnToBook = returnToBook;
  xSemaphoreTake(renderingMutex, portMAX_DELAY);
  state = EXTENDED_SYNC;
  statusMessage = "Syncing highlights and statistics...";
  xSemaphoreGive(renderingMutex);
  requestRender();
  presentPendingStateNow();

  const BaseType_t taskResult = xTaskCreateWithCaps(
      [](void* param) {
        auto* self = static_cast<KOReaderSyncActivity*>(param);
        const bool returnToBook = self->extendedSyncReturnToBook;
        self->performExtendedSync(returnToBook);
        self->extendedSyncTaskHandle = nullptr;
        vTaskDelete(nullptr);
      },
      "KOSyncExt", kDisplayTaskStack, this, 1,
      &extendedSyncTaskHandle, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);

  if (taskResult != pdPASS) {
    INX_SERIAL.printf("[%lu] [KOSync][EXTENDED] task create failed\n", millis());
    xSemaphoreTake(renderingMutex, portMAX_DELAY);
    state = returnToBook ? EXTENDED_COMPLETE : UPLOAD_COMPLETE;
    xSemaphoreGive(renderingMutex);
    wifiOff();
    requestRender();
    presentPendingStateNow();
  }
}

void KOReaderSyncActivity::performExtendedSync(const bool returnToBook) {
  const unsigned long startedAt = millis();
  std::vector<KOReaderClipping> remoteClippings;
  const auto fetchResult = KOReaderSyncClient::getClippings(documentHash, remoteClippings);
  bool clippingsSupported = fetchResult == KOReaderSyncClient::OK;
  INX_SERIAL.printf("[%lu] [KOSync][EXTENDED] clippings-fetch result=%d http=%d count=%u\n", millis(),
                    static_cast<int>(fetchResult), KOReaderSyncClient::lastHttpCode,
                    static_cast<unsigned>(remoteClippings.size()));

  if (clippingsSupported) {
    std::vector<EpubAnnotationRecord> localRecords;
    EpubAnnotationStorage::loadAll(epub->getCachePath(), localRecords);

    for (const KOReaderClipping& clipping : remoteClippings) {
      EpubAnnotationRecord probe{};
      probe.timestamp = clipping.createdAt;
      probe.text = clipping.text;
      probe.startSpine = clipping.spine;
      probe.startPage = clipping.startPage;
      probe.endSpine = clipping.spine;
      probe.endPage = clipping.endPage;
      probe.pageWordLo = clipping.startWord;
      probe.pageWordHi = clipping.endWord;
      probe.note = clipping.note;

      const auto localIt = std::find_if(localRecords.begin(), localRecords.end(), [&](const EpubAnnotationRecord& rec) {
        KOReaderClipping local{};
        local.createdAt = rec.timestamp;
        local.text = rec.text;
        return KOReaderSyncClient::clippingIdFor(local) == clipping.id;
      });

      if (clipping.deleted) {
        if (localIt != localRecords.end()) {
          EpubAnnotationStorage::remove(epub->getCachePath(), *localIt);
        }
        continue;
      }

      if (localIt == localRecords.end() && !probe.text.empty()) {
        const int spineCount = epub->getSpineItemsCount();
        const int spine = std::min<int>(probe.startSpine, std::max(0, spineCount - 1));
        const int page = probe.startPage;
        EpubAnnotations annotations;
        annotations.appendHighlight(epub->getCachePath(), spineCount, probe, spine, page);
        localRecords.push_back(probe);
      }
    }

    localRecords.clear();
    EpubAnnotationStorage::loadAll(epub->getCachePath(), localRecords);
    std::vector<KOReaderClipping> uploadClippings;
    uploadClippings.reserve(localRecords.size());
    for (const EpubAnnotationRecord& rec : localRecords) {
      KOReaderClipping clipping{};
      clipping.spine = rec.startSpine;
      clipping.startPage = rec.startPage;
      clipping.endPage = rec.endPage == EpubAnnotations::kWildcard ? rec.startPage : rec.endPage;
      clipping.startWord = rec.startPageWordLo != EpubAnnotations::kWildcard ? rec.startPageWordLo : rec.pageWordLo;
      clipping.endWord = rec.startPageWordHi != EpubAnnotations::kWildcard ? rec.startPageWordHi : rec.pageWordHi;
      clipping.text = rec.text;
      clipping.note = rec.note;
      clipping.createdAt = rec.timestamp;
      uploadClippings.push_back(std::move(clipping));
    }
    const auto uploadResult = KOReaderSyncClient::updateClippings(documentHash, uploadClippings);
    INX_SERIAL.printf("[%lu] [KOSync][EXTENDED] clippings-upload result=%d count=%u\n", millis(),
                      static_cast<int>(uploadResult), static_cast<unsigned>(uploadClippings.size()));
  } else if (fetchResult == KOReaderSyncClient::NOT_FOUND) {
    INX_SERIAL.printf("[%lu] [KOSync][EXTENDED] clippings unsupported by server\n", millis());
  }

  BookReadingStats bookStats;
  GlobalReadingStats globalStats;
  if (loadBookStats(epub->getCachePath().c_str(), bookStats) && loadGlobalStats(globalStats)) {
    KOReaderBookStats remoteBookStats;
    remoteBookStats.document = documentHash;
    remoteBookStats.sessions = bookStats.sessionCount;
    remoteBookStats.seconds = bookStats.totalReadingTimeMs / 1000;
    remoteBookStats.pages = bookStats.totalPagesRead;
    remoteBookStats.completed = bookStats.progressPercent >= 99.0f;
    remoteBookStats.averageForwardSeconds = bookStats.avgPageTimeMs / 1000;
    remoteBookStats.paceSampleCount = bookStats.totalPagesRead;
    remoteBookStats.etaSeconds = 0;
    uint32_t morning = 0;
    uint32_t noon = 0;
    uint32_t evening = 0;
    getBookReadingTimeOfDay(epub->getCachePath(), morning, noon, evening);
    remoteBookStats.timeOfDaySeconds[0] = morning / 1000;
    remoteBookStats.timeOfDaySeconds[1] = noon / 1000;
    remoteBookStats.timeOfDaySeconds[2] = evening / 1000;
    const auto bookResult = KOReaderSyncClient::updateBookStats(remoteBookStats);

    KOReaderGlobalStats remoteGlobalStats;
    remoteGlobalStats.sessions = globalStats.totalSessions;
    remoteGlobalStats.seconds = globalStats.totalReadingTimeMs / 1000;
    remoteGlobalStats.pages = globalStats.totalPagesRead;
    remoteGlobalStats.completed = globalStats.totalBooksFinished;
    const auto globalResult = KOReaderSyncClient::updateGlobalStats(remoteGlobalStats);
    INX_SERIAL.printf("[%lu] [KOSync][EXTENDED] stats book=%d global=%d\n", millis(), static_cast<int>(bookResult),
                      static_cast<int>(globalResult));
  } else {
    INX_SERIAL.printf("[%lu] [KOSync][EXTENDED] stats unavailable\n", millis());
  }

  INX_SERIAL.printf("[%lu] [KOSync][EXTENDED] complete elapsed=%lu\n", millis(), millis() - startedAt);
  wifiOff();
  xSemaphoreTake(renderingMutex, portMAX_DELAY);
  state = returnToBook ? EXTENDED_COMPLETE : UPLOAD_COMPLETE;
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
#if FREEINK_CAP_BLE_HID_HOST
  if (!bluetoothStoppedForSync && bluetoothRunning()) {
    stopBluetooth();
    bluetoothStoppedForSync = true;
    INX_SERIAL.printf("[%lu] [KOSYNC] BLE paused for sync internal=%u psram=%u\n", millis(),
                      static_cast<unsigned>(heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT)),
                      static_cast<unsigned>(heap_caps_get_free_size(MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT)));
  }
#endif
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
                                             [this](const bool connected) { onWifiSelectionComplete(connected); },
                                             "KOReader Sync", "KOReader"));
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
  if (extendedSyncTaskHandle) {
    vTaskDeleteWithCaps(extendedSyncTaskHandle);
    extendedSyncTaskHandle = nullptr;
  }
  vSemaphoreDelete(renderingMutex);
  renderingMutex = nullptr;

#if FREEINK_CAP_BLE_HID_HOST
  if (bluetoothStoppedForSync) {
    bluetoothStoppedForSync = false;
    startBluetooth();
  }
#endif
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
  renderSyncChrome(renderer);
  const bool multilineStatus = state == NO_CREDENTIALS || state == NO_REMOTE_PROGRESS || state == SYNC_FAILED;
  const SyncCardLayout card = state == SHOWING_RESULT ? syncCardLayout(renderer)
                                                      : syncStatusCardLayout(renderer, multilineStatus);
  renderSyncPanelBackdrop(renderer);
  if (state != SHOWING_RESULT) renderSyncCard(renderer, card);
  const int font = systemFontId();
  const int contentWidth = card.width - kSyncCardPadding * 2;

  if (state == NO_CREDENTIALS) {
    const int lineHeight = renderer.text.getLineHeight(font);
    const int lineGap = kSyncStateLineGap;
    const int firstLineY = card.y + (card.height - (lineHeight * 2 + lineGap)) / 2;
    renderStatusCardLine(renderer, card, font, "No credentials configured", firstLineY);
    renderStatusCardLine(renderer, card, font, "Set up KOReader account in Settings", firstLineY + lineHeight + lineGap);

    const auto labels = mappedInput.mapLabels("Back", "", "", "");
    renderer.displayBuffer();
    return;
  }

  if (state == IDLE) {
    renderStatusCardLineCenteredVertically(renderer, card, font, "Ready to sync this book");
    Button::render(renderer, startButtonBounds(renderer, font), LanguageManager::translateText("Start Sync"), true,
                   font);
    renderer.displayBuffer();
    return;
  }

  if (state == SYNCING || state == UPLOADING || state == EXTENDED_SYNC) {
    renderStatusCardLineCenteredVertically(renderer, card, font, statusMessage.c_str());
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
    const SyncResultCardLayouts resultCards = syncResultCardLayouts(renderer);
    int resultFont = systemFontIdForPointSize(12);
    if (landscapeSync(renderer)) {
      for (const int pointSize : {12, 10, 8}) {
        resultFont = systemFontIdForPointSize(pointSize);
        if (renderer.text.getLineHeight(resultFont) * 4 + 18 + kSyncCardPadding * 2 <= resultCards.download.height) break;
      }
    }
    const int detailWidth = resultCards.download.width - kSyncCardPadding * 2 - 80;
    const int lineHeight = renderer.text.getLineHeight(resultFont);
    const int detailGap = 6;

    const auto renderResultCard = [&](const SyncCardLayout& resultCard, const char* header, const bool translateHeader,
                                      const std::string& chapter, const char* page, const char* percent,
                                      const bool arrowPointsUp) {
      renderSyncCard(renderer, resultCard);
      const int textX = resultCard.x + kSyncCardPadding;
      const int headerY = resultCard.y + kSyncCardPadding;
      const char* localizedHeader = translateHeader ? LanguageManager::translateText(header) : header;
      const std::string shownHeader =
          renderer.text.truncateUntranslated(resultFont, localizedHeader, detailWidth, EpdFontFamily::BOLD);
      const std::string shownChapter = renderer.text.truncateUntranslated(resultFont, chapter.c_str(), detailWidth);
      renderer.text.renderUntranslated(resultFont, textX, headerY, shownHeader.c_str(), true, EpdFontFamily::BOLD);
      renderer.text.renderUntranslated(resultFont, textX, headerY + lineHeight + detailGap, shownChapter.c_str(), true);
      renderer.text.renderUntranslated(resultFont, textX, headerY + (lineHeight + detailGap) * 2, page, true);
      renderer.text.renderUntranslated(resultFont, textX, headerY + (lineHeight + detailGap) * 3, percent, true);
      renderSyncResultArrow(renderer, resultCard, arrowPointsUp);
    };

    char remotePageStr[64];
    snprintf(remotePageStr, sizeof(remotePageStr), LanguageManager::translateText("Page %d"),
             remotePosition.pageNumber + 1);
    char remotePercentStr[64];
    snprintf(remotePercentStr, sizeof(remotePercentStr), LanguageManager::translateText("%.2f%% overall"),
             remoteProgress.percentage * 100);
    const std::string remoteHeader = remoteProgress.device.empty() ? "Remote Progress" : remoteProgress.device;
    renderResultCard(resultCards.download, remoteHeader.c_str(), remoteProgress.device.empty(), remoteChapter,
                     remotePageStr, remotePercentStr, false);

    char localPageStr[64];
    snprintf(localPageStr, sizeof(localPageStr), LanguageManager::translateText("Page %d/%d"), currentPage + 1,
             totalPagesInSpine);
    char localPercentStr[64];
    snprintf(localPercentStr, sizeof(localPercentStr), LanguageManager::translateText("%.2f%% overall"),
             localProgress.percentage * 100);
    renderResultCard(resultCards.upload, "Current Progress", true, localChapter, localPageStr, localPercentStr, true);

    Button::render(renderer, cancelButtonBounds(renderer, font), LanguageManager::translateText("Cancel"), false,
                   font);

    const SyncActionButtons actions = syncActionButtons(resultCards);

    const auto labels = mappedInput.mapLabels("Back", "Select", "Dir Up", "Dir Down");
#if FREEINK_DEVICE_PICCO
    INX_SERIAL.printf("[%lu] [PICCO][KOSYNC] present result async state=%d\n", millis(), static_cast<int>(state));
#endif
    renderer.displayBufferAsync(HalDisplay::FAST_REFRESH);
    return;
  }

  if (state == NO_REMOTE_PROGRESS) {
    const int lineHeight = renderer.text.getLineHeight(font);
    const int lineGap = kSyncStateLineGap;
    const int firstLineY = card.y + (card.height - (lineHeight * 2 + lineGap)) / 2;
    renderStatusCardLine(renderer, card, font, "No remote progress found", firstLineY);
    renderStatusCardLine(renderer, card, font, "Upload current position?", firstLineY + lineHeight + lineGap);
    renderSyncActionIcon(renderer, singleUploadButton(renderer, font), BitmapRender::Orientation::Rotate180);

    const auto labels = mappedInput.mapLabels("Cancel", "Upload", "", "");
    renderer.displayBuffer();
    return;
  }

  if (state == UPLOAD_COMPLETE) {
    renderStatusCardLineCenteredVertically(renderer, card, font, "Progress uploaded!");

    const auto labels = mappedInput.mapLabels("Back", "", "", "");
    renderer.displayBuffer();
    return;
  }

  if (state == SYNC_FAILED) {
    const std::string detail = renderer.text.truncate(font, statusMessage.c_str(), contentWidth);
    const int lineHeight = renderer.text.getLineHeight(font);
    const int lineGap = kSyncStateLineGap;
    const int firstLineY = card.y + (card.height - (lineHeight * 2 + lineGap)) / 2;
    renderStatusCardLine(renderer, card, font, "Sync failed", firstLineY);
    renderStatusCardLine(renderer, card, font, detail.c_str(), firstLineY + lineHeight + lineGap);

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
    const SyncResultCardLayouts resultCards = syncResultCardLayouts(renderer);
    const SyncActionButtons actions = syncActionButtons(resultCards);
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
        if (inside(cancelButtonBounds(renderer, systemFontId()))) {
          onCancel();
          return;
        }
        if (inside(actions.download)) {
          selectedOption = 0;
          beginExtendedSync(true);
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
        beginExtendedSync(true);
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

  if (state == EXTENDED_COMPLETE) {
    onSyncComplete(remotePosition.spineIndex, remotePosition.pageNumber);
    return;
  }
}
