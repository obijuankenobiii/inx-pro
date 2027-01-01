#include "ThemePickerActivity.h"
#include "QuickThemeLayout.h"

#include <GfxRenderer.h>
#include <algorithm>
#include <cstring>
#include <new>

#include "system/Fonts.h"
#include "system/LanguageManager.h"
#include "activity/page/SubPage.h"
#include "system/UiLayout.h"
#include "state/SystemSetting.h"
#include "images/Trash.h"

std::array<ThemePickerActivity::QuickPreview, 3> ThemePickerActivity::quickPreviews_;
int ThemePickerActivity::quickPreviewWidth_ = 0;
int ThemePickerActivity::quickPreviewHeight_ = 0;
int ThemePickerActivity::quickPreviewStyle_ = -1;

namespace {
quick_theme::Layout bounds(const GfxRenderer& renderer) {
  return quick_theme::layout(renderer.getScreenWidth(), renderer.getScreenHeight(),
      UiLayout::PAGE_INSET,
      renderer.text.getLineHeight(systemFontIdForPointSize(10)), UiLayout::PAGE_INSET);
}
uint32_t signature(const HomeTheme::Theme& theme) {
  const auto* bytes = reinterpret_cast<const uint8_t*>(&theme);
  uint32_t hash = 2166136261u;
  for (size_t i = 0; i < sizeof(theme); ++i) hash = (hash ^ bytes[i]) * 16777619u;
  return hash;
}
void centered(GfxRenderer& renderer, int font, int center, int y, const char* text, int width,
              bool translate = true) {
  const char* label = translate ? LanguageManager::translateText(text) : text;
  const auto shown = renderer.text.truncateUntranslated(font, label, width, EpdFontFamily::BOLD);
  renderer.text.renderUntranslated(font,
      center - renderer.text.getUntranslatedWidth(font, shown.c_str(), EpdFontFamily::BOLD) / 2,
      y, shown.c_str(), true, EpdFontFamily::BOLD);
}
}

void ThemePickerActivity::invalidateQuickPreviews() {
  for (auto& preview : quickPreviews_) { preview.theme = -1; preview.bits.reset(); }
  quickPreviewWidth_ = quickPreviewHeight_ = 0;
}

void ThemePickerActivity::prepareQuickPreviewSize() {
  const auto layout = bounds(renderer);
  const int style = systemFontId() ^ (renderer.isDarkMode() << 30) ^
                    (SETTINGS.bitmapRoundedCorners << 24) ^ (SETTINGS.hiddenMenu << 20);
  if (quickPreviewWidth_ != layout.center.width || quickPreviewHeight_ != layout.center.height ||
      quickPreviewStyle_ != style) {
    invalidateQuickPreviews();
    quickPreviewWidth_ = layout.center.width;
    quickPreviewHeight_ = layout.center.height;
    quickPreviewStyle_ = style;
  }
}

