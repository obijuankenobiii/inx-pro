#include "Mp3ReaderActivity.h"

#include <Arduino.h>
#include <BitmapRender.h>
#include <HalDisplay.h>
#include <GfxRenderer.h>
#include <ImageRender.h>
#include <PlaybackSpeed.h>
#include <SDCardManager.h>

#include <algorithm>
#include <cstdio>
#include <cctype>
#include <cstdint>
#include <functional>
#include <string>
#include <sstream>
#include <cstdlib>
#if defined(ARDUINO_ARCH_ESP32) && !defined(SIMULATOR)
#include <esp_heap_caps.h>
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
#include <freertos/idf_additions.h>
#endif
#endif

#include "activity/page/SubPage.h"
#include "system/Fonts.h"
#include "system/MetalioBluetoothAudio.h"
#include "system/MappedInputManager.h"
#include "system/ScreenComponents.h"
#include "system/Frontlight.h"
#include "state/ReaderSetting.h"
#include "state/RecentBooks.h"
#if FREEINK_DEVICE_METALIO_EINK4_PLUS || defined(SIMULATOR)
#include "activity/page/navigation/LightDrawer.h"
#endif
#include "images/ContinuousPlayIcon.h"
#include "images/Close.h"
#include "images/DeviceManagementCustomIcons.h"
#include "images/SkipBack10Icon.h"
#include "images/SkipForward10Icon.h"
#include "images/SkipForwardIcon.h"
#include "images/VolumeIcon.h"
#include "util/AudioFolderCover.h"
#include "util/SdIoMutex.h"

namespace {

constexpr uint32_t kAudioProgressMagic = 0x52505541;
constexpr uint32_t kAudioProgressVersion = 1;
constexpr uint32_t kAudioContinuousMagic = 0x434F4E54;
constexpr uint32_t kAudioContinuousVersion = 1;
constexpr uint32_t kAudioTocMagic = 0x434F5441;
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

bool isMp3Path(const std::string& path) {
  if (path.size() < 4) return false;
  std::string extension = path.substr(path.size() - 4);
  for (char& c : extension) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  return extension == ".mp3";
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
  return BitmapRender::RoundedOutside::SubtlePaperOutside;
}

GfxRenderer::DisplayRegion drawPlaybackProgress(const GfxRenderer& renderer, const uint32_t positionMs,
                                               const uint32_t durationMs, const bool clearRow) {
  const int width = renderer.getScreenWidth();
  const int height = renderer.getScreenHeight();
  const float sx = static_cast<float>(width) / 240.0f;
  const float sy = static_cast<float>(height) / 398.0f;
  const auto x = [&](const int value) { return static_cast<int>(value * sx + 0.5f); };
  const auto y = [&](const int value) { return static_cast<int>(value * sy + 0.5f); };
  const int progressLeft = x(12);
  const int progressRight = x(228);
  constexpr int progressOffset = 40;
  const int progressY = y(289) + progressOffset;
  const int markerRadius = x(6);
  const int timerTop = y(295) + progressOffset;
  const int smallFont = systemFontIdForPointSize(static_cast<int>(3.5f * sx));
  const int lineHeight = renderer.text.getLineHeight(smallFont);
  int timerHeight = 0;
  for (const char digit : std::string("0123456789:-")) {
    timerHeight = std::max(timerHeight, lineHeight - renderer.text.getGlyphBottomInset(smallFont, digit));
  }
  const int clearTop = progressY - markerRadius - y(1);
  const int clearBottom = timerTop + timerHeight + y(1);
  const int clearLeft = progressLeft - markerRadius - x(1);
  const int clearRight = progressRight + markerRadius + x(1);
  if (clearRow) {
    renderer.rectangle.fill(clearLeft, clearTop, clearRight - clearLeft, clearBottom - clearTop,
                            static_cast<int>(GfxRenderer::FillTone::Paper));
  }

  const uint32_t boundedPosition = durationMs == 0 ? 0 : std::min(positionMs, durationMs);
  const int markerX = durationMs == 0
                          ? progressLeft
                          : progressLeft + static_cast<int>((progressRight - progressLeft) *
                                                            (static_cast<uint64_t>(boundedPosition) * 1000ULL /
                                                             durationMs) /
                                                            1000ULL);
  const int activeTrackHeight = std::max(1, y(6));
  const int inactiveTrackHeight = std::max(1, y(3));
  if (markerX > progressLeft) {
    renderer.rectangle.fill(progressLeft, progressY - activeTrackHeight / 2, markerX - progressLeft,
                            activeTrackHeight, static_cast<int>(GfxRenderer::FillTone::Ink), true);
  }
  if (markerX < progressRight) {
    renderer.rectangle.fill(markerX, progressY - inactiveTrackHeight / 2, progressRight - markerX,
                            inactiveTrackHeight, static_cast<int>(GfxRenderer::FillTone::Gray), true);
  }
  const int markerBorder = std::max(1, x(1) / 2);
  renderer.circle.render(markerX, progressY, markerRadius, true);
  renderer.circle.render(markerX, progressY, markerRadius - markerBorder, false);

  char currentText[16] = "0:00";
  formatPlaybackTime(currentText, sizeof(currentText), boundedPosition, false);
  char totalText[16] = "--:--";
  if (durationMs > 0) formatPlaybackTime(totalText, sizeof(totalText), durationMs, true);
  renderer.text.renderGray(smallFont, progressLeft, timerTop, currentText);
  renderer.text.renderGray(smallFont, progressRight - renderer.text.getWidth(smallFont, totalText), timerTop, totalText);
  return {clearLeft, clearTop, clearRight - clearLeft, clearBottom - clearTop};
}

}

