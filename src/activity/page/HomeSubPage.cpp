#include "HomeSubPage.h"

#include <Arduino.h>
#include <Epub/BookMetadataCache.h>
#include <GfxRenderer.h>
#include <SDCardManager.h>

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <functional>
#include <string>
#include <utility>
#include <vector>

#include "activity/reader/Epub/EpubAnnotationStorage.h"
#include "activity/reader/Epub/EpubBookmarks.h"
#include "activity/reader/Epub/GeminiTranscription.h"
#include "components/home/Preview.h"
#include "components/global/Button.h"
#include "images/Close.h"
#include "images/ArrowLeft.h"
#include "images/LibraryFilterRight.h"
#include "images/Refresh.h"
#include "images/Trash.h"
#include "activity/util/KeyboardEntryActivity.h"
#include "activity/settings/DictionaryPickerActivity.h"
#include "activity/settings/SettingsListLayout.h"
#include "dictionary/StarDictLookup.h"
#include "state/BookState.h"
#include "state/EpubNotesIndex.h"
#include "state/RecentBooks.h"
#include "state/ReaderSetting.h"
#include "state/SavedDictionaryWords.h"
#include "system/Fonts.h"
#include "system/LanguageManager.h"
#include "system/MappedInputManager.h"
#include "system/UiLayout.h"

extern void openReaderFromCallback(const std::string& path, std::function<void()> returnToCaller);
extern void openReaderFromCallback(const std::string& path, std::function<void()> returnToCaller, int spineIndex,
                                   int pageNumber);
extern void onGoToHome();
extern void openDictionaryLookupKeyboard();

namespace {

const char* label(const HomeSubPage::Section section) {
  switch (section) {
    case HomeSubPage::Section::Bookmarks:
      return "Bookmarks";
    case HomeSubPage::Section::Highlights:
      return "Highlights";
    case HomeSubPage::Section::Favorites:
      return "Favorites";
    case HomeSubPage::Section::Dictionary:
      return "Dictionary";
    case HomeSubPage::Section::Description:
      return "Description";
  }
  return "";
}

const char* emptyState(const HomeSubPage::Section section) {
  switch (section) {
    case HomeSubPage::Section::Bookmarks:
      return "No bookmarks yet";
    case HomeSubPage::Section::Highlights:
      return "No highlights yet";
    case HomeSubPage::Section::Favorites:
      return "No favorites yet";
    case HomeSubPage::Section::Dictionary:
      return "No saved words yet";
    case HomeSubPage::Section::Description:
      return "No description available";
  }
  return "";
}

constexpr int contentTop = 80;
constexpr int contentBottom = UiLayout::PAGE_INSET;
constexpr int bookGroupHeaderHeight = 42;
constexpr int deleteSize = 40;
constexpr int deleteHitPadding = 15;
constexpr int dictionaryLookupButtonGap = 12;
constexpr int listSubtitleGap = 4;
constexpr int openPageIconSize = 40;
constexpr int openPageActionPadding = 15;
constexpr int openPageActionSize = openPageIconSize + openPageActionPadding * 2;
constexpr char indexMagic[] = "NIDX";
constexpr uint8_t indexVersion = 1;
constexpr uint32_t maxIndexedRows = 50000;

const char* indexedPath(const HomeSubPage::Section section) {
  return section == HomeSubPage::Section::Bookmarks ? EpubNotesIndex::kBookmarksIndexPath
                                                     : EpubNotesIndex::kHighlightsIndexPath;
}

int bookListRowHeight(const GfxRenderer& renderer) {
  const int titleFont = systemFontId();
  const int subtitleFont = systemFontIdForPointSize(8);
  const int contentHeight = renderer.text.getLineHeight(titleFont) + listSubtitleGap +
                            renderer.text.getLineHeight(subtitleFont);
  const int topPadding = std::max(0, UiLayout::PAGE_INSET - renderer.text.getFontTopInset(titleFont));
  const int bottomPadding = std::max(0, UiLayout::PAGE_INSET - renderer.text.getGlyphBottomInset(subtitleFont, 'g'));
  return contentHeight + topPadding + bottomPadding;
}

void renderNotesLoadingIndicator(const GfxRenderer& renderer) {
  constexpr int radius = 12;
  constexpr int gap = 18;
  const int centerY = renderer.getScreenHeight() / 2;
  const int centerX = renderer.getScreenWidth() / 2;
  const int offset = radius * 2 + gap;
  const int whiteX = centerX - offset;
  const int grayX = centerX;
  const int blackX = centerX + offset;
  renderer.circle.render(whiteX, centerY, radius, true);
  renderer.circle.render(whiteX, centerY, radius - 2, false);
  for (int dy = -radius; dy <= radius; ++dy) {
    for (int dx = -radius; dx <= radius; ++dx) {
      if (dx * dx + dy * dy <= radius * radius) {
        renderer.drawPixel(grayX + dx, centerY + dy, ((dx + dy) & 1) == 0);
      }
    }
  }
  renderer.circle.render(blackX, centerY, radius, true);
}

ButtonBounds openPageActionBounds(const GfxRenderer& renderer) {
  return {renderer.getScreenWidth() - UiLayout::PAGE_INSET - openPageActionSize,
          renderer.getScreenHeight() - UiLayout::PAGE_INSET - openPageActionSize, openPageActionSize,
          openPageActionSize};
}

bool writeIndexString(FsFile& file, const std::string& value) {
  const uint32_t length = static_cast<uint32_t>(value.size());
  return file.write(&length, sizeof(length)) == sizeof(length) &&
         (length == 0 || file.write(value.data(), length) == length);
}

bool readIndexString(FsFile& file, std::string& value) {
  uint32_t length = 0;
  if (file.read(&length, sizeof(length)) != sizeof(length) || length > 1024 * 1024) return false;
  value.clear();
  if (length == 0) return true;
  std::vector<char> buffer(static_cast<size_t>(length));
  if (file.read(buffer.data(), length) != length) return false;
  value.assign(buffer.data(), length);
  return true;
}

ButtonBounds dictionaryLookupButtonBounds(const GfxRenderer& renderer) {
  const int font = systemFontId();
  const int width = Button::width(renderer, "Look up", font);
  const int y = renderer.getScreenHeight() - contentBottom - Button::height;
  return {renderer.getScreenWidth() - UiLayout::PAGE_INSET - width, y, width, Button::height};
}

ButtonBounds dictionaryChooseButtonBounds(const GfxRenderer& renderer) {
  const int font = systemFontId();
  const int lookupWidth = Button::width(renderer, "Look up", font);
  const int chooseWidth = Button::width(renderer, "Choose", font);
  const int y = renderer.getScreenHeight() - contentBottom - Button::height;
  const int lookupX = renderer.getScreenWidth() - UiLayout::PAGE_INSET - lookupWidth;
  return {lookupX - dictionaryLookupButtonGap - chooseWidth, y, chooseWidth, Button::height};
}

std::string cachedTitle(const std::string& cachePath) {
  BookMetadataCache metadata(cachePath);
  if (metadata.load() && !metadata.coreMetadata.title.empty()) {
    return metadata.coreMetadata.title;
  }

  for (const RecentBook& book : RECENT_BOOKS.getBooks()) {
    const std::string bookCache =
        book.cachePath.empty() ? "/.metadata/epub/" + std::to_string(std::hash<std::string>{}(book.path))
                               : book.cachePath;
    if (bookCache == cachePath && !book.title.empty()) {
      return book.title;
    }
  }
  return "Untitled book";
}

std::string cachedAuthor(const std::string& cachePath) {
  BookMetadataCache metadata(cachePath);
  if (metadata.load() && !metadata.coreMetadata.author.empty()) {
    return metadata.coreMetadata.author;
  }
  return {};
}

std::string cachePathForBookPath(const std::string& bookPath) {
  return "/.metadata/epub/" + std::to_string(std::hash<std::string>{}(bookPath));
}

std::string metadataCachePathForBook(const RecentBook& book) {
  return book.cachePath.empty() ? cachePathForBookPath(book.path) : book.cachePath;
}

std::string bookPathForCachePath(const std::string& cachePath) {
  for (const RecentBook& book : RECENT_BOOKS.getBooks()) {
    if (book.path.empty()) continue;
    const std::string bookCache = book.cachePath.empty() ? cachePathForBookPath(book.path) : book.cachePath;
    if (bookCache == cachePath) return book.path;
  }

  for (const BookState::Book& book : BOOK_STATE.getAllBooks()) {
    if (!book.path.empty() && cachePathForBookPath(book.path) == cachePath) return book.path;
  }
  return {};
}

std::string bookmarkLabel(const std::string& bookTitle, const EpubBookmark& bookmark) {
  (void)bookTitle;
  char chapterTitle[sizeof(bookmark.chapterTitle) + 1] = {};
  std::memcpy(chapterTitle, bookmark.chapterTitle, sizeof(bookmark.chapterTitle));
  char pageLabel[24] = {};
  std::snprintf(pageLabel, sizeof(pageLabel), " p%d", static_cast<int>(bookmark.pageNumber) + 1);
  if (chapterTitle[0] == '\0') {
    return std::string("Page") + pageLabel;
  }
  return std::string(chapterTitle) + "," + pageLabel;
}

std::string trimText(std::string text) {
  while (!text.empty() && std::isspace(static_cast<unsigned char>(text.front()))) {
    text.erase(text.begin());
  }
  while (!text.empty() && std::isspace(static_cast<unsigned char>(text.back()))) {
    text.pop_back();
  }
  return text;
}

std::string dictionaryDefinitionPreview(const std::string& definition) {
  for (const DefinitionBlock& block : parseHtmlToBlocks(definition)) {
    std::string preview;
    for (const DefinitionTextRun& run : block.runs) {
      preview += run.text;
    }
    std::replace(preview.begin(), preview.end(), '\n', ' ');
    preview = trimText(std::move(preview));
    if (!preview.empty()) return preview;
  }
  return {};
}

}

