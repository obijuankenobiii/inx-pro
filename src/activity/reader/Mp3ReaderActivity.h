#pragma once

#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <freertos/task.h>

#include <atomic>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include <AudioClass.h>
#include <PlaybackSpeed.h>
#include <PcmPlaybackBuffer.h>
#include <AudioSoftLock.h>
#include <AudioVolumeControl.h>
#include <AudioFactory.h>
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
#include <AudioManager.h>
#endif
#include "activity/Activity.h"

/** Minimal audiobook reader: SD/PSRAM MP3 decode feeding the Metalio speaker. */
class BackgroundAudio;

class Mp3ReaderActivity final : public Activity {
  friend class BackgroundAudio;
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
  bool ownsPowerButton() const override { return true; }
  bool isSoftLocked() const override { return softLock_.locked(); }
  uint8_t volumePercent() const { return volumePercent_; }
  void setVolumeFromDrawer(uint8_t percent);

 private:
  static void playbackTaskEntry(void* context);
  void playbackLoop();
  static void outputTaskEntry(void* context);
  void outputLoop();
  bool startPlaybackTasks();
  void stopPlaybackTasks();
  void renderMessage(const char* message, bool loading);
  void renderPlaybackScreen(bool progressUpdate = false);
  void renderSoftLockScreen();
  void renderSoftLockControls();
  bool handlePowerButton();
  void dispatchPowerShortAction();
  void applySoftLock(bool locked);
  void pollLockedVolume();
  bool handleVolumeInput();
  void refreshVolumePopup();
  void restoreSoftLockLight();
  void renderAuthorChapterLine();
  void skipChapter(int direction);
  void cycleSpeed();
  int currentChapterIndex() const;
  void renderPlaybackProgress();
  void pollPlaybackProgress();
  bool useHalfRefreshForProgress();
  void renderVolumePopup();
  void renderTocHandle();
  void renderTocDrawer(bool progressUpdate = false);
  void renderMetadata();
  int currentEmbeddedChapter() const;
  int currentTocEntry() const;
  void adjustVolume(int delta);
  void toggleOutput();
  void togglePlayback();
  void toggleContinuousPlayback();
  void loadOrBuildToc();
  void selectTocEntry(int index);
  bool loadProgress(uint32_t& positionMs) const;
  void saveProgress() const;
  void loadChapterProgress();
  void saveChapterProgress() const;
  void recordChapterPlayback(uint32_t fromMs, uint32_t toMs);
  uint32_t chapterResumePosition(int index) const;
  uint32_t chapterPercent(int index) const;
  uint32_t chapterDuration(int index) const;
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
  bool frontRightHeld_ = false;
#endif
  AudioClass::Frame firstFrame_{};
  TaskHandle_t playbackTask_ = nullptr;
  SemaphoreHandle_t playbackStopped_ = nullptr;
  TaskHandle_t outputTask_ = nullptr;
  SemaphoreHandle_t outputStopped_ = nullptr;
  void* pcmStorage_ = nullptr;
  PcmPlaybackBuffer pcmBuffer_;
  std::atomic<uint32_t> pcmGeneration_{0};
  std::atomic<bool> pcmEof_{false}, pcmReady_{false};
  std::atomic<bool> stopRequested_{false};
  std::atomic<bool> paused_{false};
  std::atomic<bool> playbackEnded_{false};
  std::atomic<int32_t> pendingSeekSeconds_{0};
  std::atomic<uint32_t> pendingChapterMs_{UINT32_MAX};
  std::atomic<uint32_t> playbackPositionMs_{0};
  std::mutex playbackPositionMutex_;
  std::atomic<uint8_t> speedFifths_{PlaybackSpeed::kDefault};
  PlaybackSpeed::TapControl speedTap_;
  AudioSoftLock softLock_;
  uint8_t savedFrontlight_ = 0;
  bool lockedVolumeUpHeld_ = false;
  bool lockedVolumeDownHeld_ = false;
  bool softLockCoverStored_ = false;
  bool continuingSoftLocked_ = false;
  bool background_ = false;
  bool inheritedLightDrawer_ = false;
  std::function<void()> dismissToc_;
  int renderedChapterIndex_ = -2;
  AudioVolumeControl volumeControl_;
  uint8_t volumePercent_ = 80;
  uint32_t volumePopupUntilMs_ = 0;
  bool volumePopupVisible_ = false;
  uint32_t durationMs_ = 0;
  static constexpr uint32_t kProgressRefreshIntervalMs = 5000;
  uint32_t lastProgressRenderMs_ = 0;
  uint32_t renderedProgressSecond_ = UINT32_MAX;
  uint8_t progressRefreshCount_ = 0;
  uint32_t lastProgressSaveMs_ = 0;
  bool resumeFromProgress_ = false;
  bool continuousPlayback_ = false;
  bool bluetoothOutput_ = false;
  struct TocEntry {
    std::string path;
    std::string name;
    uint32_t sizeBytes = 0;
    uint32_t startMs = 0;
  };
  std::vector<TocEntry> tocEntries_;
  struct ChapterProgress {
    uint32_t startMs = 0;
    uint32_t resumeMs = 0;
    uint32_t playedMs = 0;
  };
  std::vector<ChapterProgress> chapterProgress_;
  mutable std::mutex chapterProgressMutex_;
  bool embeddedToc_ = false;
  bool tocDrawerVisible_ = false;
  std::vector<uint8_t> tocRenderedPercent_;
  bool metadataVisible_ = false;
  bool suppressMetadataBackRelease_ = false;
  int metadataPage_ = 0, metadataPageCount_ = 1;
  int tocScroll_ = 0;
  bool replacementOpen_ = false;
  std::string tocPendingPath_;
};

