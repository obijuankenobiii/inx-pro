#include "Recent.h"

#include <BitmapRender.h>
#include <GfxRenderer.h>
#include <ImageRender.h>

#include <algorithm>
#include <cstdio>
#include <string>
#include <vector>

#include "images/Star.h"
#include "MetadataRating.h"
#include "state/RecentBooks.h"
#include "state/SystemSetting.h"
#include "system/Fonts.h"
#include "system/UiLayout.h"

namespace {

std::string thumbnailPath(const RecentBook& book) {
  return book.thumbnailPath;
}

std::string bookTitle(const RecentBook& book) {
  if (!book.title.empty()) return book.title;
  const size_t slash = book.path.find_last_of('/');
  const size_t start = slash == std::string::npos ? 0 : slash + 1;
  const size_t dot = book.path.find_last_of('.');
  const size_t end = dot == std::string::npos || dot < start ? book.path.size() : dot;
  return book.path.substr(start, end - start);
}

void titleLines(const GfxRenderer& renderer, const std::string& value, const int font, const int width,
                std::string& first, std::string& second) {
  first.clear();
  second.clear();
  if (value.empty()) return;
  if (renderer.text.getWidth(font, value.c_str(), EpdFontFamily::BOLD) <= width) {
    first = value;
    return;
  }

  size_t split = value.find(' ');
  size_t best = std::string::npos;
  while (split != std::string::npos) {
    if (renderer.text.getWidth(font, value.substr(0, split).c_str(), EpdFontFamily::BOLD) > width) break;
    best = split;
    split = value.find(' ', split + 1);
  }

  if (best == std::string::npos) {
    first = renderer.text.truncate(font, value.c_str(), width, EpdFontFamily::BOLD);
    return;
  }
  first = value.substr(0, best);
  while (best < value.size() && value[best] == ' ') ++best;
  second = renderer.text.truncate(font, value.substr(best).c_str(), width, EpdFontFamily::BOLD);
}

void thumbnailDimensions(const int width, const int height, int& thumbnailWidth, int& thumbnailHeight,
                         const bool fullHeight, const bool fitAvailableHeight) {
  if (fitAvailableHeight) {
    // Three-row stack layouts use the row's height with a deliberate inset
    // above and below the thumbnail. Full-height mode tightens that inset.
    const int verticalPadding = fullHeight ? 10 : 20;
    const int availableHeight = std::max(40, height - verticalPadding * 2);
    const int availableWidth = std::max(40, width - (UiLayout::PAGE_INSET * 2) - 18 - 160);
    thumbnailHeight = availableHeight;
    thumbnailWidth = std::min(availableWidth, std::max(40, thumbnailHeight * 2 / 3));
    return;
  }
  const bool wideLayout = width >= 360;
  const int maxHeight = wideLayout ? 300 : 230;
  const int maxWidth = wideLayout ? 200 : 154;
  thumbnailHeight = std::min(maxHeight, std::max(40, height - (fullHeight ? 10 : 32)));
  thumbnailWidth = std::min(maxWidth, std::max(40, thumbnailHeight * 2 / 3));
}

void renderThumbnail(GfxRenderer& renderer, const RecentBook& book, const int x, const int y, const int width,
                     const int height, const HomeTheme::CarouselShadowStyle shadowStyle,
                     const bool ditherCorners) {
  BaseCarousel::renderShadow(renderer, x + 6, y + 6, width, height, shadowStyle);
  const bool rounded = SETTINGS.bitmapRoundedCorners != 0;
  const bool subtleRounded = SETTINGS.bitmapRoundedCorners == 2;
  renderer.rectangle.fill(x, y, width, height, false, rounded, subtleRounded);
  std::vector<std::string> paths;
  if (!thumbnailPath(book).empty()) paths.push_back(thumbnailPath(book));
  if (!book.cachePath.empty()) {
    for (const char* name : {"thumb.jpg", "thumb.png", "thumb.bmp", "cover.jpg", "cover.png", "cover.bmp"}) {
      const std::string candidate = book.cachePath + "/" + name;
      if (std::find(paths.begin(), paths.end(), candidate) == paths.end()) paths.push_back(candidate);
    }
  }

  ImageRender::Options options;
  options.cropToFill = true;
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
  for (const std::string& path : paths) {
    if (ImageRender::create(renderer, path).render(x, y, width, height, options)) {
      renderer.rectangle.render(x, y, width, height, true, rounded, subtleRounded);
      if (rounded && (ditherCorners || shadowStyle == HomeTheme::CarouselShadowStyle::Gray)) {
        if (ditherCorners) {
          renderer.bitmap.maskRoundedOutside(x, y, width, height,
              subtleRounded ? BitmapRender::RoundedOutside::SubtleSparseInkAlignedOutside
                            : BitmapRender::RoundedOutside::SparseInkAlignedOutside);
          BaseCarousel::restoreDitheredCorners(renderer, x, y, width, height);
        }
        BaseCarousel::restoreDitheredShadowCorners(renderer, x, y, width, height,
                                                   shadowStyle != HomeTheme::CarouselShadowStyle::None);
      }
      return;
    }
  }
  renderer.rectangle.render(x, y, width, height, true, SETTINGS.bitmapRoundedCorners != 0,
                           SETTINGS.bitmapRoundedCorners == 2);
  if (rounded && (ditherCorners || shadowStyle == HomeTheme::CarouselShadowStyle::Gray)) {
    if (ditherCorners) BaseCarousel::restoreDitheredCorners(renderer, x, y, width, height);
    BaseCarousel::restoreDitheredShadowCorners(renderer, x, y, width, height,
                                               shadowStyle != HomeTheme::CarouselShadowStyle::None);
  }
}

}

