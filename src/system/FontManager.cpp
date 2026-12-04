#include "FontManager.h"

#include <Arduino.h>

#include <algorithm>
#include <cctype>
#include <climits>
#include <cstdlib>
#include <cstring>
#include <map>
#include <memory>
#include <set>
#include <string>

#include "EpdFontFamily.h"
#include "ExternalFont.h"
#include "FontPreviews.h"
#include "SDCardManager.h"
#include "system/Fonts.h"

std::vector<FontManager::SDFontEntry, FontManagerPsramAllocator<FontManager::SDFontEntry>> FontManager::g_sdFonts;
int FontManager::g_nextSDFontId = FontManager::SD_FONT_START_ID;
GfxRenderer* FontManager::g_renderer = nullptr;
std::vector<std::unique_ptr<EpdFontFamily>> FontManager::g_fontFamilyStorage;
std::vector<std::unique_ptr<EpdFont>> FontManager::g_fontStorage;

int FontManager::g_maxLoadedFonts = 8;
int FontManager::g_loadedFontCount = 0;
bool FontManager::g_scannedForFonts = false;

namespace {
std::vector<std::string> g_sdFamiliesSorted;
constexpr int kPsramResidentFontLimit = 16;
}

/**
 * @brief Extracts font size from filename (pt), e.g. Regular_14.ttf -> 14.
 * Prefers the trailing "_<digits>" stem suffix so names like "4001_Regular_12.ttf" still map to 12pt.
 */
static int extractSizeFromFilename(const std::string& filename) {
  const size_t dot = filename.rfind('.');
  const std::string stem = (dot != std::string::npos && dot > 0) ? filename.substr(0, dot) : filename;
  const size_t us = stem.rfind('_');
  if (us != std::string::npos && us + 1 < stem.size()) {
    size_t j = us + 1;
    while (j < stem.size() && isdigit(static_cast<unsigned char>(stem[j]))) {
      ++j;
    }
    if (j > us + 1 && j == stem.size()) {
      int v = 0;
      for (size_t k = us + 1; k < j; ++k) {
        v = v * 10 + (stem[k] - '0');
        if (v > 128) {
          v = 0;
          break;
        }
      }
      if (v > 0) return v;
    }
  }

  for (size_t i = 0; i < filename.length(); i++) {
    if (isdigit(static_cast<unsigned char>(filename[i]))) {
      long v = 0;
      while (i < filename.length() && isdigit(static_cast<unsigned char>(filename[i]))) {
        v = v * 10 + (filename[i] - '0');
        if (v > 128) return 0;
        i++;
      }
      return static_cast<int>(v);
    }
  }
  return 0;
}

/**
 * @brief Extracts font style from filename
 */
static std::string extractStyleFromFilename(const std::string& filename) {
  std::string lowerFilename = filename;
  std::transform(lowerFilename.begin(), lowerFilename.end(), lowerFilename.begin(), ::tolower);

  if (lowerFilename.find("bolditalic") != std::string::npos) return "bolditalic";
  if (lowerFilename.find("bold") != std::string::npos) return "bold";
  if (lowerFilename.find("italic") != std::string::npos) return "italic";
  return "regular";
}

static bool hasFontExtension(const std::string& filename, const char* extension) {
  const size_t extensionLength = strlen(extension);
  if (filename.size() < extensionLength) return false;
  const size_t start = filename.size() - extensionLength;
  for (size_t i = 0; i < extensionLength; ++i) {
    char a = filename[start + i];
    char b = extension[i];
    if (a >= 'A' && a <= 'Z') a = static_cast<char>(a - 'A' + 'a');
    if (b >= 'A' && b <= 'Z') b = static_cast<char>(b - 'A' + 'a');
    if (a != b) return false;
  }
  return true;
}

static bool isFontFile(const std::string& filename) {
  return hasFontExtension(filename, ".bin") || hasFontExtension(filename, ".ttf") ||
         hasFontExtension(filename, ".otf");
}

static bool isOutlineFontFile(const std::string& filename) {
  return hasFontExtension(filename, ".ttf") || hasFontExtension(filename, ".otf");
}

static bool shouldPreferFontPath(const std::string& current, const std::string& candidate, const bool preferPacked) {
  if (current.empty()) return true;
  if (preferPacked && isOutlineFontFile(candidate) != isOutlineFontFile(current)) {
    return !isOutlineFontFile(candidate);
  }
  if (isOutlineFontFile(candidate) != isOutlineFontFile(current)) {
    return isOutlineFontFile(candidate);
  }
  return hasFontExtension(candidate, ".ttf") && hasFontExtension(current, ".otf");
}

static constexpr int kLegacyReaderPointSizes[] = {10, 12, 14, 16, 18};

/**
 * @brief Initializes the font manager with built-in fonts
 */
