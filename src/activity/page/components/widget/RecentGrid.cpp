#include "RecentGrid.h"

#include <BitmapRender.h>
#include <GfxRenderer.h>
#include <ImageRender.h>

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <string>

#include "state/RecentBooks.h"
#include "state/SystemSetting.h"
#include "system/Fonts.h"
#include "system/UiLayout.h"
#include "BaseCarousel.h"

namespace {

constexpr int kColumns = 3;
#if defined(FREEINK_DEVICE_METALIO_EINK4_PLUS) && FREEINK_DEVICE_METALIO_EINK4_PLUS
constexpr int kRows = 3;
constexpr int kGapY = 16;
constexpr int kMarginX = UiLayout::PAGE_INSET;
constexpr int kGridThumbnailMaxWidth = 200;
constexpr int kGridThumbnailMaxHeight = 300;
#else
constexpr int kRows = 2;
constexpr int kGapY = 25;
constexpr int kMarginX = UiLayout::PAGE_INSET;
#endif
constexpr int kPageSize = RecentGrid::kPageSize;
constexpr int kMarginY = UiLayout::WIDGET_VERTICAL_INSET;
int gridFont() { return systemFontIdForPointSize(12); }
#if defined(FREEINK_DEVICE_METALIO_EINK4_PLUS) && FREEINK_DEVICE_METALIO_EINK4_PLUS
constexpr int kFeaturedRowHeight = 260;
#else
constexpr int kGridThumbnailWidth = 118;
constexpr int kGridThumbnailHeight = 180;
constexpr int kFeaturedRowHeight = 200;
#endif
constexpr int kFeaturedSideMargin = UiLayout::PAGE_INSET;
constexpr int kFeaturedTextGap = 14;
int featuredTitleFont() { return systemFontIdForPointSize(14); }
int featuredDescriptionFont() { return systemFontIdForPointSize(10); }
int featuredProgressFont() { return systemFontIdForPointSize(18); }
constexpr int kFeaturedProgressBarHeight = 6;
constexpr int kFeaturedProgressBarGap = 8;
constexpr int kTitleToPercentageGap = 5;

struct Geometry {
  int startY;
  int contentWidth;
  int cellHeight;
  int lineHeight;
  int startIndex;
};

struct CoverSize {
  int width;
  int height;
};

std::string thumbnailPath(const RecentBook& book) {
  return book.thumbnailPath;
}

std::string titleFor(const RecentBook& book) {
  if (!book.title.empty()) return book.title;
  const size_t slash = book.path.find_last_of('/');
  const size_t start = slash == std::string::npos ? 0 : slash + 1;
  const size_t dot = book.path.find_last_of('.');
  const size_t end = dot == std::string::npos || dot < start ? book.path.size() : dot;
  return book.path.substr(start, end - start);
}

std::string plainDescription(const std::string& raw) {
  std::string output;
  output.reserve(raw.size());
  bool inTag = false;
  bool previousSpace = false;
  for (const char character : raw) {
    if (character == '<') {
      inTag = true;
      continue;
    }
    if (character == '>') {
      inTag = false;
      continue;
    }
    if (inTag) continue;
    const bool space = std::isspace(static_cast<unsigned char>(character)) != 0;
    if (space) {
      if (!previousSpace) output.push_back(' ');
    } else {
      output.push_back(character);
    }
    previousSpace = space;
  }
  while (!output.empty() && output.back() == ' ') output.pop_back();
  return output;
}

Geometry geometry(const int x, const int y, const int width, const int height, const int pageIndex,
                  const int lineHeight) {
  const int contentWidth = std::max(1, width - kMarginX * 2);
  const int contentHeight = std::max(1, height - kMarginY * 2);
  const int cellHeight = std::max(1, (contentHeight - kGapY) / kRows);
  return {y + kMarginY, contentWidth, cellHeight, lineHeight,
          std::max(0, pageIndex) * kPageSize};
}

CoverSize gridCoverSize(const Geometry& g) {
#if defined(FREEINK_DEVICE_METALIO_EINK4_PLUS) && FREEINK_DEVICE_METALIO_EINK4_PLUS
  constexpr int labelBlockHeight = 0;
  const int availableHeight = std::max(1, g.cellHeight - labelBlockHeight);
  const int availableWidth = std::max(1, (g.contentWidth - kColumns * kGapY) / kColumns);
  int coverH = std::min(kGridThumbnailMaxHeight, availableHeight);
  int coverW = std::min({kGridThumbnailMaxWidth, availableWidth, coverH * 2 / 3});
  coverW = std::max(1, coverW);
  coverH = std::min(coverH, coverW * 3 / 2);
  return {coverW, coverH};
#else
  return {kGridThumbnailWidth, kGridThumbnailHeight};
#endif
}

void coverRect(const Geometry& g, const int x, const int column, const int row, int& coverX, int& coverY,
               int& coverW, int& coverH, int& labelY) {
  const int cellY = g.startY + row * (g.cellHeight + kGapY);
#if defined(FREEINK_DEVICE_METALIO_EINK4_PLUS) && FREEINK_DEVICE_METALIO_EINK4_PLUS
  constexpr int labelBlockHeight = 0;
#else
  const int labelBlockHeight = kTitleToPercentageGap + g.lineHeight;
#endif
  const CoverSize size = gridCoverSize(g);
  coverW = size.width;
  coverH = size.height;
  const int availableGapWidth = std::max(0, g.contentWidth - kColumns * coverW);
  const int equalGap = kColumns > 1 ? availableGapWidth / (kColumns - 1) : 0;
  coverX = x + kMarginX + column * (coverW + equalGap);
  const int cardHeight = coverH + labelBlockHeight;
  coverY = cellY + std::max(0, (g.cellHeight - cardHeight) / 2);
  labelY = coverY + coverH;
}

void drawThumbnail(GfxRenderer& renderer, const RecentBook& book, const int x, const int y, const int width,
                   const int height) {


  BaseCarousel::renderShadow(renderer, x + 4, y + 4, width, height, HomeTheme::CarouselShadowStyle::Gray);
  renderer.rectangle.fill(x, y, width, height, false);
  const std::string path = thumbnailPath(book);
  if (!path.empty()) {
    ImageRender::Options options;
    options.cropToFill = true;
    options.useDisplayCache = true;
    options.asyncDisplayCache = true;
    options.cacheNamespace = ImageDisplayCacheNamespace::Widgets;
    if (SETTINGS.bitmapRoundedCorners == 0) {
      options.roundedOutside = BitmapRender::RoundedOutside::None;
    } else if (SETTINGS.bitmapRoundedCorners == 2) {
      options.roundedOutside = BitmapRender::RoundedOutside::SubtlePaperOutside;
    } else {
      options.roundedOutside = BitmapRender::RoundedOutside::PaperOutside;
    }
    if (ImageRender::create(renderer, path).render(x, y, width, height, options)) return;
  }
  renderer.rectangle.render(x, y, width, height, true, SETTINGS.bitmapRoundedCorners != 0,
                           SETTINGS.bitmapRoundedCorners == 2);
}

void renderPercentage(const GfxRenderer& renderer, const int x, const int y, const int width, float progress) {
  if (progress < 0.0f || progress > 1.0f) progress = 0.0f;
  char percent[8];
  std::snprintf(percent, sizeof(percent), "%d%%", static_cast<int>(progress * 100.0f + 0.5f));
  const std::string shown = renderer.text.truncate(gridFont(), percent, std::max(1, width));
  renderer.text.renderGray(gridFont(), x, y, shown.c_str(), true);
}

void renderThumbnailPercentage(const GfxRenderer& renderer, const int x, const int y, const int width,
                               const int height, float progress) {
  if (progress < 0.0f || progress > 1.0f) progress = 0.0f;
  char percent[8];
  std::snprintf(percent, sizeof(percent), "%d%%", static_cast<int>(progress * 100.0f + 0.5f));
  const int font = gridFont();
  const int padding = 5;
  const int textWidth = renderer.text.getWidth(font, percent);
  const int lineHeight = renderer.text.getLineHeight(font);
  const int boxWidth = std::min(width, textWidth + padding * 2);
  const int boxHeight = std::min(height, lineHeight + padding * 2);
  const int boxX = x + std::max(0, width - boxWidth - 4);
  const int boxY = y + std::max(0, height - boxHeight - 4);
  renderer.rectangle.fill(boxX, boxY, boxWidth, boxHeight,
                          static_cast<int>(GfxRenderer::FillTone::Paper));
  renderer.text.renderGray(font, boxX + std::min(padding, boxWidth / 2),
                           boxY + std::min(padding, boxHeight / 2), percent, true);
}

void descriptionLines(const GfxRenderer& renderer, const std::string& value, const int width, std::string& first,
                      std::string& second) {
  first.clear();
  second.clear();
  if (value.empty()) return;
  const int font = featuredDescriptionFont();
  if (renderer.text.getWidth(font, value.c_str()) <= width) {
    first = value;
    return;
  }

  size_t split = value.find(' ');
  size_t best = std::string::npos;
  while (split != std::string::npos) {
    if (renderer.text.getWidth(font, value.substr(0, split).c_str()) > width) break;
    best = split;
    split = value.find(' ', split + 1);
  }

  if (best == std::string::npos) {
    first = renderer.text.truncate(font, value.c_str(), width);
    return;
  }

  first = value.substr(0, best);
  while (best < value.size() && value[best] == ' ') ++best;
  if (best < value.size()) second = renderer.text.truncate(font, value.substr(best).c_str(), width);
}

void renderFeaturedBook(GfxRenderer& renderer, const RecentBook& book, const std::string& description,
                        const int x, const int y, const int width, const int rowHeight,
                        int thumbnailWidth, int thumbnailHeight) {
  constexpr int sideMargin = kFeaturedSideMargin;
  constexpr int textGap = kFeaturedTextGap;
  const int maxThumbnailWidth = std::max(1, width - sideMargin * 2 - textGap - 180);
  thumbnailWidth = std::min(thumbnailWidth, maxThumbnailWidth);
  thumbnailHeight = std::min(thumbnailHeight, std::max(1, rowHeight - 12));
  thumbnailWidth = std::max(1, thumbnailWidth);
  thumbnailHeight = std::max(1, thumbnailHeight);
  const int textX = x + sideMargin + thumbnailWidth + textGap;
  const int textWidth = std::max(1, x + width - sideMargin - textX);
  const int thumbY = y + (rowHeight - thumbnailHeight) / 2;

  const int thumbnailX = x + sideMargin;
  drawThumbnail(renderer, book, thumbnailX, thumbY, thumbnailWidth, thumbnailHeight);
  renderer.rectangle.render(thumbnailX, thumbY, thumbnailWidth, thumbnailHeight, true,
                            SETTINGS.bitmapRoundedCorners != 0, SETTINGS.bitmapRoundedCorners == 2);

  const int titleY = y + std::max(8, (rowHeight - thumbnailHeight) / 2);
  const int titleLine = renderer.text.getLineHeight(featuredTitleFont());
  const std::string title = renderer.text.truncate(featuredTitleFont(), titleFor(book).c_str(), textWidth,
                                                   EpdFontFamily::BOLD);
  renderer.text.render(featuredTitleFont(), textX, titleY, title.c_str(), true, EpdFontFamily::BOLD);

  const int progress = book.progress < 0.0f
                           ? 0
                           : std::max(0, std::min(100, static_cast<int>(book.progress * 100.0f + 0.5f)));
  const std::string progressText = std::to_string(progress) + "%";
  const int progressActualWidth = renderer.text.getWidth(featuredProgressFont(), progressText.c_str());
  const int progressLineHeight = renderer.text.getLineHeight(featuredProgressFont());
  const int progressY = y + rowHeight - 14 - progressLineHeight;

  const int descriptionY = titleY + titleLine + 12;
  std::string descriptionFirst;
  std::string descriptionSecond;
  descriptionLines(renderer, description, textWidth, descriptionFirst, descriptionSecond);
  renderer.text.render(featuredDescriptionFont(), textX, descriptionY, descriptionFirst.c_str(), true);
  const int descriptionLineHeight = renderer.text.getLineHeight(featuredDescriptionFont());
  if (!descriptionSecond.empty() && descriptionY + descriptionLineHeight < progressY - 4) {
    renderer.text.render(featuredDescriptionFont(), textX,
                         descriptionY + descriptionLineHeight,
                         descriptionSecond.c_str(), true);
  }

#if defined(FREEINK_DEVICE_METALIO_EINK4_PLUS) && FREEINK_DEVICE_METALIO_EINK4_PLUS
  renderThumbnailPercentage(renderer, thumbnailX, thumbY, thumbnailWidth, thumbnailHeight, book.progress);
#else
  const int progressX = x + width - sideMargin - progressActualWidth;
  const int progressBarWidth = std::max(1, progressX - kFeaturedProgressBarGap - textX);
  const int progressBarY = progressY + (progressLineHeight - kFeaturedProgressBarHeight) / 2;
  renderer.rectangle.fill(textX, progressBarY, progressBarWidth, kFeaturedProgressBarHeight,
                          static_cast<int>(GfxRenderer::FillTone::Gray), false);
  const int progressWidth = progressBarWidth * progress / 100;
  if (progressWidth > 0) {
    renderer.rectangle.fill(textX, progressBarY, progressWidth, kFeaturedProgressBarHeight,
                            static_cast<int>(GfxRenderer::FillTone::Ink), false);
  }
  renderer.rectangle.dotted(textX, progressBarY, progressBarWidth, kFeaturedProgressBarHeight, true);

  renderer.text.renderGray(featuredProgressFont(), progressX, progressY, progressText.c_str(), true,
                           EpdFontFamily::REGULAR);
#endif
  renderer.line.render(x + sideMargin, y + rowHeight - 1, x + width - sideMargin, y + rowHeight - 1, true,
                       LineRender::Style::Dotted);
}

void mockCard(const GfxRenderer& renderer, const int index, const Geometry& g, const int x) {
  int coverX, coverY, coverW, coverH, labelY;
  coverRect(g, x, index % kColumns, index / kColumns, coverX, coverY, coverW, coverH, labelY);
  renderer.rectangle.fill(coverX, coverY, coverW, coverH, false);
  renderer.rectangle.render(coverX, coverY, coverW, coverH, true);
#if defined(FREEINK_DEVICE_METALIO_EINK4_PLUS) && FREEINK_DEVICE_METALIO_EINK4_PLUS
  renderThumbnailPercentage(renderer, coverX, coverY, coverW, coverH,
                            index == 1 ? 0.12f : index == 2 ? 0.0f : 0.42f);
#else
  renderPercentage(renderer, coverX, labelY + kTitleToPercentageGap, coverW,
                   index == 1 ? 0.12f : index == 2 ? 0.0f : 0.42f);
#endif
}

}