bool ThemePickerActivity::captureQuickPreview(int index, bool fromScreen) {
  const int width = renderer.getScreenWidth(), height = renderer.getScreenHeight();
  const int stride = (quickPreviewWidth_ + 7) / 8;
  const size_t bytes = static_cast<size_t>(stride) * quickPreviewHeight_;
  auto slot = std::find_if(quickPreviews_.begin(), quickPreviews_.end(),
                           [index](const QuickPreview& p) { return p.theme == index; });
  if (slot == quickPreviews_.end())
    slot = std::find_if(quickPreviews_.begin(), quickPreviews_.end(), [&](const QuickPreview& p) {
      return p.theme < 0 || p.theme < selected_ - 1 || p.theme > selected_ + 1;
    });
  if (slot == quickPreviews_.end()) return false;
  if (!slot->bits) {
    auto* bits = static_cast<uint8_t*>(heap_caps_malloc(bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    if (!bits) bits = static_cast<uint8_t*>(heap_caps_malloc(bytes, MALLOC_CAP_8BIT));
    slot->bits.reset(bits);
  }
  std::unique_ptr<uint8_t[]> row(new (std::nothrow) uint8_t[(width + 7) / 8]);
  std::unique_ptr<uint32_t[]> coverage(new (std::nothrow) uint32_t[quickPreviewWidth_]);
  struct Column { int first, last, firstWeight, lastWeight; };
  std::unique_ptr<Column[]> columns(new (std::nothrow) Column[quickPreviewWidth_]);
  if (!slot->bits || !row || !coverage || !columns) return false;
  for (int x = 0; x < quickPreviewWidth_; ++x) {
    const int left = x * width, right = (x + 1) * width;
    const int first = left / quickPreviewWidth_, last = (right - 1) / quickPreviewWidth_;
    columns[x] = {first, last, std::min(right, (first + 1) * quickPreviewWidth_) - left,
                  right - last * quickPreviewWidth_};
  }
  if (!fromScreen) {
    const bool deferred = renderer.shouldDeferImageDecode();
    renderer.setDeferImageDecode(false);
    renderQuickPreview(HomeTheme::at(index));
    renderer.setDeferImageDecode(deferred);
  }
  std::memset(slot->bits.get(), 0, bytes);
  bool captured = true;
  // Area coverage preserves thin strokes and dividers when reducing a full Home
  // frame. Nearest-neighbor sampling dropped strokes and produced jagged text.
  const bool dark = renderer.isDarkMode();
  const uint32_t inkThreshold = (static_cast<uint32_t>(width * height) * 40 + 99) / 100;
  for (int y = 0; y < quickPreviewHeight_; ++y) {
    std::fill_n(coverage.get(), quickPreviewWidth_, 0);
    const int top = y * height, bottom = (y + 1) * height;
    for (int sy = top / quickPreviewHeight_; sy <= (bottom - 1) / quickPreviewHeight_; ++sy) {
      if (!renderer.readPackedRow1bpp(0, sy, width, row.get())) { captured = false; break; }
      const int wy = std::min(bottom, (sy + 1) * quickPreviewHeight_) -
                     std::max(top, sy * quickPreviewHeight_);
      for (int x = 0; x < quickPreviewWidth_; ++x) {
        const Column& column = columns[x];
        for (int sx = column.first; sx <= column.last; ++sx) {
          const bool ink = (row[sx / 8] & (0x80 >> (sx & 7))) != 0;
          if (ink == dark) continue;
          const int wx = sx == column.first ? column.firstWeight
                          : sx == column.last ? column.lastWeight : quickPreviewWidth_;
          coverage[x] += wx * wy;
        }
      }
    }
    if (!captured) break;
    for (int x = 0; x < quickPreviewWidth_; ++x) {
      const bool ink = coverage[x] >= inkThreshold;
      if (ink != dark)
        slot->bits.get()[y * stride + x / 8] |= 0x80 >> (x & 7);
    }
  }
  slot->theme = captured ? index : -1;
  slot->signature = signature(HomeTheme::at(index));
#ifdef SIMULATOR
  INX_SERIAL.printf("[THEME-QUICK] preview index=%d captured=%d size=%dx%d\n", index, captured,
                    quickPreviewWidth_, quickPreviewHeight_);
#endif
  return captured;
}

void ThemePickerActivity::renderQuickSwitcher() {
  const int count = HomeTheme::count();
  selected_ = std::clamp(selected_, 0, std::max(0, count - 1));
  const auto layout = bounds(renderer);
  const int width = renderer.getScreenWidth(), height = renderer.getScreenHeight();
  prepareQuickPreviewSize();
  const int stride = (quickPreviewWidth_ + 7) / 8;
  const int needed[] = {selected_, selected_ - 1, selected_ + 1};
  for (int index : needed) {
    if (index < 0 || index >= count) continue;
    const uint32_t key = signature(HomeTheme::at(index));
    auto found = std::find_if(quickPreviews_.begin(), quickPreviews_.end(),
        [index, key](const QuickPreview& p) { return p.theme == index && p.signature == key && p.bits; });
    if (found != quickPreviews_.end()) continue;
    if (quickOpening_ && index != selected_) { quickWarmupPending_ = true; continue; }
    captureQuickPreview(index, false);
  }
  renderer.clearScreen();
  const int font = systemFontIdForPointSize(10);
  centered(renderer, font, width / 2, layout.nameY, HomeTheme::at(selected_).name, width - 40, false);
  std::unique_ptr<uint8_t[]> packedRow(new (std::nothrow) uint8_t[(width + 7) / 8]);
  const auto drawCard = [&](int index, const quick_theme::Rect& card) {
    if (index < 0 || index >= count || !packedRow) return;
    const auto preview = std::find_if(quickPreviews_.begin(), quickPreviews_.end(),
                                      [index](const QuickPreview& p) { return p.theme == index && p.bits; });
    const bool imageRendering = renderer.isImageRendering();
    renderer.setImageRendering(true);
    const int firstX = std::max(0, -card.x), lastX = std::min(card.width, width - card.x);
    const int visibleWidth = std::max(0, lastX - firstX);
    for (int y = std::max(0, -card.y); y < std::min(card.height, height - card.y); ++y) {
      const int targetY = card.y + y;
      std::memset(packedRow.get(), 0, (visibleWidth + 7) / 8);
      for (int x = firstX; x < lastX; ++x) {
        bool ink = false;
        if (preview != quickPreviews_.end()) {
          const int sx = x * quickPreviewWidth_ / card.width, sy = y * quickPreviewHeight_ / card.height;
          ink = (preview->bits.get()[sy * stride + sx / 8] & (0x80 >> (sx & 7))) != 0;
        }
        if (x < 2 || y < 2 || x >= card.width - 2 || y >= card.height - 2)
          ink = !renderer.isDarkMode();
        if (ink) packedRow[(x - firstX) / 8] |= 0x80 >> ((x - firstX) & 7);
      }
      renderer.drawPackedRow1bpp(card.x + firstX, targetY, visibleWidth, packedRow.get());
    }
    renderer.setImageRendering(imageRendering);
  };
  drawCard(selected_ - 1, layout.previous);
  drawCard(selected_ + 1, layout.next);
  drawCard(selected_, layout.center);
  if (count > 1) {
    const int size = std::min(UiLayout::ICON_SIZE, layout.trash.width);
    renderer.rectangle.fill(layout.trash.x, layout.trash.y, layout.trash.width, layout.trash.height, false);
    renderer.bitmap.iconScaled(Trash, layout.trash.x + (layout.trash.width - size) / 2,
                               layout.trash.y + (layout.trash.height - size) / 2, 40, 40, size, size);
  }
  if (selected_ == HomeTheme::activeIndex()) {
    const char* label = LanguageManager::translateText("Current theme");
    const int small = systemFontIdForPointSize(8), line = renderer.text.getLineHeight(small);
    const int textWidth = renderer.text.getUntranslatedWidth(small, label, EpdFontFamily::BOLD);
    const int badgeWidth = textWidth + 24;
    const int badgeX = layout.center.x + layout.center.width - 10 - badgeWidth;
    const int badgeY = layout.center.y + layout.center.height - line - 18;
    renderer.rectangle.fill(badgeX, badgeY, badgeWidth, line + 8, true, true);
    renderer.text.renderUntranslated(small, badgeX + 12, badgeY + 4, label, false, EpdFontFamily::BOLD);
  }
  const int dots = std::min(9, count), first = std::clamp(selected_ - dots / 2, 0, std::max(0, count - dots));
  for (int dot = 0; dot < dots; ++dot) {
    const int x = width / 2 + (dot * 2 - dots + 1) * 10;
    renderer.circle.render(x, layout.dotsY, 4, true);
    if (dot + first != selected_) renderer.circle.render(x, layout.dotsY, 2, false);
  }
  renderer.rectangle.fill(layout.customize.x, layout.customize.y, layout.customize.width,
                          layout.customize.height, false, true);
  renderer.rectangle.render(layout.customize.x, layout.customize.y, layout.customize.width,
                            layout.customize.height, true, true);
  centered(renderer, font, layout.customize.x + layout.customize.width / 2,
           layout.customize.y + (layout.customize.height - renderer.text.getLineHeight(font)) / 2,
           "Customize", layout.customize.width - 24);
  renderer.circle.render(layout.close.x + layout.close.width / 2, layout.close.y + layout.close.height / 2,
                         layout.close.width / 2 - 1, true);
  renderer.circle.render(layout.close.x + layout.close.width / 2, layout.close.y + layout.close.height / 2,
                         layout.close.width / 2 - 3, false);
  SubPage::closeIcon(renderer, layout.close.x + (layout.close.width - 24) / 2,
                     layout.close.y + (layout.close.height - 24) / 2, 24);
  renderer.circle.render(layout.add.x + layout.add.width / 2, layout.add.y + layout.add.height / 2,
                         layout.add.width / 2 - 1, true);
  renderer.circle.render(layout.add.x + layout.add.width / 2, layout.add.y + layout.add.height / 2,
                         layout.add.width / 2 - 3, false);
  const int cx = layout.add.x + layout.add.width / 2, cy = layout.add.y + layout.add.height / 2;
  renderer.rectangle.fill(cx - 12, cy - 1, 24, 3, true);
  renderer.rectangle.fill(cx - 1, cy - 12, 3, 24, true);
#ifdef SIMULATOR
  INX_SERIAL.printf("[THEME-QUICK] shown selected=%d active=%d count=%d\n", selected_, HomeTheme::activeIndex(), count);
#endif
}

void ThemePickerActivity::handleQuickInput() {
  if (quickIgnoreRelease_) {
    if (!mappedInput.isTouchPressed()) {
      float x = 0, y = 0;
      mappedInput.wasTouchTapInScreen(renderer, x, y);
      mappedInput.discardPendingTouchTap();
      mappedInput.discardPendingSwipe();
      quickIgnoreRelease_ = false;
    }
    return;
  }
  const auto move = [&](int delta) {
    const int next = std::clamp(selected_ + delta, 0, HomeTheme::count() - 1);
    if (next != selected_) { selected_ = next; render(); }
  };
  if (mappedInput.wasTouchSwipeLeftForRenderer(renderer) ||
      mappedInput.wasPhysicalPressed(MappedInputManager::Button::Right) ||
      mappedInput.wasPhysicalPressed(MappedInputManager::Button::PageForward)) { move(1); return; }
  if (mappedInput.wasTouchSwipeRightForRenderer(renderer) ||
      mappedInput.wasPhysicalPressed(MappedInputManager::Button::Left) ||
      mappedInput.wasPhysicalPressed(MappedInputManager::Button::PageBack)) { move(-1); return; }
  if (mappedInput.wasPressed(MappedInputManager::Button::Back)) { close(); return; }
  if (mappedInput.wasPhysicalPressed(MappedInputManager::Button::Confirm)) {
    HomeTheme::activate(selected_); close(); return;
  }
  float nx = 0, ny = 0;
  if (!mappedInput.wasTouchTapInScreen(renderer, nx, ny)) return;
  const int x = nx * renderer.getScreenWidth(), y = ny * renderer.getScreenHeight();
  const auto layout = bounds(renderer);
  if (layout.trash.contains(x, y)) {
    const int deleted = selected_;
    if (HomeTheme::remove(deleted)) {
      // Theme indices shift after deletion; retain the remaining cached cards.
      for (auto& preview : quickPreviews_) {
        if (preview.theme == deleted) { preview.theme = -1; preview.bits.reset(); }
        else if (preview.theme > deleted) --preview.theme;
      }
      selected_ = std::min(deleted, HomeTheme::count() - 1);
      quickWarmupPending_ = false;
      render();
    }
    return;
  }
  if (layout.close.contains(x, y)) { close(); return; }
  if (layout.customize.contains(x, y)) { editTheme(false); return; }
  if (layout.add.contains(x, y)) { quickNewOrigin_ = selected_; beginNewTheme(); return; }
  if (layout.center.contains(x, y)) { HomeTheme::activate(selected_); close(); return; }
  if (layout.previous.contains(x, y)) { move(-1); return; }
  if (layout.next.contains(x, y)) { move(1); return; }
  close();
}
