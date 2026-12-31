#include "Carousel.h"
#include "FourBookCarouselLayout.h"
#include "SlideCarousel.h"

#include <BitmapRender.h>
#include <GfxRenderer.h>
#include <ImageRender.h>
#include <SDCardManager.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <string>
#include <unordered_set>
#include <vector>

#include "Epub/PsramAllocator.h"
#include "state/RecentBooks.h"
#include "state/SystemSetting.h"
#include "system/Fonts.h"
#include "system/UiLayout.h"

namespace {
constexpr int kLeftCardMargin = UiLayout::PAGE_INSET;
constexpr int kLeftCardGap = 20;

bool evenThumbnails() { return SETTINGS.thumbnailSize == SystemSetting::THUMBNAIL_EVEN; }

std::string thumbnailPath(const RecentBook& book) {



  if (!book.thumbnailPath.empty()) return book.thumbnailPath;

  std::vector<std::string> directories;
  if (!book.cachePath.empty()) directories.push_back(book.cachePath);
  if (!book.path.empty()) {
    std::string lowerPath = book.path;
    std::transform(lowerPath.begin(), lowerPath.end(), lowerPath.begin(), [](const unsigned char value) {
      return static_cast<char>(std::tolower(value));
    });
    const char* root = lowerPath.size() >= 4 && lowerPath.compare(lowerPath.size() - 4, 4, ".xtc") == 0
                           ? "/.metadata/xtc"
                           : "/.metadata/epub";
    const std::string hashedDirectory = std::string(root) + "/" + std::to_string(std::hash<std::string>{}(book.path));
    if (std::find(directories.begin(), directories.end(), hashedDirectory) == directories.end()) {
      directories.push_back(hashedDirectory);
    }
    const size_t slash = book.path.find_last_of('/');
    const std::string folder = slash == std::string::npos ? "/" : book.path.substr(0, slash);
    if (std::find(directories.begin(), directories.end(), folder) == directories.end()) directories.push_back(folder);
  }
  for (const std::string& directory : directories) {
    for (const char* name : {"thumb.jpg", "thumb.png", "thumb.bmp", "cover.jpg", "cover.png", "cover.bmp"}) {
      const std::string candidate = directory == "/" ? "/" + std::string(name) : directory + "/" + name;
      if (SdMan.exists(candidate.c_str())) return candidate;
    }
  }
  INX_SERIAL.printf("[%lu] [HOME][CAROUSEL] thumbnail missing book=%s cache=%s stored=%s\n", millis(), book.path.c_str(),
                    book.cachePath.c_str(), book.thumbnailPath.c_str());
  return {};
}

using FailedThumbnailPathSet =
    std::unordered_set<std::string, std::hash<std::string>, std::equal_to<std::string>, EpubPsramAllocator<std::string>>;

FailedThumbnailPathSet& failedThumbnailPaths() {
  static FailedThumbnailPathSet paths;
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

std::string usableThumbnailPath(const RecentBook& book) {
  const std::string path = thumbnailPath(book);
  if (failedThumbnailPaths().find(path) == failedThumbnailPaths().end()) return path;
  const std::vector<std::string> siblings = siblingImagePaths(path);
  return siblings.empty() ? std::string() : siblings.front();
}

std::string bookTitle(const RecentBook& book) {
  if (!book.title.empty()) return book.title;
  const size_t slash = book.path.find_last_of('/');
  const size_t start = slash == std::string::npos ? 0 : slash + 1;
  const size_t dot = book.path.find_last_of('.');
  const size_t end = dot == std::string::npos || dot < start ? book.path.size() : dot;
  return book.path.substr(start, end - start);
}

struct CoverBounds {
  int x, y, width, height;
};

CoverBounds fittedCoverBounds(const RecentBook& book, int x, int y, int width, int height) {
  if (book.thumbnailWidth <= 0 || book.thumbnailHeight <= 0) return {x, y, width, height};
  const float scale = std::min(static_cast<float>(width) / book.thumbnailWidth,
                               static_cast<float>(height) / book.thumbnailHeight);
  const int fittedWidth = std::max(1, static_cast<int>(std::lround(book.thumbnailWidth * scale)));
  const int fittedHeight = std::max(1, static_cast<int>(std::lround(book.thumbnailHeight * scale)));
  return {x + (width - fittedWidth) / 2, y + (height - fittedHeight) / 2, fittedWidth, fittedHeight};
}

void renderCover(GfxRenderer& renderer, const RecentBook& book, const int x, const int y, const int width,
                 const int height, const int font, const float cropAnchorX = 0.5f, const bool cropToFill = true,
                 const HomeTheme::CarouselShadowStyle shadowStyle = HomeTheme::CarouselShadowStyle::None,
                 const bool uniformFrame = false, const bool ditherCorners = false) {


  const std::string path = usableThumbnailPath(book);
  CoverBounds background{x, y, width, height};
  if (!path.empty() && !cropToFill && !uniformFrame) {
    background = fittedCoverBounds(book, x, y, width, height);
  }
  const int backgroundX = background.x;
  const int backgroundY = background.y;
  const int backgroundWidth = background.width;
  const int backgroundHeight = background.height;
  const bool rounded = SETTINGS.bitmapRoundedCorners != 0;
  const bool subtleRounded = SETTINGS.bitmapRoundedCorners == 2;
  BaseCarousel::renderShadow(renderer, backgroundX + 6, backgroundY + 6, backgroundWidth, backgroundHeight,
                             shadowStyle);

  renderer.rectangle.fill(backgroundX, backgroundY, backgroundWidth, backgroundHeight, false, rounded,
                          subtleRounded);
  if (!path.empty()) {
    ImageRender::Options options;
    options.cropToFill = cropToFill;
    options.cropAnchorX = cropAnchorX;
    options.useDisplayCache = true;
    options.asyncDisplayCache = true;
    options.cacheNamespace = ImageDisplayCacheNamespace::Widgets;
    if (SETTINGS.bitmapRoundedCorners == 0) {
      options.roundedOutside = BitmapRender::RoundedOutside::None;
    } else if (SETTINGS.bitmapRoundedCorners == 2) {
      options.roundedOutside = ditherCorners ? BitmapRender::RoundedOutside::SubtleSparseInkAlignedOutside
                                             : BitmapRender::RoundedOutside::SubtlePaperOutside;
    } else {
      options.roundedOutside = ditherCorners ? BitmapRender::RoundedOutside::SparseInkAlignedOutside
                                             : BitmapRender::RoundedOutside::PaperOutside;
    }
    const CoverBounds image = cropToFill ? CoverBounds{x, y, width, height}
                                         : fittedCoverBounds(book, x, y, width, height);
    auto renderImage = [&](const std::string& candidate) {
      const bool rendered = ImageRender::create(renderer, candidate).render(image.x, image.y, image.width,
                                                                             image.height, options);
      if (!rendered || renderer.shouldDeferImageDecode()) {
        INX_SERIAL.printf("[%lu] [HOME][CAROUSEL] path=%s rect=%d,%d %dx%d defer=%d rendered=%d\n", millis(),
                          candidate.c_str(), image.x, image.y, image.width, image.height,
                          renderer.shouldDeferImageDecode() ? 1 : 0, rendered ? 1 : 0);
      }
      if (!rendered && !renderer.shouldDeferImageDecode()) failedThumbnailPaths().insert(candidate);
      return rendered;
    };
    const bool rendered = renderImage(path);
    bool renderedWithFallback = rendered;
    if (!rendered && !renderer.shouldDeferImageDecode()) {
      for (const std::string& candidate : siblingImagePaths(path)) {
        if (renderImage(candidate)) {
          renderedWithFallback = true;
          break;
        }
      }
    }
    if (renderedWithFallback) {
      renderer.rectangle.render(backgroundX, backgroundY, backgroundWidth, backgroundHeight, true,
                                SETTINGS.bitmapRoundedCorners != 0, SETTINGS.bitmapRoundedCorners == 2);
      if (rounded && (ditherCorners || shadowStyle == HomeTheme::CarouselShadowStyle::Gray)) {
        if (ditherCorners) {
        renderer.bitmap.maskRoundedOutside(
            image.x, image.y, image.width, image.height,
            subtleRounded ? BitmapRender::RoundedOutside::SubtleSparseInkAlignedOutside
                          : BitmapRender::RoundedOutside::SparseInkAlignedOutside);
        BaseCarousel::restoreDitheredCorners(renderer, image.x, image.y, image.width, image.height);
        }
        BaseCarousel::restoreDitheredShadowCorners(renderer, backgroundX, backgroundY, backgroundWidth, backgroundHeight,
                                                   shadowStyle != HomeTheme::CarouselShadowStyle::None);
      }
      return;
    }
  }

  renderer.rectangle.fill(backgroundX, backgroundY, backgroundWidth, backgroundHeight, false, rounded, subtleRounded);
  renderer.rectangle.render(backgroundX, backgroundY, backgroundWidth, backgroundHeight, true, rounded, subtleRounded);
  if (rounded && (ditherCorners || shadowStyle == HomeTheme::CarouselShadowStyle::Gray)) {
    if (ditherCorners) {
      BaseCarousel::restoreDitheredCorners(renderer, backgroundX, backgroundY, backgroundWidth, backgroundHeight);
    }
    BaseCarousel::restoreDitheredShadowCorners(renderer, backgroundX, backgroundY, backgroundWidth, backgroundHeight,
                                               shadowStyle != HomeTheme::CarouselShadowStyle::None);
  }
  const std::string text = bookTitle(book);
  const int maxTextWidth = std::max(1, backgroundWidth - 8);
  const std::string shown = renderer.text.truncate(font, text.c_str(), maxTextWidth, EpdFontFamily::REGULAR);
  const int lineHeight = renderer.text.getLineHeight(font);
  const int textWidth = renderer.text.getWidth(font, shown.c_str());
  const int textX = backgroundX + std::max(4, (backgroundWidth - std::min(backgroundWidth - 8, textWidth)) / 2);
  renderer.text.render(font, textX, backgroundY + std::max(4, (backgroundHeight - lineHeight) / 2), shown.c_str(), true,
                       EpdFontFamily::REGULAR);
}

void renderProgressTag(GfxRenderer& renderer, const RecentBook& book, const int x, const int y, const int width,
                       const int height) {
  if (width < 8 || height < 8) return;

  constexpr int paddingX = 6;
  constexpr int paddingY = 4;
  constexpr int margin = 5;
  const int font = systemFontIdForPointSize(8);
  const int percentage =
      book.progress < 0.0f ? 0 : std::max(0, std::min(100, static_cast<int>(book.progress * 100.0f + 0.5f)));
  const std::string label = std::to_string(percentage) + "%";
  const int tagWidth = renderer.text.getWidth(font, label.c_str()) + paddingX * 2;
  const int tagHeight = renderer.text.getLineHeight(font) + paddingY * 2;
  const int tagX = x + std::max(0, width - tagWidth - margin);
  const int tagY = y + margin;
  const bool rounded = SETTINGS.bitmapRoundedCorners != 0;
  const bool subtleRounded = SETTINGS.bitmapRoundedCorners == 2;
  renderer.rectangle.fill(tagX, tagY, tagWidth, tagHeight, static_cast<int>(GfxRenderer::FillTone::Ink), rounded,
                          subtleRounded);
  renderer.rectangle.render(tagX, tagY, tagWidth, tagHeight, false, rounded, subtleRounded);
  renderer.text.render(font, tagX + paddingX, tagY + paddingY, label.c_str(), false);
}

void preloadCover(GfxRenderer& renderer, const RecentBook& book, const int x, const int y, const int width,
                  const int height, const float cropAnchorX, const bool cropToFill = true) {
  const std::string path = usableThumbnailPath(book);
  if (path.empty()) return;

  ImageRender::Options options;
  options.cropToFill = cropToFill;
  options.cropAnchorX = cropAnchorX;
  options.useDisplayCache = true;
  options.cacheNamespace = ImageDisplayCacheNamespace::Widgets;
  if (SETTINGS.bitmapRoundedCorners == 2) {
    options.roundedOutside = BitmapRender::RoundedOutside::SubtlePaperOutside;
  } else if (SETTINGS.bitmapRoundedCorners != 0) {
    options.roundedOutside = BitmapRender::RoundedOutside::PaperOutside;
  }
  const CoverBounds image = cropToFill ? CoverBounds{x, y, width, height}
                                       : fittedCoverBounds(book, x, y, width, height);
  ImageRender::create(renderer, path).preloadDisplayCache(image.x, image.y, image.width, image.height, options);
}

using CarouselBounds = CenteredCarouselBounds;

struct LeftCardBounds {
  int x;
  int y;
  int width;
  int height;
};

size_t visibleBookCount(const RecentBookVector& books, const bool hideFirst) {
  return hideFirst && !books.empty() ? books.size() - 1 : books.size();
}

size_t visibleBookIndex(const RecentBookVector& books, const int index, const bool hideFirst) {
  const size_t first = hideFirst ? 1 : 0;
  const size_t count = visibleBookCount(books, hideFirst);
  if (count == 0) return 0;
  const int normalized = ((index % static_cast<int>(count)) + static_cast<int>(count)) % static_cast<int>(count);
  return first + static_cast<size_t>(normalized);
}

LeftCardBounds leftCardBounds(const RecentBook& book, const int cardX, const int y, const int width, const int height,
                              const bool fullHeight, const bool fitAvailableHeight = false,
                              const int alignedBottom = -1) {
  constexpr int horizontalPadding = kLeftCardMargin;
  const int topPadding = fitAvailableHeight ? 0 : (fullHeight ? 5 : UiLayout::WIDGET_VERTICAL_INSET);
  const int bottomPadding = fitAvailableHeight ? 0 : (fullHeight ? 5 : UiLayout::WIDGET_VERTICAL_INSET);
  constexpr int gap = kLeftCardGap;
  const int contentHeight = std::max(24, height - topPadding - bottomPadding);
  const int sourceWidth = book.thumbnailWidth > 0 ? book.thumbnailWidth : 2;
  const int sourceHeight = book.thumbnailHeight > 0 ? book.thumbnailHeight : 3;
  const int naturalWidth =
      std::max(24, static_cast<int>(std::lround(static_cast<float>(contentHeight) * sourceWidth / sourceHeight)));
  const int maxCardWidth = std::max(24, (width - horizontalPadding - gap * 2) * 9 / 20);
  const int cardWidth = std::min(naturalWidth, maxCardWidth);
  const int cardHeight =
      std::max(24, std::min(contentHeight,
                            static_cast<int>(std::lround(static_cast<float>(cardWidth) * sourceHeight / sourceWidth))));
  const int cardY = (alignedBottom >= 0 ? alignedBottom : y + height - bottomPadding) - cardHeight;
  return {cardX, cardY, cardWidth, cardHeight};
}

int leftCardAlignedBottom(const RecentBookVector& books, const int current, const int visible,
                          const bool hideFirst, const int y, const int width, const int height,
                          const bool fullHeight, const bool centerNoMenu,
                          const bool fitAvailableHeight = false) {
  const int topPadding = fitAvailableHeight ? 0 : (fullHeight ? 5 : UiLayout::WIDGET_VERTICAL_INSET);
  const int bottomPadding = fitAvailableHeight ? 0 : (fullHeight ? 5 : UiLayout::WIDGET_VERTICAL_INSET);
  const int defaultBottom = y + height - bottomPadding;
  if (!centerNoMenu || visible <= 0) return defaultBottom;

  int maxCardHeight = 0;
  for (int offset = 0; offset < visible; ++offset) {
    const size_t bookIndex = visibleBookIndex(books, current + offset, hideFirst);
    maxCardHeight = std::max(maxCardHeight,
                             leftCardBounds(books[bookIndex], 0, y, width, height, fullHeight,
                                            fitAvailableHeight).height);
  }
  const int usableHeight = std::max(0, height - topPadding - bottomPadding);
  return y + topPadding + (usableHeight + maxCardHeight) / 2;
}

CarouselBounds bounds(const int areaX, const int areaY, const int areaW, const int areaH, const bool fullHeight,
                      const bool sparse, const bool fitAvailableHeight = false) {
  if (sparse) {
    constexpr int horizontalInset = 20;
    constexpr int verticalInset = 10;
    const auto center = carouselCoverSize(std::max(40, areaW - horizontalInset * 2),
                                          std::max(50, areaH - verticalInset * 2));
    return {areaX + (areaW - center.width) / 2, areaY + (areaH - center.height) / 2,
            center.width, center.height, areaX, areaY, 0, 0, 0};
  }
  return centeredCarouselBounds(areaX, areaY, areaW, areaH, fullHeight, 200, 300,
                                SETTINGS.hiddenMenu != 0 ? 5 : 0, fitAvailableHeight);
}

CarouselBounds twoBookBounds(const int areaX, const int areaY, const int areaW, const int areaH,
                             const bool fullHeight, const bool sparse, const bool fitAvailableHeight = false) {
  const int leftMargin = sparse ? 20 : UiLayout::PAGE_INSET;
  const int gap = 20;
  constexpr int horizontalInset = 20;
  constexpr int verticalInset = 10;
  const int inset = sparse ? verticalInset : (fullHeight ? 5 : UiLayout::WIDGET_VERTICAL_INSET);
  const int targetHeight = std::max(50, areaH - inset * 2);
#if defined(FREEINK_DEVICE_METALIO_EINK4_PLUS) && FREEINK_DEVICE_METALIO_EINK4_PLUS
  const int centerWidthLimit = sparse
                                   ? std::max(40, (areaW - horizontalInset * 2 - gap) * 10 / 19)
                                   : std::min(204, std::max(40, areaW * 3 / 5));
  const int centerHeightLimit = fitAvailableHeight ? areaH
                                                   : sparse ? targetHeight + kCarouselCenterReduction
                                       : std::min(312, std::max(50, areaH - (fullHeight ? 10 : 28)));
#else
  const int centerWidthLimit = sparse
                                   ? std::max(40, (areaW - horizontalInset * 2 - gap) * 10 / 19)
                                   : std::min(204, std::max(40, areaW * 3 / 5));
  const int centerHeightLimit = sparse ? targetHeight + kCarouselCenterReduction
                                       : std::min(312, std::max(50, areaH - (fullHeight ? 10 : 28)));
#endif
  const int fittedWidthLimit = fitAvailableHeight
                                   ? std::max(centerWidthLimit, (centerHeightLimit * 2 + 1) / 3)
                                   : centerWidthLimit;
  const auto center = carouselCoverSize(fittedWidthLimit, centerHeightLimit);
  const int centerWidth = center.width;
  const int centerHeight = center.height;
  const auto originalSide = carouselCoverSize(centerWidth, centerHeight * 9 / 10);
  const int sideHeight = originalSide.height;
  const int sideWidth = originalSide.width;
  const int centerX = areaX + leftMargin;
  const int centerY = areaY + (areaH - centerHeight) / 2;
  const int sideReduction = kCarouselSideReduction + (SETTINGS.hiddenMenu != 0 ? 5 : 0);
  const auto smallerSide = carouselCoverSize(sideWidth, sideHeight - sideReduction);
  const int smallerSideHeight = smallerSide.height;
  const int smallerSideWidth = smallerSide.width;
  const int sideY = centerY + centerHeight - smallerSideHeight;
  return reduceCarouselCenter({centerX, centerY, centerWidth, centerHeight,
          centerX + centerWidth + gap + (sideWidth - smallerSideWidth) / 2, sideY,
          smallerSideWidth, smallerSideHeight, gap});
}

struct LargeCenterCarouselBounds {
  int centerX, centerY, centerWidth, centerHeight;
  int leftX, leftY, sideWidth, sideHeight, leftVisibleWidth;
  int rightX, rightY, rightVisibleX, rightVisibleWidth;
};





LargeCenterCarouselBounds largeCenterBounds(const int areaX, const int areaY, const int areaW, const int areaH,
                                            const bool fullHeight) {
  const int verticalPadding = fullHeight ? 10 : 20;
  const int maxHeight = std::max(40, areaH - verticalPadding * 2);



  const auto center = carouselCoverSize(std::max(60, areaW * 3 / 5), maxHeight);


  const int baseGap = std::max(4, std::min(8, areaW / 80));


  const int gap = baseGap * 4;



  const int sideWidth = std::max(24, (areaW - center.width - baseGap * 2) / 2);


  const int sideHeight = std::max(24, center.height * 4 / 5
#if defined(FREEINK_DEVICE_EEGO_A4) && FREEINK_DEVICE_EEGO_A4
                                  + 10
#endif
  );
  const int centerX = areaX + (areaW - center.width) / 2;
  const int centerY = areaY + (areaH - center.height) / 2;
  const int edgeOffset = gap - baseGap;
  const int leftX = areaX - edgeOffset;
  const int rightX = areaX + areaW - sideWidth + edgeOffset;
  const int bottomY = centerY + center.height;
  const int sideY = bottomY - sideHeight;
  const int leftVisibleWidth = std::max(0, std::min(areaX + areaW, leftX + sideWidth) - areaX);
  const int rightVisibleX = std::max(areaX, rightX);
  const int rightVisibleWidth = std::max(0, areaX + areaW - rightVisibleX);
  return {centerX, centerY, center.width, center.height,
          leftX, sideY, sideWidth, sideHeight, leftVisibleWidth,
          rightX, sideY, rightVisibleX, rightVisibleWidth};
}

void renderLargeCenter(GfxRenderer& renderer, const RecentBookVector& books, const int index,
                       const LargeCenterCarouselBounds& layout, const bool hideFirst, const bool showProgress,
                       const HomeTheme::CarouselShadowStyle shadowStyle, const bool ditherCorners) {
  const size_t count = visibleBookCount(books, hideFirst);
  if (count < 3) return;
  const size_t current = visibleBookIndex(books, index, hideFirst);
  const size_t previous = visibleBookIndex(books, index - 1, hideFirst);
  const size_t next = visibleBookIndex(books, index + 1, hideFirst);
  const int sideFont = systemFontIdForPointSize(10);
  const int centerFont = systemFontIdForPointSize(14);



  renderCover(renderer, books[previous], layout.leftX, layout.leftY, layout.sideWidth, layout.sideHeight, sideFont,
              1.0f, true, shadowStyle, true, ditherCorners);
  renderCover(renderer, books[next], layout.rightX, layout.rightY, layout.sideWidth, layout.sideHeight, sideFont,
              0.0f, true, shadowStyle, true, ditherCorners);
  renderCover(renderer, books[current], layout.centerX, layout.centerY, layout.centerWidth, layout.centerHeight,
              centerFont, 0.5f, true, shadowStyle, true, ditherCorners);
  if (showProgress) {
    renderProgressTag(renderer, books[current], layout.centerX, layout.centerY, layout.centerWidth,
                      layout.centerHeight);
  }
}

void preloadLargeCenter(GfxRenderer& renderer, const RecentBookVector& books, const int index,
                        const LargeCenterCarouselBounds& layout, const bool hideFirst) {
  const size_t count = visibleBookCount(books, hideFirst);
  if (count < 3) return;
  preloadCover(renderer, books[visibleBookIndex(books, index - 1, hideFirst)], layout.leftX, layout.leftY,
               layout.sideWidth, layout.sideHeight, 1.0f, true);
  preloadCover(renderer, books[visibleBookIndex(books, index + 1, hideFirst)], layout.rightX, layout.rightY,
               layout.sideWidth, layout.sideHeight, 0.0f, true);
  preloadCover(renderer, books[visibleBookIndex(books, index, hideFirst)], layout.centerX, layout.centerY,
               layout.centerWidth, layout.centerHeight, 0.5f, true);
}

void preloadFrame(GfxRenderer& renderer, const RecentBookVector& books, const int current,
                  const CarouselBounds& layout, const bool hideFirst) {
  const size_t count = visibleBookCount(books, hideFirst);
  const size_t currentBook = visibleBookIndex(books, current, hideFirst);
  if (count > 1) {
    preloadCover(renderer, books[visibleBookIndex(books, current - 1, hideFirst)], layout.sideX, layout.sideY,
                 layout.sideWidth, layout.sideHeight, 1.0f, true);
    preloadCover(renderer, books[visibleBookIndex(books, current + 1, hideFirst)],
                 layout.centerX + layout.centerWidth + layout.gap, layout.sideY, layout.sideWidth, layout.sideHeight,
                 0.0f, true);
  }
  preloadCover(renderer, books[currentBook], layout.centerX, layout.centerY, layout.centerWidth, layout.centerHeight,
               0.5f, true);
}

}

void Carousel::render(const int index, const int x, const int y, const int width, const int height,
                      const bool background, const HomeTheme::CarouselStyle style, const bool showLabel,
                      const HomeTheme::CarouselLabelColor labelColor, const HomeTheme::CarouselShadowStyle shadowStyle,
                      const bool showProgress, const bool hideFirst, const bool fullHeight,
                      const bool fourBooks, const bool centerLeftNoMenu, const bool center50Preview,
                      const int verticalInset, const bool threeSlides) const {
  renderBackground(x, y, width, height, background);
  ContentArea content = contentArea(y, height, showLabel);
  if (verticalInset >= 0) {
    content.y += verticalInset;
    content.height = std::max(1, content.height - verticalInset * 2);
  }
  const bool fitAvailableHeight = verticalInset >= 0;
  if (showLabel) renderLabel(x, y, "Continue Reading", labelColor);
  const auto& books = RECENT_BOOKS.getBooks();
  const size_t count = visibleBookCount(books, hideFirst);
  if (count == 0) {

    int coverX = x;
    int coverY = content.y;
    int coverWidth = width;
    int coverHeight = content.height;
    if (center50Preview) {
      const LargeCenterCarouselBounds layout = largeCenterBounds(x, content.y, width, content.height, fullHeight);
      coverX = layout.centerX;
      coverY = layout.centerY;
      coverWidth = layout.centerWidth;
      coverHeight = layout.centerHeight;
    } else {
      const CarouselBounds layout = bounds(x, content.y, width, content.height, fullHeight, true, fitAvailableHeight);
      coverX = layout.centerX;
      coverY = layout.centerY;
      coverWidth = layout.centerWidth;
      coverHeight = layout.centerHeight;
    }
    renderShadow(renderer_, coverX + 6, coverY + 6, coverWidth, coverHeight, shadowStyle);
    renderer_.rectangle.fill(coverX, coverY, coverWidth, coverHeight, false, SETTINGS.bitmapRoundedCorners != 0,
                             SETTINGS.bitmapRoundedCorners == 2);
    renderer_.rectangle.render(coverX, coverY, coverWidth, coverHeight, true,
                               SETTINGS.bitmapRoundedCorners != 0, SETTINGS.bitmapRoundedCorners == 2);
    const int plusSize = std::max(24, std::min(coverWidth, coverHeight) / 5);
    const int plusX = coverX + (coverWidth - plusSize) / 2;
    const int plusY = coverY + (coverHeight - plusSize) / 2;
    const int plusMidX = plusX + plusSize / 2;
    const int plusMidY = plusY + plusSize / 2;
    constexpr int plusThickness = 2;
    renderer_.rectangle.fill(plusMidX - plusSize / 2, plusMidY - plusThickness / 2, plusSize, plusThickness, true);
    renderer_.rectangle.fill(plusMidX - plusThickness / 2, plusMidY - plusSize / 2, plusThickness, plusSize, true);
    return;
  }

  if (HomeTheme::isSlideCarouselStyle(style)) {
    SlideCarousel::render(renderer_, slideCarouselLayout(x, content.y, width, content.height, count, fullHeight, threeSlides, style == HomeTheme::CarouselStyle::SlideFront),
                          shadowStyle, [&](int offset, int cardX, int cardY, int cardW, int cardH) {
      const auto& book = books[visibleBookIndex(books, index + offset, hideFirst)];
      renderCover(renderer_, book, cardX, cardY, cardW, cardH, systemFontIdForPointSize(12),
                  0.5f, true, HomeTheme::CarouselShadowStyle::None, true);
      if (showProgress && offset == 0) renderProgressTag(renderer_, book, cardX, cardY, cardW, cardH);
    });
    return;
  }
  if (center50Preview && count >= 3) {
    renderLargeCenter(renderer_, books, index,
                      largeCenterBounds(x, content.y, width, content.height, fullHeight), hideFirst, showProgress,
                      shadowStyle, background);
    return;
  }

  if (style == HomeTheme::CarouselStyle::Left) {
    renderLeft(index, x, content.y, width, content.height, shadowStyle, showProgress, hideFirst, fullHeight,
               centerLeftNoMenu, background, fitAvailableHeight);
    return;
  }

  if (fourBooks && showLabel && count >= 4) {
    for (const auto& card : fiveBookCarouselLayout(x, content.y, width, content.height, fullHeight,
                                                   fitAvailableHeight)) {
      const RecentBook& book = books[visibleBookIndex(books, index + card.offset, hideFirst)];
      renderCover(renderer_, book, card.coverX(), card.y, card.coverWidth, card.height, systemFontIdForPointSize(12),
                  card.cropAnchor, true, shadowStyle, true, background);
      if (showProgress && (card.offset == 0 || card.offset == 1)) {
        renderProgressTag(renderer_, book, card.coverX(), card.y, card.coverWidth, card.height);
      }
    }
    return;
  }
  if (fourBooks && count >= 4) {
    for (const auto& card : fourBookCarouselLayout(x, content.y, width, content.height, fullHeight,
                                                   SETTINGS.hiddenMenu != 0 ? 5 : 0, fitAvailableHeight)) {
      const RecentBook& book = books[visibleBookIndex(books, index + card.offset, hideFirst)];
      renderCover(renderer_, book, card.coverX(), card.y, card.coverWidth, card.height, systemFontIdForPointSize(14),
                  card.cropAnchor, true, shadowStyle, true, background);
      if (showProgress && (card.offset == 0 || card.offset == 1)) {
        renderProgressTag(renderer_, book, card.coverX(), card.y, card.coverWidth, card.height);
      }
    }
    return;
  }

  const bool sparse = count <= 2;
  const CarouselBounds layout =
      count == 2 ? twoBookBounds(x, content.y, width, content.height, fullHeight, sparse, fitAvailableHeight)
                 : bounds(x, content.y, width, content.height, fullHeight, sparse, fitAvailableHeight);
  const int current = index;
  if (count == 2) {
    renderCover(renderer_, books[visibleBookIndex(books, 0, hideFirst)], layout.centerX, layout.centerY,
                layout.centerWidth, layout.centerHeight, systemFontIdForPointSize(14), 0.5f, true, shadowStyle, true,
                background);
    if (showProgress)
      renderProgressTag(renderer_, books[visibleBookIndex(books, 0, hideFirst)], layout.centerX, layout.centerY,
                        layout.centerWidth, layout.centerHeight);
    renderCover(renderer_, books[visibleBookIndex(books, 1, hideFirst)], layout.sideX, layout.sideY, layout.sideWidth,
                layout.sideHeight, systemFontIdForPointSize(10), 0.0f, true, shadowStyle, true, background);
    if (showProgress)
      renderProgressTag(renderer_, books[visibleBookIndex(books, 1, hideFirst)], layout.sideX, layout.sideY,
                        layout.sideWidth, layout.sideHeight);
    return;
  }
  if (count > 1) {
    renderCover(renderer_, books[visibleBookIndex(books, current - 1, hideFirst)], layout.sideX, layout.sideY,
                layout.sideWidth, layout.sideHeight, systemFontIdForPointSize(10), 1.0f, true, shadowStyle, true,
                background);
    if (showProgress) {
      const RecentBook& book = books[visibleBookIndex(books, current - 1, hideFirst)];
      renderProgressTag(renderer_, book, layout.sideX, layout.sideY, layout.sideWidth, layout.sideHeight);
    }
  }
  if (count > 1) {
    renderCover(renderer_, books[visibleBookIndex(books, current + 1, hideFirst)],
                layout.centerX + layout.centerWidth + layout.gap, layout.sideY, layout.sideWidth, layout.sideHeight,
                systemFontIdForPointSize(10), 0.0f, true, shadowStyle, true, background);
    if (showProgress) {
      const RecentBook& book = books[visibleBookIndex(books, current + 1, hideFirst)];
      renderProgressTag(renderer_, book, layout.centerX + layout.centerWidth + layout.gap, layout.sideY,
                        layout.sideWidth, layout.sideHeight);
    }
  }
  renderCover(renderer_, books[visibleBookIndex(books, current, hideFirst)], layout.centerX, layout.centerY,
              layout.centerWidth, layout.centerHeight, systemFontIdForPointSize(14), 0.5f, true, shadowStyle, true,
              background);
  if (showProgress) {
    renderProgressTag(renderer_, books[visibleBookIndex(books, current, hideFirst)], layout.centerX, layout.centerY,
                      layout.centerWidth, layout.centerHeight);
  }
}

void Carousel::renderLeft(const int index, const int x, const int y, const int width, const int height,
                          const HomeTheme::CarouselShadowStyle shadowStyle, const bool showProgress,
                          const bool hideFirst, const bool fullHeight, const bool centerNoMenu,
                          const bool ditherCorners, const bool fitAvailableHeight) const {
  const auto& books = RECENT_BOOKS.getBooks();
  const size_t count = visibleBookCount(books, hideFirst);
  if (count == 0) {
    renderer_.text.centered(systemFontId(), y + height / 2, "No recent");
    return;
  }

  const int current = ((index % static_cast<int>(count)) + static_cast<int>(count)) % static_cast<int>(count);
  const bool even = evenThumbnails();
  const int visible = std::min(4, static_cast<int>(count));
  const int alignedBottom = leftCardAlignedBottom(books, current, visible, hideFirst, y, width, height, fullHeight,
                                                  centerNoMenu, fitAvailableHeight);
  int cardX = x + kLeftCardMargin;
  for (int offset = 0; offset < visible; ++offset) {
    const size_t bookIndex = visibleBookIndex(books, current + offset, hideFirst);
    const LeftCardBounds card = leftCardBounds(books[bookIndex], cardX, y, width, height, fullHeight,
                                               fitAvailableHeight, alignedBottom);
    if (card.x >= x + width) break;
    const int visibleWidth = std::min(card.width, x + width - card.x);
    if (visibleWidth <= 0) break;
    const bool clipped = visibleWidth < card.width;
    renderCover(renderer_, books[bookIndex], card.x, card.y, visibleWidth, card.height, systemFontIdForPointSize(10),
                clipped ? 0.0f : 0.5f, even || clipped, shadowStyle, false, ditherCorners);
    if (showProgress && !clipped) {
      renderProgressTag(renderer_, books[static_cast<size_t>(bookIndex)], card.x, card.y, visibleWidth, card.height);
    }
    cardX += card.width + kLeftCardGap;
  }
}

void Carousel::preload(const int index, const int x, const int y, const int width, const int height,
                       const HomeTheme::CarouselStyle style, const bool showLabel,
                       const HomeTheme::CarouselLabelColor /*labelColor*/, const bool hideFirst,
                       const bool fullHeight, const bool fourBooks, const bool centerLeftNoMenu,
                       const bool center50Preview, const bool threeSlides) const {
  const auto& books = RECENT_BOOKS.getBooks();
  const size_t count = visibleBookCount(books, hideFirst);
  if (count == 0 || width <= 0 || height <= 0) return;
  const ContentArea content = contentArea(y, height, showLabel);
  const auto forNearbyPositions = [&](const auto& preloadPosition) {



    for (int offset = -1; offset <= 1; ++offset) {
      const int position = (index + static_cast<int>(count) + offset) % static_cast<int>(count);
      preloadPosition(position);
    }
  };

  if (HomeTheme::isSlideCarouselStyle(style)) {
    const auto layout = slideCarouselLayout(x, content.y, width, content.height, count, fullHeight, threeSlides, style == HomeTheme::CarouselStyle::SlideFront);
    forNearbyPositions([&](int position) {
      for (int i = 0; i < layout.count; ++i) {
        const auto& card = layout.cards[i];
        preloadCover(renderer_, books[visibleBookIndex(books, position + card.offset, hideFirst)],
                     card.x, card.y, card.sourceWidth, card.height, 0.5f, true);
      }
    });
    return;
  }
  if (center50Preview && count >= 3) {
    const LargeCenterCarouselBounds layout = largeCenterBounds(x, content.y, width, content.height, fullHeight);
    forNearbyPositions([&](const int current) { preloadLargeCenter(renderer_, books, current, layout, hideFirst); });
    return;
  }

  if (style == HomeTheme::CarouselStyle::Left) {
    const bool even = evenThumbnails();
    forNearbyPositions([&](const int current) {
      int cardX = x + kLeftCardMargin;
      const int visible = std::min(4, static_cast<int>(count));
      const int alignedBottom = leftCardAlignedBottom(books, current, visible, hideFirst,
                                                      content.y, width, content.height, fullHeight, centerLeftNoMenu);
      for (int offset = 0; offset < visible; ++offset) {
        const size_t bookIndex = visibleBookIndex(books, current + offset, hideFirst);
        const LeftCardBounds card = leftCardBounds(books[bookIndex], cardX, content.y, width, content.height,
                                                   fullHeight, alignedBottom);
        if (card.x >= x + width) break;
        const int visibleWidth = std::min(card.width, x + width - card.x);
        if (visibleWidth > 0) {
          const bool clipped = visibleWidth < card.width;
          preloadCover(renderer_, books[bookIndex], card.x, card.y, visibleWidth, card.height, clipped ? 0.0f : 0.5f,
                       even || clipped);
        }
        cardX += card.width + kLeftCardGap;
      }
    });
    return;
  }

  if (fourBooks && showLabel && count >= 4) {
    forNearbyPositions([&](const int current) {
      for (const auto& card : fiveBookCarouselLayout(x, content.y, width, content.height, fullHeight)) {
        const auto& book = books[visibleBookIndex(books, current + card.offset, hideFirst)];
        preloadCover(renderer_, book, card.coverX(), card.y, card.coverWidth, card.height, card.cropAnchor, true);
      }
    });
    return;
  }
  if (fourBooks && count >= 4) {
    forNearbyPositions([&](const int current) {
      for (const auto& card : fourBookCarouselLayout(x, content.y, width, content.height, fullHeight,
                                                     SETTINGS.hiddenMenu != 0 ? 5 : 0)) {
        const auto& book = books[visibleBookIndex(books, current + card.offset, hideFirst)];
        preloadCover(renderer_, book, card.coverX(), card.y, card.coverWidth, card.height, card.cropAnchor, true);
      }
    });
    return;
  }

  const bool sparse = count <= 2;
  const CarouselBounds layout =
      count == 2 ? twoBookBounds(x, content.y, width, content.height, fullHeight, sparse)
                 : bounds(x, content.y, width, content.height, fullHeight, sparse);
  (void)index;
  if (count == 2) {
    preloadCover(renderer_, books[visibleBookIndex(books, 0, hideFirst)], layout.centerX, layout.centerY,
                 layout.centerWidth, layout.centerHeight, 0.5f, true);
    preloadCover(renderer_, books[visibleBookIndex(books, 1, hideFirst)], layout.sideX, layout.sideY, layout.sideWidth,
                 layout.sideHeight, 0.0f, true);
    return;
  }
  forNearbyPositions([&](const int current) { preloadFrame(renderer_, books, current, layout, hideFirst); });
}

void Carousel::preview(const int x, const int y, const int width, const int height, const bool background,
                       const HomeTheme::CarouselStyle style, const bool showLabel,
                       const HomeTheme::CarouselLabelColor labelColor, const HomeTheme::CarouselShadowStyle shadowStyle,
                       const bool showProgress, const bool fullHeight, const bool fourBooks,
                       const bool center50Preview, const int verticalInset, const bool threeSlides) const {
  renderBackground(x, y, width, height, background);
  ContentArea content = contentArea(y, height, showLabel);
  if (verticalInset >= 0) {
    content.y += verticalInset;
    content.height = std::max(1, content.height - verticalInset * 2);
  }
  const bool fitAvailableHeight = verticalInset >= 0;
  if (showLabel) renderLabel(x, y, "Continue Reading", labelColor);

  if (HomeTheme::isSlideCarouselStyle(style)) {
    SlideCarousel::render(renderer_, slideCarouselLayout(x, content.y, width, content.height, 5, fullHeight, threeSlides, style == HomeTheme::CarouselStyle::SlideFront),
                          shadowStyle, [&](int, int cardX, int cardY, int cardW, int cardH) {
      renderer_.rectangle.fill(cardX, cardY, cardW, cardH, false, SETTINGS.bitmapRoundedCorners != 0,
                                SETTINGS.bitmapRoundedCorners == 2);
      renderer_.rectangle.render(cardX, cardY, cardW, cardH, true, SETTINGS.bitmapRoundedCorners != 0,
                                  SETTINGS.bitmapRoundedCorners == 2);
    });
    return;
  }
  if (center50Preview) {
    const LargeCenterCarouselBounds layout = largeCenterBounds(x, content.y, width, content.height, fullHeight);
    const auto renderPreviewCard = [this, shadowStyle, background](const int cardX, const int cardY,
                                                                    const int cardWidth, const int cardHeight) {
      renderShadow(renderer_, cardX + 6, cardY + 6, cardWidth, cardHeight, shadowStyle);
      renderer_.rectangle.fill(cardX, cardY, cardWidth, cardHeight, false, SETTINGS.bitmapRoundedCorners != 0,
                               SETTINGS.bitmapRoundedCorners == 2);
      renderer_.rectangle.render(cardX, cardY, cardWidth, cardHeight, true,
                                 SETTINGS.bitmapRoundedCorners != 0, SETTINGS.bitmapRoundedCorners == 2);
      if (background && SETTINGS.bitmapRoundedCorners != 0) {
        BaseCarousel::restoreDitheredCorners(renderer_, cardX, cardY, cardWidth, cardHeight);
        BaseCarousel::restoreDitheredShadowCorners(renderer_, cardX, cardY, cardWidth, cardHeight,
                                                   shadowStyle != HomeTheme::CarouselShadowStyle::None);
      }
    };
    renderPreviewCard(layout.leftX, layout.leftY, layout.sideWidth, layout.sideHeight);
    renderPreviewCard(layout.rightX, layout.rightY, layout.sideWidth, layout.sideHeight);
    renderPreviewCard(layout.centerX, layout.centerY, layout.centerWidth, layout.centerHeight);
    return;
  }
  if (style == HomeTheme::CarouselStyle::Left) {
    previewLeft(x, content.y, width, content.height, shadowStyle, showProgress, fullHeight, background,
                fitAvailableHeight);
    return;
  }
  const CarouselBounds layout = bounds(x, content.y, width, content.height, fullHeight, false, fitAvailableHeight);

  auto renderCoverPlaceholder = [this, shadowStyle, showProgress, background](const int coverX, const int coverY,
                                                                               const int coverWidth,
                                                                               const int coverHeight,
                                                                               const bool allowProgress = true) {
    renderShadow(renderer_, coverX + 6, coverY + 6, coverWidth, coverHeight, shadowStyle);
    renderer_.rectangle.fill(coverX, coverY, coverWidth, coverHeight, false, SETTINGS.bitmapRoundedCorners != 0,
                             SETTINGS.bitmapRoundedCorners == 2);
    renderer_.rectangle.render(coverX, coverY, coverWidth, coverHeight, true, SETTINGS.bitmapRoundedCorners != 0,
                               SETTINGS.bitmapRoundedCorners == 2);
    if (background && SETTINGS.bitmapRoundedCorners != 0) {
      BaseCarousel::restoreDitheredCorners(renderer_, coverX, coverY, coverWidth, coverHeight);
      BaseCarousel::restoreDitheredShadowCorners(renderer_, coverX, coverY, coverWidth, coverHeight,
                                                 shadowStyle != HomeTheme::CarouselShadowStyle::None);
    }
    if (showProgress && allowProgress) {
      const RecentBook placeholder("", "", "Book title", "Author", 0.65f);
      renderProgressTag(renderer_, placeholder, coverX, coverY, coverWidth, coverHeight);
    }
  };

  if (fourBooks && showLabel) {
    for (const auto& card : fiveBookCarouselLayout(x, content.y, width, content.height, fullHeight,
                                                   fitAvailableHeight))
      renderCoverPlaceholder(card.coverX(), card.y, card.coverWidth, card.height, card.offset == 0 || card.offset == 1);
    return;
  }
  if (fourBooks) {
    for (const auto& card : fourBookCarouselLayout(x, content.y, width, content.height, fullHeight,
                                                   SETTINGS.hiddenMenu != 0 ? 5 : 0, fitAvailableHeight))
      renderCoverPlaceholder(card.coverX(), card.y, card.coverWidth, card.height, card.offset == 0 || card.offset == 1);
    return;
  }
  renderCoverPlaceholder(layout.sideX, layout.sideY, layout.sideWidth, layout.sideHeight);
  renderCoverPlaceholder(layout.centerX, layout.centerY, layout.centerWidth, layout.centerHeight);
  renderCoverPlaceholder(layout.centerX + layout.centerWidth + layout.gap, layout.sideY, layout.sideWidth,
                         layout.sideHeight);
}

void Carousel::previewLeft(const int x, const int y, const int width, const int height,
                           const HomeTheme::CarouselShadowStyle shadowStyle, const bool showProgress,
                           const bool fullHeight, const bool ditherCorners,
                           const bool fitAvailableHeight) const {
  constexpr int horizontalPadding = kLeftCardMargin;
  const int topPadding = fitAvailableHeight ? 0 : (fullHeight ? 5 : UiLayout::WIDGET_VERTICAL_INSET);
  const int bottomPadding = fitAvailableHeight ? 0 : (fullHeight ? 5 : UiLayout::WIDGET_VERTICAL_INSET);
  constexpr int gap = kLeftCardGap;
  const int cardHeight = std::max(24, height - topPadding - bottomPadding);
  const int naturalWidth = std::max(24, cardHeight * 2 / 3);
  const int maxCardWidth = std::max(24, (width - horizontalPadding - gap * 2) * 9 / 20);
  const int cardWidth = std::min(naturalWidth, maxCardWidth);
  for (int offset = 0; offset < 3; ++offset) {
    const int cardX = x + horizontalPadding + offset * (cardWidth + gap);
    if (cardX >= x + width) break;
    const int visibleWidth = std::min(cardWidth, x + width - cardX);
    const int cardY = y + height - bottomPadding - cardHeight;
    renderShadow(renderer_, cardX + 6, cardY + 6, visibleWidth, cardHeight, shadowStyle);
    renderer_.rectangle.fill(cardX, cardY, visibleWidth, cardHeight, false, SETTINGS.bitmapRoundedCorners != 0,
                             SETTINGS.bitmapRoundedCorners == 2);
    renderer_.rectangle.render(cardX, cardY, visibleWidth, cardHeight, true, SETTINGS.bitmapRoundedCorners != 0,
                               SETTINGS.bitmapRoundedCorners == 2);
    if (ditherCorners && SETTINGS.bitmapRoundedCorners != 0) {
      BaseCarousel::restoreDitheredCorners(renderer_, cardX, cardY, visibleWidth, cardHeight);
      BaseCarousel::restoreDitheredShadowCorners(renderer_, cardX, cardY, visibleWidth, cardHeight,
                                                 shadowStyle != HomeTheme::CarouselShadowStyle::None);
    }
    if (showProgress && visibleWidth == cardWidth) {
      const RecentBook placeholder("", "", "Book title", "Author", 0.65f);
      renderProgressTag(renderer_, placeholder, cardX, cardY, visibleWidth, cardHeight);
    }
  }
}

int Carousel::hitTest(const int index, const int count, const int x, const int y, const int areaX, const int areaY,
                      const int areaW, const int areaH, const HomeTheme::CarouselStyle style, const bool showLabel,
                      const HomeTheme::CarouselLabelColor /*labelColor*/, const bool hideFirst,
                      const bool fullHeight, const bool fourBooks, const bool centerLeftNoMenu,
                      const bool center50Preview, const bool threeSlides) const {
  if (x < areaX || x >= areaX + areaW || y < areaY || y >= areaY + areaH) return -1;

  if (count <= 0) return 0;
  const ContentArea content = contentArea(areaY, areaH, showLabel);
  const auto& books = RECENT_BOOKS.getBooks();
  const int visibleCount = std::min(count, static_cast<int>(visibleBookCount(books, hideFirst)));
  if (visibleCount <= 0) return -1;

  if (HomeTheme::isSlideCarouselStyle(style)) {
    const int offset = SlideCarousel::hitTest(
        slideCarouselLayout(areaX, content.y, areaW, content.height, visibleCount, fullHeight, threeSlides, style == HomeTheme::CarouselStyle::SlideFront),
        x, y, SETTINGS.bitmapRoundedCorners);
    return offset == 100 ? -1 : static_cast<int>(visibleBookIndex(books, index + offset, hideFirst));
  }
  if (center50Preview && visibleCount >= 3) {
    const LargeCenterCarouselBounds layout = largeCenterBounds(areaX, content.y, areaW, content.height, fullHeight);
    const int current = static_cast<int>(visibleBookIndex(books, index, hideFirst));
    if (x >= layout.centerX && x < layout.centerX + layout.centerWidth && y >= layout.centerY &&
        y < layout.centerY + layout.centerHeight)
      return current;
    if (x >= layout.leftX && x < layout.leftX + layout.leftVisibleWidth && y >= layout.leftY &&
        y < layout.leftY + layout.sideHeight)
      return static_cast<int>(visibleBookIndex(books, index - 1, hideFirst));
    if (x >= layout.rightVisibleX && x < layout.rightVisibleX + layout.rightVisibleWidth && y >= layout.rightY &&
        y < layout.rightY + layout.sideHeight)
      return static_cast<int>(visibleBookIndex(books, index + 1, hideFirst));
    return -1;
  }

  if (style == HomeTheme::CarouselStyle::Left) {
    return hitTestLeft(index, count, x, y, areaX, content.y, areaW, content.height, hideFirst, fullHeight,
                       centerLeftNoMenu);
  }
  if (fourBooks && showLabel && visibleCount >= 4) {
    for (const auto& card : fiveBookCarouselLayout(areaX, content.y, areaW, content.height, fullHeight)) {
      if (card.contains(x, y)) return static_cast<int>(visibleBookIndex(books, index + card.offset, hideFirst));
    }
    return static_cast<int>(visibleBookIndex(books, index, hideFirst));
  }
  if (fourBooks && visibleCount >= 4) {
    for (const auto& card : fourBookCarouselLayout(areaX, content.y, areaW, content.height, fullHeight,
                                                SETTINGS.hiddenMenu != 0 ? 5 : 0)) {
      if (card.contains(x, y)) return static_cast<int>(visibleBookIndex(books, index + card.offset, hideFirst));
    }
    return static_cast<int>(visibleBookIndex(books, index, hideFirst));
  }
  const bool sparse = visibleCount <= 2;
  const CarouselBounds layout = visibleCount == 2
                                    ? twoBookBounds(areaX, content.y, areaW, content.height, fullHeight, sparse)
                                    : bounds(areaX, content.y, areaW, content.height, fullHeight, sparse);
  if (visibleCount == 2) {
    if (x >= layout.centerX && x < layout.centerX + layout.centerWidth && y >= layout.centerY &&
        y < layout.centerY + layout.centerHeight) {
      return static_cast<int>(visibleBookIndex(books, 0, hideFirst));
    }
    if (x >= layout.sideX && x < layout.sideX + layout.sideWidth && y >= layout.sideY &&
        y < layout.sideY + layout.sideHeight) {
      return static_cast<int>(visibleBookIndex(books, 1, hideFirst));
    }
    return static_cast<int>(visibleBookIndex(books, 0, hideFirst));
  }
  if (x >= layout.centerX && x < layout.centerX + layout.centerWidth && y >= layout.centerY &&
      y < layout.centerY + layout.centerHeight) {
    return static_cast<int>(visibleBookIndex(books, index, hideFirst));
  }

  if (visibleCount > 1 && x >= layout.sideX && x < layout.sideX + layout.sideWidth && y >= layout.sideY &&
      y < layout.sideY + layout.sideHeight) {
    return static_cast<int>(visibleBookIndex(books, index - 1, hideFirst));
  }
  const int rightX = layout.centerX + layout.centerWidth + layout.gap;
  if (visibleCount > 1 && x >= rightX && x < rightX + layout.sideWidth && y >= layout.sideY &&
      y < layout.sideY + layout.sideHeight) {
    return static_cast<int>(visibleBookIndex(books, index + 1, hideFirst));
  }

  return static_cast<int>(visibleBookIndex(books, index, hideFirst));
}

int Carousel::hitTestLeft(const int index, const int count, const int x, const int y, const int areaX, const int areaY,
                          const int areaW, const int areaH, const bool hideFirst, const bool fullHeight,
                          const bool centerNoMenu) const {
  const auto& books = RECENT_BOOKS.getBooks();
  const int visibleCount = std::min(count, static_cast<int>(visibleBookCount(books, hideFirst)));
  if (visibleCount <= 0) return -1;
  const int current = ((index % visibleCount) + visibleCount) % visibleCount;
  const int visible = std::min(4, visibleCount);
  const int alignedBottom = leftCardAlignedBottom(books, current, visible, hideFirst, areaY, areaW, areaH, fullHeight,
                                                  centerNoMenu);
  int cardX = areaX + kLeftCardMargin;
  for (int offset = 0; offset < visible; ++offset) {
    const size_t bookIndex = visibleBookIndex(books, current + offset, hideFirst);
    const LeftCardBounds card = leftCardBounds(books[bookIndex], cardX, areaY, areaW, areaH, fullHeight,
                                               alignedBottom);
    if (x >= card.x && x < card.x + card.width && y >= card.y && y < card.y + card.height) {
      return static_cast<int>(bookIndex);
    }
    cardX += card.width + kLeftCardGap;
  }

  return static_cast<int>(visibleBookIndex(books, current, hideFirst));
}