void FontManager::initialize(GfxRenderer& renderer) {
  g_renderer = &renderer;

  g_fontFamilyStorage.clear();
  g_fontStorage.clear();

  g_loadedFontCount = 0;
  g_scannedForFonts = false;



  g_maxLoadedFonts = std::max(g_maxLoadedFonts, kPsramResidentFontLimit);

  static EpdFont libron8RegularFont(&libron_8_regular);
  static EpdFontFamily libron8FontFamily(&libron8RegularFont, nullptr, nullptr, nullptr);

  static EpdFont libron10RegularFont(&libron_10_regular);
  static EpdFont libron10BoldFont(&libron_10_bold);
  static EpdFont libron10ItalicFont(&libron_10_italic);
  static EpdFont libron10BoldItalicFont(&libron_10_bolditalic);
  static EpdFontFamily libron10FontFamily(&libron10RegularFont, &libron10BoldFont,
                                              &libron10ItalicFont, &libron10BoldItalicFont);

  static EpdFont libron12RegularFont(&libron_12_regular);
  static EpdFont libron12BoldFont(&libron_12_bold);
  static EpdFont libron12ItalicFont(&libron_12_italic);
  static EpdFont libron12BoldItalicFont(&libron_12_bolditalic);
  static EpdFontFamily libron12FontFamily(&libron12RegularFont, &libron12BoldFont,
                                              &libron12ItalicFont, &libron12BoldItalicFont);

  static EpdFont libron14RegularFont(&libron_14_regular);
  static EpdFont libron14BoldFont(&libron_14_bold);
  static EpdFont libron14ItalicFont(&libron_14_italic);
  static EpdFont libron14BoldItalicFont(&libron_14_bolditalic);
  static EpdFontFamily libron14FontFamily(&libron14RegularFont, &libron14BoldFont,
                                              &libron14ItalicFont, &libron14BoldItalicFont);

  static EpdFont libron16RegularFont(&libron_16_regular);
  static EpdFont libron16BoldFont(&libron_16_bold);
  static EpdFont libron16ItalicFont(&libron_16_italic);
  static EpdFont libron16BoldItalicFont(&libron_16_bolditalic);
  static EpdFontFamily libron16FontFamily(&libron16RegularFont, &libron16BoldFont,
                                              &libron16ItalicFont, &libron16BoldItalicFont);

  static EpdFont libron18RegularFont(&libron_18_regular);
  static EpdFont libron18BoldFont(&libron_18_bold);
  static EpdFont libron18ItalicFont(&libron_18_italic);
  static EpdFont libron18BoldItalicFont(&libron_18_bolditalic);
  static EpdFontFamily libron18FontFamily(&libron18RegularFont, &libron18BoldFont,
                                              &libron18ItalicFont, &libron18BoldItalicFont);

  static EpdFont libron20RegularFont(&libron_20_regular);
  static EpdFont libron20BoldFont(&libron_20_bold);
  static EpdFontFamily libron20FontFamily(&libron20RegularFont, &libron20BoldFont, nullptr, nullptr);

  static EpdFont libronClock70RegularFont(&libron_clock_70_regular);
  static EpdFont libronClock70BoldFont(&libron_clock_70_bold);
  static EpdFontFamily libronClock70FontFamily(&libronClock70RegularFont, &libronClock70BoldFont, nullptr,
                                                   nullptr);

  renderer.insertFont(LIBRON_8_FONT_ID, libron8FontFamily);
  renderer.insertFont(LIBRON_10_FONT_ID, libron10FontFamily);
  renderer.insertFont(LIBRON_12_FONT_ID, libron12FontFamily);
  renderer.insertFont(LIBRON_14_FONT_ID, libron14FontFamily);
  renderer.insertFont(LIBRON_16_FONT_ID, libron16FontFamily);
  renderer.insertFont(LIBRON_18_FONT_ID, libron18FontFamily);
  renderer.insertFont(LIBRON_20_FONT_ID, libron20FontFamily);

  renderer.insertFont(LIBRON_CLOCK_70_FONT_ID, libronClock70FontFamily);
  FontPreviews::initialize(renderer);

  INX_SERIAL.println("[FontManager] Initialized (Libron + SD streaming)");
}

/**
 * @brief Gets the next font ID in sequence
 */
int FontManager::getNextFont(int currentFontId) {
  switch (currentFontId) {
    case LIBRON_8_FONT_ID:
      return LIBRON_10_FONT_ID;
    case LIBRON_10_FONT_ID:
      return LIBRON_12_FONT_ID;
    case LIBRON_12_FONT_ID:
      return LIBRON_14_FONT_ID;
    case LIBRON_14_FONT_ID:
      return LIBRON_16_FONT_ID;
    case LIBRON_16_FONT_ID:
      return LIBRON_18_FONT_ID;
    case LIBRON_18_FONT_ID:
      return LIBRON_20_FONT_ID;
    case LIBRON_20_FONT_ID:
      return LIBRON_20_FONT_ID;
    default:
      break;
  }

  for (const auto& entry : g_sdFonts) {
    if (entry.id == currentFontId) {
      int nextId = -1;
      int nextSize = INT_MAX;
      for (const auto& e : g_sdFonts) {
        if (e.family == entry.family && e.size > entry.size && e.size < nextSize) {
          nextSize = e.size;
          nextId = e.id;
        }
      }
      if (nextId >= 0) {
        return nextId;
      }
      return currentFontId;
    }
  }

  return currentFontId;
}

/**
 * @brief Scans SD card for font files
 */
