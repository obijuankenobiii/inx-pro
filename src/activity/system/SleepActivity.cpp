/**
 * @file SleepActivity.cpp
 * @brief Definitions for SleepActivity.
 */

#include "SleepActivity.h"

#include <Arduino.h>
#include <Bitmap.h>
#include <BoardConfig.h>
#include <Epub.h>
#include <Epub/Page.h>
#include <Epub/Section.h>
#include <HalDisplay.h>
#include <HalGPIO.h>
#include <ImageDisplayCache.h>
#include <ImageRender.h>
#include <PngRender.h>
#include <SDCardManager.h>
#include <Txt.h>
#include <Xtc.h>

#include <algorithm>
#include <cmath>
#include <memory>
#include <vector>

#include "../reader/Epub/StatusBar.h"
#include "images/CorgiSleep.h"
#include "state/BookProgress.h"
#include "state/BookSetting.h"
#include "state/RecentBooks.h"
#include "state/Session.h"
#include "state/SystemSetting.h"
#include "system/FontManager.h"
#include "system/Fonts.h"
#include "system/ScreenComponents.h"
#include "util/StringUtils.h"

namespace {
bool isSleepImagePathRaster(const std::string& path) {
  return StringUtils::checkFileExtension(path, ".jpg") || StringUtils::checkFileExtension(path, ".jpeg") ||
         StringUtils::checkFileExtension(path, ".png");
}
bool isSupportedSleepImageFile(const std::string& filename) {
  return StringUtils::checkFileExtension(filename, ".bmp") || StringUtils::checkFileExtension(filename, ".jpg") ||
         StringUtils::checkFileExtension(filename, ".jpeg") || StringUtils::checkFileExtension(filename, ".png");
}

bool sleepTwoBitEnabled() { return SETTINGS.sleepImageQuality != SystemSetting::SLEEP_IMAGE_LOW; }

#ifndef INX_GRAY_OVERLAY
#define INX_GRAY_OVERLAY 0
#endif

bool sleepImageQualityEnabled() {
  return SETTINGS.sleepImageQuality == SystemSetting::SLEEP_IMAGE_HIGH;
}

HalDisplay::RefreshMode sleepScreenRefreshMode() {
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
  return HalDisplay::FAST_REFRESH;
#else
  return HalDisplay::HALF_REFRESH;
#endif
}

ImageRenderMode sleepImageRenderMode() {
  return sleepTwoBitEnabled() ? ImageRenderMode::TwoBit : ImageRenderMode::OneBit;
}

ImageRender::Options sleepImageOptions(const bool allowQuality = true) {
  ImageRender::Options options;
  options.cropToFill = SETTINGS.sleepScreenCoverMode == SystemSetting::SLEEP_SCREEN_COVER_MODE::FIT;
  options.mode = sleepImageRenderMode();
  options.useDisplayCache = true;
  options.quality = allowQuality && sleepImageQualityEnabled();
  options.fastQuality = false;
  return options;
}

bool hasSleepImageDisplayCache(GfxRenderer& renderer, const std::string& imagePath,
                               const ImageRender::Options& options) {
  const int width = renderer.getScreenWidth();
  const int height = renderer.getScreenHeight();
  const ImageRender image = ImageRender::create(renderer, imagePath);

  if (options.mode == ImageRenderMode::TwoBit) {
    return image.hasCachedGrayscale(0, 0, width, height, options, options.quality);
  }

  ImageDisplayCacheOptions cacheOptions;
  cacheOptions.cropToFill = options.cropToFill;
  cacheOptions.mode = options.mode;
  cacheOptions.renderPlane = static_cast<uint8_t>(renderer.getRenderMode());
  cacheOptions.roundedOutside = options.roundedOutside;
  cacheOptions.quality = options.quality;
  return options.useDisplayCache &&
         ImageDisplayCache::hasCached(renderer, imagePath, 0, 0, width, height, cacheOptions);
}

void prepareSleepImageBuffer(GfxRenderer& renderer) {
  renderer.syncWriteBufferFromActive();
  renderer.clearScreen(0xFF);
}

void submitSleepBitmapBase(GfxRenderer& renderer, const bool hasTwoBit) {
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
  if (hasTwoBit && sleepImageQualityEnabled()) {
    renderer.displayGrayscaleBase(HalDisplay::HALF_REFRESH);
    return;
  }
#else
  (void)hasTwoBit;
#endif
  renderer.displayBuffer(sleepImageQualityEnabled() ? HalDisplay::HALF_REFRESH : HalDisplay::FAST_REFRESH);
}

void runSleepImageTwoBitPasses(GfxRenderer& renderer, const std::string& imagePath,
                               const ImageRender::Options& baseOptions, const bool allowQuality = true) {
  if (!sleepTwoBitEnabled() || baseOptions.preserveTransparency) {
    return;
  }

  ImageRender::Options options = baseOptions;
  options.mode = ImageRenderMode::TwoBit;
  options.useDisplayCache = true;
  const bool quality = allowQuality && sleepImageQualityEnabled();
  options.quality = quality;
  options.fastQuality = false;

  ImageRender::create(renderer, imagePath)
      .displayGrayscale(0, 0, renderer.getScreenWidth(), renderer.getScreenHeight(), options, quality);
}

bool renderTransparentPngSleepScreen(GfxRenderer& renderer, const std::string& imagePath) {
  const int screenWidth = renderer.getScreenWidth();
  const int screenHeight = renderer.getScreenHeight();
  const bool cropToFill = SETTINGS.sleepScreenCoverMode == SystemSetting::SLEEP_SCREEN_COVER_MODE::FIT;
  PngRender png(renderer);

#if FREEINK_DEVICE_METALIO_EINK4_PLUS
  // Transparent pixels are skipped by the PNG renderer. Start Metalio from
  // paper so they cannot retain gray from the previous page or image.
  renderer.clearScreen(0xFF);
#else
  renderer.syncWriteBufferFromActive();
#endif

  renderer.setRenderMode(GfxRenderer::BW);
  if (!png.fromPath(imagePath, 0, 0, screenWidth, screenHeight, cropToFill, ImageRenderMode::TwoBit, 0.5f, nullptr,
                    true, 0.5f, sleepImageQualityEnabled())) {
    return false;
  }

  if (!sleepTwoBitEnabled()) {
    renderer.displayBuffer(sleepScreenRefreshMode());
    return true;
  }

  renderer.displayGrayscaleBase(sleepImageQualityEnabled() ? HalDisplay::HALF_REFRESH : HalDisplay::FAST_REFRESH);

  renderer.clearScreen(0x00);
  renderer.setRenderMode(GfxRenderer::GRAYSCALE_LSB);
  if (!png.fromPath(imagePath, 0, 0, screenWidth, screenHeight, cropToFill, ImageRenderMode::TwoBit, 0.5f, nullptr,
                    true, 0.5f, sleepImageQualityEnabled())) {
    renderer.setRenderMode(GfxRenderer::BW);
    return true;
  }
  renderer.copyGrayscaleLsbBuffers();

  renderer.clearScreen(0x00);
  renderer.setRenderMode(GfxRenderer::GRAYSCALE_MSB);
  if (!png.fromPath(imagePath, 0, 0, screenWidth, screenHeight, cropToFill, ImageRenderMode::TwoBit, 0.5f, nullptr,
                    true, 0.5f, sleepImageQualityEnabled())) {
    renderer.setRenderMode(GfxRenderer::BW);
    return true;
  }
  renderer.copyGrayscaleMsbBuffers();

  renderer.displayGrayBuffer(false);
  renderer.setRenderMode(GfxRenderer::BW);
  renderer.cleanupGrayscaleWithFrameBuffer();
  return true;
}

void recordSleepImageUsed() {
  APP_STATE.lastSleepImage++;
  APP_STATE.saveToFile();
}

bool randomSleepImageEnabled() { return SETTINGS.sleepCustomBmp[0] == '\0'; }

std::string pathForFixedSleepBmp() {
  if (SETTINGS.sleepCustomBmp[0] == '\0') {
    return "";
  }
  if (strcmp(SETTINGS.sleepCustomBmp, "/sleep.bmp") == 0) return SdMan.exists("/sleep.bmp") ? "/sleep.bmp" : "";
  if (strcmp(SETTINGS.sleepCustomBmp, "/sleep.jpg") == 0) return SdMan.exists("/sleep.jpg") ? "/sleep.jpg" : "";
  if (strcmp(SETTINGS.sleepCustomBmp, "/sleep.jpeg") == 0) return SdMan.exists("/sleep.jpeg") ? "/sleep.jpeg" : "";
  if (strcmp(SETTINGS.sleepCustomBmp, "/sleep.png") == 0) return SdMan.exists("/sleep.png") ? "/sleep.png" : "";
  if (strncmp(SETTINGS.sleepCustomBmp, "/sleep/", 7) == 0) {
    return SdMan.exists(SETTINGS.sleepCustomBmp) ? SETTINGS.sleepCustomBmp : "";
  }
  const std::string path = std::string("/sleep/") + SETTINGS.sleepCustomBmp;
  if (SdMan.exists(path.c_str())) {
    return path;
  }
  return "";
}

std::vector<std::string> listSleepImagePaths() {
  std::vector<std::string> paths;
  auto dir = SdMan.open("/sleep");

  if (dir && dir.isDirectory()) {
    char name[256];
    while (auto file = dir.openNextFile()) {
      file.getName(name, sizeof(name));
      std::string filename = name;
      if (filename[0] != '.' && isSupportedSleepImageFile(filename)) {
        paths.push_back("/sleep/" + filename);
      }
      file.close();
    }
    dir.close();
  }

  std::sort(paths.begin(), paths.end());
  return paths;
}

uint32_t mixSleepImageSeed(uint32_t value) {
  value ^= value >> 16;
  value *= 0x7feb352dU;
  value ^= value >> 15;
  value *= 0x846ca68bU;
  value ^= value >> 16;
  return value;
}

uint32_t newSleepImageShuffleSeed() {
  uint32_t seed = esp_random() ^ micros() ^ (millis() << 16);
  if (seed == 0) {
    seed = 0x9e3779b9U;
  }
  return seed;
}

size_t gcdSize(size_t a, size_t b) {
  while (b != 0) {
    const size_t r = a % b;
    a = b;
    b = r;
  }
  return a;
}

size_t sleepImageStepForCount(const uint32_t seed, const size_t count) {
  if (count <= 1) {
    return 0;
  }

  size_t step = (mixSleepImageSeed(seed ^ 0x85ebca6bU) % (count - 1)) + 1;
  while (gcdSize(step, count) != 1) {
    step++;
    if (step >= count) {
      step = 1;
    }
  }
  return step;
}

size_t sleepImageIndexForPosition(const uint32_t seed, const uint32_t position, const size_t count) {
  if (count <= 1) {
    return 0;
  }

  const size_t offset = mixSleepImageSeed(seed ^ 0xc2b2ae35U) % count;
  const size_t step = sleepImageStepForCount(seed, count);
  return (offset + (static_cast<size_t>(position) % count) * step) % count;
}

void beginNewSleepImageCycleIfNeeded(const size_t count) {
  if (count <= 1) {
    if (APP_STATE.sleepImageShuffleSeed == 0) {
      APP_STATE.sleepImageShuffleSeed = newSleepImageShuffleSeed();
    }
    return;
  }

  if (APP_STATE.sleepImageShuffleSeed == 0) {
    APP_STATE.sleepImageShuffleSeed = newSleepImageShuffleSeed();
  }

  if (APP_STATE.lastSleepImage % count != 0) {
    return;
  }

  const uint32_t previousSeed = APP_STATE.sleepImageShuffleSeed;
  const size_t previousIndex = APP_STATE.lastSleepImage == 0
                                   ? count
                                   : sleepImageIndexForPosition(previousSeed, APP_STATE.lastSleepImage - 1, count);
  uint32_t nextSeed = previousSeed;

  for (int attempts = 0; attempts < 8; ++attempts) {
    nextSeed = newSleepImageShuffleSeed();
    const size_t nextIndex = sleepImageIndexForPosition(nextSeed, 0, count);
    if (previousIndex >= count || nextIndex != previousIndex) {
      break;
    }
  }

  APP_STATE.sleepImageShuffleSeed = nextSeed;
}

std::string pickSleepBmpPath() {
  if (!randomSleepImageEnabled()) {
    return pathForFixedSleepBmp();
  }

  const std::vector<std::string> sleepImages = listSleepImagePaths();
  if (!sleepImages.empty()) {
    beginNewSleepImageCycleIfNeeded(sleepImages.size());
    return sleepImages[sleepImageIndexForPosition(APP_STATE.sleepImageShuffleSeed, APP_STATE.lastSleepImage,
                                                  sleepImages.size())];
  }
  if (SdMan.exists("/sleep.bmp")) {
    return "/sleep.bmp";
  }
  if (SdMan.exists("/sleep.jpg")) {
    return "/sleep.jpg";
  }
  if (SdMan.exists("/sleep.jpeg")) {
    return "/sleep.jpeg";
  }
  if (SdMan.exists("/sleep.png")) {
    return "/sleep.png";
  }
  return "";
}

std::string resolveLastReadCoverPathForSleep(const std::string& path) {
  std::string coverPath;

  if (StringUtils::checkFileExtension(path, ".epub")) {
    Epub book(path, "/.metadata/epub");
    if (book.load()) {
      const bool cropped = false;
      const std::string coverJpegPath = book.getCoverJpegPath(cropped);
      const std::string coverPngPath = book.getCoverPngPath(cropped);
      const std::string coverBmpPath = book.getCoverBmpPath(cropped);
      const bool sourceIsPng = StringUtils::checkFileExtension(book.getCoverItemHref(), ".png");
      coverPath = sourceIsPng && SdMan.exists(coverPngPath.c_str()) ? coverPngPath
                  : SdMan.exists(coverJpegPath.c_str())             ? coverJpegPath
                  : SdMan.exists(coverPngPath.c_str())              ? coverPngPath
                                                                    : coverBmpPath;
      if (sourceIsPng && !SdMan.exists(coverPngPath.c_str())) {
        SdMan.remove(coverBmpPath.c_str());
        book.generateCoverBmp(cropped);
        coverPath = coverPngPath;
      }
      if (!SdMan.exists(coverPath.c_str())) {
        book.generateCoverBmp(cropped);
        coverPath = sourceIsPng && SdMan.exists(coverPngPath.c_str()) ? coverPngPath
                    : SdMan.exists(coverJpegPath.c_str())             ? coverJpegPath
                    : SdMan.exists(coverPngPath.c_str())              ? coverPngPath
                                                                      : coverBmpPath;
      }
      if (!SdMan.exists(coverPath.c_str())) {
        coverPath.clear();
      }
    }
  }

  if (StringUtils::checkFileExtension(path, ".xtc") || StringUtils::checkFileExtension(path, ".xtch")) {
    Xtc book(path, "/.metadata/xtc");
    if (book.load()) {
      book.setupCacheDir();
      if (!SdMan.exists(book.getCoverBmpPath().c_str())) {
        book.generateCoverBmp();
      }
      if (SdMan.exists(book.getCoverBmpPath().c_str())) {
        coverPath = book.getCoverBmpPath();
      }
    }
  }

  if (StringUtils::checkFileExtension(path, ".txt")) {
    Txt book(path, "/.system");
    if (book.load() && book.generateCoverBmp()) {
      coverPath = book.getCoverBmpPath();
    }
  }

  return coverPath;
}

}

