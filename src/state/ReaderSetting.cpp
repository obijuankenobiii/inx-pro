/**
 * @file ReaderSetting.cpp
 * @brief Definitions for ReaderSetting.
 */

#include "state/ReaderSetting.h"

#include "state/SystemSetting.h"

#ifndef INX_SIMULATOR_WEB_ONLY
#include <GfxRenderer.h>
#include <HalDisplay.h>
#endif
#include <HardwareSerial.h>
#include <SDCardManager.h>
#include <Serialization.h>

#include <cstring>
#include <algorithm>
#include <cstdlib>
#include <string>

#ifndef INX_SIMULATOR_WEB_ONLY
#include "system/FontManager.h"
#include "system/Fonts.h"
#endif

void readAndValidate(FsFile& file, uint8_t& member, uint8_t maxValue);

ReaderSetting ReaderSetting::instance;

namespace {
constexpr uint8_t READER_SETTINGS_LEGACY_VERSION = 1;
constexpr uint8_t READER_SETTINGS_VERSION_2 = 2;
constexpr uint8_t READER_SETTINGS_VERSION_2_COUNT = 38;
constexpr uint8_t READER_SETTINGS_VERSION_3 = 3;
constexpr uint8_t READER_SETTINGS_VERSION_3_COUNT = 50;
constexpr uint8_t READER_SETTINGS_VERSION_4 = 4;
constexpr uint8_t READER_SETTINGS_VERSION_4_COUNT = 62;
constexpr uint8_t READER_SETTINGS_VERSION_5 = 5;
constexpr uint8_t READER_SETTINGS_VERSION_5_COUNT = 80;
constexpr uint8_t READER_SETTINGS_VERSION_6 = 6;
constexpr uint8_t READER_SETTINGS_VERSION_6_COUNT = 98;
constexpr uint8_t READER_SETTINGS_VERSION_7 = 7;
constexpr uint8_t READER_SETTINGS_VERSION_7_COUNT = 74;
constexpr uint8_t READER_SETTINGS_VERSION_8 = 8;
constexpr uint8_t READER_SETTINGS_VERSION_8_COUNT = 75;
constexpr uint8_t READER_SETTINGS_VERSION_9 = 9;
constexpr uint8_t READER_SETTINGS_VERSION_9_COUNT = 76;
constexpr uint8_t READER_SETTINGS_VERSION_10 = 10;
constexpr uint8_t READER_SETTINGS_VERSION_10_COUNT = 77;
constexpr uint8_t READER_SETTINGS_VERSION_11 = 11;
constexpr uint8_t READER_SETTINGS_VERSION_11_COUNT = 78;
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
constexpr uint8_t READER_SETTINGS_VERSION_12 = 12;
constexpr uint8_t READER_SETTINGS_VERSION_12_COUNT = 79;
constexpr uint8_t READER_SETTINGS_VERSION_14 = 14;
constexpr uint8_t READER_SETTINGS_VERSION_14_COUNT = 83;
constexpr uint8_t READER_SETTINGS_VERSION_13 = 13;
constexpr uint8_t READER_SETTINGS_VERSION_13_COUNT = 80;
constexpr uint8_t READER_SETTINGS_VERSION_15 = 15;
constexpr uint8_t READER_SETTINGS_VERSION_15_COUNT = 83;
constexpr uint8_t READER_SETTINGS_VERSION_16 = 16;
constexpr uint8_t READER_SETTINGS_VERSION_16_COUNT = 82;
#else
constexpr uint8_t READER_SETTINGS_VERSION_12 = 12;
constexpr uint8_t READER_SETTINGS_VERSION_12_COUNT = 78;
constexpr uint8_t READER_SETTINGS_VERSION_13 = 13;
constexpr uint8_t READER_SETTINGS_VERSION_13_COUNT = 77;
constexpr uint8_t READER_SETTINGS_VERSION_14 = 14;
constexpr uint8_t READER_SETTINGS_VERSION_14_COUNT = 78;
#endif
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
constexpr uint8_t READER_SETTINGS_VERSION_17 = 17;
constexpr uint8_t READER_SETTINGS_VERSION_17_COUNT = 83;
constexpr uint8_t READER_SETTINGS_VERSION_18 = 18;
constexpr uint8_t READER_SETTINGS_VERSION_18_COUNT = 84;
constexpr uint8_t READER_SETTINGS_VERSION_19 = 19;
constexpr uint8_t READER_SETTINGS_VERSION_19_COUNT = 85;
constexpr uint8_t READER_SETTINGS_VERSION_20 = 20;
constexpr uint8_t READER_SETTINGS_VERSION_20_COUNT = 87;
constexpr uint8_t READER_SETTINGS_FILE_VERSION = READER_SETTINGS_VERSION_20;
constexpr uint8_t READER_SETTINGS_COUNT = READER_SETTINGS_VERSION_20_COUNT;
#else
constexpr uint8_t READER_SETTINGS_FILE_VERSION = READER_SETTINGS_VERSION_14;
constexpr uint8_t READER_SETTINGS_COUNT = READER_SETTINGS_VERSION_14_COUNT;
#endif
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
constexpr uint8_t READER_SETTINGS_HIDE_WATERMARK_VERSION = READER_SETTINGS_VERSION_17;
#else
constexpr uint8_t READER_SETTINGS_HIDE_WATERMARK_VERSION = READER_SETTINGS_VERSION_14;
#endif
constexpr uint8_t READER_SETTINGS_LEGACY_COUNT = 35;
constexpr char READER_SETTINGS_FILE[] = "/.system/reader_settings.bin";
constexpr char READER_FONT_FAMILY_FILE[] = "/.system/reader_font_family.txt";
constexpr uint32_t FNV1A_OFFSET = 2166136261UL;
constexpr uint32_t FNV1A_PRIME = 16777619UL;

void hashBytes(uint32_t& hash, const void* data, const size_t len) {
  const auto* bytes = static_cast<const uint8_t*>(data);
  for (size_t i = 0; i < len; ++i) {
    hash ^= bytes[i];
    hash *= FNV1A_PRIME;
  }
}

template <typename T>
void hashPod(uint32_t& hash, const T& value) {
  hashBytes(hash, &value, sizeof(T));
}

void hashString(uint32_t& hash, const char* value) {
  const uint32_t len = value == nullptr ? 0 : static_cast<uint32_t>(strlen(value));
  hashPod(hash, len);
  if (len > 0) {
    hashBytes(hash, value, len);
  }
}

bool hashFile(const char* path, uint32_t& hash) {
  FsFile file;
  if (!SdMan.openFileForRead("CPR", path, file)) {
    return false;
  }
  hash = FNV1A_OFFSET;
  uint8_t buffer[64];
  while (file.available()) {
    const int n = file.read(buffer, sizeof(buffer));
    if (n <= 0) {
      break;
    }
    hashBytes(hash, buffer, static_cast<size_t>(n));
  }
  file.close();
  return true;
}

struct PersistedReaderFont {
  std::string family;
  int pointSize = 0;
};

PersistedReaderFont loadReaderFontSelection() {
  FsFile file;
  if (!SdMan.openFileForRead("CPR", READER_FONT_FAMILY_FILE, file)) {
    return {};
  }
  char value[96] = {0};
  const int count = file.read(reinterpret_cast<uint8_t*>(value), sizeof(value) - 1);
  file.close();
  if (count <= 0) {
    return {};
  }
  value[count] = '\0';
  PersistedReaderFont result;
  result.family = value;
  const char* separator = strchr(value, '\n');
  if (separator != nullptr) {
    result.family.assign(value, static_cast<size_t>(separator - value));
    result.pointSize = atoi(separator + 1);
  }
  return result;
}

void saveReaderFontSelection(const std::string& family, const uint8_t pointSize) {
  FsFile file;
  if (!SdMan.openFileForWrite("CPR", READER_FONT_FAMILY_FILE, file)) {
    return;
  }
  const std::string value = family + "\n" + std::to_string(pointSize);
  file.write(reinterpret_cast<const uint8_t*>(value.c_str()), value.size());
  file.close();
}

uint32_t readerSettingsHash(const ReaderSetting& settings, const uint8_t fontFamilyToSave) {
  uint32_t hash = FNV1A_OFFSET;
  hashPod(hash, READER_SETTINGS_FILE_VERSION);
  hashPod(hash, READER_SETTINGS_COUNT);
  hashPod(hash, settings.statusBar);
  hashPod(hash, settings.statusBarLeft);
  hashPod(hash, settings.statusBarMiddle);
  hashPod(hash, settings.statusBarRight);
  hashPod(hash, settings.statusBarFullStyle);
  hashPod(hash, settings.extraParagraphSpacing);
  hashPod(hash, settings.textAntiAliasing);
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
  hashPod(hash, settings.textAaAnimation);
  hashPod(hash, settings.textAaAnimationSpeed);
#endif
  hashString(hash, settings.dictionaryFolder);
  hashPod(hash, settings.btnPowerShortAction);
  hashPod(hash, settings.orientation);
  hashPod(hash, fontFamilyToSave);
  hashPod(hash, settings.fontSize);
  hashPod(hash, settings.fontWeight);
  hashPod(hash, settings.lineHeight);
  hashPod(hash, settings.textSpace);
  hashPod(hash, settings.paragraphAlignment);
  hashPod(hash, settings.paragraphCssIndentEnabled);
  hashPod(hash, settings.refreshFrequency);
  hashPod(hash, settings.hyphenationEnabled);
  hashPod(hash, settings.bionicReadingEnabled);
  hashPod(hash, settings.hideWatermark);
  hashPod(hash, settings.marginTop);
  hashPod(hash, settings.marginLeft);
  hashPod(hash, settings.marginRight);
  hashPod(hash, settings.marginBottom);
  hashPod(hash, settings.pageAutoTurnSeconds);
  hashPod(hash, settings.readerImageGrayscale);
  hashPod(hash, settings.readerSmartRefreshOnImages);
  hashPod(hash, settings.longPressChapterSkip);
  hashPod(hash, settings.readingGuideLinesEnabled);
  hashPod(hash, settings.quickActionsMask);
  hashPod(hash, settings.dailyReadingGoalMinutes);
  hashPod(hash, settings.btnLeftAction);
  hashPod(hash, settings.btnRightAction);
  hashPod(hash, settings.btnLeftLongAction);
  hashPod(hash, settings.btnRightLongAction);
  hashPod(hash, settings.pageTurnMode);
  hashPod(hash, settings.disableLightControl);
  hashPod(hash, settings.doubleTapAction);
  hashString(hash, settings.defaultLanguageCode);
  for (int i = 0; i < ReaderSetting::TAP_ZONE_STORAGE_COUNT; ++i) hashPod(hash, settings.tapZoneActions[i]);
  for (int i = 0; i < ReaderSetting::TAP_ZONE_STORAGE_COUNT; ++i) hashPod(hash, settings.doubleTapZoneActions[i]);
  for (int i = 0; i < ReaderSetting::SWIPE_ZONE_COUNT; ++i) hashPod(hash, settings.swipeUpZoneActions[i]);
  for (int i = 0; i < ReaderSetting::SWIPE_ZONE_COUNT; ++i) hashPod(hash, settings.swipeDownZoneActions[i]);
  for (int i = 0; i < ReaderSetting::SWIPE_ZONE_COUNT; ++i) hashPod(hash, settings.swipeLeftZoneActions[i]);
  for (int i = 0; i < ReaderSetting::SWIPE_ZONE_COUNT; ++i) hashPod(hash, settings.swipeRightZoneActions[i]);
  hashPod(hash, settings.disableHighlight);
  hashPod(hash, settings.disableSwipeHighlight);
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
  hashPod(hash, settings.btnAiAction);
  hashPod(hash, settings.btnSideAction);
  hashPod(hash, settings.hapticPageTurns);
  hashPod(hash, settings.hapticNewChapters);
  hashPod(hash, settings.hapticLookupMode);
  hashPod(hash, settings.btnSideUpAction);
  hashPod(hash, settings.btnSideDownAction);
#endif
  return hash;
}
}