int Recent::ratingStars(const RecentBook& book) const {
  if (ratingCachePath_ == book.path) return cachedRatingStars_;
  ratingCachePath_ = book.path;
  cachedRatingStars_ = metadataRatingStars(book.rating);
  return cachedRatingStars_;
}

void Recent::render(const int x, const int y, const int width, const int height, const bool background,
                    const HomeTheme::CarouselStyle style, const bool showLabel,
                    const HomeTheme::CarouselLabelColor labelColor,
                    const HomeTheme::CarouselShadowStyle shadowStyle, const bool showTitle, const bool showAuthor,
                    const bool showProgress, const bool showRating, const bool fullHeight,
                    const bool fitAvailableHeight) const {
  if (width <= 0 || height <= 0) return;
  renderBackground(x, y, width, height, background);
  const ContentArea content = contentArea(y, height, showLabel);
  if (showLabel) renderLabel(x, y, "Recent", labelColor);
  const auto& books = RECENT_BOOKS.getBooks();
  if (books.empty()) return;

  const RecentBook& book = books.front();
  constexpr int horizontalPadding = UiLayout::PAGE_INSET;
  constexpr int verticalPadding = UiLayout::WIDGET_VERTICAL_INSET;
  int thumbnailWidth = 0;
  int thumbnailHeight = 0;
  thumbnailDimensions(width, content.height, thumbnailWidth, thumbnailHeight, fullHeight, fitAvailableHeight);
  const bool rightAligned = style == HomeTheme::CarouselStyle::Right;
  const int thumbnailX = rightAligned ? x + width - horizontalPadding - thumbnailWidth : x + horizontalPadding;
  const int thumbnailY = content.y + (content.height - thumbnailHeight) / 2;
  renderThumbnail(renderer_, book, thumbnailX, thumbnailY, thumbnailWidth, thumbnailHeight, shadowStyle, background);

  const int contentX = rightAligned ? x + horizontalPadding : thumbnailX + thumbnailWidth + 18;
  const int contentWidth = std::max(1, rightAligned ? thumbnailX - contentX - 18 : x + width - contentX - horizontalPadding);
  const int font = systemFontId();
  std::string title;
  std::string titleSecond;
  titleLines(renderer_, bookTitle(book), font, contentWidth, title, titleSecond);
  const int lineHeight = renderer_.text.getLineHeight(font);
  const int titleLines = titleSecond.empty() ? 1 : 2;
  const bool hasAuthor = showAuthor && !book.author.empty();
  const int stars = showRating ? ratingStars(book) : 0;
  const bool hasRating = stars > 0;
  const int metadataRows = (hasAuthor ? 1 : 0) + (hasRating ? 1 : 0);
  constexpr int ratingIconSize = 24;
  const int metadataBlockHeight = (hasAuthor ? lineHeight : 0) + (hasRating ? ratingIconSize : 0) +
                                  (hasAuthor && hasRating ? 4 : 0) +
                                  (metadataRows > 0 && showTitle ? 4 : 0);
  const int titleBlockHeight = (showTitle ? titleLines * lineHeight : 0) + metadataBlockHeight;
  const int titleY = content.y + std::max(8, (content.height - titleBlockHeight) / 2 - 20);
  int textY = titleY;
  if (showTitle) {
    renderer_.text.render(font, contentX, textY, title.c_str(), true, EpdFontFamily::BOLD);
    if (!titleSecond.empty()) {
      renderer_.text.render(font, contentX, textY + lineHeight, titleSecond.c_str(), true, EpdFontFamily::BOLD);
    }
    textY += titleLines * lineHeight;
  }
  if (metadataRows > 0) {
    int metadataY = textY + (metadataRows > 0 && showTitle ? 4 : 0);
    if (hasAuthor) {
      const std::string author = renderer_.text.truncate(font, book.author.c_str(), contentWidth);
      renderer_.text.render(font, contentX, metadataY, author.c_str(), true, EpdFontFamily::REGULAR);
      metadataY += lineHeight + (hasRating ? 4 : 0);
    }
    constexpr int starGap = 4;
    const int starsY = metadataY;
    for (int star = 0; star < stars; ++star) {
      renderer_.bitmap.icon(Star, contentX + star * (ratingIconSize + starGap), starsY, ratingIconSize,
                            ratingIconSize);
    }
  }

  if (!showProgress) return;
  const int percentage = book.progress < 0.0f ? 0 : std::max(0, std::min(100, static_cast<int>(book.progress * 100.0f + 0.5f)));
  const std::string percentageText = std::to_string(percentage) + "%";
  const int percentageFont = systemFontIdForPointSize(8);
  const int percentageWidth = renderer_.text.getWidth(percentageFont, percentageText.c_str());
  const int barY = std::min(content.y + content.height - verticalPadding - 11,
                            content.y + content.height / 2 + lineHeight + 20);
  const int barWidth = std::max(1, contentWidth - percentageWidth - 8);
  constexpr int barHeight = 5;
  constexpr int barInnerHeight = barHeight - 2;
  renderer_.rectangle.render(contentX, barY, barWidth, barHeight, true);
  renderer_.rectangle.fill(contentX + 1, barY + 1, std::max(1, barWidth - 2), barInnerHeight, false);
  if (percentage > 0) {
    renderer_.rectangle.fill(contentX + 1, barY + 1, std::max(1, (barWidth - 2) * percentage / 100),
                             barInnerHeight, true);
  }
  const int percentageY = barY + (barHeight - renderer_.text.getLineHeight(percentageFont)) / 2;
  renderer_.text.render(percentageFont, contentX + barWidth + 8, percentageY, percentageText.c_str(), true);
}