void RecentGrid::render(const int x, const int y, const int width, const int height, const int pageIndex) const {
  const auto& books = RECENT_BOOKS.getBooks();
  if (books.empty()) {
    renderer_.text.centered(systemFontIdForPointSize(12), y + height / 2, "No recent books");
    return;
  }
  const int gridY = y + kFeaturedRowHeight;
  const int gridHeight = std::max(1, height - kFeaturedRowHeight);
  const int remainingBookCount = std::max(0, static_cast<int>(books.size()) - 1);
  const int lastPage = remainingBookCount == 0 ? 0 : (remainingBookCount - 1) / kPageSize;
  const Geometry g = geometry(x, gridY, width, gridHeight, std::min(std::max(0, pageIndex), lastPage),
                              renderer_.text.getLineHeight(gridFont()));
  const CoverSize featuredSize = gridCoverSize(g);
  renderFeaturedBook(renderer_, books.front(), featuredDescription(books.front()), x, y, width,
                     kFeaturedRowHeight, featuredSize.width, featuredSize.height);
  const int startIndex = 1 + g.startIndex;
  for (int offset = 0; offset < kPageSize; ++offset) {
    const int index = startIndex + offset;
    if (index >= static_cast<int>(books.size())) break;
    int coverX, coverY, coverW, coverH, labelY;
    coverRect(g, x, offset % kColumns, offset / kColumns, coverX, coverY, coverW, coverH, labelY);
    drawThumbnail(renderer_, books[static_cast<size_t>(index)], coverX, coverY, coverW, coverH);
    renderer_.rectangle.render(coverX, coverY, coverW, coverH, true, SETTINGS.bitmapRoundedCorners != 0,
                               SETTINGS.bitmapRoundedCorners == 2);
#if defined(FREEINK_DEVICE_METALIO_EINK4_PLUS) && FREEINK_DEVICE_METALIO_EINK4_PLUS
    renderThumbnailPercentage(renderer_, coverX, coverY, coverW, coverH,
                              books[static_cast<size_t>(index)].progress);
#else
    renderPercentage(renderer_, coverX, labelY + kTitleToPercentageGap,
                     coverW, books[static_cast<size_t>(index)].progress);
#endif
  }
}

