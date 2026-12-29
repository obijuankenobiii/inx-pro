#include "TocSidebar.h"

#include <Epub.h>
#include <GfxRenderer.h>
#include <HalDisplay.h>

#include <algorithm>
#include <cstdio>
#include <string>
#include <utility>

#include "images/Koreader.h"
#include "images/BookmarkIcon.h"
#include "images/HighlightIcon.h"
#include "images/LibraryViewList.h"
#include "images/LibraryFilterLeft.h"
#include "images/LibraryFilterRight.h"
#include "images/Search.h"
#include "images/AudioFile.h"
#include "images/SkipBack10Icon.h"
#include "images/SkipForward10Icon.h"
#include "images/SkipForwardIcon.h"
#include "activity/page/components/search/SearchText.h"
#include "EpubAnnotations.h"
#include "EpubBookmarks.h"
#include "activity/page/components/global/Button.h"
#include "system/Fonts.h"
#include "system/LanguageManager.h"
#include "system/MappedInputManager.h"
#include "system/ScreenComponents.h"
#include "system/UiLayout.h"
#include "system/BackgroundAudio.h"

namespace {
constexpr int padding = 20;
constexpr int closeSize = 24;
constexpr int closeHitSize = 40;
constexpr int dividerWidth = 1;
constexpr int footerPadding = 0;
constexpr int syncIconSize = 40;

void drawLightGraySelection(const GfxRenderer& renderer, const int x, const int y, const int width,
                            const int height) {
  constexpr int spacing = 3;
  const bool inkPixel = !(renderer.isDarkMode() && !renderer.isImageRendering());
  for (int row = y; row < y + height; ++row) {
    for (int column = x; column < x + width; ++column) {
      if ((column - x) % spacing == 0 && (row - y) % spacing == 0) {
        renderer.drawPixel(column, row, inkPixel);
      }
    }
  }
}

void drawScrollBar(const GfxRenderer& renderer, const int x, const int y, const int height, const int total,
                   const int visible, const int offset) {
  if (total <= visible || height <= 0) return;

  constexpr int width = 3;
  const int maxOffset = std::max(1, total - visible);
  const int thumbHeight = std::max(14, height * visible / total);
  const int thumbTravel = std::max(1, height - thumbHeight);
  const int thumbY = y + offset * thumbTravel / maxOffset;
  renderer.rectangle.fill(x, y, width, height, static_cast<int>(GfxRenderer::FillTone::Gray), true);
  renderer.rectangle.fill(x, thumbY, width, thumbHeight, static_cast<int>(GfxRenderer::FillTone::Ink), true);
}

void formatAudioTime(char* text, const size_t size, const uint32_t milliseconds) {
  const unsigned seconds = milliseconds / 1000;
  if (seconds >= 3600) {
    std::snprintf(text, size, "%u:%02u:%02u", seconds / 3600, (seconds / 60) % 60, seconds % 60);
  } else {
    std::snprintf(text, size, "%u:%02u", seconds / 60, seconds % 60);
  }
}
}

TocSidebar::TocSidebar(GfxRenderer& renderer, Select onSelect, Dismiss onDismiss, Sync onSync, Search onSearch,
                       SearchLoading onSearchLoading, SearchNavigate onSearchNavigate)
    : renderer(renderer), onSelect(std::move(onSelect)), onDismiss(std::move(onDismiss)), onSync(std::move(onSync)),
      onSearch(std::move(onSearch)), onSearchLoading(std::move(onSearchLoading)),
      onSearchNavigate(std::move(onSearchNavigate)) {}

int TocSidebar::width() const {
  return std::max(240, renderer.getScreenWidth() - 40);
}

int TocSidebar::top() const { return std::max(0, renderer.getScreenHeight() - UiLayout::PAGE_INSET - height()); }

int TocSidebar::height() const {
  const auto orientation = renderer.getOrientation();
  if (orientation == GfxRenderer::LandscapeClockwise || orientation == GfxRenderer::LandscapeCounterClockwise) {
    return renderer.getScreenHeight() * 85 / 100;
  }
#if defined(FREEINK_DEVICE_EEGO_A4) && FREEINK_DEVICE_EEGO_A4
  return renderer.getScreenHeight() * 84 / 100;
#else
  return renderer.getScreenHeight() * 80 / 100;
#endif
}

int TocSidebar::headerHeight() const { return rowHeight() + 8; }

int TocSidebar::footerHeight() const { return rowHeight() + footerPadding * 2; }

int TocSidebar::rowHeight() const {
  return std::max(66, renderer.text.getLineHeight(systemFontId()) + 40);
}

int TocSidebar::visibleRows() const {
  return std::max(1, (height() - headerHeight() - footerHeight()) / rowHeight());
}

int TocSidebar::searchVisibleRows() const {
  const int keyboardTop = searchKeyboardTop();
  const int resultTop = top() + headerHeight() + 12 + SearchText::height + 8;
  return std::max(1, (keyboardTop - 8 - resultTop) / 54);
}