HomeSubPage::HomeSubPage(GfxRenderer& renderer, MappedInputManager& mappedInput, const Section section,
                         std::function<void()> close, std::string lookupWord, std::string descriptionBookPath,
                         std::string descriptionCachePath)
    : SubPage(label(section), renderer, mappedInput, std::move(close)),
      section(section),
      lookupWord_(std::move(lookupWord)),
      descriptionBookPath_(std::move(descriptionBookPath)),
      descriptionCachePath_(std::move(descriptionCachePath)) {}

const char* HomeSubPage::name() const { return headerName_.empty() ? label(section) : headerName_.c_str(); }

void HomeSubPage::onEnter() {
  SubPage::onEnter();
  selected = -1;
  headerName_.clear();
  selectedBookPath_.clear();
  transcriptionPending_ = false;
  transcriptionLastRefreshMs_ = 0;
  transcriptionDots_ = 1;
  transcriptionError_.clear();
  transcriptionCachePath_.clear();
  transcriptionRecord_ = {};
  dictionarySelected_ = -1;
  dictionaryLines_.clear();
  lookupShowing_ = false;
  lookupLoading_ = false;
  lookupDefinition_.clear();
  lookupLines_.clear();
  lookupScrollLine_ = 0;
  lookupMaxScrollLine_ = 0;
  lookupNextLine_ = 0;
  lookupHasDefinition_ = false;
  lookupAlreadySaved_ = false;
  lookupSaveX_ = -1;
  lookupNextX_ = -1;
  descriptionPage_ = 0;
  descriptionLines_.clear();
  descriptionPages_.clear();
  descriptionAuthor_.clear();
  descriptionBodyTop_ = contentTop;
  descriptionBottom_ = renderer.getScreenHeight() - contentBottom;
  indexBuilding_ = false;
  load();
  if (section == Section::Dictionary && !lookupWord_.empty()) {
    lookupWord_ = trimText(lookupWord_);
    headerName_ = renderer.text.truncate(systemFontIdForPointSize(16), lookupWord_.c_str(),
                                         renderer.getScreenWidth() - 100, EpdFontFamily::BOLD);
    lookupShowing_ = true;
    lookupLoading_ = true;
    updateRequired = true;
  }
}

void HomeSubPage::onExit() {
  // The highlight detail/transcription UI is composed into the page buffer.
  // Erase that buffer before the parent page is shown so the AI controls do
  // not survive as ghost pixels on the next screen.
  if (section == Section::Highlights && (selected >= 0 || transcriptionPending_)) {
    INX_SERIAL.printf("[%lu] [HIGHLIGHTS] clearing transcription UI buffer on exit\n", millis());
    transcriptionPending_ = false;
    renderer.clearBothBuffers();
    renderer.displayBuffer(HalDisplay::FULL_REFRESH);
  }
  if (dictionaryPicker_) {
    dictionaryPicker_->onExit();
    dictionaryPicker_.reset();
  }
  SubPage::onExit();
}

bool HomeSubPage::loadIndexedRows() {
  if (section != Section::Bookmarks && section != Section::Highlights) return false;

  FsFile file = SdMan.open(indexedPath(section), O_READ);
  if (!file) return false;
  char magic[sizeof(indexMagic)] = {};
  uint8_t version = 0;
  uint32_t count = 0;
  const bool headerOk = file.read(magic, sizeof(indexMagic) - 1) == sizeof(indexMagic) - 1 &&
                        file.read(&version, sizeof(version)) == sizeof(version) &&
                        file.read(&count, sizeof(count)) == sizeof(count) &&
                        std::memcmp(magic, indexMagic, sizeof(indexMagic) - 1) == 0 &&
                        version == indexVersion && count <= maxIndexedRows;
  if (!headerOk) {
    file.close();
    return false;
  }

  rows.reserve(static_cast<size_t>(count));
  for (uint32_t index = 0; index < count; ++index) {
    Row row;
    int32_t spine = -1;
    int32_t pageNumber = -1;
    uint8_t flags = 0;
    if (!readIndexString(file, row.label) || !readIndexString(file, row.title) ||
        !readIndexString(file, row.cachePath) || file.read(&spine, sizeof(spine)) != sizeof(spine) ||
        file.read(&pageNumber, sizeof(pageNumber)) != sizeof(pageNumber) ||
        !readIndexString(file, row.bookPath) || file.read(&flags, sizeof(flags)) != sizeof(flags)) {
      rows.clear();
      file.close();
      return false;
    }
    row.spine = spine;
    row.page = pageNumber;
    row.highlight = (flags & 0x01) != 0;
    row.favorite = (flags & 0x02) != 0;
    if (row.highlight) {
      uint16_t values[8] = {};
      if (file.read(&row.annotation.timestamp, sizeof(row.annotation.timestamp)) != sizeof(row.annotation.timestamp) ||
          !readIndexString(file, row.annotation.text) || file.read(values, sizeof(values)) != sizeof(values) ||
          !readIndexString(file, row.annotation.noteAudioPath) || !readIndexString(file, row.annotation.note)) {
        rows.clear();
        file.close();
        return false;
      }
      row.annotation.startSpine = values[0];
      row.annotation.startPage = values[1];
      row.annotation.endSpine = values[2];
      row.annotation.endPage = values[3];
      row.annotation.pageWordLo = values[4];
      row.annotation.pageWordHi = values[5];
      row.annotation.startPageWordLo = values[6];
      row.annotation.startPageWordHi = values[7];
    }
    rows.push_back(std::move(row));
  }
  file.close();
  for (size_t index = 0; index < rows.size(); ++index) {
    rows[index].groupStart = index == 0 || rows[index].cachePath != rows[index - 1].cachePath;
  }
  indexMissing_ = false;
  return true;
}