bool FontManager::scanSDFonts(const char* sdPath, bool forceRescan) {
  if (!forceRescan && g_scannedForFonts) {
    INX_SERIAL.println("[FontManager] Fonts already scanned, use forceRescan to rescan");
    return true;
  }

  if (!SdMan.ready()) {
    INX_SERIAL.println("[FontManager] SD Card not ready");
    return false;
  }

  if (forceRescan) {
    unloadAllSDFonts();
    ExternalFont::clearTtfCache();
  }

  g_sdFonts.clear();
  g_nextSDFontId = FontManager::SD_FONT_START_ID;

  if (!SdMan.exists(sdPath)) {
    SdMan.mkdir(sdPath);
    g_scannedForFonts = true;
    rebuildSdReaderFamilyList();
    return false;
  }

  auto root = SdMan.open(sdPath);
  if (!root || !root.isDirectory()) {
    if (root) root.close();
    g_scannedForFonts = true;
    rebuildSdReaderFamilyList();
    return false;
  }

  std::vector<std::string> families;
  char name[128];

  for (auto file = root.openNextFile(); file; file = root.openNextFile()) {
    file.getName(name, sizeof(name));
    std::string itemName = name;

    if (itemName.substr(0, 2) == "._") {
      file.close();
      continue;
    }

    if (!file.isDirectory()) {
      file.close();
      continue;
    }

    families.push_back(itemName);
    file.close();
  }
  root.close();

  struct FontGroup {
    std::string family;
    int size;
    bool isLanguage = false;
    std::string regularPath;
    std::string boldPath;
    std::string italicPath;
    std::string boldItalicPath;
  };
  std::map<std::pair<std::string, int>, FontGroup> groups;

  auto addFontFile = [&](const std::string& family, const bool isLanguage, const std::string& familyPath,
                         const std::string& filename) {
    const int parsedSize = extractSizeFromFilename(filename);
    const int* sizes = &parsedSize;
    size_t sizeCount = 1;
    if (isOutlineFontFile(filename)) {



      static int outlineSizes[OUTLINE_FONT_MAX_POINT_SIZE - OUTLINE_FONT_MIN_POINT_SIZE + 1];
      static bool initialized = false;
      if (!initialized) {
        for (int i = OUTLINE_FONT_MIN_POINT_SIZE; i <= OUTLINE_FONT_MAX_POINT_SIZE; ++i) {
          outlineSizes[i - OUTLINE_FONT_MIN_POINT_SIZE] = i;
        }
        initialized = true;
      }
      sizes = outlineSizes;
      sizeCount = sizeof(outlineSizes) / sizeof(outlineSizes[0]);
    } else if (parsedSize == 0) {
      return;
    }

    const std::string fullPath = familyPath + "/" + filename;
    const std::string style = extractStyleFromFilename(filename);
    for (size_t i = 0; i < sizeCount; ++i) {
      const int size = sizes[i];
      const auto key = std::make_pair(family, size);
      if (style == "regular" && shouldPreferFontPath(groups[key].regularPath, fullPath, isLanguage)) {
        groups[key].regularPath = fullPath;
      } else if (style == "bold" && shouldPreferFontPath(groups[key].boldPath, fullPath, isLanguage)) {
        groups[key].boldPath = fullPath;
      } else if (style == "italic" && shouldPreferFontPath(groups[key].italicPath, fullPath, isLanguage)) {
        groups[key].italicPath = fullPath;
      } else if (style == "bolditalic" && shouldPreferFontPath(groups[key].boldItalicPath, fullPath, isLanguage)) {
        groups[key].boldItalicPath = fullPath;
      }
      groups[key].family = family;
      groups[key].size = size;
      groups[key].isLanguage = isLanguage;
    }
  };

  for (const auto& family : families) {
    std::string familyPath = std::string(sdPath) + "/" + family;
    auto familyDir = SdMan.open(familyPath.c_str());

    if (!familyDir || !familyDir.isDirectory()) {
      if (familyDir) familyDir.close();
      continue;
    }

    for (auto file = familyDir.openNextFile(); file; file = familyDir.openNextFile()) {
      file.getName(name, sizeof(name));
      std::string filename = name;

      if (filename.substr(0, 2) == "._") {
        file.close();
        continue;
      }

      if (!file.isDirectory() && isFontFile(filename)) {
        addFontFile(family, false, familyPath, filename);
      }
      file.close();
    }
    familyDir.close();
  }




  const std::string languageRootPath = std::string(sdPath) + "/lang";
  auto languageRoot = SdMan.open(languageRootPath.c_str());
  if (languageRoot && languageRoot.isDirectory()) {
    for (auto languageDir = languageRoot.openNextFile(); languageDir; languageDir = languageRoot.openNextFile()) {
      languageDir.getName(name, sizeof(name));
      const std::string languageCode = name;
      if (!languageDir.isDirectory() || languageCode.empty() || languageCode == "." || languageCode == "..") {
        languageDir.close();
        continue;
      }

      const std::string languagePath = languageRootPath + "/" + languageCode;
      languageDir.close();
      auto fontDir = SdMan.open(languagePath.c_str());
      if (!fontDir || !fontDir.isDirectory()) {
        if (fontDir) fontDir.close();
        continue;
      }

      const std::string familyName = "lang/" + languageCode;
      for (auto file = fontDir.openNextFile(); file; file = fontDir.openNextFile()) {
        file.getName(name, sizeof(name));
        const std::string filename = name;
        if (!file.isDirectory() && isFontFile(filename)) {
          addFontFile(familyName, true, languagePath, filename);
        }
        file.close();
      }
      fontDir.close();
    }
  }
  if (languageRoot) languageRoot.close();

  for (auto& group : groups) {
    if (group.second.regularPath.empty()) {
      continue;
    }
    SDFontEntry entry;
    entry.id = g_nextSDFontId++;
    entry.family = group.second.family;
    entry.size = group.second.size;
    entry.regularPath = group.second.regularPath;
    entry.boldPath = group.second.boldPath;
    entry.italicPath = group.second.italicPath;
    entry.boldItalicPath = group.second.boldItalicPath;
    entry.regularFont = nullptr;
    entry.boldFont = nullptr;
    entry.italicFont = nullptr;
    entry.boldItalic = nullptr;
    entry.fontFamily = nullptr;
    entry.isLanguage = group.second.isLanguage;
    entry.isLoaded = false;
    entry.lastUsed = 0;
    g_sdFonts.push_back(entry);

    INX_SERIAL.printf("[FontManager] Found %sfont: %s %dpt (ID: %d)\n", entry.isLanguage ? "language " : "",
                      entry.family.c_str(), entry.size, entry.id);
  }

  g_scannedForFonts = true;
  rebuildSdReaderFamilyList();
  INX_SERIAL.printf("[FontManager] Scanned %d font families, found %d font sizes\n", (int)families.size(),
                (int)g_sdFonts.size());
  return true;
}

