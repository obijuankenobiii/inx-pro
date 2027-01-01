#include "EpubNavigation.h"

#include <Arduino.h>
#include <Epub.h>
#include <Epub/Section.h>
#include <esp_task_wdt.h>

#include <algorithm>
#include <cctype>

#include "EpubActivity.h"
#include "KOReaderSyncActivity.h"
#include "ProgressMapper.h"
#include "TocSidebar.h"
#include "system/FontManager.h"

EpubNavigation::EpubNavigation(EpubActivity& activity) : activity_(activity) {}

EpubNavigation::~EpubNavigation() = default;

bool EpubNavigation::isTocOpen() const { return tocSidebar_ && tocSidebar_->isVisible(); }

bool EpubNavigation::handleInput(MappedInputManager& input) {
  if (!isTocOpen()) {
    return false;
  }

  tocSidebar_->handleInput(input);
  return true;
}

void EpubNavigation::render() {
  if (isTocOpen()) {
    tocSidebar_->render();
  }
}

void EpubNavigation::reset() {
  if (tocSidebar_) {
    tocSidebar_->hide();
    tocSidebar_.reset();
  }
}

void EpubNavigation::openTableOfContents() {
  if (!activity_.epub) {
    return;
  }

  INX_SERIAL.printf("[%lu] [EPUB-TOC][OPEN] path=%s spine=%d toc=%d loaded=%d current_spine=%d page=%d "
                    "mode=%d dark=%d image=%d busy=%d\n",
                    millis(), activity_.epub->getPath().c_str(), activity_.epub->getSpineItemsCount(),
                    activity_.epub->getTocItemsCount(), activity_.epub->isLoaded() ? 1 : 0,
                    activity_.currentSpineIndex, activity_.section ? activity_.section->currentPage : -1,
                    static_cast<int>(activity_.renderer.getRenderMode()), activity_.renderer.isDarkMode() ? 1 : 0,
                    activity_.renderer.isImageRendering() ? 1 : 0, activity_.renderer.isRefreshBusy() ? 1 : 0);

  if (!tocSidebar_) {
    tocSidebar_ = std::make_unique<TocSidebar>(
        activity_.renderer, [this](const int spineIndex, const int pageNumber) {
          activity_.nextPageNumber = pageNumber;
          onTocChapterSelected(spineIndex);
        },
        [this]() { onDrawerDismissed(); }, [this]() { onKoreaderSyncRequested(); },
        [this](const std::string& query, std::vector<TocSidebar::SearchResult>& results) {
          if (!activity_.epub) return;
          std::string needle = query;
          std::transform(needle.begin(), needle.end(), needle.begin(),
                         [](const unsigned char c) { return static_cast<char>(std::tolower(c)); });
          for (int spine = 0; spine < activity_.epub->getSpineItemsCount(); ++spine) {
            if (spine == activity_.currentSpineIndex && activity_.section) {
              const int savedPage = activity_.section->currentPage;
              const int pages = activity_.section->reportedPageCount();
              for (int page = 0; page < pages; ++page) {
                activity_.section->currentPage = page;
                Page* activePage = activity_.section->loadPageFromSectionFile();
                if (!activePage) continue;
                std::string text = activePage->extractPlainText(8192);
                std::transform(text.begin(), text.end(), text.begin(),
                               [](const unsigned char c) { return static_cast<char>(std::tolower(c)); });
                if (text.find(needle) == std::string::npos) continue;
                TocSidebar::SearchResult result;
                result.spineIndex = spine;
                result.pageNumber = page;
                result.label = "Page " + std::to_string(page + 1);
                results.push_back(std::move(result));
              }
              activity_.section->currentPage = savedPage;
              continue;
            }
            Section cachedSection(activity_.epub->getCachePath(), spine, activity_.renderer);
            if (!cachedSection.loadSectionFileForPreview()) continue;
            const int pages = cachedSection.reportedPageCount();
            for (int page = 0; page < pages; ++page) {
              std::unique_ptr<Page> cached = Section::loadCachedPage(activity_.epub->getCachePath(), spine, page);
              if (!cached) continue;
              std::string text = cached->extractPlainText(8192);
              std::string folded = text;
              std::transform(folded.begin(), folded.end(), folded.begin(),
                             [](const unsigned char c) { return static_cast<char>(std::tolower(c)); });
              if (folded.find(needle) == std::string::npos) continue;
              TocSidebar::SearchResult result;
              result.spineIndex = spine;
              result.pageNumber = page;
          result.label = "Page " + std::to_string(page + 1);
              results.push_back(std::move(result));
            }
          }
        },
        [this]() { activity_.readerLoadingPopup(); },
        [this](const std::string& query, const std::vector<TocSidebar::SearchResult>& results) {
          std::vector<std::pair<int, int>> pages;
          pages.reserve(results.size());
          for (const auto& result : results) pages.emplace_back(result.spineIndex, result.pageNumber);
          if (pages.empty()) {



            activity_.renderScreen(true);
            if (tocSidebar_) tocSidebar_->showSearchMessage(query, "No search results");
            return;
          }
          activity_.beginSearchNavigation(query, pages);
        });
  }

  activity_.invalidatePreparedPage();
  activity_.pauseReadingStats();
  activity_.saveBookStats();
  tocSidebar_->show(activity_.epub.get(), activity_.currentSpineIndex, &activity_.bookmarks_,
                    &activity_.annUi_.annotations());
}

