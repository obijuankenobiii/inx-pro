#pragma once

#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <freertos/task.h>

#include <atomic>
#include <string>

#include <Mp3Stream.h>
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
#include <AudioManager.h>
#endif
#include "activity/Activity.h"

/** Minimal audiobook reader: SD/PSRAM MP3 decode feeding the Metalio speaker. */
class Mp3ReaderActivity final : public Activity {
 public:
  explicit Mp3ReaderActivity(GfxRenderer& renderer, MappedInputManager& mappedInput, std::string path,
                             std::function<void()> onGoBack)
      : Activity("Reader", renderer, mappedInput), path_(std::move(path)), onGoBack_(std::move(onGoBack)) {}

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
  void failAndReturn(const char* message);

  std::string path_;
  std::string coverPath_;
  std::function<void()> onGoBack_;
  Mp3Stream stream_;
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
  AudioManager speaker_;
#endif
  Mp3Stream::Frame firstFrame_{};
  TaskHandle_t playbackTask_ = nullptr;
  SemaphoreHandle_t playbackStopped_ = nullptr;
  volatile bool stopRequested_ = false;
  std::atomic<int32_t> pendingSeekSeconds_{0};
  std::atomic<uint32_t> playbackPositionMs_{0};
  uint32_t durationMs_ = 0;
  uint32_t lastProgressRenderMs_ = 0;
};