int TocSidebar::searchKeyboardTop() const {
  const int keyboardBottom = top() + height();
  int keyboardTop = std::max(top() + headerHeight(), keyboardBottom - searchKeyboard.height(renderer));

  if (renderer.getScreenWidth() > renderer.getScreenHeight()) {
    constexpr int resultRowHeight = 54;
    const int resultTop = top() + headerHeight() + 12 + SearchText::height + 8;
    keyboardTop = std::max(keyboardTop, resultTop + resultRowHeight + 8);
  }
  return keyboardTop;
}

ButtonBounds TocSidebar::syncButtonBounds() const {
  const int footerY = top() + height() - footerHeight();
  return {20, footerY + footerPadding, width(), rowHeight()};
}

int TocSidebar::maxScroll() const {
  const int total = rowScanIndex >= tocCount ? static_cast<int>(visibleItems.size()) : tocCount;
  return std::max(0, total - visibleRows());
}

uint8_t TocSidebar::levelAt(const int tocIndex) {
  static constexpr uint8_t kUnknownLevel = 0xFF;
  if (!epub || tocIndex < 0 || tocIndex >= tocCount) return 0;
  if (levels[static_cast<size_t>(tocIndex)] == kUnknownLevel) {
    levels[static_cast<size_t>(tocIndex)] = epub->getTocItem(tocIndex).level;
  }
  return levels[static_cast<size_t>(tocIndex)];
}

bool TocSidebar::hasChildren(const int tocIndex) {
  return tocIndex >= 0 && tocIndex + 1 < tocCount && levelAt(tocIndex + 1) > levelAt(tocIndex);
}

void TocSidebar::ensureRows(const int count) {
  const int requested = std::max(0, count);
  while (static_cast<int>(visibleItems.size()) < requested && rowScanIndex < tocCount) {
    const int tocIndex = rowScanIndex++;
    const int level = levelAt(tocIndex);
    if (hiddenLevel >= 0 && level > hiddenLevel) continue;

    hiddenLevel = -1;
    visibleItems.push_back(tocIndex);
    if (collapsed[static_cast<size_t>(tocIndex)] && hasChildren(tocIndex)) {
      hiddenLevel = level;
    }
  }
}

void TocSidebar::rows() {
  visibleItems.clear();
  rowScanIndex = 0;
  hiddenLevel = -1;
  ensureRows(scroll + visibleRows());
  if (rowScanIndex >= tocCount) {
    scroll = std::min(scroll, std::max(0, static_cast<int>(visibleItems.size()) - visibleRows()));
  }
}

void TocSidebar::show(Epub* book, const int spineIndex, EpubBookmarks* bookMarks, EpubAnnotations* bookAnnotations) {
  epub = book;
  bookmarks = bookMarks;
  annotations = bookAnnotations;
  if (annotations && epub) annotations->loadAll(epub->getCachePath());
  levels.clear();
  collapsed.clear();
  visibleItems.clear();

  tocCount = epub ? epub->getTocItemsCount() : 0;
  static constexpr uint8_t kUnknownLevel = 0xFF;
  levels.assign(static_cast<size_t>(tocCount), kUnknownLevel);


  collapsed.assign(static_cast<size_t>(tocCount), 1);

  currentTocIndex = epub ? epub->getTocIndexForSpineIndex(spineIndex) : -1;
  scroll = 0;
  tab = Tab::Toc;
  noteScroll = 0;
  searchQuery.clear();
  searchMessage.clear();
  searchResults.clear();
  searchScroll = 0;
  rows();




  if (currentTocIndex >= 0 && currentTocIndex < tocCount) {
    int childLevel = levelAt(currentTocIndex);
    for (int index = currentTocIndex - 1; index >= 0; --index) {
      const int parentLevel = levelAt(index);
      if (parentLevel < childLevel) {
        collapsed[static_cast<size_t>(index)] = 0;
        childLevel = parentLevel;
        if (childLevel == 0) break;
      }
    }

    rows();
    ensureRows(currentTocIndex + 1);
    const auto currentVisible =
        std::find(visibleItems.begin(), visibleItems.end(), currentTocIndex);
    if (currentVisible != visibleItems.end()) {
      const int currentRow = static_cast<int>(currentVisible - visibleItems.begin());
      scroll = std::max(0, currentRow);
      rows();
    }
  }
  visible = true;

  INX_SERIAL.printf("[%lu] [EPUB-TOC][SHOW] toc=%d current=%d scroll=%d visible=%u scan=%d rows=%d "
                    "mode=%d dark=%d image=%d\n",
                    millis(), tocCount, currentTocIndex, scroll, static_cast<unsigned>(visibleItems.size()),
                    rowScanIndex, visibleRows(), static_cast<int>(renderer.getRenderMode()),
                    renderer.isDarkMode() ? 1 : 0, renderer.isImageRendering() ? 1 : 0);
  for (int i = 0; i < std::min(4, tocCount); ++i) {
    const auto item = epub->getTocItem(i);
    INX_SERIAL.printf("[%lu] [EPUB-TOC][ROW] index=%d spine=%d level=%u title_len=%u title=%s\n", millis(), i,
                      item.spineIndex, static_cast<unsigned>(item.level), static_cast<unsigned>(item.title.size()),
                      item.title.c_str());
  }

  renderer.syncWriteBufferFromActive();
  renderer.freeBwBufferChunks();
  frameStored = renderer.storeBwBuffer();
  INX_SERIAL.printf("[%lu] [EPUB-TOC][BUFFER] stored=%d mode=%d dark=%d image=%d busy=%d\n", millis(),
                    frameStored ? 1 : 0, static_cast<int>(renderer.getRenderMode()), renderer.isDarkMode() ? 1 : 0,
                    renderer.isImageRendering() ? 1 : 0, renderer.isRefreshBusy() ? 1 : 0);
  frameStoredIsSearch = false;
  render();
}