/**
 * @brief Cleans up font data for an entry
 */
void FontManager::cleanupFontData(SDFontEntry* entry) {
  if (!entry) return;

  entry->regularFont = nullptr;
  entry->boldFont = nullptr;
  entry->italicFont = nullptr;
  entry->boldItalic = nullptr;
  entry->fontFamily = nullptr;
  entry->isLoaded = false;
  entry->stylesAttempted = 0;
  entry->readerGlyphsPrewarmed = false;
}

/**
 * @brief Unloads the least recently used font
 */
void FontManager::unloadLRUFont() {
  uint32_t oldestTime = UINT32_MAX;
  int oldestId = -1;

  for (auto& entry : g_sdFonts) {
    if (entry.isLoaded && entry.lastUsed < oldestTime) {
      oldestTime = entry.lastUsed;
      oldestId = entry.id;
    }
  }

  if (oldestId != -1) {
    INX_SERIAL.printf("[FontManager] Unloading LRU font ID: %d\n", oldestId);
    unloadFont(oldestId);
  }
}

/**
 * @brief Updates LRU timestamp for a font
 */
void FontManager::updateFontLRU(int fontId) {
  for (auto& entry : g_sdFonts) {
    if (entry.id == fontId) {
      entry.lastUsed = millis();
      break;
    }
  }
}

/**
 * @brief Gets free heap memory
 */
/**
 * @brief Sets maximum number of fonts to keep loaded
 */
void FontManager::setMaxLoadedFonts(int maxFonts) {
  g_maxLoadedFonts = maxFonts;
  INX_SERIAL.printf("[FontManager] Max loaded fonts set to %d\n", maxFonts);
}

/**
 * @brief Gets maximum number of fonts that can be loaded
 */
int FontManager::getMaxLoadedFonts() { return g_maxLoadedFonts; }

/**
 * @brief Gets current number of loaded fonts
 */
int FontManager::getLoadedFontCount() { return g_loadedFontCount; }

/**
 * @brief Loads a specific font from SD card by ID
 * Uses streaming ExternalFont for .bin files and PSRAM-backed on-demand TTF/OTF rasterization.
 */
bool FontManager::loadFontFromSD(int fontId, GfxRenderer& renderer, const bool enableGlyphBitmapCache) {
  if (!g_scannedForFonts) {
    (void)scanSDFonts("/fonts", false);
  }

  SDFontEntry* entry = nullptr;
  for (auto& e : g_sdFonts) {
    if (e.id == fontId) {
      entry = &e;
      break;
    }
  }

  if (!entry) {
    INX_SERIAL.printf("[FontManager] ID %d not found\n", fontId);
    return false;
  }

  if (entry->isLoaded && entry->fontFamily != nullptr) {
    return true;
  }

  while (g_loadedFontCount >= g_maxLoadedFonts) {
    unloadLRUFont();
  }

  std::unique_ptr<ExternalFont> regularStream(new ExternalFont());
  if (!regularStream->load(entry->regularPath.c_str(), enableGlyphBitmapCache, static_cast<uint16_t>(entry->size))) {
    INX_SERIAL.printf("[FontManager] Failed to load regular: %s\n", entry->regularPath.c_str());
    return false;
  }

  entry->regularFont = new EpdFont(regularStream->getData());
  g_fontStorage.push_back(std::unique_ptr<EpdFont>(entry->regularFont));



  entry->boldFont = new EpdFont(nullptr);
  entry->italicFont = new EpdFont(nullptr);
  entry->boldItalic = new EpdFont(nullptr);
  g_fontStorage.emplace_back(entry->boldFont);
  g_fontStorage.emplace_back(entry->italicFont);
  g_fontStorage.emplace_back(entry->boldItalic);
  entry->cacheGlyphBitmaps = enableGlyphBitmapCache;
  entry->stylesAttempted = 1u << EpdFontFamily::REGULAR;

  entry->fontFamily = new EpdFontFamily(entry->regularFont, entry->boldFont, entry->italicFont, entry->boldItalic);
  entry->fontFamily->setStyleLoader(&FontManager::loadFontStyle, entry);
  g_fontFamilyStorage.push_back(std::unique_ptr<EpdFontFamily>(entry->fontFamily));

  entry->isLoaded = true;
  entry->lastUsed = millis();
  g_loadedFontCount++;

  renderer.insertStreamingFont(entry->id, std::move(regularStream), *(entry->fontFamily));

  INX_SERIAL.printf("[FontManager] Loaded font ID %d: %s %dpt (SD/PSRAM font, %s, on-demand glyphs)\n", fontId,
                entry->family.c_str(), entry->size, enableGlyphBitmapCache ? "cached" : "stream-only");

  return true;
}

void FontManager::loadFontStyle(void* context, const EpdFontFamily::Style style) {
  auto* entry = static_cast<SDFontEntry*>(context);
  if (!entry || !entry->isLoaded || !g_renderer || style == EpdFontFamily::REGULAR) return;
  const uint8_t bit = 1u << style;
  if (entry->stylesAttempted & bit) return;
  entry->stylesAttempted |= bit;
  const std::string& path = style == EpdFontFamily::BOLD ? entry->boldPath :
                            style == EpdFontFamily::ITALIC ? entry->italicPath : entry->boldItalicPath;
  if (path.empty()) return;
  auto stream = std::make_unique<ExternalFont>();
  if (!stream->load(path.c_str(), entry->cacheGlyphBitmaps, static_cast<uint16_t>(entry->size))) {
    INX_SERIAL.printf("[FontManager] Could not load requested style %u: %s\n", static_cast<unsigned>(style),
                      path.c_str());
    return;
  }
  g_renderer->addStreamingFontStyle(entry->id, style, std::move(stream));
}