/**
 * @brief Saves all reader settings to file
 * @return true if save successful, false otherwise
 */
bool ReaderSetting::saveToFile() const {
  uint8_t fontFamilyToSave = fontFamily;
#ifndef INX_SIMULATOR_WEB_ONLY
  FontManager::clampReaderFontFamilySlot(fontFamilyToSave);
  if (fontFamilyToSave != fontFamily) {
    const_cast<ReaderSetting*>(this)->fontFamily = fontFamilyToSave;
  }
  ReaderSetting* mutableSettings = const_cast<ReaderSetting*>(this);
  if (FontManager::isOutlineFontFamilySlot(fontFamilyToSave)) {
    if (mutableSettings->fontSize < FontManager::OUTLINE_FONT_MIN_POINT_SIZE ||
        mutableSettings->fontSize > FontManager::OUTLINE_FONT_MAX_POINT_SIZE) {
      mutableSettings->fontSize = static_cast<uint8_t>(
          FontManager::pointSizeForLegacyReaderSize(mutableSettings->fontSize));
    }
  } else if (mutableSettings->fontSize >= SystemSetting::FONT_SIZE_COUNT) {
    mutableSettings->fontSize = FontManager::legacyReaderSizeForPointSize(mutableSettings->fontSize);
  }
#endif

#ifndef INX_SIMULATOR_WEB_ONLY
  saveReaderFontSelection(FontManager::readerFontFamilyLabel(fontFamilyToSave), fontSize);
#endif

  const uint32_t currentHash = readerSettingsHash(*this, fontFamilyToSave);
  uint32_t storedHash = 0;
  if (hashFile(READER_SETTINGS_FILE, storedHash) && storedHash == currentHash) {
    return true;
  }

  SdMan.mkdir("/.system");

  FsFile outputFile;
  if (!SdMan.openFileForWrite("CPR", READER_SETTINGS_FILE, outputFile)) {
    return false;
  }

  serialization::writePod(outputFile, READER_SETTINGS_FILE_VERSION);
  serialization::writePod(outputFile, READER_SETTINGS_COUNT);
  serialization::writePod(outputFile, statusBar);
  serialization::writePod(outputFile, statusBarLeft);
  serialization::writePod(outputFile, statusBarMiddle);
  serialization::writePod(outputFile, statusBarRight);
  serialization::writePod(outputFile, statusBarFullStyle);
  serialization::writePod(outputFile, extraParagraphSpacing);
  serialization::writePod(outputFile, textAntiAliasing);
  serialization::writeString(outputFile, std::string(dictionaryFolder));
  serialization::writePod(outputFile, btnPowerShortAction);
  serialization::writePod(outputFile, orientation);
  serialization::writePod(outputFile, fontFamilyToSave);
  serialization::writePod(outputFile, fontSize);
  serialization::writePod(outputFile, lineHeight);
  serialization::writePod(outputFile, textSpace);
  serialization::writePod(outputFile, paragraphAlignment);
  serialization::writePod(outputFile, paragraphCssIndentEnabled);
  serialization::writePod(outputFile, refreshFrequency);
  serialization::writePod(outputFile, hyphenationEnabled);
  serialization::writePod(outputFile, bionicReadingEnabled);
  serialization::writePod(outputFile, hideWatermark);
  serialization::writePod(outputFile, marginTop);
  serialization::writePod(outputFile, marginLeft);
  serialization::writePod(outputFile, marginRight);
  serialization::writePod(outputFile, marginBottom);
  serialization::writePod(outputFile, pageAutoTurnSeconds);
  serialization::writePod(outputFile, readerImageGrayscale);
  serialization::writePod(outputFile, readerSmartRefreshOnImages);
  serialization::writePod(outputFile, longPressChapterSkip);
  serialization::writePod(outputFile, readingGuideLinesEnabled);
  serialization::writePod(outputFile, quickActionsMask);
  serialization::writePod(outputFile, dailyReadingGoalMinutes);
  serialization::writePod(outputFile, btnLeftAction);
  serialization::writePod(outputFile, btnRightAction);
  serialization::writePod(outputFile, btnLeftLongAction);
  serialization::writePod(outputFile, btnRightLongAction);
  serialization::writePod(outputFile, pageTurnMode);
  serialization::writePod(outputFile, disableLightControl);
  serialization::writePod(outputFile, doubleTapAction);
  serialization::writeString(outputFile, std::string(defaultLanguageCode));
  for (int i = 0; i < ReaderSetting::TAP_ZONE_STORAGE_COUNT; ++i) serialization::writePod(outputFile, tapZoneActions[i]);
  for (int i = 0; i < ReaderSetting::TAP_ZONE_STORAGE_COUNT; ++i) {
    serialization::writePod(outputFile, doubleTapZoneActions[i]);
  }
  for (int i = 0; i < ReaderSetting::SWIPE_ZONE_COUNT; ++i) serialization::writePod(outputFile, swipeUpZoneActions[i]);
  for (int i = 0; i < ReaderSetting::SWIPE_ZONE_COUNT; ++i) {
    serialization::writePod(outputFile, swipeDownZoneActions[i]);
  }
  for (int i = 0; i < ReaderSetting::SWIPE_ZONE_COUNT; ++i) serialization::writePod(outputFile, swipeLeftZoneActions[i]);
  for (int i = 0; i < ReaderSetting::SWIPE_ZONE_COUNT; ++i) {
    serialization::writePod(outputFile, swipeRightZoneActions[i]);
  }
  serialization::writePod(outputFile, disableHighlight);
  serialization::writePod(outputFile, disableSwipeHighlight);
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
  serialization::writePod(outputFile, btnAiAction);
  serialization::writePod(outputFile, btnSideAction);
  serialization::writePod(outputFile, hapticPageTurns);
  serialization::writePod(outputFile, hapticNewChapters);
  serialization::writePod(outputFile, hapticLookupMode);
#endif
  serialization::writePod(outputFile, fontWeight);
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
  serialization::writePod(outputFile, textAaAnimation);
  serialization::writePod(outputFile, textAaAnimationSpeed);
  serialization::writePod(outputFile, btnSideUpAction);
  serialization::writePod(outputFile, btnSideDownAction);
#endif

  outputFile.close();

  INX_SERIAL.printf("[%lu] [CPR] Reader settings saved to file (version %u)\n", millis(), READER_SETTINGS_FILE_VERSION);
  return true;
}