void TocSidebar::showSearchMessage(const std::string& query, const std::string& message) {
  if (!epub) return;
  searchQuery = query;
  searchMessage = message;
  searchResults.clear();
  searchScroll = 0;
  tab = Tab::Search;
  visible = true;
  lastDismissalRestored = false;
  renderer.syncWriteBufferFromActive();
  renderer.freeBwBufferChunks();
  frameStored = renderer.storeBwBuffer();
  frameStoredIsSearch = false;
  render();
}

void TocSidebar::hide() {
  if (!visible) return;
  visible = false;
  lastDismissalRestored = false;
  if (frameStored) {
    if (!frameStoredIsSearch && renderer.copyStoredBwToFramebuffer()) {
      renderer.displayBuffer(HalDisplay::FAST_REFRESH);
      lastDismissalRestored = true;
    }
    releaseStoredFrame();
  }
  if (onDismiss) onDismiss();
}

void TocSidebar::releaseStoredFrame() {
  if (!frameStored) return;
  renderer.freeBwBufferChunks();
  frameStored = false;
  frameStoredIsSearch = false;
}

void TocSidebar::scrollBy(const int rows) {
  const int requested = std::max(0, std::min(maxScroll(), scroll + rows));
  ensureRows(requested + visibleRows());
  const int next = rowScanIndex >= tocCount
                       ? std::max(0, std::min(requested, static_cast<int>(visibleItems.size()) - visibleRows()))
                       : requested;
  if (next == scroll) return;
  scroll = next;
  render();
}

void TocSidebar::select(const int tocIndex) {
  if (!epub || tocIndex < 0 || tocIndex >= epub->getTocItemsCount()) return;
  if (hasChildren(tocIndex)) {
    collapsed[tocIndex] = !collapsed[tocIndex];
    rows();
    render();
    return;
  }

  const int spineIndex = epub->getSpineIndexForTocIndex(tocIndex);
  if (spineIndex < 0) return;
  hide();
  if (onSelect) onSelect(spineIndex, 0);
}

void TocSidebar::selectNote(const int spineIndex, const int pageNumber) {
  hide();
  if (onSelect) onSelect(spineIndex, pageNumber);
}

void TocSidebar::renderNotes(const bool bookmarksTab) {
  const int font = systemFontId();
  const int rows = std::max(1, (height() - headerHeight() - footerHeight()) / rowHeight());
  const int total = bookmarksTab && bookmarks ? static_cast<int>(bookmarks->entries().size())
                                               : annotations ? static_cast<int>(annotations->records().size()) : 0;
  if (total == 0) {
    const int contentTop = top() + headerHeight();
    const int contentBottom = top() + height() - footerHeight();
    const int centerY = contentTop + (contentBottom - contentTop) / 2;
    renderer.text.centered(font, centerY,
                           LanguageManager::translateText(bookmarksTab ? "No bookmarks yet" : "No highlights yet"),
                           true);
    return;
  }
  noteScroll = std::max(0, std::min(noteScroll, std::max(0, total - rows)));
  for (int row = 0; row < rows; ++row) {
    const int index = noteScroll + row;
    if (index >= total) break;
    const int y = top() + headerHeight() + row * rowHeight();
    int spine = 0;
    int page = 0;
    std::string label;
    if (bookmarksTab) {
      const auto& item = bookmarks->entries()[static_cast<size_t>(index)];
      spine = item.spineIndex;
      page = item.pageNumber;
      label = std::string(LanguageManager::translateText("Page")) + " " + std::to_string(page + 1);
    } else {
      const auto& item = annotations->records()[static_cast<size_t>(index)];
      spine = item.startSpine == EpubAnnotations::kWildcard ? 0 : item.startSpine;
      page = item.startPage;
      label = item.text.empty() ? "Highlight" : item.text;
    }
    const int textY = y + (rowHeight() - renderer.text.getLineHeight(font)) / 2;
    const std::string shown = renderer.text.truncateUntranslated(font, label.c_str(), width() - 40);
    renderer.text.renderUntranslated(font, 40, textY, shown.c_str(), true);
    if (row + 1 < rows && index + 1 < total) {
      renderer.line.render(20, y + rowHeight() - 1, 20 + width(), y + rowHeight() - 1, true,
                           LineRender::Style::Dotted);
    }
    (void)page;
  }
}