bool FontManager::ensureReaderLayoutFonts(const int bodyFontId, GfxRenderer& renderer, const bool prewarm) {
  const int headerFontId = getNextFont(bodyFontId);



  int requiredIds[2] = {bodyFontId, headerFontId};
  int requiredCount = 0;

  for (int i = 0; i < 2; ++i) {
    bool seen = false;
    for (int j = 0; j < requiredCount; ++j) {
      if (requiredIds[j] == requiredIds[i]) {
        seen = true;
        break;
      }
    }
    if (!seen) {
      requiredIds[requiredCount++] = requiredIds[i];
    }
  }

  bool needsSdLoad = false;
  for (int i = 0; i < requiredCount; ++i) {
    const int id = requiredIds[i];
    if (id >= SD_FONT_START_ID && !isFontLoaded(id)) {
      needsSdLoad = true;
      break;
    }
  }

  for (int i = 0; i < requiredCount; ++i) {
    const int fontId = requiredIds[i];
    if (fontId >= SD_FONT_START_ID) {
      const bool cacheGlyphBitmaps = true;
      if (!loadFontFromSD(fontId, renderer, cacheGlyphBitmaps)) {
        return false;
      }
    } else if (!ensureFontReady(fontId, renderer)) {
      return false;
    }
  }
  if (prewarm) prewarmReaderGlyphs(bodyFontId, renderer);
  return true;
}

void FontManager::prewarmReaderGlyphs(const int bodyFontId, GfxRenderer& renderer) {
  static constexpr char kReaderGlyphSample[] =
      " AaBbCcDdEeFfGgHhIiJjKkLlMmNnOoPpQqRrSsTtUuVvWwXxYyZz"
      "0123456789.,;:!?()[]{}<>+-=*/_'\"%&@#$\\";
  const int ids[] = {bodyFontId, getNextFont(bodyFontId)};
  for (const int fontId : ids) {
    if (fontId < SD_FONT_START_ID) continue;
    SDFontEntry* entry = nullptr;
    for (auto& candidate : g_sdFonts) {
      if (candidate.id == fontId) {
        entry = &candidate;
        break;
      }
    }
    if (!entry || !entry->isLoaded || entry->readerGlyphsPrewarmed) continue;
    const unsigned long start = millis();
    size_t warmed = 0;
    const EpdFontFamily::Style styles[] = {EpdFontFamily::REGULAR, EpdFontFamily::BOLD};
    for (const EpdFontFamily::Style style : styles) {
      const EpdFontData* data = entry->fontFamily ? entry->fontFamily->getData(style) : nullptr;
      ExternalFont* stream = data ? renderer.findStreamingFont(data) : nullptr;
      if (stream) warmed += stream->prewarmAsciiGlyphs(kReaderGlyphSample);
    }
    if (warmed == 0) continue;
    entry->readerGlyphsPrewarmed = true;
    INX_SERIAL.printf("[FontManager] Prewarmed reader glyphs id=%d count=%u elapsed=%lu ms\n", fontId,
                      static_cast<unsigned>(warmed), millis() - start);
  }
}

/**
 * @brief Ensures a font is ready for use, loading it if necessary
 */
bool FontManager::ensureFontReady(int fontId, GfxRenderer& renderer) {
  if (fontId >= LIBRON_8_FONT_ID && fontId <= LIBRON_20_FONT_ID) {
    return true;
  }

  for (auto& entry : g_sdFonts) {
    if (entry.id == fontId) {
      if (!entry.isLoaded) {
        return loadFontFromSD(fontId, renderer);
      }
      updateFontLRU(fontId);
      return true;
    }
  }

  INX_SERIAL.printf("[FontManager] Font ID %d not found!\n", fontId);
  return false;
}

bool FontManager::ensureSystemFontReady(int fontId) {
  if (g_renderer == nullptr) {
    return false;
  }



  if (g_renderer->findFontFamily(fontId) != nullptr) {
    updateFontLRU(fontId);
    return true;
  }
  return ensureFontReady(fontId, *g_renderer);
}

int FontManager::findLanguageFontForCodepoint(const uint32_t codepoint, const int preferredPt,
                                              const EpdFontFamily::Style style, GfxRenderer& renderer,
                                              const char* preferredLanguageCode) {
  if (codepoint < 0x80 || codepoint == 0) return 0;
  if (!g_scannedForFonts) {
    (void)scanSDFonts("/fonts", false);
  }

  std::vector<SDFontEntry*> candidates;
  for (auto& entry : g_sdFonts) {
    if (entry.isLanguage && !entry.regularPath.empty()) candidates.push_back(&entry);
  }
  const std::string preferredFamily = preferredLanguageCode && preferredLanguageCode[0] != '\0'
                                          ? "lang/" + std::string(preferredLanguageCode)
                                          : std::string();
  std::sort(candidates.begin(), candidates.end(), [preferredPt, &preferredFamily](const SDFontEntry* a,
                                                                                    const SDFontEntry* b) {
    const bool aPreferred = !preferredFamily.empty() && a->family == preferredFamily;
    const bool bPreferred = !preferredFamily.empty() && b->family == preferredFamily;
    if (aPreferred != bPreferred) return aPreferred;
    const int aDistance = std::abs(a->size - preferredPt);
    const int bDistance = std::abs(b->size - preferredPt);
    if (aDistance != bDistance) return aDistance < bDistance;
    return a->family < b->family;
  });

  for (SDFontEntry* entry : candidates) {
    if (!entry->isLoaded && !loadFontFromSD(entry->id, renderer, true)) continue;
    const EpdFontFamily* family = renderer.findFontFamily(entry->id);
    if (!family) continue;
    const EpdFontData* data = family->getData(style);
    if (!data) continue;

    EpdGlyph glyph{};
    ExternalFont* stream = renderer.findStreamingFont(data);
    const bool found = stream ? stream->getGlyphMetadata(codepoint, glyph) : family->getGlyph(codepoint, style) != nullptr;
    if (found) {
      updateFontLRU(entry->id);
      return entry->id;
    }
  }
  return 0;
}

