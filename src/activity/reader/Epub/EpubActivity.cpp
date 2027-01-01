/**
 * @file EpubActivity.cpp
 * @brief Definitions for EpubActivity.
 */

#include "EpubActivity.h"

#include <Bitmap.h>
#include <Epub/ImagePrefetch.h>
#include <Epub/Page.h>
#include <Epub/PageWordIndex.h>
#include <FsHelpers.h>
#include <GfxRenderer.h>
#include <HalDisplay.h>
#include <ImageRender.h>
#include <SDCardManager.h>
#include <esp_heap_caps.h>
#include <esp_task_wdt.h>
#include <time.h>

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <functional>
#include <memory>
#include <sstream>
#include <string>
#include <vector>

#include "EpubAnnotations.h"
#include "EpubNavigation.h"
#include "EpubReadingStats.h"
#include "ReadingGuideLines.h"
#if FREEINK_CAP_MIC
#include "VoiceNoteActivity.h"
#endif
#include <Epub/blocks/TextBlock.h>

#include "KOReaderSyncActivity.h"
#include "SettingsDrawer.h"
#include "activity/page/components/global/Button.h"
#include "activity/page/components/global/PopUp.h"
#include "activity/util/KeyboardEntryActivity.h"
#include "state/BookProgress.h"
#include "state/BookSetting.h"
#include "state/BookState.h"
#include "state/ReaderPreset.h"
#include "state/ReaderSetting.h"
#include "state/RecentBooks.h"
#include "state/Session.h"
#include "state/Statistics.h"
#include "state/SystemSetting.h"
#include "system/BackgroundAudio.h"
#include "system/FontManager.h"
#include "system/Fonts.h"
#include "system/Frontlight.h"
#include "system/FrontlightPreferences.h"
#include "system/LanguageManager.h"
#include "system/MappedInputManager.h"
#include "system/PluginManager.h"
#include "system/ScreenComponents.h"
#include "util/SdIoMutex.h"
#include "util/StringUtils.h"
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
#include <HapticManager.h>
#endif

extern "C" {
#include "lua.h"
}

extern void openReaderFromCallback(const std::string& path, std::function<void()> returnToCaller);
extern unsigned long gReaderOpenStartedAt;

namespace {
constexpr unsigned long goHomeMs = 1000;
constexpr unsigned long bookmarkHoldMs = 1000;
constexpr unsigned long wordSelectionHoldMs = 300;

#if FREEINK_DEVICE_METALIO_EINK4_PLUS
void readerHaptic(const bool enabled) {
  if (!enabled || !SETTINGS.metalioHapticFeedback) return;
  auto& haptic = HapticManager::getInstance();

  if (!haptic.present() && !haptic.begin()) return;
  if (!haptic.enabled()) haptic.setEnabled(true);
  haptic.pulse(45, 255);
}
#endif

constexpr unsigned long kPreparedPageIdleDelayMs = 120;
constexpr unsigned long kDeferredSlowImageDelayMs = 180;
constexpr int kInitialProgressivePages = 20;
constexpr int kWordSelectionHandleRadius = 11;
constexpr int kWordSelectionActionGap = 14;
constexpr int kWordSelectionActionBarPadding = 20;
constexpr bool kWordSelectionActionBarVertical = true;
constexpr float kSettingsSwipeStartMaxNy = 0.15f;

bool readerImageUsesHighQuality(const uint8_t quality) {
  if (quality == SystemSetting::READER_IMAGE_HIGH) return true;
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
  return quality == SystemSetting::READER_IMAGE_ULTRA;
#else
  return false;
#endif
}

bool readerImageUsesFastQuality(const uint8_t quality) {
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
  return quality != SystemSetting::READER_IMAGE_ULTRA;
#else
  (void)quality;
  return true;
#endif
}

bool pageImageFootprintAtLeastHalfScreen(const Page& page, const GfxRenderer& renderer, int marginLeft, int marginTop) {
  if (!page.hasImages()) {
    return false;
  }
  int16_t ix = 0;
  int16_t iy = 0;
  int16_t iw = 0;
  int16_t ih = 0;
  if (!page.getImageBoundingBox(renderer, marginLeft, marginTop, ix, iy, iw, ih)) {
    return false;
  }
  const int halfW = renderer.getScreenWidth() / 2;
  const int halfH = renderer.getScreenHeight() / 2;
  return iw >= halfW && ih >= halfH;
}

bool pageGrayscaleImageRegion(const Page& page, const GfxRenderer& renderer, const int marginLeft, const int marginTop,
                              GfxRenderer::DisplayRegion& region) {
  int16_t x = 0;
  int16_t y = 0;
  int16_t width = 0;
  int16_t height = 0;
  if (!page.getImageBoundingBox(renderer, marginLeft, marginTop, x, y, width, height, /*onlyGrayscale=*/true)) {
    return false;
  }
  region = {x, y, width, height};
  INX_SERIAL.printf("[%lu] [HQ-IMAGE] logical image region=%d,%d %dx%d\n", millis(), x, y, width, height);
  return true;
}

uint32_t addPreparedPageSignature(uint32_t hash, const uint32_t value) {
  hash ^= value;
  return hash * 16777619u;
}

uint32_t floatBits(const float value) {
  uint32_t bits = 0;
  static_assert(sizeof(bits) == sizeof(value), "float signature size");
  memcpy(&bits, &value, sizeof(bits));
  return bits;
}

class SemaphoreGuard final {
 public:
  SemaphoreGuard(SemaphoreHandle_t handle, const TickType_t timeout) : handle_(handle) {
    locked_ = handle_ != nullptr && xSemaphoreTake(handle_, timeout) == pdTRUE;
  }

  ~SemaphoreGuard() {
    if (locked_) xSemaphoreGive(handle_);
  }

  bool locked() const { return locked_; }

 private:
  SemaphoreHandle_t handle_ = nullptr;
  bool locked_ = false;
};

class TextTranslationGuard final {
 public:
  TextTranslationGuard(TextRender& text, const bool enabled) : text_(text), previous_(text.isTranslationEnabled()) {
    text_.setTranslationEnabled(enabled);
  }

  ~TextTranslationGuard() { text_.setTranslationEnabled(previous_); }

  void setEnabled(const bool enabled) { text_.setTranslationEnabled(enabled); }

 private:
  TextRender& text_;
  bool previous_;
};
}  // namespace

/**
 * @brief Constructs a new EpubActivity
 * @param renderer Reference to the graphics renderer
 * @param mappedInput Reference to the input manager
 * @param epub Unique pointer to the EPUB document
 * @param onGoBack Callback for returning to previous activity
 * @param onGoToHome Callback for navigating to Home
 */
EpubActivity::EpubActivity(GfxRenderer& renderer, MappedInputManager& mappedInput, std::unique_ptr<Epub> epub,
                           const std::function<void()>& onGoBack, const std::function<void()>& onGoToHome,
                           const int initialSpineIndex, const int initialPageNumber,
                           const bool openingFeedbackDisplayed)
    : ActivityWithSubactivity("EpubReader", renderer, mappedInput),
      currentFontId(0),
      nextFontId(0),
      epub(std::move(epub)),
      onGoBack(onGoBack),
      onGoToHome(onGoToHome),
      currentSpineIndex(0),
      nextPageNumber(0),
      initialSpineIndex_(initialSpineIndex),
      initialPageNumber_(initialPageNumber),
      openingFeedbackDisplayed_(openingFeedbackDisplayed),
      pagesUntilFullRefresh(0),
      cachedSpineIndex(0),
      cachedChapterTotalPageCount(0),
      updateRequired(false),
      showBookmarkIndicator(false),
      lastPageHadImages(false),
      lastPageHadLargeImage(false),
      lastPageHadHighQualityImage(false),
      settingsDrawer(nullptr),
      settingsDrawerVisible(false),
      bookProgress(nullptr) {
  loadBookSettings();
  navigation_ = std::make_unique<EpubNavigation>(*this);
}

/**
 * @brief Calculates the viewport dimensions based on current settings
 * @return ViewportInfo structure containing viewport dimensions and settings
 */
ViewportInfo EpubActivity::calculateViewport() {
  ViewportInfo info;

  info.totalMarginTop = bookSettings.marginTop;

  info.totalMarginBottom = bookSettings.marginBottom + StatusBar::reservedBottomMargin(renderer, bookSettings);
  info.totalMarginLeft = bookSettings.marginLeft;
  info.totalMarginRight = bookSettings.marginRight;

  info.fontId = bookSettings.getReaderFontId();

  int w = renderer.getScreenWidth() - info.totalMarginLeft - info.totalMarginRight;
  int h = renderer.getScreenHeight() - info.totalMarginTop - info.totalMarginBottom;
  constexpr int kMinViewport = 8;
  if (w < kMinViewport) w = kMinViewport;
  if (h < kMinViewport) h = kMinViewport;
  info.width = static_cast<uint16_t>(w);
  info.height = static_cast<uint16_t>(h);

  info.lineCompression = bookSettings.getReaderLineCompression();
  info.wordSpacing = bookSettings.getReaderWordSpacingFactor();

  return info;
}

void EpubActivity::readerPopup(const char* message, const uint32_t autoDismissMs) {
  invalidatePreparedPage();
  pauseReadingStats();
  readerPopupExpiresAt_ = autoDismissMs == 0 ? 0 : millis() + autoDismissMs;
  renderer.syncWriteBufferFromActive();
  ScreenComponents::drawPopup(renderer, message);
}

void EpubActivity::readerLoadingPopup() {
  invalidatePreparedPage();
  pauseReadingStats();
  readerPopupExpiresAt_ = 0;
  renderer.syncWriteBufferFromActive();
  ScreenComponents::drawLoadingPopup(renderer);
}

void EpubActivity::beginSearchNavigation(const std::string& query, const std::vector<std::pair<int, int>>& results) {
  if (!epub || results.empty()) return;
  searchQuery_ = query;
  searchResults_ = results;
  searchResultIndex_ = 0;
  searchOriginSpineIndex_ = currentSpineIndex;
  searchOriginPageNumber_ = section ? section->currentPage : nextPageNumber;
  searchNavigationActive_ = true;
  currentSpineIndex = results.front().first;
  nextPageNumber = results.front().second;
  stopInitialSectionBuild();
  section.reset();
  annUi_.clearWordIndexCache();
  annUi_.storedRanges().clear();
  updateRequired = false;
  renderScreen(true);
  startPageTimer();
}

void EpubActivity::handleChapterLoadFailure() {
  if (!chapterRecoveryAttempted_) {
    chapterRecoveryAttempted_ = true;
    currentSpineIndex = lastGoodSpineIndex_;
    nextPageNumber = lastGoodPageNumber_;
    stopInitialSectionBuild();
    section.reset();
    updateRequired = true;
    return;
  } else {
    readerPopup("Error loading chapter");
  }

  chapterRecoveryAttempted_ = false;
  onGoBack();
}

ScreenComponents::LoadingProgressLayout EpubActivity::loadingProgressShow(const char* message,
                                                                          const int progressPercent0to100) {
  renderer.syncWriteBufferFromActive();
  return ScreenComponents::LoadingProgress::show(renderer, message, progressPercent0to100);
}

/**
 * @brief Builds a section file for a given spine index
 * @param spineIndex Index of the spine to build
 * @param info Viewport information for rendering
 * @param showProgress Whether to show progress during building
 * @param skipImages If true, skip processing new images
 * @return true if successful, false otherwise
 */
bool EpubActivity::buildSection(int spineIndex, const ViewportInfo& info, bool showProgress, bool skipImages) {
  const unsigned long buildStart = millis();
  if (!epub) return false;
  const int totalSpines = epub->getSpineItemsCount();
  if (spineIndex < 0 || spineIndex >= totalSpines) {
    INX_SERIAL.printf("[%lu] [EPA] buildSection: invalid spine=%d total=%d\n", millis(), spineIndex, totalSpines);
    return false;
  }
  const std::string cachePath = epub->getCachePath();
  const std::string sectionBinPath = cachePath + "/sections/" + std::to_string(spineIndex) + ".bin";
  const std::string legacySecPath = cachePath + "/" + std::to_string(spineIndex) + ".sec";
  {
    EpubImagePrefetch::IoLock ioLock;
    if (SdMan.exists(legacySecPath.c_str())) {
      SdMan.remove(legacySecPath.c_str());
    }
    if (SdMan.exists(sectionBinPath.c_str())) {
      SdMan.remove(sectionBinPath.c_str());
    }
  }

  std::shared_ptr<Epub> sharedEpub = std::shared_ptr<Epub>(epub.get(), [](Epub*) {});
  auto tempSection = std::unique_ptr<Section>(new Section(sharedEpub, spineIndex, renderer));

  const bool useChapterLoadingPopup = showProgress;
  if (useChapterLoadingPopup) {
    ScreenComponents::drawLoadingPopup(renderer);
  }

  TextTranslationGuard bookTextGuard(renderer.text, false);
  bool success = tempSection->createSectionFile(
      info.fontId, FontManager::getNextFont(info.fontId), FontManager::getMaxFontId(info.fontId), info.lineCompression,
      info.wordSpacing, bookSettings.extraParagraphSpacing, bookSettings.paragraphAlignment, info.width, info.height,
      bookSettings.hyphenationEnabled, bookSettings.paragraphCssIndentEnabled != 0,
      bookSettings.bionicReadingEnabled != 0, nullptr, skipImages, nullptr,
      /*warmImageDisplayCache=*/false,
      /*warmImageRenderMode=*/bookSettings.readerImageGrayscale != 0 ? ImageRenderMode::TwoBit
                                                                     : ImageRenderMode::OneBit,
      /*warmImageQuality=*/readerImageUsesHighQuality(bookSettings.readerImageGrayscale), info.totalMarginTop,
      READER_SETTINGS.hideWatermark != 0);

  INX_SERIAL.printf("[%lu] [OPEN-TIME] chapter build spine=%d success=%d total=%lu ms\n", millis(), spineIndex,
                    success ? 1 : 0, millis() - buildStart);

  if (success) {
    EpubAnnotations::migrateSpineAnnotations(cachePath, spineIndex, tempSection->pageCount, renderer, info.fontId,
                                             FontManager::getNextFont(info.fontId), info.totalMarginLeft,
                                             info.totalMarginTop);
    annUi_.annotations().clearSession();
    annUi_.storedRanges().clear();
    annUi_.clearWordIndexCache();
  }

  if (useChapterLoadingPopup) {
    renderer.clearScreen();
    renderer.displayBuffer();
  }

  return success;
}

/**
 * @brief Loads a section for a given spine index
 * @param spineIndex Index of the spine to load
 * @param info Viewport information for rendering
 * @return Unique pointer to the loaded section
 */
std::unique_ptr<Section> EpubActivity::loadSection(int spineIndex, const ViewportInfo& info, const bool showProgress,
                                                   const bool buildOnCacheMiss) {
  const unsigned long sectionStart = millis();
  if (!epub) return nullptr;
  const int totalSpines = epub->getSpineItemsCount();
  if (spineIndex < 0 || spineIndex >= totalSpines) {
    INX_SERIAL.printf("[%lu] [EPA] loadSection: invalid spine=%d total=%d\n", millis(), spineIndex, totalSpines);
    return nullptr;
  }

  bool prefetchesRequestedSpine = false;
  if (nextChapterPrefetchMutex_) {
    if (xSemaphoreTake(nextChapterPrefetchMutex_, portMAX_DELAY) != pdTRUE) {
      prefetchesRequestedSpine = false;
    } else {
      prefetchesRequestedSpine = nextChapterPrefetch_ && nextChapterPrefetchSpine_ == spineIndex;
      xSemaphoreGive(nextChapterPrefetchMutex_);
    }
  }
  if (prefetchesRequestedSpine) {
    nextChapterPrefetchRetryAt_ = 0;
    const unsigned long firstPageWaitStart = millis();
    while (nextChapterPrefetch_ && nextChapterPrefetchSpine_ == spineIndex && nextChapterPrefetch_->pageCount == 0 &&
           nextChapterPrefetch_->progressiveActive() && millis() - firstPageWaitStart < 500) {
      vTaskDelay(pdMS_TO_TICKS(1));
    }
    stopNextChapterPrefetch(false);
    if (nextChapterPrefetch_ && nextChapterPrefetchSpine_ == spineIndex && nextChapterPrefetch_->pageCount == 0) {
      nextChapterPrefetch_.reset();
      nextChapterPrefetchSpine_ = -1;
      nextChapterPrefetchRetryAt_ = millis() + 30000;
    }
    if (nextChapterPrefetch_ && nextChapterPrefetchSpine_ == spineIndex) {
      if (nextChapterPrefetch_->pageCount == 0) {
        stopNextChapterPrefetch();
      }
    }
    // An active prefetch with pages is already a usable current section. Do
    // not discard it and start a second writer for the same spine: the cache
    // file is intentionally still unpublished while that progressive section
    // is in memory, so the replacement loader will report a missing file and
    // leave page turns waiting forever. Stop only its worker, adopt the live
    // section, and let the normal initial-section service restart progress
    // after the first page is presented.
    if (nextChapterPrefetch_ && nextChapterPrefetchSpine_ == spineIndex && nextChapterPrefetch_->pageCount > 0 &&
        nextChapterPrefetch_->progressiveActive()) {
      auto prefetchedSection = std::move(nextChapterPrefetch_);
      nextChapterPrefetchSpine_ = -1;
      nextChapterPrefetchFinished_ = false;
      initialSectionBuildTargetPages_ = 0;
      initialSectionBuildNextPumpAt_ = 0;
      initialSectionBuildPauseUntil_ = 0;
      initialSectionBuildStopRequested_ = false;
      initialSectionBuildFinished_ = false;
      initialSectionBuildDeferred_ = true;
      INX_SERIAL.printf("[%lu] [OPEN-TIME] adopting active next chapter prefetch spine=%d pages=%u\n", millis(),
                        spineIndex, static_cast<unsigned>(prefetchedSection->pageCount));
      return prefetchedSection;
    }
    // A live prefetch still owns parser/stream state. Moving it into the live
    // section and starting another background builder on it can leave the
    // adopted section with an empty source/parser and stall page rendering.
    // Only completed prefetches are safe to adopt; active ones are discarded
    // and rebuilt through the normal current-section path below.
    if (nextChapterPrefetch_ && nextChapterPrefetchSpine_ == spineIndex && nextChapterPrefetch_->pageCount > 0 &&
        !nextChapterPrefetch_->progressiveActive()) {
      auto prefetchedSection = std::move(nextChapterPrefetch_);
      nextChapterPrefetchSpine_ = -1;
      nextChapterPrefetchFinished_ = false;
      INX_SERIAL.printf("[%lu] [OPEN-TIME] adopting next chapter prefetch spine=%d pages=%u active=%d\n", millis(),
                        spineIndex, static_cast<unsigned>(prefetchedSection->pageCount),
                        prefetchedSection->progressiveActive() ? 1 : 0);
      return prefetchedSection;
    }
    if (nextChapterPrefetch_ && nextChapterPrefetchSpine_ == spineIndex) {
      INX_SERIAL.printf("[%lu] [OPEN-TIME] discarding active next chapter prefetch spine=%d pages=%u\n", millis(),
                        spineIndex, static_cast<unsigned>(nextChapterPrefetch_->pageCount));
      stopNextChapterPrefetch(true);
    }
  }

  std::shared_ptr<Epub> sharedEpub = std::shared_ptr<Epub>(epub.get(), [](Epub*) {});
  auto loadedSection = std::unique_ptr<Section>(new Section(sharedEpub, spineIndex, renderer));

  const unsigned long cacheLoadStart = millis();
  bool isCached = loadedSection->loadSectionFile(
      info.fontId, info.lineCompression, info.wordSpacing, bookSettings.extraParagraphSpacing,
      bookSettings.paragraphAlignment, info.width, info.height, bookSettings.hyphenationEnabled,
      bookSettings.paragraphCssIndentEnabled != 0, bookSettings.bionicReadingEnabled != 0,
      READER_SETTINGS.hideWatermark != 0);
  const unsigned long cacheLoadMs = millis() - cacheLoadStart;

  if (!isCached && !buildOnCacheMiss) {
    return nullptr;
  }

  if (!isCached) {
    const unsigned long buildStart = millis();
    if (!buildSection(spineIndex, info, showProgress, false)) {
      INX_SERIAL.printf("[%lu] [EPA] loadSection: build failed spine=%d total=%d\n", millis(), spineIndex, totalSpines);
      return nullptr;
    }
    const unsigned long buildMs = millis() - buildStart;
    const unsigned long reloadStart = millis();
    if (!loadedSection->loadSectionFile(info.fontId, info.lineCompression, info.wordSpacing,
                                        bookSettings.extraParagraphSpacing, bookSettings.paragraphAlignment, info.width,
                                        info.height, bookSettings.hyphenationEnabled,
                                        bookSettings.paragraphCssIndentEnabled != 0,
                                        bookSettings.bionicReadingEnabled != 0, READER_SETTINGS.hideWatermark != 0)) {
      INX_SERIAL.printf("[%lu] [EPA] loadSection: load after build failed spine=%d total=%d\n", millis(), spineIndex,
                        totalSpines);
      return nullptr;
    }
    INX_SERIAL.printf("[%lu] [OPEN-TIME] chapter cache miss spine=%d cache=%lu build=%lu reload=%lu total=%lu ms\n",
                      millis(), spineIndex, cacheLoadMs, buildMs, millis() - reloadStart, millis() - sectionStart);
  } else {
    INX_SERIAL.printf("[%lu] [OPEN-TIME] chapter cache hit spine=%d load=%lu total=%lu ms\n", millis(), spineIndex,
                      cacheLoadMs, millis() - sectionStart);
  }

  if (loadedSection->pageCount == 0) {
    INX_SERIAL.printf("[%lu] [EPA] loadSection: zero page section spine=%d total=%d\n", millis(), spineIndex,
                      totalSpines);
    return nullptr;
  }

  return loadedSection;
}

void EpubActivity::initialSectionBuildTaskTrampoline(void* param) {
  static_cast<EpubActivity*>(param)->initialSectionBuildTaskLoop();
}

void EpubActivity::initialSectionBuildTaskLoop() {
  for (;;) {
    if (initialSectionBuildStopRequested_ || !section || !section->progressiveActive()) break;
    if (initialSectionBuildTargetPages_ > 0 && section->pageCount >= initialSectionBuildTargetPages_) {
      INX_SERIAL.printf("[%lu] [OPEN-TIME] initial chapter yielded at first-page target pages=%u\n", millis(),
                        static_cast<unsigned>(section->pageCount));
      break;
    }
    if (static_cast<int32_t>(millis() - initialSectionBuildPauseUntil_) < 0) {
      vTaskDelay(pdMS_TO_TICKS(1));
      continue;
    }
    if (!initialSectionBuildStopRequested_ && section && section->progressiveActive()) {
      bool layoutLocked = false;
      if (readerLayoutMutex_) {
        layoutLocked = xSemaphoreTake(readerLayoutMutex_, 0) == pdTRUE;
      } else {
        layoutLocked = true;
      }
      if (!layoutLocked) {
        vTaskDelay(pdMS_TO_TICKS(1));
        continue;
      }
      Section* pumpedSection = section.get();
      if (!pumpedSection) {
        if (readerLayoutMutex_) xSemaphoreGive(readerLayoutMutex_);
        break;
      }
      const unsigned long pumpStart = millis();
      const uint16_t pagesBefore = pumpedSection->pageCount;
      const uint32_t pumpBudget = initialSectionBuildTargetPages_ > 0 ? 1 : (firstPagePresented_ ? 4 : 1);
      const bool pumpOk = pumpedSection->pumpProgressive(pumpBudget);

      if (section.get() != pumpedSection) {
        if (readerLayoutMutex_) xSemaphoreGive(readerLayoutMutex_);
        break;
      }
      const uint16_t pagesAfter = pumpedSection->pageCount;
      if (readerLayoutMutex_) xSemaphoreGive(readerLayoutMutex_);
      if (pagesAfter != pagesBefore || millis() - pumpStart >= 20) {
        INX_SERIAL.printf(
            "[%lu] [EPA][PROGRESSIVE] background pump ok=%d pages=%u->%u elapsed=%lu active=%d stack_free=%u\n",
            millis(), pumpOk ? 1 : 0, static_cast<unsigned>(pagesBefore), static_cast<unsigned>(pagesAfter),
            static_cast<unsigned long>(millis() - pumpStart), pumpedSection->progressiveActive() ? 1 : 0,
            static_cast<unsigned>(uxTaskGetStackHighWaterMark(nullptr)));
      }
    }
    vTaskDelay(pdMS_TO_TICKS(1));
  }
  if (!initialSectionBuildStopRequested_ && section) {
    INX_SERIAL.printf("[%lu] [OPEN-TIME] initial chapter progressive complete pages=%u\n", millis(),
                      static_cast<unsigned>(section->pageCount));
  }
  initialSectionBuildFinished_ = true;
  // A chapter-boundary turn already presents the first page synchronously.
  // The progressive worker finishing must not invalidate that same page and
  // submit a second display refresh.  During the initial open there is no
  // page on screen yet, so retain the repaint that reveals the first page.
  if (!firstPagePresented_) {
    updateRequired = true;
  } else {
    INX_SERIAL.printf("[%lu] [OPEN-TIME] progressive complete; first page already presented, no redraw\n", millis());
  }
  vTaskDeleteWithCaps(nullptr);
}

