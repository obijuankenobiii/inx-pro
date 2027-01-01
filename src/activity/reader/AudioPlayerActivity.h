#pragma once
#include "activity/Activity.h"
#include "system/BackgroundAudio.h"

/** Foreground view of the shared audiobook session; exiting never stops audio. */
class AudioPlayerActivity final : public Activity {
 public:
  AudioPlayerActivity(GfxRenderer& renderer, MappedInputManager& input, std::string path,
                      std::function<void()> back, std::function<void(const std::string&)> openAudio = {})
      : Activity("Reader", renderer, input), path_(std::move(path)), back_(std::move(back)), open_(std::move(openAudio)) {}
  void onEnter() override {
    auto& audio = BackgroundAudio::instance();
    audio.bind(renderer, mappedInput);
    audio.open(path_, back_, open_);
  }
  void onExit() override { BackgroundAudio::instance().leavePlayer(); }
  void loop() override { BackgroundAudio::instance().loopPlayer(); }
  bool preventAutoSleep() override { return true; }
  bool allowGlobalPowerRefresh() override { return false; }
  bool handlesReaderPowerButton() const override { return true; }
  bool ownsPowerButton() const override { return true; }
  bool isSoftLocked() const override { return BackgroundAudio::instance().isSoftLocked(); }
 private:
  std::string path_;
  std::function<void()> back_;
  std::function<void(const std::string&)> open_;
};
