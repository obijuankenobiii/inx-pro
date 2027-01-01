#include "ImageWidget.h"

#include <GfxRenderer.h>
#include <ImageRender.h>

#include <algorithm>

#include "state/SystemSetting.h"
#include "system/Fonts.h"
#include "system/LanguageManager.h"
#include "system/UiLayout.h"

void ImageWidget::render(const int x, const int y, const int width, const int height, const char* path,
                         const bool cropToFill, const bool padding, const float cropAnchorX,
                         const float cropAnchorY) const {
  if (width <= 0 || height <= 0) return;

  const bool rounded = SETTINGS.bitmapRoundedCorners != 0;
  const bool subtleRounded = SETTINGS.bitmapRoundedCorners == 2;
  renderer_.rectangle.fill(x, y, width, height, false, rounded, subtleRounded);
  const int horizontalInset = padding ? UiLayout::PAGE_INSET : 0;
  const int verticalInset = padding ? UiLayout::WIDGET_VERTICAL_INSET : 0;
  const int imageX = x + std::min(horizontalInset, width / 2);
  const int imageY = y + std::min(verticalInset, height / 2);
  const int imageWidth = std::max(1, width - std::min(horizontalInset, width / 2) * 2);
  const int imageHeight = std::max(1, height - std::min(verticalInset, height / 2) * 2);
  if (path != nullptr && path[0] != '\0') {
    ImageRender::Options options;
    options.mode = ImageRenderMode::OneBit;
    options.cropToFill = cropToFill;
    options.cropAnchorX = cropAnchorX;
    options.cropAnchorY = cropAnchorY;
    if (SETTINGS.bitmapRoundedCorners == 1) {
      options.roundedOutside = BitmapRender::RoundedOutside::PaperOutside;
    } else if (SETTINGS.bitmapRoundedCorners == 2) {
      options.roundedOutside = BitmapRender::RoundedOutside::SubtlePaperOutside;
    }
    options.useDisplayCache = true;
    options.asyncDisplayCache = true;
    options.cacheNamespace = ImageDisplayCacheNamespace::Widgets;
    if (ImageRender::create(renderer_, path).render(imageX, imageY, imageWidth, imageHeight, options)) return;
  }

  renderer_.rectangle.render(imageX, imageY, imageWidth, imageHeight, true, rounded, subtleRounded);
  const bool hasPath = path != nullptr && path[0] != '\0';
  const int titleFont = systemFontId();
  const int descriptionFont = systemFontIdForPointSize(8);
  const char* title = LanguageManager::translateText(hasPath ? "Image unavailable" : "Add image");
  const char* description = hasPath ? "" : LanguageManager::translateText("Store image on \"widgets\" folder.");
  const int titleHeight = renderer_.text.getLineHeight(titleFont);
  const int descriptionHeight = hasPath ? 0 : renderer_.text.getLineHeight(descriptionFont);
  const int contentHeight = titleHeight + (hasPath ? 0 : 4 + descriptionHeight);
  const int titleY = imageY + std::max(0, (imageHeight - contentHeight) / 2);
  const int textWidth = std::max(8, imageWidth - UiLayout::PAGE_INSET);
  const std::string shownTitle = renderer_.text.truncate(titleFont, title ? title : "", textWidth,
                                                         EpdFontFamily::REGULAR);
  const int titleWidth = renderer_.text.getWidth(titleFont, shownTitle.c_str(), EpdFontFamily::REGULAR);
  renderer_.text.render(titleFont, imageX + std::max(0, (imageWidth - titleWidth) / 2), titleY,
                        shownTitle.c_str(), true, EpdFontFamily::REGULAR);
  if (!hasPath) {
    const std::string shownDescription = renderer_.text.truncate(
        descriptionFont, description ? description : "", textWidth, EpdFontFamily::REGULAR);
    const int descriptionWidth =
        renderer_.text.getWidth(descriptionFont, shownDescription.c_str(), EpdFontFamily::REGULAR);
    renderer_.text.renderGray(descriptionFont, imageX + std::max(0, (imageWidth - descriptionWidth) / 2),
                              titleY + titleHeight + 4, shownDescription.c_str(), true,
                              EpdFontFamily::REGULAR);
  }
}
