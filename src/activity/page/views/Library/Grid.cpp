#include "Grid.h"

#include <GfxRenderer.h>

#include <algorithm>
#include <cctype>
#include <string>
#include <utility>

#include "images/BookLarge.h"
#include "images/AudioFile.h"
#include "images/AudioFileLarge.h"
#include "images/FolderLarge.h"
#include "images/ImageLarge.h"
#include "images/Pdf72.h"
#include "images/Star.h"
#include "images/Txt72.h"
#include "state/SystemSetting.h"
#include "system/UiLayout.h"
#include "system/Fonts.h"
#include "system/MappedInputManager.h"
#include "../../navigation/Menu.h"

namespace views {
namespace library {

namespace {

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

bool isImage(const std::string& path) {
  std::string value = path;
  std::transform(value.begin(), value.end(), value.begin(), [](const unsigned char c) {
    return static_cast<char>(std::tolower(c));
  });
  const auto endsWith = [&value](const char* suffix) {
    const size_t length = std::char_traits<char>::length(suffix);
    return value.size() >= length && value.compare(value.size() - length, length, suffix) == 0;
  };
  return endsWith(".bmp") || endsWith(".jpg") || endsWith(".jpeg") || endsWith(".png");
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

void titleLines(const GfxRenderer& renderer, const std::string& value, const int font, const int width,
                std::string& first, std::string& second) {
  first.clear();
  second.clear();
  if (value.empty()) return;

  if (renderer.text.getWidth(font, value.c_str()) <= width) {
    first = value;
    return;
  }

  size_t split = value.find(' ');
  size_t best = std::string::npos;
  while (split != std::string::npos) {
    const std::string candidate = value.substr(0, split);
    if (renderer.text.getWidth(font, candidate.c_str()) > width) break;
    best = split;
    split = value.find(' ', split + 1);
  }

  if (best == std::string::npos) {
    first = renderer.text.truncate(font, value.c_str(), width);
    return;
  }

  first = value.substr(0, best);
  while (best < value.size() && value[best] == ' ') ++best;
  second = renderer.text.truncate(font, value.substr(best).c_str(), width);
}

void drawItemBadge(const GfxRenderer& renderer, const int x, const int y, const int width,
                   const std::string& label) {
  if (label.empty() || width < 8) return;
  constexpr int paddingX = 5;
  constexpr int paddingY = 3;
  constexpr int margin = 5;
  const int font = systemFontIdForPointSize(8);
  const int badgeWidth = renderer.text.getWidth(font, label.c_str()) + paddingX * 2;
  const int badgeHeight = renderer.text.getLineHeight(font) + paddingY * 2;
  const int badgeX = x + std::max(0, width - badgeWidth - margin);
  const int badgeY = y + margin;
  const bool rounded = SETTINGS.bitmapRoundedCorners != 0;
  const bool subtleRounded = SETTINGS.bitmapRoundedCorners == 2;
  renderer.rectangle.fill(badgeX, badgeY, badgeWidth, badgeHeight,
                          static_cast<int>(GfxRenderer::FillTone::Ink), rounded, subtleRounded);
  renderer.rectangle.render(badgeX, badgeY, badgeWidth, badgeHeight, false, rounded, subtleRounded);
  renderer.text.render(font, badgeX + paddingX, badgeY + paddingY, label.c_str(), false);
}

void drawItem(const GfxRenderer& renderer, const LibraryIndex::Book& item, const int x, const int y,
              const int width, const int height, const bool favorite) {
  // Grid cells are sized from the active logical display. The old 72 px icon
  // and 148 px cell cap was tuned for 480x800 devices and left large unused
  // bands on the 684x1216 Metalio portrait canvas.
  const int edgeInset = std::max(8, std::min(16, width / 16));
  const int labelGap = std::max(4, std::min(8, width / 32));
  const int labelHeight = std::max(36, std::min(64, height / 5));
  const int iconX = x + edgeInset;
  const int iconY = y + edgeInset;
  const int iconWidth = std::max(8, width - edgeInset * 2);
  const int iconHeight = std::max(8, height - labelHeight - labelGap - edgeInset * 2);
  const int iconLimit = std::max(72, std::min(120, width / 2));
  const int iconSize = std::min(iconLimit, std::max(32, std::min(iconWidth, iconHeight) - 12));
  const int drawX = iconX + (iconWidth - iconSize) / 2;
  const int drawY = iconY + (iconHeight - iconSize) / 2;
  const uint8_t* icon = item.type == LibraryIndex::Book::Type::FOLDER
                            ? FolderLarge
                            : (isImage(LibraryIndex::toStdString(item.path))
                                  ? ImageLarge
                                  : (isAudio(LibraryIndex::toStdString(item.path))
                                         ? AudioFile
                                         : (isPdf(LibraryIndex::toStdString(item.path))
                                         ? Pdf72
                                         : (isTxt(LibraryIndex::toStdString(item.path)) ? Txt72 : BookLarge))));
  // These library glyphs are 72x72 1-bit assets. Always use the scaler when
  // fitting them into the runtime-sized cell; treating the resized target as
  // the source stride produces corrupted/jibberish pixels.
  const int sourceSize = isAudio(LibraryIndex::toStdString(item.path)) ? 72 : 72;
  const uint8_t* sourceIcon = isAudio(LibraryIndex::toStdString(item.path)) ? AudioFileLarge : icon;
  renderer.bitmap.iconScaled(sourceIcon, drawX, drawY, sourceSize, sourceSize, iconSize, iconSize);
  drawItemBadge(renderer, x, y, width, LibraryIndex::toStdString(item.badge));
  if (favorite) renderer.bitmap.icon(Star, x + width - 30, y + 6, 24, 24);
  const int font = systemFontId();
  const int available = std::max(20, width - 10);
  std::string first;
  std::string second;
  titleLines(renderer, bookTitle(item), font, available, first, second);
  const int lineHeight = renderer.text.getLineHeight(font);
  const int lineCount = second.empty() ? 1 : 2;
  const int labelY = iconY + iconHeight + labelGap + (labelHeight - lineCount * lineHeight) / 2;
  const int firstWidth = renderer.text.getWidth(font, first.c_str());
  renderer.text.render(font, x + (width - firstWidth) / 2, labelY, first.c_str(), true);
  if (!second.empty()) {
    const int secondWidth = renderer.text.getWidth(font, second.c_str());
    renderer.text.render(font, x + (width - secondWidth) / 2, labelY + lineHeight, second.c_str(), true);
  }
}

}

Grid::Grid(GfxRenderer& renderer, MappedInputManager& mappedInput,
           const LibraryIndex::BookVector& items, std::function<void(int, bool)> select,
           std::function<bool(const LibraryIndex::Book&)> isFavorite,
           std::function<void(int, int)> outsideTap)
    : renderer(renderer), mappedInput(mappedInput), items(items), select(std::move(select)),
      isFavorite(std::move(isFavorite)),
      outsideTap(std::move(outsideTap)) {}

void Grid::reset() { page = 0; }

void Grid::setPage(const int value) { page = std::max(0, std::min(value, pageCount() - 1)); }

int Grid::top() const {
#if defined(FREEINK_DEVICE_METALIO_EINK4_PLUS) && FREEINK_DEVICE_METALIO_EINK4_PLUS
  return navigation::Menu::height - 60;
#else
  return navigation::Menu::height - 10;
#endif
}

int Grid::visibleHeight() const {
  int bottomInset = navigation::Menu::bottomInset();
#if defined(FREEINK_DEVICE_METALIO_EINK4_PLUS) && FREEINK_DEVICE_METALIO_EINK4_PLUS
  if (SETTINGS.hiddenMenu != 0) {
    // Metalio's library control bar is 50pt icons plus 30pt padding on each
    // side, so reserve its full 110pt height instead of the generic 70pt.
    bottomInset = UiLayout::ICON_SIZE + UiLayout::PAGE_INSET * 2;
  }
#else
  if (SETTINGS.hiddenMenu != 0) bottomInset = UiLayout::LIBRARY_BOTTOM_BAR_HEIGHT;
#endif
  return std::max(1, renderer.getScreenHeight() - top() - bottomInset - 30);
}

int Grid::pageCount() const {
  return std::max(1, (static_cast<int>(items.size()) + itemsPerPage - 1) / itemsPerPage);
}

void Grid::itemBounds(const int index, int& x, int& y, int& width, int& height) const {
  const int availableWidth = renderer.getScreenWidth() - margin * 2;
  const int availableHeight = visibleHeight();
  const int cellWidth = (availableWidth - gapX * (columns - 1)) / columns;
  const int cellHeight = (availableHeight - minGapY * (rows - 1)) / rows;
  // Use the whole available cell. The previous maxFrame=148 made the same
  // 3x4 layout look balanced on 480x800, but created very large horizontal
  // and vertical gaps on the larger Metalio display.
  width = std::max(40, cellWidth);
  height = std::max(96, cellHeight);
  const int remainingWidth = availableWidth - columns * width;
  const int actualGapX = std::max(gapX, remainingWidth / (columns - 1));
  const int remainingHeight = availableHeight - rows * height;
  const int actualGapY = std::max(minGapY, remainingHeight / (rows - 1));
  const int blockWidth = columns * width + (columns - 1) * actualGapX;
  const int blockHeight = rows * height + (rows - 1) * actualGapY;
  const int left = margin + std::max(0, (availableWidth - blockWidth) / 2);
  const int startY = top() + std::max(0, (availableHeight - blockHeight) / 2);
  x = left + (index % columns) * (width + actualGapX);
  y = startY + (index / columns) * (height + actualGapY);
}

int Grid::itemAt(const int x, const int y) const {
  const int count = std::min(itemsPerPage, static_cast<int>(items.size()) - page * itemsPerPage);
  for (int index = 0; index < count; ++index) {
    int itemX = 0;
    int itemY = 0;
    int itemWidth = 0;
    int itemHeight = 0;
    itemBounds(index, itemX, itemY, itemWidth, itemHeight);
    if (x >= itemX && x < itemX + itemWidth && y >= itemY && y < itemY + itemHeight) {
      return page * itemsPerPage + index;
    }
  }
  return -1;
}

bool Grid::handleInput() {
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

void Grid::render() const {
  const int start = page * itemsPerPage;
  const int count = std::min(itemsPerPage, static_cast<int>(items.size()) - start);
  for (int index = 0; index < count; ++index) {
    int x = 0;
    int y = 0;
    int width = 0;
    int height = 0;
    itemBounds(index, x, y, width, height);
    const LibraryIndex::Book& item = items[static_cast<size_t>(start + index)];
    drawItem(renderer, item, x, y, width, height, isFavorite && isFavorite(item));
  }

  const int totalPages = pageCount();
  if (totalPages > 1) {
    const int trackTop = top() + 4;
    const int trackHeight = std::max(1, visibleHeight() - 8);
    const int thumbHeight = std::max(18, trackHeight / totalPages);
    const int thumbRange = std::max(0, trackHeight - thumbHeight);
    const int thumbY = trackTop + thumbRange * page / (totalPages - 1);
    const int x = renderer.getScreenWidth() - 7;
    renderer.rectangle.fill(x, trackTop, 3, trackHeight,
                            static_cast<int>(GfxRenderer::FillTone::Gray), false);
    renderer.rectangle.fill(x, thumbY, 3, thumbHeight, true);
  }
}

}
}
