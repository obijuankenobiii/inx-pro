#include "Mp3ReaderActivity.h"

#include <Arduino.h>
#include <HalDisplay.h>
#include <GfxRenderer.h>
#include <ImageRender.h>

#include <algorithm>
#include <cstdio>

#include "system/Fonts.h"
#include "system/MappedInputManager.h"
#include "system/ScreenComponents.h"
#include "system/CrashLog.h"

namespace {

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

  char currentText[12] = "0:00";
  std::snprintf(currentText, sizeof(currentText), "%lu:%02lu",
                static_cast<unsigned long>(boundedPosition / 60000UL),
                static_cast<unsigned long>((boundedPosition / 1000UL) % 60UL));
  char totalText[12] = "--:--";
  if (durationMs > 0) {
    std::snprintf(totalText, sizeof(totalText), "-%lu:%02lu",
                  static_cast<unsigned long>(durationMs / 60000UL),
                  static_cast<unsigned long>((durationMs / 1000UL) % 60UL));
  }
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
  renderer.rectangle.fill(x(21), y(18), x(197), y(196), false, true);
  bool coverRendered = false;
  if (!coverPath_.empty()) {
    ImageRender::Options coverOptions;
    coverOptions.cropToFill = true;
    coverOptions.useDisplayCache = false;
    coverRendered = ImageRender::create(renderer, coverPath_).render(x(21), y(18), x(197), y(196), coverOptions);
  }
  if (!coverRendered) {
    renderer.rectangle.fill(x(21), y(18), x(197), y(196), false, true);
    renderer.rectangle.render(x(21), y(18), x(197), y(196), true, true);
    const int coverFont = systemFontIdForPointSize(static_cast<int>(15 * sx));
    renderCenteredAt(coverFont, x(120), y(94), "MUSIC");
    renderCenteredAt(coverFont, x(120), y(119), "PLAYER");
  } else {
    renderer.rectangle.render(x(21), y(18), x(197), y(196), true, true);
  }

  const int titleFont = systemFontIdForPointSize(static_cast<int>(12 * sx));
  const int smallFont = systemFontIdForPointSize(static_cast<int>(7 * sx));
  std::string title = path_;
  const size_t separator = title.find_last_of("/\\");
  if (separator != std::string::npos) title.erase(0, separator + 1);
  title = renderer.text.truncate(titleFont, title.c_str(), x(170));
  renderer.text.render(titleFont, x(21), y(237), title.c_str(), true);
  renderer.text.renderGray(smallFont, x(21), y(262), "MP3 audiobook");

  // Small filled heart at the right of the title row.
  renderer.circle.render(x(207), y(248), x(5), true);
  renderer.circle.render(x(214), y(248), x(5), true);
  const int heartX[] = {x(202), x(219), x(210)};
  const int heartY[] = {y(250), y(250), y(258)};
  renderer.polygon.render(heartX, heartY, 3, true, true);

  drawPlaybackProgress(renderer, playbackPositionMs_.load(), durationMs_, false);

  const int controlY = y(339);
  renderer.circle.render(x(28), controlY, x(8), true);
  renderer.line.render(x(25), controlY, x(31), controlY, false);

  const int previousX[] = {x(65), x(77), x(77)};
  const int previousY[] = {controlY, y(333), y(345)};
  renderer.polygon.render(previousX, previousY, 3, true, true);
  renderer.line.render(x(80), y(332), x(80), y(346), true);

  renderer.circle.render(x(119), controlY, x(24), true);
  renderer.rectangle.fill(x(113), y(331), x(4), y(16), false);
  renderer.rectangle.fill(x(121), y(331), x(4), y(16), false);

  const int nextX[] = {x(173), x(161), x(161)};
  const int nextY[] = {controlY, y(333), y(345)};
  renderer.polygon.render(nextX, nextY, 3, true, true);
  renderer.line.render(x(158), y(332), x(158), y(346), true);

  renderer.circle.render(x(210), controlY, x(8), true);
  renderer.line.render(x(207), controlY, x(213), controlY, false);
  renderer.line.render(x(210), y(336), x(214), controlY, false);
  renderer.displayBuffer(HalDisplay::FAST_REFRESH);
}

void Mp3ReaderActivity::renderPlaybackProgress() {
  renderer.syncWriteBufferFromActive();
  drawPlaybackProgress(renderer, playbackPositionMs_.load(), durationMs_, true);
  renderer.displayBufferAsync(HalDisplay::FAST_REFRESH);
}

void Mp3ReaderActivity::onEnter() {
  Activity::onEnter();
  CrashLog::stage("mp3:enter");
  stopRequested_ = false;
  pendingSeekSeconds_.store(0);
  playbackPositionMs_.store(0);
  durationMs_ = 0;
  coverPath_.clear();
  lastProgressRenderMs_ = 0;
  renderer.setOrientation(GfxRenderer::Orientation::Portrait);
  mappedInput.setInvertDirectionalAxes180(false);
  renderMessage("Opening audiobook...", true);

  CrashLog::stage("mp3:decode-first-frame");
  if (!stream_.open(path_) || !stream_.decode(firstFrame_)) {
    CrashLog::trace("mp3 open/decode failed path=%s", path_.c_str());
    failAndReturn("Could not open MP3");
    return;
  }
  coverPath_ = stream_.coverPath();
  durationMs_ = stream_.durationSeconds() * 1000UL;
  CrashLog::trace("mp3 opened path=%s frame=%luHz/%uch samples=%lu duration=%lums cover=%s",
                  path_.c_str(), static_cast<unsigned long>(firstFrame_.sampleRate), firstFrame_.channels,
                  static_cast<unsigned long>(firstFrame_.sampleCount), static_cast<unsigned long>(durationMs_),
                  coverPath_.empty() ? "none" : coverPath_.c_str());

#if !FREEINK_DEVICE_METALIO_EINK4_PLUS
  stream_.close();
  failAndReturn("Speaker unavailable");
  return;
#else
  CrashLog::stage("mp3:speaker-begin");
  if (!speaker_.begin()) {
    CrashLog::trace("mp3 speaker begin failed source=%luHz/%uch", static_cast<unsigned long>(firstFrame_.sampleRate),
                    firstFrame_.channels);
    stream_.close();
    failAndReturn("Speaker unavailable");
    return;
  }
  speaker_.setVolume(80);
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
    stream_.close();
    failAndReturn("Could not start audiobook");
    return;
  }
  renderPlaybackScreen();
  CrashLog::stage("mp3:playing");
  CrashLog::trace("mp3 playback task started");
}