void EpubNavigation::onKoreaderSyncRequested() {
  if (!activity_.epub || !activity_.section) {
    return;
  }

  const std::shared_ptr<Epub> sharedEpub(activity_.epub.get(), [](Epub*) {});
  PagePosition localPosition{};
  localPosition.spineIndex = activity_.currentSpineIndex;
  localPosition.pageNumber = activity_.section->currentPage;
  localPosition.totalPages = activity_.section->pageCount;
  const KOReaderPosition localProgress = ProgressMapper::toKOReader(sharedEpub, localPosition);

  activity_.enterNewActivity(new KOReaderSyncActivity(
      activity_.renderer, activity_.mappedInput, sharedEpub, activity_.epub->getPath(),
      activity_.currentSpineIndex, activity_.section->currentPage, activity_.section->pageCount, localProgress,
      activity_.getCurrentChapterTitle(),
      [this]() {
        activity_.exitActivity();
        activity_.updateRequired = true;
        activity_.startPageTimer();
      },
      [this](const int spineIndex, const int pageNumber) {
        activity_.exitActivity();
        activity_.currentSpineIndex = spineIndex;
        activity_.nextPageNumber = pageNumber;
        activity_.section.reset();
        activity_.updateRequired = true;
        activity_.startPageTimer();
      }));
}

void EpubNavigation::generateFullData() {
  if (!activity_.epub) {
    return;
  }

  const ViewportInfo info = activity_.calculateViewport();
  const int totalSpines = activity_.epub->getSpineItemsCount();
  ScreenComponents::LoadingProgressLayout layout{};
  bool haveLayout = false;

  for (int spine = 0; spine < totalSpines; ++spine) {
    esp_task_wdt_reset();
    const int percent = totalSpines > 0 ? ((spine + 1) * 100) / totalSpines : 100;
    if (!haveLayout || (spine % 2 == 0) || spine + 1 == totalSpines) {
      layout = activity_.loadingProgressShow("Generating book data", percent);
      haveLayout = true;
    } else {
      ScreenComponents::LoadingProgress::setProgress(activity_.renderer, layout, percent);
    }
    activity_.buildSection(spine, info, false);
    vTaskDelay(pdMS_TO_TICKS(50));
  }

  if (haveLayout) {
    activity_.loadingProgressShow("Book data ready", 100);
    vTaskDelay(pdMS_TO_TICKS(900));
  }
  activity_.updateRequired = true;
  activity_.startPageTimer();
}

void EpubNavigation::regenerateThumbnail() {
  if (!activity_.epub) {
    return;
  }

  activity_.readerPopup("Regenerating thumbnail...");
  vTaskDelay(pdMS_TO_TICKS(150));
  SdMan.remove(activity_.epub->getThumbBmpPath().c_str());
  SdMan.remove(activity_.epub->getThumbJpegPath().c_str());
  SdMan.remove(activity_.epub->getThumbPngPath().c_str());
  SdMan.remove(activity_.epub->getSmallThumbBmpPath().c_str());

  bool ok = false;
  EpubActivity* const activity = &activity_;
  FontManager::withSdFontsReleasedForHeapIntensiveWork(
      activity_.bookSettings.getReaderFontId(), [activity, &ok]() { ok = activity->epub->generateThumbBmp(); });
  activity_.readerPopup(ok ? "Thumbnail updated" : "Thumbnail failed");
  activity_.renderer.displayBuffer();
  vTaskDelay(pdMS_TO_TICKS(ok ? 800 : 1200));
  activity_.updateRequired = true;
  activity_.startPageTimer();
}

void EpubNavigation::onDrawerDismissed() {


  if (!tocSidebar_ || !tocSidebar_->lastDismissalRestoredFrame()) {
    activity_.updateRequired = true;
  }
  activity_.startPageTimer();
}

void EpubNavigation::onTocChapterSelected(const int spineIndex) {
  if (!activity_.epub || spineIndex < 0 || spineIndex >= activity_.epub->getSpineItemsCount()) {
    return;
  }

  const int previousSpineIndex = activity_.currentSpineIndex;
  const int previousPageNumber = activity_.section ? activity_.section->currentPage : activity_.nextPageNumber;
  // A TOC jump changes the active section immediately. Stop the background
  // next-chapter reader first so it cannot race the selected chapter's build.
  activity_.stopNextChapterPrefetch(true);
  activity_.stopInitialSectionBuild();
  activity_.currentSpineIndex = spineIndex;
  activity_.nextPageNumber = 0;
  activity_.section.reset();
  activity_.invalidatePreparedPage();




  const bool started = activity_.startInitialSectionBuild(activity_.calculateViewport(), 1, true);
  if (!started || !activity_.section) {
    INX_SERIAL.printf("[%lu] [EPUB-TOC] chapter unavailable spine=%d; restoring spine=%d page=%d\n", millis(),
                      spineIndex, previousSpineIndex, previousPageNumber + 1);
    activity_.currentSpineIndex = previousSpineIndex;
    activity_.nextPageNumber = previousPageNumber;
    activity_.section.reset();
    activity_.loadCurrentSection(false);
    activity_.readerPopup("Chapter unavailable");
    activity_.updateRequired = true;
    activity_.startPageTimer();
    return;
  }
  if (started) {
    INX_SERIAL.printf("[%lu] [EPUB-TOC] first page ready spine=%d; background pump deferred\n", millis(), spineIndex);
  }
  activity_.updateRequired = true;
  activity_.startPageTimer();
  INX_SERIAL.printf("[%lu] [EPUB-TOC] navigate spine=%d page=0\n", millis(), spineIndex);
}
