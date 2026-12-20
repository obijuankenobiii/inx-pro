#include "Thumb.h"

#include <Arduino.h>
#include <BitmapRender.h>
#include <GfxRenderer.h>
#include <ImageRender.h>
#include <SDCardManager.h>

#include <algorithm>
#include <cmath>
#include <cctype>
#include <functional>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>

#include "state/SystemSetting.h"
#include "state/BookProgress.h"
#include "state/RecentBooks.h"
#include "images/AudioFile.h"
#include "images/Star.h"
#include "system/UiLayout.h"
#include "system/Fonts.h"
#include "system/MappedInputManager.h"
#include "util/SdIoMutex.h"
#include "util/AudioFolderCover.h"
#include "../../navigation/Menu.h"

namespace views {
namespace library {

namespace {

constexpr int kThumbnailVerticalInset = 5;
constexpr int kThumbnailBottomInset = 0;
constexpr int kThumbnailOverlayHeightExtra = 5;

int contentBottomInset(const ThumbLayout& layout) {
  if (layout.columns == 2 && layout.rows == 2) {
    return navigation::Menu::bottomHeight;
  }
  return SETTINGS.hiddenMenu != 0 ? UiLayout::LIBRARY_BOTTOM_BAR_HEIGHT : navigation::Menu::bottomInset();
}

bool thumbnailStackEnabled(const ThumbLayout& layout) {
  return layout.thumbnailTitleOverlay && !(layout.columns == 2 && layout.rows == 2);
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

BitmapRender::RoundedOutside thumbnailRoundedOutside() {
  if (SETTINGS.bitmapRoundedCorners == 2) return BitmapRender::RoundedOutside::SubtlePaperOutside;
  if (SETTINGS.bitmapRoundedCorners != 0) return BitmapRender::RoundedOutside::PaperOutside;
  return BitmapRender::RoundedOutside::None;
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

std::string folderTitle(const LibraryIndex::Book& folder) {


  if (folder.hasMetadata && !folder.title.empty()) return LibraryIndex::toStdString(folder.title);
  const std::string path = LibraryIndex::toStdString(folder.path);
  if (path == "/" || path.empty()) return "Library";
  const size_t end = path.find_last_not_of('/');
  if (end == std::string::npos) return "Library";
  const size_t slash = path.find_last_of('/', end);
  const size_t start = slash == std::string::npos ? 0 : slash + 1;
  return path.substr(start, end - start + 1);
}

void drawTitle(const GfxRenderer& renderer, const std::string& value, const int x, const int y, const int width,
               const int font, const EpdFontFamily::Style style = EpdFontFamily::REGULAR) {
  const std::string title = renderer.text.truncate(font, value.c_str(), std::max(8, width), style);
  renderer.text.render(font, x, y, title.c_str(), true, style);
}

void drawFavoriteBadge(const GfxRenderer& renderer, const int x, const int y, const int width, const int height,
                       const bool favorite,
                       const bool topRight = true, const bool bottomRight = false) {
  if (!favorite) return;
  constexpr int iconSize = 24;
  constexpr int badgePadding = 5;
  constexpr int badgeMargin = 5;
  constexpr int badgeSize = iconSize + badgePadding * 2;
  const int badgeX = topRight ? x + std::max(0, width - badgeSize - badgeMargin) : x + badgeMargin;
  const int badgeY = bottomRight ? y + std::max(0, height - badgeSize - badgeMargin) : y + badgeMargin;
  const bool rounded = SETTINGS.bitmapRoundedCorners != 0;
  const bool subtleRounded = SETTINGS.bitmapRoundedCorners == 2;
  renderer.rectangle.fill(badgeX, badgeY, badgeSize, badgeSize, static_cast<int>(GfxRenderer::FillTone::Ink), rounded,
                          subtleRounded);
  renderer.rectangle.render(badgeX, badgeY, badgeSize, badgeSize, false, rounded, subtleRounded);
  renderer.bitmap.icon(Star, badgeX + badgePadding, badgeY + badgePadding, iconSize, iconSize,
                       BitmapRender::Orientation::None, true);
}

void drawFavoriteBadgeAt(const GfxRenderer& renderer, const int x, const int y) {
  constexpr int iconSize = 24;
  constexpr int badgePadding = 5;
  constexpr int badgeSize = iconSize + badgePadding * 2;
  const bool rounded = SETTINGS.bitmapRoundedCorners != 0;
  const bool subtleRounded = SETTINGS.bitmapRoundedCorners == 2;
  renderer.rectangle.fill(x, y, badgeSize, badgeSize, static_cast<int>(GfxRenderer::FillTone::Ink), rounded,
                          subtleRounded);
  renderer.rectangle.render(x, y, badgeSize, badgeSize, false, rounded, subtleRounded);
  renderer.bitmap.icon(Star, x + badgePadding, y + badgePadding, iconSize, iconSize,
                       BitmapRender::Orientation::None, true);
}

void drawFolderBookCountBadge(const GfxRenderer& renderer, const int x, const int y, const int width,
                              const int height, const int bookCount, const bool fixedMedium = false) {
  if (bookCount <= 0 || width < 8 || height < 8) return;
  constexpr int margin = 5;
  const int font = fixedMedium ? systemFontIdForPointSize(12) : systemFontId();
  const std::string label = std::to_string(bookCount);
  const int textWidth = renderer.text.getWidth(font, label.c_str());
  const int diameter = std::max(renderer.text.getLineHeight(font) + 8, textWidth + 12);
  const int radius = diameter / 2;
  const int centerX = x + width - radius - margin;
  const int centerY = y + margin + radius;
  renderer.circle.render(centerX, centerY, radius, false);
  renderer.circle.render(centerX, centerY, std::max(1, radius - 2), true);
  renderer.text.render(font, centerX - textWidth / 2, centerY - renderer.text.getLineHeight(font) / 2,
                       label.c_str(), false);
}

int imageHeightForLayout(const ThumbLayout& layout, const int cellHeight, const int titleHeight, const int padding) {
  const int availableHeight = std::max(8, cellHeight - padding * 2);
  if (layout.fixedImageHeight > 0) return std::min(availableHeight, layout.fixedImageHeight);
  if (layout.thumbnailTitleOverlay) {
    return std::max(8, cellHeight - kThumbnailVerticalInset - kThumbnailBottomInset +
                           kThumbnailOverlayHeightExtra);
  }
  return std::max(8, cellHeight - titleHeight - padding * 2 - layout.imageHeightReduction);
}

int imageWidthForLayout(const ThumbLayout& layout, const int cellWidth, const int padding) {
  return std::max(8, cellWidth - padding * 2 - layout.imageWidthReduction);
}

int bookImageWidthForLayout(const ThumbLayout& layout, const int cellWidth, const int padding) {
  return std::max(8, cellWidth - padding * 2 - layout.bookImageWidthReduction);
}

int imageTopForLayout(const ThumbLayout& layout, const int cellY, const int padding) {
  return layout.thumbnailTitleOverlay ? cellY + kThumbnailVerticalInset : cellY + padding;
}

int imageXForLayout(const ThumbLayout& layout, const int cellX, const int cellWidth, const int imageWidth) {
#if defined(FREEINK_DEVICE_EEGO_A4) && FREEINK_DEVICE_EEGO_A4
  if (layout.columns == 2 && layout.rows == 2) {
    return cellX + (cellWidth - imageWidth) / 2;
  }
#endif
  return layout.thumbnailTitleOverlay ? cellX + cellWidth - imageWidth
                                      : cellX + (cellWidth - imageWidth) / 2;
}

void adjustStackedImageGeometry(const bool stacked, int& imageX) {
  if (!stacked) return;
  constexpr int leftMargin = 20;
  constexpr int stackExtent = 14;
  const int minimumImageX = leftMargin + stackExtent;
  if (imageX >= minimumImageX) return;
  imageX = minimumImageX;
}

bool insideLeftRoundedRect(const int pixelX, const int pixelY, const int x, const int y, const int width,
                           const int height) {
  if (width < 3 || height < 3) return true;
  constexpr int radius = 2;
  if (pixelY < y + radius) {
    const int dy = radius - 1 - (pixelY - y);
    const int span = static_cast<int>(std::sqrt(static_cast<double>(radius * radius - dy * dy)));
    return pixelX >= x + radius - span;
  }
  if (pixelY >= y + height - radius) {
    const int dy = radius - 1 - (y + height - 1 - pixelY);
    const int span = static_cast<int>(std::sqrt(static_cast<double>(radius * radius - dy * dy)));
    return pixelX >= x + radius - span;
  }
  return true;
}

void drawBlackDitherRect(const GfxRenderer& renderer, const int x, const int y, const int width, const int height,
                         const bool roundedLeft) {
  if (width < 1 || height < 1) return;
  constexpr int ditherSpacing = 1;
  const int x1 = std::max(0, x);
  const int y1 = std::max(0, y);
  const int x2 = std::min(renderer.getScreenWidth(), x + width);
  const int y2 = std::min(renderer.getScreenHeight(), y + height);
  for (int pixelY = y1; pixelY < y2; ++pixelY) {
    for (int pixelX = x1; pixelX < x2; ++pixelX) {
      if (roundedLeft && !insideLeftRoundedRect(pixelX, pixelY, x, y, width, height)) {
        renderer.drawPixel(pixelX, pixelY, false);
      } else if (pixelX == x || pixelX == x + width - 1 || pixelY == y || pixelY == y + height - 1) {
        renderer.drawPixel(pixelX, pixelY, true);
      } else {
        renderer.drawPixel(pixelX, pixelY,
                           (((pixelX - x) / ditherSpacing) + ((pixelY - y) / ditherSpacing)) % 2 == 0);
      }
    }
  }
}

void drawThumbnailStack(const GfxRenderer& renderer, const int x, const int y, const int width, const int height) {
  if (width < 8 || height < 8) return;
  constexpr int stackWidth = 5;
  constexpr int stackOffset = 7;
  constexpr int sideInset = 8;
  constexpr int leftMargin = 20;
  const bool rounded = SETTINGS.bitmapRoundedCorners != 0;
  drawBlackDitherRect(renderer, std::max(leftMargin, x - stackOffset * 2), y + sideInset * 2, stackWidth,
                      height - sideInset * 4, rounded);
  drawBlackDitherRect(renderer, std::max(leftMargin, x - stackOffset), y + sideInset, stackWidth,
                      height - sideInset * 2, rounded);
}

void drawThumbnailTitleOverlay(const GfxRenderer& renderer, const std::string& value, const int x, const int y,
                               const int width, const int height) {
  if (width < 8 || height < 8) return;
  const int font = systemFontId();
  const int lineHeight = renderer.text.getLineHeight(font);
  const int panelHeight = std::min(height / 2, std::max(lineHeight + 12, 44));
  const int panelY = y + height - panelHeight;
  const bool whitePixel = renderer.isDarkMode() && !renderer.isImageRendering();
  for (int pixelY = panelY; pixelY < panelY + panelHeight; ++pixelY) {
    for (int pixelX = x; pixelX < x + width; ++pixelX) {
      if ((pixelX & 1) == (pixelY & 1)) renderer.drawPixel(pixelX, pixelY, whitePixel);
    }
  }
  constexpr int horizontalMargin = 10;
  const int textWidth = std::max(8, width - horizontalMargin * 2);
  const std::string title = renderer.text.truncate(font, value.c_str(), textWidth);
  const int textY = panelY + std::max(0, (panelHeight - lineHeight) / 2);
  renderer.text.render(font, x + horizontalMargin, textY, title.c_str(), true);
}

void drawThumbnailPlaceholderTitle(const GfxRenderer& renderer, const std::string& value, const int x, const int y,
                                   const int width, const int height) {
  if (width < 8 || height < 8) return;
  const int font = systemFontId();
  const int lineHeight = renderer.text.getLineHeight(font);
  constexpr int horizontalMargin = 10;
  const int textWidth = std::max(8, width - horizontalMargin * 2);
  const std::string title = renderer.text.truncate(font, value.c_str(), textWidth);
  const int renderedWidth = renderer.text.getWidth(font, title.c_str());
  const int textX = x + std::max(0, (width - renderedWidth) / 2);
  const int textY = y + std::max(0, (height - lineHeight) / 2);
  renderer.text.render(font, textX, textY, title.c_str(), true);
}

void drawItemBadge(const GfxRenderer& renderer, const int x, const int y, const int width, const int height,
                   const std::string& label) {
  if (label.empty() || width < 8 || height < 8) return;
  constexpr int paddingX = 6;
  constexpr int paddingY = 4;
  constexpr int margin = 5;
  const int font = systemFontIdForPointSize(8);
  const int maxTextWidth = std::max(1, width - paddingX * 2);
  const std::string shown = renderer.text.truncate(font, label.c_str(), maxTextWidth);
  const int badgeWidth = std::min(width, renderer.text.getWidth(font, shown.c_str()) + paddingX * 2);
  const int badgeHeight = std::min(height, renderer.text.getLineHeight(font) + paddingY * 2);
  const int badgeX = x + std::max(0, width - badgeWidth - std::min(margin, width - badgeWidth));
  const int badgeY = y + std::min(margin, height - badgeHeight);
  const bool rounded = SETTINGS.bitmapRoundedCorners != 0;
  const bool subtleRounded = SETTINGS.bitmapRoundedCorners == 2;
  renderer.rectangle.fill(badgeX, badgeY, badgeWidth, badgeHeight,
                          static_cast<int>(GfxRenderer::FillTone::Ink), rounded, subtleRounded);
  renderer.rectangle.render(badgeX, badgeY, badgeWidth, badgeHeight, false, rounded, subtleRounded);
  renderer.text.render(font, badgeX + std::min(paddingX, badgeWidth / 2),
                       badgeY + std::max(0, (badgeHeight - renderer.text.getLineHeight(font)) / 2), shown.c_str(), false);
}

void drawProgressAndFavoriteBadges(const GfxRenderer& renderer, const int x, const int y, const int width,
                                   const std::string& label, const bool favorite) {
  if (label.empty() || width < 8) return;
  constexpr int badgeSize = 35;
  constexpr int favoriteBadgeSize = 34;
  constexpr int gap = 4;
  constexpr int margin = 5;
  constexpr int paddingX = 6;
  const int font = systemFontIdForPointSize(8);
  const std::string shown = renderer.text.truncate(font, label.c_str(), std::max(1, width - paddingX * 2));
  const int badgeWidth = std::max(badgeSize, renderer.text.getWidth(font, shown.c_str()) + paddingX * 2);
  const int progressX = x + std::max(0, width - badgeWidth - margin);
  const int badgeY = y + margin;
  const bool rounded = SETTINGS.bitmapRoundedCorners != 0;
  const bool subtleRounded = SETTINGS.bitmapRoundedCorners == 2;
  if (favorite) {
    const int favoriteX = progressX - gap - favoriteBadgeSize;
    if (favoriteX >= x) drawFavoriteBadgeAt(renderer, favoriteX, badgeY);
  }
  renderer.rectangle.fill(progressX, badgeY, badgeWidth, badgeSize,
                          static_cast<int>(GfxRenderer::FillTone::Ink), rounded, subtleRounded);
  renderer.rectangle.render(progressX, badgeY, badgeWidth, badgeSize, false, rounded, subtleRounded);
  renderer.text.render(font, progressX + paddingX,
                       badgeY + std::max(0, (badgeSize - renderer.text.getLineHeight(font)) / 2), shown.c_str(), false);
}

std::string parent(const std::string& path) {
  const size_t slash = path.find_last_of('/');
  if (slash == std::string::npos || slash == 0) return "/";
  return path.substr(0, slash);
}

std::unordered_set<std::string>& failedThumbnailPaths();

std::string imagePathForBook(const std::string& bookPath) {
  std::string lowerPath = bookPath;
  std::transform(lowerPath.begin(), lowerPath.end(), lowerPath.begin(), [](const unsigned char c) {
    return static_cast<char>(std::tolower(c));
  });
  const auto hasSuffix = [&lowerPath](const char* suffix) {
    const size_t length = std::char_traits<char>::length(suffix);
    return lowerPath.size() >= length && lowerPath.compare(lowerPath.size() - length, length, suffix) == 0;
  };
  // Standalone images are their own thumbnail source. Check this before
  // folder-cover lookup so a directory cover cannot replace the selected file.
  if (hasSuffix(".jpg") || hasSuffix(".jpeg") || hasSuffix(".png") || hasSuffix(".bmp")) return bookPath;

  const std::string folderCover = AudioFolderCover::find(bookPath);
  if (!folderCover.empty() && failedThumbnailPaths().find(folderCover) == failedThumbnailPaths().end()) {
    return folderCover;
  }

  std::string extension = bookPath;
  std::transform(extension.begin(), extension.end(), extension.begin(), [](const unsigned char c) {
    return static_cast<char>(std::tolower(c));
  });
  const bool xtc = extension.size() >= 4 && extension.substr(extension.size() - 4) == ".xtc";
  const char* roots[] = {xtc ? "/.metadata/xtc" : "/.metadata/epub",
                         xtc ? "/.metadata/epub" : "/.metadata/xtc"};
  const char* names[] = {"thumb.jpg", "thumb.png", "thumb.bmp", "cover.jpg", "cover.png", "cover.bmp"};
  for (const char* root : roots) {
    const std::string directory = std::string(root) + "/" + std::to_string(std::hash<std::string>{}(bookPath));
    for (const char* name : names) {
      const std::string path = directory + "/" + name;
      if (SdMan.exists(path.c_str()) && failedThumbnailPaths().find(path) == failedThumbnailPaths().end()) return path;
    }
    const std::string displayCache = directory + "/library.idrc";
    const std::string coverCache = directory + "/cover.idrc";
    if (SdMan.exists(displayCache.c_str()) || SdMan.exists(coverCache.c_str())) {
      return directory + "/cover.jpg";
    }
  }
  return {};
}

bool isGeneratedThumbnailPath(const std::string& path) {
  const size_t slash = path.find_last_of('/');
  const std::string name = slash == std::string::npos ? path : path.substr(slash + 1);
  return name == "thumb.jpg" || name == "thumb.png" || name == "thumb.bmp";
}

bool isPngPath(const std::string& path) {
  const size_t dot = path.find_last_of('.');
  if (dot == std::string::npos) return false;
  std::string extension = path.substr(dot);
  std::transform(extension.begin(), extension.end(), extension.begin(), [](const unsigned char c) {
    return static_cast<char>(std::tolower(c));
  });
  return extension == ".png";
}

std::unordered_set<std::string>& failedThumbnailPaths() {
  static std::unordered_set<std::string> paths;
  return paths;
}

std::vector<std::string> siblingImagePaths(const std::string& path) {
  const size_t slash = path.find_last_of('/');
  if (slash == std::string::npos) return {};
  const std::string directory = path.substr(0, slash);
  const char* names[] = {"thumb.jpg", "thumb.png", "thumb.bmp", "cover.jpg", "cover.png", "cover.bmp"};
  std::vector<std::string> paths;
  for (const char* name : names) {
    const std::string candidate = directory + "/" + name;
    if (candidate != path && SdMan.exists(candidate.c_str()) &&
        failedThumbnailPaths().find(candidate) == failedThumbnailPaths().end()) {
      paths.push_back(candidate);
    }
  }
  return paths;
}

bool deferredSourceCacheMayExist(const std::string& path) {
  if (SdMan.exists(path.c_str())) return true;
  const size_t slash = path.find_last_of('/');
  if (slash == std::string::npos) return false;
  // Generated cover paths can be absent while their pre-rendered cover cache
  // is present. Keep that useful path, but avoid probing the full book-cache
  // hierarchy for a dead cover filename before trying its thumb sibling.
  return SdMan.exists((path.substr(0, slash) + "/cover.idrc").c_str());
}

std::string folderImagePath(const std::string& folder) {
  const char* names[] = {"thumb.jpg", "thumb.png", "thumb.bmp", "cover.jpg", "cover.png", "cover.bmp"};
  const std::string base = folder == "/" ? std::string() : folder;
  for (const char* name : names) {
    const std::string path = base + "/" + name;
    if (SdMan.exists(path.c_str()) && failedThumbnailPaths().find(path) == failedThumbnailPaths().end()) return path;
  }
  return imagePathForBook(folder);
}

void drawContrastFrame(GfxRenderer& renderer, const int x, const int y, const int width, const int height,
                       const BitmapRender::RoundedOutside roundedOutside) {
  if (width < 1 || height < 1) return;
  const bool rounded = roundedOutside != BitmapRender::RoundedOutside::None;
  const bool subtle = roundedOutside == BitmapRender::RoundedOutside::SubtlePaperOutside ||
                      roundedOutside == BitmapRender::RoundedOutside::SubtleSparseInkAlignedOutside;
  renderer.rectangle.render(x, y, width, height, true, rounded, subtle);




  if (!rounded && width > 3 && height > 3) {
    renderer.rectangle.render(x + 1, y + 1, width - 2, height - 2, false, rounded, subtle);
  }
}

int folderBookCount(const std::string& folder, const LibraryIndex::BookVector& books) {
  const std::string prefix = folder == "/" ? "/" : folder + "/";
  return static_cast<int>(std::count_if(books.begin(), books.end(), [&prefix](const LibraryIndex::Book& book) {
    return book.type == LibraryIndex::Book::Type::BOOK &&
           LibraryIndex::toStdString(book.path).compare(0, prefix.size(), prefix) == 0;
  }));
}

int folderBookCount(const LibraryIndex::Book& folder, const LibraryIndex::BookVector& books) {
  return folder.hasMetadata ? folder.bookCount : folderBookCount(LibraryIndex::toStdString(folder.path), books);
}

const LibraryIndex::Book* singleBookInFolder(const std::string& folder,
                                             const LibraryIndex::BookVector& books) {
  const std::string prefix = folder == "/" ? "/" : folder + "/";
  const LibraryIndex::Book* result = nullptr;
  for (const LibraryIndex::Book& book : books) {
    if (book.type != LibraryIndex::Book::Type::BOOK ||
        LibraryIndex::toStdString(book.path).compare(0, prefix.size(), prefix) != 0) continue;
    if (result != nullptr) return nullptr;
    result = &book;
  }
  return result;
}

int folderChildCount(const std::string& folder, const LibraryIndex::BookVector& books) {
  return static_cast<int>(std::count_if(books.begin(), books.end(), [&folder](const LibraryIndex::Book& book) {
    return book.type == LibraryIndex::Book::Type::FOLDER &&
           parent(LibraryIndex::toStdString(book.path)) == folder;
  }));
}

bool cover(GfxRenderer& renderer, const std::string& path, const int x, const int y, const int width,
           const int height, const BitmapRender::RoundedOutside roundedOutside,
           const bool frame = true, const bool cropToFill = false,
           const uint8_t cacheVariant = 0, const bool persistTargetCache = false) {
  if (path.empty() || width < 8 || height < 8) return false;
  const unsigned long renderStartedAt = micros();
  unsigned long targetCacheUs = 0;
  unsigned long sourceCacheUs = 0;
  unsigned long directDecodeUs = 0;
  unsigned long fallbackDecodeUs = 0;
  const bool deferredAtStart = renderer.shouldDeferImageDecode();
  ImageRender::Options options;
  options.cropToFill = cropToFill;
  options.cropAnchorX = 0.5f;



  options.useDisplayCache = true;
  options.asyncDisplayCache = true;
  options.cacheNamespace = ImageDisplayCacheNamespace::Library;
  options.cacheVariant = cacheVariant;
  options.roundedOutside = roundedOutside;
  const ImageRender image = ImageRender::create(renderer, path);
  const bool generatedThumbnail = isGeneratedThumbnailPath(path);
  unsigned long stageStartedAt = micros();
  // EEGO's cache-resize path costs ~250 ms for every generated JPEG, then the
  // renderer still falls back to decoding that same JPEG because the target
  // cache dimensions are not exact.  Decode generated thumbnails directly on
  // EEGO; other devices retain the cache-first path.
  bool rendered = false;
#if defined(FREEINK_DEVICE_EEGO_A4) && FREEINK_DEVICE_EEGO_A4
  if (!generatedThumbnail) rendered = image.renderDisplayCacheOnly(x, y, width, height, options);
#else
  rendered = image.renderDisplayCacheOnly(x, y, width, height, options);
#endif
  targetCacheUs = micros() - stageStartedAt;
  INX_SERIAL.printf("[%lu] [LIBRARY][THUMB-CACHE] path=%s rect=%d,%d %dx%d exact=%d deferred=%d generated=%d\n",
                    millis(), path.c_str(), x, y, width, height, rendered ? 1 : 0, deferredAtStart ? 1 : 0,
                    generatedThumbnail ? 1 : 0);
  bool resizedFromCache = false;
  if (!rendered && generatedThumbnail && (!renderer.shouldDeferImageDecode() || isPngPath(path))) {
    const bool wasDeferred = renderer.shouldDeferImageDecode();
    INX_SERIAL.printf("[%lu] [LIBRARY][THUMB-CACHE] decode-fallback path=%s png=%d deferred-now=%d forced=%d\n",
                      millis(), path.c_str(), isPngPath(path) ? 1 : 0, wasDeferred ? 1 : 0, wasDeferred ? 1 : 0);
    ImageRender::Options directOptions = options;
    stageStartedAt = micros();
    if (wasDeferred) renderer.setDeferImageDecode(false);
    rendered = image.render(x, y, width, height, directOptions);
    if (wasDeferred) renderer.setDeferImageDecode(true);
    directDecodeUs += micros() - stageStartedAt;
  }
  if (!rendered && (!deferredAtStart || deferredSourceCacheMayExist(path))) {
    stageStartedAt = micros();
    ImageDisplayCacheOptions sourceOptions;
    sourceOptions.cropToFill = true;
    sourceOptions.cropAnchor = 128;
    sourceOptions.cropAnchorY = 128;
    sourceOptions.mode = options.mode;
    sourceOptions.renderPlane = static_cast<uint8_t>(renderer.getRenderMode());
    sourceOptions.roundedOutside = BitmapRender::RoundedOutside::None;
    sourceOptions.quality = options.quality;
    sourceOptions.cacheNamespace = ImageDisplayCacheNamespace::Book;

    ImageDisplayCacheOptions targetOptions;
    targetOptions.cropToFill = options.cropToFill;
    targetOptions.cropAnchor = static_cast<uint8_t>(std::lround(options.cropAnchorX * 255.0f));
    targetOptions.cropAnchorY = static_cast<uint8_t>(std::lround(options.cropAnchorY * 255.0f));
    targetOptions.mode = options.mode;
    targetOptions.renderPlane = static_cast<uint8_t>(renderer.getRenderMode());
    targetOptions.roundedOutside = options.roundedOutside;
    targetOptions.cacheVariant = cacheVariant;
    targetOptions.quality = options.quality;
    targetOptions.cacheNamespace = ImageDisplayCacheNamespace::Library;

    std::vector<std::string> sourcePaths{path};
    const std::vector<std::string> siblings = siblingImagePaths(path);
    sourcePaths.insert(sourcePaths.end(), siblings.begin(), siblings.end());
    for (const std::string& sourcePath : sourcePaths) {
      if (ImageDisplayCache::renderResizedFromCache(renderer, sourcePath, path, x, y, width, height,
                                                     sourceOptions, targetOptions, persistTargetCache)) {
        rendered = true;
        resizedFromCache = true;
        break;
      }
    }
    sourceCacheUs = micros() - stageStartedAt;
  }
  if (!rendered) {
    INX_SERIAL.printf("[%lu] [LIBRARY][THUMB-CACHE] final-fallback path=%s deferred-now=%d\n", millis(), path.c_str(),
                      renderer.shouldDeferImageDecode() ? 1 : 0);
    // Preserve the existing decoder as the final fallback when no display
    // cache exists for this image.
    stageStartedAt = micros();
    rendered = image.render(x, y, width, height, options);
    fallbackDecodeUs = micros() - stageStartedAt;
  }
  INX_SERIAL.printf("[%lu] [LIBRARY][THUMB-RENDER] path=%s rect=%d,%d %dx%d target_cache=%luus source_cache=%luus "
                    "direct_decode=%luus fallback=%luus total=%luus deferred=%d rendered=%d\n",
                    millis(), path.c_str(), x, y, width, height, targetCacheUs, sourceCacheUs, directDecodeUs,
                    fallbackDecodeUs, micros() - renderStartedAt, deferredAtStart ? 1 : 0, rendered ? 1 : 0);
  if (!rendered) {
    INX_SERIAL.printf("[%lu] [LIBRARY][THUMB] render failed path=%s rect=%d,%d %dx%d\n", millis(), path.c_str(), x,
                      y, width, height);
    if (!renderer.shouldDeferImageDecode()) failedThumbnailPaths().insert(path);
    return false;
  }
  if (resizedFromCache) {
    INX_SERIAL.printf("[%lu] [LIBRARY][THUMB] resized-cache placeholder path=%s rect=%d,%d %dx%d\n", millis(),
                      path.c_str(), x, y, width, height);
  }
  if (frame) drawContrastFrame(renderer, x, y, width, height, roundedOutside);
  return true;
}

bool coverWithFallback(GfxRenderer& renderer, const std::string& path, const int x, const int y, const int width,
                       const int height, const BitmapRender::RoundedOutside roundedOutside, const bool frame = true,
                       const bool cropToFill = false, const uint8_t cacheVariant = 0,
                       const bool persistTargetCache = false) {
  if (cover(renderer, path, x, y, width, height, roundedOutside, frame, cropToFill, cacheVariant,
            persistTargetCache)) return true;
  for (const std::string& candidate : siblingImagePaths(path)) {
    if (cover(renderer, candidate, x, y, width, height, roundedOutside, frame, cropToFill, cacheVariant,
              persistTargetCache)) return true;
  }
  return false;
}


constexpr int kFolderLabelGap = 10;

void folderLabel(GfxRenderer& renderer, const std::string& value, const int labelX, const int labelWidthAvailable,
                 const int y, const int height, const int bottomOffset = 5) {
  const int font = systemFontId();
  const int lineHeight = renderer.text.getLineHeight(font);
  constexpr int horizontalMargin = 10;
  const int textX = labelX + horizontalMargin;
  const int textWidth = std::max(8, labelWidthAvailable - horizontalMargin * 2);
  const std::string label = renderer.text.truncate(font, value.c_str(), textWidth);
  renderer.text.render(font, textX, y + height - lineHeight - bottomOffset, label.c_str(), true);
}

void folderLabelWithCount(GfxRenderer& renderer, const std::string& value, const int labelX,
                          const int labelWidthAvailable, const int y, const int height, const int itemCount,
                          const int titleYOverride = -1) {
  const int font = systemFontId();
  const int lineHeight = renderer.text.getLineHeight(font);
  constexpr int horizontalMargin = 10;
  constexpr int lineGap = 0;
  const int textX = labelX + horizontalMargin;
  const int textWidth = std::max(8, labelWidthAvailable - horizontalMargin * 2);
  const std::string title = renderer.text.truncate(font, value.c_str(), textWidth);
  const std::string count = itemCount == 1 ? "1 item" : std::to_string(itemCount) + " items";
  const int titleY = titleYOverride >= 0 ? titleYOverride : y + height - (lineHeight * 2) - 5 - lineGap;
  const int countY = titleYOverride >= 0 ? titleY + lineHeight + lineGap : y + height - lineHeight - 5;
  renderer.text.render(font, textX, titleY, title.c_str(), true);
  if (itemCount > 0) renderer.text.renderGray(font, textX, countY, count.c_str(), true, EpdFontFamily::REGULAR);
}

void bookLabelAfterThumbnail(GfxRenderer& renderer, const std::string& value, const int labelX,
                             const int labelWidthAvailable, const int imageY, const int imageHeight) {
  const int font = systemFontId();
  constexpr int horizontalMargin = 10;
  const int textX = labelX + horizontalMargin;
  const int textWidth = std::max(8, labelWidthAvailable - horizontalMargin * 2);
  const std::string label = renderer.text.truncate(font, value.c_str(), textWidth);
  renderer.text.render(font, textX, imageY + imageHeight + 2, label.c_str(), true);
}

void bookLabelWithProgress(GfxRenderer& renderer, const std::string& value, const int labelX,
                           const int labelWidthAvailable, const int imageY, const int imageHeight,
                           const int progressPercent, const int thumbnailLabelGap = 2) {
  const int font = systemFontId();
  const int lineHeight = renderer.text.getLineHeight(font);
  constexpr int horizontalMargin = 10;
  constexpr int lineGap = 0;
  const int textX = labelX + horizontalMargin;
  const int textWidth = std::max(8, labelWidthAvailable - horizontalMargin * 2);
  const std::string title = renderer.text.truncate(font, value.c_str(), textWidth);
  const int clampedProgress = std::max(0, std::min(100, progressPercent));
  const std::string progress = std::to_string(clampedProgress) + "%";
  const int titleY = imageY + imageHeight + thumbnailLabelGap;
  renderer.text.render(font, textX, titleY, title.c_str(), true);
  renderer.text.renderGray(font, textX, titleY + lineHeight + lineGap, progress.c_str(), true,
                           EpdFontFamily::REGULAR);
}

int progressPercentForBook(const std::string& path) {
  for (const RecentBook& recent : RECENT_BOOKS.getBooks()) {
    if (recent.path == path && recent.progress >= 0.0f) {
      return std::max(0, std::min(100, static_cast<int>(std::lround(recent.progress * 100.0f))));
    }
  }




  static std::unordered_set<std::string> missingProgressBooks;
  static std::unordered_map<std::string, int> progressCache;
  if (missingProgressBooks.find(path) != missingProgressBooks.end()) return 0;
  const auto cached = progressCache.find(path);
  if (cached != progressCache.end()) return cached->second;

  BookProgress progress("/.metadata/epub/" + std::to_string(std::hash<std::string>{}(path)));
  if (!progress.exists()) {
    missingProgressBooks.insert(path);
    return 0;
  }

  BookProgress::Data data;
  if (progress.load(data)) {
    const int percent = std::max(0, std::min(100, static_cast<int>(std::lround(data.progressPercent))));
    progressCache[path] = percent;
    return percent;
  }
  missingProgressBooks.insert(path);
  return 0;
}

void placeholder(const GfxRenderer& renderer, const int x, const int y, const int width, const int height,
                 const std::string& value) {
  const int font = systemFontId();
  renderer.rectangle.fill(x, y, width, height, false);
  renderer.rectangle.render(x, y, width, height, true);
  const int lineHeight = renderer.text.getLineHeight(font);
  const int maxLines = std::max(1, (height - 12) / std::max(1, lineHeight));
  const int maxWidth = std::max(8, width - 12);
  int lineCount = 0;
  bool inWord = false;
  for (const char c : value) {
    if (std::isspace(static_cast<unsigned char>(c))) {
      inWord = false;
    } else if (!inWord) {
      inWord = true;
      ++lineCount;
    }
  }
  lineCount = std::min(maxLines, lineCount);
  int lineY = y + std::max(4, (height - lineCount * lineHeight) / 2);
  size_t position = 0;
  for (int line = 0; line < lineCount; ++line) {
    while (position < value.size() && std::isspace(static_cast<unsigned char>(value[position]))) ++position;
    size_t end = position;
    while (end < value.size() && !std::isspace(static_cast<unsigned char>(value[end]))) ++end;
    const std::string word = renderer.text.truncate(font, value.substr(position, end - position).c_str(), maxWidth);
    const int textWidth = renderer.text.getWidth(font, word.c_str());
    renderer.text.render(font, x + (width - textWidth) / 2, lineY, word.c_str(), true);
    lineY += lineHeight;
    position = end;
  }
}

void drawFolderPlaceholder(GfxRenderer& renderer, const LibraryIndex::Book& item, const int x, const int y,
                           const int width, const int height, const bool favorite, const int bookCount,
                           const int folderCount = 0, const std::string& titleOverride = {},
                           const bool inlineCount = false, const int fixedImageHeight = 0,
                           const int thumbnailLabelGap = 2, const int imageWidthReduction = 0,
                           const bool thumbnailTitleOverlay = false, const bool thumbnailStack = true,
                           const bool centerOverlayImage = false) {
  INX_SERIAL.printf("[%lu] [LIBRARY][THUMB-PLACEHOLDER] type=folder item=%s\n", millis(), item.path.c_str());
  constexpr int padding = 3;
  const int lineHeight = renderer.text.getLineHeight(systemFontId());
  const int titleLines = inlineCount ? 2 : 1;
  const int titleHeight = lineHeight * titleLines + kFolderLabelGap;
  const int imageY = thumbnailTitleOverlay ? y + kThumbnailVerticalInset : y + padding;
  const int imageHeight = thumbnailTitleOverlay
                              ? std::max(8, height - kThumbnailVerticalInset - kThumbnailBottomInset +
                                             kThumbnailOverlayHeightExtra)
                              : fixedImageHeight > 0
                                    ? std::min(std::max(8, height - padding * 2), fixedImageHeight)
                                    : std::max(8, height - titleHeight - padding * 2);
  const int emptyWidth = imageWidthReduction > 0
                             ? std::max(8, width - padding * 2 - imageWidthReduction)
                             : std::max(8, width - padding * 2);
  int emptyX = thumbnailTitleOverlay && !centerOverlayImage ? x + width - emptyWidth
                                                            : x + (width - emptyWidth) / 2;
  int adjustedEmptyWidth = emptyWidth;
  adjustStackedImageGeometry(thumbnailTitleOverlay && thumbnailStack, emptyX);
  const int labelWidth = std::max(8, width - padding * 2);
  const std::string title = titleOverride.empty() ? folderTitle(item) : titleOverride;
  if (thumbnailTitleOverlay && thumbnailStack) {
    drawThumbnailStack(renderer, emptyX, imageY, adjustedEmptyWidth, imageHeight);
  }
  placeholder(renderer, emptyX, imageY, adjustedEmptyWidth, imageHeight, "");
  if (thumbnailTitleOverlay) {
    drawThumbnailTitleOverlay(renderer, title, emptyX, imageY, adjustedEmptyWidth, imageHeight);
  } else if (inlineCount) {
    folderLabelWithCount(renderer, title, x + padding, labelWidth, y, height, bookCount + folderCount,
                         imageY + imageHeight + thumbnailLabelGap);
  } else {
    folderLabel(renderer, title, x + padding, labelWidth, y, height);
  }
  drawFavoriteBadge(renderer, emptyX, imageY, adjustedEmptyWidth, imageHeight, favorite, false);
  if (!inlineCount) {
    drawFolderBookCountBadge(renderer, emptyX, imageY, adjustedEmptyWidth, imageHeight, bookCount,
                             thumbnailTitleOverlay);
  }
}

}

Thumb::Thumb(GfxRenderer& renderer, MappedInputManager& mappedInput,
             const LibraryIndex::BookVector& items, const LibraryIndex::BookVector& books,
             std::function<void(int, bool)> select,
             std::function<bool(const LibraryIndex::Book&)> isFavorite,
             std::function<void(int, int)> outsideTap,
             std::function<std::vector<std::string>(const LibraryIndex::Book&, int)> folderCovers)
    : renderer(renderer), mappedInput(mappedInput), items(items), books(books), select(std::move(select)),
      isFavorite(std::move(isFavorite)),
      outsideTap(std::move(outsideTap)), customFolderCovers(std::move(folderCovers)) {}

void Thumb::buildSingleBookFolderCache() {
  firstBookFolderCache_.clear();
  singleBookFolderCache_.clear();
  std::unordered_map<std::string, uint8_t> counts;
  for (const LibraryIndex::Book& book : books) {
    if (book.type != LibraryIndex::Book::Type::BOOK) continue;
    std::string folder = parent(LibraryIndex::toStdString(book.path));
    while (true) {
      firstBookFolderCache_.try_emplace(folder, &book);
      uint8_t& count = counts[folder];
      if (count < 2) ++count;
      if (count == 1) {
        singleBookFolderCache_[folder] = &book;
      } else {
        singleBookFolderCache_[folder] = nullptr;
      }
      if (folder == "/") break;
      folder = parent(folder);
    }
  }
}

const LibraryIndex::Book* Thumb::firstBookForFolder(const std::string& folder) const {
  const auto cached = firstBookFolderCache_.find(folder);
  return cached == firstBookFolderCache_.end() ? nullptr : cached->second;
}

const LibraryIndex::Book* Thumb::singleBookForFolder(const std::string& folder) const {
  const auto cached = singleBookFolderCache_.find(folder);
  return cached == singleBookFolderCache_.end() ? nullptr : cached->second;
}

std::string Thumb::thumbnailPathForBook(const std::string& bookPath) {
  const auto cached = thumbnailPathCache_.find(bookPath);
  if (cached != thumbnailPathCache_.end()) {
    if (!cached->second.empty() && failedThumbnailPaths().find(cached->second) == failedThumbnailPaths().end()) {
      return cached->second;
    }
    thumbnailPathCache_.erase(cached);
  }




  const std::string path = imagePathForBook(bookPath);
  thumbnailPathCache_[bookPath] = path;
  return path;
}

std::vector<std::string> Thumb::coversForFolder(const LibraryIndex::Book& folder, const int limit) {
  if (customFolderCovers) {
    const std::vector<std::string> custom = customFolderCovers(folder, limit);
    if (!custom.empty()) return custom;
  }
  std::vector<std::string> covers;
  if (limit <= 0) return covers;

  for (const LibraryIndex::String& storedBookPath : folder.coverBookPaths) {
    const std::string bookPath = LibraryIndex::toStdString(storedBookPath);
    if (bookPath.empty()) continue;
    const std::string path = thumbnailPathForBook(bookPath);
    if (path.empty()) continue;
    covers.push_back(path);
    if (static_cast<int>(covers.size()) >= limit) return covers;
  }
  if (!covers.empty()) return covers;

  auto collect = [&](const bool directOnly, const int maxChecked) {
    int checked = 0;
    const std::string folderPath = LibraryIndex::toStdString(folder.path);
    const std::string prefix = folderPath == "/" ? "/" : folderPath + "/";
    for (const LibraryIndex::Book& book : books) {
      if (book.type != LibraryIndex::Book::Type::BOOK) continue;
      const std::string bookPath = LibraryIndex::toStdString(book.path);
      if (directOnly ? parent(bookPath) != folderPath
                     : bookPath.compare(0, prefix.size(), prefix) != 0) {
        continue;
      }
      if (checked++ >= maxChecked) break;
      const std::string path = thumbnailPathForBook(bookPath);
      if (path.empty()) continue;
      covers.push_back(path);
      if (static_cast<int>(covers.size()) >= limit) break;
    }
  };

  collect(true, 32);
  if (covers.empty()) collect(false, 64);
  return covers;
}

void Thumb::getThumbnailSize(GfxRenderer& renderer, int& width, int& height) {
  constexpr int gridMargin = 0;
  const int availableWidth = renderer.getScreenWidth() - sideMargin * 2;
  const ThumbLayout standard = standardThumbLayout();
  const int availableHeight = renderer.getScreenHeight() - navigation::Menu::height -
                              contentBottomInset(standard) - gridMargin * 2 - standard.bottomGap;
  const int cellWidth = (availableWidth - standard.columnGap * (standard.columns - 1)) / standard.columns;
  const int cellHeight = (availableHeight - standard.rowGap * (standard.rows - 1)) / standard.rows;
  width = std::max(40, cellWidth);
  height = std::max(40, cellHeight);
}

void Thumb::setRoot(const bool value) { root = value; }

int Thumb::itemsPerPage() const { return columnCount() * rowCount(); }

void Thumb::load() {
  if (page > 0 && page >= pageCount()) page = std::max(0, pageCount() - 1);
  calculate();
  if (singleBookFolderCache_.empty() && !books.empty()) buildSingleBookFolderCache();
  loadAt = millis() + 20;
  thumbnails.clear();
  const int start = page * itemsPerPage();
  const int count = std::min(itemsPerPage(), static_cast<int>(items.size()) - start);
  thumbnails.reserve(std::max(0, count));
  for (int index = 0; index < count; ++index) {
    const LibraryIndex::Book& item = items[static_cast<size_t>(start + index)];
    Thumbnail thumbnail;
    const std::string itemPath = LibraryIndex::toStdString(item.path);
    thumbnail.item = itemPath;
    std::string folderImage;
    if (item.type == LibraryIndex::Book::Type::FOLDER) {
      SdIoMutex::Lock lock;
      const auto cachedFolderImage = thumbnailPathCache_.find(itemPath);
      if (cachedFolderImage != thumbnailPathCache_.end()) {
        folderImage = cachedFolderImage->second;
      } else if (!item.thumbnailPath.empty()) {
        // folder.idx already contains the first usable cover for this folder.
        // Avoid probing every possible folder image name on the SD card.
        thumbnail.first = LibraryIndex::toStdString(item.thumbnailPath);
      } else {
        folderImage = folderImagePath(itemPath);
        thumbnailPathCache_[itemPath] = folderImage;
      }
      thumbnail.pathResolved = true;
      if (folderImage.empty() && thumbnail.first.empty()) {
        if (!item.firstBookPath.empty()) {
          thumbnail.first = thumbnailPathForBook(LibraryIndex::toStdString(item.firstBookPath));
        } else if (const LibraryIndex::Book* firstBook = firstBookForFolder(itemPath)) {
          thumbnail.first = thumbnailPathForBook(LibraryIndex::toStdString(firstBook->path));
        }
      }
      thumbnail.folderCoverPending = folderImage.empty() && thumbnail.first.empty();
    }
    if (item.type == LibraryIndex::Book::Type::FOLDER) {
      thumbnail.bookCount = folderBookCount(item, books);
      thumbnail.folderCount = item.hasMetadata ? item.folderCount : folderChildCount(itemPath, books);
      if (thumbnail.bookCount == 1) {
        if (!item.singleBookTitle.empty()) {
          thumbnail.singleBookTitle = LibraryIndex::toStdString(item.singleBookTitle);
        } else if (const LibraryIndex::Book* book = singleBookForFolder(itemPath)) {
          thumbnail.singleBookTitle = bookTitle(*book);
        }
      }
    } else {



      const std::string folderCover = AudioFolderCover::find(itemPath);
      thumbnail.image = !folderCover.empty()
                            ? folderCover
                            : (!item.thumbnailPath.empty() ? LibraryIndex::toStdString(item.thumbnailPath)
                                                           : thumbnailPathForBook(itemPath));
      thumbnail.pathResolved = true;
      if (layout.titleLines > 1 || (layout.columns == 2 && layout.rows == 2)) {
        thumbnail.progressPercent = item.progressCached
                                      ? std::max(0, std::min(100, static_cast<int>(std::lround(item.progressPercent))))
                                      : progressPercentForBook(itemPath);
      }
    }
    thumbnail.loaded = true;
    const auto cached = resolvedCache_.find(itemPath);
    const bool cachedImageStillExists =
        cached != resolvedCache_.end() &&
        ((!cached->second.image.empty() && SdMan.exists(cached->second.image.c_str())) ||
         (!cached->second.first.empty() && SdMan.exists(cached->second.first.c_str())));
    if (cachedImageStillExists) {
      const int bookCount = thumbnail.bookCount;
      const int folderCount = thumbnail.folderCount;
      const int progressPercent = thumbnail.progressPercent;
      const std::string singleBookTitle = thumbnail.singleBookTitle;
      thumbnail = cached->second;
      thumbnail.item = itemPath;
      thumbnail.bookCount = bookCount;
      thumbnail.folderCount = folderCount;
      if (!singleBookTitle.empty()) thumbnail.singleBookTitle = singleBookTitle;
      thumbnail.progressPercent = progressPercent;
      thumbnail.loaded = true;
    }
    if (!folderImage.empty()) {
      thumbnail.first.clear();
      thumbnail.image = folderImage;
      thumbnail.loaded = true;
      resolvedCache_[thumbnail.item] = thumbnail;
    } else if (!thumbnail.first.empty()) {
      thumbnail.loaded = true;
      resolvedCache_[thumbnail.item] = thumbnail;
    }
    thumbnails.push_back(std::move(thumbnail));
  }
}

bool Thumb::loadNext() {
  const unsigned long now = millis();
  if (mappedInput.isTouchPressed()) {
    loadAt = now + 20;
    return false;
  }
  if (static_cast<long>(now - loadAt) < 0) return false;

  const int limit = itemsPerPage();
  int loaded = 0;
  std::array<Thumbnail*, maxItemsPerPage> resolvedThisCall{};
  int resolvedCount = 0;
  {
    SdIoMutex::Lock lock;
    for (Thumbnail& thumbnail : thumbnails) {
      if (thumbnail.loaded && !thumbnail.folderCoverPending) continue;
      const auto item = std::find_if(items.begin(), items.end(), [&thumbnail](const LibraryIndex::Book& book) {
        return LibraryIndex::toStdString(book.path) == thumbnail.item;
      });
      if (item != items.end()) {
        if (item->type == LibraryIndex::Book::Type::FOLDER) {
          std::string folderImage;
          const std::string itemPath = LibraryIndex::toStdString(item->path);
          const auto cachedFolderImage = thumbnailPathCache_.find(itemPath);
          if (cachedFolderImage != thumbnailPathCache_.end()) {
            folderImage = cachedFolderImage->second;
          } else if (!item->thumbnailPath.empty()) {
            // folder.idx already contains the first usable cover for this folder.
            thumbnail.first = LibraryIndex::toStdString(item->thumbnailPath);
          } else {
            folderImage = folderImagePath(itemPath);
            thumbnailPathCache_[itemPath] = folderImage;
          }
          thumbnail.pathResolved = true;
          if (!folderImage.empty()) {
            thumbnail.first.clear();
            thumbnail.image = folderImage;
            thumbnail.folderCoverPending = false;
          } else {
            if (thumbnail.first.empty() && !item->firstBookPath.empty()) {
              thumbnail.first = thumbnailPathForBook(LibraryIndex::toStdString(item->firstBookPath));
            } else if (thumbnail.first.empty()) {
              const std::vector<std::string> covers = coversForFolder(*item, 1);
              if (!covers.empty()) thumbnail.first = covers[0];
            }
            thumbnail.folderCoverPending = false;
          }
          if (thumbnail.bookCount == 1) {
            if (!item->singleBookTitle.empty()) {
              thumbnail.singleBookTitle = item->singleBookTitle;
            } else if (const LibraryIndex::Book* book = singleBookForFolder(itemPath)) {
              thumbnail.singleBookTitle = bookTitle(*book);
            }
          }
        } else {
          const std::string itemPath = LibraryIndex::toStdString(item->path);
          const std::string folderCover = AudioFolderCover::find(itemPath);
          thumbnail.image = !folderCover.empty()
                                ? folderCover
                                : (!item->thumbnailPath.empty() ? LibraryIndex::toStdString(item->thumbnailPath)
                                                               : thumbnailPathForBook(itemPath));
          thumbnail.pathResolved = true;
          if (layout.titleLines > 1 || (layout.columns == 2 && layout.rows == 2)) {
            thumbnail.progressPercent = item->progressCached
                                          ? std::max(0, std::min(100, static_cast<int>(std::lround(item->progressPercent))))
                                          : progressPercentForBook(itemPath);
          }
        }
      }
      thumbnail.loaded = true;
      if (resolvedCount < static_cast<int>(resolvedThisCall.size())) {
        resolvedThisCall[resolvedCount++] = &thumbnail;
      }
      if (++loaded == limit) break;
    }
  }
  for (int index = 0; index < resolvedCount; ++index) {
    const Thumbnail* thumbnail = resolvedThisCall[static_cast<size_t>(index)];
    resolvedCache_[thumbnail->item] = *thumbnail;
  }
  return loaded > 0;
}

void Thumb::reset() {
  page = 0;
  thumbnailPathCache_.clear();
  firstBookFolderCache_.clear();
  singleBookFolderCache_.clear();



  resolvedCache_.clear();
}

int Thumb::pageCount() const {
  const int perPage = itemsPerPage();
  return std::max(1, (static_cast<int>(items.size()) + perPage - 1) / perPage);
}

int Thumb::top() const { return navigation::Menu::height + 5; }

void Thumb::calculate() {
  constexpr int gridMargin = 0;
  const int availableWidth = renderer.getScreenWidth() - sideMargin * 2;
#if defined(FREEINK_DEVICE_METALIO_EINK4_PLUS) && FREEINK_DEVICE_METALIO_EINK4_PLUS
  const int availableHeight = renderer.getScreenHeight() - top() - contentBottomInset(layout) - gridMargin * 2 -
                              layout.topGap - layout.bottomGap;
#else
  // Non-Metalio panels have different heights and may use negative layout
  // gaps. Clamp the content rectangle so cells never start above the header
  // or extend below the reserved bottom controls.
  int headerGridGapReduction = 0;
#if defined(FREEINK_DEVICE_EEGO_A4) && FREEINK_DEVICE_EEGO_A4
  if (layout.rows == 2 && (layout.columns == 2 || layout.columns == 3)) headerGridGapReduction = 15;
#endif
  const int contentTop = top() + gridMargin + std::max(0, layout.topGap) - headerGridGapReduction;
  const int contentBottom = renderer.getScreenHeight() - contentBottomInset(layout) - gridMargin -
                            std::max(0, layout.bottomGap);
  const int availableHeight = std::max(40, contentBottom - contentTop);
#endif
  const int columns = columnCount();
  const int rows = rowCount();
  const int baseCellWidth = std::max(40, (availableWidth - layout.columnGap * (columns - 1)) / columns);
#if defined(FREEINK_DEVICE_METALIO_EINK4_PLUS) && FREEINK_DEVICE_METALIO_EINK4_PLUS
  const int width = std::max(40, baseCellWidth + layout.cellWidthExtra);
#else
  const int maxCellWidth = std::max(8, (availableWidth - layout.columnGap * (columns - 1)) / columns);
  const int width = std::max(8, std::min(maxCellWidth, baseCellWidth + layout.cellWidthExtra));
#endif
  const int fullHeight = std::max(40, (availableHeight - layout.rowGap * (rows - 1)) / rows);
  const int requestedHeight = layout.cellHeight == nullptr ? fullHeight : layout.cellHeight(width, fullHeight);
  const int height = std::max(40, std::min(fullHeight, requestedHeight));
  const int gridWidth = width * columns + layout.columnGap * (columns - 1);
  const int gridHeight = height * rows + layout.rowGap * (rows - 1);
  const int x = sideMargin + (layout.alignTop ? 0 : std::max(0, (availableWidth - gridWidth) / 2));
#if defined(FREEINK_DEVICE_METALIO_EINK4_PLUS) && FREEINK_DEVICE_METALIO_EINK4_PLUS
  const int y = top() + gridMargin + layout.topGap +
                (layout.alignTop ? 0 : std::max(0, (availableHeight - gridHeight) / 2));
#else
  const int y = contentTop + (layout.alignTop ? 0 : std::max(0, (availableHeight - gridHeight) / 2));
#endif

  for (int index = 0; index < itemsPerPage(); ++index) {
    Rect& cell = cells[static_cast<size_t>(index)];
    cell.width = width;
    cell.height = height;
    cell.x = x + (index % columns) * (width + layout.columnGap);
    cell.y = y + (index / columns) * (height + layout.rowGap);
  }
}

void Thumb::preloadImageCache(const std::string& path, const int x, const int y, const int width, const int height,
                              const bool cropToFill, const float cropAnchorX) const {
  if (path.empty() || width < 8 || height < 8) return;
  ImageRender::Options options;
  options.cropToFill = cropToFill;
  options.cropAnchorX = cropAnchorX;
  options.useDisplayCache = true;
  options.cacheNamespace = ImageDisplayCacheNamespace::Library;
  options.roundedOutside = thumbnailRoundedOutside();
  options.cacheVariant = layout.thumbnailTitleOverlay ? 2 : 0;
  ImageRender::create(renderer, path).preloadDisplayCache(x, y, width, height, options);
}

void Thumb::preloadBookCache(const Thumbnail& thumbnail, const int x, const int y, const int width,
                             const int height) const {
  if (thumbnail.image.empty()) return;
  constexpr int padding = 3;
  const int lineHeight = renderer.text.getLineHeight(systemFontId());
  const int titleHeight = lineHeight * layout.titleLines + kFolderLabelGap;
  const int imageAreaY = imageTopForLayout(layout, y, padding);
  const int imageAreaWidth = bookImageWidthForLayout(layout, width, padding);
  const int imageAreaHeight = imageHeightForLayout(layout, height, titleHeight, padding);
  const int imageX = x + (width - imageAreaWidth) / 2;
  preloadImageCache(thumbnail.image, imageX, imageAreaY, imageAreaWidth, imageAreaHeight, true, 0.5f);
}

void Thumb::preloadFolderCache(const Thumbnail& thumbnail, const int x, const int y, const int width,
                               const int height) const {
  const std::string& frontPath = thumbnail.first.empty() ? thumbnail.image : thumbnail.first;
  if (frontPath.empty()) return;

  constexpr int padding = 3;
  const int lineHeight = renderer.text.getLineHeight(systemFontId());
  const int titleHeight = lineHeight * layout.titleLines + kFolderLabelGap;
  const int imageY = imageTopForLayout(layout, y, padding);
  const int imageHeight = imageHeightForLayout(layout, height, titleHeight, padding);
  int imageWidth = std::max(12, imageWidthForLayout(layout, width, padding));
  int imageX = imageXForLayout(layout, x, width, imageWidth);
  adjustStackedImageGeometry(thumbnailStackEnabled(layout), imageX);
  preloadImageCache(frontPath, imageX, imageY, imageWidth, imageHeight, true, 0.5f);
}

const Thumb::Thumbnail* Thumb::find(const std::string& item) const {
  const auto match = std::find_if(thumbnails.begin(), thumbnails.end(), [&item](const Thumbnail& thumbnail) {
    return thumbnail.item == item;
  });
  return match == thumbnails.end() ? nullptr : &*match;
}

bool Thumb::drawItem(const LibraryIndex::Book& item, const int x, const int y, const int width,
                     const int height, const bool favorite) const {
  const BitmapRender::RoundedOutside roundedOutside = thumbnailRoundedOutside();
  const std::string itemPath = LibraryIndex::toStdString(item.path);
  const Thumbnail* thumbnail = find(itemPath);
  if (item.type == LibraryIndex::Book::Type::FOLDER) {
    const bool inlineCount = layout.inlineFolderCount;
    constexpr bool evenThumbnails = true;
    constexpr int padding = 3;
    const int lineHeight = renderer.text.getLineHeight(systemFontId());
    const int titleHeight = lineHeight * layout.titleLines + kFolderLabelGap;
    const int imageY = imageTopForLayout(layout, y, padding);
    const int imageHeight = imageHeightForLayout(layout, height, titleHeight, padding);
  std::string liveFolderImage;
  if (thumbnail && thumbnail->pathResolved) {
    if (!thumbnail->image.empty() && failedThumbnailPaths().find(thumbnail->image) == failedThumbnailPaths().end()) {
      liveFolderImage = thumbnail->image;
    } else if (!thumbnail->image.empty()) {
      liveFolderImage = folderImagePath(itemPath);
    }
  } else {
    liveFolderImage = folderImagePath(itemPath);
  }
    bool needsDecode = false;
    if (thumbnail && thumbnail->loaded && !thumbnail->first.empty()) {
      int imageWidth = std::max(12, imageWidthForLayout(layout, width, padding));
      int imageX = imageXForLayout(layout, x, width, imageWidth);
      adjustStackedImageGeometry(thumbnailStackEnabled(layout), imageX);
      const int labelWidth = std::max(12, width - padding * 2);
      if (thumbnailStackEnabled(layout)) drawThumbnailStack(renderer, imageX, imageY, imageWidth, imageHeight);
      if (coverWithFallback(renderer, thumbnail->first, imageX, imageY, imageWidth, imageHeight, roundedOutside, true,
                            true, layout.thumbnailTitleOverlay ? 2 : 0, true)) {
        if (layout.thumbnailTitleOverlay) {
          drawThumbnailTitleOverlay(renderer, folderTitle(item), imageX, imageY, imageWidth, imageHeight);
        } else if (inlineCount) {
          folderLabelWithCount(renderer, folderTitle(item), x + padding, labelWidth, y, height,
                               thumbnail->bookCount + thumbnail->folderCount,
                               imageY + imageHeight + layout.thumbnailLabelGap);
        } else {
          folderLabel(renderer, folderTitle(item), x + padding, labelWidth, y, height, evenThumbnails ? 5 : 10);
        }
        drawFavoriteBadge(renderer, imageX, imageY, imageWidth, imageHeight, favorite, false);
        if (!inlineCount) {
          drawFolderBookCountBadge(renderer, imageX, imageY, imageWidth, imageHeight, thumbnail->bookCount,
                                   layout.thumbnailTitleOverlay);
        }
        return false;
      }
      needsDecode = true;
    }

    const bool singleBook = thumbnail && thumbnail->bookCount == 1;
    if (!liveFolderImage.empty()) {
      int imageWidth = std::max(12, imageWidthForLayout(layout, width, padding));
      int imageX = imageXForLayout(layout, x, width, imageWidth);
      adjustStackedImageGeometry(thumbnailStackEnabled(layout), imageX);
      const int labelWidth = std::max(12, width - padding * 2);
      if (thumbnailStackEnabled(layout)) drawThumbnailStack(renderer, imageX, imageY, imageWidth, imageHeight);
      if (coverWithFallback(renderer, liveFolderImage, imageX, imageY, imageWidth, imageHeight, roundedOutside, true,
                            true, layout.thumbnailTitleOverlay ? 2 : 0, true)) {
        const std::string title = folderTitle(item);
        if (layout.thumbnailTitleOverlay) {
          drawThumbnailTitleOverlay(renderer, title, imageX, imageY, imageWidth, imageHeight);
        } else if (inlineCount) {
          folderLabelWithCount(renderer, title, x + padding, labelWidth, y, height,
                               thumbnail->bookCount + thumbnail->folderCount,
                               imageY + imageHeight + layout.thumbnailLabelGap);
        } else {
          folderLabel(renderer, title, x + padding, labelWidth, y, height, evenThumbnails ? 5 : 10);
        }
        drawFavoriteBadge(renderer, imageX, imageY, imageWidth, imageHeight, favorite, false);
        if (!singleBook && !inlineCount) {
          drawFolderBookCountBadge(renderer, imageX, imageY, imageWidth, imageHeight, thumbnail->bookCount,
                                   layout.thumbnailTitleOverlay);
        }
        return false;
      }
      needsDecode = true;
    }

    const int count = thumbnail ? thumbnail->bookCount : folderBookCount(item, books);
    const int folderCount = thumbnail ? thumbnail->folderCount : folderChildCount(itemPath, books);
    drawFolderPlaceholder(renderer, item, x, y, width, height, favorite, count, folderCount, {}, inlineCount,
                          layout.fixedImageHeight, layout.thumbnailLabelGap, layout.imageWidthReduction,
                          layout.thumbnailTitleOverlay, thumbnailStackEnabled(layout),
                          layout.columns == 2 && layout.rows == 2);
    return needsDecode;
  }

  std::string liveBookImage;
  if (thumbnail && thumbnail->pathResolved) {
    if (!thumbnail->image.empty() && failedThumbnailPaths().find(thumbnail->image) == failedThumbnailPaths().end()) {
      liveBookImage = thumbnail->image;
    } else if (!thumbnail->image.empty()) {
      liveBookImage = imagePathForBook(itemPath);
    }
  } else {
    liveBookImage = imagePathForBook(itemPath);
  }
  if (!liveBookImage.empty()) {
    constexpr int padding = 3;
    const int lineHeight = renderer.text.getLineHeight(systemFontId());
    const int titleHeight = lineHeight * layout.titleLines + kFolderLabelGap;
    const int imageAreaY = imageTopForLayout(layout, y, padding);
    const int imageAreaWidth = bookImageWidthForLayout(layout, width, padding);
    const int labelWidth = std::max(8, width - padding * 2);
    const int imageAreaHeight = imageHeightForLayout(layout, height, titleHeight, padding);
    const int imageX = x + (width - imageAreaWidth) / 2;
    const int imageY = imageAreaY;
    if (coverWithFallback(renderer, liveBookImage, imageX, imageY, imageAreaWidth, imageAreaHeight, roundedOutside, true, true,
                          layout.thumbnailTitleOverlay ? 2 : 0)) {
      if (!layout.thumbnailTitleOverlay && layout.titleLines > 1) {
        bookLabelWithProgress(renderer, bookTitle(item), x + padding, labelWidth, imageAreaY, imageAreaHeight,
                              thumbnail ? thumbnail->progressPercent : 0, layout.thumbnailLabelGap);
      } else if (!layout.thumbnailTitleOverlay) {
        folderLabel(renderer, bookTitle(item), x + padding, labelWidth, y, height);
      }
      const bool showProgressTag = layout.columns == 2 && layout.rows == 2 && item.badge.empty();
      if (showProgressTag) {
        drawProgressAndFavoriteBadges(renderer, imageX, imageY, imageAreaWidth,
                                      std::to_string(thumbnail ? thumbnail->progressPercent : 0) + "%", favorite);
      } else {
        drawFavoriteBadge(renderer, imageX, imageY, imageAreaWidth, imageAreaHeight, favorite);
      }
      drawItemBadge(renderer, imageX, imageY, imageAreaWidth, imageAreaHeight,
                    LibraryIndex::toStdString(item.badge));
      return false;
    }
  }
  constexpr int padding = 3;
  const int lineHeight = renderer.text.getLineHeight(systemFontId());
  const int titleHeight = lineHeight * layout.titleLines + kFolderLabelGap;
  const int imageAreaY = imageTopForLayout(layout, y, padding);
  const int imageAreaWidth = bookImageWidthForLayout(layout, width, padding);
  const int imageAreaHeight = imageHeightForLayout(layout, height, titleHeight, padding);
  const int placeholderWidth = imageAreaWidth;
  const int placeholderX = x + (width - placeholderWidth) / 2;
  INX_SERIAL.printf("[%lu] [LIBRARY][THUMB-PLACEHOLDER] type=book item=%s source=%s deferred=%d rect=%d,%d %dx%d\n",
                    millis(), itemPath.c_str(), liveBookImage.c_str(), renderer.shouldDeferImageDecode() ? 1 : 0,
                    placeholderX, imageAreaY, placeholderWidth, imageAreaHeight);
  placeholder(renderer, placeholderX, imageAreaY, placeholderWidth, imageAreaHeight, "");
  if (isAudio(itemPath)) {
    constexpr int audioIconSize = 40;
    renderer.bitmap.iconScaled(AudioFile, placeholderX + (placeholderWidth - audioIconSize) / 2,
                               imageAreaY + (imageAreaHeight - audioIconSize) / 2, 40, 40,
                               audioIconSize, audioIconSize);
  }
  if (!layout.thumbnailTitleOverlay && layout.titleLines > 1) {
    bookLabelWithProgress(renderer, bookTitle(item), x + padding, std::max(8, width - padding * 2), imageAreaY,
                          imageAreaHeight, thumbnail ? thumbnail->progressPercent : 0, layout.thumbnailLabelGap);
  } else {
    drawThumbnailPlaceholderTitle(renderer, bookTitle(item), placeholderX, imageAreaY, placeholderWidth,
                                  imageAreaHeight);
  }
  const bool showProgressTag = layout.columns == 2 && layout.rows == 2 && item.badge.empty();
  if (showProgressTag) {
    drawProgressAndFavoriteBadges(renderer, placeholderX, imageAreaY, placeholderWidth,
                                  std::to_string(thumbnail ? thumbnail->progressPercent : 0) + "%", favorite);
  } else {
    drawFavoriteBadge(renderer, placeholderX, imageAreaY, placeholderWidth, imageAreaHeight, favorite);
  }
  drawItemBadge(renderer, placeholderX, imageAreaY, placeholderWidth, imageAreaHeight,
                LibraryIndex::toStdString(item.badge));
  return !liveBookImage.empty();
}

void Thumb::itemBounds(const int index, int& x, int& y, int& width, int& height) const {
  const Rect& cell = cells[static_cast<size_t>(index)];
  x = cell.x;
  y = cell.y;
  width = cell.width;
  height = cell.height;
}

int Thumb::itemAt(const int x, const int y) const {
  const int perPage = itemsPerPage();
  for (int index = 0; index < std::min(perPage, static_cast<int>(items.size()) - page * perPage); ++index) {
    int itemX = 0;
    int itemY = 0;
    int itemWidth = 0;
    int itemHeight = 0;
    itemBounds(index, itemX, itemY, itemWidth, itemHeight);
    if (x >= itemX && x < itemX + itemWidth && y >= itemY && y < itemY + itemHeight) {
      return page * perPage + index;
    }
  }
  return -1;
}

bool Thumb::handleInput() {
  if (mappedInput.wasTouchSwipeUp() || mappedInput.wasPressed(MappedInputManager::Button::Down) ||
      mappedInput.wasPressed(MappedInputManager::Button::PageForward)) {
    page = page + 1 < pageCount() ? page + 1 : 0;
    load();
    return true;
  }
  if (mappedInput.wasTouchSwipeDown() || mappedInput.wasPressed(MappedInputManager::Button::Up) ||
      mappedInput.wasPressed(MappedInputManager::Button::PageBack)) {
    if (page > 0) {
      --page;
      load();
    }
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

bool Thumb::render() const {
  const int perPage = itemsPerPage();
  const int start = page * perPage;
  const int count = std::min(perPage, static_cast<int>(items.size()) - start);
  bool needsDecode = false;
  for (int index = 0; index < count; ++index) {
    int x = 0;
    int y = 0;
    int width = 0;
    int height = 0;
    itemBounds(index, x, y, width, height);
    const LibraryIndex::Book& item = items[static_cast<size_t>(start + index)];
    const bool favorite = isFavorite && isFavorite(item);
    needsDecode = drawItem(item, x, y, width, height, favorite) || needsDecode;
  }

  const int totalPages = pageCount();
  if (totalPages > 1) {
    const int trackTop = top() + 4;
    const int trackHeight = std::max(1, renderer.getScreenHeight() - contentBottomInset(layout) - trackTop - 4);
    const int thumbHeight = std::max(18, trackHeight / totalPages);
    const int thumbRange = std::max(0, trackHeight - thumbHeight);
    const int thumbY = trackTop + thumbRange * page / (totalPages - 1);
    const int x = renderer.getScreenWidth() - 7;
    renderer.rectangle.fill(x, trackTop, 3, trackHeight,
                            static_cast<int>(GfxRenderer::FillTone::Gray), false);
    renderer.rectangle.fill(x, thumbY, 3, thumbHeight, true);
  }
  return needsDecode;
}

}
}