void TocSidebar::renderAudio() {
  auto& audio = BackgroundAudio::instance();
  const int font = systemFontId();
  const int total = audio.audioTocCount();
  const int rows = visibleRows();
  const int contentTop = top() + headerHeight();
  if (total == 0) {
    renderer.text.centered(font, contentTop + (height() - headerHeight() - footerHeight()) / 2,
                           "No audio chapters", true);
    return;
  }
  noteScroll = std::max(0, std::min(noteScroll, std::max(0, total - rows)));
  for (int row = 0; row < rows; ++row) {
    const int index = noteScroll + row;
    if (index >= total) break;
    const int y = contentTop + row * rowHeight();
    const bool current = index == audio.audioCurrentChapter();
    if (current) drawLightGraySelection(renderer, 20, y, width(), rowHeight());
    const std::string title = audio.audioTocTitle(index);
    char timestamp[16];
    formatAudioTime(timestamp, sizeof(timestamp), audio.audioTocStartMs(index));
    const int timestampWidth = renderer.text.getWidth(font, timestamp);
    const int timestampX = 20 + width() - padding - timestampWidth;
    const std::string shown = renderer.text.truncateUntranslated(
        font, title.c_str(), std::max(40, timestampX - 40 - padding));
    const int textY = y + (rowHeight() - renderer.text.getLineHeight(font)) / 2;
    renderer.text.renderUntranslated(font, 40, textY, shown.c_str(), true);
    renderer.text.renderGrayUntranslated(font, timestampX, textY, timestamp);
    if (index + 1 < total)
      renderer.line.render(20, y + rowHeight() - 1, 20 + width(), y + rowHeight() - 1, true,
                           LineRender::Style::Dotted);
  }
}

void renderNotesPaginator(const GfxRenderer& renderer, const int panelX, const int panelY, const int panelWidth,
                          const int panelHeight, const int headerHeight, const int footerHeight, const int rowHeight,
                          const int total, const int offset) {
  const int footerY = panelY + panelHeight - footerHeight;
  const int font = systemFontId();
  const int visibleRows = std::max(1, (panelHeight - headerHeight - footerHeight) / rowHeight);
  const int totalPages = total > 0 ? (total + visibleRows - 1) / visibleRows : 0;
  const int currentPage = total > 0 ? std::min(totalPages, offset / visibleRows + 1) : 1;
  char pageText[32];
  std::snprintf(pageText, sizeof(pageText), "%d - %d", currentPage, totalPages);
  const int textY = footerY + (footerHeight - renderer.text.getLineHeight(font)) / 2;
  renderer.text.render(font, panelX + padding, textY, pageText, true, EpdFontFamily::REGULAR);

  constexpr int caretSize = 30;
  constexpr int caretGap = 12;
  const int right = panelX + panelWidth - padding;
  const int rightCaretX = right - caretSize;
  const int leftCaretX = rightCaretX - caretGap - caretSize;
  const int caretY = footerY + (footerHeight - caretSize) / 2;
  renderer.bitmap.icon(LibraryFilterLeft, leftCaretX, caretY, caretSize, caretSize);
  renderer.bitmap.icon(LibraryFilterRight, rightCaretX, caretY, caretSize, caretSize);
}

void TocSidebar::renderSearch() {
  const int font = systemFontId();
  const int x = 40;
  const int y = top() + headerHeight() + 12;
  const int boxWidth = width() - 40;
  const int keyboardBottom = top() + height();
  const int keyboardTop = searchKeyboardTop();
  renderer.rectangle.fill(x, y, boxWidth, SearchText::height, false);
  renderer.rectangle.render(x, y, boxWidth, SearchText::height, true);
  const std::string shown = searchQuery.empty() ? "Search this book" : searchQuery;
  renderer.text.render(font, x + 14, y + (SearchText::height - renderer.text.getLineHeight(font)) / 2,
                       shown.c_str(), !searchQuery.empty());

  constexpr int resultRowHeight = 54;
  const int resultTop = y + SearchText::height + 8;
  const int resultBottom = keyboardTop - 8;
  const int visible = std::max(0, (resultBottom - resultTop) / resultRowHeight);
  if (!searchMessage.empty()) {
    const int messageCenterY = resultTop + std::max(0, resultBottom - resultTop) / 2;
    renderer.text.centered(font, messageCenterY, LanguageManager::translateText(searchMessage.c_str()), true);
  }
  searchScroll = std::max(0, std::min(searchScroll, std::max(0, static_cast<int>(searchResults.size()) - visible)));
  for (int row = 0; row < visible; ++row) {
    const int index = searchScroll + row;
    if (index >= static_cast<int>(searchResults.size())) break;
    const int rowY = resultTop + row * resultRowHeight;
    const auto& result = searchResults[static_cast<size_t>(index)];
    renderer.text.render(font, x, rowY + (resultRowHeight - renderer.text.getLineHeight(font)) / 2,
                         result.label.c_str(), true);
    if (index + 1 < static_cast<int>(searchResults.size())) {
      renderer.line.render(x, rowY + resultRowHeight - 1, x + boxWidth, rowY + resultRowHeight - 1, true,
                           LineRender::Style::Dotted);
    }
  }
  searchKeyboard.render(renderer, keyboardTop, keyboardBottom);
}

void TocSidebar::renderSearchIncremental() {


  render();
}