/**
 * @brief Initializes and renders the sleep screen when activity becomes active.
 *
 * Selects and renders the appropriate sleep screen based on the current
 * sleep screen mode setting (transparent, blank, custom, cover, or default).
 */
void SleepActivity::onEnter() {
  Activity::onEnter();

#if FREEINK_DEVICE_PICCO
  const bool sliderLocked = SETTINGS.piccoToggleMode == SystemSetting::PICCO_TOGGLE_LOCK && gpio.isSliderLocked();
  if (sliderLocked) {
    renderer.setRenderMode(GfxRenderer::BW);
    // Compose into the B/W image and both grayscale planes. A later window
    // refresh would replace a grayscale wallpaper with an older B/W baseline.
    renderer.setFrameOverlay([](void* context) {
      static_cast<SleepActivity*>(context)->renderSliderLockHint();
    }, this);
  }
#endif

  const uint8_t themeSleepMode = HomeTheme::sleep().sleepScreenMode;
  if (themeSleepMode == SystemSetting::CUSTOM || themeSleepMode == SystemSetting::COVER ||
      themeSleepMode == SystemSetting::TRANSPARENT) {
    SETTINGS.sleepScreen = themeSleepMode;
    SETTINGS.setSleepCustomBmpFromInput(HomeTheme::sleep().sleepCustomBmp);
  }

  const bool preclearSleepImage = (BoardConfig::ACTIVE.displayController == BoardConfig::DisplayController::UC8179 ||
#if defined(SIMULATOR)
                                   false) &&
#else
                                   false) &&
