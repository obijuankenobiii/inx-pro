#include "Preview.h"

#include <Epub/Page.h>
#include <Epub/Section.h>
#include <GfxRenderer.h>

#include <algorithm>
#include <memory>

#include "state/BookSetting.h"
#include "system/Fonts.h"
#include "system/UiLayout.h"

namespace home {

bool preview(GfxRenderer& renderer, const std::string& cachePath, const int spine, const int page,
             const int contentTop) {
  int font = systemFontIdForPointSize(12);
  Section section(cachePath, spine, renderer);
  if (!section.loadSectionFileForPreview(&font)) {
    return false;
  }
  section.currentPage = page;
  if (!FontManager::ensureReaderLayoutFonts(font, renderer)) {
    return false;
  }

  Page* cached = section.loadPageFromSectionFile();
  if (!cached) {
    return false;
  }

  BookSettings settings;
  settings.loadFromFile(cachePath);
  int top = 0;
  int right = 0;
  int bottom = 0;
  int left = 0;
  renderer.getOrientedViewableTRBL(&top, &right, &bottom, &left);
  (void)right;
  (void)bottom;

  constexpr int outerMargin = UiLayout::PAGE_INSET;
  const int x = std::max(outerMargin, left + settings.marginLeft);
  const int naturalY = std::max(top, top + settings.marginTop -
                                       renderer.text.getGlyphTopInset(font, 'H', EpdFontFamily::REGULAR));
  const int y = contentTop >= 0 ? std::max(naturalY, contentTop) : naturalY;
  cached->render(renderer, font, FontManager::getNextFont(font), x, y, false, ImageRenderMode::OneBit);
  renderer.rectangle.fill(0, 0, outerMargin, renderer.getScreenHeight(), false);
  renderer.rectangle.fill(renderer.getScreenWidth() - outerMargin, 0, outerMargin, renderer.getScreenHeight(), false);
  renderer.rectangle.fill(0, renderer.getScreenHeight() - outerMargin, renderer.getScreenWidth(), outerMargin, false);
  return true;
}

}
