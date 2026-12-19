#include "ThumbnailList.h"

#include <BitmapRender.h>
#include <GfxRenderer.h>
#include <ImageDisplayCache.h>
#include <ImageRender.h>
#include <SDCardManager.h>

#include <algorithm>
#include <cctype>
#include <functional>
#include <string>
#include <utility>

#include "images/LibraryFilterRight.h"
#include "images/AudioFile.h"
#include "images/Star.h"
#include "state/SystemSetting.h"
#include "system/UiLayout.h"
#include "system/Fonts.h"
#include "system/MappedInputManager.h"
#include "util/AudioFolderCover.h"
#include "../../navigation/Menu.h"

namespace views {
namespace library {

namespace {

BitmapRender::RoundedOutside thumbnailRoundedOutside() {
  if (SETTINGS.bitmapRoundedCorners == 2) return BitmapRender::RoundedOutside::SubtlePaperOutside;
  if (SETTINGS.bitmapRoundedCorners != 0) return BitmapRender::RoundedOutside::PaperOutside;
  return BitmapRender::RoundedOutside::None;
}

std::string lower(std::string value) {
  std::transform(value.begin(), value.end(), value.begin(), [](const unsigned char character) {
    return static_cast<char>(std::tolower(character));
  });
  return value;
}

bool isAudio(const std::string& path) {
  const std::string value = lower(path);
  return (value.size() >= 4 && value.compare(value.size() - 4, 4, ".mp3") == 0) ||
         (value.size() >= 4 && value.compare(value.size() - 4, 4, ".m4a") == 0) ||
         (value.size() >= 4 && value.compare(value.size() - 4, 4, ".m4b") == 0);
}

std::string folderFor(const LibraryIndex::Book& book) {
  std::string folder = LibraryIndex::toStdString(book.folder);
  if (folder.empty()) {
    const std::string path = LibraryIndex::toStdString(book.path);
    const size_t slash = path.find_last_of('/');
    folder = slash == std::string::npos || slash == 0 ? "/" : path.substr(0, slash);
  }
  if (folder.empty() || folder == "/" || folder == "Root") return "Library";
  while (!folder.empty() && folder.front() == '/') folder.erase(folder.begin());
  const size_t slash = folder.find_last_of('/');
  if (slash != std::string::npos) folder = folder.substr(slash + 1);
  return folder.empty() ? "Library" : folder;
}

std::string metadataImagePath(const std::string& bookPath) {
  const std::string folderCover = AudioFolderCover::find(bookPath);
  if (!folderCover.empty()) return folderCover;

  const std::string extension = lower(bookPath);
  const bool xtc = extension.size() >= 4 && extension.compare(extension.size() - 4, 4, ".xtc") == 0;
  const char* roots[] = {xtc ? "/.metadata/xtc" : "/.metadata/epub",
                         xtc ? "/.metadata/epub" : "/.metadata/xtc"};
  const char* names[] = {"thumb.jpg", "thumb.png", "thumb.bmp", "cover.jpg", "cover.png", "cover.bmp"};
  for (const char* root : roots) {
    const std::string directory = std::string(root) + "/" + std::to_string(std::hash<std::string>{}(bookPath));
    for (const char* name : names) {
      const std::string path = directory + "/" + name;
      if (SdMan.exists(path.c_str())) return path;
    }
  }
  return {};
}

std::string folderImagePath(const std::string& folder) {
  const std::string base = folder == "/" ? std::string() : folder;
  const char* names[] = {"thumb.jpg", "thumb.png", "thumb.bmp", "cover.jpg", "cover.png", "cover.bmp"};
  for (const char* name : names) {
    const std::string path = base + "/" + name;
    if (SdMan.exists(path.c_str())) return path;
  }
  return {};
}

std::vector<std::string> siblingImagePaths(const std::string& path) {
  const size_t slash = path.find_last_of('/');
  if (slash == std::string::npos) return {};
  const std::string directory = path.substr(0, slash);
  const char* names[] = {"thumb.jpg", "thumb.png", "thumb.bmp", "cover.jpg", "cover.png", "cover.bmp"};
  std::vector<std::string> paths;
  for (const char* name : names) {
    const std::string candidate = directory + "/" + name;
    if (candidate != path && SdMan.exists(candidate.c_str())) paths.push_back(candidate);
  }
  return paths;
}

void drawFavoriteBadge(const GfxRenderer& renderer, const int x, const int y, const int width, const int height,
                       const bool favorite) {
  if (!favorite) return;
  constexpr int iconSize = 24;
  constexpr int badgePadding = 5;
  constexpr int badgeMargin = 5;
  constexpr int badgeSize = iconSize + badgePadding * 2;
  const int badgeX = x + std::max(0, width - badgeSize - badgeMargin);
  const int badgeY = y + std::max(0, height - badgeSize - badgeMargin);
  const bool rounded = SETTINGS.bitmapRoundedCorners != 0;
  const bool subtleRounded = SETTINGS.bitmapRoundedCorners == 2;
  renderer.rectangle.fill(badgeX, badgeY, badgeSize, badgeSize,
                          static_cast<int>(GfxRenderer::FillTone::Ink), rounded, subtleRounded);
  renderer.bitmap.icon(Star, badgeX + badgePadding, badgeY + badgePadding, iconSize, iconSize,
                       BitmapRender::Orientation::None, true);
}

}

ThumbnailList::ThumbnailList(GfxRenderer& renderer, MappedInputManager& mappedInput,
                             const LibraryIndex::BookVector& items,
                             const LibraryIndex::BookVector& books,
                             std::function<void(int, bool)> select,
                             std::function<bool(const LibraryIndex::Book&)> isFavorite,
                             std::function<void(int, int)> outsideTap,
                             std::function<std::string(const LibraryIndex::Book&)> customThumbnail,
                             std::function<bool()> stripLeadingFolderSlash)
    : renderer(renderer), mappedInput(mappedInput), items(items), books(books), select(std::move(select)),
      isFavorite(std::move(isFavorite)), outsideTap(std::move(outsideTap)),
      customThumbnail(std::move(customThumbnail)), stripLeadingFolderSlash(std::move(stripLeadingFolderSlash)) {}

void ThumbnailList::reset() {
  page = 0;
  resolvedThumbnailPaths_.clear();
  candidatePaths_.clear();
}

void ThumbnailList::setPage(const int value) { page = std::max(0, std::min(value, pageCount() - 1)); }

int ThumbnailList::top() const {
#if defined(FREEINK_DEVICE_METALIO_EINK4_PLUS) && FREEINK_DEVICE_METALIO_EINK4_PLUS
  return navigation::Menu::height - 10;
#elif defined(FREEINK_DEVICE_EEGO_A4)
  return navigation::Menu::height - 15;
#else
  return navigation::Menu::height - 5;
#endif
}

int ThumbnailList::bottomInset() const {
  const int base = SETTINGS.hiddenMenu != 0 ? UiLayout::LIBRARY_BOTTOM_BAR_HEIGHT : navigation::Menu::bottomInset();
#if defined(FREEINK_DEVICE_METALIO_EINK4_PLUS) && FREEINK_DEVICE_METALIO_EINK4_PLUS
  return base + metalioBottomInset;
#else
  return base;
#endif
}

int ThumbnailList::rowHeight() const {
#if defined(FREEINK_DEVICE_METALIO_EINK4_PLUS) && FREEINK_DEVICE_METALIO_EINK4_PLUS
  const int available = std::max(1, renderer.getScreenHeight() - top() - bottomInset());
  const int fiveRowHeight = available / 5;
  return std::max(thumbnailHeight + 10, std::min(normalRowHeight, fiveRowHeight));
#else
  const int available = std::max(1, renderer.getScreenHeight() - top() - bottomInset());
  return std::max(1, available / visibleRows());
#endif
}

int ThumbnailList::visibleRows() const {
#if defined(FREEINK_DEVICE_METALIO_EINK4_PLUS) && FREEINK_DEVICE_METALIO_EINK4_PLUS
  const int available = std::max(1, renderer.getScreenHeight() - top() - bottomInset());
  return std::max(1, available / rowHeight());
#else
  const int available = std::max(1, renderer.getScreenHeight() - top() - bottomInset());
  constexpr int minimumRowHeight = thumbnailHeight + 20;
  return std::max(1, available / minimumRowHeight);
#endif
}

int ThumbnailList::pageCount() const {
  const int rows = visibleRows();
  return std::max(1, (static_cast<int>(items.size()) + rows - 1) / rows);
}

int ThumbnailList::itemAt(const int x, const int y) const {
  (void)x;
  if (y < top()) return -1;
  const int row = (y - top()) / rowHeight();
  const int rows = visibleRows();
  if (row < 0 || row >= rows || y >= top() + rows * rowHeight()) return -1;
  const int index = page * rows + row;
  return index >= 0 && index < static_cast<int>(items.size()) ? index : -1;
}

bool ThumbnailList::handleInput() {
  if (mappedInput.wasTouchSwipeUp() || mappedInput.wasPressed(MappedInputManager::Button::Down) ||
      mappedInput.wasPressed(MappedInputManager::Button::PageForward)) {
    page = page + 1 < pageCount() ? page + 1 : 0;
    mappedInput.discardPendingSwipe();
    return true;
  }
  if (mappedInput.wasTouchSwipeDown() || mappedInput.wasPressed(MappedInputManager::Button::Up) ||
      mappedInput.wasPressed(MappedInputManager::Button::PageBack)) {
    if (page > 0) --page;
    mappedInput.discardPendingSwipe();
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

std::string ThumbnailList::titleFor(const LibraryIndex::Book& book) {
  if (book.type == LibraryIndex::Book::Type::FOLDER) {


    if (book.hasMetadata && !book.title.empty()) return LibraryIndex::toStdString(book.title);
    const std::string path = LibraryIndex::toStdString(book.path);
    if (path == "/" || path.empty()) return "Library";
    const size_t end = path.find_last_not_of('/');
    if (end == std::string::npos) return "Library";
    const size_t slash = path.find_last_of('/', end);
    const size_t start = slash == std::string::npos ? 0 : slash + 1;
    return path.substr(start, end - start + 1);
  }
  if (!book.title.empty()) return LibraryIndex::toStdString(book.title);
  const std::string path = LibraryIndex::toStdString(book.path);
  const size_t slash = path.find_last_of('/');
  const size_t start = slash == std::string::npos ? 0 : slash + 1;
  const size_t dot = path.find_last_of('.');
  const size_t end = dot == std::string::npos || dot < start ? path.size() : dot;
  return path.substr(start, end - start);
}

std::string ThumbnailList::thumbnailPathFor(const LibraryIndex::Book& book) const {
  if (customThumbnail) {
    const std::string custom = customThumbnail(book);
    if (!custom.empty()) return custom;
  }

  const std::string bookPath = LibraryIndex::toStdString(book.path);
  const auto cached = resolvedThumbnailPaths_.find(bookPath);
  if (cached != resolvedThumbnailPaths_.end()) return cached->second;

  std::string resolved;
  if (book.type == LibraryIndex::Book::Type::FOLDER) {
    if (!book.thumbnailPath.empty()) {
      resolved = LibraryIndex::toStdString(book.thumbnailPath);
    } else {
      resolved = folderImagePath(bookPath);
      if (resolved.empty() && !book.firstBookPath.empty()) {
        resolved = metadataImagePath(LibraryIndex::toStdString(book.firstBookPath));
      }
    }

    if (resolved.empty()) {
      const std::string prefix = bookPath == "/" ? "/" : bookPath + "/";
      for (const LibraryIndex::Book& child : books) {
        if (child.type != LibraryIndex::Book::Type::BOOK ||
            child.path.compare(0, prefix.size(), prefix) != 0) {
          continue;
        }
        resolved = metadataImagePath(LibraryIndex::toStdString(child.path));
        break;
      }
    }
  } else {
    std::string lowerPath = bookPath;
    std::transform(lowerPath.begin(), lowerPath.end(), lowerPath.begin(), [](const unsigned char c) {
      return static_cast<char>(std::tolower(c));
    });
    const auto hasSuffix = [&lowerPath](const char* suffix) {
      const size_t length = std::char_traits<char>::length(suffix);
      return lowerPath.size() >= length && lowerPath.compare(lowerPath.size() - length, length, suffix) == 0;
    };
    if (hasSuffix(".jpg") || hasSuffix(".jpeg") || hasSuffix(".png") || hasSuffix(".bmp")) {
      resolved = bookPath;
    }

    // Folder artwork is shared by every audio chapter and must win over an
    // older per-file cache path that may already be stored in folder.idx.
    const std::string folderCover = AudioFolderCover::find(bookPath);
    if (!resolved.empty()) {
      // Standalone image: keep its source path.
    } else if (!folderCover.empty()) {
      resolved = folderCover;
    } else if (!book.thumbnailPath.empty()) {
      resolved = LibraryIndex::toStdString(book.thumbnailPath);
    } else {
      resolved = metadataImagePath(bookPath);
    }
  }
  if (!resolved.empty()) resolvedThumbnailPaths_[bookPath] = resolved;
  return resolved;
}

bool ThumbnailList::renderThumbnail(const LibraryIndex::Book& book, const int x, const int y, const int height,
                                    const bool favorite) const {
  const std::string path = thumbnailPathFor(book);
  const int imageX = x + 2;
  const int imageY = y + 2;
  const int imageWidth = thumbnailWidth - 4;
  const int imageHeight = std::max(1, height - 4);
  ImageRender::Options options;
  options.cropToFill = true;
  options.asyncDisplayCache = true;
  options.useDisplayCache = true;
  options.cacheNamespace = ImageDisplayCacheNamespace::Library;
  options.roundedOutside = thumbnailRoundedOutside();
  ImageDisplayCacheOptions sourceOptions;
  sourceOptions.cropToFill = true;
  sourceOptions.mode = options.mode;
  sourceOptions.renderPlane = static_cast<uint8_t>(renderer.getRenderMode());
  sourceOptions.cacheNamespace = ImageDisplayCacheNamespace::Book;
  ImageDisplayCacheOptions targetOptions;
  targetOptions.cropToFill = true;
  targetOptions.cropAnchor = 128;
  targetOptions.cropAnchorY = 128;
  targetOptions.mode = options.mode;
  targetOptions.renderPlane = static_cast<uint8_t>(renderer.getRenderMode());
  targetOptions.roundedOutside = options.roundedOutside;
  targetOptions.cacheNamespace = ImageDisplayCacheNamespace::Library;

  bool rendered = false;
  const auto renderCandidate = [&](const std::string& candidate) {
    if (ImageRender::create(renderer, candidate).renderDisplayCacheOnly(imageX, imageY, imageWidth, imageHeight,
                                                                         options)) {
      return true;
    }
    if (ImageDisplayCache::renderResizedFromCache(renderer, candidate, candidate, imageX, imageY, imageWidth,
                                                   imageHeight, sourceOptions, targetOptions, true)) {
      return true;
    }
    return ImageRender::create(renderer, candidate).render(imageX, imageY, imageWidth, imageHeight, options);
  };

  if (!path.empty()) rendered = renderCandidate(path);
  if (!rendered && !path.empty()) {
    const auto cachedCandidates = candidatePaths_.find(path);
    if (cachedCandidates != candidatePaths_.end()) {
      for (const std::string& candidate : cachedCandidates->second) {
        if (renderCandidate(candidate)) {
          rendered = true;
          break;
        }
      }
    } else {
      const std::vector<std::string> siblings = siblingImagePaths(path);
      candidatePaths_[path] = siblings;
      for (const std::string& candidate : siblings) {
        if (renderCandidate(candidate)) {
          rendered = true;
          break;
        }
      }
    }
  }
  if (rendered) {
    const BitmapRender::RoundedOutside roundedOutside = thumbnailRoundedOutside();
    const bool rounded = roundedOutside != BitmapRender::RoundedOutside::None;
    const bool subtle = roundedOutside == BitmapRender::RoundedOutside::SubtlePaperOutside ||
                        roundedOutside == BitmapRender::RoundedOutside::SubtleSparseInkAlignedOutside;
    if (!rounded) {
      renderer.rectangle.render(x, y, thumbnailWidth, height, true);
    } else {
      renderer.rectangle.render(x, y, thumbnailWidth, height, true, true, subtle);
    }
    drawFavoriteBadge(renderer, imageX, imageY, imageWidth, imageHeight, favorite);
    return false;
  }

  const BitmapRender::RoundedOutside roundedOutside = thumbnailRoundedOutside();
  const bool rounded = roundedOutside != BitmapRender::RoundedOutside::None;
  const bool subtle = roundedOutside == BitmapRender::RoundedOutside::SubtlePaperOutside ||
                      roundedOutside == BitmapRender::RoundedOutside::SubtleSparseInkAlignedOutside;
  renderer.rectangle.fill(x, y, thumbnailWidth, height, false, rounded);
  if (!rounded) {
    renderer.rectangle.dotted(x, y, thumbnailWidth, height, true);
  } else {
    renderer.rectangle.render(x, y, thumbnailWidth, height, true, true, subtle);
  }
  if (book.type == LibraryIndex::Book::Type::BOOK && isAudio(LibraryIndex::toStdString(book.path))) {
    constexpr int audioIconSize = 40;
    renderer.bitmap.iconScaled(AudioFile, x + (thumbnailWidth - audioIconSize) / 2,
                               y + (height - audioIconSize) / 2, 40, 40,
                               audioIconSize, audioIconSize);
  }
  drawFavoriteBadge(renderer, imageX, imageY, imageWidth, imageHeight, favorite);
  return !path.empty() && renderer.shouldDeferImageDecode();
}

bool ThumbnailList::render() const {
  const int rows = visibleRows();
  const int currentRowHeight = rowHeight();
  const int start = page * rows;
  const int end = std::min(static_cast<int>(items.size()), start + rows);
  const int width = renderer.getScreenWidth();
  const int titleFont = systemFontId();
  const int descriptionFont = systemFontIdForPointSize(10);
  const int caretX = width - sideMargin - caretSize;
  const int textX = sideMargin + thumbnailWidth + textGap;
  const int textWidth = std::max(40, caretX - textX - textGap);
  const bool stripSlash = stripLeadingFolderSlash && stripLeadingFolderSlash();

  bool needsDecode = false;
  for (int index = start; index < end; ++index) {
    const int row = index - start;
    const int rowY = top() + row * currentRowHeight;
    const int currentThumbnailHeight = std::max(1, (currentRowHeight * 93 * 93) / 10000);
    const LibraryIndex::Book& book = items[static_cast<size_t>(index)];
    const bool favorite = isFavorite && isFavorite(book);
    needsDecode = renderThumbnail(book, sideMargin, rowY + (currentRowHeight - currentThumbnailHeight) / 2,
                                  currentThumbnailHeight, favorite) || needsDecode;

    const std::string title = renderer.text.truncate(titleFont, titleFor(book).c_str(), textWidth,
                                                     EpdFontFamily::REGULAR);
    int titleY = rowY + 23;
#if defined(FREEINK_DEVICE_METALIO_EINK4_PLUS) && FREEINK_DEVICE_METALIO_EINK4_PLUS
    const int titleLineHeight = renderer.text.getLineHeight(titleFont);
    const int descriptionLineHeight = renderer.text.getLineHeight(descriptionFont);
    const int textBlockHeight = titleLineHeight + 12 + descriptionLineHeight;
    titleY = rowY + std::max(0, (currentRowHeight - textBlockHeight) / 2);
#endif
    renderer.text.render(titleFont, textX, titleY, title.c_str(), true, EpdFontFamily::REGULAR);

    std::string folder = folderFor(book);
    if (stripSlash && folder.size() > 1 && folder.front() == '/') folder.erase(folder.begin());
    const std::string description = renderer.text.truncate(descriptionFont, folder.c_str(), textWidth);
    const int descriptionY = titleY + renderer.text.getLineHeight(titleFont) + 12;
    renderer.text.render(descriptionFont, textX, descriptionY, description.c_str(), true,
                         EpdFontFamily::REGULAR);

    const int caretY = rowY + (currentRowHeight - caretSize) / 2;
    renderer.bitmap.iconScaled(LibraryFilterRight, caretX, caretY, 32, 30, caretSize, caretSize);
    if (index + 1 < end) {
      renderer.line.render(sideMargin, rowY + currentRowHeight - 1, width - sideMargin,
                           rowY + currentRowHeight - 1, true,
                           LineRender::Style::Dotted);
    }
  }

  const int totalPages = pageCount();
  if (totalPages > 1) {
    const int trackTop = top() + 4;
    const int trackHeight = std::max(1, rows * currentRowHeight - 8);
    const int thumbHeight = std::max(18, trackHeight / totalPages);
    const int thumbRange = std::max(0, trackHeight - thumbHeight);
    const int thumbY = trackTop + thumbRange * page / (totalPages - 1);
    renderer.rectangle.fill(width - 7, trackTop, 3, trackHeight,
                            static_cast<int>(GfxRenderer::FillTone::Gray), false);
    renderer.rectangle.fill(width - 7, thumbY, 3, thumbHeight, true);
  }
  return needsDecode;
}

}
}