bool HomeSubPage::writeIndexedRows() const {
  if (section != Section::Bookmarks && section != Section::Highlights) return false;
  if (rows.size() > maxIndexedRows) return false;

  const std::string path = indexedPath(section);
  const std::string temporaryPath = path + ".tmp";
  SdMan.remove(temporaryPath.c_str());
  FsFile file = SdMan.open(temporaryPath.c_str(), O_WRITE | O_CREAT | O_TRUNC);
  if (!file) return false;
  const uint32_t count = static_cast<uint32_t>(rows.size());
  bool written = file.write(indexMagic, sizeof(indexMagic) - 1) == sizeof(indexMagic) - 1 &&
                 file.write(&indexVersion, sizeof(indexVersion)) == sizeof(indexVersion) &&
                 file.write(&count, sizeof(count)) == sizeof(count);
  for (const Row& row : rows) {
    const int32_t spine = row.spine;
    const int32_t pageNumber = row.page;
    const uint8_t flags = static_cast<uint8_t>((row.highlight ? 0x01 : 0) | (row.favorite ? 0x02 : 0));
    written = written && writeIndexString(file, row.label) && writeIndexString(file, row.title) &&
              writeIndexString(file, row.cachePath) && file.write(&spine, sizeof(spine)) == sizeof(spine) &&
              file.write(&pageNumber, sizeof(pageNumber)) == sizeof(pageNumber) &&
              writeIndexString(file, row.bookPath) && file.write(&flags, sizeof(flags)) == sizeof(flags);
    if (!written) break;
    if (row.highlight) {
      const uint16_t values[] = {row.annotation.startSpine, row.annotation.startPage, row.annotation.endSpine,
                                 row.annotation.endPage, row.annotation.pageWordLo, row.annotation.pageWordHi,
                                 row.annotation.startPageWordLo, row.annotation.startPageWordHi};
      written = file.write(&row.annotation.timestamp, sizeof(row.annotation.timestamp)) == sizeof(row.annotation.timestamp) &&
                writeIndexString(file, row.annotation.text) && file.write(values, sizeof(values)) == sizeof(values) &&
                writeIndexString(file, row.annotation.noteAudioPath) && writeIndexString(file, row.annotation.note);
      if (!written) break;
    }
  }
  file.close();
  if (!written) {
    SdMan.remove(temporaryPath.c_str());
    return false;
  }
  SdMan.remove(path.c_str());
  if (!SdMan.rename(temporaryPath.c_str(), path.c_str())) {
    SdMan.remove(temporaryPath.c_str());
    return false;
  }
  return true;
}

void HomeSubPage::rebuildIndex() {
  if (section != Section::Bookmarks && section != Section::Highlights) return;
  rows.clear();
  pages.clear();
  page = 0;
  scanRowsFromStorage();
  indexMissing_ = !writeIndexedRows();
  makePages();
  updateRequired = true;
}

void HomeSubPage::scanRowsFromStorage() {
  FsFile root = SdMan.open("/.metadata/epub");
  if (!root || !root.isDirectory()) {
    if (root) root.close();
    return;
  }
  int scanned = 0;
  char name[96] = {};
  root.rewindDirectory();
  while (true) {
    FsFile entry = root.openNextFile();
    if (!entry) break;
    const bool directory = entry.isDirectory();
    if (directory) entry.getName(name, sizeof(name));
    entry.close();
    if (!directory) continue;
    const std::string cachePath = std::string("/.metadata/epub/") + name;
    if (section == Section::Bookmarks) {
      loadBookmarks(cachePath, cachedTitle(cachePath));
    } else if (section == Section::Highlights && SdMan.exists((cachePath + "/ann").c_str())) {
      loadHighlights(cachePath, cachedTitle(cachePath));
    }
    if ((++scanned & 7) == 0) yield();
  }
  root.close();
  std::stable_sort(rows.begin(), rows.end(), [](const Row& left, const Row& right) {
    if (left.cachePath != right.cachePath) return left.cachePath < right.cachePath;
    if (left.spine != right.spine) return left.spine < right.spine;
    return left.page < right.page;
  });
  for (size_t index = 0; index < rows.size(); ++index) {
    rows[index].groupStart = index == 0 || rows[index].cachePath != rows[index - 1].cachePath;
  }
}

void HomeSubPage::loop() {
  if (dictionaryPicker_) {
    dictionaryPicker_->loop();
    if (dictionaryPickerFinished_) {
      dictionaryPicker_->onExit();
      dictionaryPicker_.reset();
      dictionaryPickerFinished_ = false;
      updateRequired = true;
      renderPage();
    }
    return;
  }



  if (mappedInput.hasTouch() && mappedInput.wasTouchSwipeUp()) {
    dismiss();
    return;
  }

  if (section == Section::Description) {
    if (descriptionInput()) return;
    renderPage();
    return;
  }
  if (lookupShowing_) {
    if (lookupLoading_) {
      renderPage();
      lookupLoading_ = false;
      performDictionaryLookup();
      return;
    }
    if (dictionaryLookupInput()) return;
    renderPage();
    return;
  }
  if (selected >= 0) {
    if (transcriptionPending_) {
      pollNoteTranscription();
      if (transcriptionPending_ && millis() - transcriptionLastRefreshMs_ >= 350) {
        transcriptionLastRefreshMs_ = millis();
        transcriptionDots_ = transcriptionDots_ >= 3 ? 1 : transcriptionDots_ + 1;
        updateRequired = true;
      }
      renderPage();
      return;
    }
    if (contentInput()) return;
    renderPage();
    return;
  }

  if (!selectedBookPath_.empty() && mappedInput.wasPressed(MappedInputManager::Button::Back)) {
    selectedBookPath_.clear();
    page = 0;
    makePages();
    updateRequired = true;
    return;
  }
  if (closeInput()) return;

  if (section == Section::Dictionary && mappedInput.hasTouch()) {
    float tapNx = 0.0f;
    float tapNy = 0.0f;
    if (mappedInput.wasTouchTapInScreen(renderer, tapNx, tapNy)) {
      const int x = static_cast<int>(tapNx * renderer.getScreenWidth());
      const int y = static_cast<int>(tapNy * renderer.getScreenHeight());
      const ButtonBounds lookup = dictionaryLookupButtonBounds(renderer);
      const ButtonBounds choose = dictionaryChooseButtonBounds(renderer);
      if (x >= choose.x && x < choose.x + choose.width && y >= choose.y && y < choose.y + choose.height) {
        openDictionaryPicker();
        return;
      }
      if (x >= lookup.x && x < lookup.x + lookup.width && y >= lookup.y && y < lookup.y + lookup.height) {
        openDictionaryLookupKeyboard();
        return;
      }
      mappedInput.restoreTouchTapInScreen(renderer, tapNx, tapNy);
    }
  }

  if (showsRefreshAction() && mappedInput.hasTouch()) {
    float tapNx = 0.0f;
    float tapNy = 0.0f;
    if (mappedInput.wasTouchTapInScreen(renderer, tapNx, tapNy)) {
      const int x = static_cast<int>(tapNx * renderer.getScreenWidth());
      const int y = static_cast<int>(tapNy * renderer.getScreenHeight());
      const ButtonBounds refresh = openPageActionBounds(renderer);
      if (x >= refresh.x && x < refresh.x + refresh.width && y >= refresh.y && y < refresh.y + refresh.height) {
        indexBuilding_ = true;
        updateRequired = true;
        renderPage();
        rebuildIndex();
        indexBuilding_ = false;
        return;
      }
      mappedInput.restoreTouchTapInScreen(renderer, tapNx, tapNy);
    }
  }

  if (mappedInput.hasTouch() && mappedInput.wasTouchSwipeLeft() && page + 1 < static_cast<int>(pages.size())) {
    ++page;
    updateRequired = true;
  } else if (mappedInput.hasTouch() && mappedInput.wasTouchSwipeRight() && page > 0) {
    --page;
    updateRequired = true;
  } else if (mappedInput.hasTouch()) {
    float tapX = 0.0f;
    float tapY = 0.0f;
    if (mappedInput.wasTouchTapInScreen(renderer, tapX, tapY)) {
      const int x = static_cast<int>(tapX * renderer.getScreenWidth());
      const int y = static_cast<int>(tapY * renderer.getScreenHeight());
      const int start = pages.empty() ? 0 : pages[static_cast<size_t>(page)];
      const int end = page + 1 < static_cast<int>(pages.size()) ? pages[static_cast<size_t>(page + 1)]
                                                                  : static_cast<int>(rows.size());
      int index = -1;
      const bool dictionaryList = section == Section::Dictionary && selectedBookPath_.empty();
      const int currentRowHeight = (showingBookList() || showingFavoriteList() || dictionaryList)
                                       ? bookListRowHeight(renderer)
                                       : SettingsListLayout::kRowHeight;
      int rowY = listTop();
      for (int candidate = start; candidate < end; ++candidate) {
        const Row& candidateRow = rows[static_cast<size_t>(candidate)];
        if (showingBookList() && !candidateRow.groupStart) continue;
        if (!showingBookList() && candidateRow.cachePath != selectedBookPath_) continue;
        if (y >= rowY && y < rowY + currentRowHeight) {
          index = candidate;
          break;
        }
        rowY += currentRowHeight;
      }
      if (index >= start && index < end) {
        const Row& row = rows[static_cast<size_t>(index)];
        if (showingBookList()) {
          selectedBookPath_ = row.cachePath;
          page = 0;
          makePages();
          updateRequired = true;
          return;
        }
        const int deleteX = renderer.getScreenWidth() - UiLayout::PAGE_INSET - deleteSize;
        if (x >= deleteX - deleteHitPadding && x < deleteX + deleteSize + deleteHitPadding) {
          remove(index);
        } else if (row.favorite && !row.bookPath.empty()) {
          openReaderFromCallback(row.bookPath, [] { onGoToHome(); });
        } else {
          selected = index;
          if (section == Section::Dictionary || section == Section::Bookmarks || section == Section::Highlights) {
            headerName_ = renderer.text.truncate(systemFontIdForPointSize(16), row.label.c_str(),
                                                 renderer.getScreenWidth() - 100, EpdFontFamily::BOLD);
            if (section == Section::Bookmarks || section == Section::Highlights) {
              headerName_ = renderer.text.truncate(systemFontIdForPointSize(16), row.title.c_str(),
                                                   renderer.getScreenWidth() - 100, EpdFontFamily::BOLD);
            }
          }
          updateRequired = true;
        }
      }
    }
  }
  renderPage();
}