std::string RecentGrid::featuredDescription(const RecentBook& book) const {
  if (featuredDescriptionPath_ == book.path) return featuredDescription_;

  featuredDescriptionPath_ = book.path;
  featuredDescription_ = plainDescription(book.description);
  if (featuredDescription_.empty()) {
    featuredDescription_ = book.author.empty() ? "-" : book.author;
  }
  return featuredDescription_;
}

void RecentGrid::preview(const int x, const int y, const int width, const int height) const {
  const RecentBook featured("", "", "Recently opened", "Author", 0.65f);
  const int gridY = y + kFeaturedRowHeight;
  const int gridHeight = std::max(1, height - kFeaturedRowHeight);
  const Geometry g = geometry(x, gridY, width, gridHeight, 0, renderer_.text.getLineHeight(gridFont()));
  const CoverSize featuredSize = gridCoverSize(g);
  renderFeaturedBook(renderer_, featured, "Description", x, y, width, kFeaturedRowHeight,
                     featuredSize.width, featuredSize.height);
  for (int index = 0; index < kPageSize; ++index) mockCard(renderer_, index, g, x);
}

int RecentGrid::hitTest(const int x, const int y, const int width, const int height, const int pageIndex,
                        const int tapX, const int tapY) const {
  const auto& books = RECENT_BOOKS.getBooks();
  if (books.empty()) return -1;
  if (tapX >= x && tapX < x + width && tapY >= y && tapY < y + kFeaturedRowHeight) return 0;

  const int gridY = y + kFeaturedRowHeight;
  const int gridHeight = std::max(1, height - kFeaturedRowHeight);
  const int remainingBookCount = std::max(0, static_cast<int>(books.size()) - 1);
  const int lastPage = remainingBookCount == 0 ? 0 : (remainingBookCount - 1) / kPageSize;
  const Geometry g = geometry(x, gridY, width, gridHeight, std::min(std::max(0, pageIndex), lastPage),
                              renderer_.text.getLineHeight(gridFont()));
  const int startIndex = 1 + g.startIndex;
  for (int offset = 0; offset < kPageSize; ++offset) {
    const int index = startIndex + offset;
    if (index >= static_cast<int>(books.size())) break;
    int coverX, coverY, coverW, coverH, labelY;
    coverRect(g, x, offset % kColumns, offset / kColumns, coverX, coverY, coverW, coverH, labelY);
    const int bottom =
#if defined(FREEINK_DEVICE_METALIO_EINK4_PLUS) && FREEINK_DEVICE_METALIO_EINK4_PLUS
        coverY + coverH;
#else
        labelY + kTitleToPercentageGap + renderer_.text.getLineHeight(gridFont());
#endif
    if (tapX >= coverX && tapX < coverX + coverW && tapY >= coverY && tapY < bottom) return index;
  }
  return -1;
}
