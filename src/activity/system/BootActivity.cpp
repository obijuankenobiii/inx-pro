#include <cstdlib>
#ifdef SIMULATOR
#include "util/LibraryIndex.h"
#endif
/**
 * @file BootActivity.cpp
 * @brief Definitions for BootActivity.
 */

#include "BootActivity.h"

#include <GfxRenderer.h>
#include <SDCardManager.h>

#include <functional>

#include "KOReaderCredentialStore.h"
#include "images/CorgiWhite.h"
#include "state/OpdsServerStore.h"
#include "state/RecentBooks.h"
#include "state/ReaderSetting.h"
#include "state/Session.h"
#include "state/SystemSetting.h"
#include "system/LanguageManager.h"
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
#include <HapticManager.h>
#endif
#include "util/StringUtils.h"
#if INX_HAS_FRONTLIGHT || FREEINK_DEVICE_X4PRO || FREEINK_DEVICE_MURPHY_M4 || FREEINK_DEVICE_PICCO || \
    FREEINK_DEVICE_EEGO_A4
#include "system/Frontlight.h"
#include "system/FrontlightPreferences.h"
#endif

extern void onGoToHome();
#ifdef SIMULATOR
extern void onGoToLibrary(const std::string& path);
extern void openReaderFromCallback(const std::string& path, std::function<void()> returnToCaller,
                                   int spineIndex, int pageNumber);
#endif
extern void openReaderFromCallback(const std::string& path, std::function<void()> returnToCaller);
extern bool sdCardAvailable;
extern HalDisplay display;
extern HalGPIO gpio;
extern MappedInputManager mappedInputManager;
extern GfxRenderer renderer;
extern Activity* currentActivity;

BootActivity::BootActivity(GfxRenderer& renderer, MappedInputManager& inputManager)
    : Activity("BootActivity", renderer, inputManager) {}

/**
 * @brief Initializes the boot activity when it becomes active.
 */
void BootActivity::onEnter() {
  Activity::onEnter();

  if (sdCardAvailable) {
    SETTINGS.loadFromFile();
#if FREEINK_SD_SDMMC

#endif
    LanguageManager::initialize();
    renderer.setDarkMode(SETTINGS.darkMode != 0);
    READER_SETTINGS.loadFromFile();
    OPDS_STORE.loadOrMigrate({"Default", SETTINGS.opdsServerUrl, SETTINGS.opdsUsername, SETTINGS.opdsPassword});
#if INX_HAS_FRONTLIGHT || FREEINK_DEVICE_X4PRO || FREEINK_DEVICE_MURPHY_M4 || FREEINK_DEVICE_PICCO || \
    FREEINK_DEVICE_EEGO_A4
    frontlight_preferences::Settings lightSettings;
    if (frontlight_preferences::load(lightSettings)) {
      frontlight.setColorTemperature(lightSettings.warmPercent);
#if FREEINK_DEVICE_EEGO_A4
      frontlight.setEegoBalance(lightSettings.eegoBalance);
#endif
      frontlight.setBrightness(lightSettings.brightness);
      if (lightSettings.enabled == 0) frontlight.off();
    }
#endif
  }

#if FREEINK_DEVICE_METALIO_EINK4_PLUS


  auto& haptic = HapticManager::getInstance();
  if (haptic.begin()) haptic.setEnabled(SETTINGS.metalioHapticFeedback != 0);
#endif

  APP_STATE.loadFromFile();
  RECENT_BOOKS.loadFromFile();

  if (SdMan.ready() && SdMan.exists(KOReaderCredentialStore::SYSTEM_SETTINGS_PATH)) {
    (void)KOREADER_STORE.loadFromFile();
  }

  bootComplete = true;
}

/**
 * @brief Main update loop for the boot activity.
 */
void BootActivity::loop() {
  if (bootComplete) {
#ifdef SIMULATOR
    if (const char* directory = std::getenv("CROSSPOINT_SIM_OPEN_LIBRARY"); directory && *directory) {
      if (!LibraryIndex::hasIndex()) LibraryIndex::indexAll([](int, int, const char*) {});
      SETTINGS.useLibraryIndex = 1;
      SETTINGS.libraryMode = SystemSetting::LIBRARY_THUMBNAIL;
      onGoToLibrary(directory);
      return;
    }
    if (const char* path = std::getenv("CROSSPOINT_SIM_OPEN_BOOK"); path && *path) {
      if (const char* quality = std::getenv("CROSSPOINT_SIM_IMAGE_QUALITY")) {
        const int value = std::atoi(quality);
        if (value >= 0 && value < SystemSetting::READER_IMAGE_QUALITY_COUNT)
          READER_SETTINGS.readerImageGrayscale = value;
      }

      if (const char* dark = std::getenv("CROSSPOINT_SIM_AUDIO_DARK")) {
        SETTINGS.darkMode = std::atoi(dark) != 0;
        renderer.setDarkMode(SETTINGS.darkMode != 0);
      }
      if (const char* action = std::getenv("CROSSPOINT_SIM_AUDIO_POWER_ACTION"))
        READER_SETTINGS.btnPowerShortAction = std::atoi(action);
      if (const char* action = std::getenv("CROSSPOINT_SIM_AUDIO_GLOBAL_POWER_ACTION"))
        SETTINGS.shortPwrBtn = std::atoi(action);
#if INX_HAS_FRONTLIGHT || FREEINK_DEVICE_X4PRO || FREEINK_DEVICE_MURPHY_M4 || FREEINK_DEVICE_PICCO || \
    FREEINK_DEVICE_EEGO_A4
      if (const char* brightness = std::getenv("CROSSPOINT_SIM_AUDIO_LIGHT"))
        frontlight.setBrightness(std::atoi(brightness));
#endif
      const char* spine = std::getenv("CROSSPOINT_SIM_EPUB_SPINE");
      const char* page = std::getenv("CROSSPOINT_SIM_EPUB_PAGE");
      openReaderFromCallback(path, [] { onGoToHome(); }, spine ? std::atoi(spine) : -1,
                             page ? std::atoi(page) : (spine ? 0 : -1));
      return;
    }
#endif


    if (SETTINGS.bootSetting == SystemSetting::RECENT_PAGE && !APP_STATE.lastRead.empty() &&
        !StringUtils::checkFileExtension(APP_STATE.lastRead, ".mp3") &&
        !StringUtils::checkFileExtension(APP_STATE.lastRead, ".m4a") &&
        !StringUtils::checkFileExtension(APP_STATE.lastRead, ".m4b")) {
      openReaderFromCallback(APP_STATE.lastRead, [] { onGoToHome(); });
      return;
    }
    onGoToHome();
    return;
  }
}
