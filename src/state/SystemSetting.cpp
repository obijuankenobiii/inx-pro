/**
 * @file SystemSetting.cpp
 * @brief Definitions for SystemSetting.
 */

#include "state/SystemSetting.h"

#ifndef INX_SIMULATOR_WEB_ONLY
#include <GfxRenderer.h>
#include <HalDisplay.h>
#endif
#include <HardwareSerial.h>
#include <SDCardManager.h>
#include <Serialization.h>

#include <cstdio>
#include <cctype>
#include <cstring>
#include <cstdlib>
#include <algorithm>
#include <string>
#include <vector>

#ifndef INX_SIMULATOR_WEB_ONLY
#include "system/FontManager.h"
#include "system/Fonts.h"
#endif

SystemSetting SystemSetting::instance;

/**
 * @brief Reads a value from file and validates it's within allowed range
 * @param file File to read from
 * @param member Reference to member to update
 * @param maxValue Maximum allowed value
 */
void readAndValidate(FsFile& file, uint8_t& member, const uint8_t maxValue) {
  uint8_t tempValue;
  serialization::readPod(file, tempValue);

  if (tempValue < maxValue) {
    member = tempValue;
  }
}

namespace {
constexpr uint8_t SETTINGS_FILE_VERSION = 1;
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
constexpr uint8_t SETTINGS_COUNT = 53;
#else
constexpr uint8_t SETTINGS_COUNT = 52;
#endif
constexpr uint8_t RESERVED_THUMBNAIL_TITLE_SETTING = 0;
constexpr uint8_t RESERVED_SLEEP_COVER_FILTER_SETTING = 0;
constexpr char SETTINGS_FILE[] = "/.system/settings.bin";
constexpr char SYSTEM_FONT_SELECTION_FILE[] = "/.system/system_font_selection.txt";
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
  if (!SdMan.openFileForRead("CPS", path, file)) {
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

struct PersistedSystemFont {
  std::string family;
  int pointSize = 0;
};

PersistedSystemFont loadSystemFontSelection() {
  FsFile file;
  if (!SdMan.openFileForRead("CPS", SYSTEM_FONT_SELECTION_FILE, file)) return {};
  char value[96] = {0};
  const int count = file.read(reinterpret_cast<uint8_t*>(value), sizeof(value) - 1);
  file.close();
  if (count <= 0) return {};
  value[count] = '\0';
  PersistedSystemFont result;
  result.family = value;
  const char* separator = strchr(value, '\n');
  if (separator != nullptr) {
    result.family.assign(value, static_cast<size_t>(separator - value));
    result.pointSize = atoi(separator + 1);
  }
  return result;
}

void saveSystemFontSelection(const std::string& family, const int pointSize) {
  FsFile file;
  if (!SdMan.openFileForWrite("CPS", SYSTEM_FONT_SELECTION_FILE, file)) return;
  const std::string value = family + "\n" + std::to_string(pointSize);
  file.write(reinterpret_cast<const uint8_t*>(value.c_str()), value.size());
  file.close();
}

int systemFontPointSize(const uint8_t size) {
  return size == SystemSetting::SYSTEM_TEXT_MEDIUM ? 12 : size == SystemSetting::SYSTEM_TEXT_LARGE ? 14 : 10;
}

uint8_t systemTextSizeForPointSize(const int pointSize) {
  if (pointSize >= 13) return SystemSetting::SYSTEM_TEXT_LARGE;
  if (pointSize >= 11) return SystemSetting::SYSTEM_TEXT_MEDIUM;
  return SystemSetting::SYSTEM_TEXT_SMALL;
}

void sanitizeSleepCustomBmp(char* buf) {
  if (buf == nullptr || buf[0] == '\0') {
    return;
  }
  if (strcmp(buf, "/sleep.bmp") == 0 || strcmp(buf, "/sleep.jpg") == 0 || strcmp(buf, "/sleep.jpeg") == 0) {
    return;
  }
  if (strncmp(buf, "/sleep/", 7) == 0) {
    const char* relativePath = buf + 7;
    if (relativePath[0] == '\0' || strstr(relativePath, "..") != nullptr) {
      buf[0] = '\0';
      return;
    }
    for (const char* p = relativePath; *p != '\0'; ++p) {
      if (*p == '\\' || *p == ':') {
        buf[0] = '\0';
        return;
      }
    }
    return;
  }
  if (strstr(buf, "..") != nullptr) {
    buf[0] = '\0';
    return;
  }
  for (const char* p = buf; *p != '\0'; ++p) {
    if (*p == '/' || *p == '\\' || *p == ':') {
      buf[0] = '\0';
      return;
    }
  }
}

void sanitizeTimeZoneId(char* buf) {
  if (buf == nullptr) return;
  if (strlen(buf) >= 64 || strstr(buf, "..") != nullptr) {
    buf[0] = '\0';
    return;
  }
  for (const char* p = buf; *p != '\0'; ++p) {
    if (!(isalnum(static_cast<unsigned char>(*p)) || *p == '/' || *p == '_' || *p == '-' || *p == '+')) {
      buf[0] = '\0';
      return;
    }
  }
}

bool validRefreshFrequency(const uint8_t value) {
  return value == 1 || value == 5 || value == 10 || value == 15 || value == 30;
}

uint32_t settingsHash(const SystemSetting& settings) {
  uint32_t hash = FNV1A_OFFSET;
  hashPod(hash, SETTINGS_FILE_VERSION);
  hashPod(hash, SETTINGS_COUNT);
  hashPod(hash, settings.sleepScreen);
  hashPod(hash, settings.shortPwrBtn);
  hashPod(hash, settings.sideButtonLayout);
  hashPod(hash, settings.sleepTimeout);
  hashPod(hash, settings.sleepScreenCoverMode);
  hashString(hash, settings.opdsServerUrl);
  hashPod(hash, settings.hideBatteryPercentage);
  hashString(hash, settings.opdsUsername);
  hashString(hash, settings.opdsPassword);
  hashPod(hash, RESERVED_SLEEP_COVER_FILTER_SETTING);
  hashPod(hash, settings.useLibraryIndex);
  hashPod(hash, settings.bootSetting);
  hashPod(hash, settings.sleepImageQuality);
  hashString(hash, settings.sleepCustomBmp);
  hashPod(hash, settings.refreshOnLoadRecent);
  hashPod(hash, settings.refreshOnLoadLibrary);
  hashPod(hash, settings.refreshOnLoadSettings);
  hashPod(hash, settings.refreshOnLoadSync);
  hashPod(hash, settings.refreshOnLoadStatistics);
  hashPod(hash, settings.bitmapRoundedCorners);
  hashPod(hash, settings.librarySortMode);
  hashPod(hash, settings.libraryMode);
  hashPod(hash, settings.libraryViewMode);
  hashPod(hash, settings.sleepClockStyle);
  hashPod(hash, settings.sleepClockTimeFormat);
  hashPod(hash, settings.timeZoneQuarterOffset);
  hashPod(hash, settings.timeZoneAutoDetectEnabled);
  hashString(hash, settings.timeZoneId);
  hashPod(hash, settings.mainMenuNav);
  hashPod(hash, settings.shakePageTurn);
  hashPod(hash, settings.shakePageTurnSensitivity);
  hashPod(hash, settings.showMenuClock);
  hashPod(hash, settings.hiddenMenu);
  hashPod(hash, settings.exitAnimation);
  hashPod(hash, settings.legacyMenuX);
  hashPod(hash, settings.legacyMenuY);
  hashPod(hash, settings.keyboardLayout);
  hashPod(hash, settings.systemTextSize);
  hashPod(hash, settings.darkMode);
  hashPod(hash, RESERVED_THUMBNAIL_TITLE_SETTING);
  hashPod(hash, settings.hideFinishedBooks);
  hashPod(hash, settings.thumbnailSize);
  hashString(hash, settings.languageCode);
  hashPod(hash, settings.piccoToggleMode);
  hashPod(hash, settings.hideMenuClock);
  hashPod(hash, settings.disableStatistics);
  hashPod(hash, settings.slowSdCard);
  hashPod(hash, settings.powerOffMode);
  hashPod(hash, settings.systemFontFamily);
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
  hashPod(hash, settings.metalioAiButtonAction);
  hashPod(hash, settings.metalioSideButtonAction);
#else
  hashPod(hash, settings.x4proHomeButton);
#endif
  hashPod(hash, settings.x4proHomeDoubleTap);
  hashPod(hash, settings.metalioHapticFeedback);
  return hash;
}

}

const char* SystemSetting::readerButtonActionLabel(const uint8_t action) {
  static const char* const kLabels[] = {"None",
                                        "Page Next",
                                        "Page Previous",
                                        "Open Settings",
                                        "Annotate",
                                        "Dictionary",
                                        "Page Refresh",
                                        "Previous Chapter",
                                        "Next Chapter",
                                        "Bookmark",
                                        "Table of Contents",
                                        "Change Orientation",
                                        "Apply Preset",
                                        "Quick Actions",
                                        "Generate Full Data",
                                        "Generate Thumbnail",
                                        "Go to Percent",
                                        "Toggle Light",
                                        "Exit"};
  if (action >= SystemSetting::READER_BUTTON_ACTION_COUNT) {
    return "None";
  }
  return kLabels[action];
}

void SystemSetting::setSleepCustomBmpFromInput(const char* s) {
  if (s == nullptr || s[0] == '\0') {
    sleepCustomBmp[0] = '\0';
    return;
  }
  strncpy(sleepCustomBmp, s, sizeof(sleepCustomBmp) - 1);
  sleepCustomBmp[sizeof(sleepCustomBmp) - 1] = '\0';
  sanitizeSleepCustomBmp(sleepCustomBmp);
}

/**
 * @brief Saves all settings to file
 * @return true if save successful, false otherwise
 */
bool SystemSetting::saveToFile() const {
  {
    SystemSetting* mut = const_cast<SystemSetting*>(this);
    if (mut->librarySortMode > 7) mut->librarySortMode = 0;
    if (mut->libraryMode >= LIBRARY_MODE_COUNT) mut->libraryMode = LIBRARY_GRID;
    if (mut->libraryViewMode >= LIBRARY_VIEW_MODE_COUNT)
      mut->libraryViewMode = LIBRARY_VIEW_FOLDERS;
    if (mut->sleepClockStyle >= SLEEP_CLOCK_STYLE_COUNT) mut->sleepClockStyle = CLOCK_CENTERED_DATE;
    if (mut->sleepClockTimeFormat >= CLOCK_TIME_FORMAT_COUNT) mut->sleepClockTimeFormat = CLOCK_24_HOUR;
    if (mut->sleepImageQuality >= SLEEP_IMAGE_QUALITY_COUNT) mut->sleepImageQuality = SLEEP_IMAGE_HIGH;
    if (mut->timeZoneQuarterOffset > 104) mut->timeZoneQuarterOffset = 80;
    if (mut->shakePageTurn > 2) mut->shakePageTurn = 0;
    if (mut->shakePageTurnSensitivity > 2) mut->shakePageTurnSensitivity = 1;
    if (mut->keyboardLayout >= KEYBOARD_LAYOUT_COUNT) mut->keyboardLayout = KEYBOARD_QWERTY;
    if (mut->thumbnailSize >= THUMBNAIL_SIZE_COUNT) mut->thumbnailSize = THUMBNAIL_ACTUAL;
    if (mut->piccoToggleMode >= PICCO_TOGGLE_MODE_COUNT) mut->piccoToggleMode = PICCO_TOGGLE_LIGHT;
  }

  saveSystemFontSelection(FontManager::readerFontFamilyLabel(systemFontFamily), systemFontPointSize(systemTextSize));

  const uint32_t currentHash = settingsHash(*this);
  uint32_t storedHash = 0;
  if (hashFile(SETTINGS_FILE, storedHash) && storedHash == currentHash) {
    return true;
  }

  SdMan.mkdir("/.system");

  FsFile outputFile;

  if (!SdMan.openFileForWrite("CPS", SETTINGS_FILE, outputFile)) {
    return false;
  }

  serialization::writePod(outputFile, SETTINGS_FILE_VERSION);
  serialization::writePod(outputFile, SETTINGS_COUNT);
  serialization::writePod(outputFile, sleepScreen);
  serialization::writePod(outputFile, shortPwrBtn);
  serialization::writePod(outputFile, sideButtonLayout);
  serialization::writePod(outputFile, sleepTimeout);
  serialization::writePod(outputFile, sleepScreenCoverMode);
  serialization::writeString(outputFile, std::string(opdsServerUrl));
  serialization::writePod(outputFile, hideBatteryPercentage);
  serialization::writeString(outputFile, std::string(opdsUsername));
  serialization::writeString(outputFile, std::string(opdsPassword));
  serialization::writePod(outputFile, RESERVED_SLEEP_COVER_FILTER_SETTING);
  serialization::writePod(outputFile, useLibraryIndex);
  serialization::writePod(outputFile, bootSetting);
  serialization::writePod(outputFile, sleepImageQuality);
  serialization::writeString(outputFile, std::string(sleepCustomBmp));
  serialization::writePod(outputFile, refreshOnLoadRecent);
  serialization::writePod(outputFile, refreshOnLoadLibrary);
  serialization::writePod(outputFile, refreshOnLoadSettings);
  serialization::writePod(outputFile, refreshOnLoadSync);
  serialization::writePod(outputFile, refreshOnLoadStatistics);
  serialization::writePod(outputFile, bitmapRoundedCorners);
  serialization::writePod(outputFile, librarySortMode);
  serialization::writePod(outputFile, libraryMode);
  serialization::writePod(outputFile, libraryViewMode);
  serialization::writePod(outputFile, sleepClockStyle);
  serialization::writePod(outputFile, sleepClockTimeFormat);
  serialization::writePod(outputFile, timeZoneQuarterOffset);
  serialization::writePod(outputFile, mainMenuNav);
  serialization::writePod(outputFile, shakePageTurn);
  serialization::writePod(outputFile, shakePageTurnSensitivity);
  serialization::writePod(outputFile, showMenuClock);
  serialization::writePod(outputFile, keyboardLayout);
  serialization::writePod(outputFile, systemTextSize);
  serialization::writePod(outputFile, darkMode);
  serialization::writePod(outputFile, RESERVED_THUMBNAIL_TITLE_SETTING);
  serialization::writePod(outputFile, hideFinishedBooks);
  serialization::writePod(outputFile, thumbnailSize);
  serialization::writePod(outputFile, timeZoneAutoDetectEnabled);
  serialization::writeString(outputFile, std::string(timeZoneId));
  serialization::writeString(outputFile, std::string(languageCode));
  serialization::writePod(outputFile, hiddenMenu);
  serialization::writePod(outputFile, legacyMenuX);
  serialization::writePod(outputFile, legacyMenuY);
  serialization::writePod(outputFile, piccoToggleMode);
  serialization::writePod(outputFile, hideMenuClock);
  serialization::writePod(outputFile, exitAnimation);
  serialization::writePod(outputFile, disableStatistics);
  serialization::writePod(outputFile, systemFontFamily);
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
  serialization::writePod(outputFile, metalioAiButtonAction);
  serialization::writePod(outputFile, metalioSideButtonAction);
#else
  serialization::writePod(outputFile, x4proHomeButton);
#endif
  serialization::writePod(outputFile, x4proHomeDoubleTap);
  serialization::writePod(outputFile, metalioHapticFeedback);
  serialization::writePod(outputFile, slowSdCard);
  serialization::writePod(outputFile, powerOffMode);

  outputFile.close();

  // Apply SPI-card speed changes immediately; SDMMC applies the same choice
  // on its next mount (the boot path remounts after loading this setting).
#if !defined(SIMULATOR)
  SdMan.setSlowWriteMode(slowSdCard != 0);
#endif

  INX_SERIAL.printf("[%lu] [CPS] Settings saved to file (version %u)\n", millis(), SETTINGS_FILE_VERSION);
  return true;
}

/**
 * @brief Loads all settings from file
 * @return true if load successful, false otherwise
 */
bool SystemSetting::loadFromFile() {
  FsFile inputFile;

  if (!SdMan.openFileForRead("CPS", SETTINGS_FILE, inputFile)) {
    saveToFile();
    return false;
  }

  uint8_t version;
  serialization::readPod(inputFile, version);

  if (version != SETTINGS_FILE_VERSION) {
    INX_SERIAL.printf("[%lu] [CPS] Deserialization failed: Unsupported version %u (expected %u)\n", millis(), version,
                      SETTINGS_FILE_VERSION);
    inputFile.close();
    SdMan.remove(SETTINGS_FILE);
    saveToFile();
    return false;
  }

  uint8_t fileSettingsCount = 0;
  serialization::readPod(inputFile, fileSettingsCount);

  if (fileSettingsCount > SETTINGS_COUNT) {
    INX_SERIAL.printf("[%lu] [CPS] Deserialization failed: Expected %u settings, found %u\n", millis(),
                      SETTINGS_COUNT, fileSettingsCount);
    inputFile.close();
    SdMan.remove(SETTINGS_FILE);
    saveToFile();
    return false;
  }
  uint8_t settingsRead = 0;
  uint8_t reservedThumbnailTitleSetting = 0;
  uint8_t reservedSleepCoverFilterSetting = 0;

  do {
    readAndValidate(inputFile, sleepScreen, SLEEP_SCREEN_MODE_COUNT);
    if (++settingsRead >= fileSettingsCount) break;

    readAndValidate(inputFile, shortPwrBtn, SHORT_PWRBTN_COUNT);
    if (++settingsRead >= fileSettingsCount) break;

    readAndValidate(inputFile, sideButtonLayout, SIDE_BUTTON_LAYOUT_COUNT);
    if (++settingsRead >= fileSettingsCount) break;

    readAndValidate(inputFile, sleepTimeout, SLEEP_TIMEOUT_COUNT);
    if (++settingsRead >= fileSettingsCount) break;

    readAndValidate(inputFile, sleepScreenCoverMode, SLEEP_SCREEN_COVER_MODE_COUNT);
    if (++settingsRead >= fileSettingsCount) break;

    {
      std::string urlStr;
      serialization::readString(inputFile, urlStr);
      strncpy(opdsServerUrl, urlStr.c_str(), sizeof(opdsServerUrl) - 1);
      opdsServerUrl[sizeof(opdsServerUrl) - 1] = '\0';
    }
    if (++settingsRead >= fileSettingsCount) break;

    readAndValidate(inputFile, hideBatteryPercentage, HIDE_BATTERY_PERCENTAGE_COUNT);
    if (++settingsRead >= fileSettingsCount) break;

    {
      std::string usernameStr;
      serialization::readString(inputFile, usernameStr);
      strncpy(opdsUsername, usernameStr.c_str(), sizeof(opdsUsername) - 1);
      opdsUsername[sizeof(opdsUsername) - 1] = '\0';
    }
    if (++settingsRead >= fileSettingsCount) break;

    {
      std::string passwordStr;
      serialization::readString(inputFile, passwordStr);
      strncpy(opdsPassword, passwordStr.c_str(), sizeof(opdsPassword) - 1);
      opdsPassword[sizeof(opdsPassword) - 1] = '\0';
    }
    if (++settingsRead >= fileSettingsCount) break;

    serialization::readPod(inputFile, reservedSleepCoverFilterSetting);
    if (++settingsRead >= fileSettingsCount) break;

    serialization::readPod(inputFile, useLibraryIndex);
    if (++settingsRead >= fileSettingsCount) break;

    readAndValidate(inputFile, bootSetting, BOOT_SETTING_COUNT);
    if (++settingsRead >= fileSettingsCount) break;

    serialization::readPod(inputFile, sleepImageQuality);
    if (sleepImageQuality >= SLEEP_IMAGE_QUALITY_COUNT) sleepImageQuality = SLEEP_IMAGE_HIGH;
    if (++settingsRead >= fileSettingsCount) break;

    {
      std::string sleepBmpStr;
      serialization::readString(inputFile, sleepBmpStr);
      setSleepCustomBmpFromInput(sleepBmpStr.c_str());
    }
    if (++settingsRead >= fileSettingsCount) break;

    serialization::readPod(inputFile, refreshOnLoadRecent);
    if (refreshOnLoadRecent > 1) refreshOnLoadRecent = 0;
    if (++settingsRead >= fileSettingsCount) break;

    serialization::readPod(inputFile, refreshOnLoadLibrary);
    if (refreshOnLoadLibrary > 1) refreshOnLoadLibrary = 0;
    if (++settingsRead >= fileSettingsCount) break;

    serialization::readPod(inputFile, refreshOnLoadSettings);
    if (refreshOnLoadSettings > 1) refreshOnLoadSettings = 0;
    if (++settingsRead >= fileSettingsCount) break;

    serialization::readPod(inputFile, refreshOnLoadSync);
    if (refreshOnLoadSync > 1) refreshOnLoadSync = 0;
    if (++settingsRead >= fileSettingsCount) break;

    serialization::readPod(inputFile, refreshOnLoadStatistics);
    if (refreshOnLoadStatistics > 1) refreshOnLoadStatistics = 0;
    if (++settingsRead >= fileSettingsCount) break;

    serialization::readPod(inputFile, bitmapRoundedCorners);
    if (bitmapRoundedCorners > 2) bitmapRoundedCorners = 0;
    if (++settingsRead >= fileSettingsCount) break;

    serialization::readPod(inputFile, librarySortMode);
    if (librarySortMode > 7) librarySortMode = 0;
    if (++settingsRead >= fileSettingsCount) break;

    readAndValidate(inputFile, libraryMode, LIBRARY_MODE_COUNT);
    if (++settingsRead >= fileSettingsCount) break;

    readAndValidate(inputFile, libraryViewMode, LIBRARY_VIEW_MODE_COUNT);
    if (++settingsRead >= fileSettingsCount) break;

    readAndValidate(inputFile, sleepClockStyle, SLEEP_CLOCK_STYLE_COUNT);
    if (++settingsRead >= fileSettingsCount) break;

    readAndValidate(inputFile, sleepClockTimeFormat, CLOCK_TIME_FORMAT_COUNT);
    if (++settingsRead >= fileSettingsCount) break;

    serialization::readPod(inputFile, timeZoneQuarterOffset);
    if (timeZoneQuarterOffset > 104) timeZoneQuarterOffset = 80;
    if (++settingsRead >= fileSettingsCount) break;

    readAndValidate(inputFile, mainMenuNav, MAIN_MENU_NAV_COUNT);
    if (++settingsRead >= fileSettingsCount) break;

    serialization::readPod(inputFile, shakePageTurn);
    if (shakePageTurn > 2) shakePageTurn = 0;
    if (++settingsRead >= fileSettingsCount) break;

    serialization::readPod(inputFile, shakePageTurnSensitivity);
    if (shakePageTurnSensitivity > 2) shakePageTurnSensitivity = 1;
    if (++settingsRead >= fileSettingsCount) break;

    serialization::readPod(inputFile, showMenuClock);
    if (showMenuClock > 1) showMenuClock = 1;
    if (++settingsRead >= fileSettingsCount) break;

    readAndValidate(inputFile, keyboardLayout, KEYBOARD_LAYOUT_COUNT);
    ++settingsRead;
    if (settingsRead < fileSettingsCount) {
      readAndValidate(inputFile, systemTextSize, SYSTEM_TEXT_SIZE_COUNT);
      ++settingsRead;
    }
    if (settingsRead < fileSettingsCount) {
      serialization::readPod(inputFile, darkMode);
      if (darkMode > 1) darkMode = 0;
      ++settingsRead;
    }
    if (settingsRead < fileSettingsCount) {
      serialization::readPod(inputFile, reservedThumbnailTitleSetting);
      ++settingsRead;
    }
    if (settingsRead < fileSettingsCount) {
      serialization::readPod(inputFile, hideFinishedBooks);
      if (hideFinishedBooks > 1) hideFinishedBooks = 0;
      ++settingsRead;
    }
    if (settingsRead < fileSettingsCount) {
      serialization::readPod(inputFile, thumbnailSize);
      if (thumbnailSize >= THUMBNAIL_SIZE_COUNT) thumbnailSize = THUMBNAIL_ACTUAL;
      ++settingsRead;
    }
    if (settingsRead < fileSettingsCount) {
      serialization::readPod(inputFile, timeZoneAutoDetectEnabled);
      if (timeZoneAutoDetectEnabled > 1) timeZoneAutoDetectEnabled = 1;
      ++settingsRead;
    }
    if (settingsRead < fileSettingsCount) {
      std::string loadedTimeZoneId;
      serialization::readString(inputFile, loadedTimeZoneId);
      if (loadedTimeZoneId.size() < sizeof(timeZoneId)) {
        std::strncpy(timeZoneId, loadedTimeZoneId.c_str(), sizeof(timeZoneId) - 1);
        timeZoneId[sizeof(timeZoneId) - 1] = '\0';
      } else {
        timeZoneId[0] = '\0';
      }
      sanitizeTimeZoneId(timeZoneId);
      ++settingsRead;
    }
    if (settingsRead < fileSettingsCount) {
      std::string loadedLanguageCode;
      serialization::readString(inputFile, loadedLanguageCode);
      if (loadedLanguageCode.size() < sizeof(languageCode)) {
        std::strncpy(languageCode, loadedLanguageCode.c_str(), sizeof(languageCode) - 1);
        languageCode[sizeof(languageCode) - 1] = '\0';
      } else {
        languageCode[0] = '\0';
      }
      ++settingsRead;
    }
    if (settingsRead < fileSettingsCount) {
      serialization::readPod(inputFile, hiddenMenu);
      if (hiddenMenu > 1) hiddenMenu = 0;
      ++settingsRead;
    }
    if (settingsRead < fileSettingsCount) {
      serialization::readPod(inputFile, legacyMenuX);
      ++settingsRead;
    }
    if (settingsRead < fileSettingsCount) {
      serialization::readPod(inputFile, legacyMenuY);
      ++settingsRead;
    }
    if (settingsRead < fileSettingsCount) {
      serialization::readPod(inputFile, piccoToggleMode);
      if (piccoToggleMode >= PICCO_TOGGLE_MODE_COUNT) piccoToggleMode = PICCO_TOGGLE_LIGHT;
      ++settingsRead;
    }
    if (settingsRead < fileSettingsCount) {
      serialization::readPod(inputFile, hideMenuClock);
      if (hideMenuClock > 1) hideMenuClock = 0;
      ++settingsRead;
    }
    if (settingsRead < fileSettingsCount) {
      serialization::readPod(inputFile, exitAnimation);
      if (exitAnimation > 1) exitAnimation = 1;
      ++settingsRead;
    }
    if (settingsRead < fileSettingsCount) {
      serialization::readPod(inputFile, disableStatistics);
      if (disableStatistics > 1) disableStatistics = 0;
      ++settingsRead;
    }
    if (settingsRead < fileSettingsCount) {
      serialization::readPod(inputFile, systemFontFamily);
      ++settingsRead;
    }
    if (settingsRead < fileSettingsCount) {
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
      serialization::readPod(inputFile, metalioAiButtonAction);
      if (metalioAiButtonAction >= METALIO_AI_BUTTON_ACTION_COUNT) {
        metalioAiButtonAction = METALIO_AI_BUTTON_BACK;
      }
      if (fileSettingsCount >= SETTINGS_COUNT) {
        serialization::readPod(inputFile, metalioSideButtonAction);
        if (metalioSideButtonAction > METALIO_AI_BUTTON_ACTION_COUNT) {
          metalioSideButtonAction = METALIO_AI_BUTTON_ACTION_COUNT;
        }
        ++settingsRead;
      }
#else
      serialization::readPod(inputFile, x4proHomeButton);
      if (x4proHomeButton >= X4PRO_HOME_BUTTON_COUNT) x4proHomeButton = X4PRO_HOME_BUTTON_BACK;
#endif
      ++settingsRead;
    }
    if (settingsRead < fileSettingsCount) {
      serialization::readPod(inputFile, x4proHomeDoubleTap);
      if (x4proHomeDoubleTap >= X4PRO_HOME_DOUBLE_TAP_COUNT) {
        x4proHomeDoubleTap = X4PRO_HOME_DOUBLE_TAP_NONE;
      }
      ++settingsRead;
    }
    if (settingsRead < fileSettingsCount) {
      serialization::readPod(inputFile, metalioHapticFeedback);
      if (metalioHapticFeedback > 1) metalioHapticFeedback = 1;
      ++settingsRead;
    }
    if (settingsRead < fileSettingsCount) {
      serialization::readPod(inputFile, slowSdCard);
      if (slowSdCard > 1) slowSdCard = 0;
      ++settingsRead;
    }
    if (settingsRead < fileSettingsCount) {
      serialization::readPod(inputFile, powerOffMode);
      if (powerOffMode >= POWER_OFF_MODE_COUNT) powerOffMode = POWER_OFF_QUICK_WAKE;
      ++settingsRead;
    }
  } while (false);

  inputFile.close();

  if (showMenuClock > 1) showMenuClock = 1;
  if (hideMenuClock > 1) hideMenuClock = 0;
  if (hiddenMenu > 1) hiddenMenu = 0;
  if (exitAnimation > 1) exitAnimation = 1;
  if (disableStatistics > 1) disableStatistics = 0;
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
  if (metalioAiButtonAction >= METALIO_AI_BUTTON_ACTION_COUNT) {
    metalioAiButtonAction = METALIO_AI_BUTTON_BACK;
  }
#else
  if (x4proHomeButton >= X4PRO_HOME_BUTTON_COUNT) x4proHomeButton = X4PRO_HOME_BUTTON_BACK;
#endif
  if (x4proHomeDoubleTap >= X4PRO_HOME_DOUBLE_TAP_COUNT) {
    x4proHomeDoubleTap = X4PRO_HOME_DOUBLE_TAP_NONE;
  }
  if (metalioHapticFeedback > 1) metalioHapticFeedback = 1;
  if (powerOffMode >= POWER_OFF_MODE_COUNT) powerOffMode = POWER_OFF_QUICK_WAKE;
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
  if (metalioSideButtonAction > METALIO_AI_BUTTON_ACTION_COUNT) {
    metalioSideButtonAction = METALIO_AI_BUTTON_ACTION_COUNT;
  }
#endif
  if (keyboardLayout >= KEYBOARD_LAYOUT_COUNT) keyboardLayout = KEYBOARD_QWERTY;
  if (systemTextSize >= SYSTEM_TEXT_SIZE_COUNT) systemTextSize = SYSTEM_TEXT_SMALL;
#ifndef INX_SIMULATOR_WEB_ONLY
  FontManager::clampReaderFontFamilySlot(systemFontFamily);
  const PersistedSystemFont persistedFont = loadSystemFontSelection();
  if (!persistedFont.family.empty()) {
    const std::vector<std::string> families = FontManager::readerFontFamilyEnumLabels();
    const auto familyIt = std::find(families.begin(), families.end(), persistedFont.family);
    if (familyIt != families.end()) {
      systemFontFamily = static_cast<uint8_t>(std::distance(families.begin(), familyIt));
      if (persistedFont.pointSize >= FontManager::OUTLINE_FONT_MIN_POINT_SIZE &&
          persistedFont.pointSize <= FontManager::OUTLINE_FONT_MAX_POINT_SIZE &&
          FontManager::isOutlineFontFamily(persistedFont.family)) {
        systemTextSize = systemTextSizeForPointSize(persistedFont.pointSize);
      }
    }
  }
#endif
  if (darkMode > 1) darkMode = 0;
  if (hideFinishedBooks > 1) hideFinishedBooks = 0;
  if (thumbnailSize >= THUMBNAIL_SIZE_COUNT) thumbnailSize = THUMBNAIL_ACTUAL;
  if (librarySortMode > 7) librarySortMode = 0;
  if (sleepClockStyle >= SLEEP_CLOCK_STYLE_COUNT) sleepClockStyle = CLOCK_CENTERED_DATE;
  if (sleepClockTimeFormat >= CLOCK_TIME_FORMAT_COUNT) sleepClockTimeFormat = CLOCK_24_HOUR;
  if (sleepImageQuality >= SLEEP_IMAGE_QUALITY_COUNT) sleepImageQuality = SLEEP_IMAGE_HIGH;
  if (timeZoneQuarterOffset > 104) timeZoneQuarterOffset = 80;
  if (timeZoneAutoDetectEnabled > 1) timeZoneAutoDetectEnabled = 1;
  sanitizeTimeZoneId(timeZoneId);
  if (libraryMode >= LIBRARY_MODE_COUNT) libraryMode = LIBRARY_GRID;
  if (libraryViewMode >= LIBRARY_VIEW_MODE_COUNT) {
    libraryViewMode = LIBRARY_VIEW_FOLDERS;
  }
  if (piccoToggleMode >= PICCO_TOGGLE_MODE_COUNT) piccoToggleMode = PICCO_TOGGLE_LIGHT;


  if (sleepScreen == SLEEP_SCREEN_MODE::DATETIME_LEGACY) sleepScreen = SLEEP_SCREEN_MODE::WIDGET;

  INX_SERIAL.printf("[%lu] [CPS] Settings loaded (version %u, %u items)\n", millis(), version, settingsRead);

  return true;
}

/**
 * @brief Gets sleep timeout in milliseconds
 * @return Sleep timeout in milliseconds
 */
unsigned long SystemSetting::getSleepTimeoutMs() const {
  switch (sleepTimeout) {
    case SLEEP_1_MIN:
      return 1UL * 60 * 1000;
    case SLEEP_5_MIN:
      return 5UL * 60 * 1000;
    case SLEEP_10_MIN:
    default:
      return 10UL * 60 * 1000;
    case SLEEP_15_MIN:
      return 15UL * 60 * 1000;
    case SLEEP_30_MIN:
      return 30UL * 60 * 1000;
    case SLEEP_NEVER:
      return 0xFFFFFFFFUL;
  }
}

int SystemSetting::getTimeZoneOffsetMinutes() const {
  const int quarterHours = static_cast<int>(timeZoneQuarterOffset) - 48;
  return quarterHours * 15;
}

void SystemSetting::formatTimeZone(char* out, size_t outSize) const {
  if (out == nullptr || outSize == 0) {
    return;
  }
  const int minutes = getTimeZoneOffsetMinutes();
  const char sign = minutes < 0 ? '-' : '+';
  const int absMinutes = minutes < 0 ? -minutes : minutes;
  std::snprintf(out, outSize, "UTC%c%02d:%02d", sign, absMinutes / 60, absMinutes % 60);
}

void SystemSetting::runHalfRefreshOnLoadIfEnabled(const GfxRenderer& renderer, const RefreshOnLoadPage page) const {
#ifdef INX_SIMULATOR_WEB_ONLY
  (void)renderer;
  (void)page;
#else
  uint8_t on = 0;
  switch (page) {
    case RefreshOnLoadPage::Recent:
      on = refreshOnLoadRecent;
      break;
    case RefreshOnLoadPage::Library:
      on = refreshOnLoadLibrary;
      break;
    case RefreshOnLoadPage::Settings:
      on = refreshOnLoadSettings;
      break;
    case RefreshOnLoadPage::Sync:
      on = refreshOnLoadSync;
      break;
    case RefreshOnLoadPage::Statistics:
      on = refreshOnLoadStatistics;
      break;
  }
  if (on) {
    renderer.displayBuffer(HalDisplay::HALF_REFRESH);
  }
#endif
}