/**
 * @brief Unloads a font from memory
 */
bool FontManager::unloadFont(int fontId) {
  INX_SERIAL.printf("[FontManager] Unloading font ID: %d\n", fontId);

  for (auto& entry : g_sdFonts) {
    if (entry.id == fontId && entry.isLoaded) {
      if (g_renderer != nullptr) {
        g_renderer->removeFont(fontId);
      }

      cleanupFontData(&entry);
      g_loadedFontCount--;

      INX_SERIAL.printf("[FontManager] Font ID %d unloaded successfully\n", fontId);
      return true;
    }
  }

  return false;
}

void FontManager::withSdFontsReleasedForHeapIntensiveWork(const int readerBodyFontId, const std::function<void()>& fn) {
  bool hadSdLoaded = false;
  for (const auto& e : g_sdFonts) {
    if (e.isLoaded) {
      hadSdLoaded = true;
      break;
    }
  }
  if (!hadSdLoaded) {
    fn();
    return;
  }

  unloadAllSDFonts();
  fn();

  if (g_renderer != nullptr && readerBodyFontId >= SD_FONT_START_ID) {
    ensureReaderLayoutFonts(readerBodyFontId, *g_renderer);
  }
}

void FontManager::unloadAllSDFonts() {
  INX_SERIAL.println("[FontManager] Unloading all SD streaming fonts");

  if (g_renderer != nullptr) {
    for (auto& entry : g_sdFonts) {
      if (entry.isLoaded) {
        g_renderer->removeFont(entry.id);
      }
    }
    g_renderer->removeAllStreamingFonts();
  }

  g_fontFamilyStorage.clear();
  g_fontStorage.clear();

  for (auto& entry : g_sdFonts) {
    cleanupFontData(&entry);
  }

  g_loadedFontCount = 0;

  INX_SERIAL.println("[FontManager] All SD fonts unloaded");
}

/**
 * @brief Gets information about a specific font
 */
const FontManager::FontInfo* FontManager::getFontInfo(int fontId) {
  if (!g_scannedForFonts && fontId >= SD_FONT_START_ID) {
    (void)scanSDFonts("/fonts", false);
  }

  static FontInfo info;

  switch (fontId) {
    case LIBRON_8_FONT_ID:
      info = {"Libron 8", "Libron", fontId, 8, true};
      return &info;
    case LIBRON_10_FONT_ID:
      info = {"Libron 10", "Libron", fontId, 10, true};
      return &info;
    case LIBRON_12_FONT_ID:
      info = {"Libron 12", "Libron", fontId, 12, true};
      return &info;
    case LIBRON_14_FONT_ID:
      info = {"Libron 14", "Libron", fontId, 14, true};
      return &info;
    case LIBRON_16_FONT_ID:
      info = {"Libron 16", "Libron", fontId, 16, true};
      return &info;
    case LIBRON_18_FONT_ID:
      info = {"Libron 18", "Libron", fontId, 18, true};
      return &info;
    case LIBRON_20_FONT_ID:
      info = {"Libron 20", "Libron", fontId, 20, true};
      return &info;
    default:
      for (const auto& entry : g_sdFonts) {
        if (entry.id == fontId) {
          info = {entry.family + " " + std::to_string(entry.size), entry.family, fontId, entry.size, false};
          return &info;
        }
      }
      return nullptr;
  }
}

/**
 * @brief Gets all available fonts
 */
std::vector<FontManager::FontInfo> FontManager::getAllAvailableFonts() {
  if (!g_scannedForFonts) {
    (void)scanSDFonts("/fonts", false);
  }

  std::vector<FontInfo> fonts;

  fonts.push_back({"Libron 8", "Libron", LIBRON_8_FONT_ID, 8, true});
  fonts.push_back({"Libron 10", "Libron", LIBRON_10_FONT_ID, 10, true});
  fonts.push_back({"Libron 12", "Libron", LIBRON_12_FONT_ID, 12, true});
  fonts.push_back({"Libron 14", "Libron", LIBRON_14_FONT_ID, 14, true});
  fonts.push_back({"Libron 16", "Libron", LIBRON_16_FONT_ID, 16, true});
  fonts.push_back({"Libron 18", "Libron", LIBRON_18_FONT_ID, 18, true});
  fonts.push_back({"Libron 20", "Libron", LIBRON_20_FONT_ID, 20, true});

  for (const auto& entry : g_sdFonts) {
    if (!entry.isLanguage) {
      fonts.push_back({entry.family + " " + std::to_string(entry.size), entry.family, entry.id, entry.size, false});
    }
  }

  return fonts;
}

/**
 * @brief Gets all fonts belonging to a specific family
 */