void HomeSubPage::load() {
  rows.clear();
  pages.clear();
  page = 0;
  indexMissing_ = false;

  if (section == Section::Description) {
    loadDescription();
    return;
  }

  if (section == Section::Dictionary) {
    const int savedCount = SAVED_WORDS.count();
    rows.reserve(static_cast<size_t>(savedCount));
    for (int index = 0; index < savedCount; ++index) {
      Row row;
      row.label = SAVED_WORDS.wordAt(index);
      row.title = row.label;
      row.description = dictionaryDefinitionPreview(SAVED_WORDS.definitionAt(index));
      row.dictionaryIndex = index;
      row.groupStart = true;
      rows.push_back(std::move(row));
    }
    makePages();
    return;
  }

  if (section == Section::Favorites) {
    for (const BookState::Book& book : BOOK_STATE.getFavoriteBooks()) {
      Row row;
      row.label = book.title.empty() ? book.path : book.title;
      row.title = row.label;
      row.description = book.author.empty() ? cachedAuthor(cachePathForBookPath(book.path)) : book.author;
      row.favorite = true;
      row.bookPath = book.path;
      rows.push_back(std::move(row));
    }
    makePages();
    return;
  }

  indexMissing_ = !loadIndexedRows();
  makePages();
}

void HomeSubPage::loadDescription() {
  std::string title = "Description";
  std::string raw;
  if (!descriptionBookPath_.empty()) {
    for (const RecentBook& book : RECENT_BOOKS.getBooks()) {
      if (book.path == descriptionBookPath_) {
        if (!book.title.empty()) title = book.title;
        if (descriptionCachePath_.empty()) descriptionCachePath_ = metadataCachePathForBook(book);
        break;
      }
    }
  }

  BookMetadataCache metadata(descriptionCachePath_);
  if (metadata.load()) {
    if (!metadata.coreMetadata.title.empty()) title = metadata.coreMetadata.title;
    descriptionAuthor_ = metadata.coreMetadata.author;
    raw = metadata.coreMetadata.description;
  }

  headerName_ = renderer.text.truncate(systemFontIdForPointSize(16), title.c_str(), renderer.getScreenWidth() - 100,
                                       EpdFontFamily::BOLD);
  descriptionLines_ = layoutDefinitionBlocks(renderer, parseHtmlToBlocks(raw), renderer.getScreenWidth() - 40);
  descriptionBodyTop_ = contentTop;
  if (!descriptionAuthor_.empty()) {
    descriptionBodyTop_ += renderer.text.getLineHeight(systemFontIdForPointSize(12)) + 14;
  }
  descriptionBottom_ = renderer.getScreenHeight() - contentBottom - renderer.text.getLineHeight(systemFontIdForPointSize(10)) - 12;
  makeDescriptionPages();
}

void HomeSubPage::makeDescriptionPages() {
  descriptionPages_.clear();
  if (descriptionLines_.empty()) {
    descriptionPages_.push_back(0);
    descriptionPage_ = 0;
    return;
  }

  size_t start = 0;
  while (start < descriptionLines_.size()) {
    descriptionPages_.push_back(start);
    int y = descriptionBodyTop_;
    size_t index = start;
    while (index < descriptionLines_.size()) {
      const DefinitionStyledLine& line = descriptionLines_[index];
      const int gap = index == start ? 0 : line.extraGapBeforePx;
      const int lineHeight = renderer.text.getLineHeight(line.fontId);
      if (y + gap + lineHeight > descriptionBottom_ && index > start) break;
      y += gap + lineHeight;
      ++index;
    }
    start = index > start ? index : start + 1;
  }
  descriptionPage_ = std::min(descriptionPage_, static_cast<int>(descriptionPages_.size()) - 1);
}

bool HomeSubPage::descriptionInput() {
  if (closeInput()) return true;
  if (!mappedInput.hasTouch()) return false;
  if (mappedInput.wasTouchSwipeLeft() && descriptionPage_ + 1 < static_cast<int>(descriptionPages_.size())) {
    ++descriptionPage_;
    updateRequired = true;
    return true;
  }
  if (mappedInput.wasTouchSwipeRight() && descriptionPage_ > 0) {
    --descriptionPage_;
    updateRequired = true;
    return true;
  }
  return false;
}

void HomeSubPage::loadBookmarks(const std::string& cachePath, const std::string& title) {
  EpubBookmarks bookmarks;
  bookmarks.load(cachePath);
  const std::string bookPath = bookPathForCachePath(cachePath);
  for (const EpubBookmark& bookmark : bookmarks.entries()) {
    Row row;
    row.label = bookmarkLabel(title, bookmark);
    row.title = title;
    row.cachePath = cachePath;
    row.spine = static_cast<int>(bookmark.spineIndex);
    row.page = static_cast<int>(bookmark.pageNumber);
    row.bookPath = bookPath;
    rows.push_back(std::move(row));
  }
}