#endif
                                  (SETTINGS.sleepScreen == SystemSetting::SLEEP_SCREEN_MODE::CUSTOM ||
                                   SETTINGS.sleepScreen == SystemSetting::SLEEP_SCREEN_MODE::COVER);
  if (preclearSleepImage) {
    prepareSleepImageBuffer(renderer);
    renderer.displayBuffer();
  }

  switch (SETTINGS.sleepScreen) {
    case SystemSetting::SLEEP_SCREEN_MODE::TRANSPARENT:
      renderTransparentSleepScreen();
      break;
    case SystemSetting::SLEEP_SCREEN_MODE::BLANK:
      renderBlankSleepScreen();
      break;
    case SystemSetting::SLEEP_SCREEN_MODE::CUSTOM:
      renderCustomSleepScreen();
      break;
    case SystemSetting::SLEEP_SCREEN_MODE::COVER:
      renderCoverSleepScreen();
      break;
    case SystemSetting::SLEEP_SCREEN_MODE::WIDGET:
      renderWidgetSleepScreen();
      break;
    default:
      renderDefaultSleepScreen();
      break;
  }

#if FREEINK_DEVICE_PICCO
  if (sliderLocked) renderer.setFrameOverlay(nullptr, nullptr);
#endif
}

/**
 * @brief Draws a "locked" pill into the current sleep image plane.
 *
 * Called by the frame overlay before each image submission. Keep the current
 * render mode and buffer: grayscale planes must retain the selected wallpaper.
 */