void TocSidebar::render() {
  if (!visible) return;

  INX_SERIAL.printf("[%lu] [EPUB-TOC][RENDER-BEGIN] tab=%d toc=%d visible=%u scroll=%d scan=%d stored=%d "
                    "mode=%d dark=%d image=%d busy=%d\n",
                    millis(), static_cast<int>(tab), tocCount, static_cast<unsigned>(visibleItems.size()), scroll,
                    rowScanIndex, frameStored ? 1 : 0, static_cast<int>(renderer.getRenderMode()),
                    renderer.isDarkMode() ? 1 : 0, renderer.isImageRendering() ? 1 : 0,
                    renderer.isRefreshBusy() ? 1 : 0);

  const bool audioVisible = BackgroundAudio::instance().hasAudioToc();
  if (tab == Tab::Audio && !audioVisible) tab = Tab::Toc;

  ensureRows(scroll + visibleRows());
  if (rowScanIndex >= tocCount) {
    scroll = std::min(scroll, std::max(0, static_cast<int>(visibleItems.size()) - visibleRows()));
  }

  if (!frameStored || !renderer.copyStoredBwToFramebuffer()) renderer.syncWriteBufferFromActive();
  ScreenComponents::drawWhiteOverlay(renderer);
  const int panelWidth = width();
  const int panelX = 20;
  const int panelY = top();
  const int panelHeight = height();
  const int font = systemFontId();
  renderer.rectangle.fill(panelX, panelY, panelWidth, panelHeight, false);
  renderer.rectangle.render(panelX, panelY, panelWidth, panelHeight, true);

  const uint8_t* tabIcons[] = {LibraryViewList, HighlightIcon, BookmarkIcon, ::Search, AudioFile};
  const int tabCount = audioVisible ? 5 : 4;
  const int tabWidth = std::max(1, panelWidth / tabCount);
  for (int tabIndex = 0; tabIndex < tabCount; ++tabIndex) {
    const int tabX = panelX + tabIndex * tabWidth;
    const int tabY = panelY;
    constexpr int iconSize = 32;
    renderer.bitmap.iconScaled(tabIcons[tabIndex], tabX + (tabWidth - iconSize) / 2,
                               tabY + (headerHeight() - iconSize) / 2, 40, 40, iconSize, iconSize);
    if (static_cast<int>(tab) == tabIndex) {
      renderer.rectangle.fill(tabX + 8, tabY + headerHeight() - 3, tabWidth - 16, 3, true);
    }
  }
  renderer.line.render(panelX, panelY + headerHeight() - 1, panelX + panelWidth, panelY + headerHeight() - 1, true);

  if (tab == Tab::Search) {
    renderSearch();
  } else if (tab == Tab::Audio) {
    renderAudio();
  } else if (tab != Tab::Toc) {
    renderNotes(tab == Tab::Bookmarks);
  } else if (visibleItems.empty()) {
    renderer.text.render(font, panelX + padding, panelY + headerHeight() + 24, "No table of contents", true);
  } else {
    const int rows = visibleRows();
    for (int row = 0; row < rows; ++row) {
      const int visibleIndex = scroll + row;
      if (visibleIndex >= static_cast<int>(visibleItems.size())) break;
      const int tocIndex = visibleItems[visibleIndex];

      const auto item = epub->getTocItem(tocIndex);
      const int y = panelY + headerHeight() + row * rowHeight();
      const bool isCurrent = tocIndex == currentTocIndex;
      if (isCurrent) {
        drawLightGraySelection(renderer, panelX, y, panelWidth, rowHeight());
      }
      const int indent = std::min(48, std::max(0, static_cast<int>(item.level) - 1) * 12);
      const bool parent = hasChildren(tocIndex);
      const int toggleX = panelX + padding + indent;
      const int textX = toggleX + (parent ? 22 : 0);
      const int textWidth = std::max(40, panelX + panelWidth - textX - padding);
      const std::string title = renderer.text.truncateUntranslated(font, item.title.c_str(), textWidth);
      const int textY = y + (rowHeight() - renderer.text.getLineHeight(font)) / 2;
      int inkBefore = 0;
      if (visibleIndex == scroll) {
        for (int py = y; py < y + rowHeight(); ++py) {
          for (int px = textX; px < std::min(panelX + panelWidth - padding, textX + 260); ++px) {
            inkBefore += renderer.readPixel(px, py) ? 1 : 0;
          }
        }
      }
      if (parent) {
        const char* toggle = collapsed[tocIndex] ? "+" : "−";
        const int toggleY = y + (rowHeight() - renderer.text.getLineHeight(font)) / 2;
        renderer.text.render(font, toggleX, toggleY, toggle, !isCurrent);
      }
      renderer.text.renderUntranslated(font, textX, textY, title.c_str(), true);
      if (visibleIndex == scroll) {
        int inkAfter = 0;
        for (int py = y; py < y + rowHeight(); ++py) {
          for (int px = textX; px < std::min(panelX + panelWidth - padding, textX + 260); ++px) {
            inkAfter += renderer.readPixel(px, py) ? 1 : 0;
          }
        }
        INX_SERIAL.printf("[%lu] [EPUB-TOC][TEXT] toc_index=%d title_len=%u shown_len=%u font=%d line=%d "
                          "text_xy=%d,%d ink=%d->%d width=%d\n",
                          millis(), tocIndex, static_cast<unsigned>(item.title.size()),
                          static_cast<unsigned>(title.size()), font, renderer.text.getLineHeight(font), textX, textY,
                          inkBefore, inkAfter, renderer.text.getWidth(font, title.c_str()));
      }
      if (visibleIndex + 1 < static_cast<int>(visibleItems.size())) {
        renderer.line.render(panelX, y + rowHeight() - 1, panelX + panelWidth, y + rowHeight() - 1, true,
                             LineRender::Style::Dotted);
      }
    }
  }

  const int scrollTotal = rowScanIndex >= tocCount ? static_cast<int>(visibleItems.size()) : tocCount;
  const int rows = visibleRows();
  if (tab == Tab::Toc) drawScrollBar(renderer, panelX + panelWidth - 8, panelY + headerHeight(),
                                     rows * rowHeight(), scrollTotal, rows, scroll);

  const ButtonBounds syncButton = syncButtonBounds();
  const int syncIconY = syncButton.y + (syncButton.height - syncIconSize) / 2;
  if (tab == Tab::Toc) {
    renderer.rectangle.fill(syncButton.x, syncButton.y, syncButton.width, syncButton.height, false);
    renderer.line.render(syncButton.x, syncButton.y, syncButton.x + syncButton.width - 1, syncButton.y, true);
    renderer.line.render(syncButton.x, syncButton.y, syncButton.x, syncButton.y + syncButton.height - 1, true);
    renderer.line.render(syncButton.x + syncButton.width - 1, syncButton.y,
                         syncButton.x + syncButton.width - 1, syncButton.y + syncButton.height - 1, true);
  }
  const int textY = syncButton.y + (syncButton.height - renderer.text.getLineHeight(font)) / 2;
  if (tab == Tab::Toc) {
    renderer.text.render(font, syncButton.x + padding, textY, "KOReader", true, EpdFontFamily::REGULAR);
    renderer.bitmap.icon(Koreader, syncButton.x + syncButton.width - padding - syncIconSize, syncIconY, syncIconSize,
                         syncIconSize);
  } else if (tab == Tab::Highlights || tab == Tab::Bookmarks) {
    const int total = tab == Tab::Bookmarks && bookmarks ? static_cast<int>(bookmarks->entries().size())
                                                         : annotations ? static_cast<int>(annotations->records().size()) : 0;
    renderNotesPaginator(renderer, panelX, panelY, panelWidth, panelHeight, headerHeight(), footerHeight(), rowHeight(),
                         total, noteScroll);
  } else if (tab == Tab::Audio) {
    const int footerY = syncButton.y;
    const int centerY = footerY + footerHeight() / 2;
    const int left = panelX + padding;
    const int right = panelX + panelWidth - padding;
    const int iconSize = std::min(32, rowHeight() - 18);
    const auto center = [&](const int index) {
      return left + (2 * index + 1) * (right - left) / 10;
    };
    renderer.bitmap.iconScaled(SkipBack10Icon, center(0) - iconSize / 2, centerY - iconSize / 2,
                               114, 114, iconSize, iconSize);
    renderer.bitmap.iconScaled(SkipForwardIcon, center(1) - iconSize / 2, centerY - iconSize / 2,
                               90, 94, iconSize, iconSize, BitmapRender::Orientation::Rotate180);
    const int playSize = std::min(34, rowHeight() - 16);
    const int playX = center(2);
    if (BackgroundAudio::instance().audioPaused()) {
      const int half = playSize / 2;
      const int xx[] = {playX - half, playX - half, playX + half};
      const int yy[] = {centerY - half, centerY + half, centerY};
      renderer.polygon.render(xx, yy, 3, true, true);
    } else {
      const int bar = std::max(2, playSize / 4);
      renderer.rectangle.fill(playX - bar - bar / 2, centerY - playSize / 2, bar, playSize, true);
      renderer.rectangle.fill(playX + bar / 2, centerY - playSize / 2, bar, playSize, true);
    }
    renderer.bitmap.iconScaled(SkipForwardIcon, center(3) - iconSize / 2, centerY - iconSize / 2,
                               90, 94, iconSize, iconSize);
    renderer.bitmap.iconScaled(SkipForward10Icon, center(4) - iconSize / 2, centerY - iconSize / 2,
                               114, 114, iconSize, iconSize);
  }
  if (tab != Tab::Search && tab != Tab::Toc) {
    renderer.line.render(panelX, panelY + panelHeight - footerHeight(), panelX + panelWidth,
                         panelY + panelHeight - footerHeight(), true,
                         LineRender::Style::Dotted);
  }
  renderer.line.render(panelX, panelY + panelHeight - 1, panelX + panelWidth - 1, panelY + panelHeight - 1, true);

  renderer.displayBuffer(HalDisplay::FAST_REFRESH);
  INX_SERIAL.printf("[%lu] [EPUB-TOC][REFRESH] submitted mode=%d busy=%d\n", millis(),
                    static_cast<int>(renderer.getRenderMode()), renderer.isRefreshBusy() ? 1 : 0);
  if (tab == Tab::Search && !frameStoredIsSearch && searchQuery.empty() && searchResults.empty()) {
    renderer.syncWriteBufferFromActive();
    renderer.freeBwBufferChunks();
    frameStored = renderer.storeBwBuffer();
    frameStoredIsSearch = frameStored;
  }
}