void HomeSubPage::loadHighlights(const std::string& cachePath, const std::string& title) {
  const std::string directory = cachePath + "/ann";
  if (!SdMan.exists(directory.c_str())) return;
  const std::string bookPath = bookPathForCachePath(cachePath);

  for (const String& file : SdMan.listFiles(directory.c_str())) {
    int spine = 0;
    int page = 0;
    if (std::sscanf(file.c_str(), "s_%d_p_%d.bin", &spine, &page) != 2) continue;

    std::vector<EpubAnnotationRecord> stored;
    if (!EpubAnnotationStorage::load(cachePath, spine, page, stored)) continue;
    for (const EpubAnnotationRecord& record : stored) {
      const std::string text = trimText(record.text);
      Row row;
      row.label = text.empty() ? title : text;
      row.title = title;
      row.cachePath = cachePath;
      row.spine = spine;
      row.page = page;
      row.annotation = record;
      row.highlight = true;
      row.bookPath = bookPath;
      rows.push_back(std::move(row));
    }
  }
}

bool HomeSubPage::remove(const int index) {
  if (index < 0 || index >= static_cast<int>(rows.size())) {
    return false;
  }

  const Row& row = rows[static_cast<size_t>(index)];
  bool removed = false;
  if (row.favorite) {
    BOOK_STATE.toggleFavorite(row.bookPath, row.title);
    removed = true;
  } else if (section == Section::Dictionary) {
    removed = SAVED_WORDS.remove(row.label);
  } else if (row.highlight) {
    removed = EpubAnnotationStorage::remove(row.cachePath, row.annotation);
  } else {
    EpubBookmarks bookmarks;
    bookmarks.load(row.cachePath);
    const auto& entries = bookmarks.entries();
    const auto found = std::find_if(entries.begin(), entries.end(), [&](const EpubBookmark& bookmark) {
      return bookmark.spineIndex == row.spine && bookmark.pageNumber == row.page;
    });
    if (found != entries.end()) {
      removed = bookmarks.remove(row.cachePath, static_cast<size_t>(found - entries.begin()));
    }
  }

  if (!removed) {
    return false;
  }
  if (section == Section::Bookmarks || section == Section::Highlights) {
    rebuildIndex();
  } else {
    load();
  }
  if (!selectedBookPath_.empty()) {
    const bool bookStillPresent = std::any_of(rows.begin(), rows.end(), [this](const Row& candidate) {
      return candidate.cachePath == selectedBookPath_;
    });
    if (!bookStillPresent) {
      selectedBookPath_.clear();
      page = 0;
      makePages();
    }
  }
  updateRequired = true;
  return true;
}

bool HomeSubPage::contentInput() {
  if (mappedInput.wasPressed(MappedInputManager::Button::Back)) {
    selected = -1;
    headerName_.clear();
    updateRequired = true;
    return true;
  }
  if (!mappedInput.hasTouch()) {
    return false;
  }
  if (mappedInput.wasTouchSwipeUp()) {
    selected = -1;
    updateRequired = true;
    return true;
  }

  float tapX = 0.0f;
  float tapY = 0.0f;
  if (!mappedInput.wasTouchTapInScreen(renderer, tapX, tapY)) {
    return false;
  }
  const int x = static_cast<int>(tapX * renderer.getScreenWidth());
  const int y = static_cast<int>(tapY * renderer.getScreenHeight());
  const int closeLeft = renderer.getScreenWidth() - navigation::Menu::leftMargin - navigation::Menu::iconSize;
  if (x >= closeLeft && x < closeLeft + navigation::Menu::iconSize && y >= navigation::Menu::headerContentTop &&
      y < navigation::Menu::headerContentTop + navigation::Menu::iconSize) {
    selected = -1;
    headerName_.clear();
    updateRequired = true;
    return true;
  }
  if ((section == Section::Bookmarks || section == Section::Highlights) && selected >= 0 &&
      selected < static_cast<int>(rows.size())) {
    const Row& row = rows[static_cast<size_t>(selected)];
    const ButtonBounds openPage = openPageActionBounds(renderer);
    if (!row.bookPath.empty() && row.spine >= 0 && row.page >= 0 && x >= openPage.x && x < openPage.x + openPage.width &&
        y >= openPage.y && y < openPage.y + openPage.height) {
      openReaderFromCallback(row.bookPath, [] { onGoToHome(); }, row.spine, row.page);
      return true;
    }
  }
  if (section == Section::Highlights && selected >= 0 && selected < static_cast<int>(rows.size())) {
    const Row& row = rows[static_cast<size_t>(selected)];
    if (!row.annotation.noteAudioPath.empty() && row.annotation.note.empty()) {
      const int buttonY = renderer.getScreenHeight() - contentBottom - Button::height;
      const int buttonW = Button::width(renderer, "Transcribe note", systemFontId());
      const ButtonBounds openPage = openPageActionBounds(renderer);
      const int buttonX = openPage.x - 12 - buttonW;
      const ButtonBounds button{buttonX, buttonY, buttonW, Button::height};
      if (x >= button.x && x < button.x + button.width && y >= button.y && y < button.y + button.height) {
        startNoteTranscription();
        return true;
      }
    }
  }
  return false;
}

void HomeSubPage::menu() {
  if (section == Section::Description) {
    SubPage::menu();
    return;
  }
  if (selected < 0) {
    SubPage::menu();
    if (section == Section::Dictionary && !lookupShowing_) {
      const ButtonBounds lookup = dictionaryLookupButtonBounds(renderer);
      const ButtonBounds choose = dictionaryChooseButtonBounds(renderer);
      Button::render(renderer, choose, "Choose", false, systemFontId());
      Button::render(renderer, lookup, "Look up", true, systemFontId());
    }
    if (showsRefreshAction()) {
      const ButtonBounds refresh = openPageActionBounds(renderer);
      constexpr int radius = openPageActionSize / 2;
      const int centerX = refresh.x + radius;
      const int centerY = refresh.y + radius;
      renderer.circle.render(centerX, centerY, radius, true);
      renderer.circle.render(centerX, centerY, radius - 2, false);
      renderer.bitmap.icon(Refresh, centerX - openPageIconSize / 2, centerY - openPageIconSize / 2,
                           openPageIconSize, openPageIconSize);
    }
    return;
  }
  if (section == Section::Dictionary) {
    SubPage::menu();
    return;
  }
  if (section == Section::Bookmarks || section == Section::Highlights) {
    SubPage::header(renderer, name());
  } else {
    renderer.bitmap.iconScaled(Close,
                               renderer.getScreenWidth() - navigation::Menu::leftMargin - navigation::Menu::iconSize,
                               navigation::Menu::headerContentTop, 40, 40, navigation::Menu::iconSize,
                               navigation::Menu::iconSize);
  }
  if ((section == Section::Bookmarks || section == Section::Highlights) && selected >= 0 &&
      selected < static_cast<int>(rows.size())) {
    const Row& row = rows[static_cast<size_t>(selected)];
    if (!row.bookPath.empty() && row.spine >= 0 && row.page >= 0) {
      const ButtonBounds openPage = openPageActionBounds(renderer);
      constexpr int radius = openPageActionSize / 2;
      const int centerX = openPage.x + radius;
      const int centerY = openPage.y + radius;
      renderer.circle.render(centerX, centerY, radius, true);
      renderer.circle.render(centerX, centerY, radius - 2, false);
      renderer.bitmap.icon(ArrowLeft, centerX - openPageIconSize / 2, centerY - openPageIconSize / 2,
                           openPageIconSize, openPageIconSize, BitmapRender::Orientation::Rotate180);
    }
  }
}