std::vector<FontManager::FontInfo> FontManager::getFontsByFamily(const std::string& family) {
  if (!g_scannedForFonts && family != "Libron") {
    (void)scanSDFonts("/fonts", false);
  }

  std::vector<FontInfo> result;

  if (family == "Libron") {
    result.push_back({"Libron 8", "Libron", LIBRON_8_FONT_ID, 8, true});
    result.push_back({"Libron 10", "Libron", LIBRON_10_FONT_ID, 10, true});
    result.push_back({"Libron 12", "Libron", LIBRON_12_FONT_ID, 12, true});
    result.push_back({"Libron 14", "Libron", LIBRON_14_FONT_ID, 14, true});
    result.push_back({"Libron 16", "Libron", LIBRON_16_FONT_ID, 16, true});
    result.push_back({"Libron 18", "Libron", LIBRON_18_FONT_ID, 18, true});
    result.push_back({"Libron 20", "Libron", LIBRON_20_FONT_ID, 20, true});
  }

  for (const auto& entry : g_sdFonts) {
    if (!entry.isLanguage && entry.family == family) {
      result.push_back({entry.family + " " + std::to_string(entry.size), entry.family, entry.id, entry.size, false});
    }
  }

  std::sort(result.begin(), result.end(), [](const FontInfo& a, const FontInfo& b) { return a.size < b.size; });
  return result;
}

/**
 * @brief Gets all available font families
 */
std::vector<std::string> FontManager::getAllFamilies() {
  if (!g_scannedForFonts) {
    (void)scanSDFonts("/fonts", false);
  }

  std::vector<std::string> families;
  families.push_back("Libron");
  for (const auto& entry : g_sdFonts) {
    if (!entry.isLanguage && std::find(families.begin(), families.end(), entry.family) == families.end()) {
      families.push_back(entry.family);
    }
  }
  return families;
}

/**
 * @brief Checks if a specific font is loaded
 */
bool FontManager::isFontLoaded(int fontId) {
  if (fontId >= LIBRON_8_FONT_ID && fontId <= LIBRON_20_FONT_ID) {
    return true;
  }

  for (const auto& entry : g_sdFonts) {
    if (entry.id == fontId) {
      return entry.isLoaded;
    }
  }
  return false;
}

/**
 * @brief Prints font manager statistics to serial output
 */
void FontManager::printFontStats() {
  INX_SERIAL.println("=== Font Manager Stats ===");
  INX_SERIAL.printf("Built-in fonts: Libron\n");
  INX_SERIAL.printf("SD fonts discovered: %d\n", (int)g_sdFonts.size());

  int loadedCount = 0;
  for (const auto& entry : g_sdFonts) {
    if (entry.isLoaded) loadedCount++;
  }
  INX_SERIAL.printf("SD fonts loaded: %d (max: %d)\n", loadedCount, g_maxLoadedFonts);
  INX_SERIAL.printf("Permanent font storage size: %d fonts, %d families\n", (int)g_fontStorage.size(),
                (int)g_fontFamilyStorage.size());

  INX_SERIAL.println("\nSD Font Families:");
  for (const auto& entry : g_sdFonts) {
    INX_SERIAL.printf("  %s%s: %dpt %s\n", entry.isLanguage ? "[language] " : "", entry.family.c_str(), entry.size,
                      entry.isLoaded ? "(loaded)" : "");
  }
  INX_SERIAL.println("========================");
}

/**
 * @brief Gets font ID for a specific family and size
 */
int FontManager::getFontId(const std::string& family, int size) {
  if (family == "Libron") {
    switch (size) {
      case 8:
        return LIBRON_8_FONT_ID;
      case 10:
        return LIBRON_10_FONT_ID;
      case 12:
        return LIBRON_12_FONT_ID;
      case 14:
        return LIBRON_14_FONT_ID;
      case 16:
        return LIBRON_16_FONT_ID;
      case 18:
        return LIBRON_18_FONT_ID;
      case 20:
        return LIBRON_20_FONT_ID;
      default:
        return LIBRON_12_FONT_ID;
    }
  }
  for (const auto& entry : g_sdFonts) {
    if (!entry.isLanguage && entry.family == family && entry.size == size) {
      return entry.id;
    }
  }

  return LIBRON_14_FONT_ID;
}

int FontManager::getMaxFontId(int currentFontId) {
  if (currentFontId >= LIBRON_8_FONT_ID && currentFontId <= LIBRON_20_FONT_ID) {
    return LIBRON_20_FONT_ID;
  }
  for (const auto& entry : g_sdFonts) {
    if (entry.id == currentFontId) {
      int bestId = entry.id;
      int bestSize = entry.size;
      for (const auto& e : g_sdFonts) {
        if (e.family == entry.family && e.size > bestSize) {
          bestSize = e.size;
          bestId = e.id;
        }
      }
      return bestId;
    }
  }
  return currentFontId;
}

void FontManager::rebuildSdReaderFamilyList() {
  std::set<std::string> uniq;
  for (const auto& e : g_sdFonts) {
    uniq.insert(e.family);
  }

  std::vector<std::string> ordered;
  ordered.reserve(uniq.size());
  for (const std::string& family : g_sdFamiliesSorted) {
    if (uniq.erase(family) > 0) {
      ordered.push_back(family);
    }
  }
  ordered.insert(ordered.end(), uniq.begin(), uniq.end());
  g_sdFamiliesSorted = std::move(ordered);
}

uint32_t FontManager::readerFontFamilyOptionCount() {
  if (!g_scannedForFonts) {
    (void)scanSDFonts("/fonts", false);
  }
  return 1u + static_cast<uint32_t>(g_sdFamiliesSorted.size());
}

std::vector<std::string> FontManager::readerFontFamilyEnumLabels() {
  if (!g_scannedForFonts) {
    (void)scanSDFonts("/fonts", false);
  }
  std::vector<std::string> out;
  out.push_back("Libron");
  out.insert(out.end(), g_sdFamiliesSorted.begin(), g_sdFamiliesSorted.end());
  return out;
}