void SleepActivity::renderSliderLockHint() const {
  static constexpr const char* kHint = "Locked \xC2\xB7 slide up to unlock";
  static constexpr int kPadX = 18;
  static constexpr int kPadY = 10;
  static constexpr int kBottomMargin = 28;

  const int font = systemFontId();
  const int textWidth = renderer.text.getWidth(font, kHint, EpdFontFamily::BOLD);
  const int lineHeight = renderer.text.getLineHeight(font);
  const int width = textWidth + 2 * kPadX;
  const int height = lineHeight + 2 * kPadY;
  const int x = (renderer.getScreenWidth() - width) / 2;
  const int y = renderer.getScreenHeight() - height - kBottomMargin;

  renderer.rectangle.fill(x, y, width, height, false, true);
  renderer.rectangle.render(x, y, width, height, true, true);
  renderer.rectangle.render(x + 1, y + 1, width - 2, height - 2, true, true);
  renderer.text.render(font, x + kPadX, y + kPadY, kHint, true, EpdFontFamily::BOLD);
}

/**
 * @brief Renders a custom sleep screen from user-provided images.
 *
 * Uses a fixed image from settings when set; otherwise picks randomly from /sleep/
 * and SD-root sleep.bmp/jpg/jpeg. Falls back to default sleep screen if no images are found.
 */
