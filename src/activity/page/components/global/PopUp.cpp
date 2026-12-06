#include "PopUp.h"
#include "system/UiLayout.h"

#include <GfxRenderer.h>

#include <algorithm>

#include "system/Fonts.h"
#include "system/ScreenComponents.h"

namespace {

void drawLightGraySelection(const GfxRenderer& renderer, const int x, const int y, const int width,
                            const int height) {


  constexpr int kDitherSpacing = 3;
  const bool inkPixel = !(renderer.isDarkMode() && !renderer.isImageRendering());
  for (int row = y; row < y + height; ++row) {
    for (int column = x; column < x + width; ++column) {
      if ((column - x) % kDitherSpacing == 0 && (row - y) % kDitherSpacing == 0) {
        renderer.drawPixel(column, row, inkPixel);
      }
    }
  }
}

}

PopUpBounds PopUp::bounds(const GfxRenderer& renderer, const int count, const int contentTop,
                          const int rowHeightOverride) {
#if defined(FREEINK_DEVICE_METALIO_EINK4_PLUS) && FREEINK_DEVICE_METALIO_EINK4_PLUS
  constexpr int margin = 30;
  constexpr int width = 420;
#else
  constexpr int margin = 20;
  constexpr int width = 300;
#endif
  const int row = rowHeightOverride > 0
                      ? rowHeightOverride
#if defined(FREEINK_DEVICE_METALIO_EINK4_PLUS) && FREEINK_DEVICE_METALIO_EINK4_PLUS
                      : UiLayout::LIST_ITEM_HEIGHT + 20;
#else
                      : UiLayout::LIST_ITEM_HEIGHT;
#endif
  const int boxWidth = std::min(renderer.getScreenWidth() - margin * 2, width);
#if defined(FREEINK_DEVICE_METALIO_EINK4_PLUS) && FREEINK_DEVICE_METALIO_EINK4_PLUS
  const int header = row;
#else
  const int header = UiLayout::LIST_ITEM_HEIGHT - 4;
#endif
  const int boxX = (renderer.getScreenWidth() - boxWidth) / 2;
  const int requestedRows = std::min(maxRows, std::max(0, count));
  const int minBoxY = contentTop > 0 ? contentTop + 8 : margin;
  const int availableHeight = std::max(row, renderer.getScreenHeight() - margin - minBoxY);
  const int rows = std::min(requestedRows, std::max(1, (availableHeight - header) / row));
  const int boxHeight = header + rows * row;
  const int boxY = contentTop > 0 ? minBoxY : std::max(margin, (renderer.getScreenHeight() - boxHeight) / 2);
  return {boxX, boxY, boxWidth, boxHeight, header, row, rows};
}

void PopUp::background(GfxRenderer& renderer, const PopUpBounds& box) {
  ScreenComponents::drawWhiteOverlay(renderer);
  renderer.rectangle.fill(box.x, box.y, box.width, box.height, false);
}

void PopUp::title(GfxRenderer& renderer, const PopUpBounds& box, const std::string& value) {
  const int font = systemFontId();
  const int horizontalInset =
#if defined(FREEINK_DEVICE_METALIO_EINK4_PLUS) && FREEINK_DEVICE_METALIO_EINK4_PLUS
      30;
#else
      16;
#endif
  const std::string shown = renderer.text.truncate(font, value.c_str(), box.width - horizontalInset * 2,
                                                   EpdFontFamily::BOLD);
  const int y = box.y + (box.header - renderer.text.getLineHeight(font)) / 2;
  renderer.text.render(font, box.x + horizontalInset, y, shown.c_str(), true, EpdFontFamily::BOLD);
}

void PopUp::list(GfxRenderer& renderer, const PopUpBounds& box, const std::vector<std::string>& values,
                 const int selected, const int scroll) {
#if defined(FREEINK_DEVICE_METALIO_EINK4_PLUS) && FREEINK_DEVICE_METALIO_EINK4_PLUS
  constexpr int dividerInset = 30;
  constexpr int textInset = 30;
#else
  constexpr int dividerInset = 20;
  constexpr int textInset = 20;
#endif
  const int font = systemFontId();
  const int maxScroll = std::max(0, static_cast<int>(values.size()) - box.rows);
  const int start = std::max(0, std::min(scroll, maxScroll));
  for (int i = 0; i < box.rows; ++i) {
    const int index = start + i;
    if (index >= static_cast<int>(values.size())) break;
    const int y = box.y + box.header + i * box.row;
    const bool active = index == selected;
    if (active) drawLightGraySelection(renderer, box.x + 1, y, box.width - 2, box.row);
    const std::string shown = renderer.text.truncate(font, values[static_cast<size_t>(index)].c_str(),
                                                     box.width - textInset * 2 - 4);
    const int textY = y + (box.row - renderer.text.getLineHeight(font)) / 2;
    renderer.text.render(font, box.x + textInset, textY, shown.c_str(), true);
    if (i + 1 < box.rows && index + 1 < static_cast<int>(values.size())) {
      renderer.line.render(box.x + dividerInset, y + box.row, box.x + box.width - dividerInset, y + box.row,
                           !active, LineRender::Style::Dotted);
    }
  }
  if (static_cast<int>(values.size()) > box.rows) {
    const int trackX = box.x + box.width - 8;
    const int trackY = box.y + box.header;
    const int trackH = box.rows * box.row;
    const int thumbH = std::max(8, trackH * box.rows / static_cast<int>(values.size()));
    const int thumbY = trackY + start * std::max(1, trackH - thumbH) / maxScroll;
    renderer.line.render(trackX, trackY, trackX, trackY + trackH - 1, true, LineRender::Style::Dotted);
    renderer.rectangle.fill(trackX - 1, thumbY, 3, thumbH, true);
  }
}

void PopUp::border(GfxRenderer& renderer, const PopUpBounds& box) {
#if defined(FREEINK_DEVICE_METALIO_EINK4_PLUS) && FREEINK_DEVICE_METALIO_EINK4_PLUS
  constexpr int dividerInset = 30;
#else
  constexpr int dividerInset = 20;
#endif
  const int dividerY = box.y + box.header;
  renderer.line.render(box.x + dividerInset, dividerY, box.x + box.width - dividerInset, dividerY, true,
                       LineRender::Style::Dotted);
  renderer.rectangle.render(box.x, box.y, box.width, box.height, true);
}
