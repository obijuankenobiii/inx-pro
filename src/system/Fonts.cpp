#include "Fonts.h"

#include <algorithm>

#ifndef INX_SIMULATOR_WEB_ONLY
#include "system/FontManager.h"
#endif

namespace {

int deviceUiPointSize(const int pointSize) {
#if FREEINK_DEVICE_METALIO_EINK4_PLUS




  if (pointSize >= 50) return pointSize;



  return pointSize >= 20 ? pointSize : std::min(18, pointSize + 4);
#else
  return pointSize;
#endif
}

int libronSystemFontId() {
  switch (SETTINGS.systemTextSize) {
    case SystemSetting::SYSTEM_TEXT_MEDIUM:
      return LIBRON_12_FONT_ID;
    case SystemSetting::SYSTEM_TEXT_LARGE:
      return LIBRON_14_FONT_ID;
    case SystemSetting::SYSTEM_TEXT_SMALL:
    default:
      return LIBRON_10_FONT_ID;
  }
}

int libronFontIdForPointSize(const int pointSize) {
  if (pointSize >= 50) return LIBRON_CLOCK_70_FONT_ID;
  if (pointSize <= 8) return LIBRON_8_FONT_ID;
  if (pointSize <= 10) return LIBRON_10_FONT_ID;
  if (pointSize <= 12) return LIBRON_12_FONT_ID;
  if (pointSize <= 14) return LIBRON_14_FONT_ID;
  if (pointSize <= 16) return LIBRON_16_FONT_ID;
  return LIBRON_20_FONT_ID;
}

int systemPointSize() {
  switch (SETTINGS.systemTextSize) {
    case SystemSetting::SYSTEM_TEXT_MEDIUM:
      return 12;
    case SystemSetting::SYSTEM_TEXT_LARGE:
      return 14;
    case SystemSetting::SYSTEM_TEXT_SMALL:
    default:
      return 10;
  }
}

}

int systemFontIdForPointSize(const int pointSize) {
  const int effectivePointSize = deviceUiPointSize(pointSize);
  const int fallback = libronFontIdForPointSize(effectivePointSize);

#ifndef INX_SIMULATOR_WEB_ONLY
  if (SETTINGS.systemFontFamily == SystemSetting::LIBRON) {
    return fallback;
  }

  const std::string family = FontManager::readerFontFamilyLabel(SETTINGS.systemFontFamily);
  const int selected = FontManager::getFontIdAtOrBelowPointSize(family, effectivePointSize);
  if (selected < FontManager::SD_FONT_START_ID) {
    return fallback;
  }
  return FontManager::ensureSystemFontReady(selected) ? selected : fallback;
#else
  return fallback;
#endif
}

int systemFontId() { return systemFontIdForPointSize(systemPointSize()); }
