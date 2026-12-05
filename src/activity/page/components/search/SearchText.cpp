#include "SearchText.h"

#include <GfxRenderer.h>

#include "activity/page/navigation/Menu.h"
#include "system/Fonts.h"
#include "system/UiLayout.h"

int SearchText::top() {
#if defined(FREEINK_DEVICE_METALIO_EINK4_PLUS) && FREEINK_DEVICE_METALIO_EINK4_PLUS
  return navigation::Menu::height;
#else
  return 80;
#endif
}

void SearchText::render(const GfxRenderer& renderer, const std::string& value, const char* placeholder) {
#if defined(FREEINK_DEVICE_METALIO_EINK4_PLUS) && FREEINK_DEVICE_METALIO_EINK4_PLUS
  constexpr int margin = 30;
  constexpr int gap = 30;
#else
  constexpr int margin = 20;
  constexpr int gap = 10;
#endif
  constexpr int button = UiLayout::ICON_SIZE;
  const int x = margin;
  const int y = top();
  const int width = renderer.getScreenWidth() - margin * 2 - button - gap;

  renderer.rectangle.fill(x, y, width, height, false, true);
  renderer.rectangle.render(x, y, width, height, true, true);

  const std::string shown = value.empty() ? (placeholder ? placeholder : "Search books") : value;
  const bool hint = value.empty();
  const int font = systemFontId();
  const int textY = y + (height - renderer.text.getLineHeight(font)) / 2;
  const int textX = x + 14;
  renderer.text.render(font, textX, textY, shown.c_str(), !hint);
}