void Mp3ReaderActivity::onExit() {
  Activity::onExit();
  stopRequested_ = true;
  if (playbackTask_) {
    if (!playbackStopped_ || xSemaphoreTake(playbackStopped_, pdMS_TO_TICKS(2500)) != pdTRUE) {
      vTaskDelete(playbackTask_);
    }
    playbackTask_ = nullptr;
  }
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
  speaker_.powerDown();
#endif
  stream_.close();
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
  bool pendingFirstFrame = true;
  uint32_t localPositionMs = playbackPositionMs_.load();
  uint32_t frameCount = 0;
  uint32_t speakerMissCount = 0;
  while (!stopRequested_) {
    const int32_t seekSeconds = pendingSeekSeconds_.exchange(0);
    if (seekSeconds != 0) {
      if (stream_.seekSeconds(seekSeconds)) {
        const int64_t requested = static_cast<int64_t>(localPositionMs) +
                                  static_cast<int64_t>(seekSeconds) * 1000LL;
        localPositionMs = static_cast<uint32_t>(std::max<int64_t>(0, std::min<int64_t>(durationMs_, requested)));
        playbackPositionMs_.store(localPositionMs);
      }
      pendingFirstFrame = false;
    }
    CrashLog::stage("mp3:decode");
    Mp3Stream::Frame frame{};
    if (pendingFirstFrame) {
      frame = firstFrame_;
      pendingFirstFrame = false;
    } else if (!stream_.decode(frame)) {
      CrashLog::trace("mp3 decode ended frames=%lu position=%lums", static_cast<unsigned long>(frameCount),
                      static_cast<unsigned long>(localPositionMs));
      break;
    }
    if (stopRequested_) break;
    const uint32_t frameDurationMs = frame.channels > 0 && frame.sampleRate > 0
                                         ? static_cast<uint32_t>((static_cast<uint64_t>(frame.sampleCount) * 1000ULL) /
                                                                  (static_cast<uint64_t>(frame.channels) * frame.sampleRate))
                                         : 26;
    bool sentToSpeaker = false;
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
    if (speaker_.present()) {
      CrashLog::stage("mp3:write");
      sentToSpeaker = speaker_.writePcm(frame.samples, frame.sampleCount, frame.channels, frame.sampleRate, 1000);
      CrashLog::stage("mp3:write-done");
    } else {
      CrashLog::stage("mp3:speaker-not-ready");
      ++speakerMissCount;
    }
#endif
    ++frameCount;
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
    if (!sentToSpeaker && speaker_.present()) ++speakerMissCount;
    if (frameCount <= 5 || frameCount % 25 == 0) {
      CrashLog::trace("mp3 frame=%lu pos=%lums speaker=%d sent=%d misses=%lu rate=%luHz ch=%u samples=%lu",
                      static_cast<unsigned long>(frameCount), static_cast<unsigned long>(localPositionMs),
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
    // Keep decode-only playback paced if the speaker is unavailable.
#if !FREEINK_DEVICE_METALIO_EINK4_PLUS
    vTaskDelay(pdMS_TO_TICKS(std::max<uint32_t>(1, frameDurationMs)));
#elif defined(FREEINK_DEVICE_METALIO_EINK4_PLUS)
    if (!sentToSpeaker) vTaskDelay(pdMS_TO_TICKS(std::max<uint32_t>(1, frameDurationMs)));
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
  if (millis() - lastProgressRenderMs_ >= 500) {
    lastProgressRenderMs_ = millis();
    renderPlaybackProgress();
  }
  float tapX = 0.0f;
  float tapY = 0.0f;
  if (mappedInput.wasTouchTapInScreen(renderer, tapX, tapY) && tapY >= 0.72f) {
    if (tapX < 0.45f) {
      pendingSeekSeconds_.fetch_add(-5);
    } else if (tapX > 0.55f) {
      pendingSeekSeconds_.fetch_add(5);
    }
  }
  if (mappedInput.wasReleased(MappedInputManager::Button::Left) ||
      (mappedInput.hasTouch() && mappedInput.wasTouchSwipeLeftForRenderer(renderer))) {
    pendingSeekSeconds_.fetch_add(-5);
  } else if (mappedInput.wasReleased(MappedInputManager::Button::Right) ||
             (mappedInput.hasTouch() && mappedInput.wasTouchSwipeRightForRenderer(renderer))) {
    pendingSeekSeconds_.fetch_add(5);
  }
  if (mappedInput.wasReleased(MappedInputManager::Button::Back)) {
    if (onGoBack_) onGoBack_();
    return;
  }
  if (mappedInput.hasTouch() && mappedInput.wasTouchSwipeUpForRenderer(renderer)) {
    if (onGoBack_) onGoBack_();
  }
}