void Mp3ReaderActivity::renderMessage(const char* message, const bool loading) {
  if (background_) return;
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
  const float recentProgress = static_cast<float>(std::min(playbackPositionMs_.load(), durationMs_)) /
                               static_cast<float>(durationMs_);



  RECENT_BOOKS.updateProgress(path_, recentProgress, false);
  saveChapterProgress();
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



uint32_t Mp3ReaderActivity::chapterDuration(const int index) const {
  if (index < 0 || index >= static_cast<int>(tocEntries_.size())) return 0;
  const uint32_t end = index + 1 < static_cast<int>(tocEntries_.size()) ? tocEntries_[index + 1].startMs : durationMs_;
  return end > tocEntries_[index].startMs ? end - tocEntries_[index].startMs : 0;
}

uint32_t Mp3ReaderActivity::chapterResumePosition(const int index) const {
  std::lock_guard<std::mutex> lock(chapterProgressMutex_);
  const uint32_t length = chapterDuration(index);
  const uint32_t offset = index < static_cast<int>(chapterProgress_.size()) ? chapterProgress_[index].resumeMs : 0;

  return tocEntries_[index].startMs + (offset < length ? offset : 0);
}

uint32_t Mp3ReaderActivity::chapterPercent(const int index) const {
  std::lock_guard<std::mutex> lock(chapterProgressMutex_);
  const uint32_t length = chapterDuration(index);
  if (!length || index < 0 || index >= static_cast<int>(chapterProgress_.size())) return 0;
  return std::min<uint32_t>(100, static_cast<uint64_t>(chapterProgress_[index].playedMs) * 100 / length);
}

void Mp3ReaderActivity::recordChapterPlayback(const uint32_t fromMs, const uint32_t toMs) {
  if (!embeddedToc_ || toMs <= fromMs) return;
  std::lock_guard<std::mutex> lock(chapterProgressMutex_);
  for (size_t i = 0; i < chapterProgress_.size(); ++i) {
    auto& progress = chapterProgress_[i];
    const uint32_t end = progress.startMs + chapterDuration(i);
    if (fromMs >= end || toMs <= progress.startMs) continue;
    progress.resumeMs = std::min(toMs, end) - progress.startMs;
    progress.playedMs = std::max(progress.playedMs, progress.resumeMs);
  }
}

void Mp3ReaderActivity::loadChapterProgress() {
  chapterProgress_.clear();
  if (!embeddedToc_) return;
  for (const auto& entry : tocEntries_) chapterProgress_.push_back({entry.startMs, 0, 0});
  const std::string path = audioProgressDirectory(path_) + "/chapters.bin";
  SdIoMutex::Lock lock;
  FsFile file;
  if (!SdMan.openFileForRead("AUDIOCHAPTER", path.c_str(), file)) return;
  uint32_t header[4] = {};
  bool valid = file.read(header, sizeof(header)) == sizeof(header) && header[0] == 0x43505541 &&
               header[1] == 1 && header[2] == durationMs_ && header[3] == chapterProgress_.size();
  auto saved = chapterProgress_;
  for (size_t i = 0; valid && i < saved.size(); ++i) {
    auto& progress = saved[i];
    valid = file.read(&progress, sizeof(progress)) == sizeof(progress) &&
            progress.startMs == tocEntries_[i].startMs && progress.resumeMs <= chapterDuration(i) &&
            progress.playedMs <= chapterDuration(i) && progress.resumeMs <= progress.playedMs;
  }
  file.close();
  if (valid) chapterProgress_ = std::move(saved);
}

void Mp3ReaderActivity::saveChapterProgress() const {
  if (!embeddedToc_ || tocEntries_.empty()) return;
  std::vector<ChapterProgress> snapshot;
  {
    std::lock_guard<std::mutex> lock(chapterProgressMutex_);
    snapshot = chapterProgress_;
  }
  const std::string directory = audioProgressDirectory(path_);
  const std::string path = directory + "/chapters.bin";
  const std::string temporary = path + ".part";
  const uint32_t header[] = {0x43505541, 1, durationMs_, static_cast<uint32_t>(snapshot.size())};
  SdIoMutex::Lock lock;
  if (!SdMan.exists("/.metadata/audio")) SdMan.mkdir("/.metadata/audio");
  if (!SdMan.exists(directory.c_str())) SdMan.mkdir(directory.c_str());
  SdMan.remove(temporary.c_str());
  FsFile file;
  if (!SdMan.openFileForWrite("AUDIOCHAPTER", temporary.c_str(), file)) return;
  bool written = file.write(header, sizeof(header)) == sizeof(header);
  for (const auto& progress : snapshot)
    written = written && file.write(&progress, sizeof(progress)) == sizeof(progress);
  file.close();
  if (written) SdMan.remove(path.c_str());
  if (!written || !SdMan.rename(temporary.c_str(), path.c_str())) SdMan.remove(temporary.c_str());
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
  embeddedToc_ = audio_ && audio_->metadata();
  if (embeddedToc_) {
    for (const auto& chapter : audio_->metadata()->chapters) {
      if (durationMs_ && chapter.startMs >= durationMs_) continue;
      tocEntries_.push_back({path_, chapter.title, 0, chapter.startMs});
    }
    return;
  }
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
      valid = valid && name.rfind("._", 0) != 0 && isMp3Path(fullPath) &&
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
        if (!isMp3Path(fullPath)) continue;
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

void Mp3ReaderActivity::restoreSoftLockLight() {
#if INX_HAS_FRONTLIGHT || FREEINK_DEVICE_X4PRO || FREEINK_DEVICE_MURPHY_M4 || FREEINK_DEVICE_PICCO || \
    FREEINK_DEVICE_LILYGO || FREEINK_DEVICE_METALIO_EINK4_PLUS || FREEINK_DEVICE_EEGO_A4
  frontlight.setBrightness(savedFrontlight_);
  INX_SERIAL.printf("[AUDIO][LOCK] light=%u\n", frontlight.brightness());
#endif
}

void Mp3ReaderActivity::applySoftLock(const bool locked) {
  tocDrawerVisible_ = false;
  metadataVisible_ = false;
  volumePopupVisible_ = false;
  volumePopupUntilMs_ = 0;
  mappedInput.discardPendingTouchTap();
  mappedInput.discardPendingSwipe();
  mappedInput.discardPendingButtonEdges();
  mappedInput.ignoreCurrentTouch();
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
  navigation::globalLightDrawer(renderer).dismiss();
  frontRightHeld_ = gpio.isFrontRightPressed();
  lockedVolumeUpHeld_ = gpio.isVolumeUpPressed();
  lockedVolumeDownHeld_ = gpio.isVolumeDownPressed();
#endif
  if (locked) {
#if INX_HAS_FRONTLIGHT || FREEINK_DEVICE_X4PRO || FREEINK_DEVICE_MURPHY_M4 || FREEINK_DEVICE_PICCO || \
    FREEINK_DEVICE_LILYGO || FREEINK_DEVICE_METALIO_EINK4_PLUS || FREEINK_DEVICE_EEGO_A4
    savedFrontlight_ = frontlight.brightness();
    frontlight.off();
    INX_SERIAL.printf("[AUDIO][LOCK] light=%u\n", frontlight.brightness());
#endif
    saveProgress();
    INX_SERIAL.printf("[AUDIO][LOCK] entered position_ms=%lu saved_light=%u\n",
                      static_cast<unsigned long>(playbackPositionMs_.load()), savedFrontlight_);
    renderSoftLockScreen();
  } else {
    restoreSoftLockLight();
    if (softLockCoverStored_) renderer.freeBwBufferChunks();
    softLockCoverStored_ = false;
    INX_SERIAL.printf("[AUDIO][LOCK] unlocked position_ms=%lu restored_light=%u\n",
                      static_cast<unsigned long>(playbackPositionMs_.load()), savedFrontlight_);
    renderPlaybackScreen();
  }
}

bool Mp3ReaderActivity::handlePowerButton() {
  const bool hasShortAction = READER_SETTINGS.btnPowerShortAction != SystemSetting::BTN_ACTION_NONE ||
                             SETTINGS.shortPwrBtn == SystemSetting::PAGE_REFRESH;
  const auto event = softLock_.update(mappedInput.isPressed(MappedInputManager::Button::Power),
                                     mappedInput.wasPhysicalPressed(MappedInputManager::Button::Power),
                                     mappedInput.wasReleased(MappedInputManager::Button::Power),
                                     millis(), mappedInput.getHeldTime(), hasShortAction);
  switch (event) {
    case AudioSoftLock::Event::Lock: applySoftLock(true); return true;
    case AudioSoftLock::Event::Unlock: applySoftLock(false); return true;
    case AudioSoftLock::Event::ShortAction: dispatchPowerShortAction(); return true;
    default: return false;
  }
}

void Mp3ReaderActivity::dispatchPowerShortAction() {
  const uint8_t action = READER_SETTINGS.btnPowerShortAction == SystemSetting::BTN_ACTION_NONE &&
                         SETTINGS.shortPwrBtn == SystemSetting::PAGE_REFRESH
                             ? SystemSetting::BTN_ACTION_PAGE_REFRESH : READER_SETTINGS.btnPowerShortAction;
  INX_SERIAL.printf("[AUDIO][POWER] short_action=%u\n", action);
  switch (action) {
    case SystemSetting::BTN_ACTION_PAGE_NEXT:
    case SystemSetting::BTN_ACTION_CHAPTER_SKIP_NEXT: skipChapter(1); break;
    case SystemSetting::BTN_ACTION_PAGE_PREVIOUS:
    case SystemSetting::BTN_ACTION_CHAPTER_SKIP_PREVIOUS: skipChapter(-1); break;
    case SystemSetting::BTN_ACTION_TABLE_OF_CONTENTS:
      tocDrawerVisible_ = true;
      tocScroll_ = embeddedToc_ ? std::max(0, currentEmbeddedChapter()) : 0;
      renderTocDrawer();
      break;
    case SystemSetting::BTN_ACTION_PAGE_REFRESH:
      renderer.syncWriteBufferFromActive();
      renderer.displayBuffer(HalDisplay::MANUAL_REFRESH);
      break;
    case SystemSetting::BTN_ACTION_TOGGLE_LIGHT:
#if INX_HAS_FRONTLIGHT || FREEINK_DEVICE_X4PRO || FREEINK_DEVICE_MURPHY_M4 || FREEINK_DEVICE_PICCO || \
    FREEINK_DEVICE_LILYGO || FREEINK_DEVICE_METALIO_EINK4_PLUS || FREEINK_DEVICE_EEGO_A4
      frontlight_ui::toggle();
      frontlight_ui::persist();
#endif
      break;
    case SystemSetting::BTN_ACTION_EXIT: if (onGoBack_) onGoBack_(); break;
    default: break;
  }
}

bool Mp3ReaderActivity::handleVolumeInput() {
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
  const bool up = gpio.isVolumeUpPressed(), down = gpio.isVolumeDownPressed();
#else
  const bool up = mappedInput.isPressed(MappedInputManager::Button::Up) ||
                  mappedInput.wasPhysicalPressed(MappedInputManager::Button::Up);
  const bool down = mappedInput.isPressed(MappedInputManager::Button::Down) ||
                    mappedInput.wasPhysicalPressed(MappedInputManager::Button::Down);
#endif
  const auto result = volumeControl_.poll(up, down, millis());
  if (result.delta) adjustVolume(result.delta);
  if ((up || down) && volumePopupVisible_) volumePopupUntilMs_ = millis() + 2000;
  return result.consumed;
}

void Mp3ReaderActivity::pollLockedVolume() { (void)handleVolumeInput(); }

void Mp3ReaderActivity::renderSoftLockScreen() {
  renderer.clearScreen();
  if (!coverPath_.empty()) {
    ImageRender::Options options;
    options.cropToFill = true;
    options.roundedOutside = BitmapRender::RoundedOutside::None;
    options.useDisplayCache = true;
    options.asyncDisplayCache = false;
    ImageRender::create(renderer, coverPath_).render(0, 0, renderer.getScreenWidth(), renderer.getScreenHeight(), options);
  }
  renderer.freeBwBufferChunks();
  softLockCoverStored_ = renderer.storeBwBuffer();
  renderSoftLockControls();
}

void Mp3ReaderActivity::renderSoftLockControls() {
  if (softLockCoverStored_) renderer.copyStoredBwToFramebuffer();
  const bool wasImageRendering = renderer.isImageRendering();
  renderer.setImageRendering(true);
  const int width = renderer.getScreenWidth();
  const int height = renderer.getScreenHeight();
  const auto x = [width](int n) { return (n * width + 120) / 240; };
  const auto y = [height](int n) { return (n * height + 199) / 398; };

  static constexpr uint8_t bayer[8][8] = {
      {0,48,12,60,3,51,15,63},{32,16,44,28,35,19,47,31},
      {8,56,4,52,11,59,7,55},{40,24,36,20,43,27,39,23},
      {2,50,14,62,1,49,13,61},{34,18,46,30,33,17,45,29},
      {10,58,6,54,9,57,5,53},{42,26,38,22,41,25,37,21}};
  const int fadeTop = y(175), fadeBottom = y(369);
  for (int py = fadeTop; py < height; ++py) {
    const int t = std::min(64, (py - fadeTop) * 64 / std::max(1, fadeBottom - fadeTop));
    const int opacity = t * (128 - t) / 64;
    for (int px = 0; px < width; ++px)
      if (bayer[py & 7][px & 7] < opacity) renderer.drawPixel(px, py, false);
  }
  const float scale = width / 240.0f;
  const auto font = [scale](float size) {
    int points = static_cast<int>(size * scale);
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
    if (points < 20) points = std::max(1, points - 4);
#endif
    return systemFontIdForPointSize(points);
  };
  const int titleFont = font(6), authorFont = font(5.5f), chapterFont = font(5.5f);
  const int textWidth = width - x(24);
  const auto* metadata = audio_ ? audio_->metadata() : nullptr;
  const std::string title = metadata && !metadata->title.empty() ? metadata->title : audioDisplayTitle(path_);
  std::vector<std::string> titleLines;
  std::istringstream titleWords(title);
  std::string word, line;
  while (titleWords >> word) {
    const std::string candidate = line.empty() ? word : line + " " + word;
    if (!line.empty() && renderer.text.getWidth(titleFont, candidate.c_str()) > textWidth) {
      titleLines.push_back(line);
      line = word;
    } else {
      line = candidate;
    }
  }
  if (!line.empty()) titleLines.push_back(line);
  if (titleLines.empty()) titleLines.push_back(title);
  const int titleLineHeight = renderer.text.getLineHeight(titleFont);
  const std::string author = metadata && !metadata->artist.empty() ? metadata->artist :
                             (audio_ ? audio_->formatName() : "Audiobook");
  const int chapter = currentChapterIndex();
  const int authorLineHeight = renderer.text.getLineHeight(authorFont);
  const int chapterLineHeight = renderer.text.getLineHeight(chapterFont);
  const int chapterTop = height - UiLayout::PAGE_INSET - chapterLineHeight;
  const int authorTop = chapterTop - y(4) - authorLineHeight;
  const int titleTop = authorTop - y(6) - static_cast<int>(titleLines.size()) * titleLineHeight;
  for (size_t i = 0; i < titleLines.size(); ++i)
    renderer.text.renderUntranslated(titleFont, x(12), titleTop + static_cast<int>(i) * titleLineHeight,
                                     titleLines[i].c_str());
  renderer.text.renderGrayUntranslated(authorFont, x(12), authorTop,
                                       renderer.text.truncateUntranslated(authorFont, author.c_str(), textWidth).c_str());
  if (chapter >= 0 && chapter < static_cast<int>(tocEntries_.size())) {
    renderer.text.renderGrayUntranslated(chapterFont, x(12), chapterTop,
                                         renderer.text.truncateUntranslated(chapterFont,
                                           tocEntries_[static_cast<size_t>(chapter)].name.c_str(), textWidth).c_str());
  }
  const uint32_t position = std::min(playbackPositionMs_.load(), durationMs_);
  const int trackHeight = std::max(1, y(1));
  renderer.rectangle.fill(0, height - trackHeight, width, trackHeight,
                          static_cast<int>(GfxRenderer::FillTone::Gray));
  if (durationMs_ && position) renderer.rectangle.fill(0, height - trackHeight,
      uint64_t(width) * position / durationMs_, trackHeight, true);
  if (volumePopupVisible_) renderVolumePopup();
  renderer.setImageRendering(wasImageRendering);
  renderer.displayBuffer(HalDisplay::HALF_REFRESH);
}

void Mp3ReaderActivity::renderPlaybackScreen(const bool progressUpdate) {
  if (background_) return;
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



  renderer.rectangle.fill(0, 0, width, height, static_cast<int>(GfxRenderer::FillTone::Paper));
  const BitmapRender::RoundedOutside coverRoundedOutside = audioCoverRoundedOutside();
  const bool coverRounded = coverRoundedOutside != BitmapRender::RoundedOutside::None;
  const bool coverSubtle = coverRoundedOutside == BitmapRender::RoundedOutside::SubtlePaperOutside;
  renderer.rectangle.fill(x(27), y(24), x(190), y(184), false, coverRounded, coverSubtle);
  bool coverRendered = false;
  if (!coverPath_.empty()) {
    ImageRender::Options coverOptions;
    coverOptions.cropToFill = true;
    coverOptions.roundedOutside = coverRoundedOutside;
    coverOptions.useDisplayCache = true;
    coverOptions.asyncDisplayCache = true;
    coverRendered = ImageRender::create(renderer, coverPath_).render(x(27), y(24), x(190), y(184), coverOptions);
  }
  if (!coverRendered) {
    renderer.rectangle.fill(x(27), y(24), x(190), y(184), false, coverRounded, coverSubtle);
    renderer.rectangle.render(x(27), y(24), x(190), y(184), true, coverRounded, coverSubtle);
    const int coverFont = systemFontIdForPointSize(static_cast<int>(15 * sx));
    const auto* metadata = audio_ ? audio_->metadata() : nullptr;
    const std::string fallbackTitle = metadata && !metadata->title.empty() ? metadata->title : audioDisplayTitle(path_);
    const std::string displayTitle = renderer.text.truncate(coverFont, fallbackTitle.c_str(), x(160));
    renderCenteredAt(coverFont, x(120), y(103), displayTitle.c_str());
  } else {
    renderer.rectangle.render(x(27), y(24), x(190), y(184), true, coverRounded, coverSubtle);
  }

  const int titleFont = systemFontIdForPointSize(static_cast<int>(12 * sx));
  const auto* metadata = audio_ ? audio_->metadata() : nullptr;
  std::string title = metadata && !metadata->title.empty() ? metadata->title : audioDisplayTitle(path_);
  title = renderer.text.truncate(titleFont, title.c_str(), x(137));
  renderer.text.render(titleFont, x(12), y(237), title.c_str(), true);
  renderAuthorChapterLine();
  const int speedFont = systemFontIdForPointSize(static_cast<int>(9 * sx));
  const auto speed = speedFifths_.load();
  char speedText[8];
  std::snprintf(speedText, sizeof(speedText), "%u.%u", speed / 5, (speed % 5) * 2);
  renderer.text.renderUntranslated(speedFont, x(193) - renderer.text.getWidth(speedFont, speedText),
                                   y(239), speedText);



  const int outputY = y(239);
  const int outputWidth = x(18);
  const int outputHeight = y(20);
  const int outputX = width - UiLayout::PAGE_INSET - outputWidth;
  if (bluetoothOutput_) {
    const int selectionX = outputX - x(4);
    const int selectionY = outputY - y(4);
    const int selectionWidth = outputWidth + x(8);
    const int selectionHeight = outputHeight + y(8);
    drawDitheredSelection(renderer, selectionX, selectionY, selectionWidth, selectionHeight);
    renderer.bitmap.maskRoundedOutside(selectionX, selectionY, selectionWidth, selectionHeight,
                                       BitmapRender::RoundedOutside::SubtleSparseInkAlignedOutside);
  }
  if (bluetoothOutput_)
    renderer.bitmap.iconScaled(DeviceManagementBluetooth, outputX, outputY, 40, 40, outputWidth, outputHeight);
  else
    renderer.bitmap.iconScaled(VolumeIcon, outputX, outputY, 110, 114, outputWidth, outputHeight);

  const int closeSize = UiLayout::ICON_SIZE;
  renderer.bitmap.iconScaled(Close, width - UiLayout::PAGE_INSET - closeSize, UiLayout::PAGE_INSET,
                             40, 40, closeSize, closeSize);

  const uint32_t position = playbackPositionMs_.load();
  drawPlaybackProgress(renderer, position, durationMs_, false);

  constexpr int controlOffset = 10;
  const int controlY = y(339 + controlOffset);
  const int skip10Size = std::min(x(28), y(28));
  const int controlsLeft = x(12);
  const int controlsRight = x(228);
  const int firstCenter = controlsLeft + skip10Size / 2;
  const int lastCenter = controlsRight - skip10Size / 2;
  const int centerX = (controlsLeft + controlsRight) / 2;
  const int previousX = firstCenter + (lastCenter - firstCenter) / 4 - x(10);
  const int nextX = firstCenter + (lastCenter - firstCenter) * 3 / 4 - x(10);
  renderer.bitmap.iconScaled(SkipBack10Icon, controlsLeft + x(10), controlY - skip10Size / 2, 114, 114,
                             skip10Size, skip10Size);
  renderer.bitmap.iconScaled(SkipForwardIcon, previousX, controlY - y(21) / 2, 90, 94, x(20), y(21),
                             BitmapRender::Orientation::Rotate180);

  renderer.circle.render(centerX, controlY, x(24), false);
  if (paused_.load()) {
    const int playX[] = {centerX - x(5), centerX - x(5), centerX + x(9)};
    const int playY[] = {controlY - y(8), controlY + y(8), controlY};
    renderer.polygon.render(playX, playY, 3, true, true);
  } else {
    renderer.rectangle.fill(centerX - x(6), controlY - y(8), x(4), y(16),
                           static_cast<int>(GfxRenderer::FillTone::Ink));
    renderer.rectangle.fill(centerX + x(2), controlY - y(8), x(4), y(16),
                           static_cast<int>(GfxRenderer::FillTone::Ink));
  }

  renderer.bitmap.iconScaled(SkipForwardIcon, nextX, controlY - y(21) / 2, 90, 94, x(20), y(21));
  renderer.bitmap.iconScaled(SkipForward10Icon, controlsRight - skip10Size - x(10), controlY - skip10Size / 2,
                             114, 114, skip10Size, skip10Size);
  renderTocHandle();
  renderedProgressSecond_ = position / 1000;
  lastProgressRenderMs_ = millis();
  renderer.displayBuffer(progressUpdate && useHalfRefreshForProgress() ? HalDisplay::HALF_REFRESH
                                                                      : HalDisplay::FAST_REFRESH);
}

int Mp3ReaderActivity::currentChapterIndex() const {
  if (embeddedToc_) return currentEmbeddedChapter();
  for (int index = 0; index < static_cast<int>(tocEntries_.size()); ++index)
    if (tocEntries_[index].path == path_) return index;
  return -1;
}

void Mp3ReaderActivity::renderAuthorChapterLine() {
  const float sx = renderer.getScreenWidth() / 240.0f;
  const float sy = renderer.getScreenHeight() / 398.0f;
  const auto x = [sx](int n) { return static_cast<int>(n * sx + 0.5f); };
  const int top = static_cast<int>(261 * sy + 0.5f);
  const int font = systemFontIdForPointSize(static_cast<int>(4.5f * sx));
  const auto* metadata = audio_ ? audio_->metadata() : nullptr;
  const std::string author = metadata && !metadata->artist.empty() ? metadata->artist : audio_ ? audio_->formatName() : "Audiobook";
  const int chapter = currentChapterIndex();
  int authorRight = x(228);
  if (chapter >= 0) {
    char label[32];
    std::snprintf(label, sizeof(label), "%u/%u", unsigned(chapter + 1), unsigned(tocEntries_.size()));
    const int left = x(228) - renderer.text.getWidth(font, label);
    renderer.text.renderGrayUntranslated(font, left, top, label);
    authorRight = left - x(8);
  }
  renderer.text.renderGrayUntranslated(font, x(12), top,
      renderer.text.truncate(font, author.c_str(), std::max(1, authorRight - x(12))).c_str());
  renderedChapterIndex_ = chapter;
}

void Mp3ReaderActivity::skipChapter(const int direction) {
  if (tocEntries_.empty()) return;
  const int current = std::max(0, currentChapterIndex());
  const int target = std::clamp(current + direction, 0, static_cast<int>(tocEntries_.size()) - 1);
  if (direction > 0 && target == current) return;
  selectTocEntry(target);
}

void Mp3ReaderActivity::cycleSpeed() {
  const uint8_t speed = speedTap_.tap(millis(), speedFifths_.load());
  speedFifths_.store(speed);
  INX_SERIAL.printf("[AUDIO][SPEED] %u.%ux\n", speed / 5, (speed % 5) * 2);
  renderPlaybackScreen();
}

void Mp3ReaderActivity::renderTocHandle() {
  const int width = renderer.getScreenWidth();
  const int height = renderer.getScreenHeight();
  const int handleWidth = std::max(24, static_cast<int>(width * 36.0f / 240.0f + 0.5f));
  const int handleHeight = std::max(2, static_cast<int>(height * 3.0f / 398.0f + 0.5f));
  renderer.rectangle.fill((width - handleWidth) / 2, height - std::max(handleHeight + 5, height * 8 / 398), handleWidth,
                          handleHeight, static_cast<int>(GfxRenderer::FillTone::Ink), true);
}

void Mp3ReaderActivity::renderTocDrawer(const bool progressUpdate) {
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
  const auto* metadata = audio_ ? audio_->metadata() : nullptr;
  const std::string folderTitle = metadata && !metadata->title.empty() ? metadata->title : audioDisplayTitle(audioDirectory(path_));
  const std::string title = renderer.text.truncate(titleFont, folderTitle.c_str(), width - x(86));
  renderer.text.render(titleFont, x(80), sheetTop + y(35), title.c_str(), true);
  const std::string subtitle = metadata && !metadata->artist.empty() ? metadata->artist : embeddedToc_ ? "Chapters" : "Audiobooks";
  renderer.text.renderGray(smallFont, x(80), sheetTop + y(60), renderer.text.truncate(smallFont, subtitle.c_str(), width-x(86)).c_str(), true);


  const int rowFont = systemFontIdForPointSize(std::max(7, static_cast<int>((embeddedToc_ ? 6 : 10) * scale + 0.5f)));
  const int progressFont = systemFontIdForPointSize(std::max(6, static_cast<int>(6 * scale + 0.5f)));
  int timestampWidth = 0;
  tocRenderedPercent_.assign(tocEntries_.size(), 0);
  if (embeddedToc_) {
    for (const auto& entry : tocEntries_) {
      char timestamp[24];
      formatPlaybackTime(timestamp, sizeof(timestamp), entry.startMs, false);
      timestampWidth = std::max(timestampWidth, renderer.text.getWidth(progressFont, timestamp));
    }
  }
  for (int row = 0; row < visibleRows; ++row) {
    const int index = tocScroll_ + row;
    if (index >= static_cast<int>(tocEntries_.size())) break;
    const TocEntry& entry = tocEntries_[index];
    const int rowY = listTop + row * rowHeight;
    const bool current = embeddedToc_ ? index == currentEmbeddedChapter() : entry.path == path_ || entry.path == tocPendingPath_;
    if (current) drawDitheredSelection(renderer, 0, rowY, width, rowHeight - 1);
    char sizeText[24] = {};
    if (embeddedToc_) {
      formatPlaybackTime(sizeText, sizeof(sizeText), entry.startMs, false);
    } else if (entry.path == tocPendingPath_) {
      std::snprintf(sizeText, sizeof(sizeText), "Playing...");
    } else {
      const uint32_t megabytes = (entry.sizeBytes + 524287UL) / 1048576UL;
      std::snprintf(sizeText, sizeof(sizeText), "%lu MB", static_cast<unsigned long>(megabytes));
    }
    std::string displayName = embeddedToc_ ? entry.name : audioDisplayTitle(entry.name);
    if (embeddedToc_) {
      if (!displayName.empty() && displayName.find_first_not_of("0123456789") == std::string::npos)
        displayName = "Chapter " + std::to_string(index + 1);
      else if (displayName.find("Chapter") != 0 && displayName.find("chapter") != 0)
        displayName = "Chapter " + std::to_string(index + 1) + ": " + displayName;
    }
    const int detailFont = embeddedToc_ ? progressFont : smallFont;
    const int sizeWidth = renderer.text.getWidth(detailFont, sizeText);
    const int timeLeft = width - x(18) - (embeddedToc_ ? timestampWidth : sizeWidth);
    const int nameRight = embeddedToc_ ? x(98) : timeLeft - x(5);
    const int labelTop = rowY + (rowHeight - renderer.text.getLineHeight(rowFont)) / 2;
    const std::string truncated = renderer.text.truncate(rowFont, displayName.c_str(), nameRight - x(18));
    renderer.text.render(rowFont, x(18), labelTop,
                         truncated.c_str(), true);
    if (embeddedToc_) {
      const uint32_t percent = chapterPercent(index);
      tocRenderedPercent_[index] = percent;
      char percentage[8];
      std::snprintf(percentage, sizeof(percentage), "%lu%%", static_cast<unsigned long>(percent));
      const int percentageWidth = renderer.text.getWidth(progressFont, "100%");
      const int percentageLeft = timeLeft - x(7) - percentageWidth;
      const int progressTop = rowY + (rowHeight - renderer.text.getLineHeight(progressFont)) / 2;
      const int barLeft = nameRight + x(5);
      const int barWidth = std::max(1, percentageLeft - x(4) - barLeft);
      const int barHeight = std::max(3, y(5));
      const int barTop = progressTop + (renderer.text.getLineHeight(progressFont) - barHeight) / 2;
      renderer.rectangle.fill(barLeft, barTop, barWidth, barHeight, static_cast<int>(GfxRenderer::FillTone::Gray));
      const int fillWidth = static_cast<int>(static_cast<uint64_t>(barWidth) * percent / 100);
      if (fillWidth > 0) renderer.rectangle.fill(barLeft, barTop, fillWidth, barHeight,
                                               static_cast<int>(GfxRenderer::FillTone::Ink));
      renderer.text.render(progressFont, percentageLeft, progressTop,
                           percentage, true);
    }
    renderer.text.renderGray(detailFont, timeLeft + (embeddedToc_ ? timestampWidth - sizeWidth : 0),
                             embeddedToc_ ? labelTop : rowY + (rowHeight - renderer.text.getLineHeight(detailFont)) / 2, sizeText);
    if (index + 1 < static_cast<int>(tocEntries_.size())) {
      renderer.line.render(0, rowY + rowHeight - 1, width - 1, rowY + rowHeight - 1, true,
                           LineRender::Style::Dotted);
    }
  }
  renderer.displayBuffer(progressUpdate && useHalfRefreshForProgress() ? HalDisplay::HALF_REFRESH
                                                                      : HalDisplay::FAST_REFRESH);
}

void Mp3ReaderActivity::selectTocEntry(const int index) {
  if (index < 0 || index >= static_cast<int>(tocEntries_.size())) return;
  if (embeddedToc_) {
    pendingChapterMs_.store(chapterResumePosition(index));
    pendingSeekSeconds_.store(0);
    playbackEnded_.store(false);

    if (tocDrawerVisible_) renderTocDrawer();
    else renderPlaybackScreen();
    return;
  }
  const std::string nextPath = tocEntries_[index].path;
  if (nextPath == path_) return;




  const bool keepDrawer = tocDrawerVisible_;
  tocPendingPath_ = keepDrawer ? nextPath : std::string();
  if (keepDrawer) renderTocDrawer();
  continuingSoftLocked_ = softLock_.locked();
  onExit();
  path_ = nextPath;
  replacementOpen_ = keepDrawer;
  onEnter();
}

int Mp3ReaderActivity::currentEmbeddedChapter() const {
  const uint32_t pending = pendingChapterMs_.load();
  const uint32_t position = pending == UINT32_MAX ? playbackPositionMs_.load() : pending;
  int current = -1;
  for (int i = 0; i < static_cast<int>(tocEntries_.size()) && tocEntries_[i].startMs <= position; ++i) current = i;
  return current;
}

int Mp3ReaderActivity::currentTocEntry() const {
  if (tocEntries_.empty()) return 0;
  if (embeddedToc_) return std::max(0, currentEmbeddedChapter());

  const std::string& activePath = tocPendingPath_.empty() ? path_ : tocPendingPath_;
  for (int index = 0; index < static_cast<int>(tocEntries_.size()); ++index) {
    if (tocEntries_[index].path == activePath) return index;
  }
  return 0;
}

void Mp3ReaderActivity::renderMetadata() {
  const auto* m = audio_ ? audio_->metadata() : nullptr;
  if (!m) return;
  renderer.clearScreen();
  const int top = SubPage::header(renderer, "Book details");
  const int font = systemFontIdForPointSize(11);
  const int lineHeight = renderer.text.getLineHeight(font) + 8;
  const int inset = 24;
  const int available = renderer.getScreenWidth() - 2 * inset;
  std::vector<std::string> lines;
  const auto append = [&](const char* label, const std::string& value) {
    if (value.empty()) return;
    std::istringstream words(std::string(label) + value);
    std::string word, line;
    while (words >> word) {
      const std::string next = line.empty() ? word : line + " " + word;
      if (!line.empty() && renderer.text.getUntranslatedWidth(font, next.c_str()) > available) {
        lines.push_back(line);
        line = word;
      } else line = next;
    }
    if (!line.empty()) lines.push_back(line);
    lines.emplace_back();
  };
  append("Title: ", m->title); append("Author: ", m->artist);
  append("Narrator: ", m->composer); append("Album: ", m->album);
  append("Year: ", m->year); append("Genre: ", m->genre); append("Publisher: ", m->publisher);
  append("Description: ", m->description);
  if (m->comment != m->description) append("Comment: ", m->comment);
  const int rows = std::max(1, (renderer.getScreenHeight() - top - 70) / lineHeight);
  metadataPageCount_ = std::max(1, (static_cast<int>(lines.size()) + rows - 1) / rows);
  metadataPage_ = std::max(0, std::min(metadataPage_, metadataPageCount_ - 1));
  for (int row = 0, i = metadataPage_ * rows; row < rows && i < static_cast<int>(lines.size()); ++row, ++i)
    renderer.text.renderUntranslated(font, inset, top + row * lineHeight, lines[i].c_str());
  char page[64];
  std::snprintf(page, sizeof(page), "%d / %d", metadataPage_ + 1, metadataPageCount_);
  renderer.text.centered(font, renderer.getScreenHeight() - 50, page);
  renderer.displayBuffer();
}

bool Mp3ReaderActivity::useHalfRefreshForProgress() {
  if (++progressRefreshCount_ < 10) return false;
  progressRefreshCount_ = 0;
  return true;
}

void Mp3ReaderActivity::pollPlaybackProgress() {
  const uint32_t now = millis();
  if (now - lastProgressRenderMs_ < kProgressRefreshIntervalMs) return;
  lastProgressRenderMs_ = now;
  if (tocDrawerVisible_) {
    if (!embeddedToc_) return;
    const auto layout = calculateAudioTocLayout(renderer, tocEntries_.size());
    for (int i = tocScroll_; i < std::min(tocScroll_ + layout.visibleRows, static_cast<int>(tocEntries_.size())); ++i) {
      if (i >= static_cast<int>(tocRenderedPercent_.size()) || tocRenderedPercent_[i] != chapterPercent(i)) {
        renderTocDrawer(/*progressUpdate=*/true);
        break;
      }
    }
    return;
  }
  renderPlaybackProgress();
}

void Mp3ReaderActivity::renderPlaybackProgress() {
  if (background_) return;
  if (renderedChapterIndex_ != currentChapterIndex()) {


    renderPlaybackScreen(/*progressUpdate=*/true);
    return;
  }
  const uint32_t position = playbackPositionMs_.load();
  if (renderedProgressSecond_ == position / 1000) return;
  renderer.syncWriteBufferFromActive();
  const auto progressRegion = drawPlaybackProgress(renderer, position, durationMs_, true);
  const uint32_t now = millis();
  if (volumePopupUntilMs_ > now) {
    renderVolumePopup();
  } else if (volumePopupVisible_) {


    volumePopupVisible_ = false;
    renderPlaybackScreen(/*progressUpdate=*/true);
    return;
  }
  renderedProgressSecond_ = position / 1000;
  if (useHalfRefreshForProgress()) {
    renderer.displayBufferAsync(HalDisplay::HALF_REFRESH);
  } else if (volumePopupUntilMs_ > now) {
    renderer.displayBufferAsync(HalDisplay::FAST_REFRESH);
  } else {
    renderer.displayWindow(progressRegion, HalDisplay::FAST_REFRESH);
  }
}

namespace {
GfxRenderer::DisplayRegion audioVolumePopupRegion(const GfxRenderer& renderer) {
  const int width = renderer.getScreenWidth(), height = renderer.getScreenHeight();
  const float scale = std::min(width / 240.0f, height / 398.0f);
  const auto px = [scale](int n) { return static_cast<int>(n * scale + .5f); };
  return {width - px(36) - px(12), (height - px(190)) / 2, px(36), px(190)};
}
}

void Mp3ReaderActivity::refreshVolumePopup() {
  renderVolumePopup();
  renderer.displayWindow(audioVolumePopupRegion(renderer), HalDisplay::FAST_REFRESH);
}

void Mp3ReaderActivity::renderVolumePopup() {
  const int width = renderer.getScreenWidth();
  const int height = renderer.getScreenHeight();
  const float scale = std::min(static_cast<float>(width) / 240.0f, static_cast<float>(height) / 398.0f);
  const float sx = scale;
  const float sy = scale;
  const auto x = [&](const int value) { return static_cast<int>(value * sx + 0.5f); };
  const auto y = [&](const int value) { return static_cast<int>(value * sy + 0.5f); };



  const auto region = audioVolumePopupRegion(renderer);
  const int popupW = region.width, popupH = region.height;
  const int popupX = region.x, popupY = region.y;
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
  const int next = std::clamp(int(volumePercent_) + delta, 0, 100);
  const bool changed = next != volumePercent_;
  const bool wasVisible = volumePopupVisible_;
  volumePercent_ = static_cast<uint8_t>(next);
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
  if (changed) speaker_.setVolume(volumePercent_);
#endif
  if (changed) INX_SERIAL.printf("[AUDIO][VOLUME] percent=%u locked=%u\n", volumePercent_, softLock_.locked() ? 1 : 0);
  volumePopupUntilMs_ = millis() + 2000;
  volumePopupVisible_ = true;
  if (softLock_.locked()) {
    if (changed || !wasVisible) {
      if (softLockCoverStored_) renderSoftLockControls();
      else renderSoftLockScreen();
    }
    return;
  }
  if (!background_ && (changed || !wasVisible)) {
    renderer.syncWriteBufferFromActive();
    refreshVolumePopup();
  }
}

void Mp3ReaderActivity::setVolumeFromDrawer(const uint8_t percent) {
  volumePercent_ = std::min<uint8_t>(100, percent);
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
  speaker_.setVolume(volumePercent_);
#endif
}

void Mp3ReaderActivity::togglePlayback() {
  const bool paused = !paused_.load();
  paused_.store(paused);
#if FREEINK_DEVICE_METALIO_EINK4_PLUS || defined(SIMULATOR)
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

void Mp3ReaderActivity::toggleOutput() {
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
  const bool next = !bluetoothOutput_;
  if (bluetooth_audio::setPlaybackOutput(next)) {
    bluetoothOutput_ = next;
    renderPlaybackScreen();
  }
#endif
}

void Mp3ReaderActivity::onEnter() {
  Activity::onEnter();
  const bool preserveTocDrawer = replacementOpen_;
  const bool preserveSoftLock = continuingSoftLocked_;
  const uint8_t previousVolume = volumePercent_;
  continuingSoftLocked_ = false;
  replacementOpen_ = false;
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
  const uint32_t openStartMs = millis();
  INX_SERIAL.printf("[%lu] [AUDIO][OPEN] activity start path=%s\n", static_cast<unsigned long>(openStartMs), path_.c_str());
#endif
  stopRequested_ = false;
  paused_.store(false);
  playbackEnded_.store(false);
  pendingSeekSeconds_.store(0);
  pendingChapterMs_.store(UINT32_MAX);
  metadataVisible_ = false;
  suppressMetadataBackRelease_ = false;
  playbackPositionMs_.store(0);
  durationMs_ = 0;
  volumePercent_ = preserveSoftLock ? previousVolume : 80;
  volumePopupUntilMs_ = 0;
  volumePopupVisible_ = false;
  coverPath_.clear();
  lastProgressRenderMs_ = 0;
  renderedProgressSecond_ = UINT32_MAX;
  progressRefreshCount_ = 0;
  lastProgressSaveMs_ = millis();
  resumeFromProgress_ = false;
  if (!preserveTocDrawer) continuousPlayback_ = loadContinuousPlayback();
  renderer.setOrientation(GfxRenderer::Orientation::Portrait);
  mappedInput.setInvertDirectionalAxes180(false);
  const uint32_t loadingStartMs = millis();
  if (!preserveTocDrawer && !preserveSoftLock) renderMessage("Opening audiobook...", true);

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
    if (audio_) audio_->close();
    audio_.reset();
    failAndReturn("Could not open audiobook");
    return;
  }
  coverPath_ = audio_->coverPath();
  durationMs_ = audio_->durationSeconds() * 1000UL;
  loadOrBuildToc();
  loadChapterProgress();
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
  INX_SERIAL.printf("[%lu] [AUDIO][OPEN] metadata ready duration_ms=%lu cover=%s total=%lu\n",
                    static_cast<unsigned long>(millis()), static_cast<unsigned long>(durationMs_),
                    coverPath_.empty() ? "none" : coverPath_.c_str(),
                    static_cast<unsigned long>(millis() - openStartMs));
#endif
  uint32_t savedPositionMs = 0;
  if (loadProgress(savedPositionMs) && savedPositionMs >= 1000) {
    const uint32_t seekSeconds = savedPositionMs / 1000UL;
    resumeFromProgress_ = audio_->metadata() ? audio_->seekToMs(savedPositionMs) : audio_->seekSeconds(static_cast<int32_t>(seekSeconds));
    if (resumeFromProgress_) {
      playbackPositionMs_.store(savedPositionMs);
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
      INX_SERIAL.printf("[%lu] [AUDIO][PROGRESS] restored position_ms=%lu/%lu\n",
                        static_cast<unsigned long>(millis()), static_cast<unsigned long>(savedPositionMs),
                        static_cast<unsigned long>(durationMs_));
#endif
    }
  }
  const auto* metadata = audio_->metadata();
  const std::string audioTitle = metadata && !metadata->title.empty() ? metadata->title : audioDisplayTitle(path_);
  const std::string audioAuthor = metadata && !metadata->artist.empty() ? metadata->artist : audio_->formatName();
  const float recentProgress = durationMs_ > 0
                                   ? static_cast<float>(playbackPositionMs_.load()) / static_cast<float>(durationMs_)
                                   : -1.0f;
  RECENT_BOOKS.addAudio(path_, coverPath_, audioTitle, audioAuthor, recentProgress);

#if !FREEINK_DEVICE_METALIO_EINK4_PLUS && !defined(SIMULATOR)
  audio_->close();
  audio_.reset();
  failAndReturn("Speaker unavailable");
  return;
#elif FREEINK_DEVICE_METALIO_EINK4_PLUS
  if (!bluetooth_audio::preparePlaybackOutput()) {
    audio_->close();
    audio_.reset();
    failAndReturn("Audio output unavailable");
    return;
  }
  bluetoothOutput_ = bluetooth_audio::bluetoothOutput();
  if (!speaker_.begin()) {
    bluetooth_audio::finishPlayback();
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

  if (!startPlaybackTasks()) {
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
    speaker_.powerDown();
    bluetooth_audio::finishPlayback();
#endif
    audio_->close();
    audio_.reset();
    failAndReturn("Could not start audiobook");
    return;
  }
  if (preserveSoftLock) {
    renderSoftLockScreen();
  } else if (preserveTocDrawer) {
    tocDrawerVisible_ = true;
    tocPendingPath_.clear();
    tocScroll_ = currentTocEntry();
    renderTocDrawer();
  } else {
    renderPlaybackScreen();
  }
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
  INX_SERIAL.printf("[%lu] [AUDIO][OPEN] playback screen rendered total=%lu\n", static_cast<unsigned long>(millis()),
                    static_cast<unsigned long>(millis() - openStartMs));
#endif
}

void Mp3ReaderActivity::onExit() {
  Activity::onExit();
  if (softLock_.locked() && !continuingSoftLocked_) restoreSoftLockLight();
  if (softLockCoverStored_) renderer.freeBwBufferChunks();
  softLockCoverStored_ = false;
  stopPlaybackTasks();
  saveProgress();
  if (durationMs_ > 0) {
    RECENT_BOOKS.updateProgress(path_,
                                static_cast<float>(std::min(playbackPositionMs_.load(), durationMs_)) /
                                    static_cast<float>(durationMs_));
  }
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
  speaker_.powerDown();
  bluetooth_audio::finishPlayback();
#endif
  if (audio_) audio_->close();
  audio_.reset();
  coverPath_.clear();
  renderer.setOrientation(GfxRenderer::Orientation::Portrait);
  mappedInput.setInvertDirectionalAxes180(false);
}

void Mp3ReaderActivity::playbackTaskEntry(void* context) {
  static_cast<Mp3ReaderActivity*>(context)->playbackLoop();
}

bool Mp3ReaderActivity::startPlaybackTasks() {
  stopRequested_.store(false);
  pcmGeneration_.store(0); pcmEof_.store(false); pcmReady_.store(false);
#if defined(ARDUINO_ARCH_ESP32) && !defined(SIMULATOR)
  pcmStorage_ = heap_caps_malloc(PcmPlaybackBuffer::storageBytes(), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
#else
  pcmStorage_ = std::malloc(PcmPlaybackBuffer::storageBytes());
#endif
  if (!pcmStorage_) return false;
  pcmBuffer_.bind(pcmStorage_);
  playbackStopped_ = xSemaphoreCreateBinary();
  outputStopped_ = xSemaphoreCreateBinary();
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
  // EPDiy's two feeders yield only to peers while scanning. The I2S writer
  // needs a peer slot even with buffered PCM. Keep decoding below the feeder:
  // raising it too exhausted core 0's scan queue during ordinary Fast draws.
  constexpr UBaseType_t outputPriority = configMAX_PRIORITIES - 1;
  // Share core 0 with background page layout/prefetch while replenishing the
  // PCM reserve. A higher priority can delay a ready page behind an entire
  // decoder refill. Physical scan feeders still retain priority 24.
  constexpr UBaseType_t decodePriority = 1;
#else
  constexpr UBaseType_t outputPriority = 4;
  constexpr UBaseType_t decodePriority = 3;
#endif
  if (!playbackStopped_ || !outputStopped_ ||
#if FREEINK_DEVICE_METALIO_EINK4_PLUS && !defined(SIMULATOR)
      xTaskCreatePinnedToCoreWithCaps(outputTaskEntry, "AudioOutput", 6144, this, outputPriority, &outputTask_, 1,
                                    MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) != pdTRUE ||
      xTaskCreatePinnedToCoreWithCaps(playbackTaskEntry, "AudioDecode", 6144, this, decodePriority, &playbackTask_, 0,
                                    MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) != pdTRUE
#else
      xTaskCreatePinnedToCore(outputTaskEntry, "AudioOutput", 6144, this, outputPriority, &outputTask_, 1) != pdTRUE ||
      xTaskCreatePinnedToCore(playbackTaskEntry, "AudioDecode", 6144, this, decodePriority, &playbackTask_, 0) != pdTRUE
#endif
      ) {
    stopPlaybackTasks();
    return false;
  }
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
  INX_SERIAL.printf("[AUDIO][TASKS] output_priority=%u decode_priority=%u pcm_slots=%u\n",
                    unsigned(outputPriority), unsigned(decodePriority), unsigned(PcmPlaybackBuffer::kSlots));
#endif
  return true;
}

void Mp3ReaderActivity::stopPlaybackTasks() {
  stopRequested_.store(true);
  paused_.store(false);
  const auto join = [](TaskHandle_t& task, SemaphoreHandle_t& stopped) {
#ifdef SIMULATOR


    if (task) {
      if (task->thread.joinable()) task->thread.join();
      delete task;
    }
#else
    if (task && (!stopped || xSemaphoreTake(stopped, pdMS_TO_TICKS(2500)) != pdTRUE)) {
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
      vTaskDeleteWithCaps(task);
#else
      vTaskDelete(task);
#endif
    }
#endif
    task = nullptr;
    if (stopped) { vSemaphoreDelete(stopped); stopped = nullptr; }
  };
  join(playbackTask_, playbackStopped_);
  join(outputTask_, outputStopped_);
  pcmBuffer_.bind(nullptr);
#if defined(ARDUINO_ARCH_ESP32) && !defined(SIMULATOR)
  if (pcmStorage_) heap_caps_free(pcmStorage_);
#else
  std::free(pcmStorage_);
#endif
  pcmStorage_ = nullptr;
}

void Mp3ReaderActivity::playbackLoop() {
  bool pendingFirstFrame = !resumeFromProgress_;
  uint32_t decodePositionMs = playbackPositionMs_.load();
  unsigned bufferedFrames = 0;
  while (!stopRequested_.load()) {
    const uint32_t chapterMs = pendingChapterMs_.exchange(UINT32_MAX);
    const int32_t seekSeconds = pendingSeekSeconds_.exchange(0);
    if (chapterMs != UINT32_MAX || seekSeconds != 0) {
      const uint32_t requested = chapterMs != UINT32_MAX ? chapterMs : static_cast<uint32_t>(
          std::clamp<int64_t>(int64_t(playbackPositionMs_.load()) + int64_t(seekSeconds) * 1000, 0, durationMs_));


      const bool seeked = audio_ && (audio_->metadata() ? audio_->seekToMs(requested) :
          audio_->seekSeconds(static_cast<int32_t>((int64_t(requested) - decodePositionMs) / 1000)));
      if (seeked) {
        decodePositionMs = requested;
        bufferedFrames = 0;
        pcmEof_.store(false); pcmReady_.store(false);
        {
          std::lock_guard<std::mutex> lock(playbackPositionMutex_);
          pcmGeneration_.fetch_add(1);
          playbackPositionMs_.store(requested);
        }
        pendingFirstFrame = false;
        if (chapterMs != UINT32_MAX) {
          paused_.store(false);
          INX_SERIAL.printf("[AUDIO][CHAPTER] seek_ms=%lu\n", static_cast<unsigned long>(requested));
        } else {
          INX_SERIAL.printf("[AUDIO][SEEK] offset_seconds=%ld target_ms=%lu\n",
                            static_cast<long>(seekSeconds), static_cast<unsigned long>(requested));
        }
      }
    }
    auto* block = pcmBuffer_.producerSlot();
    if (!block || pcmEof_.load()) { delay(2); continue; }
    AudioClass::Frame frame{};
    if (pendingFirstFrame) { frame = firstFrame_; pendingFirstFrame = false; }
    else if (!audio_ || !audio_->decode(frame)) {
      pcmEof_.store(true); pcmReady_.store(true);
      continue;
    }
    if (!frame.samples || frame.sampleCount > PcmPlaybackBuffer::kSamples ||
        !frame.sampleCount || !frame.channels || !frame.sampleRate) {
      pcmEof_.store(true); pcmReady_.store(true);
      continue;
    }
    std::memcpy(block->samples, frame.samples, frame.sampleCount * sizeof(int16_t));
    block->count = frame.sampleCount; block->channels = frame.channels; block->rate = frame.sampleRate;
    block->generation = pcmGeneration_.load(); block->fromMs = decodePositionMs;
    const uint32_t frameMs = uint64_t(frame.sampleCount) * 1000 / (uint64_t(frame.channels) * frame.sampleRate);
    const uint32_t containerPosition = audio_->positionMs();
    decodePositionMs = containerPosition == UINT32_MAX ? decodePositionMs + frameMs : containerPosition;
    if (durationMs_) decodePositionMs = std::min(durationMs_, decodePositionMs);
    block->toMs = decodePositionMs;
    pcmBuffer_.publish();


    if (++bufferedFrames >= 12) pcmReady_.store(true);
  }
#ifndef SIMULATOR
  if (playbackStopped_) xSemaphoreGive(playbackStopped_);
#endif
#if FREEINK_DEVICE_METALIO_EINK4_PLUS && !defined(SIMULATOR)
  vTaskDeleteWithCaps(nullptr);
#else
  vTaskDelete(nullptr);
#endif
}

void Mp3ReaderActivity::outputTaskEntry(void* context) {
  static_cast<Mp3ReaderActivity*>(context)->outputLoop();
}

void Mp3ReaderActivity::outputLoop() {
  uint32_t generation = pcmGeneration_.load(), denominator = 0;
  uint64_t remainder = 0;
  bool eofReported = false;
  while (!stopRequested_.load()) {
    const uint32_t currentGeneration = pcmGeneration_.load();
    if (generation != currentGeneration) {
      generation = currentGeneration; eofReported = false; denominator = 0; remainder = 0;
    }
    const auto* block = pcmBuffer_.consumerSlot();
    if (block && block->generation != generation) { pcmBuffer_.release(); continue; }
    if (!block) {
      if (pcmEof_.load() && !eofReported) {
        eofReported = true;
        paused_.store(true);
        playbackEnded_.store(true);
      }
      delay(2); continue;
    }
    if (paused_.load() || !pcmReady_.load()) { delay(2); continue; }
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
    if (!bluetooth_audio::playbackOutputReady()) { delay(2); continue; }
#endif
    const uint32_t started = millis();
    const uint32_t rate = PlaybackSpeed::sourceRate(block->rate, speedFifths_.load());
    const uint32_t nextDenominator = rate * block->channels;
    if (denominator != nextDenominator) { denominator = nextDenominator; remainder = 0; }
    const uint64_t paced = uint64_t(block->count) * 1000 + remainder;
    const uint32_t frameMs = paced / denominator;
    remainder = paced % denominator;
    bool pacedBySpeaker = false;
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
    if (speaker_.present()) {
      pacedBySpeaker = speaker_.writePcm(block->samples, block->count, block->channels, rate, 1000);
    }
#endif
    if (!pacedBySpeaker && millis() - started < frameMs) delay(frameMs - (millis() - started));


    {
      std::lock_guard<std::mutex> lock(playbackPositionMutex_);
      if (generation == pcmGeneration_.load()) {
        recordChapterPlayback(block->fromMs, block->toMs);
        playbackPositionMs_.store(block->toMs);
      }
    }
    pcmBuffer_.release();
  }
#ifndef SIMULATOR
  if (outputStopped_) xSemaphoreGive(outputStopped_);
#endif
#if FREEINK_DEVICE_METALIO_EINK4_PLUS && !defined(SIMULATOR)
  vTaskDeleteWithCaps(nullptr);
#else
  vTaskDelete(nullptr);
#endif
}

void Mp3ReaderActivity::loop() {
  if (handlePowerButton()) return;
  if (softLock_.locked()) {
    if (playbackEnded_.exchange(false) && continuousPlayback_ && !embeddedToc_) {
      const int current = currentChapterIndex();
      if (current >= 0 && current + 1 < static_cast<int>(tocEntries_.size())) {
        selectTocEntry(current + 1);
        return;
      }
    }
    pollLockedVolume();
    if (volumePopupVisible_ && millis() >= volumePopupUntilMs_) {
      volumePopupVisible_ = false;
      if (softLockCoverStored_) renderSoftLockControls();
      else renderSoftLockScreen();
    }
    mappedInput.discardPendingTouchTap();
    mappedInput.discardPendingSwipe();
    mappedInput.discardPendingButtonEdges();
    if (millis() - lastProgressSaveMs_ >= 5000) { lastProgressSaveMs_ = millis(); saveProgress(); }
    return;
  }
  if (handleVolumeInput()) return;
  if (volumePopupVisible_ && millis() >= volumePopupUntilMs_) {
    volumePopupVisible_ = false;
    if (metadataVisible_) renderMetadata();
    else if (tocDrawerVisible_) renderTocDrawer();
    else {
#if FREEINK_DEVICE_METALIO_EINK4_PLUS || defined(SIMULATOR)
      auto& drawer = navigation::globalLightDrawer(renderer);
      if (drawer.isOpen() && !inheritedLightDrawer_) {
        drawer.restoreStoredFrameForRender();
        drawer.render();
        renderer.displayBufferAsync();
      } else
#endif
      renderPlaybackScreen();
    }
  }

#if FREEINK_DEVICE_METALIO_EINK4_PLUS


  const bool frontRightHeld = gpio.isFrontRightPressed();
  const bool frontRightPressed = frontRightHeld && !frontRightHeld_;
  frontRightHeld_ = frontRightHeld;
  if (frontRightPressed) {
    metadataVisible_ = false;
    volumePopupVisible_ = false;
    tocDrawerVisible_ = true;
    tocScroll_ = currentTocEntry();
    renderTocDrawer();
    return;
  }
#endif
  float swipeStartX = 0.0f;
  float swipeStartY = 0.0f;
  // The GPIO layer latches a completed swipe after the touch is released, so
  // hasTouch() is already false when these predicates become available.
  const bool touchSwipeUp = mappedInput.wasTouchSwipeUpInScreen(renderer, swipeStartX, swipeStartY);
  const bool touchSwipeDown = !touchSwipeUp &&
                              mappedInput.wasTouchSwipeDownInScreen(renderer, swipeStartX, swipeStartY);
  // Metalio's touch controller is rotated relative to some renderer paths.
  // Keep the renderer-aware check, but accept the default mapped latch too so
  // the audiobook handle cannot miss a completed upward swipe.
  bool audioSwipeUp = touchSwipeUp || mappedInput.wasTouchSwipeUpForRenderer(renderer) ||
                      mappedInput.wasTouchSwipeUp();
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
  // Metalio's HAL reports a physical upward screen gesture as raw Left.
  // Use the latched HAL direction directly as a final fallback; this is only
  // enabled for Metalio and does not alter other boards' touch mappings.
  audioSwipeUp = audioSwipeUp || gpio.touchSwipe() == HalGPIO::TouchSwipe::Left;
#endif

  if (metadataVisible_) {
    if (SubPage::closeInput(renderer, mappedInput, [this] { suppressMetadataBackRelease_ = mappedInput.isPressed(MappedInputManager::Button::Back); metadataVisible_ = false; renderPlaybackScreen(); }, false)) return;
    if (touchSwipeUp || mappedInput.wasReleased(MappedInputManager::Button::Right)) {
      metadataPage_ = std::min(metadataPage_ + 1, metadataPageCount_ - 1); renderMetadata();
    } else if (touchSwipeDown || mappedInput.wasReleased(MappedInputManager::Button::Left)) {
      metadataPage_ = std::max(0, metadataPage_ - 1); renderMetadata();
    }
    if (millis() - lastProgressSaveMs_ >= 5000) { lastProgressSaveMs_ = millis(); saveProgress(); }
    return;
  }



  if (touchSwipeUp || touchSwipeDown) {
    volumePopupVisible_ = false;
    volumePopupUntilMs_ = 0;
  }

  // The bottom handle is a swipe-up affordance, not only a tap target.  Keep
  // this in the audiobook activity so the gesture opens the audiobook TOC
  // before the normal playback input paths get a chance to handle it.
  if (!tocDrawerVisible_ && audioSwipeUp) {
    tocDrawerVisible_ = true;
    tocScroll_ = currentTocEntry();
    renderTocDrawer();
    return;
  }

#if FREEINK_DEVICE_METALIO_EINK4_PLUS || defined(SIMULATOR)
  auto& lightDrawer = navigation::globalLightDrawer(renderer);
  if (inheritedLightDrawer_ && lightDrawer.isOpen()) {



    if (touchSwipeDown && swipeStartY <= 0.15f && onGoBack_) {
      onGoBack_();
      return;
    }
  } else {
    const auto action = lightDrawer.handleInput(mappedInput, true);
    if (action == navigation::LightDrawer::Action::Opened) {
      lightDrawer.render();
      renderer.displayBufferAsync();
      return;
    }
    if (action == navigation::LightDrawer::Action::Closed) {
      lightDrawer.restoreStoredFrameForRender();
      renderer.displayBufferAsync();
      return;
    }
    if (action == navigation::LightDrawer::Action::Adjusted || lightDrawer.isOpen()) return;
  }
#endif

  if (playbackEnded_.exchange(false)) {
    if (continuousPlayback_ && !embeddedToc_) {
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
    if (millis() - lastProgressSaveMs_ >= 5000) { lastProgressSaveMs_ = millis(); saveProgress(); }
    const AudioTocLayout layout = calculateAudioTocLayout(renderer, tocEntries_.size());
    const int sheetTop = layout.sheetTop;
    const int listTop = layout.listTop;
    const int rowHeight = layout.rowHeight;
    const int visibleRows = layout.visibleRows;
    const int maxScroll = std::max(0, static_cast<int>(tocEntries_.size()) - visibleRows);
    const int pageStep = visibleRows;
    // Page the TOC from anywhere inside its sheet, including the handle/header.
    // A swipe that starts above the sheet remains the dismiss gesture.
    const bool swipeStartedInDrawer = static_cast<int>(swipeStartY * renderer.getScreenHeight() + 0.5f) >= sheetTop;
    pollPlaybackProgress();


    if (mappedInput.wasReleased(MappedInputManager::Button::Back) ||
        (touchSwipeDown && !swipeStartedInDrawer)) {
      tocDrawerVisible_ = false;
      if (dismissToc_) { auto dismiss = dismissToc_; dismiss(); }
      else renderPlaybackScreen();
      return;
    }
    if (audioSwipeUp) {
      INX_SERIAL.printf("[%lu] [AUDIO][TOC] swipe-up page scroll=%d->%d max=%d rows=%d\n", millis(), tocScroll_,
                        std::min(maxScroll, tocScroll_ + pageStep), maxScroll, visibleRows);
      tocScroll_ = std::min(maxScroll, tocScroll_ + pageStep);
      renderTocDrawer();
      return;
    }
    if (touchSwipeDown && swipeStartedInDrawer) {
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
        if (dismissToc_) { auto dismiss = dismissToc_; dismiss(); }
        else renderPlaybackScreen();
      } else if (tapPixelY >= listTop) {
        selectTocEntry(tocScroll_ + (tapPixelY - listTop) / rowHeight);
      }
    }
    return;
  }


  pollPlaybackProgress();
  if (millis() - lastProgressSaveMs_ >= 5000) {
    lastProgressSaveMs_ = millis();
    saveProgress();
  }
  float tapX = 0.0f;
  float tapY = 0.0f;
  if (mappedInput.wasTouchTapInScreen(renderer, tapX, tapY) && tapX >= 0.84f && tapY <= 0.12f) {
    if (onGoBack_) onGoBack_();
    return;
  }
  if (mappedInput.wasTouchTapInScreen(renderer, tapX, tapY) && tapY >= 0.93f && tapX >= 0.22f && tapX <= 0.78f) {
    tocDrawerVisible_ = true;
    tocScroll_ = currentTocEntry();
    renderTocDrawer();

  } else if (mappedInput.wasTouchTapInScreen(renderer, tapX, tapY) && tapY >= 230.0f/398 && tapY < 260.0f/398) {
    if (tapX >= 157.0f/240 && tapX < 199.0f/240) cycleSpeed();
    else if (tapX >= 199.0f/240 && tapX <= 237.0f/240) toggleOutput();
  } else if (mappedInput.wasTouchTapInScreen(renderer, tapX, tapY) && tapY >= 320.0f/398 && tapY < 377.0f/398) {
    if (tapX < 55.0f/240) pendingSeekSeconds_.fetch_add(-10);
    else if (tapX < 97.0f/240) skipChapter(-1);
    else if (tapX < 144.0f/240) togglePlayback();
    else if (tapX < 186.0f/240) skipChapter(1);
    else pendingSeekSeconds_.fetch_add(10);
  }
  if (mappedInput.wasReleased(MappedInputManager::Button::Confirm)) togglePlayback();
  if (mappedInput.wasPhysicalPressed(MappedInputManager::Button::Left)) skipChapter(-1);
  else if (mappedInput.wasPhysicalPressed(MappedInputManager::Button::Right)) skipChapter(1);
  if (mappedInput.wasTouchSwipeLeftForRenderer(renderer) || mappedInput.wasTouchSwipeRightForRenderer(renderer)) {
    if (onGoBack_) onGoBack_();
    return;
  }
  if (mappedInput.wasReleased(MappedInputManager::Button::Back)) {
    if (suppressMetadataBackRelease_) { suppressMetadataBackRelease_ = false; return; }
    if (onGoBack_) onGoBack_();
    return;
  }
  if (touchSwipeUp) {
    if (swipeStartY >= 0.80f && onGoBack_) {
      onGoBack_();
    }
  }
}