void SleepActivity::renderCustomSleepScreen() const {
  const std::string imagePath = pickSleepBmpPath();
  if (!imagePath.empty()) {
    if (randomSleepImageEnabled()) {
      recordSleepImageUsed();
    }

    if (isSleepImagePathRaster(imagePath)) {
      prepareSleepImageBuffer(renderer);
      ImageRender::Options options = sleepImageOptions();
      if (ImageRender::create(renderer, imagePath)
              .render(0, 0, renderer.getScreenWidth(), renderer.getScreenHeight(), options)) {
        if (!sleepImageQualityEnabled()) renderer.displayBuffer(sleepScreenRefreshMode());
        runSleepImageTwoBitPasses(renderer, imagePath, options);
        return;
      }
    }
    FsFile file;
    if (SdMan.openFileForRead("SLP", imagePath, file)) {
      Bitmap bitmap(file);
      if (bitmap.parseHeaders() == BmpReaderError::Ok) {
        if (SETTINGS.sleepScreenCoverMode == SystemSetting::SLEEP_SCREEN_COVER_MODE::FIT) {
          renderFill(bitmap);
        } else {
          renderBitmapSleepScreen(bitmap);
        }
        file.close();
        return;
      }
      file.close();
    }
  }

  renderDefaultSleepScreen();
}