void HomeSubPage::openDictionaryPicker() {
  dictionaryPickerFinished_ = false;
  dictionaryPicker_ = std::make_unique<DictionaryPickerActivity>(renderer, mappedInput, [this] {
    dictionaryPickerFinished_ = true;
  });
  dictionaryPicker_->onEnter();
}

bool HomeSubPage::showingBookList() const {
  return section != Section::Favorites && section != Section::Dictionary && selectedBookPath_.empty();
}

bool HomeSubPage::showingFavoriteList() const {
  return section == Section::Favorites && selectedBookPath_.empty();
}

bool HomeSubPage::showsRefreshAction() const {
  return !indexBuilding_ && selected < 0 && selectedBookPath_.empty() &&
         (section == Section::Bookmarks || section == Section::Highlights);
}

int HomeSubPage::listTop() const {
  if ((section == Section::Bookmarks || section == Section::Highlights) && !selectedBookPath_.empty()) {
    return contentTop;
  }
  if (selectedBookPath_.empty()) {
    return SettingsListLayout::centeredRowTop(renderer, SettingsListLayout::kRowHeight, systemFontId());
  }
  return contentTop + bookGroupHeaderHeight;
}

void HomeSubPage::makePages() {
  pages.clear();
  int y = listTop();
  const int bottom = renderer.getScreenHeight() - contentBottom -
                     (section == Section::Dictionary && selectedBookPath_.empty()
                          ? Button::height + dictionaryLookupButtonGap
                          : 0) -
                     (showsRefreshAction() ? openPageActionSize + 10 : 0);
  const bool dictionaryList = section == Section::Dictionary && selectedBookPath_.empty();
  const int currentRowHeight = (showingBookList() || showingFavoriteList() || dictionaryList)
                                   ? bookListRowHeight(renderer)
                                   : SettingsListLayout::kRowHeight;
  for (int index = 0; index < static_cast<int>(rows.size()); ++index) {
    const Row& row = rows[static_cast<size_t>(index)];
    if (showingBookList() && !row.groupStart) continue;
    if (!showingBookList() && row.cachePath != selectedBookPath_) continue;
    if (pages.empty()) pages.push_back(index);
    const int height = currentRowHeight;
    if (y > listTop() && y + height > bottom) {
      pages.push_back(index);
      y = listTop();
    }
    y += height;
  }
}

void HomeSubPage::content() {
  if (section == Section::Description) {
    descriptionContent();
    return;
  }
  if (indexBuilding_) {
    renderNotesLoadingIndicator(renderer);
    return;
  }
  if (lookupShowing_) {
    lookupContent();
    return;
  }
  if (selected >= 0 && selected < static_cast<int>(rows.size())) {
    const Row& row = rows[static_cast<size_t>(selected)];
    if (section == Section::Dictionary) {
      dictionaryContent(row);
      return;
    }
    if (row.highlight) {
      highlightContent(row);
      return;
    }
    if (home::preview(renderer, row.cachePath, row.spine, row.page, contentTop)) {
      return;
    }
    renderer.text.centered(systemFontId(), renderer.getScreenHeight() / 2, "Preview unavailable", true,
                           EpdFontFamily::BOLD);
    return;
  }

  if (rows.empty()) {
    renderer.text.centered(systemFontId(), (contentTop + renderer.getScreenHeight()) / 2,
                           LanguageManager::translateText(emptyState(section)));
    return;
  }

  const int font = systemFontId();
  const int bottom = renderer.getScreenHeight() - contentBottom -
                     (section == Section::Dictionary && selectedBookPath_.empty()
                          ? Button::height + dictionaryLookupButtonGap
                          : 0) -
                     (showsRefreshAction() ? openPageActionSize + 10 : 0);
  const int start = pages.empty() ? 0 : pages[static_cast<size_t>(page)];
  const int end = page + 1 < static_cast<int>(pages.size()) ? pages[static_cast<size_t>(page + 1)]
                                                              : static_cast<int>(rows.size());
  const bool bookList = showingBookList();
  const bool favoriteList = showingFavoriteList();
  const bool dictionaryList = section == Section::Dictionary && selectedBookPath_.empty();
  const bool listWithSubtitle = bookList || favoriteList || dictionaryList;
  const bool noteList = !selectedBookPath_.empty();
  const int currentRowHeight = listWithSubtitle ? bookListRowHeight(renderer) : SettingsListLayout::kRowHeight;
  constexpr int left = UiLayout::PAGE_INSET;
  int y = listTop();
  for (int index = start; index < end; ++index) {
    const Row& row = rows[static_cast<size_t>(index)];
    if (bookList && !row.groupStart) continue;
    if (noteList && row.cachePath != selectedBookPath_) continue;
    const int rightActionX = renderer.getScreenWidth() - UiLayout::PAGE_INSET - deleteSize;
    constexpr int caretSize = 30;
    const int caretX = renderer.getScreenWidth() - UiLayout::PAGE_INSET - caretSize;
    const int available = bookList ? caretX - left - 12 : rightActionX - left - 14;
    const char* textSource = (bookList || favoriteList) ? row.title.c_str() : row.label.c_str();
    const std::string text = renderer.text.truncate(font, textSource, std::max(40, available), EpdFontFamily::REGULAR);
    const int titleLineHeight = renderer.text.getLineHeight(font);
    const int subtitleFont = systemFontIdForPointSize(8);
    const int textY = listWithSubtitle
                          ? y + std::max(0, UiLayout::PAGE_INSET - renderer.text.getFontTopInset(font))
                          : y + (currentRowHeight - titleLineHeight) / 2;
    renderer.text.render(font, left, textY, text.c_str(), true, EpdFontFamily::REGULAR);
    if (bookList) {
      int itemCount = 0;
      for (int countIndex = index; countIndex < static_cast<int>(rows.size()); ++countIndex) {
        if (rows[static_cast<size_t>(countIndex)].cachePath != row.cachePath) break;
        ++itemCount;
      }
      const char* itemName = LanguageManager::translateText(itemCount == 1 ? "Item" : "Items");
      const char* fallbackName = itemCount == 1 ? "Item" : "Items";
      const std::string subtitle = std::to_string(itemCount) + " " + (itemName ? itemName : fallbackName);
      const std::string shownSubtitle = renderer.text.truncate(subtitleFont, subtitle.c_str(), std::max(40, available),
                                                               EpdFontFamily::REGULAR);
      renderer.text.renderGray(subtitleFont, left, textY + titleLineHeight + listSubtitleGap, shownSubtitle.c_str(),
                               true, EpdFontFamily::REGULAR);
    } else if (favoriteList) {
      const std::string shownSubtitle = renderer.text.truncate(subtitleFont, row.description.c_str(),
                                                               std::max(40, available), EpdFontFamily::REGULAR);
      renderer.text.renderGray(subtitleFont, left, textY + titleLineHeight + listSubtitleGap, shownSubtitle.c_str(),
                               true, EpdFontFamily::REGULAR);
    } else if (dictionaryList) {
      const std::string shownSubtitle = renderer.text.truncate(subtitleFont, row.description.c_str(),
                                                               std::max(40, available), EpdFontFamily::REGULAR);
      renderer.text.renderGray(subtitleFont, left, textY + titleLineHeight + listSubtitleGap, shownSubtitle.c_str(),
                               true, EpdFontFamily::REGULAR);
    }
    if (bookList) {
      renderer.bitmap.iconScaled(LibraryFilterRight, caretX, y + (currentRowHeight - caretSize) / 2, 32, 30, caretSize,
                                 caretSize);
    } else {
      renderer.bitmap.icon(Trash, rightActionX, y + (currentRowHeight - deleteSize) / 2, deleteSize, deleteSize);
    }
    bool hasNextVisibleRow = false;
    for (int next = index + 1; next < end; ++next) {
      const Row& nextRow = rows[static_cast<size_t>(next)];
      if ((bookList && nextRow.groupStart) || favoriteList || dictionaryList ||
          (noteList && nextRow.cachePath == selectedBookPath_)) {
        hasNextVisibleRow = true;
        break;
      }
    }
    if (hasNextVisibleRow && y + currentRowHeight <= bottom) {
      renderer.line.render(SettingsListLayout::kDividerInset, y + currentRowHeight - 1,
                           renderer.getScreenWidth() - SettingsListLayout::kDividerInset,
                           y + currentRowHeight - 1, true,
                           LineRender::Style::Dotted);
    }
    y += currentRowHeight;
  }
}