/**
 * @brief Loads all reader settings from file
 * @return true if load successful, false otherwise
 */
bool ReaderSetting::loadFromFile() {
  FsFile inputFile;

  if (!SdMan.openFileForRead("CPR", READER_SETTINGS_FILE, inputFile)) {
    saveToFile();
    return false;
  }

  uint8_t version;
  serialization::readPod(inputFile, version);

  if (version < READER_SETTINGS_LEGACY_VERSION || version > READER_SETTINGS_FILE_VERSION) {
    INX_SERIAL.printf("[%lu] [CPR] Deserialization failed: Unsupported version %u (expected %u or %u)\n", millis(),
                      version, READER_SETTINGS_LEGACY_VERSION, READER_SETTINGS_FILE_VERSION);
    inputFile.close();
    SdMan.remove(READER_SETTINGS_FILE);
    saveToFile();
    return false;
  }

  uint8_t fileSettingsCount = 0;
  serialization::readPod(inputFile, fileSettingsCount);
  uint8_t expectedSettingsCount = READER_SETTINGS_COUNT;
  if (version == READER_SETTINGS_LEGACY_VERSION) expectedSettingsCount = READER_SETTINGS_LEGACY_COUNT;
  else if (version == READER_SETTINGS_VERSION_2) expectedSettingsCount = READER_SETTINGS_VERSION_2_COUNT;
  else if (version == READER_SETTINGS_VERSION_3) expectedSettingsCount = READER_SETTINGS_VERSION_3_COUNT;
  else if (version == READER_SETTINGS_VERSION_4) expectedSettingsCount = READER_SETTINGS_VERSION_4_COUNT;
  else if (version == READER_SETTINGS_VERSION_5) expectedSettingsCount = READER_SETTINGS_VERSION_5_COUNT;
  else if (version == READER_SETTINGS_VERSION_6) expectedSettingsCount = READER_SETTINGS_VERSION_6_COUNT;
  else if (version == READER_SETTINGS_VERSION_7) expectedSettingsCount = READER_SETTINGS_VERSION_7_COUNT;
  else if (version == READER_SETTINGS_VERSION_8) expectedSettingsCount = READER_SETTINGS_VERSION_8_COUNT;
  else if (version == READER_SETTINGS_VERSION_9) expectedSettingsCount = READER_SETTINGS_VERSION_9_COUNT;
  else if (version == READER_SETTINGS_VERSION_10) expectedSettingsCount = READER_SETTINGS_VERSION_10_COUNT;
  else if (version == READER_SETTINGS_VERSION_11) expectedSettingsCount = READER_SETTINGS_VERSION_11_COUNT;
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
  else if (version == READER_SETTINGS_VERSION_17)
    expectedSettingsCount = READER_SETTINGS_VERSION_17_COUNT;
  else if (version == READER_SETTINGS_VERSION_18) expectedSettingsCount = READER_SETTINGS_VERSION_18_COUNT;
  else if (version == READER_SETTINGS_VERSION_19) expectedSettingsCount = READER_SETTINGS_VERSION_19_COUNT;
  else if (version == READER_SETTINGS_VERSION_12) expectedSettingsCount = READER_SETTINGS_VERSION_12_COUNT;
  else if (version == READER_SETTINGS_VERSION_13) expectedSettingsCount = READER_SETTINGS_VERSION_13_COUNT;
  else if (version == READER_SETTINGS_VERSION_14) expectedSettingsCount = READER_SETTINGS_VERSION_14_COUNT;
  else if (version == READER_SETTINGS_VERSION_15) expectedSettingsCount = READER_SETTINGS_VERSION_15_COUNT;
  else if (version == READER_SETTINGS_VERSION_16) expectedSettingsCount = READER_SETTINGS_VERSION_16_COUNT;
#else
  else if (version == READER_SETTINGS_VERSION_12) expectedSettingsCount = READER_SETTINGS_VERSION_12_COUNT;
  else if (version == READER_SETTINGS_VERSION_13) expectedSettingsCount = READER_SETTINGS_VERSION_13_COUNT;
  else if (version == READER_SETTINGS_VERSION_14) expectedSettingsCount = READER_SETTINGS_VERSION_14_COUNT;
#endif
#if FREEINK_DEVICE_METALIO_EINK4_PLUS

#endif
  if (fileSettingsCount != expectedSettingsCount) {
    INX_SERIAL.printf("[%lu] [CPR] Deserialization failed: Expected %u settings, found %u\n", millis(),
                      expectedSettingsCount, fileSettingsCount);
    inputFile.close();
    SdMan.remove(READER_SETTINGS_FILE);
    saveToFile();
    return false;
  }
  uint8_t settingsRead = 0;

  disableHighlight = 0;
  disableSwipeHighlight = 0;
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
  btnAiAction = SystemSetting::BTN_ACTION_NONE;
  btnSideAction = SystemSetting::BTN_ACTION_NONE;
  btnSideUpAction = SystemSetting::BTN_ACTION_PAGE_PREVIOUS;
  btnSideDownAction = SystemSetting::BTN_ACTION_PAGE_NEXT;
  textAaAnimation = 0;
  textAaAnimationSpeed = TEXT_AA_ANIMATION_SPEED_NORMAL;
#endif

  do {
    readAndValidate(inputFile, statusBar, SystemSetting::STATUS_BAR_MODE_COUNT);
    if (++settingsRead >= fileSettingsCount) break;

    readAndValidate(inputFile, statusBarLeft, SystemSetting::STATUS_BAR_ITEM_COUNT);
    if (++settingsRead >= fileSettingsCount) break;

    readAndValidate(inputFile, statusBarMiddle, SystemSetting::STATUS_BAR_ITEM_COUNT);
    if (++settingsRead >= fileSettingsCount) break;

    readAndValidate(inputFile, statusBarRight, SystemSetting::STATUS_BAR_ITEM_COUNT);
    if (++settingsRead >= fileSettingsCount) break;

    readAndValidate(inputFile, statusBarFullStyle, SystemSetting::STATUS_BAR_ITEM_COUNT);
    if (++settingsRead >= fileSettingsCount) break;

    serialization::readPod(inputFile, extraParagraphSpacing);
    if (++settingsRead >= fileSettingsCount) break;

    serialization::readPod(inputFile, textAntiAliasing);
    if (++settingsRead >= fileSettingsCount) break;

    {
      std::string dictFolderStr;
      serialization::readString(inputFile, dictFolderStr);
      strncpy(dictionaryFolder, dictFolderStr.c_str(), sizeof(dictionaryFolder) - 1);
      dictionaryFolder[sizeof(dictionaryFolder) - 1] = '\0';
    }
    if (++settingsRead >= fileSettingsCount) break;

    readAndValidate(inputFile, btnPowerShortAction, SystemSetting::READER_BUTTON_ACTION_COUNT);
    if (++settingsRead >= fileSettingsCount) break;

    readAndValidate(inputFile, orientation, SystemSetting::ORIENTATION_COUNT);
    if (++settingsRead >= fileSettingsCount) break;

    {
      uint8_t rawFontFamily = 0;
      serialization::readPod(inputFile, rawFontFamily);
      fontFamily = rawFontFamily;
#ifndef INX_SIMULATOR_WEB_ONLY
      FontManager::clampReaderFontFamilySlot(fontFamily);
#endif
    }
    if (++settingsRead >= fileSettingsCount) break;

    serialization::readPod(inputFile, fontSize);
#ifndef INX_SIMULATOR_WEB_ONLY
    if (FontManager::isOutlineFontFamilySlot(fontFamily)) {
      if (fontSize < FontManager::OUTLINE_FONT_MIN_POINT_SIZE ||
          fontSize > FontManager::OUTLINE_FONT_MAX_POINT_SIZE) {
        fontSize = static_cast<uint8_t>(FontManager::pointSizeForLegacyReaderSize(fontSize));
      }
    } else if (fontSize >= SystemSetting::FONT_SIZE_COUNT) {



      fontSize = FontManager::legacyReaderSizeForPointSize(fontSize);
    }
#else
    if (fontSize >= SystemSetting::FONT_SIZE_COUNT) fontSize = SystemSetting::SMALL;
#endif
    if (++settingsRead >= fileSettingsCount) break;

    serialization::readPod(inputFile, lineHeight);
    if (lineHeight < 10 || lineHeight > 200) lineHeight = 100;
    if (++settingsRead >= fileSettingsCount) break;

    serialization::readPod(inputFile, textSpace);
    if (textSpace < 10 || textSpace > 200) textSpace = 100;
    if (++settingsRead >= fileSettingsCount) break;

    readAndValidate(inputFile, paragraphAlignment, SystemSetting::PARAGRAPH_ALIGNMENT_COUNT);
    if (++settingsRead >= fileSettingsCount) break;

    serialization::readPod(inputFile, paragraphCssIndentEnabled);
    if (paragraphCssIndentEnabled > 1) paragraphCssIndentEnabled = 1;
    if (++settingsRead >= fileSettingsCount) break;

    readAndValidate(inputFile, refreshFrequency, SystemSetting::REFRESH_FREQUENCY_COUNT);
    if (++settingsRead >= fileSettingsCount) break;

    serialization::readPod(inputFile, hyphenationEnabled);
    if (++settingsRead >= fileSettingsCount) break;

    serialization::readPod(inputFile, bionicReadingEnabled);
    if (bionicReadingEnabled > 1) bionicReadingEnabled = 0;
    if (++settingsRead >= fileSettingsCount) break;

    if (version >= READER_SETTINGS_HIDE_WATERMARK_VERSION) {
      serialization::readPod(inputFile, hideWatermark);
      if (hideWatermark > 1) hideWatermark = 0;
      if (++settingsRead >= fileSettingsCount) break;
    } else {
      hideWatermark = 0;
    }

    serialization::readPod(inputFile, marginTop);
    if (++settingsRead >= fileSettingsCount) break;

    if (version >= READER_SETTINGS_VERSION_2) {
      serialization::readPod(inputFile, marginLeft);
      if (++settingsRead >= fileSettingsCount) break;
      serialization::readPod(inputFile, marginRight);
      if (++settingsRead >= fileSettingsCount) break;
      serialization::readPod(inputFile, marginBottom);
      if (++settingsRead >= fileSettingsCount) break;
    } else {
      marginLeft = marginTop;
      marginRight = marginTop;
      marginBottom = marginTop;
    }

    serialization::readPod(inputFile, pageAutoTurnSeconds);
    if (pageAutoTurnSeconds > 180 || pageAutoTurnSeconds % 10 != 0) pageAutoTurnSeconds = 0;
    if (++settingsRead >= fileSettingsCount) break;

    serialization::readPod(inputFile, readerImageGrayscale);
    if (readerImageGrayscale >= SystemSetting::READER_IMAGE_QUALITY_COUNT) {
      readerImageGrayscale = SystemSetting::READER_IMAGE_LOW;
    }
    if (++settingsRead >= fileSettingsCount) break;

    serialization::readPod(inputFile, readerSmartRefreshOnImages);
    if (readerSmartRefreshOnImages > 1) readerSmartRefreshOnImages = 1;
    if (++settingsRead >= fileSettingsCount) break;

    serialization::readPod(inputFile, longPressChapterSkip);
    if (longPressChapterSkip > SystemSetting::LONG_PRESS_PAGE_SKIP_5) {
      longPressChapterSkip = SystemSetting::LONG_PRESS_CHAPTER_SKIP;
    }
    if (++settingsRead >= fileSettingsCount) break;

    serialization::readPod(inputFile, readingGuideLinesEnabled);
    if (readingGuideLinesEnabled > 2) readingGuideLinesEnabled = 0;
    if (++settingsRead >= fileSettingsCount) break;

    serialization::readPod(inputFile, quickActionsMask);
    if (++settingsRead >= fileSettingsCount) break;

    serialization::readPod(inputFile, dailyReadingGoalMinutes);
    if (dailyReadingGoalMinutes > 120) dailyReadingGoalMinutes = 5;
    if (++settingsRead >= fileSettingsCount) break;

    readAndValidate(inputFile, btnLeftAction, SystemSetting::READER_BUTTON_ACTION_COUNT);
    if (++settingsRead >= fileSettingsCount) break;

    readAndValidate(inputFile, btnRightAction, SystemSetting::READER_BUTTON_ACTION_COUNT);
    if (++settingsRead >= fileSettingsCount) break;

    readAndValidate(inputFile, btnLeftLongAction, SystemSetting::READER_BUTTON_ACTION_COUNT);
    if (++settingsRead >= fileSettingsCount) break;

    readAndValidate(inputFile, btnRightLongAction, SystemSetting::READER_BUTTON_ACTION_COUNT);
    ++settingsRead;

    if (settingsRead < fileSettingsCount) {
      serialization::readPod(inputFile, pageTurnMode);
      if (pageTurnMode > PAGE_TURN_TAP) pageTurnMode = PAGE_TURN_TAP;
      ++settingsRead;
    }
    if (settingsRead < fileSettingsCount) {
      serialization::readPod(inputFile, disableLightControl);
      if (disableLightControl > 1) disableLightControl = 0;
      ++settingsRead;
    }
    if (settingsRead < fileSettingsCount) {
      readAndValidate(inputFile, doubleTapAction, SystemSetting::READER_BUTTON_ACTION_COUNT);
      ++settingsRead;
    }
    if (settingsRead < fileSettingsCount) {
      std::string languageCode;
      serialization::readString(inputFile, languageCode);
      if (languageCode.size() <= sizeof(defaultLanguageCode) - 1) {
        std::strncpy(defaultLanguageCode, languageCode.c_str(), sizeof(defaultLanguageCode) - 1);
        defaultLanguageCode[sizeof(defaultLanguageCode) - 1] = '\0';
      } else {
        defaultLanguageCode[0] = '\0';
      }
      ++settingsRead;
    }
    for (int i = 0; i < ReaderSetting::TAP_ZONE_STORAGE_COUNT; ++i) {
      if (settingsRead >= fileSettingsCount) break;
      readAndValidate(inputFile, tapZoneActions[i], SystemSetting::READER_BUTTON_ACTION_COUNT);
      ++settingsRead;
    }
    for (int i = 0; i < ReaderSetting::TAP_ZONE_STORAGE_COUNT; ++i) {
      if (settingsRead >= fileSettingsCount) break;
      readAndValidate(inputFile, doubleTapZoneActions[i], SystemSetting::READER_BUTTON_ACTION_COUNT);
      ++settingsRead;
    }
    if (version == READER_SETTINGS_VERSION_6) {



      uint8_t legacyUp[9] = {};
      uint8_t legacyDown[9] = {};
      uint8_t legacyLeft[9] = {};
      uint8_t legacyRight[9] = {};
      for (int i = 0; i < 9; ++i) {
        readAndValidate(inputFile, legacyUp[i], SystemSetting::READER_BUTTON_ACTION_COUNT);
        ++settingsRead;
      }
      for (int i = 0; i < 9; ++i) {
        readAndValidate(inputFile, legacyDown[i], SystemSetting::READER_BUTTON_ACTION_COUNT);
        ++settingsRead;
      }
      for (int i = 0; i < 9; ++i) {
        readAndValidate(inputFile, legacyLeft[i], SystemSetting::READER_BUTTON_ACTION_COUNT);
        ++settingsRead;
      }
      for (int i = 0; i < 9; ++i) {
        readAndValidate(inputFile, legacyRight[i], SystemSetting::READER_BUTTON_ACTION_COUNT);
        ++settingsRead;
      }
      for (int column = 0; column < ReaderSetting::SWIPE_ZONE_COLUMNS; ++column) {
        for (int row = 0; row < 3; ++row) {
          const int legacyIndex = row * ReaderSetting::SWIPE_ZONE_COLUMNS + column;
          if (swipeUpZoneActions[column] == SystemSetting::BTN_ACTION_NONE &&
              legacyUp[legacyIndex] != SystemSetting::BTN_ACTION_NONE) {
            swipeUpZoneActions[column] = legacyUp[legacyIndex];
          }
          if (swipeDownZoneActions[column] == SystemSetting::BTN_ACTION_NONE &&
              legacyDown[legacyIndex] != SystemSetting::BTN_ACTION_NONE) {
            swipeDownZoneActions[column] = legacyDown[legacyIndex];
          }
          if (swipeLeftZoneActions[column] == SystemSetting::BTN_ACTION_NONE &&
              legacyLeft[legacyIndex] != SystemSetting::BTN_ACTION_NONE) {
            swipeLeftZoneActions[column] = legacyLeft[legacyIndex];
          }
          if (swipeRightZoneActions[column] == SystemSetting::BTN_ACTION_NONE &&
              legacyRight[legacyIndex] != SystemSetting::BTN_ACTION_NONE) {
            swipeRightZoneActions[column] = legacyRight[legacyIndex];
          }
        }
      }
    } else {
      for (int i = 0; i < ReaderSetting::SWIPE_ZONE_COUNT; ++i) {
        if (settingsRead >= fileSettingsCount) break;
        readAndValidate(inputFile, swipeUpZoneActions[i], SystemSetting::READER_BUTTON_ACTION_COUNT);
        ++settingsRead;
      }
      for (int i = 0; i < ReaderSetting::SWIPE_ZONE_COUNT; ++i) {
        if (settingsRead >= fileSettingsCount) break;
        readAndValidate(inputFile, swipeDownZoneActions[i], SystemSetting::READER_BUTTON_ACTION_COUNT);
        ++settingsRead;
      }
      for (int i = 0; i < ReaderSetting::SWIPE_ZONE_COUNT; ++i) {
        if (settingsRead >= fileSettingsCount) break;
        readAndValidate(inputFile, swipeLeftZoneActions[i], SystemSetting::READER_BUTTON_ACTION_COUNT);
        ++settingsRead;
      }
      for (int i = 0; i < ReaderSetting::SWIPE_ZONE_COUNT; ++i) {
        if (settingsRead >= fileSettingsCount) break;
        readAndValidate(inputFile, swipeRightZoneActions[i], SystemSetting::READER_BUTTON_ACTION_COUNT);
        ++settingsRead;
      }
    }

    if (settingsRead < fileSettingsCount) {
      serialization::readPod(inputFile, disableHighlight);
      if (disableHighlight > 1) disableHighlight = 0;
      ++settingsRead;
    }
    if (version >= READER_SETTINGS_VERSION_10 && settingsRead < fileSettingsCount) {
      serialization::readPod(inputFile, disableSwipeHighlight);
      if (disableSwipeHighlight > 1) disableSwipeHighlight = 0;
      ++settingsRead;
    }
    // The removed seamless-chapters field exists through Metalio v16, but was
    // already absent from v17. Do not consume the first bezel-button field
    // when upgrading an existing v17 file to the v18 animation setting.
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
    if (version < READER_SETTINGS_VERSION_17 && settingsRead < fileSettingsCount) {
#else
    if (version < READER_SETTINGS_FILE_VERSION && settingsRead < fileSettingsCount) {
#endif
      uint8_t removedSetting = 0;
      serialization::readPod(inputFile, removedSetting);
      ++settingsRead;
    }
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
    if (version >= READER_SETTINGS_VERSION_11 && settingsRead < fileSettingsCount) {
      readAndValidate(inputFile, btnAiAction, SystemSetting::READER_BUTTON_ACTION_COUNT);
      ++settingsRead;
    }
    if (version >= READER_SETTINGS_VERSION_12 && settingsRead < fileSettingsCount) {
      readAndValidate(inputFile, btnSideAction, SystemSetting::READER_BUTTON_ACTION_COUNT);
      ++settingsRead;
    }
    if (version >= READER_SETTINGS_VERSION_14 && settingsRead < fileSettingsCount) { serialization::readPod(inputFile, hapticPageTurns); ++settingsRead; }
    if (version >= READER_SETTINGS_VERSION_14 && settingsRead < fileSettingsCount) { serialization::readPod(inputFile, hapticNewChapters); ++settingsRead; }
    if (version >= READER_SETTINGS_VERSION_14 && settingsRead < fileSettingsCount) { serialization::readPod(inputFile, hapticLookupMode); ++settingsRead; }
#endif
    if ((version >= READER_SETTINGS_VERSION_11 &&
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
         version >= READER_SETTINGS_VERSION_13
#else
         true
#endif
         ) && settingsRead < fileSettingsCount) {
      serialization::readPod(inputFile, fontWeight);
      ++settingsRead;
    }
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
    if (version >= READER_SETTINGS_VERSION_18 && settingsRead < fileSettingsCount) {
      serialization::readPod(inputFile, textAaAnimation);
      ++settingsRead;
    }
    if (version >= READER_SETTINGS_VERSION_19 && settingsRead < fileSettingsCount) {
      serialization::readPod(inputFile, textAaAnimationSpeed);
      ++settingsRead;
    }
    if (version >= READER_SETTINGS_VERSION_20 && settingsRead < fileSettingsCount) {
      readAndValidate(inputFile, btnSideUpAction, SystemSetting::READER_BUTTON_ACTION_COUNT);
      ++settingsRead;
    }
    if (version >= READER_SETTINGS_VERSION_20 && settingsRead < fileSettingsCount) {
      readAndValidate(inputFile, btnSideDownAction, SystemSetting::READER_BUTTON_ACTION_COUNT);
      ++settingsRead;
    }
#endif

  } while (false);

  inputFile.close();

#ifndef INX_SIMULATOR_WEB_ONLY
  const PersistedReaderFont persistedFont = loadReaderFontSelection();
  if (!persistedFont.family.empty()) {
    const std::vector<std::string> families = FontManager::readerFontFamilyEnumLabels();
    const auto familyIt = std::find(families.begin(), families.end(), persistedFont.family);
    if (familyIt != families.end()) {
      fontFamily = static_cast<uint8_t>(std::distance(families.begin(), familyIt));
      if (persistedFont.pointSize >= FontManager::OUTLINE_FONT_MIN_POINT_SIZE &&
          persistedFont.pointSize <= FontManager::OUTLINE_FONT_MAX_POINT_SIZE &&
          FontManager::isOutlineFontFamily(persistedFont.family)) {
        fontSize = static_cast<uint8_t>(persistedFont.pointSize);
      }
    }
  }
  FontManager::clampReaderFontFamilySlot(fontFamily);
  if (FontManager::isOutlineFontFamilySlot(fontFamily)) {
    if (fontSize < FontManager::OUTLINE_FONT_MIN_POINT_SIZE ||
        fontSize > FontManager::OUTLINE_FONT_MAX_POINT_SIZE) {
      fontSize = static_cast<uint8_t>(FontManager::pointSizeForLegacyReaderSize(fontSize));
    }
  } else if (fontSize >= SystemSetting::FONT_SIZE_COUNT) {
    fontSize = FontManager::legacyReaderSizeForPointSize(fontSize);
  }
#endif

  quickActionsMask &= (1u << SystemSetting::READER_BUTTON_ACTION_COUNT) - 1;
  quickActionsMask &= ~(1u << SystemSetting::BTN_ACTION_NONE);
  quickActionsMask &= ~(1u << SystemSetting::BTN_ACTION_QUICK_ACTIONS);

  if (pageTurnMode > PAGE_TURN_TAP) pageTurnMode = PAGE_TURN_TAP;
  if (disableLightControl > 1) disableLightControl = 0;
  if (disableHighlight > 1) disableHighlight = 0;
  if (disableSwipeHighlight > 1) disableSwipeHighlight = 0;
  if (fontWeight < 10 || fontWeight > 30) fontWeight = 10;
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
  if (textAaAnimation > TEXT_AA_ANIMATION_LEFT_TO_RIGHT) textAaAnimation = TEXT_AA_ANIMATION_NONE;
  if (textAaAnimationSpeed > TEXT_AA_ANIMATION_SPEED_FAST) textAaAnimationSpeed = TEXT_AA_ANIMATION_SPEED_NORMAL;
  if (btnAiAction >= SystemSetting::READER_BUTTON_ACTION_COUNT) {
    btnAiAction = SystemSetting::BTN_ACTION_NONE;
  }
  if (btnSideAction >= SystemSetting::READER_BUTTON_ACTION_COUNT) {
    btnSideAction = SystemSetting::BTN_ACTION_NONE;
  }
  if (version < READER_SETTINGS_VERSION_20) {
    // Older files used the same actions for the bezel and physical side keys.
    btnSideUpAction = btnLeftAction;
    btnSideDownAction = btnRightAction;
  }
  if (btnSideUpAction >= SystemSetting::READER_BUTTON_ACTION_COUNT) {
    btnSideUpAction = SystemSetting::BTN_ACTION_PAGE_PREVIOUS;
  }
  if (btnSideDownAction >= SystemSetting::READER_BUTTON_ACTION_COUNT) {
    btnSideDownAction = SystemSetting::BTN_ACTION_PAGE_NEXT;
  }
  if (hapticPageTurns > 1) hapticPageTurns = 1;
  if (hapticNewChapters > 1) hapticNewChapters = 1;
  if (hapticLookupMode > 1) hapticLookupMode = 1;
#endif
  if (doubleTapAction >= SystemSetting::READER_BUTTON_ACTION_COUNT) {
    doubleTapAction = SystemSetting::BTN_ACTION_NONE;
  }
  for (int i = 0; i < ReaderSetting::TAP_ZONE_STORAGE_COUNT; ++i) {
    if (tapZoneActions[i] >= SystemSetting::READER_BUTTON_ACTION_COUNT) {
      tapZoneActions[i] = SystemSetting::BTN_ACTION_NONE;
    }
    if (doubleTapZoneActions[i] >= SystemSetting::READER_BUTTON_ACTION_COUNT) {
      doubleTapZoneActions[i] = SystemSetting::BTN_ACTION_NONE;
    }
  }



  for (int column = 0; column < ReaderSetting::TAP_ZONE_COLUMNS; ++column) {
    uint8_t tapAction = SystemSetting::BTN_ACTION_NONE;
    uint8_t doubleTapActionForColumn = SystemSetting::BTN_ACTION_NONE;
    for (int row = 0; row < 4; ++row) {
      const int legacyIndex = row * ReaderSetting::TAP_ZONE_COLUMNS + column;
      if (tapAction == SystemSetting::BTN_ACTION_NONE &&
          tapZoneActions[legacyIndex] != SystemSetting::BTN_ACTION_NONE) {
        tapAction = tapZoneActions[legacyIndex];
      }
      if (doubleTapActionForColumn == SystemSetting::BTN_ACTION_NONE &&
          doubleTapZoneActions[legacyIndex] != SystemSetting::BTN_ACTION_NONE) {
        doubleTapActionForColumn = doubleTapZoneActions[legacyIndex];
      }
    }
    tapZoneActions[column] = tapAction;
    doubleTapZoneActions[column] = doubleTapActionForColumn;
  }
  for (int i = ReaderSetting::TAP_ZONE_COLUMNS; i < ReaderSetting::TAP_ZONE_STORAGE_COUNT; ++i) {
    tapZoneActions[i] = SystemSetting::BTN_ACTION_NONE;
    doubleTapZoneActions[i] = SystemSetting::BTN_ACTION_NONE;
  }
  for (int i = 0; i < ReaderSetting::SWIPE_ZONE_COUNT; ++i) {
    if (swipeUpZoneActions[i] >= SystemSetting::READER_BUTTON_ACTION_COUNT) {
      swipeUpZoneActions[i] = SystemSetting::BTN_ACTION_NONE;
    }
    if (swipeDownZoneActions[i] >= SystemSetting::READER_BUTTON_ACTION_COUNT) {
      swipeDownZoneActions[i] = SystemSetting::BTN_ACTION_NONE;
    }
    if (swipeLeftZoneActions[i] >= SystemSetting::READER_BUTTON_ACTION_COUNT) {
      swipeLeftZoneActions[i] = SystemSetting::BTN_ACTION_NONE;
    }
    if (swipeRightZoneActions[i] >= SystemSetting::READER_BUTTON_ACTION_COUNT) {
      swipeRightZoneActions[i] = SystemSetting::BTN_ACTION_NONE;
    }
  }

  marginTop = std::min<uint8_t>(marginTop, 80);
  marginLeft = std::min<uint8_t>(marginLeft, 80);
  marginRight = std::min<uint8_t>(marginRight, 80);
  marginBottom = std::min<uint8_t>(marginBottom, 80);

  if (version < READER_SETTINGS_FILE_VERSION) {
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
    if (version < READER_SETTINGS_VERSION_19)
#endif
      tapZoneActions[1] = SystemSetting::BTN_ACTION_TABLE_OF_CONTENTS;
    saveToFile();
  }

  INX_SERIAL.printf("[%lu] [CPR] Reader settings loaded (version %u, %u items)\n", millis(), version, settingsRead);

  return true;
}

/**
 * @brief Gets reader line compression factor based on font and spacing
 * @return Line compression multiplier
 */
float ReaderSetting::getReaderLineCompression() const {
  uint8_t lh = lineHeight;
  if (lh < 10 || lh > 200) lh = 100;
  return static_cast<float>(lh) / 100.0f;
}

float ReaderSetting::getReaderWordSpacingFactor() const {
  uint8_t ts = textSpace;
  if (ts < 10 || ts > 200) ts = 100;
  return static_cast<float>(ts) / 100.0f;
}

/**
 * @brief Gets screen refresh frequency in pages
 * @return Number of pages between refreshes
 */
int ReaderSetting::getRefreshFrequency() const {
  switch (refreshFrequency) {
    case SystemSetting::REFRESH_1:
      return 1;
    case SystemSetting::REFRESH_5:
      return 5;
    case SystemSetting::REFRESH_10:
      return 10;
    case SystemSetting::REFRESH_15:
      return 15;
    case SystemSetting::REFRESH_30:
      return 30;
    case SystemSetting::REFRESH_OFF:
      return 0;
    default:
      return 0;
  }
}

int ReaderSetting::getReaderFontIdForSettingsUi(uint8_t familySlot, uint8_t sizeIndex) const {
#ifdef INX_SIMULATOR_WEB_ONLY
  (void)familySlot;
  (void)sizeIndex;
  return 0;
#else
  if (familySlot < SystemSetting::FONT_FAMILY_BUILTIN_COUNT) {
    return getReaderFontIdForFamilyAndSize(familySlot, sizeIndex);
  }
  return getReaderFontIdForFamilyAndSize(SystemSetting::LIBRON, sizeIndex);
#endif
}

int ReaderSetting::getReaderFontIdForFamilyAndSize(uint8_t family, uint8_t size) const {
#ifdef INX_SIMULATOR_WEB_ONLY
  (void)family;
  (void)size;
  return 0;
#else
  if (family >= SystemSetting::FONT_FAMILY_BUILTIN_COUNT) {
    const std::string sdName = FontManager::readerFontFamilyLabel(family);
    if (FontManager::isOutlineFontFamily(sdName)) {
      int pointSize = size;
      if (pointSize < FontManager::OUTLINE_FONT_MIN_POINT_SIZE ||
          pointSize > FontManager::OUTLINE_FONT_MAX_POINT_SIZE) {
        pointSize = FontManager::pointSizeForLegacyReaderSize(size);
      }
      return FontManager::getFontId(sdName, pointSize);
    }

    if (size >= SystemSetting::FONT_SIZE_COUNT) {
      size = SystemSetting::MEDIUM;
    }
    const int preferredPt = FontManager::pointSizeForLegacyReaderSize(size);
    return FontManager::getFontIdNearestPointSize(sdName, preferredPt);
  }

  if (size >= SystemSetting::FONT_SIZE_COUNT) {
    size = SystemSetting::MEDIUM;
  }

  switch (family) {
    case SystemSetting::LIBRON:
      switch (size) {
        case SystemSetting::EXTRA_SMALL:
          return LIBRON_10_FONT_ID;
        case SystemSetting::SMALL:
          return LIBRON_12_FONT_ID;
        case SystemSetting::MEDIUM:
        default:
          return LIBRON_14_FONT_ID;
        case SystemSetting::LARGE:
          return LIBRON_16_FONT_ID;
        case SystemSetting::EXTRA_LARGE:
          return LIBRON_20_FONT_ID;
      }
    default:
      return getReaderFontIdForFamilyAndSize(SystemSetting::LIBRON, size);
  }
#endif
}

/**
 * @brief Gets reader font ID based on font family and size
 * @return Font identifier for rendering
 */
int ReaderSetting::getReaderFontId() const {
#ifdef INX_SIMULATOR_WEB_ONLY
  return 0;
#else
  return getReaderFontIdForFamilyAndSize(fontFamily, fontSize);
#endif
}
