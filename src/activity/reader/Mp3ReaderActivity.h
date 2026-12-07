#pragma once

#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <freertos/task.h>

#include <atomic>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include <AudioClass.h>
#include <AudioFactory.h>
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
#include <AudioManager.h>
#endif
#include "activity/Activity.h"

/** Minimal audiobook reader: SD/PSRAM MP3 decode feeding the Metalio speaker. */
class Mp3ReaderActivity final : public Activity {
 public:
  explicit Mp3ReaderActivity(GfxRenderer& renderer, MappedInputManager& mappedInput, std::string path,
                             std::function<void()> onGoBack,
                             std::function<void(const std::string&)> onOpenAudio = {})
      : Activity("Reader", renderer, mappedInput),
        path_(std::move(path)),
        onGoBack_(std::move(onGoBack)),
        onOpenAudio_(std::move(onOpenAudio)) {}

  void onEnter() override;
  void onExit() override;
  void loop() override;
  bool preventAutoSleep() override { return true; }
  bool allowGlobalPowerRefresh() override { return false; }
  bool handlesReaderPowerButton() const override { return true; }

 private:
  static void playbackTaskEntry(void* context);
  void playbackLoop();
  void renderMessage(const char* message, bool loading);
  void renderPlaybackScreen();
  void renderPlaybackProgress();
  void renderVolumePopup();
  void renderTocHandle();
  void renderTocDrawer();
  void adjustVolume(int delta);
  void togglePlayback();
  void toggleContinuousPlayback();
  void loadOrBuildToc();
  void selectTocEntry(int index);
  bool loadProgress(uint32_t& positionMs) const;
  void saveProgress() const;
  bool loadContinuousPlayback() const;
  void saveContinuousPlayback() const;
  void failAndReturn(const char* message);

  std::string path_;
  std::string coverPath_;
  std::function<void()> onGoBack_;
  std::function<void(const std::string&)> onOpenAudio_;
  std::unique_ptr<AudioClass> audio_;
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
  AudioManager speaker_;
#endif
  AudioClass::Frame firstFrame_{};
  TaskHandle_t playbackTask_ = nullptr;
  SemaphoreHandle_t playbackStopped_ = nullptr;
  volatile bool stopRequested_ = false;
  std::atomic<bool> paused_{false};
  std::atomic<bool> playbackEnded_{false};
  std::atomic<int32_t> pendingSeekSeconds_{0};
  std::atomic<uint32_t> playbackPositionMs_{0};
  uint8_t volumePercent_ = 80;
  uint32_t volumePopupUntilMs_ = 0;
  bool volumePopupVisible_ = false;
  uint32_t durationMs_ = 0;
  uint32_t lastProgressRenderMs_ = 0;
  uint32_t lastProgressSaveMs_ = 0;
  bool resumeFromProgress_ = false;
  bool continuousPlayback_ = false;
  struct TocEntry {
    std::string path;
    std::string name;
    uint32_t sizeBytes = 0;
  };
  std::vector<TocEntry> tocEntries_;
  bool tocDrawerVisible_ = false;
  int tocScroll_ = 0;
  bool replacementOpen_ = false;
  std::string tocPendingPath_;
};