std::string FontManager::readerFontFamilyLabel(uint8_t slot) {
  if (!g_scannedForFonts && slot >= 1u) {
    (void)scanSDFonts("/fonts", false);
  }
  if (slot == 0) {
    return "Libron";
  }
  const size_t idx = static_cast<size_t>(slot) - 1u;
  if (idx < g_sdFamiliesSorted.size()) {
    return g_sdFamiliesSorted[idx];
  }
  return "Libron";
}

void FontManager::clampReaderFontFamilySlot(uint8_t& slot) {
  if (!g_scannedForFonts) {
    if (static_cast<uint32_t>(slot) < 1u) {
      return;
    }
    return;
  }
  const uint32_t n = readerFontFamilyOptionCount();
  if (static_cast<uint32_t>(slot) >= n) {
    slot = 0;
  }
}

bool FontManager::isOutlineFontFamily(const std::string& family) {
  if (!g_scannedForFonts) {
    (void)scanSDFonts("/fonts", false);
  }
  for (const auto& entry : g_sdFonts) {
    if (entry.family != family) {
      continue;
    }
    if (isOutlineFontFile(entry.regularPath) || isOutlineFontFile(entry.boldPath) ||
        isOutlineFontFile(entry.italicPath) || isOutlineFontFile(entry.boldItalicPath)) {
      return true;
    }
  }
  return false;
}

bool FontManager::isOutlineFontFamilySlot(const uint8_t slot) {
  if (slot == 0) {
    return false;
  }
  return isOutlineFontFamily(readerFontFamilyLabel(slot));
}

int FontManager::pointSizeForLegacyReaderSize(const uint8_t sizeIndex) {
  const size_t index = std::min<size_t>(sizeIndex, sizeof(kLegacyReaderPointSizes) / sizeof(kLegacyReaderPointSizes[0]) - 1);
  return kLegacyReaderPointSizes[index];
}

uint8_t FontManager::legacyReaderSizeForPointSize(const int pointSize) {
  int bestIndex = 0;
  int bestDistance = INT_MAX;
  for (size_t i = 0; i < sizeof(kLegacyReaderPointSizes) / sizeof(kLegacyReaderPointSizes[0]); ++i) {
    const int distance = std::abs(pointSize - kLegacyReaderPointSizes[i]);
    if (distance < bestDistance) {
      bestDistance = distance;
      bestIndex = static_cast<int>(i);
    }
  }
  return static_cast<uint8_t>(bestIndex);
}

int FontManager::getFontIdNearestPointSize(const std::string& family, int preferredPt) {
  if (!g_scannedForFonts && family != "Libron") {
    (void)scanSDFonts("/fonts", false);
  }
  int smallestGeId = -1;
  int smallestGeSize = INT_MAX;
  int largestLtId = -1;
  int largestLtSize = -1;
  bool any = false;
  for (const auto& e : g_sdFonts) {
    if (e.family != family) {
      continue;
    }
    any = true;
    if (e.size == preferredPt) {
      return e.id;
    }
    if (e.size > preferredPt && e.size < smallestGeSize) {
      smallestGeSize = e.size;
      smallestGeId = e.id;
    }
    if (e.size < preferredPt && e.size > largestLtSize) {
      largestLtSize = e.size;
      largestLtId = e.id;
    }
  }
  if (!any) {
    return LIBRON_14_FONT_ID;
  }
  if (smallestGeId >= 0) {
    return smallestGeId;
  }
  if (largestLtId >= 0) {
    return largestLtId;
  }
  return LIBRON_14_FONT_ID;
}

int FontManager::getFontIdAtOrBelowPointSize(const std::string& family, const int preferredPt) {
  if (family == "Libron") {
    static constexpr int kSizes[] = {8, 10, 12, 14, 16, 18, 20};
    static constexpr int kIds[] = {LIBRON_8_FONT_ID, LIBRON_10_FONT_ID, LIBRON_12_FONT_ID,
                                    LIBRON_14_FONT_ID, LIBRON_16_FONT_ID, LIBRON_18_FONT_ID,
                                    LIBRON_20_FONT_ID};
    int best = 0;
    for (size_t i = 0; i < sizeof(kSizes) / sizeof(kSizes[0]); ++i) {
      if (kSizes[i] <= preferredPt && kSizes[i] >= kSizes[best]) {
        best = static_cast<int>(i);
      }
    }
    return kIds[best];
  }

  if (!g_scannedForFonts) {
    (void)scanSDFonts("/fonts", false);
  }

  int bestId = -1;
  int bestSize = -1;
  for (const auto& entry : g_sdFonts) {
    if (entry.family == family && entry.size <= preferredPt && entry.size > bestSize) {
      bestSize = entry.size;
      bestId = entry.id;
    }
  }
  return bestId >= 0 ? bestId : getFontIdNearestPointSize(family, preferredPt);
}

int FontManager::getDropCapFontId(const int bodyFontId, const uint8_t lineCount) {
  const FontInfo* bodyInfo = getFontInfo(bodyFontId);
  if (!bodyInfo || bodyInfo->isBuiltin) {
    return getMaxFontId(bodyFontId);
  }

  const int lines = std::max(1, static_cast<int>(lineCount));
  const int targetPt = std::clamp(bodyInfo->size * lines, static_cast<int>(OUTLINE_FONT_MIN_POINT_SIZE),
                                  static_cast<int>(OUTLINE_FONT_MAX_POINT_SIZE));
  return getFontIdNearestPointSize(bodyInfo->family, targetPt);
}