void TocSidebar::handleInput(MappedInputManager& input) {
  if (!visible) return;

  if (input.wasTouchSwipeLeftForRenderer(renderer)) {
    hide();
    return;
  }
  const bool mappedSwipeUp = input.wasTouchSwipeUpForRenderer(renderer);
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
  // Metalio reports the physical upward gesture as the renderer's rightward
  // direction in portrait.  The EPUB sidebar is already the active modal, so
  // reinterpret that direction here instead of letting it fall through to
  // page-turn handling in EpubActivity.
  const bool metalioPortraitSwipeUp = input.wasTouchSwipeRightForRenderer(renderer);
#else
  const bool metalioPortraitSwipeUp = false;
#endif
  const bool swipeUp = mappedSwipeUp || metalioPortraitSwipeUp;
  const bool swipeDown = input.wasTouchSwipeDownForRenderer(renderer);
  if (swipeUp) {
    if (tab == Tab::Audio) {
      INX_SERIAL.printf("[%lu] [AUDIO][TOC] sidebar swipe-up page scroll=%d->%d rows=%d\n",
                        static_cast<unsigned long>(millis()), noteScroll,
                        std::min(std::max(0, BackgroundAudio::instance().audioTocCount() - visibleRows()),
                                 noteScroll + visibleRows()),
                        visibleRows());
    }
    if (tab == Tab::Toc) scrollBy(visibleRows());
    else if (tab == Tab::Search) {
      searchScroll = std::min(std::max(0, static_cast<int>(searchResults.size()) - searchVisibleRows()),
                              searchScroll + searchVisibleRows());
      render();
    }
    else {
      const int total = tab == Tab::Audio ? BackgroundAudio::instance().audioTocCount()
                                          : tab == Tab::Bookmarks && bookmarks ? static_cast<int>(bookmarks->entries().size())
                                                                               : annotations ? static_cast<int>(annotations->records().size()) : 0;
      noteScroll = std::min(std::max(0, total - visibleRows()), noteScroll + visibleRows());
      render();
    }
    return;
  }
  if (swipeDown) {
    if (tab == Tab::Toc) scrollBy(-visibleRows());
    else if (tab == Tab::Search) {
      searchScroll = std::max(0, searchScroll - searchVisibleRows());
      render();
    }
    else {
      noteScroll = std::max(0, noteScroll - visibleRows());
      render();
    }
    return;
  }
  if (input.wasReleased(MappedInputManager::Button::Back)) {
    hide();
    return;
  }
  if (tab == Tab::Highlights || tab == Tab::Bookmarks) {
    const int total = tab == Tab::Bookmarks && bookmarks ? static_cast<int>(bookmarks->entries().size())
                                                         : annotations ? static_cast<int>(annotations->records().size()) : 0;
    const int rows = visibleRows();
    const int maxOffset = std::max(0, total - rows);
    if (input.wasPressed(MappedInputManager::Button::Left)) {
      noteScroll = std::max(0, noteScroll - rows);
      render();
      return;
    }
    if (input.wasPressed(MappedInputManager::Button::Right)) {
      noteScroll = std::min(maxOffset, noteScroll + rows);
      render();
      return;
    }
  }
  if (input.wasPressed(MappedInputManager::Button::Up)) {
    if (tab == Tab::Toc) scrollBy(-1);
    else if (tab == Tab::Search) {
      searchScroll = std::max(0, searchScroll - 1);
      render();
    }
    else { noteScroll = std::max(0, noteScroll - 1); render(); }
    return;
  }
  if (input.wasPressed(MappedInputManager::Button::Down)) {
    if (tab == Tab::Toc) scrollBy(1);
    else if (tab == Tab::Search) {
      searchScroll = std::min(std::max(0, static_cast<int>(searchResults.size()) - searchVisibleRows()),
                              searchScroll + 1);
      render();
    }
    else {
      const int total = tab == Tab::Audio ? BackgroundAudio::instance().audioTocCount()
                                          : tab == Tab::Bookmarks && bookmarks ? static_cast<int>(bookmarks->entries().size())
                                                                               : annotations ? static_cast<int>(annotations->records().size()) : 0;
      noteScroll = std::min(std::max(0, total - visibleRows()), noteScroll + 1);
      render();
    }
    return;
  }

  float tapX = 0.0f;
  float tapY = 0.0f;
  if (!input.wasTouchTapInScreen(renderer, tapX, tapY)) return;

  const int x = static_cast<int>(tapX * renderer.getScreenWidth());
  const int y = static_cast<int>(tapY * renderer.getScreenHeight());
  const int panelWidth = width();
  const int panelX = 20;
  const int panelY = top();
  const int panelHeight = height();
  if (x < panelX || x >= panelX + panelWidth || y < panelY || y >= panelY + panelHeight) {
    hide();
    return;
  }

  const int tabCount = BackgroundAudio::instance().hasAudioToc() ? 5 : 4;
  const int tabWidth = std::max(1, panelWidth / tabCount);
  if (y < panelY + headerHeight() && x < panelX + tabWidth * tabCount) {
    const int selectedTab = std::max(0, std::min(tabCount - 1, (x - panelX) / tabWidth));
    tab = static_cast<Tab>(selectedTab);
    noteScroll = 0;
    if (tab == Tab::Search) searchScroll = 0;
    render();
    return;
  }

  const ButtonBounds syncButton = syncButtonBounds();
  const int syncFooterY = panelY + panelHeight - footerHeight();
  if (tab == Tab::Toc && y >= syncFooterY && y < panelY + panelHeight &&
      x >= syncButton.x && x < syncButton.x + syncButton.width) {
    hide();
    if (onSync) onSync();
    return;
  }

  if ((tab == Tab::Highlights || tab == Tab::Bookmarks) && y >= syncFooterY && y < panelY + panelHeight) {
    const int total = tab == Tab::Bookmarks && bookmarks ? static_cast<int>(bookmarks->entries().size())
                                                         : annotations ? static_cast<int>(annotations->records().size()) : 0;
    const int rows = visibleRows();
    const int pageCount = std::max(1, (total + rows - 1) / rows);
    const int currentPage = std::min(pageCount, noteScroll / rows + 1);
    constexpr int caretSize = 30;
    constexpr int caretGap = 12;
    const int rightCaretX = panelX + panelWidth - padding - caretSize;
    const int leftCaretX = rightCaretX - caretGap - caretSize;
    constexpr int caretTouchPadding = 12;
    if (x >= leftCaretX - caretTouchPadding && x < leftCaretX + caretSize + caretTouchPadding) {
      noteScroll = std::max(0, (currentPage - 2) * rows);
      render();
      return;
    }
    if (x >= rightCaretX - caretTouchPadding && x < rightCaretX + caretSize + caretTouchPadding) {
      noteScroll = std::min(std::max(0, total - rows), currentPage * rows);
      render();
      return;
    }
    return;
  }

  if (tab == Tab::Search) {
    const int keyboardBottom = panelY + panelHeight;
    const int keyboardTop = searchKeyboardTop();
    const int searchX = 40;
    const int resultTop = panelY + headerHeight() + 12 + SearchText::height + 8;
    if (y >= keyboardTop && y < keyboardBottom && searchKeyboard.tap(renderer, keyboardTop, keyboardBottom, x, y,
                                                                        searchQuery)) {
      searchMessage.clear();
      if (searchKeyboard.consumeGo() && !searchQuery.empty() && onSearch) {
        INX_SERIAL.printf("[%lu] [EPUB-SEARCH] submit query=%s\n", millis(), searchQuery.c_str());
        hide();
        if (onSearchLoading) onSearchLoading();
        searchResults.clear();
        onSearch(searchQuery, searchResults);
        INX_SERIAL.printf("[%lu] [EPUB-SEARCH] results=%u\n", millis(),
                          static_cast<unsigned>(searchResults.size()));
        searchScroll = 0;
        if (onSearchNavigate) {
          onSearchNavigate(searchQuery, searchResults);
          return;
        }
        return;
      }
      renderSearchIncremental();
      return;
    }
    const int resultRowHeight = 54;
    if (x >= searchX && y >= resultTop && y < keyboardTop) {
      const int row = (y - resultTop) / resultRowHeight;
      const int index = searchScroll + row;
      if (row >= 0 && index < static_cast<int>(searchResults.size())) {
        const auto& result = searchResults[static_cast<size_t>(index)];
        selectNote(result.spineIndex, result.pageNumber);
      }
    }
    render();
    return;
  }

  if (tab == Tab::Audio) {
    const int footerY = panelY + panelHeight - footerHeight();
    if (y >= footerY) {
      const int left = panelX + padding;
      const int right = panelX + panelWidth - padding;
      const int slot = std::max(1, (right - left) / 5);
      const int control = std::max(0, std::min(4, (x - left) / slot));
      if (control == 0) BackgroundAudio::instance().audioSeekSeconds(-10);
      else if (control == 1) BackgroundAudio::instance().audioSelectChapter(BackgroundAudio::instance().audioCurrentChapter() - 1);
      else if (control == 2) BackgroundAudio::instance().audioTogglePlayback();
      else if (control == 3) BackgroundAudio::instance().audioSelectChapter(BackgroundAudio::instance().audioCurrentChapter() + 1);
      else BackgroundAudio::instance().audioSeekSeconds(10);
      render();
      return;
    }
    if (y < panelY + headerHeight()) return;
    const int row = (y - panelY - headerHeight()) / rowHeight();
    if (row >= 0 && row < visibleRows()) {
      const int index = noteScroll + row;
      BackgroundAudio::instance().audioSelectChapter(index);
      render();
    }
    return;
  }

  if (y < panelY + headerHeight()) return;
  const int row = (y - panelY - headerHeight()) / rowHeight();
  if (row < 0 || row >= visibleRows()) return;
  if (tab != Tab::Toc) {
    const int index = noteScroll + row;
    if (tab == Tab::Bookmarks && bookmarks && index < static_cast<int>(bookmarks->entries().size())) {
      const auto& item = bookmarks->entries()[static_cast<size_t>(index)];
      selectNote(item.spineIndex, item.pageNumber);
    } else if (tab == Tab::Highlights && annotations && index < static_cast<int>(annotations->records().size())) {
      const auto& item = annotations->records()[static_cast<size_t>(index)];
      selectNote(item.startSpine == EpubAnnotations::kWildcard ? 0 : item.startSpine, item.startPage);
    }
    return;
  }
  const int visibleIndex = scroll + row;
  if (visibleIndex >= static_cast<int>(visibleItems.size())) return;
  select(visibleItems[visibleIndex]);
}