void HomeSubPage::descriptionContent() {
  constexpr int left = UiLayout::PAGE_INSET;
  if (!descriptionAuthor_.empty()) {
    renderer.text.render(systemFontIdForPointSize(12), left, contentTop, descriptionAuthor_.c_str(), true,
                         EpdFontFamily::REGULAR);
  }
  if (descriptionLines_.empty()) {
    renderer.text.centered(systemFontId(), (contentTop + renderer.getScreenHeight()) / 2,
                           "No description available");
  } else {
    const size_t start = descriptionPages_[static_cast<size_t>(descriptionPage_)];
    renderStyledLines(renderer, descriptionLines_, left, descriptionBodyTop_, descriptionBottom_, start);
  }

  if (descriptionPage_ + 1 < static_cast<int>(descriptionPages_.size())) {
    constexpr int caretSize = 30;
    renderer.bitmap.icon(LibraryFilterRight, renderer.getScreenWidth() - UiLayout::PAGE_INSET - caretSize,
                         renderer.getScreenHeight() - contentBottom - caretSize, caretSize, caretSize);
  }
}

void HomeSubPage::dictionaryContent(const Row& row) {
  constexpr int left = UiLayout::PAGE_INSET;
  constexpr int top = contentTop;
  constexpr int bottom = contentBottom;
  const int width = renderer.getScreenWidth() - left * 2;

  if (dictionarySelected_ != selected) {
    dictionaryLines_ = layoutDefinitionBlocks(renderer, parseHtmlToBlocks(SAVED_WORDS.definitionAt(row.dictionaryIndex)), width,
                                              systemFontIdForPointSize(13));
    dictionarySelected_ = selected;
  }
  renderStyledLines(renderer, dictionaryLines_, left, top, renderer.getScreenHeight() - bottom);
}

void HomeSubPage::performDictionaryLookup() {
  lookupLoading_ = false;
  lookupWord_ = trimText(lookupWord_);
  lookupDefinition_.clear();
  lookupLines_.clear();
  lookupScrollLine_ = 0;
  lookupHasDefinition_ = false;
  lookupAlreadySaved_ = !lookupWord_.empty() && SAVED_WORDS.contains(lookupWord_);

  bool truncated = false;
  if (lookupWord_.empty()) {
    lookupDefinition_ = "Nothing to look up.";
  } else if (READER_SETTINGS.dictionaryFolder[0] == '\0') {
    lookupDefinition_ = LanguageManager::translateText("Go to 'Apps' > 'Dictionary' to set the dictionary.");
  } else {
    StarDictLookup dictionary;
    const std::string folder = std::string("/dictionaries/") + READER_SETTINGS.dictionaryFolder;
    if (!dictionary.open(folder)) {
      lookupDefinition_ = "Could not open the selected dictionary.";
    } else if (!dictionary.lookup(lookupWord_, lookupDefinition_, &truncated)) {
      lookupDefinition_ = "No definition found.";
    } else {
      lookupHasDefinition_ = true;
    }
  }
  if (truncated) {
    lookupDefinition_ += " \xE2\x80\xA6";
  }
  lookupLines_ = layoutDefinitionBlocks(renderer, parseHtmlToBlocks(lookupDefinition_),
                                         renderer.getScreenWidth() - 40, systemFontIdForPointSize(13));
  lookupShowing_ = true;
  updateRequired = true;
}

void HomeSubPage::closeDictionaryLookup() {
  lookupShowing_ = false;
  lookupLoading_ = false;
  headerName_.clear();
  lookupWord_.clear();
  lookupDefinition_.clear();
  lookupLines_.clear();
  lookupScrollLine_ = 0;
  lookupMaxScrollLine_ = 0;
  lookupNextLine_ = 0;
  lookupHasDefinition_ = false;
  lookupAlreadySaved_ = false;
  lookupSaveX_ = -1;
  lookupNextX_ = -1;
  load();
  updateRequired = true;
}

void HomeSubPage::saveDictionaryLookup() {
  if (!lookupHasDefinition_ || lookupWord_.empty()) return;
  if (lookupAlreadySaved_) {
    if (SAVED_WORDS.remove(lookupWord_)) {
      lookupAlreadySaved_ = false;
      updateRequired = true;
    }
  } else if (SAVED_WORDS.add(lookupWord_, lookupDefinition_)) {
    lookupAlreadySaved_ = true;
    updateRequired = true;
  }
}

bool HomeSubPage::dictionaryLookupInput() {
  if (mappedInput.wasPressed(MappedInputManager::Button::Back)) {
    closeDictionaryLookup();
    return true;
  }
  if (mappedInput.hasTouch() && mappedInput.wasTouchSwipeUp()) {
    closeDictionaryLookup();
    return true;
  }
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
  const int closeLeft = renderer.getScreenWidth() - navigation::Menu::leftMargin - navigation::Menu::iconSize;
  if (x >= closeLeft && x < closeLeft + navigation::Menu::iconSize && y >= navigation::Menu::headerContentTop &&
      y < navigation::Menu::headerContentTop + navigation::Menu::iconSize) {
    closeDictionaryLookup();
    return true;
  }
  if (x >= lookupSaveX_ && x < lookupSaveX_ + lookupSaveW_ && y >= lookupSaveY_ && y < lookupSaveY_ + lookupSaveH_) {
    saveDictionaryLookup();
    return true;
  }
  if (x >= lookupNextX_ && x < lookupNextX_ + lookupNextW_ && y >= lookupNextY_ && y < lookupNextY_ + lookupNextH_) {
    if (lookupScrollLine_ < lookupMaxScrollLine_) {
      lookupScrollLine_ = std::min(lookupMaxScrollLine_, std::max(lookupScrollLine_ + 1, lookupNextLine_));
      updateRequired = true;
    }
    return true;
  }
  mappedInput.restoreTouchTapInScreen(renderer, tapNx, tapNy);
  return false;
}

