#include "Mp3ReaderActivity.h"

#include <Arduino.h>
#include <BitmapRender.h>
#include <HalDisplay.h>
#include <GfxRenderer.h>
#include <ImageRender.h>
#include <SDCardManager.h>

#include <algorithm>
#include <cstdio>
#include <cstdint>
#include <functional>
#include <string>

#include "system/Fonts.h"
#include "system/MappedInputManager.h"
#include "system/ScreenComponents.h"
#include "system/CrashLog.h"
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
#include "activity/page/navigation/LightDrawer.h"
#endif
#include "images/ContinuousPlayIcon.h"
#include "images/SkipBack10Icon.h"
#include "images/SkipForward10Icon.h"
#include "images/SkipForwardIcon.h"
#include "images/VolumeIcon.h"
#include "util/AudioFolderCover.h"
#include "util/SdIoMutex.h"

namespace {

constexpr uint32_t kAudioProgressMagic = 0x52505541;  // "AUPR"
constexpr uint32_t kAudioProgressVersion = 1;
constexpr uint32_t kAudioContinuousMagic = 0x434F4E54;  // "CONT"
constexpr uint32_t kAudioContinuousVersion = 1;
constexpr uint32_t kAudioTocMagic = 0x434F5441;  // "ATOC"
constexpr uint32_t kAudioTocVersion = 1;
constexpr uint32_t kAudioTocMaxEntries = 256;
constexpr int kAudioTocRowHeight = 40;
constexpr int kAudioTocPageInset = 20;
constexpr int kAudioTocBottomInset = 10;
constexpr int kAudioTocMaxVisibleRows = 5;

struct AudioProgressRecord {
  uint32_t magic = kAudioProgressMagic;
  uint32_t version = kAudioProgressVersion;
  uint32_t positionMs = 0;
  uint32_t durationMs = 0;
};

struct AudioContinuousRecord {
  uint32_t magic = kAudioContinuousMagic;
  uint32_t version = kAudioContinuousVersion;
  uint8_t enabled = 0;
};

struct AudioTocLayout {
  int sheetTop = 0;
  int listTop = 0;
  int rowHeight = 0;
  int visibleRows = 1;
  int pageInset = 0;
};

std::string audioProgressDirectory(const std::string& path) {
  return "/.metadata/audio/" + std::to_string(std::hash<std::string>{}(path));
}

std::string audioProgressPath(const std::string& path) {
  return audioProgressDirectory(path) + "/progress.bin";
}

constexpr const char* kAudioContinuousPath = "/.metadata/audio/continuous.bin";

std::string audioDisplayTitle(const std::string& path) {
  std::string title = path;
  const size_t separator = title.find_last_of("/\\");
  if (separator != std::string::npos) title.erase(0, separator + 1);
  const size_t extension = title.find_last_of('.');
  if (extension != std::string::npos && extension > 0) title.erase(extension);
  return title;
}

std::string audioDirectory(const std::string& path) {
  const size_t separator = path.find_last_of("/\\");
  if (separator == std::string::npos || separator == 0) return "/";
  return path.substr(0, separator);
}

std::string audioBaseName(const std::string& path) {
  const size_t separator = path.find_last_of("/\\");
  return separator == std::string::npos ? path : path.substr(separator + 1);
}

std::string audioTocPath(const std::string& path) {
  const std::string directory = audioDirectory(path);
  return directory == "/" ? "/toc.bin" : directory + "/toc.bin";
}

std::string audioPathInDirectory(const std::string& directory, const std::string& name) {
  return directory == "/" ? "/" + name : directory + "/" + name;
}

void drawDitheredSelection(const GfxRenderer& renderer, const int x, const int y, const int width,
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

AudioTocLayout calculateAudioTocLayout(const GfxRenderer& renderer, const size_t entryCount) {
  const int width = renderer.getScreenWidth();
  const int height = renderer.getScreenHeight();
  const float scale = std::min(static_cast<float>(width) / 240.0f, static_cast<float>(height) / 398.0f);
  const auto scaled = [&](const int value) { return static_cast<int>(value * scale + 0.5f); };
  AudioTocLayout layout;
  layout.rowHeight = std::max(scaled(kAudioTocRowHeight), 28);
  layout.pageInset = std::max(scaled(kAudioTocPageInset), 20);
  const int headerHeight = scaled(91);
  const int bottomInset = scaled(kAudioTocBottomInset);
  const int rowsShown = std::max(1, std::min(static_cast<int>(entryCount), kAudioTocMaxVisibleRows));
  const int contentHeight = headerHeight + rowsShown * layout.rowHeight + bottomInset;
  layout.sheetTop = std::max(layout.pageInset, height - contentHeight);
  layout.listTop = layout.sheetTop + headerHeight;
  layout.visibleRows = std::max(1, (height - layout.listTop - bottomInset) / layout.rowHeight);
  return layout;
}

void formatPlaybackTime(char* buffer, const size_t bufferSize, const uint32_t timeMs, const bool remaining) {
  const uint32_t totalSeconds = timeMs / 1000UL;
  const uint32_t hours = totalSeconds / 3600UL;
  const uint32_t minutes = (totalSeconds / 60UL) % 60UL;
  const uint32_t seconds = totalSeconds % 60UL;
  const char* prefix = remaining ? "-" : "";
  if (hours > 0) {
    std::snprintf(buffer, bufferSize, "%s%lu:%02lu:%02lu", prefix, static_cast<unsigned long>(hours),
                  static_cast<unsigned long>(minutes), static_cast<unsigned long>(seconds));
  } else {
    std::snprintf(buffer, bufferSize, "%s%lu:%02lu", prefix, static_cast<unsigned long>(totalSeconds / 60UL),
                  static_cast<unsigned long>(seconds));
  }
}

BitmapRender::RoundedOutside audioCoverRoundedOutside() {
  if (SETTINGS.bitmapRoundedCorners == 2) return BitmapRender::RoundedOutside::SubtlePaperOutside;
  if (SETTINGS.bitmapRoundedCorners != 0) return BitmapRender::RoundedOutside::PaperOutside;
  return BitmapRender::RoundedOutside::None;
}

void drawPlaybackProgress(const GfxRenderer& renderer, const uint32_t positionMs, const uint32_t durationMs,
                          const bool clearRow) {
  const int width = renderer.getScreenWidth();
  const int height = renderer.getScreenHeight();
  const float sx = static_cast<float>(width) / 240.0f;
  const float sy = static_cast<float>(height) / 398.0f;
  const auto x = [&](const int value) { return static_cast<int>(value * sx + 0.5f); };
  const auto y = [&](const int value) { return static_cast<int>(value * sy + 0.5f); };
  const int progressLeft = x(17);
  const int progressRight = x(223);
  const int progressY = y(289);
  if (clearRow) {
    renderer.rectangle.fill(x(12), y(279), x(216), y(34), static_cast<int>(GfxRenderer::FillTone::Paper));
  }

  const uint32_t boundedPosition = durationMs == 0 ? 0 : std::min(positionMs, durationMs);
  const int markerX = durationMs == 0
                          ? progressLeft
                          : progressLeft + static_cast<int>((progressRight - progressLeft) *
                                                            (static_cast<uint64_t>(boundedPosition) * 1000ULL /
                                                             durationMs) /
                                                            1000ULL);
  constexpr int activeTrackHeight = 8;
  constexpr int inactiveTrackHeight = 4;
  if (markerX > progressLeft) {
    renderer.rectangle.fill(progressLeft, progressY - y(activeTrackHeight) / 2, markerX - progressLeft,
                            y(activeTrackHeight), static_cast<int>(GfxRenderer::FillTone::Ink), true);
  }
  if (markerX < progressRight) {
    renderer.rectangle.fill(markerX, progressY - y(inactiveTrackHeight) / 2, progressRight - markerX,
                            y(inactiveTrackHeight), static_cast<int>(GfxRenderer::FillTone::Gray), true);
  }
  renderer.circle.render(markerX, progressY, x(6), true);
  renderer.circle.render(markerX, progressY, x(4), false);

  char currentText[16] = "0:00";
  formatPlaybackTime(currentText, sizeof(currentText), boundedPosition, false);
  char totalText[16] = "--:--";
  if (durationMs > 0) formatPlaybackTime(totalText, sizeof(totalText), durationMs, true);
  const int smallFont = systemFontIdForPointSize(static_cast<int>(7 * sx));
  renderer.text.renderGray(smallFont, x(20), y(298), currentText);
  renderer.text.renderGray(smallFont, width - x(20) - renderer.text.getWidth(smallFont, totalText), y(298), totalText);
}

}  // namespace

void Mp3ReaderActivity::renderMessage(const char* message, const bool loading) {
  renderer.clearScreen();
  const int centerX = renderer.getScreenWidth() / 2;
  const int centerY = renderer.getScreenHeight() / 2;
  if (loading) ScreenComponents::drawThreeToneLoadingIndicator(renderer, centerX, centerY - 28);
  renderer.text.centered(systemFontIdForPointSize(12), centerY + (loading ? 12 : 0), message, true);
  renderer.displayBuffer(HalDisplay::FAST_REFRESH);
}

bool Mp3ReaderActivity::loadProgress(uint32_t& positionMs) const {
  positionMs = 0;
  const std::string path = audioProgressPath(path_);
  FsFile file;
  SdIoMutex::Lock lock;
  if (!SdMan.openFileForRead("AUDIOPROG", path.c_str(), file)) {
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
    INX_SERIAL.printf("[%lu] [AUDIO][PROGRESS] no saved position path=%s\n", static_cast<unsigned long>(millis()),
                      path.c_str());
#endif
    return false;
  }

  AudioProgressRecord record;
  const bool readOk = file.read(&record, sizeof(record)) == sizeof(record);
  file.close();
  if (!readOk || record.magic != kAudioProgressMagic || record.version != kAudioProgressVersion) {
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
    INX_SERIAL.printf("[%lu] [AUDIO][PROGRESS] saved position invalid path=%s\n", static_cast<unsigned long>(millis()),
                      path.c_str());
#endif
    return false;
  }
  if (durationMs_ > 0 && record.durationMs > 0 && record.durationMs != durationMs_) {
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
    INX_SERIAL.printf("[%lu] [AUDIO][PROGRESS] duration mismatch saved=%lu current=%lu\n",
                      static_cast<unsigned long>(millis()), static_cast<unsigned long>(record.durationMs),
                      static_cast<unsigned long>(durationMs_));
#endif
    return false;
  }
  positionMs = durationMs_ > 0 ? std::min(record.positionMs, durationMs_) : record.positionMs;
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
  INX_SERIAL.printf("[%lu] [AUDIO][PROGRESS] loaded position_ms=%lu/%lu path=%s\n",
                    static_cast<unsigned long>(millis()), static_cast<unsigned long>(positionMs),
                    static_cast<unsigned long>(durationMs_), path.c_str());
#endif
  return true;
}

void Mp3ReaderActivity::saveProgress() const {
  if (path_.empty() || durationMs_ == 0) return;
  const std::string directory = audioProgressDirectory(path_);
  const std::string progressPath = audioProgressPath(path_);
  const std::string temporaryPath = progressPath + ".part";
  const AudioProgressRecord record{kAudioProgressMagic, kAudioProgressVersion,
                                   std::min(playbackPositionMs_.load(), durationMs_), durationMs_};

  SdIoMutex::Lock lock;
  if (!SdMan.exists("/.metadata/audio")) SdMan.mkdir("/.metadata/audio");
  if (!SdMan.exists(directory.c_str())) SdMan.mkdir(directory.c_str());
  SdMan.remove(temporaryPath.c_str());

  FsFile file;
  if (!SdMan.openFileForWrite("AUDIOPROG", temporaryPath.c_str(), file)) {
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
    INX_SERIAL.printf("[%lu] [AUDIO][PROGRESS] save open failed path=%s\n", static_cast<unsigned long>(millis()),
                      temporaryPath.c_str());
#endif
    return;
  }
  const bool writeOk = file.write(&record, sizeof(record)) == sizeof(record);
  file.close();
  if (writeOk) SdMan.remove(progressPath.c_str());
  const bool renamed = writeOk && SdMan.rename(temporaryPath.c_str(), progressPath.c_str());
  if (!renamed) {
    SdMan.remove(temporaryPath.c_str());
  }
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
  INX_SERIAL.printf("[%lu] [AUDIO][PROGRESS] save %s position_ms=%lu/%lu path=%s\n",
                    static_cast<unsigned long>(millis()), renamed ? "ok" : "failed",
                    static_cast<unsigned long>(record.positionMs), static_cast<unsigned long>(record.durationMs),
                    progressPath.c_str());
#endif
}

bool Mp3ReaderActivity::loadContinuousPlayback() const {
  FsFile file;
  SdIoMutex::Lock lock;
  if (!SdMan.openFileForRead("AUDIOCONT", kAudioContinuousPath, file)) return false;

  AudioContinuousRecord record;
  const bool readOk = file.read(&record, sizeof(record)) == sizeof(record);
  file.close();
  if (!readOk || record.magic != kAudioContinuousMagic || record.version != kAudioContinuousVersion) return false;
  return record.enabled != 0;
}

void Mp3ReaderActivity::saveContinuousPlayback() const {
  const std::string temporaryPath = std::string(kAudioContinuousPath) + ".part";
  const AudioContinuousRecord record{kAudioContinuousMagic, kAudioContinuousVersion,
                                    static_cast<uint8_t>(continuousPlayback_ ? 1 : 0)};

  SdIoMutex::Lock lock;
  if (!SdMan.exists("/.metadata")) SdMan.mkdir("/.metadata");
  if (!SdMan.exists("/.metadata/audio")) SdMan.mkdir("/.metadata/audio");
  SdMan.remove(temporaryPath.c_str());

  FsFile file;
  if (!SdMan.openFileForWrite("AUDIOCONT", temporaryPath.c_str(), file)) return;
  const bool writeOk = file.write(&record, sizeof(record)) == sizeof(record);
  file.close();
  if (writeOk) SdMan.remove(kAudioContinuousPath);
  if (!writeOk || !SdMan.rename(temporaryPath.c_str(), kAudioContinuousPath)) {
    SdMan.remove(temporaryPath.c_str());
  }
}

void Mp3ReaderActivity::loadOrBuildToc() {
  tocEntries_.clear();
  const std::string directory = audioDirectory(path_);
  const std::string tocPath = audioTocPath(path_);

  SdIoMutex::Lock lock;
  bool loaded = false;
  FsFile tocFile;
  if (SdMan.openFileForRead("AUDIOTOC", tocPath.c_str(), tocFile)) {
    uint32_t magic = 0;
    uint32_t version = 0;
    uint32_t count = 0;
    bool valid = tocFile.read(&magic, sizeof(magic)) == sizeof(magic) &&
                 tocFile.read(&version, sizeof(version)) == sizeof(version) &&
                 tocFile.read(&count, sizeof(count)) == sizeof(count) && magic == kAudioTocMagic &&
                 version == kAudioTocVersion && count <= kAudioTocMaxEntries;
    for (uint32_t index = 0; valid && index < count; ++index) {
      uint32_t nameLength = 0;
      uint32_t sizeBytes = 0;
      valid = tocFile.read(&nameLength, sizeof(nameLength)) == sizeof(nameLength) && nameLength > 0 &&
              nameLength < 256 && tocFile.read(&sizeBytes, sizeof(sizeBytes)) == sizeof(sizeBytes);
      if (!valid) break;
      std::string name(nameLength, '\0');
      valid = tocFile.read(name.data(), nameLength) == nameLength;
      const std::string fullPath = audioPathInDirectory(directory, name);
      valid = valid && name.rfind("._", 0) != 0 && AudioFolderCover::isAudioPath(fullPath) &&
              SdMan.exists(fullPath.c_str());
      if (valid) tocEntries_.push_back({fullPath, name, sizeBytes});
    }
    tocFile.close();
    loaded = valid && tocEntries_.size() == count;
    if (!loaded) tocEntries_.clear();
  }

  if (!loaded) {
    FsFile directoryFile = SdMan.open(directory.c_str());
    if (directoryFile) {
      for (FsFile entry = directoryFile.openNextFile(); entry; entry = directoryFile.openNextFile()) {
        if (entry.isDirectory()) continue;
        char rawName[256] = {};
        if (!entry.getName(rawName, sizeof(rawName))) continue;
        const std::string name = audioBaseName(rawName);
        if (name.rfind("._", 0) == 0) continue;
        const std::string fullPath = audioPathInDirectory(directory, name);
        if (!AudioFolderCover::isAudioPath(fullPath)) continue;
        tocEntries_.push_back({fullPath, name, static_cast<uint32_t>(entry.size())});
      }
      directoryFile.close();
    }

    std::sort(tocEntries_.begin(), tocEntries_.end(),
              [](const TocEntry& left, const TocEntry& right) { return left.name < right.name; });

    const std::string temporaryPath = tocPath + ".part";
    SdMan.remove(temporaryPath.c_str());
    FsFile output = SdMan.open(temporaryPath.c_str(), O_WRITE | O_CREAT | O_TRUNC);
    bool writeOk = output && tocEntries_.size() <= kAudioTocMaxEntries;
    const uint32_t count = static_cast<uint32_t>(tocEntries_.size());
    if (writeOk) writeOk = output.write(&kAudioTocMagic, sizeof(kAudioTocMagic)) == sizeof(kAudioTocMagic);
    if (writeOk) writeOk = output.write(&kAudioTocVersion, sizeof(kAudioTocVersion)) == sizeof(kAudioTocVersion);
    if (writeOk) writeOk = output.write(&count, sizeof(count)) == sizeof(count);
    for (const TocEntry& entry : tocEntries_) {
      const uint32_t nameLength = static_cast<uint32_t>(entry.name.size());
      if (!writeOk || nameLength == 0 || nameLength >= 256) {
        writeOk = false;
        break;
      }
      writeOk = output.write(&nameLength, sizeof(nameLength)) == sizeof(nameLength) &&
                output.write(&entry.sizeBytes, sizeof(entry.sizeBytes)) == sizeof(entry.sizeBytes) &&
                output.write(entry.name.data(), nameLength) == nameLength;
    }
    if (output) output.close();
    if (writeOk) {
      SdMan.remove(tocPath.c_str());
      if (!SdMan.rename(temporaryPath.c_str(), tocPath.c_str())) SdMan.remove(temporaryPath.c_str());
    } else {
      SdMan.remove(temporaryPath.c_str());
    }
  }

#if FREEINK_DEVICE_METALIO_EINK4_PLUS
  INX_SERIAL.printf("[%lu] [AUDIO][TOC] %s path=%s entries=%lu\n", static_cast<unsigned long>(millis()),
                    loaded ? "loaded" : "built", tocPath.c_str(), static_cast<unsigned long>(tocEntries_.size()));
#endif
}

void Mp3ReaderActivity::failAndReturn(const char* message) {
  renderMessage(message, false);
  vTaskDelay(pdMS_TO_TICKS(1200));
  if (onGoBack_) onGoBack_();
}

void Mp3ReaderActivity::renderPlaybackScreen() {
  renderer.clearScreen();
  const int width = renderer.getScreenWidth();
  const int height = renderer.getScreenHeight();
  const float sx = static_cast<float>(width) / 240.0f;
  const float sy = static_cast<float>(height) / 398.0f;
  const auto x = [&](const int value) { return static_cast<int>(value * sx + 0.5f); };
  const auto y = [&](const int value) { return static_cast<int>(value * sy + 0.5f); };
  const auto renderCenteredAt = [&](const int font, const int cx, const int top, const char* text,
                                    const bool black = true, const EpdFontFamily::Style style = EpdFontFamily::REGULAR) {
    renderer.text.render(font, cx - renderer.text.getWidth(font, text, style) / 2, top, text, black, style);
  };

  // Reference layout is 240x398. Keep its proportions and spacing exactly,
  // scaling only for the panel's actual portrait resolution.
  renderer.rectangle.fill(0, 0, width, height, static_cast<int>(GfxRenderer::FillTone::Paper));
  const BitmapRender::RoundedOutside coverRoundedOutside = audioCoverRoundedOutside();
  const bool coverRounded = coverRoundedOutside != BitmapRender::RoundedOutside::None;
  const bool coverSubtle = coverRoundedOutside == BitmapRender::RoundedOutside::SubtlePaperOutside;
  renderer.rectangle.fill(x(21), y(18), x(197), y(196), false, coverRounded, coverSubtle);
  bool coverRendered = false;
  if (!coverPath_.empty()) {
    ImageRender::Options coverOptions;
    coverOptions.cropToFill = true;
    coverOptions.roundedOutside = coverRoundedOutside;
    coverOptions.useDisplayCache = true;
    coverOptions.asyncDisplayCache = true;
    coverRendered = ImageRender::create(renderer, coverPath_).render(x(21), y(18), x(197), y(196), coverOptions);
  }
  if (!coverRendered) {
    renderer.rectangle.fill(x(21), y(18), x(197), y(196), false, coverRounded, coverSubtle);
    renderer.rectangle.render(x(21), y(18), x(197), y(196), true, coverRounded, coverSubtle);
    const int coverFont = systemFontIdForPointSize(static_cast<int>(15 * sx));
    const std::string fallbackTitle = audioDisplayTitle(path_);
    const std::string displayTitle = renderer.text.truncate(coverFont, fallbackTitle.c_str(), x(160));
    renderCenteredAt(coverFont, x(120), y(103), displayTitle.c_str());
  } else {
    renderer.rectangle.render(x(21), y(18), x(197), y(196), true, coverRounded, coverSubtle);
  }

  const int titleFont = systemFontIdForPointSize(static_cast<int>(12 * sx));
  const int smallFont = systemFontIdForPointSize(static_cast<int>(7 * sx));
  std::string title = audioDisplayTitle(path_);
  title = renderer.text.truncate(titleFont, title.c_str(), x(170));
  renderer.text.render(titleFont, x(21), y(237), title.c_str(), true);
  renderer.text.renderGray(smallFont, x(21), y(262), audio_ ? audio_->formatName() : "Audiobook");

  // Continuous-play toggle. The selected state uses the same sparse dither
  // as the selected rows in the TOC drawer.
  const int continuousX = x(198);
  const int continuousY = y(236);
  const int continuousWidth = x(25);
  const int continuousHeight = y(26);
  if (continuousPlayback_) {
    const int selectionX = continuousX - x(4);
    const int selectionY = continuousY - y(4);
    const int selectionWidth = continuousWidth + x(8);
    const int selectionHeight = continuousHeight + y(8);
    drawDitheredSelection(renderer, selectionX, selectionY, selectionWidth, selectionHeight);
    renderer.bitmap.maskRoundedOutside(selectionX, selectionY, selectionWidth, selectionHeight,
                                       BitmapRender::RoundedOutside::SubtleSparseInkAlignedOutside);
  }
  renderer.bitmap.iconScaled(ContinuousPlayIcon, continuousX, continuousY, 60, 62, continuousWidth,
                             continuousHeight);

  drawPlaybackProgress(renderer, playbackPositionMs_.load(), durationMs_, false);

  constexpr int controlOffset = 10;
  const int controlY = y(339 + controlOffset);
  const int skip10Size = std::min(x(28), y(28));
  renderer.bitmap.iconScaled(SkipBack10Icon, x(16), y(325 + controlOffset), 114, 114, skip10Size, skip10Size);

  renderer.bitmap.iconScaled(SkipForwardIcon, x(60), y(327 + controlOffset), 90, 94, x(20), y(21),
                             BitmapRender::Orientation::Rotate180);

  renderer.circle.render(x(119), controlY, x(24), true);
  if (paused_.load()) {
    const int playX[] = {x(114), x(114), x(128)};
    const int playY[] = {y(331 + controlOffset), y(347 + controlOffset), y(339 + controlOffset)};
    renderer.polygon.render(playX, playY, 3, true, false);
  } else {
    renderer.rectangle.fill(x(113), y(331 + controlOffset), x(4), y(16), false);
    renderer.rectangle.fill(x(121), y(331 + controlOffset), x(4), y(16), false);
  }

  renderer.bitmap.iconScaled(SkipForwardIcon, x(160), y(327 + controlOffset), 90, 94, x(20), y(21));

  renderer.bitmap.iconScaled(SkipForward10Icon, x(196), y(325 + controlOffset), 114, 114, skip10Size, skip10Size);
  renderTocHandle();
  renderer.displayBuffer(HalDisplay::FAST_REFRESH);
}

void Mp3ReaderActivity::renderTocHandle() {
  const int width = renderer.getScreenWidth();
  const int height = renderer.getScreenHeight();
  const int handleWidth = std::max(24, static_cast<int>(width * 36.0f / 240.0f + 0.5f));
  const int handleHeight = std::max(2, static_cast<int>(height * 3.0f / 398.0f + 0.5f));
  renderer.rectangle.fill((width - handleWidth) / 2, height - std::max(handleHeight + 5, height * 8 / 398), handleWidth,
                          handleHeight, static_cast<int>(GfxRenderer::FillTone::Ink), true);
}

void Mp3ReaderActivity::renderTocDrawer() {
  const int width = renderer.getScreenWidth();
  const int height = renderer.getScreenHeight();
  const float scale = std::min(static_cast<float>(width) / 240.0f, static_cast<float>(height) / 398.0f);
  const auto x = [&](const int value) { return static_cast<int>(value * scale + 0.5f); };
  const auto y = [&](const int value) { return static_cast<int>(value * scale + 0.5f); };
  const AudioTocLayout layout = calculateAudioTocLayout(renderer, tocEntries_.size());
  const int sheetTop = layout.sheetTop;
  const int rowHeight = layout.rowHeight;
  const int listTop = layout.listTop;
  const int visibleRows = layout.visibleRows;
  const int maxScroll = std::max(0, static_cast<int>(tocEntries_.size()) - visibleRows);
  tocScroll_ = std::max(0, std::min(tocScroll_, maxScroll));

  renderer.syncWriteBufferFromActive();
  ScreenComponents::drawWhiteOverlay(renderer);
  renderer.rectangle.fill(0, sheetTop, width, height - sheetTop, static_cast<int>(GfxRenderer::FillTone::Paper));
  renderer.line.render(0, sheetTop, width - 1, sheetTop, true);
  const int handleWidth = std::max(24, x(36));
  renderer.rectangle.fill((width - handleWidth) / 2, sheetTop + y(10), handleWidth, std::max(2, y(3)),
                          static_cast<int>(GfxRenderer::FillTone::Ink), true);

  const int coverSize = y(54);
  bool coverRendered = false;
  if (!coverPath_.empty()) {
    ImageRender::Options options;
    options.cropToFill = true;
    options.roundedOutside = audioCoverRoundedOutside();
    options.useDisplayCache = true;
    options.asyncDisplayCache = true;
    coverRendered = ImageRender::create(renderer, coverPath_).render(x(18), sheetTop + y(26), coverSize, coverSize, options);
  }
  if (!coverRendered) renderer.rectangle.render(x(18), sheetTop + y(26), coverSize, coverSize, true);

  const int titleFont = systemFontIdForPointSize(std::max(10, static_cast<int>(12 * scale + 0.5f)));
  const int smallFont = systemFontIdForPointSize(std::max(8, static_cast<int>(8 * scale + 0.5f)));
  const std::string folderTitle = audioDisplayTitle(audioDirectory(path_));
  const std::string title = renderer.text.truncate(titleFont, folderTitle.c_str(), width - x(86));
  renderer.text.render(titleFont, x(80), sheetTop + y(35), title.c_str(), true);
  renderer.text.renderGray(smallFont, x(80), sheetTop + y(60), "Audiobooks", false);

  const int rowFont = systemFontIdForPointSize(std::max(9, static_cast<int>(10 * scale + 0.5f)));
  for (int row = 0; row < visibleRows; ++row) {
    const int index = tocScroll_ + row;
    if (index >= static_cast<int>(tocEntries_.size())) break;
    const TocEntry& entry = tocEntries_[index];
    const int rowY = listTop + row * rowHeight;
    const bool current = entry.path == path_ || entry.path == tocPendingPath_;
    if (current) drawDitheredSelection(renderer, 0, rowY, width, rowHeight - 1);
    char sizeText[24] = {};
    if (entry.path == tocPendingPath_) {
      std::snprintf(sizeText, sizeof(sizeText), "Playing...");
    } else {
      const uint32_t megabytes = (entry.sizeBytes + 524287UL) / 1048576UL;
      std::snprintf(sizeText, sizeof(sizeText), "%lu MB", static_cast<unsigned long>(megabytes));
    }
    const std::string displayName = audioDisplayTitle(entry.name);
    const int sizeWidth = renderer.text.getWidth(smallFont, sizeText);
    const std::string truncated = renderer.text.truncate(rowFont, displayName.c_str(), width - x(23) - sizeWidth);
    renderer.text.render(rowFont, x(18), rowY + (rowHeight - renderer.text.getLineHeight(rowFont)) / 2,
                         truncated.c_str(), true);
    renderer.text.renderGray(smallFont, width - x(18) - sizeWidth,
                             rowY + (rowHeight - renderer.text.getLineHeight(smallFont)) / 2, sizeText);
    if (index + 1 < static_cast<int>(tocEntries_.size())) {
      renderer.line.render(0, rowY + rowHeight - 1, width - 1, rowY + rowHeight - 1, true,
                           LineRender::Style::Dotted);
    }
  }
  renderer.displayBuffer(HalDisplay::FAST_REFRESH);
}

void Mp3ReaderActivity::selectTocEntry(const int index) {
  if (index < 0 || index >= static_cast<int>(tocEntries_.size())) return;
  const std::string nextPath = tocEntries_[index].path;
  if (nextPath == path_) return;

  // Keep the drawer on screen while the next chapter is opened. The selected
  // row is marked immediately; no second "Opening audiobook..." screen is
  // rendered for a TOC transition.
  tocPendingPath_ = nextPath;
  tocDrawerVisible_ = true;
  renderTocDrawer();
  onExit();
  path_ = nextPath;
  replacementOpen_ = true;
  onEnter();
}

void Mp3ReaderActivity::renderPlaybackProgress() {
  renderer.syncWriteBufferFromActive();
  drawPlaybackProgress(renderer, playbackPositionMs_.load(), durationMs_, true);
  const uint32_t now = millis();
  if (volumePopupUntilMs_ > now) {
    renderVolumePopup();
  } else if (volumePopupVisible_) {
    // The popup is drawn over the active buffer. Re-render the normal player
    // once when its idle timeout expires so it cannot remain ghosted on screen.
    volumePopupVisible_ = false;
    renderPlaybackScreen();
    return;
  }
  renderer.displayBufferAsync(HalDisplay::FAST_REFRESH);
}

void Mp3ReaderActivity::renderVolumePopup() {
  const int width = renderer.getScreenWidth();
  const int height = renderer.getScreenHeight();
  const float scale = std::min(static_cast<float>(width) / 240.0f, static_cast<float>(height) / 398.0f);
  const float sx = scale;
  const float sy = scale;
  const auto x = [&](const int value) { return static_cast<int>(value * sx + 0.5f); };
  const auto y = [&](const int value) { return static_cast<int>(value * sy + 0.5f); };

  // Compact vertical overlay on the right edge. The speaker points upward and
  // the active track rises with the volume percentage.
  const int popupW = x(36);
  const int popupH = y(190);
  const int popupX = width - popupW - x(12);
  const int popupY = (height - popupH) / 2;
  renderer.rectangle.fill(popupX, popupY, popupW, popupH, static_cast<int>(GfxRenderer::FillTone::Ink), true);
  renderer.rectangle.fill(popupX + x(1), popupY + y(1), popupW - x(2), popupH - y(2),
                          static_cast<int>(GfxRenderer::FillTone::Paper), true);

  const int trackX = popupX + popupW / 2;
  const int trackTop = popupY + y(24);
  const int trackBottom = popupY + y(130);
  const int trackHeight = std::max(1, trackBottom - trackTop);
  const int markerY = trackBottom - trackHeight * volumePercent_ / 100;
  const int activeTrackWidth = std::max(2, x(6));
  const int inactiveTrackWidth = std::max(2, x(3));
  // The value fills upward from the bottom.  Keep the unfilled portion above
  // it so increasing the volume never makes the indicator appear to drain
  // downward from the top.
  if (markerY > trackTop) {
    renderer.rectangle.fill(trackX - inactiveTrackWidth / 2, trackTop, inactiveTrackWidth, markerY - trackTop,
                            static_cast<int>(GfxRenderer::FillTone::Gray), true);
  }
  if (markerY < trackBottom) {
    renderer.rectangle.fill(trackX - activeTrackWidth / 2, markerY, activeTrackWidth, trackBottom - markerY,
                            static_cast<int>(GfxRenderer::FillTone::Ink), true);
  }
  renderer.circle.render(trackX, markerY, x(7), true);
  renderer.circle.render(trackX, markerY, x(6), false);

  const int iconW = x(22);
  const int iconH = y(28);
  renderer.bitmap.iconScaled(VolumeIcon, popupX + (popupW - iconW) / 2, popupY + popupH - y(42), 110, 114,
                             iconW, iconH, BitmapRender::Orientation::Rotate270CW);
}

void Mp3ReaderActivity::adjustVolume(const int delta) {
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
  const int next = std::max(0, std::min(100, static_cast<int>(volumePercent_) + delta));
  volumePercent_ = static_cast<uint8_t>(next);
  speaker_.setVolume(volumePercent_);
  volumePopupUntilMs_ = millis() + 2000;
  volumePopupVisible_ = true;
  renderPlaybackProgress();
#else
  (void)delta;
#endif
}

void Mp3ReaderActivity::togglePlayback() {
  const bool paused = !paused_.load();
  paused_.store(paused);
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
  INX_SERIAL.printf("[%lu] [AUDIO][PLAYBACK] %s\n", static_cast<unsigned long>(millis()),
                    paused ? "paused" : "resumed");
#endif
  renderPlaybackScreen();
}

void Mp3ReaderActivity::toggleContinuousPlayback() {
  continuousPlayback_ = !continuousPlayback_;
  saveContinuousPlayback();
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
  INX_SERIAL.printf("[%lu] [AUDIO][PLAYBACK] continuous=%d\n", static_cast<unsigned long>(millis()),
                    continuousPlayback_ ? 1 : 0);
#endif
  renderPlaybackScreen();
}

void Mp3ReaderActivity::onEnter() {
  Activity::onEnter();
  const bool preserveTocDrawer = replacementOpen_;
  replacementOpen_ = false;
  CrashLog::stage("mp3:enter");
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
  const uint32_t openStartMs = millis();
  INX_SERIAL.printf("[%lu] [AUDIO][OPEN] activity start path=%s\n", static_cast<unsigned long>(openStartMs), path_.c_str());
#endif
  stopRequested_ = false;
  paused_.store(false);
  playbackEnded_.store(false);
  pendingSeekSeconds_.store(0);
  playbackPositionMs_.store(0);
  durationMs_ = 0;
  volumePercent_ = 80;
  volumePopupUntilMs_ = 0;
  volumePopupVisible_ = false;
  coverPath_.clear();
  lastProgressRenderMs_ = 0;
  lastProgressSaveMs_ = millis();
  resumeFromProgress_ = false;
  if (!preserveTocDrawer) continuousPlayback_ = loadContinuousPlayback();
  renderer.setOrientation(GfxRenderer::Orientation::Portrait);
  mappedInput.setInvertDirectionalAxes180(false);
  const uint32_t loadingStartMs = millis();
  if (!preserveTocDrawer) renderMessage("Opening audiobook...", true);

#if FREEINK_DEVICE_METALIO_EINK4_PLUS
  if (!preserveTocDrawer) {
    INX_SERIAL.printf("[%lu] [AUDIO][OPEN] loading screen rendered elapsed=%lu total=%lu\n",
                      static_cast<unsigned long>(millis()), static_cast<unsigned long>(millis() - loadingStartMs),
                      static_cast<unsigned long>(millis() - openStartMs));
  } else {
    INX_SERIAL.printf("[%lu] [AUDIO][OPEN] toc replacement start path=%s\n", static_cast<unsigned long>(millis()),
                      path_.c_str());
  }
#endif
  CrashLog::stage("mp3:decode-first-frame");
  audio_ = createAudioClass(path_);
  const uint32_t factoryDoneMs = millis();
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
  INX_SERIAL.printf("[%lu] [AUDIO][OPEN] factory format=%s created=%d elapsed=%lu total=%lu\n",
                    static_cast<unsigned long>(factoryDoneMs), audio_ ? audio_->formatName() : "none",
                    audio_ != nullptr ? 1 : 0, static_cast<unsigned long>(factoryDoneMs - loadingStartMs),
                    static_cast<unsigned long>(factoryDoneMs - openStartMs));
#endif
  const uint32_t streamOpenStartMs = millis();
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
  INX_SERIAL.printf("[%lu] [AUDIO][OPEN] stream open start format=%s\n", static_cast<unsigned long>(streamOpenStartMs),
                    audio_ ? audio_->formatName() : "none");
#endif
  const bool opened = audio_ && audio_->open(path_);
  const uint32_t streamOpenDoneMs = millis();
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
  INX_SERIAL.printf("[%lu] [AUDIO][OPEN] stream open done ok=%d elapsed=%lu total=%lu\n",
                    static_cast<unsigned long>(streamOpenDoneMs), opened ? 1 : 0,
                    static_cast<unsigned long>(streamOpenDoneMs - streamOpenStartMs),
                    static_cast<unsigned long>(streamOpenDoneMs - openStartMs));
#endif
  const uint32_t decodeStartMs = millis();
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
  INX_SERIAL.printf("[%lu] [AUDIO][OPEN] first decode start\n", static_cast<unsigned long>(decodeStartMs));
#endif
  const bool decoded = opened && audio_->decode(firstFrame_);
  const uint32_t decodeDoneMs = millis();
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
  INX_SERIAL.printf("[%lu] [AUDIO][OPEN] first decode done ok=%d elapsed=%lu total=%lu\n",
                    static_cast<unsigned long>(decodeDoneMs), decoded ? 1 : 0,
                    static_cast<unsigned long>(decodeDoneMs - decodeStartMs),
                    static_cast<unsigned long>(decodeDoneMs - openStartMs));
#endif
  if (!audio_ || !opened || !decoded) {
    CrashLog::trace("audio open/decode failed format=%s object=%d opened=%d decoded=%d path=%s",
                    audio_ ? audio_->formatName() : "none", audio_ != nullptr, opened, decoded, path_.c_str());
    if (audio_) audio_->close();
    audio_.reset();
    failAndReturn("Could not open audiobook");
    return;
  }
  coverPath_ = audio_->coverPath();
  durationMs_ = audio_->durationSeconds() * 1000UL;
  loadOrBuildToc();
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
  INX_SERIAL.printf("[%lu] [AUDIO][OPEN] metadata ready duration_ms=%lu cover=%s total=%lu\n",
                    static_cast<unsigned long>(millis()), static_cast<unsigned long>(durationMs_),
                    coverPath_.empty() ? "none" : coverPath_.c_str(),
                    static_cast<unsigned long>(millis() - openStartMs));
#endif
  uint32_t savedPositionMs = 0;
  if (loadProgress(savedPositionMs) && savedPositionMs >= 1000) {
    const uint32_t seekSeconds = savedPositionMs / 1000UL;
    resumeFromProgress_ = audio_->seekSeconds(static_cast<int32_t>(seekSeconds));
    if (resumeFromProgress_) {
      playbackPositionMs_.store(savedPositionMs);
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
      INX_SERIAL.printf("[%lu] [AUDIO][PROGRESS] restored position_ms=%lu/%lu\n",
                        static_cast<unsigned long>(millis()), static_cast<unsigned long>(savedPositionMs),
                        static_cast<unsigned long>(durationMs_));
#endif
    }
  }
  CrashLog::trace("mp3 opened path=%s frame=%luHz/%uch samples=%lu duration=%lums cover=%s",
                  path_.c_str(), static_cast<unsigned long>(firstFrame_.sampleRate), firstFrame_.channels,
                  static_cast<unsigned long>(firstFrame_.sampleCount), static_cast<unsigned long>(durationMs_),
                  coverPath_.empty() ? "none" : coverPath_.c_str());

#if !FREEINK_DEVICE_METALIO_EINK4_PLUS
  audio_->close();
  audio_.reset();
  failAndReturn("Speaker unavailable");
  return;
#else
  CrashLog::stage("mp3:speaker-begin");
  if (!speaker_.begin()) {
    CrashLog::trace("mp3 speaker begin failed source=%luHz/%uch", static_cast<unsigned long>(firstFrame_.sampleRate),
                    firstFrame_.channels);
    audio_->close();
    audio_.reset();
    failAndReturn("Speaker unavailable");
    return;
  }
  speaker_.setVolume(volumePercent_);
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
  INX_SERIAL.printf("[%lu] [AUDIO][OPEN] speaker ready total=%lu\n", static_cast<unsigned long>(millis()),
                    static_cast<unsigned long>(millis() - openStartMs));
#endif
#endif

  playbackStopped_ = xSemaphoreCreateBinary();
  if (!playbackStopped_ ||
      xTaskCreatePinnedToCore(playbackTaskEntry, "Mp3Playback", 6144, this, 2, &playbackTask_, 0) != pdTRUE) {
    if (playbackStopped_) {
      vSemaphoreDelete(playbackStopped_);
      playbackStopped_ = nullptr;
    }
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
    speaker_.powerDown();
#endif
    audio_->close();
    audio_.reset();
    failAndReturn("Could not start audiobook");
    return;
  }
  if (preserveTocDrawer) {
    tocDrawerVisible_ = true;
    tocPendingPath_.clear();
    renderTocDrawer();
  } else {
    renderPlaybackScreen();
  }
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
  INX_SERIAL.printf("[%lu] [AUDIO][OPEN] playback screen rendered total=%lu\n", static_cast<unsigned long>(millis()),
                    static_cast<unsigned long>(millis() - openStartMs));
#endif
  CrashLog::stage("mp3:playing");
  CrashLog::trace("mp3 playback task started");
}

void Mp3ReaderActivity::onExit() {
  Activity::onExit();
  stopRequested_ = true;
  paused_.store(false);
  if (playbackTask_) {
    if (!playbackStopped_ || xSemaphoreTake(playbackStopped_, pdMS_TO_TICKS(2500)) != pdTRUE) {
      vTaskDelete(playbackTask_);
    }
    playbackTask_ = nullptr;
  }
  saveProgress();
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
  speaker_.powerDown();
#endif
  if (audio_) audio_->close();
  audio_.reset();
  coverPath_.clear();
  if (playbackStopped_) {
    vSemaphoreDelete(playbackStopped_);
    playbackStopped_ = nullptr;
  }
  renderer.setOrientation(GfxRenderer::Orientation::Portrait);
  mappedInput.setInvertDirectionalAxes180(false);
}

void Mp3ReaderActivity::playbackTaskEntry(void* context) {
  static_cast<Mp3ReaderActivity*>(context)->playbackLoop();
}

void Mp3ReaderActivity::playbackLoop() {
  bool pendingFirstFrame = !resumeFromProgress_;
  uint32_t localPositionMs = playbackPositionMs_.load();
  uint32_t frameCount = 0;
  uint32_t speakerMissCount = 0;
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
  INX_SERIAL.printf("[%lu] [AUDIO][PLAYBACK] task-start resume=%d position=%lums paused=%d\n",
                    static_cast<unsigned long>(millis()), resumeFromProgress_ ? 1 : 0,
                    static_cast<unsigned long>(localPositionMs), paused_.load() ? 1 : 0);
#endif
  while (!stopRequested_) {
    const int32_t seekSeconds = pendingSeekSeconds_.exchange(0);
    if (seekSeconds != 0) {
      const bool seeked = audio_ && audio_->seekSeconds(seekSeconds);
      if (seeked) {
        const int64_t requested = static_cast<int64_t>(localPositionMs) +
                                  static_cast<int64_t>(seekSeconds) * 1000LL;
        localPositionMs = static_cast<uint32_t>(std::max<int64_t>(0, std::min<int64_t>(durationMs_, requested)));
        playbackPositionMs_.store(localPositionMs);
      }
      pendingFirstFrame = false;
    }
    if (paused_.load()) {
      vTaskDelay(pdMS_TO_TICKS(20));
      continue;
    }
    const uint32_t frameStartMs = millis();
    CrashLog::stage("mp3:decode");
    AudioClass::Frame frame{};
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
    if (frameCount < 5) {
      INX_SERIAL.printf("[%lu] [AUDIO][PLAYBACK] decode-start frame=%lu pending-first=%d\n",
                        static_cast<unsigned long>(millis()), static_cast<unsigned long>(frameCount + 1),
                        pendingFirstFrame ? 1 : 0);
    }
#endif
    if (pendingFirstFrame) {
      frame = firstFrame_;
      pendingFirstFrame = false;
    } else if (!audio_ || !audio_->decode(frame)) {
      CrashLog::trace("mp3 decode ended frames=%lu position=%lums", static_cast<unsigned long>(frameCount),
                      static_cast<unsigned long>(localPositionMs));
      playbackEnded_.store(true);
      break;
    }
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
    if (frameCount < 5) {
      INX_SERIAL.printf("[%lu] [AUDIO][PLAYBACK] decode-done frame=%lu rate=%luHz ch=%u samples=%lu\n",
                        static_cast<unsigned long>(millis()), static_cast<unsigned long>(frameCount + 1),
                        static_cast<unsigned long>(frame.sampleRate), frame.channels,
                        static_cast<unsigned long>(frame.sampleCount));
    }
#endif
    if (stopRequested_) break;
    const uint32_t frameDurationMs = frame.channels > 0 && frame.sampleRate > 0
                                         ? static_cast<uint32_t>((static_cast<uint64_t>(frame.sampleCount) * 1000ULL) /
                                                                  (static_cast<uint64_t>(frame.channels) * frame.sampleRate))
                                         : 26;
    bool sentToSpeaker = false;
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
    if (speaker_.present()) {
      CrashLog::stage("mp3:write");
      if (frameCount < 5) {
        INX_SERIAL.printf("[%lu] [AUDIO][PLAYBACK] write-start frame=%lu pos=%lums rate=%luHz ch=%u samples=%lu\n",
                          static_cast<unsigned long>(millis()), static_cast<unsigned long>(frameCount + 1),
                          static_cast<unsigned long>(localPositionMs), static_cast<unsigned long>(frame.sampleRate),
                          frame.channels, static_cast<unsigned long>(frame.sampleCount));
      }
      sentToSpeaker = speaker_.writePcm(frame.samples, frame.sampleCount, frame.channels, frame.sampleRate, 1000);
      CrashLog::stage("mp3:write-done");
      if (frameCount < 5) {
        INX_SERIAL.printf("[%lu] [AUDIO][PLAYBACK] write-done frame=%lu sent=%d\n",
                          static_cast<unsigned long>(millis()), static_cast<unsigned long>(frameCount + 1),
                          sentToSpeaker);
      }
    } else {
      CrashLog::stage("mp3:speaker-not-ready");
      ++speakerMissCount;
    }
#endif
    ++frameCount;
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
    if (!sentToSpeaker && speaker_.present()) ++speakerMissCount;
    if (frameCount <= 5 || frameCount % 100 == 0) {
      const uint32_t elapsedMs = millis() - frameStartMs;
      INX_SERIAL.printf("[%lu] [AUDIO][PLAYBACK] frame=%lu pos=%lums frame_ms=%lu elapsed=%lu speaker=%d sent=%d misses=%lu\n",
                        static_cast<unsigned long>(millis()), static_cast<unsigned long>(frameCount),
                        static_cast<unsigned long>(localPositionMs), static_cast<unsigned long>(frameDurationMs),
                        static_cast<unsigned long>(elapsedMs), speaker_.present(), sentToSpeaker,
                        static_cast<unsigned long>(speakerMissCount));
      CrashLog::trace("mp3 frame=%lu pos=%lums frame_ms=%lu elapsed=%lu speaker=%d sent=%d misses=%lu rate=%luHz ch=%u samples=%lu",
                      static_cast<unsigned long>(frameCount), static_cast<unsigned long>(localPositionMs),
                      static_cast<unsigned long>(frameDurationMs), static_cast<unsigned long>(elapsedMs),
                      speaker_.present(), sentToSpeaker, static_cast<unsigned long>(speakerMissCount),
                      static_cast<unsigned long>(frame.sampleRate), frame.channels,
                      static_cast<unsigned long>(frame.sampleCount));
    }
#endif
    if (frame.channels > 0 && frame.sampleRate > 0) {
      localPositionMs += frameDurationMs;
      if (durationMs_ > 0) localPositionMs = std::min(localPositionMs, durationMs_);
      playbackPositionMs_.store(localPositionMs);
    }
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
    // The Metalio I2S channel already blocks when its DMA queue is full. An
    // additional frame-duration sleep here can let the external clock drain
    // the queue between decoder frames, producing audible stutter. Keep the
    // timing delay only when there is no speaker path to provide backpressure.
    if (!speaker_.present()) {
      const uint32_t elapsedMs = millis() - frameStartMs;
      const uint32_t targetFrameMs = std::max<uint32_t>(1, frameDurationMs);
      if (elapsedMs < targetFrameMs) vTaskDelay(pdMS_TO_TICKS(targetFrameMs - elapsedMs));
    }
#else
    const uint32_t elapsedMs = millis() - frameStartMs;
    const uint32_t targetFrameMs = std::max<uint32_t>(1, frameDurationMs);
    if (elapsedMs < targetFrameMs) vTaskDelay(pdMS_TO_TICKS(targetFrameMs - elapsedMs));
#endif
  }
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
  CrashLog::trace("mp3 playback task exit stop=%d frames=%lu position=%lums speaker_misses=%lu", stopRequested_,
                  static_cast<unsigned long>(frameCount), static_cast<unsigned long>(localPositionMs),
                  static_cast<unsigned long>(speakerMissCount));
#else
  CrashLog::trace("mp3 playback task exit stop=%d frames=%lu position=%lums", stopRequested_,
                  static_cast<unsigned long>(frameCount), static_cast<unsigned long>(localPositionMs));
#endif
  if (playbackStopped_) xSemaphoreGive(playbackStopped_);
  playbackTask_ = nullptr;
  vTaskDelete(nullptr);
}

void Mp3ReaderActivity::loop() {
  float swipeStartX = 0.0f;
  float swipeStartY = 0.0f;
  const bool touchSwipeUp = mappedInput.hasTouch() && mappedInput.wasTouchSwipeUpInScreen(renderer, swipeStartX, swipeStartY);
  const bool touchSwipeDown = !touchSwipeUp && mappedInput.hasTouch() &&
                              mappedInput.wasTouchSwipeDownInScreen(renderer, swipeStartX, swipeStartY);

  // Touch swipes never control volume. Clear any stale overlay before other
  // gesture handlers can redraw the player.
  if (touchSwipeUp || touchSwipeDown) {
    volumePopupVisible_ = false;
    volumePopupUntilMs_ = 0;
  }

#if FREEINK_DEVICE_METALIO_EINK4_PLUS
  // Audio is a Reader activity for routing purposes, so the main loop keeps
  // the global drawer disabled. Handle the existing light drawer here so a
  // top-edge downward swipe still opens the standard light controls.
  auto& lightDrawer = navigation::globalLightDrawer(renderer);
  const navigation::LightDrawer::Action lightDrawerAction = lightDrawer.handleInput(mappedInput, true);
  if (lightDrawerAction == navigation::LightDrawer::Action::Opened) {
    lightDrawer.render();
    renderer.displayBufferAsync();
    return;
  }
  if (lightDrawerAction == navigation::LightDrawer::Action::Closed) {
    lightDrawer.restoreStoredFrameForRender();
    renderer.displayBufferAsync();
    return;
  }
  if (lightDrawerAction == navigation::LightDrawer::Action::Adjusted || lightDrawer.isOpen()) return;
#endif

  if (playbackEnded_.exchange(false)) {
    if (continuousPlayback_) {
      int currentIndex = -1;
      for (int index = 0; index < static_cast<int>(tocEntries_.size()); ++index) {
        if (tocEntries_[index].path == path_) {
          currentIndex = index;
          break;
        }
      }
      if (currentIndex >= 0 && currentIndex + 1 < static_cast<int>(tocEntries_.size())) {
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
        INX_SERIAL.printf("[%lu] [AUDIO][PLAYBACK] continuous next index=%d\n",
                          static_cast<unsigned long>(millis()), currentIndex + 1);
#endif
        selectTocEntry(currentIndex + 1);
        return;
      }
    }
  }

  if (tocDrawerVisible_) {
    const AudioTocLayout layout = calculateAudioTocLayout(renderer, tocEntries_.size());
    const int sheetTop = layout.sheetTop;
    const int listTop = layout.listTop;
    const int rowHeight = layout.rowHeight;
    const int visibleRows = layout.visibleRows;
    const int maxScroll = std::max(0, static_cast<int>(tocEntries_.size()) - visibleRows);
    const int pageStep = visibleRows;
    const bool swipeStartedInList = static_cast<int>(swipeStartY * renderer.getScreenHeight() + 0.5f) >= listTop;

    if (mappedInput.wasReleased(MappedInputManager::Button::Back) ||
        (touchSwipeDown && !swipeStartedInList)) {
      tocDrawerVisible_ = false;
      renderPlaybackScreen();
      return;
    }
    if (touchSwipeUp && swipeStartedInList) {
      tocScroll_ = std::min(maxScroll, tocScroll_ + pageStep);
      renderTocDrawer();
      return;
    }
    if (touchSwipeDown && swipeStartedInList) {
      tocScroll_ = std::max(0, tocScroll_ - pageStep);
      renderTocDrawer();
      return;
    }
    if (mappedInput.wasPressed(MappedInputManager::Button::Up)) {
      tocScroll_ = std::max(0, tocScroll_ - pageStep);
      renderTocDrawer();
      return;
    }
    if (mappedInput.wasPressed(MappedInputManager::Button::Down)) {
      tocScroll_ = std::min(maxScroll, tocScroll_ + pageStep);
      renderTocDrawer();
      return;
    }
    float tapX = 0.0f;
    float tapY = 0.0f;
    if (mappedInput.wasTouchTapInScreen(renderer, tapX, tapY)) {
      const int tapPixelY = static_cast<int>(tapY * renderer.getScreenHeight() + 0.5f);
      if (tapPixelY < sheetTop) {
        tocDrawerVisible_ = false;
        renderPlaybackScreen();
      } else if (tapPixelY >= listTop) {
        selectTocEntry(tocScroll_ + (tapPixelY - listTop) / rowHeight);
      }
    }
    return;
  }

  if (!touchSwipeUp && !touchSwipeDown && mappedInput.wasPhysicalPressed(MappedInputManager::Button::Up)) {
    adjustVolume(5);
  }
  if (!touchSwipeUp && !touchSwipeDown && mappedInput.wasPhysicalPressed(MappedInputManager::Button::Down)) {
    adjustVolume(-5);
  }

  if (millis() - lastProgressRenderMs_ >= 500) {
    lastProgressRenderMs_ = millis();
    renderPlaybackProgress();
  }
  if (millis() - lastProgressSaveMs_ >= 5000) {
    lastProgressSaveMs_ = millis();
    saveProgress();
  }
  float tapX = 0.0f;
  float tapY = 0.0f;
  if (mappedInput.wasTouchTapInScreen(renderer, tapX, tapY) && tapX >= 0.76f && tapX <= 0.98f &&
      tapY >= 0.55f && tapY < 0.72f) {
    toggleContinuousPlayback();
  } else if (mappedInput.wasTouchTapInScreen(renderer, tapX, tapY) && tapY >= 0.72f) {
    if (tapX < 0.45f) {
      pendingSeekSeconds_.fetch_add(-10);
    } else if (tapX > 0.55f) {
      pendingSeekSeconds_.fetch_add(10);
    } else {
      togglePlayback();
    }
  }
  if (mappedInput.wasReleased(MappedInputManager::Button::Confirm)) togglePlayback();
  if (mappedInput.wasReleased(MappedInputManager::Button::Left) ||
      (mappedInput.hasTouch() && mappedInput.wasTouchSwipeLeftForRenderer(renderer))) {
    pendingSeekSeconds_.fetch_add(-10);
  } else if (mappedInput.wasReleased(MappedInputManager::Button::Right) ||
             (mappedInput.hasTouch() && mappedInput.wasTouchSwipeRightForRenderer(renderer))) {
    pendingSeekSeconds_.fetch_add(10);
  }
  if (mappedInput.wasReleased(MappedInputManager::Button::Back)) {
    if (onGoBack_) onGoBack_();
    return;
  }
  if (touchSwipeUp) {
    constexpr float kTocSwipeMiddleMinNx = 0.22f;
    constexpr float kTocSwipeMiddleMaxNx = 0.78f;
    const bool startedInTocBand = swipeStartX >= kTocSwipeMiddleMinNx && swipeStartX <= kTocSwipeMiddleMaxNx;
    if (swipeStartY >= 0.80f && startedInTocBand) {
      tocDrawerVisible_ = true;
      tocScroll_ = 0;
      renderTocDrawer();
    } else if (onGoBack_) {
      onGoBack_();
    }
  }
}

