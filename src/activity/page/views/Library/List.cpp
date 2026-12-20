#include "List.h"

#include <GfxRenderer.h>

#include <algorithm>
#include <string>
#include <utility>

#include "images/BookSmall.h"
#include "images/AudioFile.h"
#include "images/Folder.h"
#include "images/Pdf24.h"
#include "images/Star.h"
#include "images/Txt24.h"
#include "system/Fonts.h"
#include "system/MappedInputManager.h"
#include "../../navigation/Menu.h"

namespace views {
namespace library {

namespace {

int libraryBottomBarHeight() {
#if defined(FREEINK_DEVICE_METALIO_EINK4_PLUS) && FREEINK_DEVICE_METALIO_EINK4_PLUS
  // Library::center() uses a 40px icon with the 30px Metalio page inset on
  // both sides, so its actual bottom control bar is 100px tall.
  return UiLayout::ICON_SIZE + UiLayout::PAGE_INSET * 2;
#else
  return UiLayout::LIBRARY_BOTTOM_BAR_HEIGHT;
#endif
}

std::string bookTitle(const LibraryIndex::Book& book) {
  std::string title = LibraryIndex::toStdString(book.title);
  if (title.empty()) {
    const std::string path = LibraryIndex::toStdString(book.path);
    const size_t slash = path.find_last_of('/');
    const size_t start = slash == std::string::npos ? 0 : slash + 1;
    const size_t dot = path.find_last_of('.');
    const size_t end = dot == std::string::npos || dot < start ? path.size() : dot;
    title = path.substr(start, end - start);
  }
  return book.author.empty() ? title : LibraryIndex::toStdString(book.author) + " - " + title;
}

bool isPdf(const std::string& path) {
  std::string value = path;
  std::transform(value.begin(), value.end(), value.begin(), [](const unsigned char c) {
    return static_cast<char>(std::tolower(c));
  });
  return value.size() >= 4 && value.compare(value.size() - 4, 4, ".pdf") == 0;
}

bool isTxt(const std::string& path) {
  std::string value = path;
  std::transform(value.begin(), value.end(), value.begin(), [](const unsigned char c) {
    return static_cast<char>(std::tolower(c));
  });
  return value.size() >= 4 && value.compare(value.size() - 4, 4, ".txt") == 0;
}

bool isAudio(const std::string& path) {
  std::string value = path;
  std::transform(value.begin(), value.end(), value.begin(), [](const unsigned char c) {
    return static_cast<char>(std::tolower(c));
  });
  return (value.size() >= 4 && value.compare(value.size() - 4, 4, ".mp3") == 0) ||
         (value.size() >= 4 && value.compare(value.size() - 4, 4, ".m4a") == 0) ||
         (value.size() >= 4 && value.compare(value.size() - 4, 4, ".m4b") == 0);
}

}

List::List(GfxRenderer& renderer, MappedInputManager& mappedInput,
           const LibraryIndex::BookVector& items, std::function<void(int, bool)> select,
           std::function<bool(const LibraryIndex::Book&)> isFavorite,
           std::function<void(int, int)> outsideTap)
    : renderer(renderer), mappedInput(mappedInput), items(items), select(std::move(select)),
      isFavorite(std::move(isFavorite)),
      outsideTap(std::move(outsideTap)) {}

void List::reset() { page = 0; }

void List::setPage(const int value) { page = std::max(0, std::min(value, pageCount() - 1)); }

int List::top() const { return navigation::Menu::height - UiLayout::PAGE_INSET/2; }

int List::availableHeight() const {
  const int bottomInset = SETTINGS.hiddenMenu != 0 ? libraryBottomBarHeight()
                                                   : navigation::Menu::bottomInset();
  return std::max(1, renderer.getScreenHeight() - top() - bottomInset);
}

int List::itemsPerPage() const {
#if defined(FREEINK_DEVICE_EEGO_A4) && FREEINK_DEVICE_EEGO_A4
  // Eego's shorter panel gets nine taller rows while the row geometry remains
  // evenly distributed across the available content area.
  return 9;
#else
  // Keep pagination predictable: the list has ten slots per page and the
  // available content height is distributed across those slots below.
  return 10;
#endif
}

int List::rowTop(const int row) const {
  return top() + (availableHeight() * row) / itemsPerPage();
}

int List::rowHeight(const int row) const { return rowTop(row + 1) - rowTop(row); }

int List::pageCount() const {
  const int rows = itemsPerPage();
  return std::max(1, (static_cast<int>(items.size()) + rows - 1) / rows);
}

int List::itemAt(const int x, const int y) const {
  (void)x;
  const int contentHeight = availableHeight();
  const int rows = itemsPerPage();
  if (y < top() || y >= top() + contentHeight) return -1;
  const int row = ((y - top()) * rows) / contentHeight;
  const int index = page * rows + row;
  return index >= 0 && index < static_cast<int>(items.size()) ? index : -1;
}

bool List::handleInput() {
  if (mappedInput.wasTouchSwipeUp() || mappedInput.wasPressed(MappedInputManager::Button::Down) ||
      mappedInput.wasPressed(MappedInputManager::Button::PageForward)) {
    page = page + 1 < pageCount() ? page + 1 : 0;
    return true;
  }
  if (mappedInput.wasTouchSwipeDown() || mappedInput.wasPressed(MappedInputManager::Button::Up) ||
      mappedInput.wasPressed(MappedInputManager::Button::PageBack)) {
    if (page > 0) --page;
    return true;
  }
  if (!mappedInput.hasTouch()) return false;

  float tapNx = 0.0f;
  float tapNy = 0.0f;
  if (!mappedInput.wasTouchTapInScreen(renderer, tapNx, tapNy)) return false;
  const int tapX = static_cast<int>(tapNx * renderer.getScreenWidth());
  const int tapY = static_cast<int>(tapNy * renderer.getScreenHeight());
  const int index = itemAt(tapX, tapY);
  if (index >= 0) {
    if (select) select(index, mappedInput.lastTouchHeldMs() >= 500);
    return true;
  }
  if (outsideTap) outsideTap(tapX, tapY);
  return true;
}

void List::render() const {
  const int rows = itemsPerPage();
  const int start = page * rows;
  const int count = std::min(rows, static_cast<int>(items.size()) - start);
  const int width = renderer.getScreenWidth();
  const int font = systemFontId();
  for (int row = 0; row < count; ++row) {
    const int index = start + row;
    const int y = rowTop(row);
    const int currentRowHeight = rowHeight(row);
    const LibraryIndex::Book& item = items[static_cast<size_t>(index)];
    const bool favorite = isFavorite && isFavorite(item);
    const uint8_t* icon = item.type == LibraryIndex::Book::Type::FOLDER
                              ? Folder
                              : (isAudio(LibraryIndex::toStdString(item.path))
                                     ? AudioFile
                                     : (isPdf(LibraryIndex::toStdString(item.path))
                                     ? Pdf24
                                     : (isTxt(LibraryIndex::toStdString(item.path)) ? Txt24 : BookSmall)));
    renderer.bitmap.iconScaled(icon, sideMargin, y + (currentRowHeight - 24) / 2,
                               item.type == LibraryIndex::Book::Type::FOLDER ? 24 :
                               (isAudio(LibraryIndex::toStdString(item.path)) ? 40 : 24),
                               item.type == LibraryIndex::Book::Type::FOLDER ? 24 :
                               (isAudio(LibraryIndex::toStdString(item.path)) ? 40 : 24),
                               24, 24);
    constexpr int favoriteSize = 24;
    const int textX = sideMargin + 34;
    const int available = std::max(40, width - textX - sideMargin - (favorite ? favoriteSize + 10 : 0));
    const std::string label = renderer.text.truncate(font, bookTitle(item).c_str(), available);
    renderer.text.render(font, textX, y + (currentRowHeight - renderer.text.getLineHeight(font)) / 2, label.c_str(), true);
    if (favorite) renderer.bitmap.icon(Star, width - sideMargin - favoriteSize,
                                       y + (currentRowHeight - favoriteSize) / 2,
                                       favoriteSize, favoriteSize);
    if (row + 1 < count) {
      renderer.line.render(sideMargin, y + currentRowHeight - 1, width - sideMargin, y + currentRowHeight - 1, true,
                           LineRender::Style::Dotted);
    }
  }

  const int totalPages = pageCount();
  if (totalPages > 1) {
    const int trackTop = top() + 4;
    const int trackHeight = std::max(1, availableHeight() - 8);
    const int thumbHeight = std::max(18, trackHeight / totalPages);
    const int thumbRange = std::max(0, trackHeight - thumbHeight);
    const int thumbY = trackTop + thumbRange * page / (totalPages - 1);
    const int x = width - 7;
    renderer.rectangle.fill(x, trackTop, 3, trackHeight,
                            static_cast<int>(GfxRenderer::FillTone::Gray), false);
    renderer.rectangle.fill(x, thumbY, 3, thumbHeight, true);
  }
}

}
}