/**
 * @brief Renders a transparent overlay sleep screen.
 *
 * Displays a semi-transparent image overlay on top of the current screen content.
 */
void SleepActivity::renderTransparentSleepScreen() const {
  const std::string imagePath = pickSleepBmpPath();
  if (!imagePath.empty()) {
    if (randomSleepImageEnabled()) {
      recordSleepImageUsed();
    }
    const bool preserveTransparency = StringUtils::checkFileExtension(imagePath, ".png");
    if (preserveTransparency) {
      if (renderTransparentPngSleepScreen(renderer, imagePath)) {
        return;
      }
    }
    const bool removeBackground = sleepImageQualityEnabled() && !preserveTransparency;
    if (isSleepImagePathRaster(imagePath)) {
      ImageRender::Options options = sleepImageOptions(/*allowQuality=*/false);
      options.useDisplayCache = removeBackground;
      options.preserveTransparency = preserveTransparency;
      if (removeBackground) {
        renderer.clearScreen();
      }
      if (ImageRender::create(renderer, imagePath)
              .render(0, 0, renderer.getScreenWidth(), renderer.getScreenHeight(), options)) {
        renderer.displayBuffer(sleepScreenRefreshMode());
        runSleepImageTwoBitPasses(renderer, imagePath, options, /*allowQuality=*/false);
        return;
      }
    }
    FsFile file;
    if (SdMan.openFileForRead("SLP", imagePath, file)) {
      Bitmap bitmap(file);
      if (bitmap.parseHeaders() == BmpReaderError::Ok) {
        if (removeBackground) {
          renderer.clearScreen();
        }
        renderer.bitmap.transparent(bitmap, 0, 0, renderer.getScreenWidth(), renderer.getScreenHeight(), 1);
        renderer.displayBuffer(sleepScreenRefreshMode());
        return;
      }
    }
  }

  renderDefaultSleepScreen();
}

/**
 * @brief Renders the cover of the last opened book as sleep screen.
 *
 * Extracts and displays the cover image from the most recently opened book
 * (EPUB, XTC, or TXT format). Applies cropping or scaling based on settings.
 */
void SleepActivity::renderCoverSleepScreen() const {
  if (APP_STATE.lastRead.empty()) {
    return renderCustomSleepScreen();
  }

  const std::string coverPath = resolveLastReadCoverPathForSleep(APP_STATE.lastRead);

  if (!coverPath.empty() && isSleepImagePathRaster(coverPath)) {
    prepareSleepImageBuffer(renderer);
    ImageRender::Options options = sleepImageOptions();
    const ImageRender image = ImageRender::create(renderer, coverPath);
    if (!hasSleepImageDisplayCache(renderer, coverPath, options)) {
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
      renderer.clearScreen();
#else
      ScreenComponents::drawLoadingPopup(renderer);
#endif
    }
    if (sleepTwoBitEnabled()) {
      if (image.displayGrayscale(0, 0, renderer.getScreenWidth(), renderer.getScreenHeight(), options, true)) {
        return;
      }
    } else if (image.render(0, 0, renderer.getScreenWidth(), renderer.getScreenHeight(), options)) {
      renderer.displayBuffer(sleepScreenRefreshMode());
      return;
    }
    return renderCustomSleepScreen();
  }

  FsFile file;
  if (!coverPath.empty() && SdMan.openFileForRead("SLP", coverPath, file)) {
    Bitmap bitmap(file);
    if (bitmap.parseHeaders() == BmpReaderError::Ok) {
      if (SETTINGS.sleepScreenCoverMode == SystemSetting::SLEEP_SCREEN_COVER_MODE::FIT) {
        renderFill(bitmap);
      } else {
        renderBitmapSleepScreen(bitmap);
      }
    }
    file.close();
    return;
  }

  renderCustomSleepScreen();
}