void Recent::preview(const int x, const int y, const int width, const int height, const bool background,
                     const HomeTheme::CarouselStyle style, const bool showLabel,
                     const HomeTheme::CarouselLabelColor labelColor,
                     const HomeTheme::CarouselShadowStyle shadowStyle, const bool showTitle, const bool showAuthor,
                     const bool showProgress, const bool showRating, const bool fullHeight,
                     const bool fitAvailableHeight) const {
  if (width <= 0 || height <= 0) return;
  renderBackground(x, y, width, height, background);
  const ContentArea content = contentArea(y, height, showLabel);
  if (showLabel) renderLabel(x, y, "Recent", labelColor);
  constexpr int horizontalPadding = UiLayout::PAGE_INSET;
  constexpr int verticalPadding = UiLayout::WIDGET_VERTICAL_INSET;
  int thumbnailWidth = 0;
  int thumbnailHeight = 0;
  thumbnailDimensions(width, content.height, thumbnailWidth, thumbnailHeight, fullHeight, fitAvailableHeight);
  const bool rightAligned = style == HomeTheme::CarouselStyle::Right;
  const int thumbnailX = rightAligned ? x + width - horizontalPadding - thumbnailWidth : x + horizontalPadding;
  const int thumbnailY = content.y + (content.height - thumbnailHeight) / 2;

  BaseCarousel::renderShadow(renderer_, thumbnailX + 6, thumbnailY + 6, thumbnailWidth, thumbnailHeight, shadowStyle);
  renderer_.rectangle.fill(thumbnailX, thumbnailY, thumbnailWidth, thumbnailHeight, false);
  renderer_.rectangle.render(thumbnailX, thumbnailY, thumbnailWidth, thumbnailHeight, true,
                             SETTINGS.bitmapRoundedCorners != 0, SETTINGS.bitmapRoundedCorners == 2);
  if (background && SETTINGS.bitmapRoundedCorners != 0) {
    BaseCarousel::restoreDitheredCorners(renderer_, thumbnailX, thumbnailY, thumbnailWidth, thumbnailHeight);
    BaseCarousel::restoreDitheredShadowCorners(renderer_, thumbnailX, thumbnailY, thumbnailWidth, thumbnailHeight,
                                               shadowStyle != HomeTheme::CarouselShadowStyle::None);
  }
  const int contentX = rightAligned ? x + horizontalPadding : thumbnailX + thumbnailWidth + 18;
  const int contentWidth = std::max(1, rightAligned ? thumbnailX - contentX - 18 : x + width - contentX - horizontalPadding);
  const int font = systemFontId();
  const int lineHeight = renderer_.text.getLineHeight(font);
  constexpr int previewIconSize = 24;
  constexpr int previewStars = 5;
  const int previewMetadataHeight = (showAuthor ? lineHeight + 4 : 0) +
                                    (showRating ? previewIconSize + (showAuthor ? 4 : 0) : 0);
  const int previewTextHeight = (showTitle ? lineHeight + 4 : 0) + previewMetadataHeight;
  const int titleY = content.y + std::max(8, (content.height - previewTextHeight) / 2 - 20);
  if (showTitle) renderer_.text.render(font, contentX, titleY, "Book title", true, EpdFontFamily::BOLD);
  const int authorY = titleY + (showTitle ? lineHeight + 4 : 0);
  if (showAuthor) renderer_.text.render(font, contentX, authorY, "Author", true, EpdFontFamily::REGULAR);
  if (showRating) {
    constexpr int previewStarGap = 4;
    const int starsY = authorY + (showAuthor ? lineHeight + 4 : 0);
    for (int star = 0; star < previewStars; ++star) {
      renderer_.bitmap.icon(Star, contentX + star * (previewIconSize + previewStarGap), starsY, previewIconSize,
                            previewIconSize);
    }
  }

  if (!showProgress) return;
  constexpr int percentage = 65;
  const int percentageWidth = renderer_.text.getWidth(systemFontIdForPointSize(8), "65%");
  const int barY = std::min(content.y + content.height - verticalPadding - 11,
                            content.y + content.height / 2 + lineHeight + 20);
  const int barWidth = std::max(1, contentWidth - percentageWidth - 8);
  constexpr int barHeight = 5;
  constexpr int barInnerHeight = barHeight - 2;
  renderer_.rectangle.render(contentX, barY, barWidth, barHeight, true);
  renderer_.rectangle.fill(contentX + 1, barY + 1, std::max(1, barWidth - 2), barInnerHeight, false);
  renderer_.rectangle.fill(contentX + 1, barY + 1, std::max(1, (barWidth - 2) * percentage / 100),
                           barInnerHeight, true);
  const int percentageFont = systemFontIdForPointSize(8);
  const int percentageY = barY + (barHeight - renderer_.text.getLineHeight(percentageFont)) / 2;
  renderer_.text.render(percentageFont, contentX + barWidth + 8, percentageY, "65%", true);
}

int Recent::hitTest(const int x, const int y, const int areaX, const int areaY, const int areaW, const int areaH) const {
  if (RECENT_BOOKS.getCount() == 0) return -1;
  return x >= areaX && x < areaX + areaW && y >= areaY && y < areaY + areaH ? 0 : -1;
}