void EpubActivity::serviceInitialSectionBuild() {
  if (!firstPagePresented_) return;

  if (progressiveResumeLastPage_ && section && !section->progressiveActive() && section->pageCount > 0) {
    section->currentPage = section->pageCount - 1;
    progressiveResumeLastPage_ = false;
    updateRequired = true;
    INX_SERIAL.printf("[%lu] [OPEN-TIME] resumed last page after progressive layout rebuild page=%d\n", millis(),
                      section->currentPage);
  }

  if (progressiveResumePage_ >= 0 && section && section->pageCount > progressiveResumePage_) {
    section->currentPage = progressiveResumePage_;
    progressiveResumePage_ = -1;
    updateRequired = true;
    INX_SERIAL.printf("[%lu] [OPEN-TIME] resumed saved page after progressive layout rebuild page=%d\n", millis(),
                      section->currentPage);
  }

  if (initialSectionBuildDeferred_) {
#if !defined(SIMULATOR)
    if (initialSectionBuildTask_) {
      if (!initialSectionBuildFinished_) {
        return;
      }
      if (!section || !section->progressiveActive()) {
        initialSectionBuildTask_ = nullptr;
        initialSectionBuildFinished_ = false;
        initialSectionBuildDeferred_ = false;
        return;
      }
      initialSectionBuildTask_ = nullptr;
      initialSectionBuildFinished_ = false;
    }
#endif
    initialSectionBuildDeferred_ = false;
#if defined(SIMULATOR)
    INX_SERIAL.printf("[%lu] [OPEN-TIME] initial chapter background build started after first page\n", millis());
#else
    initialSectionBuildTargetPages_ = 0;
    initialSectionBuildStopRequested_ = false;
    initialSectionBuildFinished_ = false;
    const BaseType_t workerCore = ARDUINO_RUNNING_CORE == 0 ? 1 : 0;
    const BaseType_t taskResult = xTaskCreatePinnedToCoreWithCaps(
        &EpubActivity::initialSectionBuildTaskTrampoline, "EpubInitialSection", 32768, this, 1,
        &initialSectionBuildTask_, workerCore, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (taskResult != pdPASS) {
      INX_SERIAL.printf("[%lu] [OPEN-TIME] initial chapter task create failed after first page\n", millis());

      initialSectionBuildPauseUntil_ = millis() + 1000;
      initialSectionBuildDeferred_ = true;
      initialSectionBuildTask_ = nullptr;
      initialSectionBuildFinished_ = false;
    } else {
      INX_SERIAL.printf("[%lu] [OPEN-TIME] initial chapter background build started after first page core=%d\n",
                        millis(), static_cast<int>(workerCore));
    }
#endif
    return;
  }

#if defined(SIMULATOR)
  if (!section || !section->progressiveActive()) return;
  if (static_cast<int32_t>(millis() - initialSectionBuildPauseUntil_) < 0) return;
  if (pageTurnTracePending_) return;
  if (static_cast<int32_t>(millis() - initialSectionBuildNextPumpAt_) < 0) return;
  initialSectionBuildNextPumpAt_ = millis() + 5;
  const uint16_t pagesBefore = section->pageCount;
  section->pumpProgressive(4);
  if (!section->progressiveActive()) {
    INX_SERIAL.printf("[%lu] [OPEN-TIME] initial chapter progressive complete pages=%u\n", millis(),
                      static_cast<unsigned>(section->pageCount));
  } else if (section->pageCount != pagesBefore && section->pageCount % 100 == 0) {
    INX_SERIAL.printf("[%lu] [OPEN-TIME] initial chapter progressive pages=%u\n", millis(),
                      static_cast<unsigned>(section->pageCount));
  }
#endif
}

void EpubActivity::stopInitialSectionBuild(const bool persistProgressiveCache) {
  initialSectionBuildDeferred_ = false;
  initialSectionBuildTargetPages_ = 0;
  progressiveResumePage_ = -1;
  progressiveResumeLastPage_ = false;
  if (initialSectionBuildTask_) {
    initialSectionBuildStopRequested_ = true;
    while (!initialSectionBuildFinished_) {
      vTaskDelay(pdMS_TO_TICKS(1));
    }
    initialSectionBuildTask_ = nullptr;
    initialSectionBuildFinished_ = false;
    initialSectionBuildStopRequested_ = false;
    initialSectionBuildPauseUntil_ = 0;
  }
  if (persistProgressiveCache && section) {
    section->persistProgressivePages();
  }
}

bool EpubActivity::startInitialSectionBuild(const ViewportInfo& info, const int minimumPages,
                                            const bool openImmediately, const bool waitForFirstPage) {
  if (!epub || section || epub->getSpineItemsCount() <= 0) return false;

  const int targetPages =
      openImmediately ? std::max(1, minimumPages) : std::max(kInitialProgressivePages, minimumPages);
  const int spineIndex = currentSpineIndex;
  std::shared_ptr<Epub> sharedEpub = std::shared_ptr<Epub>(epub.get(), [](Epub*) {});
  auto candidate = std::unique_ptr<Section>(new Section(sharedEpub, spineIndex, renderer));
  const bool hideWatermark = READER_SETTINGS.hideWatermark != 0;
  INX_SERIAL.printf("[%lu] [OPEN-TIME] progressive chapter start spine=%d hideWatermark=%d firstPagePresented=%d\n",
                    millis(), spineIndex, hideWatermark ? 1 : 0, firstPagePresented_ ? 1 : 0);
  if (!candidate->beginProgressiveSectionFile(
          info.fontId, FontManager::getNextFont(info.fontId), FontManager::getMaxFontId(info.fontId),
          info.lineCompression, info.wordSpacing, bookSettings.extraParagraphSpacing, bookSettings.paragraphAlignment,
          info.width, info.height, bookSettings.hyphenationEnabled, bookSettings.paragraphCssIndentEnabled != 0,
          bookSettings.bionicReadingEnabled != 0, false, hideWatermark)) {
    INX_SERIAL.printf("[%lu] [OPEN-TIME] progressive chapter start failed spine=%d hideWatermark=%d\n", millis(),
                      spineIndex, hideWatermark ? 1 : 0);
    return false;
  }

  section = std::move(candidate);
  section->knownPageCount = (currentSpineIndex == cachedSpineIndex) ? cachedChapterTotalPageCount : 0;
  initialSectionBuildTargetPages_ = targetPages;
  initialSectionBuildNextPumpAt_ = 0;
  // Keep the initial-open settling delay, but do not add it to a later
  // chapter turn after the reader has already displayed its first page.
  initialSectionBuildPauseUntil_ = millis() + (firstPagePresented_ ? 0 : 250);
  initialSectionBuildStopRequested_ = false;
  initialSectionBuildFinished_ = false;
#if !defined(SIMULATOR)

  const BaseType_t workerCore = ARDUINO_RUNNING_CORE == 0 ? 1 : 0;
  const BaseType_t taskResult = xTaskCreatePinnedToCoreWithCaps(
      &EpubActivity::initialSectionBuildTaskTrampoline, "EpubInitialSection", 32768, this, 1, &initialSectionBuildTask_,
      workerCore, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (taskResult != pdPASS) {
    initialSectionBuildTask_ = nullptr;
    INX_SERIAL.printf("[%lu] [OPEN-TIME] initial chapter task create failed before first page\n", millis());
    section.reset();
    return false;
  }
  initialSectionBuildDeferred_ = true;
#endif
  const unsigned long start = millis();
  if (!waitForFirstPage) {
    section->currentPage = 0;
    INX_SERIAL.printf("[%lu] [OPEN-TIME] initial chapter build started async spine=%d\n", millis(), spineIndex);
    return true;
  }
  while (section->progressiveActive() && section->pageCount < targetPages) {
#if defined(SIMULATOR)
    if (!section->pumpProgressive(4)) {
      if (!section->progressiveActive()) break;
    }
#else
    if (initialSectionBuildFinished_) break;
    vTaskDelay(pdMS_TO_TICKS(1));
#endif
    yield();
  }

  if (!section || section->pageCount == 0) {
    section.reset();
    return false;
  }

  section->currentPage = nextPageNumber >= 0 && nextPageNumber < section->pageCount ? nextPageNumber : 0;
  if (!section->progressiveActive()) {
    INX_SERIAL.printf("[%lu] [OPEN-TIME] initial chapter complete pages=%u build=%lu ms\n", millis(),
                      static_cast<unsigned>(section->pageCount), millis() - start);
    return true;
  }

#ifdef SIMULATOR
  initialSectionBuildDeferred_ = true;
  INX_SERIAL.printf(
      "[%lu] [OPEN-TIME] initial chapter progressive ready; deferring background build until first page\n", millis());
  return true;
#else
  INX_SERIAL.printf(
      "[%lu] [OPEN-TIME] initial chapter progressive ready spine=%d available=%u target=%d build=%lu ms\n", millis(),
      spineIndex, static_cast<unsigned>(section->pageCount), targetPages, millis() - start);
  return true;
#endif
}

void EpubActivity::nextChapterPrefetchTaskTrampoline(void* param) {
  static_cast<EpubActivity*>(param)->nextChapterPrefetchTaskLoop();
}

void EpubActivity::nextChapterPrefetchTaskLoop() {
  for (;;) {
    if (!nextChapterPrefetchMutex_) break;
    bool shouldRun = false;
    xSemaphoreTake(nextChapterPrefetchMutex_, portMAX_DELAY);
    shouldRun = !nextChapterPrefetchStopRequested_ && nextChapterPrefetch_ && nextChapterPrefetch_->progressiveActive();
    xSemaphoreGive(nextChapterPrefetchMutex_);

    bool layoutLocked = false;
    if (shouldRun && (readerLayoutMutex_ == nullptr || xSemaphoreTake(readerLayoutMutex_, 0) == pdTRUE)) {
      layoutLocked = readerLayoutMutex_ != nullptr;

      // Do not hold nextChapterPrefetchMutex_ during SD/file work. Page turns
      // need that mutex to stop or adopt the prefetch, and blocking it here
      // makes a cache/open failure look like a frozen input system.
      vTaskDelay(pdMS_TO_TICKS(1));
      nextChapterPrefetch_->pumpProgressive(1);
      if (layoutLocked) xSemaphoreGive(readerLayoutMutex_);
      vTaskDelay(pdMS_TO_TICKS(1));
    }
    bool finished = false;
    xSemaphoreTake(nextChapterPrefetchMutex_, portMAX_DELAY);
    finished = nextChapterPrefetch_ && !nextChapterPrefetch_->progressiveActive();
    xSemaphoreGive(nextChapterPrefetchMutex_);
    if (!shouldRun || finished) break;

    vTaskDelay(pdMS_TO_TICKS(10));
  }
  if (nextChapterPrefetchMutex_) {
    xSemaphoreTake(nextChapterPrefetchMutex_, portMAX_DELAY);
    nextChapterPrefetchFinished_ = true;
    xSemaphoreGive(nextChapterPrefetchMutex_);
  } else {
    nextChapterPrefetchFinished_ = true;
  }
  vTaskDeleteWithCaps(nullptr);

  for (;;) vTaskDelay(pdMS_TO_TICKS(1000));
}

void EpubActivity::pauseNextChapterPrefetchForPageTurn() {
  nextChapterPrefetchRetryAt_ = 0;
  if (!nextChapterPrefetchMutex_) return;
  if (xSemaphoreTake(nextChapterPrefetchMutex_, 0) == pdTRUE) {
    nextChapterPrefetchStopRequested_ = false;
    xSemaphoreGive(nextChapterPrefetchMutex_);
  }
}

void EpubActivity::stopNextChapterPrefetch(const bool discard) {
  if (nextChapterPrefetchMutex_) {
    xSemaphoreTake(nextChapterPrefetchMutex_, portMAX_DELAY);
    nextChapterPrefetchStopRequested_ = true;
    xSemaphoreGive(nextChapterPrefetchMutex_);
  } else {
    nextChapterPrefetchStopRequested_ = true;
  }
  while (nextChapterPrefetchTask_) {
    bool finished = nextChapterPrefetchFinished_;
    if (nextChapterPrefetchMutex_) {
      xSemaphoreTake(nextChapterPrefetchMutex_, portMAX_DELAY);
      finished = nextChapterPrefetchFinished_;
      xSemaphoreGive(nextChapterPrefetchMutex_);
    }
    if (finished) break;
    vTaskDelay(pdMS_TO_TICKS(10));
  }
  nextChapterPrefetchTask_ = nullptr;
  if (discard) {
    if (nextChapterPrefetchMutex_) {
      xSemaphoreTake(nextChapterPrefetchMutex_, portMAX_DELAY);
      nextChapterPrefetch_.reset();
      nextChapterPrefetchSpine_ = -1;
      nextChapterPrefetchStopRequested_ = false;
      nextChapterPrefetchFinished_ = false;
      xSemaphoreGive(nextChapterPrefetchMutex_);
    } else {
      nextChapterPrefetch_.reset();
      nextChapterPrefetchSpine_ = -1;
      nextChapterPrefetchStopRequested_ = false;
      nextChapterPrefetchFinished_ = false;
    }
  }
  if (!discard) {
    nextChapterPrefetchStopRequested_ = false;
    nextChapterPrefetchFinished_ = false;
  }
}

bool EpubActivity::generateDeferredCoverAsset() {
  EpubImagePrefetch::IoLock ioLock;
  if (!epub || epub->getCoverItemHref().empty()) return true;

  const std::string coverBmpPath = epub->getCoverBmpPath(false);
  const std::string coverJpegPath = epub->getCoverJpegPath(false);
  const std::string coverPngPath = epub->getCoverPngPath(false);
  const bool sourceIsPng = StringUtils::checkFileExtension(epub->getCoverItemHref(), ".png");
  const bool staleBitmapCover = SdMan.exists(coverBmpPath.c_str()) && !epub->hasDetailedCoverBmp(false);
  const bool hasCover = sourceIsPng ? SdMan.exists(coverPngPath.c_str())
                                    : (SdMan.exists(coverJpegPath.c_str()) || SdMan.exists(coverPngPath.c_str()) ||
                                       SdMan.exists(coverBmpPath.c_str()));
  if (hasCover && !staleBitmapCover) {
    INX_SERIAL.printf("[%lu] [THUMB-GEN] deferred cover already cached cache=%s\n", millis(),
                      epub->getCachePath().c_str());
    return true;
  }

  if (staleBitmapCover) SdMan.remove(coverBmpPath.c_str());
  const bool generated = epub->generateCoverBmp(false);
  INX_SERIAL.printf("[%lu] [THUMB-GEN] deferred cover complete generated=%d cache=%s\n", millis(), generated ? 1 : 0,
                    epub->getCachePath().c_str());
  return generated;
}

void EpubActivity::serviceDeferredCoverGeneration() {
  if (!deferredCoverPending_ || deferredCoverRunning_ || !firstPagePresented_ || !epub || updateRequired ||
      pageTurnTracePending_ || subActivity || settingsDrawerVisible) {
    return;
  }

  if (initialSectionBuildTask_) {
    if (!initialSectionBuildFinished_) return;
    stopInitialSectionBuild();
  }
  if (section && section->progressiveActive()) return;
  if (nextChapterPrefetchTask_) return;

  deferredCoverRunning_ = true;
  INX_SERIAL.printf("[%lu] [THUMB-GEN] deferred cover started after chapter writers idle\n", millis());
  const bool coverReady = generateDeferredCoverAsset();
  deferredCoverRunning_ = false;
  deferredCoverPending_ = false;
  if (!coverReady) {
    INX_SERIAL.printf("[%lu] [THUMB-GEN] deferred cover stopped after write failure; retry on next book open\n",
                      millis());
  }
}

void EpubActivity::stopDeferredCoverGeneration() {
  deferredCoverPending_ = false;
  deferredCoverRunning_ = false;
}

void EpubActivity::serviceNextChapterPrefetch() {
  if (!epub || !section || bookFinished_ || subActivity || settingsDrawerVisible || updateRequired) return;
  bool prefetchFinished = false;
  if (nextChapterPrefetchTask_ && nextChapterPrefetchMutex_) {
    if (xSemaphoreTake(nextChapterPrefetchMutex_, 0) != pdTRUE) return;
    prefetchFinished = nextChapterPrefetchFinished_;
    xSemaphoreGive(nextChapterPrefetchMutex_);
  }
  if (nextChapterPrefetchTask_ && prefetchFinished) {
    nextChapterPrefetchTask_ = nullptr;
    if (nextChapterPrefetchMutex_) {
      if (xSemaphoreTake(nextChapterPrefetchMutex_, 0) != pdTRUE) return;
      const int finishedSpine = nextChapterPrefetchSpine_;
      const uint16_t finishedPages = nextChapterPrefetch_ ? nextChapterPrefetch_->pageCount : 0;
      if (finishedPages > 0) {
        INX_SERIAL.printf("[%lu] [OPEN-TIME] next chapter prefetched spine=%d pages=%u\n", millis(), finishedSpine,
                          static_cast<unsigned>(finishedPages));

        nextChapterCacheValidatedSpine_ = finishedSpine;
      } else {
        nextChapterPrefetch_.reset();
        nextChapterPrefetchSpine_ = -1;
        nextChapterPrefetchRetryAt_ = millis() + 30000;
      }
      xSemaphoreGive(nextChapterPrefetchMutex_);
    }
  }

  const int nextSpine = currentSpineIndex + 1;
  if (nextSpine < 0 || nextSpine >= epub->getSpineItemsCount()) return;
  if (nextChapterCacheValidatedSpine_ == nextSpine) return;
  if (nextChapterPrefetchTask_ || nextChapterPrefetch_) return;
  if (nextChapterPrefetchRetryAt_ != 0 && static_cast<int32_t>(millis() - nextChapterPrefetchRetryAt_) < 0) {
    return;
  }

  const std::string cachePath = epub->getCachePath() + "/sections/" + std::to_string(nextSpine) + ".bin";
  ViewportInfo info = calculateViewport();
  std::shared_ptr<Epub> sharedEpub = std::shared_ptr<Epub>(epub.get(), [](Epub*) {});

  bool cacheExists = false;
  {
    EpubImagePrefetch::IoLock ioLock;
    cacheExists = SdMan.exists(cachePath.c_str());
  }
  if (cacheExists) {
    auto existing = std::unique_ptr<Section>(new Section(sharedEpub, nextSpine, renderer));
    const bool cacheReady = existing->loadSectionFile(
        info.fontId, info.lineCompression, info.wordSpacing, bookSettings.extraParagraphSpacing,
        bookSettings.paragraphAlignment, info.width, info.height, bookSettings.hyphenationEnabled,
        bookSettings.paragraphCssIndentEnabled != 0, bookSettings.bionicReadingEnabled != 0,
        READER_SETTINGS.hideWatermark != 0);
    if (cacheReady) {
      nextChapterCacheValidatedSpine_ = nextSpine;
      return;
    }
    INX_SERIAL.printf("[%lu] [OPEN-TIME] discarded incomplete next chapter cache spine=%d\n", millis(), nextSpine);
  }

  auto candidate = std::unique_ptr<Section>(new Section(sharedEpub, nextSpine, renderer));
  if (!candidate->beginProgressiveSectionFile(
          info.fontId, FontManager::getNextFont(info.fontId), FontManager::getMaxFontId(info.fontId),
          info.lineCompression, info.wordSpacing, bookSettings.extraParagraphSpacing, bookSettings.paragraphAlignment,
          info.width, info.height, bookSettings.hyphenationEnabled, bookSettings.paragraphCssIndentEnabled != 0,
          bookSettings.bionicReadingEnabled != 0, false, READER_SETTINGS.hideWatermark != 0)) {
    INX_SERIAL.printf("[%lu] [OPEN-TIME] next chapter prefetch storage start failed spine=%d\n", millis(), nextSpine);
    nextChapterPrefetchRetryAt_ = millis() + 30000;
    return;
  }

  if (!nextChapterPrefetchMutex_) nextChapterPrefetchMutex_ = xSemaphoreCreateMutex();
  if (!nextChapterPrefetchMutex_) {
    candidate.reset();
    nextChapterPrefetchRetryAt_ = millis() + 30000;
    return;
  }

  if (xSemaphoreTake(nextChapterPrefetchMutex_, 0) != pdTRUE) {
    candidate.reset();
    nextChapterPrefetchRetryAt_ = millis() + 25;
    return;
  }
  nextChapterPrefetchSpine_ = nextSpine;
  nextChapterPrefetch_ = std::move(candidate);
  nextChapterPrefetchStopRequested_ = false;
  nextChapterPrefetchFinished_ = false;
  xSemaphoreGive(nextChapterPrefetchMutex_);

  const BaseType_t workerCore = ARDUINO_RUNNING_CORE == 0 ? 1 : 0;
  const BaseType_t taskResult =
      xTaskCreatePinnedToCoreWithCaps(&EpubActivity::nextChapterPrefetchTaskTrampoline, "EpubNextChapter", 16384, this,
                                      1, &nextChapterPrefetchTask_, workerCore, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (taskResult != pdPASS) {
    INX_SERIAL.printf("[%lu] [OPEN-TIME] next chapter prefetch task create failed spine=%d core=%d\n", millis(),
                      nextSpine, static_cast<int>(workerCore));
    std::unique_ptr<Section> failedPrefetch;
    if (nextChapterPrefetchMutex_) {
      xSemaphoreTake(nextChapterPrefetchMutex_, portMAX_DELAY);
      failedPrefetch = std::move(nextChapterPrefetch_);
      nextChapterPrefetchSpine_ = -1;
      nextChapterPrefetchStopRequested_ = false;
      nextChapterPrefetchFinished_ = false;
      xSemaphoreGive(nextChapterPrefetchMutex_);
    } else {
      failedPrefetch = std::move(nextChapterPrefetch_);
      nextChapterPrefetchSpine_ = -1;
      nextChapterPrefetchStopRequested_ = false;
      nextChapterPrefetchFinished_ = false;
    }

    failedPrefetch.reset();
    nextChapterPrefetchTask_ = nullptr;
    nextChapterPrefetchRetryAt_ = millis() + 30000;
    return;
  }
  INX_SERIAL.printf("[%lu] [OPEN-TIME] next chapter prefetch started spine=%d core=%d\n", millis(), nextSpine,
                    static_cast<int>(workerCore));
}

/**
 * @brief Sets up orientation based on book settings
 */
void EpubActivity::setupOrientation() {
  switch (bookSettings.orientation) {
    case SystemSetting::ORIENTATION::PORTRAIT:
      renderer.setOrientation(GfxRenderer::Orientation::Portrait);
      break;
    case SystemSetting::ORIENTATION::LANDSCAPE_CW:
      renderer.setOrientation(GfxRenderer::Orientation::LandscapeClockwise);
      break;
    case SystemSetting::ORIENTATION::INVERTED:
      renderer.setOrientation(GfxRenderer::Orientation::PortraitInverted);
      break;
    case SystemSetting::ORIENTATION::LANDSCAPE_CCW:
      renderer.setOrientation(GfxRenderer::Orientation::LandscapeCounterClockwise);
      break;
    default:
      break;
  }

  mappedInput.setInvertDirectionalAxes180(renderer.getOrientation() == GfxRenderer::Orientation::LandscapeClockwise);
}

bool EpubActivity::syncSettingsFromGlobalIfNeeded() {
  if (bookSettings.useCustomSettings) {
    return false;
  }

  const BookSettings before = bookSettings;
  bookSettings.loadFromGlobalSettings();
  bookSettings.useCustomSettings = false;
  return bookSettings != before;
}

void EpubActivity::onBookSettingsLiveLayoutSync() {
  if (settingsDrawer) {
    settingsDrawer->relayoutForRendererChange();
  }
}

/**
 * @brief Loads progress from file using BookProgress handler
 */
void EpubActivity::loadProgress() {
  if (!bookProgress) {
    return;
  }

  BookProgress::Data data;
  int totalSpines = epub->getSpineItemsCount();

  const bool loaded = bookProgress->load(data);
  const bool valid = loaded && (totalSpines <= 0 || bookProgress->validate(data, totalSpines));
  if (valid) {
    currentSpineIndex = data.spineIndex;
    nextPageNumber = data.pageNumber;
    cachedSpineIndex = currentSpineIndex;
    cachedChapterTotalPageCount = data.chapterPageCount;
    INX_SERIAL.printf("[%lu] [OPEN-TIME] progress loaded%s spine=%u page=%u/%u\n", millis(),
                      totalSpines <= 0 ? " (validation deferred)" : "", static_cast<unsigned>(data.spineIndex),
                      static_cast<unsigned>(data.pageNumber + 1), static_cast<unsigned>(data.chapterPageCount));
  } else {
    INX_SERIAL.printf("[%lu] [OPEN-TIME] progress %s; preserving record and resetting in memory\n", millis(),
                      loaded ? "invalid" : "missing/unreadable");
    currentSpineIndex = 0;
    nextPageNumber = 0;
    cachedSpineIndex = 0;
    cachedChapterTotalPageCount = 0;
  }
}

/**
 * @brief Saves current progress using BookProgress handler
 * @param spineIndex Current spine index
 * @param currentPage Current page number
 * @param pageCount Total pages in current chapter
 */
void EpubActivity::saveProgress(int spineIndex, int currentPage, int pageCount, const bool saveRecentNow) {
  if (!bookProgress || !epub) {
    return;
  }

  const int persistedChapterPageCount =
      (spineIndex == cachedSpineIndex) ? std::max(pageCount, cachedChapterTotalPageCount) : pageCount;
  const bool sameProgress = spineIndex == lastPersistedProgressSpine_ && currentPage == lastPersistedProgressPage_ &&
                            persistedChapterPageCount == lastPersistedProgressCount_;
  if (sameProgress) {
    if (saveRecentNow && pageCount > 0) {
      const float progress =
          epub->calculateProgress(spineIndex, static_cast<float>(currentPage) / static_cast<float>(pageCount));
      RECENT_BOOKS.addBook(epub->getPath(), epub->getCachePath(), epub->getTitle(), epub->getAuthor(), progress, true,
                           false);
    }
    return;
  }

  BookProgress::Data data;
  data.spineIndex = spineIndex;
  data.pageNumber = currentPage;
  data.chapterPageCount = persistedChapterPageCount;
  data.lastReadTimestamp = millis();

  if (pageCount > 0) {
    float spineProgress = static_cast<float>(currentPage) / static_cast<float>(pageCount);
    data.progressPercent = epub->calculateProgress(spineIndex, spineProgress) * 100.0f;
  }

  if (!bookProgress->save(data)) {
    INX_SERIAL.printf("[%lu] [OPEN-TIME] progress save failed spine=%d page=%d/%d\n", millis(), spineIndex,
                      currentPage + 1, pageCount);
    return;
  }
  lastPersistedProgressSpine_ = spineIndex;
  lastPersistedProgressPage_ = currentPage;
  lastPersistedProgressCount_ = persistedChapterPageCount;

  if (pageCount > 0) {
    float spineProgress = static_cast<float>(currentPage) / static_cast<float>(pageCount);
    float bookProgressValue = epub->calculateProgress(spineIndex, spineProgress);
    RECENT_BOOKS.addBook(epub->getPath(), epub->getCachePath(), epub->getTitle(), epub->getAuthor(), bookProgressValue,
                         saveRecentNow, false);
  }
}

/**
 * @brief Loads and sets up the current section
 */
void EpubActivity::loadCurrentSection(const bool showProgress, const bool waitForFirstPage) {
  const unsigned long chapterStart = millis();
  stopInitialSectionBuild();
  if (!epub) {
    section.reset();
    return;
  }

  ViewportInfo info = calculateViewport();
  section.reset();
  const int totalSpines = epub->getSpineItemsCount();
  const int direction = nextPageNumber == static_cast<int>(UINT16_MAX) ? -1 : 1;
  const int requestedSpine = currentSpineIndex;
  int spineIndex = currentSpineIndex;

  while (spineIndex >= 0 && spineIndex < totalSpines) {
    auto newSection = loadSection(spineIndex, info, showProgress, false);
    if (!newSection) {
      const int requestedPage = nextPageNumber;
      currentSpineIndex = spineIndex;
      nextPageNumber = 0;
      if (startInitialSectionBuild(info, 1, true, waitForFirstPage)) {
        progressiveResumeLastPage_ = requestedPage == static_cast<int>(UINT16_MAX);
        progressiveResumePage_ = !progressiveResumeLastPage_ && requestedPage > 0 ? requestedPage : -1;
        INX_SERIAL.printf("[%lu] [OPEN-TIME] layout cache miss; first page %s spine=%d saved_page=%d\n", millis(),
                          waitForFirstPage ? "ready" : "queued", spineIndex, requestedPage);
        return;
      }
      currentSpineIndex = spineIndex;
      nextPageNumber = requestedPage;
      if (!firstPagePresented_) {
        // Keep the legacy synchronous fallback only during the initial open.
        // After the reader is active, a progressive failure must not trigger a
        // full section build on the page-turn path: that path writes/removes
        // sections/<spine>.bin and blocks input while it does so.
        newSection = loadSection(spineIndex, info, showProgress, true);
      } else {
        INX_SERIAL.printf("[%lu] [EPA] progressive build failed; skipping synchronous SD fallback spine=%d\n", millis(),
                          spineIndex);
      }
    }
    if (!newSection) {
      INX_SERIAL.printf("[%lu] [EPA] loadCurrentSection: skipping non-renderable spine=%d direction=%d\n", millis(),
                        spineIndex, direction);
      spineIndex += direction;
      continue;
    }

    if (spineIndex != requestedSpine) {
      currentSpineIndex = spineIndex;
      nextPageNumber = direction < 0 ? static_cast<int>(UINT16_MAX) : 0;
      pendingPercentJump = false;
    }
    section = std::move(newSection);
    if (nextPageNumber == static_cast<int>(UINT16_MAX)) {
      section->currentPage = (section->pageCount > 0) ? (section->pageCount - 1) : 0;
    } else {
      section->currentPage = (nextPageNumber >= 0 && nextPageNumber < section->pageCount) ? nextPageNumber : 0;
    }

    if (cachedChapterTotalPageCount > 0 && currentSpineIndex == cachedSpineIndex &&
        section->pageCount != cachedChapterTotalPageCount) {
      float progress = static_cast<float>(section->currentPage) / static_cast<float>(cachedChapterTotalPageCount);
      int newPage = static_cast<int>(progress * section->pageCount);
      section->currentPage = std::min(newPage, section->pageCount - 1);
      cachedChapterTotalPageCount = 0;
    }
    INX_SERIAL.printf("[%lu] [OPEN-TIME] current chapter ready requested=%d actual=%d pages=%u total=%lu ms\n",
                      millis(), requestedSpine, currentSpineIndex, static_cast<unsigned>(section->pageCount),
                      millis() - chapterStart);
    return;
  }

  if (direction > 0) {
    currentSpineIndex = totalSpines;
    nextPageNumber = 0;
  }
}

/**
 * @brief Updates recent books and app state
 */
void EpubActivity::updateExternalState() {
  APP_STATE.lastRead = "";
  APP_STATE.saveToFile();

  float spineProgress = section ? static_cast<float>(section->currentPage) / section->pageCount : 0;
  float bookProgressValue = epub->calculateProgress(currentSpineIndex, spineProgress);
  RECENT_BOOKS.addBook(epub->getPath(), epub->getCachePath(), epub->getTitle(), epub->getAuthor(), bookProgressValue,
                       true, false);
}

void EpubActivity::servicePostOpenState() {
  if (!postOpenStatePending_ || !firstPagePresented_ || !epub) {
    return;
  }

  if (renderer.isRefreshBusy()) {
    return;
  }
  // Book opening keeps cover/thumbnail writes out of the critical path. Once
  // the first page is stable, arm the existing deferred generator; it will
  // still wait for chapter/prefetch writers and will no-op if the asset is
  // already cached.
  deferredCoverPending_ = true;
  postOpenStatePending_ = false;
  INX_SERIAL.printf("[%lu] [OPEN-TIME] post-open state kept in memory; deferred cover generation armed\n", millis());
}

void EpubActivity::serviceDeferredGlyphPrewarm() {
  if (!deferredGlyphPrewarmPending_ || !firstPagePresented_ || !epub || !section) return;
  deferredGlyphPrewarmPending_ = false;
  FontManager::prewarmReaderGlyphs(bookSettings.getReaderFontId(), renderer);
}

/**
 * @brief Fast path for books that were opened before
 */
void EpubActivity::fastPath() {
  const unsigned long fastStart = millis();
  const unsigned long progressStart = millis();
  loadProgress();
  const unsigned long progressMs = millis() - progressStart;
  const unsigned long fontStart = millis();

  FontManager::ensureReaderLayoutFonts(calculateViewport().fontId, renderer, false);
  const unsigned long fontMs = millis() - fontStart;
  int totalSpineItems = epub->getSpineItemsCount();
  if (currentSpineIndex >= totalSpineItems) {
    currentSpineIndex = 0;
    nextPageNumber = 0;
    cachedSpineIndex = 0;
    cachedChapterTotalPageCount = 0;
  }
  if (initialSpineIndex_ >= 0 && initialSpineIndex_ < totalSpineItems && initialPageNumber_ >= 0) {
    currentSpineIndex = initialSpineIndex_;
    nextPageNumber = initialPageNumber_;
    cachedSpineIndex = currentSpineIndex;
    cachedChapterTotalPageCount = 0;
  }

  const unsigned long sectionStart = millis();
  const std::string sectionCachePath = epub->getCachePath() + "/sections/" + std::to_string(currentSpineIndex) + ".bin";
  const bool hasSectionCache = SdMan.exists(sectionCachePath.c_str());
  const int savedPage = nextPageNumber;
  if (!hasSectionCache && startInitialSectionBuild(calculateViewport(), std::max(1, savedPage + 1), true)) {
    INX_SERIAL.printf("[%lu] [OPEN-TIME] fast path cache miss restored saved page spine=%d page=%d saved_frontier=%d\n",
                      millis(), currentSpineIndex, savedPage, cachedChapterTotalPageCount);
  } else {
    loadCurrentSection();
  }
  const unsigned long sectionMs = millis() - sectionStart;
  const unsigned long statusStart = millis();
  statusBar = std::unique_ptr<StatusBar>(new StatusBar(renderer, *epub, bookSettings, &readingStats_));
  INX_SERIAL.printf("[%lu] [OPEN-TIME] fast path progress=%lu fonts=%lu chapter=%lu status=%lu total=%lu ms\n",
                    millis(), progressMs, fontMs, sectionMs, millis() - statusStart, millis() - fastStart);
}

/**
 * @brief Slow path for new books
 */
bool EpubActivity::slowPath() {
  const unsigned long slowStart = millis();
  INX_SERIAL.printf("[%lu] [THUMB-GEN] slowPath start book=%s cache=%s\n", millis(), epub->getPath().c_str(),
                    epub->getCachePath().c_str());
  const unsigned long epubLoadStart = millis();
  if (!epub->isLoaded() && !epub->load(true)) {
    readerPopup("Book seems corrupted");
    onGoBack();
    return false;
  }
  const unsigned long epubLoadMs = millis() - epubLoadStart;

  unsigned long coverMs = 0;
  deferredCoverPending_ = false;
  INX_SERIAL.printf("[%lu] [THUMB-GEN] cover generation disabled during book open; SD writes deferred\n", millis());

  constexpr unsigned long thumbMs = 0;
  const int initialSpine = epub->getSpineIndexForInitialOpen();

  const bool hasSavedProgress = bookProgress && bookProgress->exists();
  INX_SERIAL.printf("[%lu] [OPEN-TIME] slow path progress probe cache=%s exists=%d\n", millis(),
                    epub->getCachePath().c_str(), hasSavedProgress ? 1 : 0);
  if (hasSavedProgress) {
    loadProgress();
    INX_SERIAL.printf("[%lu] [OPEN-TIME] slow path restored saved location spine=%d page=%d\n", millis(),
                      currentSpineIndex, nextPageNumber + 1);
  } else {
    currentSpineIndex = initialSpine;
    nextPageNumber = 0;
  }
  if (initialSpineIndex_ >= 0 && initialSpineIndex_ < epub->getSpineItemsCount() && initialPageNumber_ >= 0) {
    currentSpineIndex = initialSpineIndex_;

    INX_SERIAL.printf("[%lu] [OPEN-TIME] slow path first-page override requested=%d\n", millis(), initialPageNumber_);
  }

  const unsigned long fontStart = millis();
  FontManager::ensureReaderLayoutFonts(calculateViewport().fontId, renderer, false);
  const unsigned long fontMs = millis() - fontStart;
  INX_SERIAL.printf("[%lu] [OPEN-TIME] book-state registration deferred until clean exit\n", millis());

  const unsigned long sectionStart = millis();
  bool progressiveStarted = false;
  const int firstProgressiveSpine = currentSpineIndex;
  while (!progressiveStarted && currentSpineIndex < epub->getSpineItemsCount()) {
    const int requestedPage = nextPageNumber;
    progressiveStarted = startInitialSectionBuild(calculateViewport(), std::max(1, requestedPage + 1), true);
    if (progressiveStarted) break;
    INX_SERIAL.printf("[%lu] [OPEN-TIME] slow path progressive skipped spine=%d; trying spine=%d\n", millis(),
                      currentSpineIndex, currentSpineIndex + 1);
    ++currentSpineIndex;
    nextPageNumber = 0;
  }
  if (currentSpineIndex != firstProgressiveSpine) {
    INX_SERIAL.printf("[%lu] [OPEN-TIME] slow path first readable progressive spine=%d\n", millis(), currentSpineIndex);
  }
  if (!progressiveStarted) {
    loadCurrentSection(false);
  }
  const unsigned long sectionMs = millis() - sectionStart;

  statusBar = std::unique_ptr<StatusBar>(new StatusBar(renderer, *epub, bookSettings, &readingStats_));
  INX_SERIAL.printf("[%lu] [OPEN-TIME] slow path epub=%lu cover=%lu thumb=%lu fonts=%lu chapter=%lu total=%lu ms\n",
                    millis(), epubLoadMs, coverMs, thumbMs, fontMs, sectionMs, millis() - slowStart);
  if (!section) {
    readerPopup("Error loading chapter");
    onGoBack();
    return false;
  }
  return true;
}

/**
 * @brief Called when entering the activity
 */
void EpubActivity::onEnter() {
  ActivityWithSubactivity::onEnter();
  bookFinished_ = false;
  deferredCoverPending_ = false;
  deferredCoverRunning_ = false;
  firstPagePresented_ = false;
  postOpenStatePending_ = false;
  deferredGlyphPrewarmPending_ = true;
  btnBindings_.reset();
  epub->setupCacheDir();

  loadReaderTouchSetting();
  if (!readerLayoutMutex_) readerLayoutMutex_ = xSemaphoreCreateMutex();

  syncSettingsFromGlobalIfNeeded();
  setupOrientation();

  bookProgress.reset(new BookProgress(epub->getCachePath()));

  bool hasProgress = bookProgress->exists();
  const std::string progressPath = epub->getCachePath() + "/progress.bin";
  const bool directProgressExists = SdMan.exists(progressPath.c_str());
  INX_SERIAL.printf("[%lu] [OPEN-TIME] progress probe before epub load cache=%s exists=%d\n", millis(),
                    epub->getCachePath().c_str(), hasProgress ? 1 : 0);
  INX_SERIAL.printf("[%lu] [OPEN-TIME] progress direct probe path=%s exists=%d\n", millis(), progressPath.c_str(),
                    directProgressExists ? 1 : 0);
  const bool useFastPath = epub->isLoaded() && hasProgress;
  INX_SERIAL.printf("[%lu] [OPEN-TIME] open mode=%s metadata_loaded=%d progress=%d\n", millis(),
                    useFastPath ? "FAST" : "SLOW", epub->isLoaded() ? 1 : 0, hasProgress ? 1 : 0);

  if (useFastPath) {
    fastPath();
  } else {
    if (!slowPath()) {
      return;
    }
  }

  bookmarks_.load(*epub);
  initStats();
  postOpenStatePending_ = true;

  updateRequired = true;
  lastAutoPageTurnTime = millis();
  bookLayoutAppliedOrientation_ = bookSettings.orientation;
  statusBarLayout_.markApplied(bookSettings);

  lastGoodSpineIndex_ = currentSpineIndex;
  lastGoodPageNumber_ = nextPageNumber;
  chapterRecoveryAttempted_ = false;
  invalidatePreparedPage();

  annUi_.clearSessionAndCapture();
}

bool EpubActivity::preventAutoSleep() { return SETTINGS.shakePageTurn != 0; }

int EpubActivity::wordAt(const int x, const int y) const {
  constexpr int padding = 8;
  for (size_t i = 0; i < touchWords_.size(); ++i) {
    const PageWordHit& word = touchWords_[i];
    if (x >= word.screenX - padding && x < word.screenX + word.screenW + padding && y >= word.screenY - padding &&
        y < word.screenY + word.screenH + padding) {
      return static_cast<int>(i);
    }
  }
  return -1;
}

void EpubActivity::closeWordSelection() {
  const bool hadWordSelection = wordSelectionOpen_;
  wordSelectionOpen_ = false;
  wordActionsOpen_ = false;
  selectedWord_ = -1;
  wordSelectionAnchor_ = -1;
  wordSelectionFocus_ = -1;
  wordSelectionHandleDragActive_ = false;
  wordSelectionDraggingStart_ = false;
  wordSelectionDraggingOnWord_ = false;
  if (hadWordSelection) {
    annUi_.clearExternalFramebuffer();
  }
  std::vector<PageWordHit>().swap(touchWords_);
}

bool EpubActivity::wordSelectionIsMultiple() const {
  return wordSelectionAnchor_ >= 0 && wordSelectionFocus_ >= 0 && wordSelectionAnchor_ != wordSelectionFocus_;
}

std::vector<std::string> EpubActivity::currentWordActions() const {
  std::vector<std::string> actions;
  if (!wordSelectionIsMultiple()) {
    actions.push_back("Look up");
  }
  const size_t selectedLo = static_cast<size_t>(std::min(wordSelectionAnchor_, wordSelectionFocus_));
  const size_t selectedHi = static_cast<size_t>(std::max(wordSelectionAnchor_, wordSelectionFocus_));
  bool selectionIsHighlighted = false;
  for (const auto& stored : annUi_.storedRanges()) {
    if (stored.first <= selectedHi && selectedLo <= stored.second) {
      selectionIsHighlighted = true;
      break;
    }
  }
  if (!selectionIsHighlighted && section) {
    for (const EpubAnnotationRecord& record : annUi_.annotations().records()) {
      if (!EpubAnnotations::recordTouchesPage(record, currentSpineIndex, section->currentPage) ||
          record.pageWordLo == EpubAnnotations::kWildcard || record.pageWordHi == EpubAnnotations::kWildcard) {
        continue;
      }
      const size_t recordLo = record.pageWordLo;
      const size_t recordHi = record.pageWordHi;
      if (recordLo <= selectedHi && selectedLo <= recordHi) {
        selectionIsHighlighted = true;
        break;
      }
    }
  }
  actions.push_back(selectionIsHighlighted ? "Remove highlight" : "Highlight");
  actions.push_back(wordSelectionIsMultiple() ? "Add note" : "Page note");
  std::string pluginId;
  std::string pluginLabel;
  std::string pluginFunction;
  if (PluginManager::findReaderSelectionPlugin(pluginId, pluginLabel, pluginFunction)) {
    actions.push_back(pluginLabel);
  }
  if (!wordSelectionIsMultiple() && selectedWord_ >= 0 && selectedWord_ < static_cast<int>(touchWords_.size()) &&
      !touchWords_[static_cast<size_t>(selectedWord_)].footnoteTarget.empty()) {
    const std::string& target = touchWords_[static_cast<size_t>(selectedWord_)].footnoteTarget;
    actions.push_back(target.rfind("L:", 0) == 0 ? "View link" : "View footnote");
  }
  return actions;
}

void EpubActivity::renderWordSelection() {
  if (!wordSelectionOpen_ || selectedWord_ < 0 || selectedWord_ >= static_cast<int>(touchWords_.size())) {
    return;
  }

  if (!annUi_.restoreExternalFramebuffer(*this)) {
    renderer.syncWriteBufferFromActive();
  }
  renderer.setRenderMode(GfxRenderer::BW);

  const size_t actionWordIndex = static_cast<size_t>(std::max(wordSelectionAnchor_, wordSelectionFocus_));
  const PageWordHit& word =
      touchWords_[actionWordIndex < touchWords_.size() ? actionWordIndex : static_cast<size_t>(selectedWord_)];
  drawWordSelectionRange();
  drawWordSelectionHandles();

  if (wordActionsOpen_ && !wordSelectionHandleDragActive_) {
    drawWordSelectionActionBar(word);
  }

  renderer.displayBuffer(HalDisplay::FAST_REFRESH);
}

void EpubActivity::drawWordSelectionRange() {
  if (wordSelectionAnchor_ < 0 || wordSelectionFocus_ < 0 || touchWords_.empty()) {
    return;
  }
  const size_t lo = static_cast<size_t>(std::min(wordSelectionAnchor_, wordSelectionFocus_));
  const size_t hi = static_cast<size_t>(std::max(wordSelectionAnchor_, wordSelectionFocus_));
  if (lo >= touchWords_.size() || hi >= touchWords_.size()) {
    return;
  }

  size_t first = lo;
  while (first <= hi) {
    const int lineY = touchWords_[first].screenY;
    size_t last = first + 1;
    int minX = touchWords_[first].screenX;
    int maxR = touchWords_[first].screenX + touchWords_[first].screenW;
    int lineHeight = std::max(3, touchWords_[first].screenH);
    while (last <= hi && touchWords_[last].screenY == lineY) {
      minX = std::min(minX, touchWords_[last].screenX);
      maxR = std::max(maxR, touchWords_[last].screenX + touchWords_[last].screenW);
      lineHeight = std::max(lineHeight, std::max(3, touchWords_[last].screenH));
      ++last;
    }
    renderer.ui.fillSparseInkLatticeInRect(minX, std::max(0, lineY), std::max(1, maxR - minX), lineHeight, 2);
    first = last;
  }
}

void EpubActivity::drawWordSelectionHandles() {
  if (wordSelectionAnchor_ < 0 || wordSelectionFocus_ < 0 || touchWords_.empty()) {
    return;
  }
  const size_t lo = static_cast<size_t>(std::min(wordSelectionAnchor_, wordSelectionFocus_));
  const size_t hi = static_cast<size_t>(std::max(wordSelectionAnchor_, wordSelectionFocus_));
  if (lo >= touchWords_.size() || hi >= touchWords_.size()) {
    return;
  }

  const PageWordHit& first = touchWords_[lo];
  const PageWordHit& last = touchWords_[hi];
  const int lineTop = first.screenY;
  const int firstLineBottom = first.screenY + std::max(3, first.screenH);
  const int lastLineTop = last.screenY;
  const int startX = first.screenX;
  const int startCenterY = std::max(kWordSelectionHandleRadius, lineTop - kWordSelectionHandleRadius);
  const int endX = last.screenX + std::max(1, last.screenW);
  const int endCenterY = std::min(renderer.getScreenHeight() - kWordSelectionHandleRadius,
                                  last.screenY + std::max(3, last.screenH) + kWordSelectionHandleRadius);

  renderer.line.render(startX, startCenterY + kWordSelectionHandleRadius, startX, firstLineBottom, true);
  renderer.line.render(startX + 1, startCenterY + kWordSelectionHandleRadius, startX + 1, firstLineBottom, true);
  renderer.circle.render(startX, startCenterY, kWordSelectionHandleRadius, true);
  renderer.circle.render(startX, startCenterY, kWordSelectionHandleRadius - 2, false);
  renderer.line.render(endX, lastLineTop, endX, endCenterY - kWordSelectionHandleRadius, true);
  renderer.line.render(endX + 1, lastLineTop, endX + 1, endCenterY - kWordSelectionHandleRadius, true);
  renderer.circle.render(endX, endCenterY, kWordSelectionHandleRadius, true);
  renderer.circle.render(endX, endCenterY, kWordSelectionHandleRadius - 2, false);
}

int EpubActivity::wordSelectionHandleAt(const int x, const int y) const {
  if (wordSelectionAnchor_ < 0 || wordSelectionFocus_ < 0 || touchWords_.empty()) {
    return -1;
  }
  const size_t lo = static_cast<size_t>(std::min(wordSelectionAnchor_, wordSelectionFocus_));
  const size_t hi = static_cast<size_t>(std::max(wordSelectionAnchor_, wordSelectionFocus_));
  if (lo >= touchWords_.size() || hi >= touchWords_.size()) {
    return -1;
  }

  const PageWordHit& first = touchWords_[lo];
  const PageWordHit& last = touchWords_[hi];
  const int startX = first.screenX;
  const int startY = std::max(kWordSelectionHandleRadius, first.screenY - kWordSelectionHandleRadius);
  const int endX = last.screenX + std::max(1, last.screenW);
  const int endY = std::min(renderer.getScreenHeight() - kWordSelectionHandleRadius,
                            last.screenY + std::max(3, last.screenH) + kWordSelectionHandleRadius);
  const int hitRadius = kWordSelectionHandleRadius + 8;
  const int startDx = x - startX;
  const int startDy = y - startY;
  if (startDx * startDx + startDy * startDy <= hitRadius * hitRadius) {
    return 0;
  }
  const int endDx = x - endX;
  const int endDy = y - endY;
  if (endDx * endDx + endDy * endDy <= hitRadius * hitRadius) {
    return 1;
  }
  return -1;
}

bool EpubActivity::wordSelectionActionBarBounds(const PageWordHit& word, int& x, int& y, int& width, int& height,
                                                std::vector<int>* itemWidths) const {
  if (!wordSelectionOpen_ || !wordActionsOpen_) {
    return false;
  }

  const int font = systemFontId();
  const std::vector<std::string> actions = currentWordActions();
  if (actions.empty()) {
    return false;
  }

  const bool vertical = kWordSelectionActionBarVertical;
  width = 0;
  height = vertical ? Button::height * static_cast<int>(actions.size()) : Button::height;
  if (itemWidths) {
    itemWidths->clear();
  }
  for (const std::string& action : actions) {
    const char* translatedAction = LanguageManager::translateText(action.c_str());
    const int itemWidth = kWordSelectionActionBarVertical
                              ? renderer.text.getWidth(font, translatedAction ? translatedAction : "") +
                                    kWordSelectionActionBarPadding * 2
                              : Button::width(renderer, translatedAction ? translatedAction : "", font);
    width = vertical ? std::max(width, itemWidth) : width + itemWidth;
    if (itemWidths) {
      itemWidths->push_back(itemWidth);
    }
  }
  const int margin = 2;
  const int lineBottom = word.screenY + std::max(3, word.screenH);
  const int anchorX = word.screenX + std::max(1, word.screenW);
  x = anchorX - width / 2;
  y = lineBottom + kWordSelectionHandleRadius + kWordSelectionActionGap;
  x = std::max(margin, std::min(x, renderer.getScreenWidth() - margin - width));
  if (y + height > renderer.getScreenHeight() - margin) {
    y = std::max(margin, word.screenY - height - kWordSelectionHandleRadius - kWordSelectionActionGap);
  }
  return true;
}

void EpubActivity::drawWordSelectionActionBar(const PageWordHit& word) {
  int x = 0;
  int y = 0;
  int width = 0;
  int height = 0;
  std::vector<int> itemWidths;
  if (!wordSelectionActionBarBounds(word, x, y, width, height, &itemWidths)) {
    return;
  }

  const std::vector<std::string> actions = currentWordActions();
  const bool vertical = kWordSelectionActionBarVertical;
  renderer.rectangle.fill(x, y, width, height, false, vertical ? false : true, false);
  renderer.rectangle.render(x, y, width, height, true, vertical ? false : true, false);

  const int font = systemFontId();
  const int textHeight = renderer.text.getLineHeight(font);
  const int textY = y + (height - textHeight) / 2;
  if (vertical) {
    for (size_t i = 0; i < actions.size(); ++i) {
      const int rowY = y + static_cast<int>(i) * Button::height;
      const char* translatedAction = LanguageManager::translateText(actions[i].c_str());
      renderer.text.render(font, x + kWordSelectionActionBarPadding, rowY + (Button::height - textHeight) / 2,
                           translatedAction ? translatedAction : "", true, EpdFontFamily::REGULAR);
      if (i + 1 < actions.size()) {
        renderer.line.render(x + 8, rowY + Button::height, x + width - 8, rowY + Button::height, true,
                             LineRender::Style::Dotted);
      }
    }
    return;
  }

  int itemX = x;
  for (size_t i = 0; i < actions.size(); ++i) {
    const char* translatedAction = LanguageManager::translateText(actions[i].c_str());
    const int textWidth = renderer.text.getWidth(font, translatedAction ? translatedAction : "");
    renderer.text.render(font, itemX + (itemWidths[i] - textWidth) / 2, textY, translatedAction ? translatedAction : "",
                         true, EpdFontFamily::REGULAR);
    itemX += itemWidths[i];
    if (i + 1 < actions.size()) {
      renderer.line.render(itemX, y + 8, itemX, y + height - 8, true, LineRender::Style::Dotted);
    }
  }
}

bool EpubActivity::openWordSelection(const int x, const int y) {
  if (READER_SETTINGS.disableHighlight || !section || !epub) {
    return false;
  }

  annUi_.ensureDiskListLoaded(*this);
  const ViewportInfo info = calculateViewport();
  const int fontId = bookSettings.getReaderFontId();
  const int headerFontId = FontManager::getNextFont(fontId);
  auto page = section->loadPageFromSectionFile();
  if (!page) {
    return false;
  }

  touchWords_.clear();
  buildPageWordIndex(*page, renderer, fontId, headerFontId, info.totalMarginLeft, info.totalMarginTop, touchWords_);
  selectedWord_ = wordAt(x, y);
  INX_SERIAL.printf("[%lu] [WORD_SELECTION] open touch=(%d,%d) spine=%d page=%d word=%d\n", millis(), x, y,
                    currentSpineIndex, section ? section->currentPage : -1, selectedWord_);
  if (selectedWord_ < 0) {
    std::vector<PageWordHit>().swap(touchWords_);
    return false;
  }

  wordSelectionOpen_ = true;
  wordActionsOpen_ = true;
  wordSelectionAnchor_ = selectedWord_;
  wordSelectionFocus_ = selectedWord_;
  wordSelectionHandleDragActive_ = false;
  wordSelectionDraggingStart_ = false;
  wordSelectionDraggingOnWord_ = false;
  annUi_.captureExternalFramebuffer(*this);
  renderWordSelection();
  return true;
}

void EpubActivity::startVoiceNoteForSelection(const std::string& selectedText, const uint16_t wordLo,
                                              const uint16_t wordHi, const bool attachToHighlight,
                                              const bool typeOnly) {
#if !FREEINK_CAP_MIC
  if (selectedText.empty()) {
    return;
  }
  enterNewActivity(new KeyboardEntryActivity(
      renderer, mappedInput, "Add note", "", 10, 256, false,
      [this, selectedText, wordLo, wordHi, attachToHighlight](const std::string& note) {
        exitActivity();
        if (!note.empty()) {
          if (attachToHighlight) {
            if (!annUi_.saveExternalHighlight(*this, selectedText, wordLo, wordHi, note)) {
              readerPopup("Could not save note");
            }
          } else if (annUi_.isActive()) {
            annUi_.setPendingNoteText(note);
          }
        }
        if (attachToHighlight) {
          restoreWordSelectionAfterNote();
        } else {
          updateRequired = true;
        }
      },
      [this, attachToHighlight]() {
        exitActivity();
        if (attachToHighlight) {
          restoreWordSelectionAfterNote();
        } else {
          updateRequired = true;
        }
      }));
  return;
#else
  if (typeOnly) {
    enterNewActivity(new KeyboardEntryActivity(
        renderer, mappedInput, "Add note", "", 10, 256, false,
        [this, selectedText, wordLo, wordHi, attachToHighlight](const std::string& note) {
          exitActivity();
          if (!note.empty()) {
            if (attachToHighlight) {
              if (!annUi_.saveExternalHighlight(*this, selectedText, wordLo, wordHi, note)) {
                readerPopup("Could not save note");
              }
            } else if (annUi_.isActive()) {
              annUi_.setPendingNoteText(note);
            }
          }
          if (attachToHighlight) {
            restoreWordSelectionAfterNote();
          } else {
            updateRequired = true;
          }
        },
        [this, attachToHighlight]() {
          exitActivity();
          if (attachToHighlight) {
            restoreWordSelectionAfterNote();
          } else {
            updateRequired = true;
          }
        }));
    return;
  }
  if (!epub || !section || selectedText.empty()) {
    return;
  }
  const std::string voiceDirectory = epub->getCachePath() + "/voice";
  enterNewActivity(new VoiceNoteActivity(
      renderer, mappedInput, voiceDirectory,
      [this, selectedText, wordLo, wordHi, attachToHighlight](const std::string& audioPath, const bool success) {
        INX_SERIAL.printf("[%lu] [VOICE-NOTE] captured path=%s success=%d\n", millis(), audioPath.c_str(),
                          success ? 1 : 0);
        exitActivity();
        if (success && attachToHighlight) {
          if (!annUi_.saveExternalHighlight(*this, selectedText, wordLo, wordHi, {}, audioPath)) {
            readerPopup("Could not save note");
          }
        } else if (success && annUi_.isActive()) {
          annUi_.setPendingNoteAudioPath(audioPath);
        } else if (!success) {
          readerPopup("Could not record note");
        }
        if (attachToHighlight) {
          restoreWordSelectionAfterNote();
        } else {
          updateRequired = true;
        }
      },
      [this, attachToHighlight]() {
        exitActivity();
        if (attachToHighlight) {
          restoreWordSelectionAfterNote();
        } else {
          updateRequired = true;
        }
      }));
#endif
}

void EpubActivity::restoreWordSelectionAfterNote() {
  if (!wordSelectionOpen_ || selectedWord_ < 0 || selectedWord_ >= static_cast<int>(touchWords_.size())) {
    updateRequired = true;
    return;
  }

  wordActionsOpen_ = true;
  INX_SERIAL.printf("[%lu] [WORD_SELECTION] restored after note anchor=%d focus=%d\n", millis(), wordSelectionAnchor_,
                    wordSelectionFocus_);
  renderWordSelection();
}

bool EpubActivity::handleWordTouch() {
  if (!mappedInput.hasTouch()) {
    return false;
  }

  float tapNx = 0.0f;
  float tapNy = 0.0f;
  if (!mappedInput.wasTouchTapInScreen(renderer, tapNx, tapNy)) {
    return false;
  }

  const int x = static_cast<int>(tapNx * renderer.getScreenWidth());
  const int y = static_cast<int>(tapNy * renderer.getScreenHeight());
  if (mappedInput.lastTouchHeldMs() < wordSelectionHoldMs) {
    mappedInput.restoreTouchTapInScreen(renderer, tapNx, tapNy);
    return false;
  }

  INX_SERIAL.printf("[%lu] [WORD_SELECTION] long touch=(%d,%d) held=%lu\n", millis(), x, y,
                    mappedInput.lastTouchHeldMs());
  if (!openWordSelection(x, y)) {
    return false;
  }
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
  readerHaptic(READER_SETTINGS.hapticLookupMode != 0);
#endif

  return true;
}

bool EpubActivity::handleTopRightTap() {
  if (!mappedInput.hasTouch()) {
    return false;
  }

  float tapX = 0.0f;
  float tapY = 0.0f;
  if (!mappedInput.wasTouchTapInScreen(renderer, tapX, tapY)) {
    return false;
  }

  if (mappedInput.lastTouchHeldMs() >= wordSelectionHoldMs ||
      tapX * renderer.getScreenWidth() < renderer.getScreenWidth() - 80 || tapY * renderer.getScreenHeight() >= 80) {
    mappedInput.restoreTouchTapInScreen(renderer, tapX, tapY);
    return false;
  }

  addBookmark();
  return true;
}

bool EpubActivity::handleImageTouch() {
  if (!section || !mappedInput.hasTouch()) {
    return false;
  }

  float tapNx = 0.0f;
  float tapNy = 0.0f;
  if (!mappedInput.wasTouchTapInScreen(renderer, tapNx, tapNy)) {
    return false;
  }

  if (mappedInput.lastTouchHeldMs() < wordSelectionHoldMs) {
    mappedInput.restoreTouchTapInScreen(renderer, tapNx, tapNy);
    return false;
  }

  const int x = static_cast<int>(tapNx * renderer.getScreenWidth());
  const int y = static_cast<int>(tapNy * renderer.getScreenHeight());
  const ViewportInfo info = calculateViewport();
  auto page = section->loadPageFromSectionFile();
  std::string imagePath;
  int imageX = -1;
  int imageY = -1;
  int imageWidth = 0;
  int imageHeight = 0;
  if (!page || !page->imageAt(renderer, x, y, info.totalMarginLeft, info.totalMarginTop, imagePath, &imageX, &imageY,
                              &imageWidth, &imageHeight)) {
    mappedInput.restoreTouchTapInScreen(renderer, tapNx, tapNy);
    return false;
  }

  INX_SERIAL.printf("[%lu] [IMAGE_VIEWER] open touch=(%d,%d) path=%s\n", millis(), x, y, imagePath.c_str());
  pauseReadingStats();
  imageViewerUi_.open(*this, imagePath, imageX, imageY, imageWidth, imageHeight);
  return true;
}

bool EpubActivity::handleWordSelection() {
  if (!wordSelectionOpen_) {
    return false;
  }

  if (mappedInput.wasReleased(MappedInputManager::Button::Back)) {
    closeWordSelection();
    renderScreen(true);
    return true;
  }

  if (wordSelectionHandleDragActive_) {
    float nx = 0.0f;
    float ny = 0.0f;
    if (mappedInput.isTouchHeldInScreen(renderer, nx, ny)) {
      const int x = static_cast<int>(nx * renderer.getScreenWidth());
      const int y = static_cast<int>(ny * renderer.getScreenHeight());
      const int word = wordAt(x, y);
      wordSelectionDraggingOnWord_ = word >= 0;
      if (word >= 0) {
        if (wordSelectionDraggingStart_) {
          wordSelectionAnchor_ = word;
        } else {
          wordSelectionFocus_ = word;
        }
        selectedWord_ = wordSelectionDraggingStart_ ? wordSelectionAnchor_ : wordSelectionFocus_;
        renderWordSelection();
      }
      return true;
    }

    wordSelectionHandleDragActive_ = false;
    wordActionsOpen_ = wordSelectionDraggingOnWord_;
    renderWordSelection();
    return true;
  }

  float pressNx = 0.0f;
  float pressNy = 0.0f;
  if (mappedInput.wasTouchPressedInScreen(renderer, pressNx, pressNy)) {
    const int pressX = static_cast<int>(pressNx * renderer.getScreenWidth());
    const int pressY = static_cast<int>(pressNy * renderer.getScreenHeight());
    const int handle = wordSelectionHandleAt(pressX, pressY);
    if (handle >= 0) {
      wordSelectionHandleDragActive_ = true;
      wordSelectionDraggingStart_ = handle == 0;
      wordSelectionDraggingOnWord_ = true;
      return true;
    }
  }

  if (mappedInput.wasTouchSwipeUp() || mappedInput.wasTouchSwipeDown() || mappedInput.wasTouchSwipeLeft() ||
      mappedInput.wasTouchSwipeRight()) {
    closeWordSelection();
    renderScreen(true);
    return true;
  }

  float tapNx = 0.0f;
  float tapNy = 0.0f;
  if (!mappedInput.wasTouchTapInScreen(renderer, tapNx, tapNy)) {
    return true;
  }

  const int x = static_cast<int>(tapNx * renderer.getScreenWidth());
  const int y = static_cast<int>(tapNy * renderer.getScreenHeight());
  INX_SERIAL.printf("[%lu] [WORD_SELECTION] touch=(%d,%d) actions=%d spine=%d page=%d\n", millis(), x, y,
                    wordActionsOpen_ ? 1 : 0, currentSpineIndex, section ? section->currentPage : -1);

  auto focusWordFromTap = [this](const int tappedWord) {
    const int currentLo = std::min(wordSelectionAnchor_, wordSelectionFocus_);
    const int currentHi = std::max(wordSelectionAnchor_, wordSelectionFocus_);
    if (tappedWord < currentLo) {
      wordSelectionAnchor_ = tappedWord;
      wordSelectionFocus_ = currentHi;
    } else if (tappedWord > currentHi) {
      wordSelectionAnchor_ = currentLo;
      wordSelectionFocus_ = tappedWord;
    } else {
      wordSelectionFocus_ = tappedWord;
    }
    selectedWord_ = tappedWord;

    wordActionsOpen_ = true;
  };

  if (!wordActionsOpen_) {
    const int word = wordAt(x, y);
    if (word < 0) {
      closeWordSelection();
      renderScreen(true);
      return true;
    }
    focusWordFromTap(word);
    renderWordSelection();
    return true;
  }

  const size_t actionWordIndex = static_cast<size_t>(std::max(wordSelectionAnchor_, wordSelectionFocus_));
  const PageWordHit& selected =
      touchWords_[actionWordIndex < touchWords_.size() ? actionWordIndex : static_cast<size_t>(selectedWord_)];
  int barX = 0;
  int barY = 0;
  int barWidth = 0;
  int barHeight = 0;
  std::vector<int> itemWidths;
  const std::vector<std::string> actions = currentWordActions();
  if (!wordSelectionActionBarBounds(selected, barX, barY, barWidth, barHeight, &itemWidths) || x < barX ||
      x >= barX + barWidth || y < barY || y >= barY + barHeight) {
    const int tappedWord = wordAt(x, y);
    if (tappedWord >= 0) {
      focusWordFromTap(tappedWord);
      INX_SERIAL.printf("[%lu] [WORD_SELECTION] focus word=%d anchor=%d multiple=%d\n", millis(), tappedWord,
                        wordSelectionAnchor_, wordSelectionIsMultiple() ? 1 : 0);
      renderWordSelection();
      return true;
    }
    closeWordSelection();
    renderScreen(true);
    return true;
  }

  int action = -1;
  if (kWordSelectionActionBarVertical) {
    const int row = (y - barY) / Button::height;
    if (row >= 0 && row < static_cast<int>(actions.size())) {
      action = row;
    }
  } else {
    int actionX = barX;
    for (size_t i = 0; i < itemWidths.size(); ++i) {
      if (x >= actionX && x < actionX + itemWidths[i]) {
        action = static_cast<int>(i);
        break;
      }
      actionX += itemWidths[i];
    }
  }
  if (action < 0 || action >= static_cast<int>(actions.size())) {
    return true;
  }
  INX_SERIAL.printf("[%lu] [WORD_SELECTION] action=%d spine=%d page=%d\n", millis(), action, currentSpineIndex,
                    section ? section->currentPage : -1);
  const int wordLo = std::min(wordSelectionAnchor_, wordSelectionFocus_);
  const int wordHi = std::max(wordSelectionAnchor_, wordSelectionFocus_);
  std::string selectedText;
  for (int i = wordLo; i <= wordHi && i >= 0 && i < static_cast<int>(touchWords_.size()); ++i) {
    if (!selectedText.empty()) {
      selectedText += ' ';
    }
    selectedText += touchWords_[static_cast<size_t>(i)].text;
  }
  const PageWordHit word = touchWords_[static_cast<size_t>(selectedWord_)];
  const std::string actionLabel = actions[static_cast<size_t>(action)];
  const bool keepSelectionForNote = actionLabel == "Add note";
  const bool isViewLink = actionLabel == "View link" && !word.footnoteTarget.empty();
  bool highlightChanged = false;
  bool pluginActionSucceeded = false;
  std::string pluginId;
  std::string pluginLabel;
  std::string pluginFunction;
  const bool hasPluginAction = PluginManager::findReaderSelectionPlugin(pluginId, pluginLabel, pluginFunction);
  if (actionLabel == "Highlight") {
    highlightChanged =
        annUi_.saveExternalHighlight(*this, selectedText, static_cast<size_t>(wordLo), static_cast<size_t>(wordHi));
  } else if (actionLabel == "Remove highlight") {
    highlightChanged = annUi_.removeExternalHighlight(*this, static_cast<size_t>(wordLo), static_cast<size_t>(wordHi));
  } else if (epub && section && hasPluginAction && actionLabel == pluginLabel) {
    std::string luaError;
    pluginActionSucceeded = PluginManager::invoke(
        pluginId.c_str(), pluginFunction.c_str(),
        [&](lua_State* state) {
          lua_newtable(state);
          const std::string book = epub->getTitle();
          const std::string chapter = getCurrentChapterTitle();
          lua_pushlstring(state, selectedText.c_str(), selectedText.size());
          lua_setfield(state, -2, "selected_text");
          lua_pushlstring(state, selectedText.c_str(), selectedText.size());
          lua_setfield(state, -2, "selection_context");
          lua_pushlstring(state, book.c_str(), book.size());
          lua_setfield(state, -2, "book_title");
          lua_pushlstring(state, chapter.c_str(), chapter.size());
          lua_setfield(state, -2, "chapter_title");
          lua_pushinteger(state, static_cast<lua_Integer>(section->currentPage));
          lua_setfield(state, -2, "page_number");
          lua_pushinteger(state, static_cast<lua_Integer>(currentSpineIndex));
          lua_setfield(state, -2, "spine_index");
          lua_pushinteger(state, static_cast<lua_Integer>(millis() / 1000));
          lua_setfield(state, -2, "timestamp");
        },
        luaError);
    if (!pluginActionSucceeded) INX_SERIAL.printf("[LUA] reader plugin action failed: %s\n", luaError.c_str());
  }
  if (!keepSelectionForNote) {
    closeWordSelection();
    if (!isViewLink) renderScreen(true);
  }
  pauseReadingStats();

  if (actionLabel == "Look up") {
    if (!dictUi_.lookupAt(*this, word.screenX + word.screenW / 2, word.screenY + word.screenH / 2)) {
      renderScreen(true);
    }
  } else if (actionLabel == "Highlight" || actionLabel == "Remove highlight") {
    if (!highlightChanged) {
      readerPopup(actionLabel == "Remove highlight" ? "Could not remove highlight" : "Could not save highlight");
    }
  } else if (actionLabel == "Page note") {
    startVoiceNoteForPage();
  } else if (actionLabel == "Add note") {
    startVoiceNoteForSelection(selectedText, static_cast<uint16_t>(wordLo), static_cast<uint16_t>(wordHi), true);
  } else if (hasPluginAction && actionLabel == pluginLabel) {
    readerPopup(pluginActionSucceeded ? "Plugin action completed" : "Plugin action failed", 1400);
  } else if (actionLabel == "View footnote" && !word.footnoteTarget.empty()) {
    footnoteBody_.show(*this, word.footnoteTarget, word.text);
  } else if (actionLabel == "View link" && !word.footnoteTarget.empty()) {
    if (!openInternalLink(word.footnoteTarget)) {
      readerPopup("Linked page not found");
    }
  }
  return true;
}

/**
 * @brief Called when exiting the activity
 */
void EpubActivity::onExit() {
  searchNavigationActive_ = false;
  searchQuery_.clear();
  searchResults_.clear();
  ScreenComponents::resetReaderSearchButtons();
  internalLinkBackActive_ = false;
  internalLinkBackSpineIndex_ = -1;
  internalLinkBackPageNumber_ = -1;
  internalLinkBackPagesRemaining_ = 0;
  internalLinkBackLastSpineIndex_ = -1;
  internalLinkBackLastPageNumber_ = -1;
  ScreenComponents::resetPageHeaderBackButton();
  invalidatePreparedPage();
  // Sleep draws its own final image. A separate white cleanup here adds an
  // entire GC16 power cycle before that wallpaper on Metalio.
  const bool clearImagePageOnExit = lastPageHadImages && lastPageHadHighQualityImage &&
                                    !(FREEINK_DEVICE_METALIO_EINK4_PLUS && exitingForSleep_);

  stopNextChapterPrefetch(true);
  stopInitialSectionBuild(true);
  stopDeferredCoverGeneration();

  closeWordSelection();
  resetPageNoteState();

  if (navigation_) {
    navigation_->reset();
  }

  if (settingsDrawer) {
    delete settingsDrawer;
    settingsDrawer = nullptr;
  }

  if (readingStats_.hasActivePageTimer()) {
    endPageTimer();
  }

  if (epub && !epub->finalizePendingMetadataCache()) {
    INX_SERIAL.printf("[%lu] [BMC] clean-exit metadata commit failed; active cache was kept in memory\n", millis());
  }

  std::string bookStatePath;
  std::string bookStateTitle;
  std::string bookStateAuthor;
  {
    SdIoMutex::Lock exitIoLock;
    if (epub) {
      bookStatePath = epub->getPath();
      bookStateTitle = epub->getTitle();
      bookStateAuthor = epub->getAuthor();
      float bookProgressValue = 0.0f;
      if (section) {
        float spineProgress = static_cast<float>(section->currentPage) / static_cast<float>(section->pageCount);
        bookProgressValue = epub->calculateProgress(currentSpineIndex, spineProgress);
        saveProgress(currentSpineIndex, section->currentPage, section->pageCount, false);
        INX_SERIAL.printf("[%lu] [OPEN-TIME] exit progress saved spine=%d page=%d/%d\n", millis(), currentSpineIndex,
                          section->currentPage + 1, section->pageCount);
      }

      epub->closeFilesForExit();
      saveBookStats();
      saveReaderTouchSetting();
      if (section) {
        RECENT_BOOKS.addBook(epub->getPath(), epub->getCachePath(), epub->getTitle(), epub->getAuthor(),
                             bookProgressValue, true, false);
      }
    }
    renderer.setOrientation(GfxRenderer::Orientation::Portrait);
    renderer.setDarkMode(SETTINGS.darkMode != 0);
    mappedInput.setInvertDirectionalAxes180(false);

    if (epub) {
      APP_STATE.lastRead = epub->getPath();
    }
    APP_STATE.saveToFile();
  }

  if (!bookStatePath.empty()) {
    BOOK_STATE.addOrUpdateBook(bookStatePath, bookStateTitle, bookStateAuthor);
    INX_SERIAL.printf("[%lu] [OPEN-TIME] book-state registration committed on clean exit\n", millis());
  }

  SdIoMutex::Lock exitSyncLock;
  if (!SdIoMutex::syncFilesystem()) {
    INX_SERIAL.printf("[%lu] [OPEN-TIME] exit filesystem sync failed\n", millis());
  } else {
    INX_SERIAL.printf("[%lu] [OPEN-TIME] exit filesystem synced\n", millis());
  }

  if (nextChapterPrefetchMutex_) {
    vSemaphoreDelete(nextChapterPrefetchMutex_);
    nextChapterPrefetchMutex_ = nullptr;
  }
  if (readerLayoutMutex_) {
    vSemaphoreDelete(readerLayoutMutex_);
    readerLayoutMutex_ = nullptr;
  }
  section.reset();
  bookProgress.reset();
  statusBar.reset();
  epub.reset();

  renderer.resetTransientReaderState();

  if (clearImagePageOnExit) {
    renderer.clearScreen(0xFF);
    renderer.displayBuffer(FREEINK_DEVICE_X4PRO || FREEINK_DEVICE_MURPHY_M4 || FREEINK_DEVICE_PICCO
                               ? HalDisplay::FULL_REFRESH
                               : HalDisplay::HALF_REFRESH);
  }

  LanguageManager::setBookLanguage("");

  ActivityWithSubactivity::onExit();
}

/**
 * @brief Main loop function called repeatedly while activity is active
 */
void EpubActivity::loop() {
  maybeCommitReadingSessionCount();

  if (subActivity) {
    subActivity->loop();
    consumePageNoteVoiceCompletion();
    return;
  }

  if (internalLinkBackActive_ && mappedInput.wasReleased(MappedInputManager::Button::Back)) {
    restoreInternalLink();
    return;
  }

  if (handleSearchNavigationTap()) return;

  if (handleInternalLinkBackTap()) {
    return;
  }

  serviceInitialSectionBuild();
  if (bookFinished_) {
    if (mappedInput.wasTouchSwipeUpForRenderer(renderer) || mappedInput.wasReleased(MappedInputManager::Button::Back)) {
      onGoBack();
    }
    return;
  }

  if (readerPopupExpiresAt_ != 0 && static_cast<int32_t>(millis() - readerPopupExpiresAt_) >= 0) {
    readerPopupExpiresAt_ = 0;
    updateRequired = false;
    renderScreen(true);
    return;
  }

  if (handlePageNoteOverlay()) {
    return;
  }

  if (settingsDrawerVisible && settingsDrawer) {
    settingsDrawer->handleInput(mappedInput);
    if (settingsDrawer->isDismissed()) {
      saveBookSettings();
      settingsDrawerVisible = false;
      vTaskDelay(pdMS_TO_TICKS(100));
      isToggleClosed = true;
      suppressBackUntilReleased_ = true;
      updateRequired = true;
      lastAutoPageTurnTime = millis();
    } else if (updateRequired) {
      updateRequired = false;
      renderScreen(true);
    }
    return;
  }

  if (wordSelectionOpen_) {
    handleWordSelection();
    return;
  }

  if (imageViewerUi_.isActive()) {
    imageViewerUi_.handleInput(*this);
    if (updateRequired && !imageViewerUi_.isActive()) {
      updateRequired = false;
      renderScreen(true);
    }
    return;
  }

  if (annUi_.isActive()) {
    annUi_.handleInput(*this);
    if (updateRequired && annUi_.isActive()) {
      updateRequired = false;
      annUi_.repaint(*this);
    } else if (updateRequired) {
      INX_SERIAL.printf("[%lu] [ANNOTATION] redraw after exit spine=%d page=%d\n", millis(), currentSpineIndex,
                        section ? section->currentPage : -1);
      updateRequired = false;
      renderScreen(true);
    }
    return;
  }

  if (dictUi_.isActive()) {
    dictUi_.handleInput(*this);
    if (updateRequired && dictUi_.isActive()) {
      updateRequired = false;
      dictUi_.repaint(*this);
    } else if (updateRequired) {
      updateRequired = false;
      renderScreen(true);
    }
    return;
  }

  if (footnoteBody_.isActive()) {
    footnoteBody_.handleInput(*this);
    if (updateRequired && footnoteBody_.isActive()) {
      updateRequired = false;
      footnoteBody_.repaint(*this);
    } else if (updateRequired) {
      updateRequired = false;
      renderScreen(true);
    }
    return;
  }

  if (orientationPicker_.isActive()) {
    orientationPicker_.handleInput(*this);
    return;
  }

  if (presetPicker_.isActive()) {
    presetPicker_.handleInput(*this);
    return;
  }

  if (quickActionsUi_.isActive()) {
    quickActionsUi_.handleInput(*this);
    return;
  }

  if (goToPercentUi_.isActive()) {
    goToPercentUi_.handleInput(*this);
    return;
  }

  if (navigation_ && navigation_->handleInput(mappedInput)) {
    return;
  }

  if (isToggleClosed) {
    isToggleClosed = false;
    const bool inheritedSettingsChanged = syncSettingsFromGlobalIfNeeded();
    const bool drawerDisplayChanged =
        hasSettingsDrawerSnapshot_ && settingsDrawerSnapshot_.darkMode != bookSettings.darkMode;
    const bool layoutNeedsRebuild = inheritedSettingsChanged || drawerDisplayChanged ||
                                    statusBarLayout_.changedSinceApplied(bookSettings) ||
                                    (settingsDrawer && settingsDrawer->shouldUpdate()) ||
                                    (bookSettings.orientation != bookLayoutAppliedOrientation_);
    if (layoutNeedsRebuild) {
      if (settingsDrawer) {
        settingsDrawer->hide();
        settingsDrawer->discardStoredFrame();
      }
      settingsDrawerVisible = false;
      renderScreen(true);
      applyBookSettings();
      if (settingsDrawer) {
        settingsDrawer->clearUpdateFlag();
      }
    } else {
      setupOrientation();
      bookLayoutAppliedOrientation_ = bookSettings.orientation;
      if (settingsDrawer && settingsDrawer->restoreStoredFrame()) {
        updateRequired = false;
      }
    }
    startPageTimer();
    return;
  }

  if (suppressBackUntilReleased_) {
    if (mappedInput.isPressed(MappedInputManager::Button::Back)) {
      return;
    }
    suppressBackUntilReleased_ = false;
  }

  if (section && epub && !settingsDrawerVisible) {
    annUi_.tryChordEnter(*this);
    dictUi_.tryChordEnter(*this);
  }

  if (READER_SETTINGS.disableHighlight) {
    bool highlightUiClosed = false;
    if (annUi_.isActive()) {
      annUi_.exit(*this);
      highlightUiClosed = true;
    }
    if (wordSelectionOpen_) {
      closeWordSelection();
      highlightUiClosed = true;
    }
    if (highlightUiClosed) {
      renderScreen(true);
      return;
    }
  }

  if (annUi_.isActive() || dictUi_.isActive()) {
    return;
  }

  const bool readerTouchEnabled = readerTouchEnabled_;

  if (readerTouchEnabled && btnBindings_.handleTouchSwipe(*this)) {
    return;
  }

  float settingsSwipeStartNx = 0.0f;
  float settingsSwipeStartNy = 0.0f;
  if (mappedInput.wasTouchSwipeDownInScreen(renderer, settingsSwipeStartNx, settingsSwipeStartNy) &&
      settingsSwipeStartNy <= kSettingsSwipeStartMaxNy) {
    pauseReadingStats();
    toggleSettingsDrawer();
    lastAutoPageTurnTime = millis();
    return;
  }

#if INX_HAS_FRONTLIGHT || FREEINK_DEVICE_X4PRO || FREEINK_DEVICE_MURPHY_M4 || FREEINK_DEVICE_PICCO

  if (readerTouchEnabled && !READER_SETTINGS.disableLightControl &&
      frontlight_ui::handleEdgeSwipe(mappedInput, renderer)) {
    return;
  }
#endif

  if (mappedInput.wasTouchSwipeUpForRenderer(renderer)) {
    pauseReadingStats();
    onGoBack();
    return;
  }

  if (readerTouchEnabled) {
    if (annUi_.handlePreEntryTouchGesture(*this)) {
      return;
    }

    if (mappedInput.wasTouchSwipeLeftForRenderer(renderer)) {
      endPageTimer();
      pageTurn(true);
      lastAutoPageTurnTime = millis();
      return;
    }
    if (mappedInput.wasTouchSwipeRightForRenderer(renderer)) {
      endPageTimer();
      pageTurn(false);
      lastAutoPageTurnTime = millis();
      return;
    }

    if (handlePageNoteTouch()) {
      return;
    }

    if (handleTopRightTap()) {
      return;
    }

    if (handleImageTouch()) {
      return;
    }

    if (handleWordTouch()) {
      return;
    }
  }

  if (btnBindings_.handleInput(*this)) {
    return;
  }

  if (mappedInput.consumeInjectedPressed(MappedInputManager::Button::PageBack)) {
    endPageTimer();
    pageTurn(false);
    lastAutoPageTurnTime = millis();
    return;
  }
  if (mappedInput.consumeInjectedPressed(MappedInputManager::Button::PageForward)) {
    endPageTimer();
    pageTurn(true);
    lastAutoPageTurnTime = millis();
    return;
  }

  if (mappedInput.wasReleased(MappedInputManager::Button::Power)) {
    btnBindings_.dispatch(*this, READER_SETTINGS.btnPowerShortAction);
    return;
  }

  const MappedInputManager::MotionGesture motionGesture = mappedInput.readMotionGesture(
      static_cast<uint8_t>(renderer.getOrientation()), SETTINGS.shakePageTurn, SETTINGS.shakePageTurnSensitivity);
  if (motionGesture != MappedInputManager::MotionGesture::None) {
    endPageTimer();
    pageTurn(motionGesture == MappedInputManager::MotionGesture::Next);
    lastAutoPageTurnTime = millis();
    return;
  }

  if (bookSettings.pageAutoTurnSeconds > 0 && (!navigation_ || !navigation_->isTocOpen()) && !settingsDrawerVisible) {
    if (lastAutoPageTurnTime == 0) {
      lastAutoPageTurnTime = millis();
    }

    unsigned long elapsed = millis() - lastAutoPageTurnTime;
    if (elapsed >= (bookSettings.pageAutoTurnSeconds * 1000UL)) {
      lastAutoPageTurnTime = millis();
      endPageTimer();
      (void)pageTurn(true);
      return;
    }
  }

  if (mappedInput.wasReleased(MappedInputManager::Button::Confirm) && mappedInput.getHeldTime() >= bookmarkHoldMs) {
    pauseReadingStats();
    addBookmark();
    startPageTimer();
    return;
  }

  if (mappedInput.wasReleased(MappedInputManager::Button::Back)) {
    if (restoreInternalLink()) {
      return;
    }
    pauseReadingStats();
    onGoBack();
    return;
  }

  if (updateRequired) {
    updateRequired = false;
    renderScreen();
    return;
  }

  servicePostOpenState();
  serviceDeferredGlyphPrewarm();

  serviceNextChapterPrefetch();
  serviceDeferredCoverGeneration();
  runDeferredSlowImages();
  runIdlePreparedPage();
  runIdleSecondNextPage();
}

/**
 * @brief Opens the Table of Contents sidebar.
 */
void EpubActivity::openTableOfContents() {
  if (navigation_) navigation_->openTableOfContents();
}

/**
 * @brief Toggles the settings drawer visibility
 */
void EpubActivity::toggleSettingsDrawer() {
  if (!settingsDrawer) {
    settingsDrawer = new SettingsDrawer(renderer, bookSettings, [this]() {
      const bool darkMode = bookSettings.darkMode != 0;
      if (renderer.isDarkMode() != darkMode) {
        renderer.setDarkMode(darkMode);
        updateRequired = true;
      }
      onBookSettingsLiveLayoutSync();
    });
    settingsDrawer->setTouchEnabled(readerTouchEnabled_);
    settingsDrawer->setTouchEnabledChanged([this](bool enabled) {
      readerTouchEnabled_ = enabled;
      saveReaderTouchSetting();
    });
  }

  settingsDrawerVisible = !settingsDrawerVisible;

  if (settingsDrawerVisible) {
    invalidatePreparedPage();
    pauseReadingStats();
    syncSettingsFromGlobalIfNeeded();
    settingsDrawerSnapshot_ = bookSettings;
    hasSettingsDrawerSnapshot_ = true;

    settingsDrawer->show();
    return;
  }
}

void EpubActivity::invalidatePreparedPage() {
  preparedPage_ = PreparedPage{};
  preparedPageSpineIndex_ = -1;
  preparedPageIndex_ = -1;
  preparePageAfterMs_ = 0;
  preloadedPageSpineIndex_ = -1;
  preloadedPageIndex_ = -1;
}

void EpubActivity::cancelDeferredSlowImages() {
  deferredSlowImagesPending_ = false;
  deferredSlowImagesSpine_ = -1;
  deferredSlowImagesPage_ = -1;
  deferredSlowImagesAfterMs_ = 0;
}

void EpubActivity::scheduleDeferredSlowImages() {
  if (!section || !epub) return;
  deferredSlowImagesPending_ = true;
  deferredSlowImagesSpine_ = currentSpineIndex;
  deferredSlowImagesPage_ = section->currentPage;
  deferredSlowImagesAfterMs_ = millis() + kDeferredSlowImageDelayMs;
  INX_SERIAL.printf("[%lu] [PAGEIMG][DEFER] placeholder shown spine=%d page=%d; image render deferred\n", millis(),
                    deferredSlowImagesSpine_, deferredSlowImagesPage_);
}

void EpubActivity::runDeferredSlowImages() {
  if (!deferredSlowImagesPending_ || millis() < deferredSlowImagesAfterMs_) return;
  if (!section || !epub || currentSpineIndex != deferredSlowImagesSpine_ ||
      section->currentPage != deferredSlowImagesPage_ || settingsDrawerVisible || subActivity ||
      (navigation_ && navigation_->isTocOpen()) || wordSelectionOpen_ || pageNotePopupOpen_ || annUi_.isActive() ||
      dictUi_.isActive() || imageViewerUi_.isActive()) {
    cancelDeferredSlowImages();
    return;
  }

  cancelDeferredSlowImages();
  renderSlowImagesImmediately_ = true;
  INX_SERIAL.printf("[%lu] [PAGEIMG][DEFER] rendering deferred images spine=%d page=%d\n", millis(), currentSpineIndex,
                    section->currentPage);
  renderScreen(true);
  renderSlowImagesImmediately_ = false;
}

uint32_t EpubActivity::preparedPageRenderSignature() {
  const ViewportInfo info = calculateViewport();
  uint32_t hash = 2166136261u;
  hash = addPreparedPageSignature(hash, static_cast<uint32_t>(renderer.getOrientation()));
  hash = addPreparedPageSignature(hash, static_cast<uint32_t>(info.totalMarginTop));
  hash = addPreparedPageSignature(hash, static_cast<uint32_t>(info.totalMarginRight));
  hash = addPreparedPageSignature(hash, static_cast<uint32_t>(info.totalMarginBottom));
  hash = addPreparedPageSignature(hash, static_cast<uint32_t>(info.totalMarginLeft));
  hash = addPreparedPageSignature(hash, static_cast<uint32_t>(info.width));
  hash = addPreparedPageSignature(hash, static_cast<uint32_t>(info.height));
  hash = addPreparedPageSignature(hash, static_cast<uint32_t>(info.fontId));
  hash = addPreparedPageSignature(hash, static_cast<uint32_t>(FontManager::getNextFont(info.fontId)));
  hash = addPreparedPageSignature(hash, floatBits(info.lineCompression));
  hash = addPreparedPageSignature(hash, floatBits(info.wordSpacing));
  hash = addPreparedPageSignature(hash, StatusBar::layoutSignature(bookSettings));
  hash = addPreparedPageSignature(hash, static_cast<uint32_t>(bookSettings.readingGuideLinesEnabled));
  hash = addPreparedPageSignature(hash, static_cast<uint32_t>(bookSettings.darkMode));
  hash = addPreparedPageSignature(hash, static_cast<uint32_t>(bookSettings.readerImageGrayscale));
  hash = addPreparedPageSignature(hash, static_cast<uint32_t>(READER_SETTINGS.textAntiAliasing));
  hash = addPreparedPageSignature(hash, static_cast<uint32_t>(refreshFrequencyPages()));
  return hash;
}

bool EpubActivity::canPrepareForwardPage() const {
  if (!epub || !section || section->pageCount <= 0 || section->currentPage < 0 ||
      section->currentPage + 1 >= section->pageCount) {
    return false;
  }

  const int targetPage = section->currentPage + 1;
  if (std::any_of(annUi_.annotations().records().begin(), annUi_.annotations().records().end(),
                  [this, targetPage](const EpubAnnotationRecord& record) {
                    return EpubAnnotations::recordTouchesPage(record, currentSpineIndex, targetPage);
                  })) {
    return false;
  }

  return (!navigation_ || !navigation_->isTocOpen()) && !settingsDrawerVisible && !wordSelectionOpen_ &&
         !pageNotePopupOpen_ && !annUi_.isActive() && !dictUi_.isActive() && !imageViewerUi_.isActive() &&
         !orientationPicker_.isActive() && !presetPicker_.isActive() && !quickActionsUi_.isActive() && !subActivity;
}

void EpubActivity::scheduleIdlePreparedPage() {
  invalidatePreparedPage();
  if (!canPrepareForwardPage()) {
    return;
  }

  preparedPageSpineIndex_ = currentSpineIndex;
  preparedPageIndex_ = section->currentPage + 1;
  preparePageAfterMs_ = millis() + kPreparedPageIdleDelayMs;
}

bool EpubActivity::composePreparedForwardPage() {
  SemaphoreGuard layoutGuard(readerLayoutMutex_, pdMS_TO_TICKS(2));
  if (!layoutGuard.locked()) return false;

  if (!canPrepareForwardPage() || preparedPageSpineIndex_ != currentSpineIndex ||
      preparedPageIndex_ != section->currentPage + 1) {
    return false;
  }

  const int savedPage = section->currentPage;
  section->currentPage = preparedPageIndex_;
  Page* page = section->loadPageFromSectionFile();
  if (!page) {
    section->currentPage = savedPage;
    return false;
  }

  const ViewportInfo info = calculateViewport();
  const int fontId = bookSettings.getReaderFontId();
  const int headerFontId = FontManager::getNextFont(fontId);
  if (!FontManager::ensureReaderLayoutFonts(fontId, renderer)) {
    section->currentPage = savedPage;
    return false;
  }

  const bool pageHasImages = page->hasImages();
  const bool textAa =
      bookSettings.darkMode == 0 && READER_SETTINGS.textAntiAliasing != 0 && renderer.text.supportsAntiAliasing(fontId);
  const bool readerImageTwoBit = bookSettings.readerImageGrayscale != 0 && pageHasImages;
  const bool highImageMode = readerImageUsesHighQuality(bookSettings.readerImageGrayscale) && pageHasImages;
  const bool highQuality = highImageMode && page->anyImageNeedsGrayscale();
  const bool hasSlowImages = page->hasSlowImages(renderer) &&
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
      !(textAa && renderer.supportsGray16Image() &&
        (highImageMode || bookSettings.readerImageGrayscale == SystemSetting::READER_IMAGE_MEDIUM));
#else
      true;
#endif
  const bool mediumImageGrayscale =
      (bookSettings.readerImageGrayscale == SystemSetting::READER_IMAGE_MEDIUM && page->hasNonPngImages()) ||
      (highImageMode && !highQuality && textAa);
  const bool needsImageGrayscale = mediumImageGrayscale || highQuality;
  const ImageRenderMode imageMode = readerImageTwoBit ? ImageRenderMode::TwoBit : ImageRenderMode::OneBit;

#if FREEINK_DEVICE_METALIO_EINK4_PLUS
  const bool skipNativeUltraImages = textAa && highQuality && renderer.supportsGray16Image();
#else
  const bool skipNativeUltraImages = false;
#endif

  renderer.setRenderMode(GfxRenderer::BW);
  renderer.clearScreen(0xFF);
  page->render(renderer, fontId, headerFontId, info.totalMarginLeft, info.totalMarginTop, skipNativeUltraImages,
               imageMode, /*skipOnlyGrayscaleImages=*/skipNativeUltraImages,
               /*skipSlowImages=*/hasSlowImages);
  if (skipNativeUltraImages) {
    // Keep the fast first page visibly framed while the native Gray16 image is
    // decoded and presented in its window.
    page->fillImageRects(renderer, info.totalMarginLeft, info.totalMarginTop, true, /*onlyGrayscale=*/true);
  }
  if (hasSlowImages) {
    page->fillImageRects(renderer, info.totalMarginLeft, info.totalMarginTop, true, false, true);
  }
  ReadingGuideLines::render(renderer, *page, bookSettings.readingGuideLinesEnabled, info.totalMarginTop,
                            info.totalMarginRight, info.totalMarginBottom, info.totalMarginLeft, fontId);
  renderStatusBar(info.totalMarginRight, info.totalMarginBottom, info.totalMarginLeft);
  if (isCurrentPageBookmarked()) {
    drawBookmarkIndicator();
  }
  if (internalLinkBackActive_) {
    ScreenComponents::drawReaderLinkBackButton(renderer);
    INX_SERIAL.printf("[%lu] [EPUB-LINK][BUTTON] prepared-draw page=%d/%d remaining=%u visible=%d\n", millis(),
                      currentSpineIndex, preparedPageIndex_, internalLinkBackPagesRemaining_,
                      ScreenComponents::readerLinkBackButtonVisible() ? 1 : 0);
  }

  const bool hasImages = pageHasImages;
  const bool hasLargeImage =
      hasImages && pageImageFootprintAtLeastHalfScreen(*page, renderer, info.totalMarginLeft, info.totalMarginTop);
  const int refreshFrequency = refreshFrequencyPages();
  const bool smartImageRefreshEnabled =
      readerImageUsesHighQuality(bookSettings.readerImageGrayscale) && !isBookmarking && !annUi_.isActive();

  const bool automaticHalfRefreshEnabled = refreshFrequency > 0;
  const bool smartRefreshAfterQualityImage =
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
      lastPageHadHighQualityImage && textAa;
#else
      lastPageHadHighQualityImage;
#endif
  const bool smartRefreshAfterLargeImage = automaticHalfRefreshEnabled && lastPageHadImages && lastPageHadLargeImage;
  const bool periodicHalfRefreshDue = refreshFrequency > 0 && pagesUntilFullRefresh <= 1;
  const bool forceHalfRefresh = smartRefreshAfterQualityImage ||
                                (smartImageRefreshEnabled && smartRefreshAfterLargeImage) || periodicHalfRefreshDue;

  preparedPage_.ready = true;
  preparedPage_.spineIndex = currentSpineIndex;
  preparedPage_.pageIndex = preparedPageIndex_;
  preparedPage_.renderSignature = preparedPageRenderSignature();
  preparedPage_.refreshMode =
      static_cast<uint8_t>(forceHalfRefresh ? HalDisplay::HALF_REFRESH : HalDisplay::FAST_REFRESH);
  preparedPage_.pagesUntilFullRefresh =
      forceHalfRefresh ? refreshFrequency : (refreshFrequency > 0 ? pagesUntilFullRefresh - 1 : pagesUntilFullRefresh);
  preparedPage_.hasImages = hasImages;
  preparedPage_.hasLargeImage = hasLargeImage && !hasSlowImages;
  preparedPage_.hasHighQualityImage = highQuality && !hasSlowImages;
  preparedPage_.highQuality = highQuality;
  preparedPage_.mediumImageGrayscale = mediumImageGrayscale;
  preparedPage_.textAntiAlias = textAa;
  preparedPage_.hasSlowImages = hasSlowImages;
  section->currentPage = savedPage;

  return true;
}

void EpubActivity::runIdlePreparedPage() {
  if (preparedPage_.ready || preparedPageSpineIndex_ < 0 || preparedPageIndex_ < 0 || millis() < preparePageAfterMs_) {
    return;
  }

  if (!composePreparedForwardPage()) {
    invalidatePreparedPage();
    return;
  }

  preparePageAfterMs_ = 0;
  yield();
}

void EpubActivity::runIdleSecondNextPage() {
  if (!section || !preparedPage_.ready || preparedPage_.spineIndex != currentSpineIndex ||
      preparedPage_.pageIndex != section->currentPage + 1) {
    return;
  }

  const int targetPage = section->currentPage + 2;
  if (targetPage < 0 || targetPage >= section->pageCount ||
      (preloadedPageSpineIndex_ == currentSpineIndex && preloadedPageIndex_ == targetPage)) {
    return;
  }

  const bool cached = section->preloadPage(targetPage);
  preloadedPageSpineIndex_ = currentSpineIndex;
  preloadedPageIndex_ = targetPage;
  yield();
}

#if FREEINK_DEVICE_METALIO_EINK4_PLUS
bool EpubActivity::renderCombinedQualityPage(Page* page, const int fontId, const int headerFontId,
                                            const int xOffset, const int yOffset, const bool highQuality) {
  if (!renderer.copyStoredBwToFramebuffer() || !renderer.beginGrayscale16(true)) return false;
  {
    TextTranslationGuard bookTextGuard(renderer.text, false);
    page->render(renderer, fontId, headerFontId, xOffset, yOffset, /*skipImages=*/true, ImageRenderMode::OneBit);
  }
  if (!page->renderNativeQualityImages(renderer, fontId, xOffset, yOffset, /*onlyGrayscale=*/highQuality,
                                       false, /*quality=*/highQuality)) {
    renderer.cancelGrayscale16();
    renderer.copyStoredBwToFramebuffer();
    return false;
  }
  if (!annUi_.storedRanges().empty()) annUi_.drawStoredOverlay(*this);
  if (searchNavigationActive_) ScreenComponents::drawReaderSearchButtons(renderer);
  const bool shown = renderer.commitGrayscale16Page(highQuality ? 0 : READER_SETTINGS.textAaAnimation,
                                                   !lastPageTurnForward_, READER_SETTINGS.textAaAnimationSpeed, !highQuality);
  INX_SERIAL.printf("[%lu] [EPUB][GRAY16-PAGE] text_aa=1 hq_images=%d window=0 shown=%d\n", millis(),
                    highQuality ? 1 : 0, shown ? 1 : 0);
  if (shown) renderer.freeBwBufferChunks();
  else renderer.copyStoredBwToFramebuffer();
  return shown;
}
#endif

bool EpubActivity::finishPreparedPageGrayscale(const PreparedPage& prepared) {
  if (!section || section->currentPage != prepared.pageIndex) {
    return false;
  }

  if (prepared.hasSlowImages) {
    return true;
  }

  Page* page = section->loadPageFromSectionFile();
  if (!page) {
    return false;
  }

  const ViewportInfo info = calculateViewport();
  const int fontId = bookSettings.getReaderFontId();
  const int headerFontId = FontManager::getNextFont(fontId);
  const bool pageHasImages = page->hasImages();
  const bool textAa =
      bookSettings.darkMode == 0 && READER_SETTINGS.textAntiAliasing != 0 && renderer.text.supportsAntiAliasing(fontId);
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
  const bool nativeTextAa = textAa && renderer.supportsGray16Image();
#else
  const bool nativeTextAa = false;
#endif
  const bool readerImageTwoBit = bookSettings.readerImageGrayscale != 0 && pageHasImages;
  const bool highImageMode = readerImageUsesHighQuality(bookSettings.readerImageGrayscale) && pageHasImages;
  const bool highQuality = highImageMode && page->anyImageNeedsGrayscale();
  const bool mediumImageGrayscale =
      (bookSettings.readerImageGrayscale == SystemSetting::READER_IMAGE_MEDIUM && page->hasNonPngImages()) ||
      (highImageMode && !highQuality && textAa);
  const ImageRenderMode imageMode = readerImageTwoBit ? ImageRenderMode::TwoBit : ImageRenderMode::OneBit;

  if (prepared.highQuality != highQuality || prepared.mediumImageGrayscale != mediumImageGrayscale ||
      prepared.textAntiAlias != textAa) {
    return false;
  }

  if (!highQuality && !mediumImageGrayscale && !textAa) {
    return true;
  }

  const bool combinedTextAaBase =
#if FREEINK_DEVICE_PICCO
      !highQuality && !prepared.mediumImageGrayscale && prepared.textAntiAlias;
#elif FREEINK_DEVICE_METALIO_EINK4_PLUS || FREEINK_DEVICE_EEGO_A4
      !pageHasImages && !highQuality && !prepared.mediumImageGrayscale && prepared.textAntiAlias &&
      prepared.refreshMode == HalDisplay::FAST_REFRESH;
#else
      false;
#endif
  const bool combineNativeQualityPage =
      FREEINK_DEVICE_METALIO_EINK4_PLUS && nativeTextAa && (highQuality || mediumImageGrayscale);
  if (!combinedTextAaBase && !combineNativeQualityPage) renderer.syncWriteBufferFromActive();
  const bool bwStored = renderer.storeBwBuffer();
  if (!bwStored) {
    return false;
  }

#if FREEINK_DEVICE_METALIO_EINK4_PLUS
  if (combineNativeQualityPage) {
    if (renderCombinedQualityPage(page, fontId, headerFontId, info.totalMarginLeft, info.totalMarginTop, highQuality)) return true;
    // No waveform was submitted while composing. Restore the ordinary base
    // before falling back to the existing grayscale rendering path.
    renderer.displayBufferAsync(static_cast<HalDisplay::RefreshMode>(prepared.refreshMode));
  }
#endif

  if (highQuality) {
    if (textAa) {
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
      if (nativeTextAa && renderer.copyStoredBwToFramebuffer() && renderer.beginGrayscale16(true)) {
        page->render(renderer, fontId, headerFontId, info.totalMarginLeft, info.totalMarginTop,
                     /*skipImages=*/true, ImageRenderMode::OneBit);
        renderer.commitGrayscale16Text(pageHasImages ? 0 : READER_SETTINGS.textAaAnimation, !lastPageTurnForward_,
                                       READER_SETTINGS.textAaAnimationSpeed);
        renderer.restoreBwBuffer();
      } else
#endif
      {
        renderer.renderGrayscalePasses(/*quality=*/false, /*preserveText=*/true, [&] {
          renderer.clearScreen(0x00);
          page->render(renderer, fontId, headerFontId, info.totalMarginLeft, info.totalMarginTop,
                       /*skipImages=*/true, ImageRenderMode::OneBit);
        });
      }
    }
    const bool metalioUltraQuality =
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
        bookSettings.readerImageGrayscale == SystemSetting::READER_IMAGE_ULTRA;
#else
        false;
#endif
    GfxRenderer::DisplayRegion imageRegion{};
    const bool useWindowedQuality =
        renderer.supportsWindowedQuality() &&
        pageGrayscaleImageRegion(*page, renderer, info.totalMarginLeft, info.totalMarginTop, imageRegion);
    INX_SERIAL.printf("[%lu] [EPUB][IMAGE-QUALITY] value=%u high=%d ultra=%d window=%d fast=%d\n", millis(),
                      static_cast<unsigned>(bookSettings.readerImageGrayscale), highQuality ? 1 : 0,
                      metalioUltraQuality ? 1 : 0, useWindowedQuality ? 1 : 0,
                      readerImageUsesFastQuality(bookSettings.readerImageGrayscale) ? 1 : 0);
    const bool metalioNativeQuality =
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
        useWindowedQuality && metalioUltraQuality &&
        page->renderNativeQualityImages(renderer, fontId, info.totalMarginLeft, info.totalMarginTop,
                                        /*onlyGrayscale=*/true,
                                        /*fastQuality=*/false);
#else
        false;
#endif
    if (!metalioNativeQuality) {
      INX_SERIAL.printf("[%lu] [EPUB][IMAGE-QUALITY] native route unavailable; using generic grayscale fallback\n",
                        millis());
      ImageRender::displayGrayscale(
          renderer, /*quality=*/true, /*preserveText=*/true,
          [&] {
            renderer.copyStoredBwToFramebuffer();
#if !FREEINK_DEVICE_PICCO && !FREEINK_DEVICE_EEGO_A4 && !FREEINK_DEVICE_METALIO_EINK4_PLUS
            renderer.invertScreen();
#endif
            page->fillImageRects(renderer, info.totalMarginLeft, info.totalMarginTop, false, /*onlyGrayscale=*/true);
            page->renderImages(renderer, fontId, info.totalMarginLeft, info.totalMarginTop, imageMode,
                               /*quality=*/true, /*onlyGrayscale=*/true,
                               /*fastQuality=*/readerImageUsesFastQuality(bookSettings.readerImageGrayscale));
          },
          readerImageUsesFastQuality(bookSettings.readerImageGrayscale), useWindowedQuality ? &imageRegion : nullptr);
    } else {
      renderer.restoreBwBuffer();
    }
  } else if (textAa && !mediumImageGrayscale) {
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
    if (nativeTextAa) {
      if (prepared.refreshMode != HalDisplay::FAST_REFRESH) {
        renderer.waitRefreshComplete();
        renderer.syncWriteBufferFromActive();
      }
    }
    if (nativeTextAa && renderer.copyStoredBwToFramebuffer() && renderer.beginGrayscale16(true)) {
      page->render(renderer, fontId, headerFontId, info.totalMarginLeft, info.totalMarginTop,
                   /*skipImages=*/true, ImageRenderMode::OneBit);
      renderer.commitGrayscale16Text(pageHasImages ? 0 : READER_SETTINGS.textAaAnimation, !lastPageTurnForward_,
                                     READER_SETTINGS.textAaAnimationSpeed);
      renderer.restoreBwBuffer();
    } else
#endif
    {
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
      renderer.setTextAaAnimation(false);
#endif
      renderer.renderGrayscalePasses(/*quality=*/false, /*preserveText=*/true, [&] {
        renderer.clearScreen(0x00);
        page->render(renderer, fontId, headerFontId, info.totalMarginLeft, info.totalMarginTop,
                     /*skipImages=*/true, ImageRenderMode::OneBit);
      });
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
      renderer.setTextAaAnimation(false);
#endif
    }
  } else {
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
    const uint8_t aaMode = READER_SETTINGS.textAaAnimation == 0 ? 3 : READER_SETTINGS.textAaAnimation;
    renderer.setTextAaAnimation(textAa ? aaMode : 0, !lastPageTurnForward_);
#endif
    ImageRender::displayGrayscale(renderer, /*quality=*/false, /*preserveText=*/true, [&] {
      renderer.clearScreen(0x00);
      if (textAa) {
        page->render(renderer, fontId, headerFontId, info.totalMarginLeft, info.totalMarginTop,
                     /*skipImages=*/true, ImageRenderMode::OneBit);
      }
      if (mediumImageGrayscale) {
        page->renderImages(renderer, fontId, info.totalMarginLeft, info.totalMarginTop, imageMode);
      }
    });
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
    renderer.setTextAaAnimation(false);
#endif
  }

  if (highQuality) {
    renderer.clearScreen();
    page->render(renderer, fontId, headerFontId, info.totalMarginLeft, info.totalMarginTop, /*skipImages=*/true,
                 ImageRenderMode::OneBit, /*skipOnlyGrayscaleImages=*/true);
    ReadingGuideLines::render(renderer, *page, bookSettings.readingGuideLinesEnabled, info.totalMarginTop,
                              info.totalMarginRight, info.totalMarginBottom, info.totalMarginLeft, fontId);
    renderStatusBar(info.totalMarginRight, info.totalMarginBottom, info.totalMarginLeft);
    if (isCurrentPageBookmarked()) {
      drawBookmarkIndicator();
    }
    page->fillImageRects(renderer, info.totalMarginLeft, info.totalMarginTop, false, /*onlyGrayscale=*/true);
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
    if (textAa) {
      INX_SERIAL.printf("[%lu] [EPUB][IMAGE-QUALITY] skip post-cleanup: Metalio Gray16 text-AA active\n", millis());
    } else {
      renderer.cleanupGrayscaleWithFrameBuffer();
    }
#else
    renderer.cleanupGrayscaleWithFrameBuffer();
#endif
  }

  return true;
}

bool EpubActivity::presentPreparedForwardPage() {
  SemaphoreGuard layoutGuard(readerLayoutMutex_, pdMS_TO_TICKS(2));
  if (!layoutGuard.locked()) return false;

  if (!preparedPage_.ready || !canPrepareForwardPage() || !section || preparedPage_.spineIndex != currentSpineIndex ||
      preparedPage_.pageIndex != section->currentPage + 1 ||
      preparedPage_.renderSignature != preparedPageRenderSignature()) {
    return false;
  }

  const PreparedPage presented = preparedPage_;
  const bool tracePageTurn = pageTurnTracePending_;
  const uint32_t traceId = pageTurnTraceId_;
  const unsigned long traceStart = pageTurnTraceStartedAt_;
  section->currentPage = presented.pageIndex;
  const bool cleanupAfterQualityImage = lastPageHadHighQualityImage &&
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
                                        presented.textAntiAlias;
#else
                                        true;
#endif
  const HalDisplay::RefreshMode turnRefresh =
      cleanupAfterQualityImage
          ? ((FREEINK_DEVICE_X4PRO || FREEINK_DEVICE_MURPHY_M4) ? HalDisplay::FULL_REFRESH : HalDisplay::HALF_REFRESH)
          : static_cast<HalDisplay::RefreshMode>(presented.refreshMode);

  const bool combineTextAaBase =
#if FREEINK_DEVICE_METALIO_EINK4_PLUS || FREEINK_DEVICE_EEGO_A4
      !presented.hasImages && !presented.highQuality && !presented.mediumImageGrayscale && presented.textAntiAlias &&
      turnRefresh == HalDisplay::FAST_REFRESH;
#elif FREEINK_DEVICE_PICCO
      !presented.highQuality && !presented.mediumImageGrayscale && presented.textAntiAlias &&
      turnRefresh == HalDisplay::FAST_REFRESH;
#else
      false;
#endif

  INX_SERIAL.printf("[%lu] [EPUB-LINK][BUTTON] prepared-present before page=%d/%d remaining=%u active=%d visible=%d\n",
                    millis(), currentSpineIndex, section->currentPage, internalLinkBackPagesRemaining_,
                    internalLinkBackActive_ ? 1 : 0, ScreenComponents::readerLinkBackButtonVisible() ? 1 : 0);

  const unsigned long displaySubmitStart = millis();
  if (FREEINK_DEVICE_METALIO_EINK4_PLUS && (presented.highQuality || presented.mediumImageGrayscale) &&
      presented.textAntiAlias && !presented.hasSlowImages) {
    // The text and image pixels are composed before their single full-page run.
  } else if (combineTextAaBase) {
    renderer.displayGrayscaleBase(HalDisplay::FAST_REFRESH);
  } else {
    renderer.displayBufferAsync(turnRefresh);
  }
  if (tracePageTurn) {
    INX_SERIAL.printf("[%lu] [PAGE-TIMING] id=%lu prepared-display-submit=%lu ms total=%lu ms mode=%d\n", millis(),
                      static_cast<unsigned long>(traceId), static_cast<unsigned long>(millis() - displaySubmitStart),
                      static_cast<unsigned long>(millis() - traceStart), static_cast<int>(turnRefresh));
  }

  const unsigned long grayscaleStart = millis();
  if (!finishPreparedPageGrayscale(presented)) {
    invalidatePreparedPage();

    updateRequired = true;
    return true;
  }
  noteInternalLinkPagePresented();
  INX_SERIAL.printf("[%lu] [EPUB-LINK][BUTTON] prepared-present after page=%d/%d remaining=%u active=%d visible=%d\n",
                    millis(), currentSpineIndex, section->currentPage, internalLinkBackPagesRemaining_,
                    internalLinkBackActive_ ? 1 : 0, ScreenComponents::readerLinkBackButtonVisible() ? 1 : 0);
  if (tracePageTurn) {
    INX_SERIAL.printf("[%lu] [PAGE-TIMING] id=%lu prepared-render-done total=%lu ms grayscale=%lu ms\n", millis(),
                      static_cast<unsigned long>(traceId), static_cast<unsigned long>(millis() - traceStart),
                      static_cast<unsigned long>(millis() - grayscaleStart));
  }

  pagesUntilFullRefresh = presented.pagesUntilFullRefresh;
  lastPageHadImages = presented.hasImages;
  lastPageHadLargeImage = presented.hasLargeImage;
  lastPageHadHighQualityImage = presented.hasHighQualityImage;
  lastGoodSpineIndex_ = currentSpineIndex;
  lastGoodPageNumber_ = section->currentPage;
  chapterRecoveryAttempted_ = false;
  updateRequired = false;
  invalidatePreparedPage();
  scheduleIdlePreparedPage();
  if (presented.hasSlowImages) {
    scheduleDeferredSlowImages();
  }

  return true;
}

void EpubActivity::jumpToPercent(int percent) {
  if (!epub) {
    return;
  }

  const size_t bookSize = epub->getBookSize();
  if (bookSize == 0) {
    return;
  }

  if (percent < 0) percent = 0;
  if (percent > 100) percent = 100;

  size_t targetSize =
      (bookSize / 100) * static_cast<size_t>(percent) + (bookSize % 100) * static_cast<size_t>(percent) / 100;
  if (percent >= 100) {
    targetSize = bookSize - 1;
  }

  const int spineCount = epub->getSpineItemsCount();
  if (spineCount == 0) {
    return;
  }

  int targetSpineIndex = spineCount - 1;
  size_t prevCumulative = 0;

  for (int i = 0; i < spineCount; i++) {
    const size_t cumulative = epub->getCumulativeSpineItemSize(i);
    if (targetSize <= cumulative) {
      targetSpineIndex = i;
      prevCumulative = (i > 0) ? epub->getCumulativeSpineItemSize(i - 1) : 0;
      break;
    }
  }

  const size_t cumulative = epub->getCumulativeSpineItemSize(targetSpineIndex);
  const size_t spineSize = (cumulative > prevCumulative) ? (cumulative - prevCumulative) : 0;
  pendingSpineProgress =
      (spineSize == 0) ? 0.0f : static_cast<float>(targetSize - prevCumulative) / static_cast<float>(spineSize);
  if (pendingSpineProgress < 0.0f) {
    pendingSpineProgress = 0.0f;
  } else if (pendingSpineProgress > 1.0f) {
    pendingSpineProgress = 1.0f;
  }

  currentSpineIndex = targetSpineIndex;
  nextPageNumber = 0;
  pendingPercentJump = true;
  stopInitialSectionBuild();
  section.reset();
}

bool EpubActivity::openInternalLink(const std::string& target) {
  if (!epub || !section || target.size() < 3 || target.rfind("L:", 0) != 0) {
    return false;
  }

  const std::string encoded = target.substr(2);
  const size_t hashPos = encoded.find('#');
  const std::string href =
      FsHelpers::normalisePath(hashPos == std::string::npos ? encoded : encoded.substr(0, hashPos));
  int destinationSpine = currentSpineIndex;
  if (!href.empty()) {
    destinationSpine = -1;
    for (int i = 0; i < epub->getSpineItemsCount(); ++i) {
      if (FsHelpers::normalisePath(epub->getSpineItem(i).href) == href) {
        destinationSpine = i;
        break;
      }
    }
    if (destinationSpine < 0) {
      INX_SERIAL.printf("[%lu] [EPUB-LINK] target not found href=%s\n", millis(), href.c_str());
      return false;
    }
  }

  internalLinkBackActive_ = true;
  internalLinkBackSpineIndex_ = currentSpineIndex;
  internalLinkBackPageNumber_ = section->currentPage;
  internalLinkBackPagesRemaining_ = 3;
  internalLinkBackLastSpineIndex_ = -1;
  internalLinkBackLastPageNumber_ = -1;
  ScreenComponents::setReaderLinkBackButtonActive(renderer);
  INX_SERIAL.printf("[%lu] [EPUB-LINK][BUTTON] activate origin=%d/%d remaining=%u visible=%d\n", millis(),
                    internalLinkBackSpineIndex_, internalLinkBackPageNumber_, internalLinkBackPagesRemaining_,
                    ScreenComponents::readerLinkBackButtonVisible() ? 1 : 0);
  currentSpineIndex = destinationSpine;
  nextPageNumber = 0;
  stopInitialSectionBuild();
  section.reset();
  invalidatePreparedPage();
  updateRequired = true;
  startPageTimer();
  INX_SERIAL.printf("[%lu] [EPUB-LINK] navigate from=%d/%d to=%d href=%s\n", millis(), internalLinkBackSpineIndex_,
                    internalLinkBackPageNumber_, destinationSpine, href.c_str());
  return true;
}

bool EpubActivity::restoreInternalLink() {
  if (!internalLinkBackActive_ || internalLinkBackSpineIndex_ < 0 || internalLinkBackPageNumber_ < 0) {
    return false;
  }

  currentSpineIndex = internalLinkBackSpineIndex_;
  nextPageNumber = internalLinkBackPageNumber_;
  stopInitialSectionBuild();
  section.reset();
  invalidatePreparedPage();
  internalLinkBackActive_ = false;
  internalLinkBackSpineIndex_ = -1;
  internalLinkBackPageNumber_ = -1;
  internalLinkBackPagesRemaining_ = 0;
  internalLinkBackLastSpineIndex_ = -1;
  internalLinkBackLastPageNumber_ = -1;
  ScreenComponents::resetPageHeaderBackButton();
  updateRequired = true;
  startPageTimer();
  INX_SERIAL.printf("[%lu] [EPUB-LINK] back to=%d/%d\n", millis(), currentSpineIndex, nextPageNumber);
  return true;
}

void EpubActivity::noteInternalLinkPagePresented() {
  if (!internalLinkBackActive_ || internalLinkBackPagesRemaining_ == 0) {
    return;
  }

  if (currentSpineIndex == internalLinkBackLastSpineIndex_ && section &&
      section->currentPage == internalLinkBackLastPageNumber_) {
    return;
  }

  const bool firstPresentedPage = internalLinkBackLastSpineIndex_ < 0;
  internalLinkBackLastSpineIndex_ = currentSpineIndex;
  internalLinkBackLastPageNumber_ = section ? section->currentPage : -1;
  INX_SERIAL.printf("[%lu] [EPUB-LINK][BUTTON] page-presented page=%d/%d first=%d remaining-before=%u visible=%d\n",
                    millis(), currentSpineIndex, internalLinkBackLastPageNumber_, firstPresentedPage ? 1 : 0,
                    internalLinkBackPagesRemaining_, ScreenComponents::readerLinkBackButtonVisible() ? 1 : 0);
  if (firstPresentedPage) {
    return;
  }

  --internalLinkBackPagesRemaining_;
  if (internalLinkBackPagesRemaining_ == 0) {
    internalLinkBackActive_ = false;
    ScreenComponents::resetPageHeaderBackButton();
    INX_SERIAL.printf("[%lu] [EPUB-LINK][BUTTON] expired after three pages\n", millis());
  } else {
    INX_SERIAL.printf("[%lu] [EPUB-LINK][BUTTON] retained remaining=%u active=%d visible=%d\n", millis(),
                      internalLinkBackPagesRemaining_, internalLinkBackActive_ ? 1 : 0,
                      ScreenComponents::readerLinkBackButtonVisible() ? 1 : 0);
  }
}

bool EpubActivity::handleInternalLinkBackTap() {
  if (!internalLinkBackActive_ || !mappedInput.hasTouch()) {
    return false;
  }

  float gestureStartNx = 0.0f;
  float gestureStartNy = 0.0f;
  const bool touchGesture = mappedInput.wasTouchSwipeUpInScreen(renderer, gestureStartNx, gestureStartNy) ||
                            mappedInput.wasTouchSwipeDownInScreen(renderer, gestureStartNx, gestureStartNy) ||
                            mappedInput.wasTouchSwipeLeftInScreen(renderer, gestureStartNx, gestureStartNy) ||
                            mappedInput.wasTouchSwipeRightInScreen(renderer, gestureStartNx, gestureStartNy);
  if (touchGesture) {
    const int gestureX = static_cast<int>(gestureStartNx * renderer.getScreenWidth());
    const int gestureY = static_cast<int>(gestureStartNy * renderer.getScreenHeight());
    if (ScreenComponents::readerLinkBackButtonHit(renderer, gestureX, gestureY)) {
      mappedInput.discardPendingSwipe();
      return restoreInternalLink();
    }
  }

  float tapNx = 0.0f;
  float tapNy = 0.0f;
  if (!mappedInput.wasTouchTapInScreen(renderer, tapNx, tapNy)) {
    return false;
  }

  const int tapX = static_cast<int>(tapNx * renderer.getScreenWidth());
  const int tapY = static_cast<int>(tapNy * renderer.getScreenHeight());
  const bool readerHit = ScreenComponents::readerLinkBackButtonHit(renderer, tapX, tapY);
  INX_SERIAL.printf("[%lu] [INPUT][READER-LINK] fallback-tap screen=(%d,%d) reader_hit=%d\n", millis(), tapX, tapY,
                    readerHit ? 1 : 0);
  if (readerHit) {
    return restoreInternalLink();
  }

  mappedInput.restoreTouchTapInScreen(renderer, tapNx, tapNy);
  return false;
}

bool EpubActivity::handleSearchNavigationTap() {
  if (!searchNavigationActive_ || !mappedInput.hasTouch()) return false;
  float nx = 0.0f;
  float ny = 0.0f;
  if (!mappedInput.wasTouchTapInScreen(renderer, nx, ny)) return false;
  const int x = static_cast<int>(nx * renderer.getScreenWidth());
  const int y = static_cast<int>(ny * renderer.getScreenHeight());
  if (ScreenComponents::readerSearchAcceptButtonHit(renderer, x, y)) {
    searchNavigationActive_ = false;
    searchQuery_.clear();
    searchResults_.clear();
    searchResultIndex_ = 0;
    searchOriginSpineIndex_ = -1;
    searchOriginPageNumber_ = -1;
    annUi_.storedRanges().clear();
    annUi_.clearWordIndexCache();
    ScreenComponents::resetReaderSearchButtons();
    updateRequired = true;
    startPageTimer();
    return true;
  }
  if (ScreenComponents::readerSearchOriginalPageButtonHit(renderer, x, y)) {
    restoreSearchOrigin();
    return true;
  }
  if (ScreenComponents::readerSearchBackButtonHit(renderer, x, y)) {
    previousSearchResult();
    return true;
  }
  if (ScreenComponents::readerSearchNextButtonHit(renderer, x, y)) {
    nextSearchResult();
    return true;
  }
  mappedInput.restoreTouchTapInScreen(renderer, nx, ny);
  return false;
}

void EpubActivity::previousSearchResult() {
  if (!searchNavigationActive_ || searchResultIndex_ == 0) return;
  --searchResultIndex_;
  currentSpineIndex = searchResults_[searchResultIndex_].first;
  nextPageNumber = searchResults_[searchResultIndex_].second;
  stopInitialSectionBuild();
  section.reset();
  annUi_.clearWordIndexCache();
  updateRequired = true;
  startPageTimer();
}

void EpubActivity::nextSearchResult() {
  if (!searchNavigationActive_ || searchResultIndex_ + 1 >= searchResults_.size()) return;
  ++searchResultIndex_;
  currentSpineIndex = searchResults_[searchResultIndex_].first;
  nextPageNumber = searchResults_[searchResultIndex_].second;
  stopInitialSectionBuild();
  section.reset();
  annUi_.clearWordIndexCache();
  updateRequired = true;
  startPageTimer();
}

void EpubActivity::restoreSearchOrigin() {
  if (!searchNavigationActive_) return;
  currentSpineIndex = searchOriginSpineIndex_;
  nextPageNumber = searchOriginPageNumber_;
  searchNavigationActive_ = false;
  searchQuery_.clear();
  searchResults_.clear();
  searchResultIndex_ = 0;
  searchOriginSpineIndex_ = -1;
  searchOriginPageNumber_ = -1;
  stopInitialSectionBuild();
  section.reset();
  annUi_.clearWordIndexCache();
  annUi_.storedRanges().clear();
  ScreenComponents::resetReaderSearchButtons();
  updateRequired = true;
  startPageTimer();
}

/**
 * @brief Handles page turning logic
 * @param forward True for forward page turn, false for backward
 */
bool EpubActivity::pageTurn(bool forward) {
  lastPageTurnForward_ = forward;
  cancelDeferredSlowImages();
  if (!epub) {
    updateRequired = true;
    return false;
  }

  if (!section) {
    updateRequired = true;
    return false;
  }

  if (section->pageCount == 0) {
    stopInitialSectionBuild();
    section.reset();
    updateRequired = true;
    return false;
  }

  if (section->currentPage < 0 || section->currentPage >= section->pageCount) {
    section->currentPage = 0;
  }

  pageTurnTraceId_++;
  pageTurnTraceStartedAt_ = millis();
  pageTurnTracePending_ = true;
  if (section->progressiveActive()) initialSectionBuildPauseUntil_ = millis() + 150;
  INX_SERIAL.printf("[%lu] [PAGE-TIMING] id=%lu request direction=%s spine=%d page=%d/%d\n", millis(),
                    static_cast<unsigned long>(pageTurnTraceId_), forward ? "next" : "previous", currentSpineIndex,
                    section->currentPage + 1, section->pageCount);

  pauseNextChapterPrefetchForPageTurn();

  if (forward && presentPreparedForwardPage()) {
    INX_SERIAL.printf("[%lu] [PAGE-TIMING] id=%lu prepared-present total=%lu ms\n", millis(),
                      static_cast<unsigned long>(pageTurnTraceId_),
                      static_cast<unsigned long>(millis() - pageTurnTraceStartedAt_));
    pageTurnTracePending_ = false;
    startPageTimer();
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
    readerHaptic(READER_SETTINGS.hapticPageTurns != 0);
#endif
    return true;
  }

  invalidatePreparedPage();

  bool needSectionReset = false;
  int newSpineIndex = currentSpineIndex;
  int newNextPageNumber = nextPageNumber;

  if (forward) {
    if (section->progressiveActive() && section->currentPage >= section->pageCount - 1) {
      const unsigned long waitStart = millis();
      while (section->progressiveActive() && section->currentPage >= section->pageCount - 1 &&
             millis() - waitStart < 250) {
#if defined(ARDUINO_ARCH_ESP32)
        vTaskDelay(pdMS_TO_TICKS(1));
#else
        yield();
#endif
      }
      if (section->currentPage < section->pageCount - 1) {
        section->currentPage++;
      } else {
        INX_SERIAL.printf("[%lu] [PAGE-TIMING] id=%lu progressive frontier pending pages=%u wait=%lu ms\n", millis(),
                          static_cast<unsigned long>(pageTurnTraceId_), static_cast<unsigned>(section->pageCount),
                          static_cast<unsigned long>(millis() - waitStart));

        readerLoadingPopup();
        pageTurnTracePending_ = false;
        startPageTimer();
        return true;
      }
    } else if (section->currentPage < section->pageCount - 1) {
      section->currentPage++;
    } else {
      int totalSpines = epub->getSpineItemsCount();
      if (currentSpineIndex < totalSpines - 1) {
        if (SETTINGS.disableStatistics == 0) {
          readingStats_.addChapterRead();
        }
        newSpineIndex = currentSpineIndex + 1;
        newNextPageNumber = 0;
        needSectionReset = true;
      } else {
        newSpineIndex = totalSpines;
        needSectionReset = true;
      }
    }
  } else {
    if (section->currentPage > 0) {
      section->currentPage--;
    } else if (currentSpineIndex > 0) {
      newSpineIndex = currentSpineIndex - 1;
      newNextPageNumber = static_cast<int>(UINT16_MAX);
      needSectionReset = true;
    }
  }

  if (needSectionReset) {
    const int previousSpineIndex = currentSpineIndex;
    const int previousPageNumber = section->currentPage;
    auto previousSection = std::move(section);
    currentSpineIndex = newSpineIndex;
    nextPageNumber = newNextPageNumber;
    stopInitialSectionBuild();
    const bool loadingPreviousChapter = !forward && nextPageNumber == static_cast<int>(UINT16_MAX);
    if (loadingPreviousChapter) {
      loadCurrentSection(false);
    }
    bool hasMatchingPrefetch = false;
    bool pendingMatchingPrefetch = false;
    if (!loadingPreviousChapter) {
      if (nextChapterPrefetchMutex_ && xSemaphoreTake(nextChapterPrefetchMutex_, 0) == pdTRUE) {
        pendingMatchingPrefetch = nextChapterPrefetch_ && nextChapterPrefetchSpine_ == currentSpineIndex;
        hasMatchingPrefetch = pendingMatchingPrefetch && nextChapterPrefetch_->pageCount > 0 &&
                              !nextChapterPrefetch_->progressiveActive();
        xSemaphoreGive(nextChapterPrefetchMutex_);
      } else {
        pendingMatchingPrefetch = nextChapterPrefetch_ && nextChapterPrefetchSpine_ == currentSpineIndex;
        hasMatchingPrefetch = pendingMatchingPrefetch && nextChapterPrefetch_->pageCount > 0 &&
                              !nextChapterPrefetch_->progressiveActive();
      }
    }

    if (!loadingPreviousChapter && pendingMatchingPrefetch && !hasMatchingPrefetch) {
      INX_SERIAL.printf("[%lu] [OPEN-TIME] discarding incomplete prefetch at chapter boundary spine=%d\n", millis(),
                        currentSpineIndex);
      stopNextChapterPrefetch(true);
      hasMatchingPrefetch = false;
    }

    if (!loadingPreviousChapter && hasMatchingPrefetch) {
      INX_SERIAL.printf("[%lu] [OPEN-TIME] adopting completed chapter prefetch spine=%d\n", millis(),
                        currentSpineIndex);
      loadCurrentSection(false);
    }

    if (!loadingPreviousChapter && !hasMatchingPrefetch) {
      const int firstRequestedSpine = currentSpineIndex;
      bool started = false;
      while (currentSpineIndex < epub->getSpineItemsCount()) {
        if (startInitialSectionBuild(calculateViewport(), 1, true)) {
          started = true;
          break;
        }
        INX_SERIAL.printf("[%lu] [OPEN-TIME] chapter boundary skipped non-renderable spine=%d\n", millis(),
                          currentSpineIndex);
        ++currentSpineIndex;
        nextPageNumber = 0;
      }
      if (started) {
        INX_SERIAL.printf(
            "[%lu] [OPEN-TIME] chapter boundary first page ready requested=%d actual=%d; background pump started\n",
            millis(), firstRequestedSpine, currentSpineIndex);
      }
    }

    if (!section && previousSection) {
      if (currentSpineIndex >= epub->getSpineItemsCount()) {
        previousSection.reset();
        nextPageNumber = 0;
        INX_SERIAL.printf("[%lu] [PAGE-TIMING] final chapter reached after spine=%d\n", millis(), previousSpineIndex);
      } else {
        currentSpineIndex = previousSpineIndex;
        nextPageNumber = previousPageNumber;
        section = std::move(previousSection);
        INX_SERIAL.printf("[%lu] [PAGE-TIMING] chapter boundary unavailable; keeping spine=%d page=%d responsive\n",
                          millis(), currentSpineIndex, previousPageNumber + 1);
      }
    }
  }

#if FREEINK_DEVICE_METALIO_EINK4_PLUS
  readerHaptic(needSectionReset ? READER_SETTINGS.hapticNewChapters != 0 : READER_SETTINGS.hapticPageTurns != 0);
#endif

  startPageTimer();
  updateRequired = true;
  INX_SERIAL.printf("[%lu] [PAGE-TIMING] id=%lu queued total=%lu ms next_spine=%d next_page=%d\n", millis(),
                    static_cast<unsigned long>(pageTurnTraceId_),
                    static_cast<unsigned long>(millis() - pageTurnTraceStartedAt_), currentSpineIndex,
                    section ? section->currentPage + 1 : 0);
  return false;
}

/**
 * @brief Renders the current screen content
 */
void EpubActivity::renderScreen(const bool clearFramebuffer) {
  if (!renderSlowImagesImmediately_) cancelDeferredSlowImages();
  TextBlock::setBodyFontWeight(bookSettings.fontWeight);
  const bool tracePageTurn = pageTurnTracePending_;
  const uint32_t traceId = pageTurnTraceId_;
  const unsigned long traceStart = pageTurnTraceStartedAt_;
  if (tracePageTurn) {
    INX_SERIAL.printf("[%lu] [PAGE-TIMING] id=%lu render-start queued_to_render=%lu ms\n", millis(),
                      static_cast<unsigned long>(traceId), static_cast<unsigned long>(millis() - traceStart));
  }

  SemaphoreGuard layoutGuard(readerLayoutMutex_, pdMS_TO_TICKS(2));
  if (!layoutGuard.locked()) {
    const unsigned long now = millis();
    if (now - lastLayoutBusyLogAt_ >= 500) {
      lastLayoutBusyLogAt_ = now;
      INX_SERIAL.printf("[%lu] [OPEN-TIME] reader layout busy; deferring render\n", now);
    }
    invalidatePreparedPage();
    updateRequired = true;
    vTaskDelay(pdMS_TO_TICKS(1));
    return;
  }

  invalidatePreparedPage();
  if (!epub) return;

  int totalSpine = epub->getSpineItemsCount();
  if (totalSpine <= 0) {
    return;
  }

  if (currentSpineIndex >= totalSpine) {
    renderer.clearScreen(0xFF);
    if (!bookFinished_) {
      bookFinished_ = true;
    }
    displayBookStats();
    BOOK_STATE.setFinished(epub->getPath(), true);
    return;
  }

  if (currentSpineIndex < 0 || currentSpineIndex >= totalSpine) {
    currentSpineIndex = 0;
    nextPageNumber = 0;
    stopInitialSectionBuild();
    section.reset();
  }

  ViewportInfo info = calculateViewport();

  const bool sectionWasMissing = !section;
  const unsigned long firstPageStart = sectionWasMissing ? millis() : 0;
  unsigned long sectionLoadMs = 0;
  if (sectionWasMissing) {
    const bool wasLayoutReload = suppressNextSectionLoadProgress_;
    const bool showSectionLoadProgress = !wasLayoutReload;
    suppressNextSectionLoadProgress_ = false;
    // This scope owns readerLayoutMutex_. A cache miss must yield back to the
    // reader loop before the progressive worker can acquire it. Waiting here
    // deadlocks returning from a link (or any render-triggered chapter reload).
    loadCurrentSection(showSectionLoadProgress, false);
    sectionLoadMs = millis() - firstPageStart;
    if (!section) {
      INX_SERIAL.printf("[%lu] [EPA] renderScreen: loadCurrentSection failed spine=%d total=%d\n", millis(),
                        currentSpineIndex, totalSpine);
      if (currentSpineIndex >= totalSpine) {
        renderer.clearScreen(0xFF);
        if (!bookFinished_) {
          bookFinished_ = true;
        }
        displayBookStats();
        BOOK_STATE.setFinished(epub->getPath(), true);
        return;
      }
      if (wasLayoutReload) {
        readerPopup("Error updating layout");
        return;
      }
      handleChapterLoadFailure();
      return;
    }

    if (pendingPercentJump && section->pageCount > 0) {
      int newPage = static_cast<int>(pendingSpineProgress * static_cast<float>(section->pageCount));
      if (newPage >= section->pageCount) {
        newPage = section->pageCount - 1;
      }
      section->currentPage = newPage;
      pendingPercentJump = false;
    }
  }

  if (clearFramebuffer) {
    renderer.clearScreen(0xFF);
  }

  if (section->pageCount == 0) {
    INX_SERIAL.printf("[%lu] [EPA] renderScreen: zero page section spine=%d total=%d\n", millis(), currentSpineIndex,
                      totalSpine);
    if (section->progressiveActive() || initialSectionBuildDeferred_) {
      readerLoadingPopup();
      updateRequired = true;
      startPageTimer();
      return;
    }
    stopInitialSectionBuild();
    section.reset();
    handleChapterLoadFailure();
    return;
  }

  if (section->currentPage < 0 || section->currentPage >= section->pageCount) {
    section->currentPage = 0;
  }

  const unsigned long pageLoadStart = millis();
  auto page = section->loadPageFromSectionFile();
  if (!page && section->progressiveActive()) {
    for (uint16_t retry = 0; retry < 100 && !page; ++retry) {
#if defined(ARDUINO_ARCH_ESP32)
      vTaskDelay(pdMS_TO_TICKS(2));
#else
      yield();
#endif
      page = section->loadPageFromSectionFile();
    }
  }
  const unsigned long pageLoadMs = millis() - pageLoadStart;
  if (!page) {
    if (section->progressiveActive() || initialSectionBuildDeferred_) {
      INX_SERIAL.printf("[%lu] [EPA] progressive page pending spine=%d page=%d available=%u\n", millis(),
                        currentSpineIndex, section->currentPage, static_cast<unsigned>(section->pageCount));
      readerLoadingPopup();
      pageTurnTracePending_ = false;
      updateRequired = true;
      startPageTimer();
      return;
    }
    INX_SERIAL.printf("[%lu] [EPA] renderScreen: page deserialize failed spine=%d page=%d count=%u\n", millis(),
                      currentSpineIndex, section->currentPage, static_cast<unsigned>(section->pageCount));

    stopInitialSectionBuild();
    section.reset();
    handleChapterLoadFailure();
    return;
  }

  const unsigned long renderStart = millis();
  renderContents(page, info.totalMarginTop, info.totalMarginRight, info.totalMarginBottom, info.totalMarginLeft);
  const unsigned long renderMs = millis() - renderStart;
  noteInternalLinkPagePresented();

  if (settingsDrawerVisible && settingsDrawer) settingsDrawer->render();
  if (navigation_) navigation_->render();

  if (sectionWasMissing) {
    INX_SERIAL.printf("[%lu] [OPEN-TIME] first page section=%lu page=%lu render=%lu total=%lu ms\n", millis(),
                      sectionLoadMs, pageLoadMs, renderMs, millis() - firstPageStart);
  }
  if (tracePageTurn) {
    INX_SERIAL.printf(
        "[%lu] [PAGE-TIMING] id=%lu render-done total=%lu ms section=%lu ms page-load=%lu ms contents=%lu ms\n",
        millis(), static_cast<unsigned long>(traceId), static_cast<unsigned long>(millis() - traceStart), sectionLoadMs,
        pageLoadMs, renderMs);
    pageTurnTracePending_ = false;
  }
  lastGoodSpineIndex_ = currentSpineIndex;
  lastGoodPageNumber_ = section->currentPage;
  chapterRecoveryAttempted_ = false;
  scheduleIdlePreparedPage();
  if (initialSectionBuildDeferred_ && section->progressiveActive()) {
    if (section->closeProgressiveFile()) {
      initialSectionBuildPauseUntil_ = millis() + 50;
      INX_SERIAL.printf("[%lu] [OPEN-TIME] initial chapter file handed to background parser after first page\n",
                        millis());
    }
  }
  const bool firstPage = !firstPagePresented_;
  firstPagePresented_ = true;
  if (firstPage) {
    if (gReaderOpenStartedAt != 0) {
      INX_SERIAL.printf("[%lu] [OPEN-TIME] tap-to-first-page=%lu ms\n", millis(),
                        static_cast<unsigned long>(millis() - gReaderOpenStartedAt));
      gReaderOpenStartedAt = 0;
    }
    BackgroundAudio::instance().notifyReadingPageRendered();
  }
}

/**
 * @brief Renders the page contents with margins and status bar
 * @param page Page to render
 * @param orientedMarginTop Top margin
 * @param orientedMarginRight Right margin
 * @param orientedMarginBottom Bottom margin
 * @param orientedMarginLeft Left margin
 */
void EpubActivity::renderContents(Page* page, const int orientedMarginTop, const int orientedMarginRight,
                                  const int orientedMarginBottom, const int orientedMarginLeft) {
  if (!page) return;
  TextTranslationGuard bookTextGuard(renderer.text, false);
  const int fontId = bookSettings.getReaderFontId();
  FontManager::ensureReaderLayoutFonts(fontId, renderer, false);
  const int headerFontId = FontManager::getNextFont(fontId);
  const bool pageHasImages = page->hasImages();
  const bool pageHasSlowImages = page->hasSlowImages(renderer);
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
  const bool composeHqImages = bookSettings.darkMode == 0 && READER_SETTINGS.textAntiAliasing != 0 &&
      renderer.text.supportsAntiAliasing(fontId) && renderer.supportsGray16Image() &&
      (readerImageUsesHighQuality(bookSettings.readerImageGrayscale) ||
       bookSettings.readerImageGrayscale == SystemSetting::READER_IMAGE_MEDIUM);
#else
  const bool composeHqImages = false;
#endif
  const bool deferSlowImages = !renderSlowImagesImmediately_ && pageHasSlowImages && !composeHqImages;

  annUi_.ensureDiskListLoaded(*this);

  bool needAnnotationGeometry = annUi_.isActive() || searchNavigationActive_;
  if (!searchNavigationActive_ && !annUi_.isActive() && !annUi_.annotations().records().empty()) {
    needAnnotationGeometry = std::any_of(annUi_.annotations().records().begin(), annUi_.annotations().records().end(),
                                         [this](const EpubAnnotationRecord& rec) {
                                           return section && EpubAnnotations::recordTouchesPage(rec, currentSpineIndex,
                                                                                                section->currentPage);
                                         });
  }

  bool omitStoredWordStrings = false;
  if (searchNavigationActive_) {
    omitStoredWordStrings = false;
  } else if (needAnnotationGeometry && !annUi_.isActive()) {
    omitStoredWordStrings = true;
    for (const EpubAnnotationRecord& rec : annUi_.annotations().records()) {
      if (!section || !EpubAnnotations::recordTouchesPage(rec, currentSpineIndex, section->currentPage)) {
        continue;
      }
      if (rec.pageWordLo == EpubAnnotations::kWildcard || !rec.text.empty()) {
        omitStoredWordStrings = false;
        break;
      }
    }
  }

  const bool wordIndexCacheHit =
      needAnnotationGeometry && section != nullptr && annUi_.wordIndexCacheSpine() == currentSpineIndex &&
      annUi_.wordIndexCachePage() == section->currentPage && annUi_.wordIndexCacheFontId() == fontId &&
      annUi_.wordIndexCacheHeaderFontId() == headerFontId && annUi_.wordIndexCacheMarginL() == orientedMarginLeft &&
      annUi_.wordIndexCacheMarginT() == orientedMarginTop;

  if (!needAnnotationGeometry) {
    annUi_.words().clear();
    annUi_.lineFirst().clear();
    annUi_.storedRanges().clear();
    annUi_.clearWordIndexCache();
  } else if (wordIndexCacheHit) {
    if (annUi_.isActive()) {
      annUi_.storedRanges().clear();
      annUi_.clampSelectionToValidWords();
    } else if (!annUi_.annotations().records().empty()) {
      annUi_.updateStoredRangesForPage(*this);
    } else {
      annUi_.storedRanges().clear();
    }
  } else {
    buildPageWordIndex(*page, renderer, fontId, headerFontId, orientedMarginLeft, orientedMarginTop, annUi_.words(),
                       &annUi_.lineFirst(), omitStoredWordStrings);
    if (section != nullptr) {
      annUi_.setWordIndexCache(currentSpineIndex, section->currentPage, fontId, headerFontId, orientedMarginLeft,
                               orientedMarginTop);
    }
    if (annUi_.isActive()) {
      annUi_.storedRanges().clear();
      annUi_.clampSelectionToValidWords();
    } else if (!annUi_.annotations().records().empty()) {
      annUi_.updateStoredRangesForPage(*this);
    } else {
      annUi_.storedRanges().clear();
    }
  }

  if (searchNavigationActive_) {
    annUi_.setSearchMatch(searchQuery_);
  }

  const bool textAa =
      bookSettings.darkMode == 0 && READER_SETTINGS.textAntiAliasing != 0 && renderer.text.supportsAntiAliasing(fontId);
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
  const bool nativeTextAa = textAa && renderer.supportsGray16Image();
#else
  const bool nativeTextAa = false;
#endif

  const bool readerImageTwoBit = bookSettings.readerImageGrayscale != 0 && pageHasImages;
  const bool highImageMode = readerImageUsesHighQuality(bookSettings.readerImageGrayscale) && pageHasImages;
  const bool highQuality = highImageMode && page->anyImageNeedsGrayscale();
  const bool mediumImageGrayscale =
      (bookSettings.readerImageGrayscale == SystemSetting::READER_IMAGE_MEDIUM && page->hasNonPngImages()) ||
      (highImageMode && !highQuality && textAa);
  const bool needsImageGrayscale = mediumImageGrayscale || highQuality;
  const ImageRenderMode imageMode = readerImageTwoBit ? ImageRenderMode::TwoBit : ImageRenderMode::OneBit;
  const bool pageHasLargeImage =
      pageHasImages && pageImageFootprintAtLeastHalfScreen(*page, renderer, orientedMarginLeft, orientedMarginTop);

  const bool imagePageWithAA = pageHasImages && textAa;

  const bool needsTextAntiAliasPass = textAa;
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
  const bool skipNativeUltraImages = nativeTextAa && highQuality;
#else
  const bool skipNativeUltraImages = false;
#endif

  const bool smartImageRefreshEnabled =
      readerImageUsesHighQuality(bookSettings.readerImageGrayscale) && !isBookmarking && !annUi_.isActive();
  const int periodicRefreshPages = READER_SETTINGS.getRefreshFrequency();
  const bool periodicRefreshEnabled = periodicRefreshPages > 0;
  const bool smartRefreshAfterQualityImage =
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
      lastPageHadHighQualityImage && textAa;
#else
      lastPageHadHighQualityImage;
#endif
  const bool smartRefreshAfterLargeImage = periodicRefreshEnabled && lastPageHadImages && lastPageHadLargeImage;

  const bool skipImagesInPageRender = skipNativeUltraImages;
  const unsigned long baseRenderStart = millis();
  page->render(renderer, fontId, headerFontId, orientedMarginLeft, orientedMarginTop, skipImagesInPageRender, imageMode,
               /*skipOnlyGrayscaleImages=*/skipNativeUltraImages,
               /*skipSlowImages=*/deferSlowImages);
  if (skipNativeUltraImages) {
    page->fillImageRects(renderer, orientedMarginLeft, orientedMarginTop, false, /*onlyGrayscale=*/true);
  }
  if (deferSlowImages) {
    page->fillImageRects(renderer, orientedMarginLeft, orientedMarginTop, true, false, true);
  }
  if (skipImagesInPageRender) {
    page->fillImageRects(renderer, orientedMarginLeft, orientedMarginTop, true);
  }
  if (pageTurnTracePending_) {
    INX_SERIAL.printf("[%lu] [PAGE-TIMING] id=%lu base-render=%lu ms images=%d high_quality=%d text_aa=%d\n", millis(),
                      static_cast<unsigned long>(pageTurnTraceId_),
                      static_cast<unsigned long>(millis() - baseRenderStart), pageHasImages ? 1 : 0,
                      highQuality ? 1 : 0, textAa ? 1 : 0);
  }

  bookTextGuard.setEnabled(true);
  ReadingGuideLines::render(renderer, *page, bookSettings.readingGuideLinesEnabled, orientedMarginTop,
                            orientedMarginRight, orientedMarginBottom, orientedMarginLeft, fontId);

  renderStatusBar(orientedMarginRight, orientedMarginBottom, orientedMarginLeft);
  if (isCurrentPageBookmarked()) {
    drawBookmarkIndicator();
  }
  if (currentPageNote()) {
    drawPageNoteIndicator();
  }

  const bool bwStored = !deferSlowImages &&
                        (highQuality || mediumImageGrayscale ||
                         (needsTextAntiAliasPass && !highQuality)) &&
                        renderer.storeBwBuffer();
  const bool displayWithQualityPass = highQuality && bwStored;
  GfxRenderer::DisplayRegion imageRegion{};
  const bool useWindowedQuality =
      displayWithQualityPass && renderer.supportsWindowedQuality() &&
      pageGrayscaleImageRegion(*page, renderer, orientedMarginLeft, orientedMarginTop, imageRegion);

  const bool skipBasePageRefresh = FREEINK_DEVICE_STICKY && useWindowedQuality;
#if FREEINK_DEVICE_PICCO
  const bool skipPiccoBasePageRefresh = displayWithQualityPass && !useWindowedQuality;
#else
  const bool skipPiccoBasePageRefresh = false;
#endif
  const bool smartRefreshThisPageAfterLargeImage = smartImageRefreshEnabled && smartRefreshAfterLargeImage;
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
  // Ultra images are committed by the native windowed Gray16 pass below.
  // When the previous page also contained an Ultra image, the generic
  // transition cleanup would first run a full-screen HALF refresh and then
  // the image window refresh, adding a second long waveform. The native
  // window pass already conditions the image rectangle; keep the normal DU
  // page presentation for this narrowly defined path.
  const bool metalioWindowedUltraPage =
      highQuality && bookSettings.readerImageGrayscale == SystemSetting::READER_IMAGE_ULTRA &&
      useWindowedQuality;
#else
  const bool metalioWindowedUltraPage = false;
#endif
  const bool tracePageTurn = pageTurnTracePending_;
  const uint32_t traceId = pageTurnTraceId_;
  const unsigned long traceStart = pageTurnTraceStartedAt_;
  const bool combineTextAaBase =
#if FREEINK_DEVICE_PICCO
      needsTextAntiAliasPass && bwStored && !highQuality && !mediumImageGrayscale;
#elif FREEINK_DEVICE_METALIO_EINK4_PLUS || FREEINK_DEVICE_EEGO_A4
      !deferSlowImages && !pageHasImages && needsTextAntiAliasPass && bwStored && !highQuality &&
      !mediumImageGrayscale &&
      !smartRefreshThisPageAfterLargeImage && !smartRefreshAfterQualityImage &&
      !(periodicRefreshEnabled && pagesUntilFullRefresh <= 1);
#else
      false;
#endif
  auto displayPageBuffer = [this, smartRefreshThisPageAfterLargeImage, smartRefreshAfterQualityImage,
                            metalioWindowedUltraPage, smartImageRefreshEnabled, periodicRefreshEnabled,
                            periodicRefreshPages, tracePageTurn, traceId, traceStart]() {
    const unsigned long displaySubmitStart = millis();
    int refreshMode = static_cast<int>(HalDisplay::FAST_REFRESH);
    if (smartRefreshThisPageAfterLargeImage ||
        (smartRefreshAfterQualityImage && !metalioWindowedUltraPage) ||
        (periodicRefreshEnabled && pagesUntilFullRefresh <= 1)) {
      const bool afterQualityImage = smartRefreshAfterQualityImage;
      const HalDisplay::RefreshMode mode = ((FREEINK_DEVICE_X4PRO || FREEINK_DEVICE_MURPHY_M4) && afterQualityImage)
                                               ? HalDisplay::FULL_REFRESH
                                               : HalDisplay::HALF_REFRESH;
      refreshMode = static_cast<int>(mode);
      renderer.displayBufferAsync(mode);
      pagesUntilFullRefresh = periodicRefreshPages;
    } else {
      renderer.displayBufferAsync();
      if (periodicRefreshEnabled) {
        pagesUntilFullRefresh--;
      }
    }
    if (tracePageTurn) {
      INX_SERIAL.printf("[%lu] [PAGE-TIMING] id=%lu display-submit=%lu ms total=%lu ms mode=%d\n", millis(),
                        static_cast<unsigned long>(traceId), static_cast<unsigned long>(millis() - displaySubmitStart),
                        static_cast<unsigned long>(millis() - traceStart), refreshMode);
    }
  };

  if (internalLinkBackActive_) {
    ScreenComponents::drawReaderLinkBackButton(renderer);
  } else {
    ScreenComponents::resetPageHeaderBackButton();
  }

  bool combinedQualityPage = false;
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
  if (nativeTextAa && bwStored && (displayWithQualityPass || mediumImageGrayscale)) {
    combinedQualityPage = renderCombinedQualityPage(page, fontId, headerFontId, orientedMarginLeft, orientedMarginTop,
                                                    highQuality);
  }
#endif
  if (combinedQualityPage) {
    pagesUntilFullRefresh = periodicRefreshPages;
  } else if (skipBasePageRefresh || skipPiccoBasePageRefresh) {
    INX_SERIAL.printf("[%lu] [HQ-WINDOW] skipping Sticky/Murphy full page refresh\n", millis());
  } else if (combineTextAaBase) {
    renderer.displayGrayscaleBase(HalDisplay::FAST_REFRESH);
  } else {
    displayPageBuffer();
  }

  if (combinedQualityPage) {
    // The full native page already contains AA text, images and stored marks.
  } else if (highQuality && bwStored) {
    if (textAa) {
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
      if (nativeTextAa && renderer.copyStoredBwToFramebuffer() && renderer.beginGrayscale16(true)) {
        bookTextGuard.setEnabled(false);
        page->render(renderer, fontId, headerFontId, orientedMarginLeft, orientedMarginTop, /*skipImages=*/true,
                     ImageRenderMode::OneBit);
        bookTextGuard.setEnabled(true);
        renderer.commitGrayscale16Text(pageHasImages ? 0 : READER_SETTINGS.textAaAnimation, !lastPageTurnForward_,
                                       READER_SETTINGS.textAaAnimationSpeed);
        renderer.restoreBwBuffer();
      } else
#endif
      {
        renderer.renderGrayscalePasses(/*quality=*/false, /*preserveText=*/true, [&] {
          renderer.clearScreen(0x00);
          bookTextGuard.setEnabled(false);
          page->render(renderer, fontId, headerFontId, orientedMarginLeft, orientedMarginTop, /*skipImages=*/true,
                       ImageRenderMode::OneBit);
          bookTextGuard.setEnabled(true);
        });
      }
    }
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
#endif
    const bool metalioUltraQuality =
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
        bookSettings.readerImageGrayscale == SystemSetting::READER_IMAGE_ULTRA;
#else
        false;
#endif
    INX_SERIAL.printf("[%lu] [EPUB][IMAGE-QUALITY] value=%u high=%d ultra=%d window=%d fast=%d\n", millis(),
                      static_cast<unsigned>(bookSettings.readerImageGrayscale), highQuality ? 1 : 0,
                      metalioUltraQuality ? 1 : 0, useWindowedQuality ? 1 : 0,
                      readerImageUsesFastQuality(bookSettings.readerImageGrayscale) ? 1 : 0);
    const bool metalioNativeQuality =
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
        useWindowedQuality && metalioUltraQuality &&
        page->renderNativeQualityImages(renderer, fontId, orientedMarginLeft, orientedMarginTop,
                                        /*onlyGrayscale=*/true,
                                        /*fastQuality=*/false);
#else
        false;
#endif
    if (!metalioNativeQuality) {
      INX_SERIAL.printf("[%lu] [EPUB][IMAGE-QUALITY] native route unavailable; using generic grayscale fallback\n",
                        millis());
      ImageRender::displayGrayscale(
          renderer, /*quality=*/true, /*preserveText=*/true,
          [&] {
            renderer.copyStoredBwToFramebuffer();
#if !FREEINK_DEVICE_PICCO && !FREEINK_DEVICE_EEGO_A4 && !FREEINK_DEVICE_METALIO_EINK4_PLUS
            renderer.invertScreen();
#endif
            page->fillImageRects(renderer, orientedMarginLeft, orientedMarginTop, false, /*onlyGrayscale=*/true);
            page->renderImages(renderer, fontId, orientedMarginLeft, orientedMarginTop, imageMode, /*quality=*/true,
                               /*onlyGrayscale=*/true,
                               /*fastQuality=*/readerImageUsesFastQuality(bookSettings.readerImageGrayscale));
          },
          readerImageUsesFastQuality(bookSettings.readerImageGrayscale), useWindowedQuality ? &imageRegion : nullptr);
    } else {
      renderer.restoreBwBuffer();
    }
  } else if (needsTextAntiAliasPass && bwStored && !mediumImageGrayscale) {
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
    if (nativeTextAa) {
      if (!combineTextAaBase) {
        renderer.waitRefreshComplete();
        renderer.syncWriteBufferFromActive();
      }
    }
    if (nativeTextAa && renderer.copyStoredBwToFramebuffer() && renderer.beginGrayscale16(true)) {
      bookTextGuard.setEnabled(false);
      page->render(renderer, fontId, headerFontId, orientedMarginLeft, orientedMarginTop, /*skipImages=*/true,
                   ImageRenderMode::OneBit);
      bookTextGuard.setEnabled(true);
      renderer.commitGrayscale16Text(pageHasImages ? 0 : READER_SETTINGS.textAaAnimation, !lastPageTurnForward_,
                                     READER_SETTINGS.textAaAnimationSpeed);
      renderer.restoreBwBuffer();
    } else
#endif
    {
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
      renderer.setTextAaAnimation(false);
#endif
      renderer.renderGrayscalePasses(/*quality=*/false, /*preserveText=*/true, [&] {
        renderer.clearScreen(0x00);
        bookTextGuard.setEnabled(false);
        page->render(renderer, fontId, headerFontId, orientedMarginLeft, orientedMarginTop, /*skipImages=*/true,
                     ImageRenderMode::OneBit);
        bookTextGuard.setEnabled(true);
      });
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
      renderer.setTextAaAnimation(false);
#endif
    }
  } else if (mediumImageGrayscale || (needsTextAntiAliasPass && bwStored)) {
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
    const uint8_t aaMode = READER_SETTINGS.textAaAnimation == 0 ? 3 : READER_SETTINGS.textAaAnimation;
    renderer.setTextAaAnimation(needsTextAntiAliasPass ? aaMode : 0, !lastPageTurnForward_);
#endif
    ImageRender::displayGrayscale(renderer, /*quality=*/false, /*preserveText=*/bwStored, [&] {
      renderer.clearScreen(0x00);
      if (needsTextAntiAliasPass && bwStored) {
        bookTextGuard.setEnabled(false);
        page->render(renderer, fontId, headerFontId, orientedMarginLeft, orientedMarginTop, /*skipImages=*/true,
                     ImageRenderMode::OneBit);
        bookTextGuard.setEnabled(true);
      }
      if (mediumImageGrayscale) {
        page->renderImages(renderer, fontId, orientedMarginLeft, orientedMarginTop, imageMode);
      }
    });
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
    renderer.setTextAaAnimation(false);
#endif

  } else if (bwStored) {
    renderer.restoreBwBuffer();
  }

  lastPageHadImages = pageHasImages;
  lastPageHadLargeImage = pageHasLargeImage && !deferSlowImages;
  lastPageHadHighQualityImage = highQuality && !deferSlowImages;

  if (annUi_.isActive()) {
    annUi_.drawUiOverlay(*this);
  } else if (dictUi_.isActive()) {
    dictUi_.drawUiOverlay(*this);
  } else if (footnoteBody_.isActive()) {
    footnoteBody_.drawUiOverlay(*this);
  } else {
    if (highQuality && bwStored && !combinedQualityPage) {
      renderer.clearScreen();
      bookTextGuard.setEnabled(false);
      page->render(renderer, fontId, headerFontId, orientedMarginLeft, orientedMarginTop, /*skipImages=*/true,
                   ImageRenderMode::OneBit, /*skipOnlyGrayscaleImages=*/true);
      bookTextGuard.setEnabled(true);
      ReadingGuideLines::render(renderer, *page, bookSettings.readingGuideLinesEnabled, orientedMarginTop,
                                orientedMarginRight, orientedMarginBottom, orientedMarginLeft, fontId);
      renderStatusBar(orientedMarginRight, orientedMarginBottom, orientedMarginLeft);
      if (isCurrentPageBookmarked()) {
        drawBookmarkIndicator();
      }
      if (currentPageNote()) {
        drawPageNoteIndicator();
      }

      page->fillImageRects(renderer, orientedMarginLeft, orientedMarginTop, false, /*onlyGrayscale=*/true);
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
      if (textAa) {
        INX_SERIAL.printf("[%lu] [EPUB][IMAGE-QUALITY] skip post-cleanup: Metalio Gray16 text-AA active\n", millis());
      } else {
        renderer.cleanupGrayscaleWithFrameBuffer();
      }
#else
      renderer.cleanupGrayscaleWithFrameBuffer();
#endif
    }

    if (!annUi_.storedRanges().empty() && !combinedQualityPage) {
      renderer.syncWriteBufferFromActive();
      annUi_.drawStoredOverlay(*this);
    }
  }

  if (searchNavigationActive_) {
    ScreenComponents::drawReaderSearchButtons(renderer);
  } else {
    ScreenComponents::resetReaderSearchButtons();
  }
  if ((searchNavigationActive_ || !annUi_.storedRanges().empty()) && !combinedQualityPage) {
    renderer.displayBuffer(HalDisplay::FAST_REFRESH);
  }

  if (deferSlowImages) {
    scheduleDeferredSlowImages();
  }
}

/**
 * @brief Renders the status bar with configurable sections
 * @param orientedMarginRight Right margin
 * @param orientedMarginBottom Bottom margin
 * @param orientedMarginLeft Left margin
 */
void EpubActivity::renderStatusBar(const int orientedMarginRight, const int orientedMarginBottom,
                                   const int orientedMarginLeft) const {
  if (statusBar && section) {
    statusBar->render(section.get(), currentSpineIndex, orientedMarginRight, orientedMarginBottom, orientedMarginLeft);
  }
}

/**
 * @brief Adds a bookmark at the current position
 */
void EpubActivity::addBookmark() {
  if (!epub || !section) return;
  isBookmarking = true;

  const auto result = bookmarks_.toggle(
      static_cast<uint16_t>(currentSpineIndex), static_cast<uint16_t>(section->currentPage),
      static_cast<uint16_t>(section->pageCount), getCurrentChapterTitle(), static_cast<uint32_t>(time(nullptr)));
  if (result == EpubBookmarks::ToggleResult::Full) {
    readerPopup("Maximum bookmarks reached");
    return;
  }
  if (result == EpubBookmarks::ToggleResult::Unchanged) return;

  bookmarks_.save(*epub);
  showBookmarkIndicator = result == EpubBookmarks::ToggleResult::Added;
  updateRequired = true;
}

/**
 * @brief Removes a bookmark at the specified index
 * @param index Index of the bookmark to remove
 */
void EpubActivity::removeBookmark(int index) {
  if (epub && index >= 0) {
    bookmarks_.remove(*epub, static_cast<size_t>(index));
  }
}

/**
 * @brief Checks if the current page is bookmarked
 * @return true if bookmarked, false otherwise
 */
bool EpubActivity::isCurrentPageBookmarked() const {
  if (!section) return false;
  return bookmarks_.contains(static_cast<uint16_t>(currentSpineIndex), static_cast<uint16_t>(section->currentPage));
}

/**
 * @brief Navigates to a bookmarked position
 * @param index Index of the bookmark to navigate to
 */
void EpubActivity::goToBookmark(int index) {
  if (index >= 0) {
    const EpubBookmark* bookmark = bookmarks_.at(static_cast<size_t>(index));
    if (!bookmark) return;

    if (currentSpineIndex != bookmark->spineIndex) {
      currentSpineIndex = bookmark->spineIndex;
      nextPageNumber = bookmark->pageNumber;
      stopInitialSectionBuild();
      section.reset();
    } else if (section) {
      section->currentPage = bookmark->pageNumber;
    }

    updateRequired = true;
  }
}

/**
 * @brief Gets the title of the current chapter
 * @return Chapter title string
 */
std::string EpubActivity::getCurrentChapterTitle() const {
  int tocIndex = epub->getTocIndexForSpineIndex(currentSpineIndex);
  if (tocIndex != -1) {
    return epub->getTocItem(tocIndex).title;
  }
  return "Chapter " + std::to_string(currentSpineIndex + 1);
}

/**
 * @brief Draws a bookmark indicator on the current page
 */
void EpubActivity::drawBookmarkIndicator() {
  const int bookmarkWidth = 15;
  const int bookmarkHeight = 25;
  const int bookmarkX = renderer.getScreenWidth() - bookmarkWidth - 15;
  const int bookmarkY = 15;
  const int notchDepth = bookmarkHeight / 4;
  const int centerX = bookmarkX + bookmarkWidth / 2;

  const int xPoints[5] = {bookmarkX, bookmarkX + bookmarkWidth, bookmarkX + bookmarkWidth, centerX, bookmarkX};
  const int yPoints[5] = {bookmarkY, bookmarkY, bookmarkY + bookmarkHeight, bookmarkY + bookmarkHeight - notchDepth,
                          bookmarkY + bookmarkHeight};

  renderer.polygon.render(xPoints, yPoints, 5, true, true);
}

/**
 * @brief Loads book settings from file
 */
void EpubActivity::loadBookSettings() {
  if (epub) {
    FontManager::scanSDFonts("/fonts");
    bool loaded = bookSettings.loadFromFile(epub->getCachePath());
    if (!loaded) {
      READER_PRESETS.applyToBook(READER_PRESETS.defaultPresetIndex(), bookSettings);
      bookSettings.darkMode = SETTINGS.darkMode ? 1 : 0;
    } else if (bookSettings.readerPresetIndex == 0) {
      READER_PRESETS.applyToBook(0, bookSettings);
    } else {
      syncSettingsFromGlobalIfNeeded();
    }

    LanguageManager::setBookLanguage("");
    renderer.setDarkMode(bookSettings.darkMode != 0);
    pagesUntilFullRefresh = refreshFrequencyPages();
  }
}

int EpubActivity::refreshFrequencyPages() const { return READER_SETTINGS.getRefreshFrequency(); }

/**
 * @brief Saves book settings to file
 */
void EpubActivity::saveBookSettings() {
  std::string cachePath = epub->getCachePath();
  if (cachePath.empty()) {
    return;
  }

  const std::string settingsPath = cachePath + "/settings.bin";
  if (!bookSettings.useCustomSettings) {
    if (SdMan.exists(settingsPath.c_str())) {
      SdMan.remove(settingsPath.c_str());
    }
    saveReaderTouchSetting();
    return;
  }

  bookSettings.saveToFile(cachePath);
  saveReaderTouchSetting();
}

void EpubActivity::loadReaderTouchSetting() {
  readerTouchEnabled_ = true;
  if (!epub) {
    return;
  }

  const std::string touchPath = epub->getCachePath() + "/reader_touch.bin";
  FsFile file;
  if (!SdMan.exists(touchPath.c_str())) {
    return;
  }
  if (!SdMan.openFileForRead("BTOUCH", touchPath.c_str(), file)) {
    return;
  }

  uint8_t enabled = 1;
  if (file.read(&enabled, sizeof(enabled)) == sizeof(enabled)) {
    readerTouchEnabled_ = enabled != 0;
  }
  file.close();
}

void EpubActivity::saveReaderTouchSetting() {
  if (!epub) {
    return;
  }

  const std::string touchPath = epub->getCachePath() + "/reader_touch.bin";
  if (readerTouchEnabled_) {
    if (SdMan.exists(touchPath.c_str())) {
      SdMan.remove(touchPath.c_str());
    }
    return;
  }

  FsFile file;
  if (!SdMan.openFileForWrite("BTOUCH", touchPath.c_str(), file)) {
    return;
  }

  const uint8_t disabled = 0;
  file.write(&disabled, sizeof(disabled));
  file.close();
}

/**
 * @brief Applies current book settings and rebuilds affected sections
 */
void EpubActivity::applyBookSettings() {
  int currentPage = 0;
  int currentSpine = currentSpineIndex;
  const BookSettings rollbackSettings = hasSettingsDrawerSnapshot_ ? settingsDrawerSnapshot_ : bookSettings;

  if (section) {
    currentPage = section->currentPage;
    cachedChapterTotalPageCount = section->pageCount;
    cachedSpineIndex = currentSpine;
  } else {
    currentPage = nextPageNumber;
    cachedChapterTotalPageCount = 0;
  }

  if (!epub) {
    return;
  }

  syncSettingsFromGlobalIfNeeded();
  renderer.setDarkMode(bookSettings.darkMode != 0);
  setupOrientation();

  bookSettings.normalize();
  pagesUntilFullRefresh = refreshFrequencyPages();

  LanguageManager::setBookLanguage("");
  const int targetFontId = bookSettings.getReaderFontId();
  if (!FontManager::ensureReaderLayoutFonts(targetFontId, renderer)) {
    bookSettings = rollbackSettings;
    bookSettings.normalize();
    LanguageManager::setBookLanguage("");
    renderer.setDarkMode(bookSettings.darkMode != 0);
    setupOrientation();
    bookLayoutAppliedOrientation_ = bookSettings.orientation;
    saveBookSettings();
    hasSettingsDrawerSnapshot_ = false;
    readerPopup("Font load failed");
    updateRequired = true;
    return;
  }
  ViewportInfo info = calculateViewport();

  const int totalSpineItems = epub->getSpineItemsCount();
  if (totalSpineItems <= 0 || currentSpine < 0 || currentSpine >= totalSpineItems) {
    return;
  }

  stopNextChapterPrefetch();
  stopInitialSectionBuild();
  section.reset();
  currentSpineIndex = currentSpine;
  nextPageNumber = currentPage;
  progressiveResumePage_ = currentPage > 0 ? currentPage : -1;
  if (startInitialSectionBuild(info, 1, true)) {
    bookLayoutAppliedOrientation_ = bookSettings.orientation;
    statusBarLayout_.markApplied(bookSettings);
    suppressNextSectionLoadProgress_ = false;
    hasSettingsDrawerSnapshot_ = false;
    updateRequired = true;
    INX_SERIAL.printf("[%lu] [OPEN-TIME] settings rebuilt in PSRAM spine=%d page=%d available=%u\n", millis(),
                      currentSpine, currentPage, section ? static_cast<unsigned>(section->pageCount) : 0);
    return;
  }
  INX_SERIAL.printf("[%lu] [OPEN-TIME] PSRAM settings rebuild failed; using disk rebuild\n", millis());

  bool layoutBuildOk = true;
  auto layout = loadingProgressShow(LanguageManager::translateText("Updating"), 20);
  vTaskDelay(pdMS_TO_TICKS(50));
  if (!buildSection(currentSpine, info, false, true)) {
    layoutBuildOk = false;
  } else {
    ScreenComponents::LoadingProgress::setProgress(renderer, layout, 100);
  }

  if (!layoutBuildOk) {
    bookSettings = rollbackSettings;
    bookSettings.normalize();
    renderer.setDarkMode(bookSettings.darkMode != 0);
    setupOrientation();
    const int rollbackFontId = bookSettings.getReaderFontId();
    (void)FontManager::ensureReaderLayoutFonts(rollbackFontId, renderer);
    ViewportInfo rollbackInfo = calculateViewport();
    buildSection(currentSpine, rollbackInfo, false, true);

    currentSpineIndex = currentSpine;
    nextPageNumber = currentPage;
    stopInitialSectionBuild();
    section.reset();

    bookLayoutAppliedOrientation_ = bookSettings.orientation;
    statusBarLayout_.markApplied(bookSettings);
    suppressNextSectionLoadProgress_ = true;
    hasSettingsDrawerSnapshot_ = false;
    saveBookSettings();
    readerPopup(LanguageManager::translateText("Error updating layout"));
    updateRequired = true;
    return;
  }

  currentSpineIndex = currentSpine;
  nextPageNumber = currentPage;

  stopInitialSectionBuild();
  section.reset();

  bookLayoutAppliedOrientation_ = bookSettings.orientation;
  statusBarLayout_.markApplied(bookSettings);
  suppressNextSectionLoadProgress_ = true;
  hasSettingsDrawerSnapshot_ = false;
  updateRequired = true;
}

/**
 * @brief Initializes reading statistics
 */
void EpubActivity::initStats() {
  if (SETTINGS.disableStatistics == 0 && epub) {
    readingStats_.init(*epub, section.get(), currentSpineIndex);
  }
}

void EpubActivity::maybeCommitReadingSessionCount() {
  if (SETTINGS.disableStatistics == 0 && epub) {
    readingStats_.maybeCommitSession(*epub);
  }
}

void EpubActivity::startPageTimer() {
  if (SETTINGS.disableStatistics == 0) readingStats_.startPageTimer();
}

void EpubActivity::pauseReadingStats() {
  if (SETTINGS.disableStatistics == 0 && epub) {
    readingStats_.pausePageTimer(*epub, section.get(), currentSpineIndex);
  }
}

void EpubActivity::endPageTimer() {
  if (SETTINGS.disableStatistics == 0 && epub) {
    readingStats_.endPageTimer(*epub, section.get(), currentSpineIndex);
  }
}

void EpubActivity::saveBookStats() {
  if (SETTINGS.disableStatistics == 0 && epub) {
    readingStats_.save(*epub);
  }
}

void EpubActivity::displayBookStats() {
  if (SETTINGS.disableStatistics == 0 && epub) {
    readingStats_.display(renderer, *epub);
  }
}

void EpubActivity::onContentViewportChanged() {
  if (subActivity) {
    subActivity->onContentViewportChanged();
    return;
  }
  invalidatePreparedPage();
  stopNextChapterPrefetch();
  if (section) nextPageNumber = section->currentPage;
  stopInitialSectionBuild();
  section.reset();
  suppressNextSectionLoadProgress_ = true;
  updateRequired = true;
}