void SleepActivity::renderFill(const Bitmap& bitmap) const {
  const int pageWidth = renderer.getScreenWidth();
  const int pageHeight = renderer.getScreenHeight();
  float cropX = 0.0f;
  float cropY = 0.0f;
  constexpr int x = 0;
  constexpr int y = 0;

  const float iw = static_cast<float>(bitmap.getWidth());
  const float ih = static_cast<float>(bitmap.getHeight());
  if (iw > 0.f && ih > 0.f) {
    const float ir = iw / ih;
    const float tr = static_cast<float>(pageWidth) / static_cast<float>(pageHeight);
    if (ir > tr) {
      cropX = 1.0f - (tr / ir);
    } else if (ir < tr) {
      cropY = 1.0f - (ir / tr);
    }
  }

  renderer.clearScreen();

  const bool hasTwoBit = bitmap.hasGreyscale() && sleepTwoBitEnabled();

  constexpr bool kCoverFill = true;
  renderer.bitmap.sleepScreen(bitmap, x, y, pageWidth, pageHeight, cropX, cropY, kCoverFill, sleepImageRenderMode());

  submitSleepBitmapBase(renderer, hasTwoBit);

  if (hasTwoBit) {
    const bool quality = sleepImageQualityEnabled();
    if (quality) {
      renderer.renderGrayscalePasses(true, false, [&] {
        bitmap.rewindToData();
        renderer.clearScreen(0xFF);
        renderer.bitmap.sleepScreen(bitmap, x, y, pageWidth, pageHeight, cropX, cropY, kCoverFill,
                                    ImageRenderMode::TwoBit);
      });
    } else {
      bitmap.rewindToData();
      renderer.clearScreen(0x00);
      renderer.setRenderMode(GfxRenderer::GRAYSCALE_LSB);
      renderer.bitmap.sleepScreen(bitmap, x, y, pageWidth, pageHeight, cropX, cropY, kCoverFill,
                                  ImageRenderMode::TwoBit);
      renderer.copyGrayscaleLsbBuffers();

      bitmap.rewindToData();
      renderer.clearScreen(0x00);
      renderer.setRenderMode(GfxRenderer::GRAYSCALE_MSB);
      renderer.bitmap.sleepScreen(bitmap, x, y, pageWidth, pageHeight, cropX, cropY, kCoverFill,
                                  ImageRenderMode::TwoBit);
      renderer.copyGrayscaleMsbBuffers();

      renderer.displayGrayBuffer(false);
      renderer.setRenderMode(GfxRenderer::BW);
      renderer.cleanupGrayscaleWithFrameBuffer();
    }
  }
}