void HomeSubPage::lookupContent() {
  constexpr int left = UiLayout::PAGE_INSET;
  constexpr int top = contentTop;
  constexpr int bottom = contentBottom;
  constexpr int buttonGap = 12;
  const int definitionTop = top;
  const int definitionBottom = renderer.getScreenHeight() - bottom;
  const int buttonFont = systemFontId();
  if (lookupLoading_) {
    renderer.text.centered(systemFontId(), renderer.getScreenHeight() / 2, "Looking up...", true);
    return;
  }
  const char* saveLabel = lookupAlreadySaved_ ? "Unsave" : "Save";
  const int saveW = Button::width(renderer, saveLabel, buttonFont);
  const int buttonH = Button::height;
  const int saveY = definitionBottom - buttonH;
  const int textBottom = saveY - buttonGap;

  auto maxScrollLineFor = [&](const int availableH) {
    int heightFromEnd = 0;
    int index = static_cast<int>(lookupLines_.size()) - 1;
    while (index >= 0) {
      const DefinitionStyledLine& line = lookupLines_[static_cast<size_t>(index)];
      const int lineHeight = renderer.text.getLineHeight(line.fontId) + line.extraGapBeforePx;
      if (heightFromEnd + lineHeight > availableH) break;
      heightFromEnd += lineHeight;
      --index;
    }
    return static_cast<size_t>(index + 1);
  };

  lookupMaxScrollLine_ = maxScrollLineFor(textBottom - definitionTop);
  lookupScrollLine_ = std::min(lookupScrollLine_, lookupMaxScrollLine_);
  lookupSaveW_ = saveW;
  lookupSaveH_ = buttonH;
  lookupSaveY_ = saveY;
  lookupNextX_ = -1;
  lookupNextY_ = -1;
  lookupNextW_ = 0;
  lookupNextH_ = 0;

  if (lookupMaxScrollLine_ > 0) {
    lookupNextW_ = Button::width(renderer, "Next", buttonFont);
    lookupNextH_ = buttonH;
    lookupNextX_ = renderer.getScreenWidth() - UiLayout::PAGE_INSET - lookupNextW_;
    lookupNextY_ = saveY;
    lookupSaveX_ = lookupNextX_ - buttonGap - lookupSaveW_;
  } else {
    lookupSaveX_ = renderer.getScreenWidth() - UiLayout::PAGE_INSET - lookupSaveW_;
  }

  int usedHeight = 0;
  size_t nextLine = lookupScrollLine_;
  while (nextLine < lookupLines_.size()) {
    const DefinitionStyledLine& line = lookupLines_[nextLine];
    const int lineHeight = renderer.text.getLineHeight(line.fontId) + line.extraGapBeforePx;
    if (usedHeight + lineHeight > textBottom - definitionTop) break;
    usedHeight += lineHeight;
    ++nextLine;
  }
  lookupNextLine_ = nextLine;
  renderStyledLines(renderer, lookupLines_, left, definitionTop, textBottom, lookupScrollLine_);
  Button::render(renderer, {lookupSaveX_, lookupSaveY_, lookupSaveW_, lookupSaveH_}, saveLabel, false, buttonFont);
  if (lookupScrollLine_ < lookupMaxScrollLine_) {
    Button::render(renderer, {lookupNextX_, lookupNextY_, lookupNextW_, lookupNextH_}, "Next", true, buttonFont);
  }
}

void HomeSubPage::highlightContent(const Row& row) {
  const int font = systemFontId();
  constexpr int left = UiLayout::PAGE_INSET;
  constexpr int right = UiLayout::PAGE_INSET;
  const int width = renderer.getScreenWidth() - left - right;
  const int bottom = renderer.getScreenHeight() - contentBottom;
  const int lineHeight = renderer.text.getLineHeight(font);
  int y = contentTop;
  const bool hasNote = !row.annotation.note.empty();
  const bool hasVoiceNote = !row.annotation.noteAudioPath.empty() && !hasNote;
  const int noteButtonY = bottom - Button::height;
  const int noteLabelY = noteButtonY - lineHeight - 10;
  const int noteReserve = hasNote ? lineHeight * 3 + 20 : 0;
  const int contentBottomForActions = bottom - openPageActionSize - 10;
  const int textBottom = hasVoiceNote ? noteLabelY - 14 : contentBottomForActions - noteReserve;

  std::string remaining = row.annotation.text.empty() ? row.label : row.annotation.text;
  while (!remaining.empty() && y + lineHeight <= textBottom) {
    size_t length = remaining.size();
    while (length > 0 && renderer.text.getWidth(font, remaining.substr(0, length).c_str()) > width) {
      const size_t space = remaining.rfind(' ', length - 1);
      length = space == std::string::npos ? length - 1 : space;
    }
    if (length == 0) break;
    const std::string line = trimText(remaining.substr(0, length));
    renderer.text.render(font, left, y, line.c_str(), true);
    remaining.erase(0, length);
    remaining = trimText(remaining);
    y += lineHeight + 6;
  }
  if (hasNote && y + lineHeight <= contentBottomForActions) {
    y += 10;
    renderer.text.render(font, left, y, "Note", true, EpdFontFamily::BOLD);
    y += lineHeight + 6;

    std::string note = row.annotation.note;
    while (!note.empty() && y + lineHeight <= contentBottomForActions) {
      size_t length = note.size();
      while (length > 0 && renderer.text.getWidth(font, note.substr(0, length).c_str()) > width) {
        const size_t space = note.rfind(' ', length - 1);
        length = space == std::string::npos ? length - 1 : space;
      }
      if (length == 0) break;
      const std::string line = trimText(note.substr(0, length));
      renderer.text.render(font, left, y, line.c_str(), true);
      note.erase(0, length);
      note = trimText(note);
      y += lineHeight + 6;
    }
  }
  if (hasVoiceNote) {
    const char* buttonLabel = "Transcribe note";
    const int buttonW = Button::width(renderer, "Transcribe note", font);
    const ButtonBounds openPage = openPageActionBounds(renderer);
    const int buttonX = openPage.x - 12 - buttonW;
    Button::render(renderer, {buttonX, noteButtonY, buttonW, Button::height}, transcriptionPending_ ? "" : buttonLabel,
                   false, font);
    if (transcriptionPending_) {
      constexpr int dotSize = 6;
      constexpr int dotGap = 8;
      const int dotCount = transcriptionDots_;
      const int dotsWidth = dotCount * dotSize + (dotCount - 1) * dotGap;
      const int dotsX = buttonX + (buttonW - dotsWidth) / 2;
      const int dotsY = noteButtonY + (Button::height - dotSize) / 2;
      for (int dot = 0; dot < dotCount; ++dot) {
        renderer.rectangle.fill(dotsX + dot * (dotSize + dotGap), dotsY, dotSize, dotSize, false);
      }
    }
  }
  if (!transcriptionPending_ && !transcriptionError_.empty()) {
    renderer.text.renderGray(systemFontIdForPointSize(10), left, noteLabelY, transcriptionError_.c_str(), true,
                             EpdFontFamily::REGULAR);
  }
}

void HomeSubPage::startNoteTranscription() {
  if (transcriptionPending_ || selected < 0 || selected >= static_cast<int>(rows.size())) {
    return;
  }
  const Row& row = rows[static_cast<size_t>(selected)];
  if (row.annotation.noteAudioPath.empty()) {
    return;
  }
  if (!GeminiTranscription::start(row.annotation.noteAudioPath)) {
    transcriptionError_ = "Could not start transcription";
    updateRequired = true;
    return;
  }
  transcriptionCachePath_ = row.cachePath;
  transcriptionRecord_ = row.annotation;
  transcriptionPending_ = true;
  transcriptionError_.clear();
  transcriptionLastRefreshMs_ = millis();
  transcriptionDots_ = 1;
  updateRequired = true;
}

void HomeSubPage::pollNoteTranscription() {
  const GeminiTranscription::Result result = GeminiTranscription::poll();
  if (!result.finished) {
    return;
  }
  transcriptionPending_ = false;
  if (!result.success || result.transcript.empty()) {
    transcriptionError_ = result.error.empty() ? "Transcription failed" : result.error;
    updateRequired = true;
    return;
  }
  EpubAnnotationRecord updated = transcriptionRecord_;
  updated.note = result.transcript;
  if (!EpubAnnotationStorage::update(transcriptionCachePath_, transcriptionRecord_, updated)) {
    transcriptionError_ = "Could not save transcript";
    updateRequired = true;
    return;
  }
  transcriptionError_.clear();
  rows[static_cast<size_t>(selected)].annotation = updated;
  transcriptionRecord_ = updated;
  updateRequired = true;
}