void SleepActivity::renderBitmapSleepScreen(const Bitmap& bitmap, const bool preCroppedEpubCover) const {
  (void)preCroppedEpubCover;

  int x, y;
  const auto pageWidth = renderer.getScreenWidth();
  const auto pageHeight = renderer.getScreenHeight();
  float cropX = 0, cropY = 0;

  if (bitmap.getWidth() > pageWidth || bitmap.getHeight() > pageHeight) {
    float ratio = static_cast<float>(bitmap.getWidth()) / static_cast<float>(bitmap.getHeight());
    const float screenRatio = static_cast<float>(pageWidth) / static_cast<float>(pageHeight);

    if (ratio > screenRatio) {
      if (SETTINGS.sleepScreenCoverMode == SystemSetting::SLEEP_SCREEN_COVER_MODE::CROP) {
        cropX = 1.0f - (screenRatio / ratio);
        ratio = (1.0f - cropX) * static_cast<float>(bitmap.getWidth()) / static_cast<float>(bitmap.getHeight());
      }
      x = 0;
      y = static_cast<int>(std::round((static_cast<float>(pageHeight) - static_cast<float>(pageWidth) / ratio) / 2));
    } else {
      if (SETTINGS.sleepScreenCoverMode == SystemSetting::SLEEP_SCREEN_COVER_MODE::CROP) {
        cropY = 1.0f - (ratio / screenRatio);
        ratio = static_cast<float>(bitmap.getWidth()) / ((1.0f - cropY) * static_cast<float>(bitmap.getHeight()));
      }
      x = static_cast<int>(std::round((static_cast<float>(pageWidth) - static_cast<float>(pageHeight) * ratio) / 2));
      y = 0;
    }
  } else {
    x = (pageWidth - bitmap.getWidth()) / 2;
    y = (pageHeight - bitmap.getHeight()) / 2;
  }

  renderer.clearScreen();

  const bool coverFill = SETTINGS.sleepScreenCoverMode == SystemSetting::SLEEP_SCREEN_COVER_MODE::FIT;
  const bool hasTwoBit = bitmap.hasGreyscale() && sleepTwoBitEnabled();

  renderer.bitmap.sleepScreen(bitmap, x, y, pageWidth, pageHeight, cropX, cropY, coverFill, sleepImageRenderMode());

  submitSleepBitmapBase(renderer, hasTwoBit);

  if (hasTwoBit) {
    const bool quality = sleepImageQualityEnabled();
    if (quality) {
      renderer.renderGrayscalePasses(true, false, [&] {
        bitmap.rewindToData();
        renderer.clearScreen(0xFF);
        renderer.bitmap.sleepScreen(bitmap, x, y, pageWidth, pageHeight, cropX, cropY, coverFill,
                                    ImageRenderMode::TwoBit);
      });
    } else {
      bitmap.rewindToData();
      renderer.clearScreen(0x00);
      renderer.setRenderMode(GfxRenderer::GRAYSCALE_LSB);
      renderer.bitmap.sleepScreen(bitmap, x, y, pageWidth, pageHeight, cropX, cropY, coverFill,
                                  ImageRenderMode::TwoBit);
      renderer.copyGrayscaleLsbBuffers();

      bitmap.rewindToData();
      renderer.clearScreen(0x00);
      renderer.setRenderMode(GfxRenderer::GRAYSCALE_MSB);
      renderer.bitmap.sleepScreen(bitmap, x, y, pageWidth, pageHeight, cropX, cropY, coverFill,
                                  ImageRenderMode::TwoBit);
      renderer.copyGrayscaleMsbBuffers();

      renderer.displayGrayBuffer(false);
      renderer.setRenderMode(GfxRenderer::BW);
      renderer.cleanupGrayscaleWithFrameBuffer();
    }
  }
}

/**
 * @brief Renders the default sleep screen with Corgi logo.
 *
 * Displays the CorgiSleep logo centered on the screen with optional inversion
 * based on sleep screen mode settings.
 */
void SleepActivity::renderDefaultSleepScreen() const {
  const auto pageWidth = renderer.getScreenWidth();
  const auto pageHeight = renderer.getScreenHeight();

  renderer.rectangle.fill(0, 0, renderer.getScreenWidth(), renderer.getScreenHeight());
  renderer.clearScreen();
  renderer.bitmap.icon(CorgiSleep, (pageWidth - 256) / 2, (pageHeight - 256) / 2, 256, 256);

  if (SETTINGS.sleepScreen != SystemSetting::SLEEP_SCREEN_MODE::LIGHT) {
    renderer.invertScreen();
  }

  renderer.displayBuffer(sleepScreenRefreshMode());
}

void SleepActivity::renderWidgetSleepScreen() const {
  HomeTheme::load();
  renderer.clearScreen(0xff);
  widgetLayout_.renderSleep(HomeTheme::sleep());
  renderer.displayBuffer(sleepScreenRefreshMode());
}

/**
 * @brief Renders a completely blank sleep screen.
 *
 * Clears the screen to save power and prevent screen burn-in during sleep.
 */
void SleepActivity::renderBlankSleepScreen() const {
  renderer.clearScreen();
  renderer.displayBuffer(sleepScreenRefreshMode());
}
