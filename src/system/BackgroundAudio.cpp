#include "BackgroundAudio.h"

#include <ImageRender.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <SDCardManager.h>
#if defined(ARDUINO_ARCH_ESP32) && !defined(SIMULATOR)
#include <esp_heap_caps.h>
#endif
#include "activity/reader/Mp3ReaderActivity.h"
#include "images/SkipBack10Icon.h"
#include "images/Close.h"
#include "images/SkipForward10Icon.h"
#include "images/SkipForwardIcon.h"
#include "images/AudioFile.h"
#include "system/MappedInputManager.h"
#include "system/Fonts.h"
#include "system/UiLayout.h"
#include "util/SdIoMutex.h"
#if INX_HAS_FRONTLIGHT || FREEINK_DEVICE_X4PRO || FREEINK_DEVICE_MURPHY_M4 || FREEINK_DEVICE_PICCO || FREEINK_DEVICE_EEGO_A4
#include "activity/page/navigation/LightDrawer.h"
#endif


namespace {
uint8_t* allocateFrame(size_t bytes) {
#if defined(ARDUINO_ARCH_ESP32) && !defined(SIMULATOR)
  return static_cast<uint8_t*>(heap_caps_malloc(bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
#else
  return static_cast<uint8_t*>(std::malloc(bytes));
#endif
}
bool lightDrawerOpen(GfxRenderer& renderer) {
#if INX_HAS_FRONTLIGHT || FREEINK_DEVICE_X4PRO || FREEINK_DEVICE_MURPHY_M4 || FREEINK_DEVICE_PICCO || FREEINK_DEVICE_EEGO_A4
  return navigation::globalLightDrawer(renderer).isOpen();
#else
  return false;
#endif
}
struct MiniLayout {
  int x, y, width, height, coverX, coverY, coverSize, left, right, controlY, closeX, closeY;
};
MiniLayout miniLayout(GfxRenderer& r, bool reading) {
  const int width = r.getScreenWidth(), fullHeight = r.getFullScreenHeight();
  const int cover = std::max(56, std::min(width, fullHeight) * 13 / 100);
  if (reading) {
    const int inset = UiLayout::PAGE_INSET;
    const int height = inset * 2 + cover, top = fullHeight - height;
    const int left = inset + cover + 12, right = width - inset;
    return {0, top, width, height, inset, top + inset, cover, left, right, top + height / 2,
            left + 13 * (right - left) / 14, top + height / 2};
  }
  const int inset = UiLayout::PAGE_INSET;
  const int height = std::max(width * 23 / 100,
      r.text.getLineHeight(systemFontId()) +
      r.text.getLineHeight(systemFontIdForPointSize(8)) * 2 + 28);
  const int top = fullHeight - inset - height;
  const int art = height - 8;
  const int radius = std::max(18, height * 17 / 100);
  return {inset, top, width - inset * 2, height, inset + 4, top + 4, art,
          inset + art + 20, width - inset - 16, top + height / 4,
          width - inset - 16 - radius, top + height / 4};
}
void audioTime(char* text, size_t size, uint32_t ms) {
  const unsigned seconds = ms / 1000;
  if (seconds >= 3600) std::snprintf(text, size, "%u:%02u:%02u", seconds / 3600, seconds / 60 % 60, seconds % 60);
  else std::snprintf(text, size, "%u:%02u", seconds / 60, seconds % 60);
}
}

BackgroundAudio& BackgroundAudio::instance() { static BackgroundAudio audio; return audio; }
BackgroundAudio::BackgroundAudio() { loadVolumePreference(); }
BackgroundAudio::~BackgroundAudio() { stop(); }

namespace {
constexpr char kAudioVolumePath[] = "/.metadata/audio/volume.bin";
}

void BackgroundAudio::loadVolumePreference() {
  FsFile file;
  SdIoMutex::Lock lock;
  if (!SdMan.openFileForRead("AUDIOVOL", kAudioVolumePath, file)) return;
  uint8_t saved = 0;
  const bool ok = file.read(&saved, sizeof(saved)) == sizeof(saved);
  file.close();
  if (ok && saved <= 100) volumePercent_ = saved;
}

void BackgroundAudio::saveVolumePreference() const {
  SdIoMutex::Lock lock;
  if (!SdMan.exists("/.metadata/audio")) SdMan.mkdir("/.metadata/audio");
  FsFile file;
  if (!SdMan.openFileForWrite("AUDIOVOL", kAudioVolumePath, file)) return;
  file.write(&volumePercent_, sizeof(volumePercent_));
  file.close();
}

void BackgroundAudio::bind(GfxRenderer& renderer, MappedInputManager& input) {
  renderer_ = &renderer;
  input_ = &input;
  if (active() && view_ == View::Background) {
    renderer.setFrameOverlay([](void* context) { static_cast<BackgroundAudio*>(context)->renderMini(); }, this);
  } else {
    renderer.setFrameOverlay(nullptr, nullptr);
  }
}

void BackgroundAudio::setUiCallbacks(std::function<bool()> redraw, std::function<void(bool)> suspend,
                                    std::function<bool(const std::function<void()>&)> stable, std::function<void()> viewportChanged) {
  redraw_ = std::move(redraw);
  suspend_ = std::move(suspend);
  stable_ = std::move(stable);
  viewportChanged_ = std::move(viewportChanged);
}

bool BackgroundAudio::active() const { return player_ && player_->audio_ != nullptr; }
bool BackgroundAudio::isSoftLocked() const { return active() && player_->softLock_.locked(); }
bool BackgroundAudio::keepsAwake() const { return active() && !player_->paused_.load(); }
bool BackgroundAudio::hasModal() const {
  return view_ == View::PlayerOverlay || view_ == View::TocOverlay || view_ == View::LockOverlay || view_ == View::VolumeOverlay;
}

uint8_t BackgroundAudio::volumePercent() const { return player_ ? player_->volumePercent() : volumePercent_; }

void BackgroundAudio::setVolumePercent(const uint8_t percent) {
  volumePercent_ = std::min<uint8_t>(100, percent);
  saveVolumePreference();
  if (player_) player_->setVolumeFromDrawer(volumePercent_);
}

void BackgroundAudio::showVolumeOverlay() {
  if (!active() || view_ != View::Background) return;
  player_->volumePopupVisible_ = true;
  player_->volumePopupUntilMs_ = millis() + 2000;
  openOverlay(View::VolumeOverlay);
}

bool BackgroundAudio::hasAudioToc() const { return active() && !player_->tocEntries_.empty(); }
int BackgroundAudio::audioTocCount() const {
  return hasAudioToc() ? static_cast<int>(player_->tocEntries_.size()) : 0;
}
std::string BackgroundAudio::audioTocTitle(const int index) const {
  if (!hasAudioToc() || index < 0 || index >= audioTocCount()) return {};
  return player_->tocEntries_[static_cast<size_t>(index)].name;
}
uint32_t BackgroundAudio::audioTocStartMs(const int index) const {
  if (!hasAudioToc() || index < 0 || index >= audioTocCount()) return 0;
  return player_->tocEntries_[static_cast<size_t>(index)].startMs;
}
int BackgroundAudio::audioCurrentChapter() const { return hasAudioToc() ? player_->currentEmbeddedChapter() : -1; }
bool BackgroundAudio::audioPaused() const { return !active() || player_->paused_.load(); }
void BackgroundAudio::audioSelectChapter(const int index) { if (hasAudioToc()) player_->selectTocEntry(index); }
void BackgroundAudio::audioSeekSeconds(const int seconds) {
  if (active()) player_->pendingSeekSeconds_.fetch_add(seconds);
}
void BackgroundAudio::audioTogglePlayback() { if (active()) player_->togglePlayback(); }
int BackgroundAudio::miniHeight() const {
  return renderer_ ? UiLayout::PAGE_INSET * 2 + std::max(56, std::min(renderer_->getScreenWidth(), renderer_->getFullScreenHeight()) * 13 / 100) : 0;
}
void BackgroundAudio::updateViewport() {
  if (renderer_) renderer_->setReservedBottomInset(active() && view_ == View::Background && lightDrawerOpen(*renderer_)
                                                       ? miniHeight()
                                                       : 0);
}

void BackgroundAudio::setReadingContext(bool reading) {
  if (reading_ == reading) return;
  reading_ = reading;
  readingPageReady_ = !reading;
  updateViewport();
  lastMiniRenderMs_ = 0;
}

void BackgroundAudio::notifyReadingPageRendered() {
  if (!reading_) return;
  readingPageReady_ = true;
  lastMiniRenderMs_ = 0;
}

void BackgroundAudio::open(const std::string& requestedPath, std::function<void()> back,
                           std::function<void(const std::string&)> openAudio) {
  if (!renderer_ || !input_) return;
  // Startup failure may navigate back and destroy the foreground view that
  // supplied this string. Replacing an inactive player can own it too.
  const std::string path = requestedPath;
  if (hasModal()) closeOverlay(false);
  if (player_ && (player_->path_ != path || !active())) stop();
  view_ = View::Player;
  renderer_->setReservedBottomInset(0);
  renderer_->setOrientation(GfxRenderer::Portrait);
  input_->setInvertDirectionalAxes180(false);
  if (!player_) {
    player_.reset(new Mp3ReaderActivity(*renderer_, *input_, path, std::move(back), std::move(openAudio)));
    player_->setVolumeFromDrawer(volumePercent_);
    auto* const openingPlayer = player_.get();
    openingPlayer->onEnter();
    if (player_.get() != openingPlayer) return;
    if (!active()) {
      // onEnter already returned to the caller's screen. Release the failed
      // session without refreshing or clearing that newly rendered screen.
      stop(false);
      return;
    }
    INX_SERIAL.printf("[AUDIO][SESSION] started path=%s\n", path.c_str());
  } else {
    player_->onGoBack_ = std::move(back);
    player_->onOpenAudio_ = std::move(openAudio);
    player_->dismissToc_ = {};
    player_->background_ = false;
    player_->tocDrawerVisible_ = false;
    if (isSoftLocked()) player_->renderSoftLockScreen();
    else player_->renderPlaybackScreen();
    INX_SERIAL.printf("[AUDIO][SESSION] resumed-view position_ms=%lu\n",
                      static_cast<unsigned long>(player_->playbackPositionMs_.load()));
  }
}

void BackgroundAudio::leavePlayer() {
  if (!player_ || view_ != View::Player) return;
  player_->background_ = true;
  player_->onGoBack_ = {};
  player_->onOpenAudio_ = {};
  player_->dismissToc_ = {};
  player_->tocDrawerVisible_ = false;
  player_->metadataVisible_ = false;
  player_->volumePopupVisible_ = false;
  player_->saveProgress();
  view_ = View::Background;
  updateViewport();
  lastMiniRenderMs_ = 0;
  INX_SERIAL.printf("[AUDIO][SESSION] background position_ms=%lu\n",
                    static_cast<unsigned long>(player_->playbackPositionMs_.load()));
}

void BackgroundAudio::loopPlayer() { if (player_ && view_ == View::Player) player_->loop(); }

void BackgroundAudio::stop(const bool redraw) {
  const bool hadAudioUi = player_ != nullptr || view_ != View::None;
  if (hasModal()) closeOverlay(false);
  view_ = View::None;
  pendingActions_.clear();
  miniTouch_ = false;
  if (renderer_) renderer_->setFrameOverlay(nullptr, nullptr);
  if (renderer_) renderer_->setReservedBottomInset(0);
  if (player_) { player_->onExit(); player_.reset(); }
  if (redraw && hadAudioUi && renderer_) {
    renderer_->clearScreen(0xFF);
    if (redraw_) redraw_();
    renderer_->displayBuffer();
  }
  INX_SERIAL.println("[AUDIO][SESSION] stopped");
}

void BackgroundAudio::pumpPlayback() {
  if (!active() || view_ == View::Player || (hasModal() && view_ != View::VolumeOverlay)) return;
  if (millis() - player_->lastProgressSaveMs_ >= 5000) {
    player_->lastProgressSaveMs_ = millis();
    player_->saveProgress();
  }
  if (player_->playbackEnded_.exchange(false) && player_->continuousPlayback_ && !player_->embeddedToc_) {
    const int index = player_->currentChapterIndex();
    if (index >= 0 && index + 1 < static_cast<int>(player_->tocEntries_.size())) {
      const auto orientation = renderer_->getOrientation();
      const bool invert = input_->invertDirectionalAxes180();
      player_->selectTocEntry(index + 1);
      renderer_->setOrientation(orientation);
      input_->setInvertDirectionalAxes180(invert);
      if (!active()) { stop(); if (redraw_) redraw_(); }
    }
  }
}

void BackgroundAudio::tick() {
  if (!active() || !renderer_) return;
  updateViewport();
  if (view_ == View::VolumeOverlay) { pumpPlayback(); return; }
  if (view_ != View::Background) return;
  const auto update = [this] {
    for (const int action : pendingActions_) {
      const auto orientation = renderer_->getOrientation();
      const bool invert = input_->invertDirectionalAxes180();
      if (action == -10 || action == 10) { player_->pendingSeekSeconds_.fetch_add(action); INX_SERIAL.printf("[AUDIO][MINI] skip_seconds=%d\n", action); }
      else if (action < 0) { player_->skipChapter(-1); INX_SERIAL.println("[AUDIO][MINI] previous"); }
      else if (action > 0) { player_->skipChapter(1); INX_SERIAL.println("[AUDIO][MINI] next"); }
      else { player_->togglePlayback(); INX_SERIAL.printf("[AUDIO][MINI] paused=%u\n", player_->paused_.load() ? 1 : 0); }
      renderer_->setOrientation(orientation);
      input_->setInvertDirectionalAxes180(invert);
      lastMiniRenderMs_ = 0;
      if (!active()) break;
    }
    pendingActions_.clear();
    if (!active()) { stop(); if (redraw_) redraw_(); return; }
    pumpPlayback();
    updateViewport();
    const bool drawer = lightDrawerOpen(*renderer_);
    if (active() && drawer &&
        (lastMiniRenderMs_ == 0 || miniPaused_ != player_->paused_.load() ||
         (!player_->paused_.load() && millis() - lastMiniRenderMs_ >= Mp3ReaderActivity::kProgressRefreshIntervalMs)) &&
        !renderer_->isRefreshBusy()) refreshMini();
  };
  if (stable_) stable_(update);
  else update();
}

void BackgroundAudio::renderMini() {
  if (!active()) return;
  if (view_ != View::Background) {
    if (player_->volumePopupVisible_ && millis() < player_->volumePopupUntilMs_)
      player_->renderVolumePopup();
    return;
  }
  auto& r = *renderer_;
  const bool drawer = lightDrawerOpen(r);
  if (!drawer) return;
  const bool compact = false;
  const auto layout = miniLayout(r, compact);
  const int coverSize = layout.coverSize;
  const float unit = std::min(r.getScreenWidth(), r.getFullScreenHeight()) / 240.0f;
  const auto px = [unit](float n) { return static_cast<int>(n * unit + 0.5f); };
  const bool wasImage = r.isImageRendering();
  r.setImageRendering(false);
  if (compact) {
    r.rectangle.fill(layout.x, layout.y, layout.width, layout.height,
                     static_cast<int>(GfxRenderer::FillTone::Paper));
    r.line.render(0, layout.y, layout.width - 1, layout.y, true);
  } else {
    const int borderY = layout.coverY - UiLayout::PAGE_INSET - 1;
    r.rectangle.fill(0, borderY, r.getScreenWidth(), r.getFullScreenHeight() - borderY,
                     static_cast<int>(GfxRenderer::FillTone::Paper));
    r.line.render(0, borderY, r.getScreenWidth() - 1, borderY, true);
  }
  if (!player_->coverPath_.empty()) {
    ImageRender::Options options;
    options.cropToFill = true;
    options.roundedOutside = BitmapRender::RoundedOutside::SubtlePaperOutside;
    options.useDisplayCache = true;
    ImageRender::create(r, player_->coverPath_).render(layout.coverX, layout.coverY, coverSize, coverSize, options);
  } else {
    r.rectangle.fill(layout.coverX, layout.coverY, coverSize, coverSize,
                     static_cast<int>(GfxRenderer::FillTone::Paper));
    r.rectangle.render(layout.coverX, layout.coverY, coverSize, coverSize, true);
    const int iconSize = std::min(40, std::max(20, coverSize / 2));
    r.bitmap.iconScaled(AudioFile, layout.coverX + (coverSize - iconSize) / 2,
                        layout.coverY + (coverSize - iconSize) / 2,
                        40, 40, iconSize, iconSize);
  }
  if (!compact) {
    const auto* metadata = player_->audio_->metadata();
    const std::string title = metadata && !metadata->title.empty() ? metadata->title :
        player_->path_.substr(player_->path_.find_last_of('/') + 1);
    const std::string author = metadata ? metadata->artist : std::string();
    const int titleFont = systemFontId(), detailFont = systemFontIdForPointSize(8);
    const int radius = std::max(18, layout.height * 17 / 100);
    const int textWidth = std::max(1, layout.closeX - radius - 12 - layout.left);
    const int titleTop = layout.y + 12;
    const int authorTop = titleTop + r.text.getLineHeight(titleFont) + 2;
    r.text.renderUntranslated(titleFont, layout.left, titleTop,
        r.text.truncateUntranslated(titleFont, title.c_str(), textWidth).c_str());
    r.text.renderGrayUntranslated(detailFont, layout.left, authorTop,
        r.text.truncateUntranslated(detailFont, author.c_str(), textWidth).c_str());

    r.circle.render(layout.closeX, layout.controlY, radius, false);
    const int icon = radius * 4 / 5;
    if (player_->paused_.load()) {
      const int xx[] = {layout.closeX - icon / 3, layout.closeX - icon / 3, layout.closeX + icon / 2};
      const int yy[] = {layout.controlY - icon / 2, layout.controlY + icon / 2, layout.controlY};
      r.polygon.render(xx, yy, 3, true, true);
    } else {
      const int bar = std::max(2, icon / 4);
      r.rectangle.fill(layout.closeX - bar - bar / 2, layout.controlY - icon / 2, bar, icon,
                       static_cast<int>(GfxRenderer::FillTone::Ink));
      r.rectangle.fill(layout.closeX + bar / 2, layout.controlY - icon / 2, bar, icon,
                       static_cast<int>(GfxRenderer::FillTone::Ink));
    }

    const uint32_t duration = player_->durationMs_, position = std::min(duration, player_->playbackPositionMs_.load());
    char total[24];
    audioTime(total, sizeof(total), duration);
    const int timerWidth = r.text.getWidth(detailFont, total);
    const int progressY = layout.y + layout.height - 22;
    const int trackRight = layout.right - timerWidth - 16;
    const int trackWidth = std::max(1, trackRight - layout.left);
    const int trackHeight = std::max(4, r.getScreenWidth() / 120);
    r.rectangle.fill(layout.left, progressY - trackHeight / 2, trackWidth, trackHeight,
                     static_cast<int>(GfxRenderer::FillTone::Gray), true);
    r.rectangle.fill(layout.left + 1, progressY - trackHeight / 2 + 1, std::max(1, trackWidth - 2),
                     trackHeight - 2, static_cast<int>(GfxRenderer::FillTone::Paper), true);
    const int progress = duration ? uint64_t(trackWidth) * position / duration : 0;
    if (progress > 0) r.rectangle.fill(layout.left, progressY - trackHeight / 2, progress, trackHeight, true, true);
    r.text.renderGrayUntranslated(detailFont, layout.right - timerWidth,
        progressY - r.text.getLineHeight(detailFont) / 2, total);
    r.setImageRendering(wasImage);
    miniPaused_ = player_->paused_.load();
    lastMiniRenderMs_ = millis();
    return;
  }
  const int left = layout.left, right = layout.right, centerY = layout.controlY;

  const int slot = (right - left) / 6;
  const int skipSize = std::min(coverSize * 3 / 4, slot * 4 / 5) * (compact ? 4 : 5) / 5;
  const int chapterSize = skipSize * 4 / 5;
  const int slots = compact ? 7 : 6;
  const auto center = [&](int index) { return left + (2 * index + 1) * (right - left) / (slots * 2); };
  r.bitmap.iconScaled(SkipBack10Icon, center(0) - skipSize / 2, centerY - skipSize / 2,
                      114, 114, skipSize, skipSize);
  r.bitmap.iconScaled(SkipForwardIcon, center(1) - chapterSize / 2, centerY - chapterSize / 2,
                      90, 94, chapterSize, chapterSize, BitmapRender::Orientation::Rotate180);
  const int playSize = std::min(coverSize / 2, slot * 3 / 5) * (compact ? 4 : 5) / 5, playX = center(2);
  if (player_->paused_.load()) {
    const int xx[] = {playX - playSize / 3, playX - playSize / 3, playX + playSize / 2};
    const int yy[] = {centerY - playSize / 2, centerY + playSize / 2, centerY};
    r.polygon.render(xx, yy, 3, true, true);
  } else {
    const int bar = std::max(2, playSize / 4);
      r.rectangle.fill(playX - bar - bar / 2, centerY - playSize / 2, bar, playSize,
                       static_cast<int>(GfxRenderer::FillTone::Paper));
      r.rectangle.fill(playX + bar / 2, centerY - playSize / 2, bar, playSize,
                       static_cast<int>(GfxRenderer::FillTone::Paper));
  }
  r.bitmap.iconScaled(SkipForwardIcon, center(3) - chapterSize / 2, centerY - chapterSize / 2,
                      90, 94, chapterSize, chapterSize);
  r.bitmap.iconScaled(SkipForward10Icon, center(4) - skipSize / 2, centerY - skipSize / 2,
                      114, 114, skipSize, skipSize);
  const int tocSize = std::min(coverSize / 2, slot / 2) * (compact ? 4 : 5) / 5, lineHeight = std::max(2, px(1.5f));
  for (int i = 0; i < 3; ++i)
    r.rectangle.fill(center(5) - tocSize / 2, centerY - tocSize / 2 + i * tocSize / 2,
                     tocSize, lineHeight, true);
  constexpr int closeSize = 40;
  r.bitmap.iconScaled(Close, layout.closeX - closeSize / 2, layout.closeY - closeSize / 2,
                      40, 40, closeSize, closeSize);
  r.setImageRendering(wasImage);
  miniPaused_ = player_->paused_.load();
  lastMiniRenderMs_ = millis();
}

void BackgroundAudio::refreshMini() {
  if (!active() || view_ != View::Background) return;
  auto& r = *renderer_;
  std::unique_ptr<uint8_t, decltype(&std::free)> saved(allocateFrame(r.getBufferSize()), &std::free);
  if (!saved) { if (redraw_) redraw_(); return; }
  std::memcpy(saved.get(), r.getFrameBuffer(), r.getBufferSize());
  r.syncWriteBufferFromActive();
  const bool compact = reading_ && !lightDrawerOpen(r);
  const auto layout = miniLayout(r, compact);
  const int top = compact ? layout.y : layout.coverY - UiLayout::PAGE_INSET - 1;
  r.displayWindow({compact ? layout.x : 0, top, compact ? layout.width : r.getScreenWidth(),
                   compact ? layout.height : r.getFullScreenHeight() - top},
                  player_->useHalfRefreshForProgress() ? HalDisplay::HALF_REFRESH : HalDisplay::FAST_REFRESH);
  std::memcpy(r.getFrameBuffer(), saved.get(), r.getBufferSize());
}

bool BackgroundAudio::openOverlay(const View view) {
  if (!active() || hasModal()) return false;
  if (suspend_) suspend_(true);
  renderer_->syncWriteBufferFromActive();
  pageBytes_ = renderer_->getBufferSize();
  void* memory = nullptr;
#if defined(ARDUINO_ARCH_ESP32) && !defined(SIMULATOR)
  memory = heap_caps_malloc(pageBytes_, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
#endif
  if (!memory) memory = std::malloc(pageBytes_);
  if (!memory) { if (suspend_) suspend_(false); return false; }
  page_.reset(static_cast<uint8_t*>(memory));
  std::memcpy(page_.get(), renderer_->getFrameBuffer(), pageBytes_);
  pageOrientation_ = renderer_->getOrientation();
  pageMode_ = renderer_->getRenderMode();
  pageDark_ = renderer_->isDarkMode();
  pageInvert_ = input_->invertDirectionalAxes180();
  view_ = view;
  if (view != View::VolumeOverlay) {
    renderer_->setReservedBottomInset(0);
    renderer_->setOrientation(GfxRenderer::Portrait);
    input_->setInvertDirectionalAxes180(false);
  }
  renderer_->setRenderMode(GfxRenderer::BW);
  input_->discardPendingTouchTap();
  input_->discardPendingSwipe();
  input_->discardPendingButtonEdges();
  input_->ignoreCurrentTouch();
  player_->inheritedLightDrawer_ = lightDrawerOpen(*renderer_);
  player_->metadataVisible_ = false;
  player_->suppressMetadataBackRelease_ = false;
  if (view != View::VolumeOverlay) {
    player_->volumePopupVisible_ = false;
    player_->volumePopupUntilMs_ = 0;
  }
  player_->speedTap_ = {};
  player_->onGoBack_ = [this] { closeOverlay(); };
  player_->background_ = view == View::LockOverlay || view == View::VolumeOverlay;
  if (view == View::VolumeOverlay) {
    player_->refreshVolumePopup();
  } else if (view == View::TocOverlay) {
    player_->dismissToc_ = [this] { closeOverlay(); };
    player_->tocDrawerVisible_ = true;
    player_->tocScroll_ = player_->embeddedToc_ ? std::max(0, player_->currentEmbeddedChapter()) : 0;
    player_->renderTocDrawer();
  } else if (view == View::PlayerOverlay) {
    player_->tocDrawerVisible_ = false;
    player_->dismissToc_ = {};
    player_->renderPlaybackScreen();
  } else {
    player_->softLock_.forceLock(input_->isPressed(MappedInputManager::Button::Power));
    player_->applySoftLock(true);
  }
  INX_SERIAL.printf("[AUDIO][MINI] overlay=%s\n", view == View::TocOverlay ? "toc" : view == View::PlayerOverlay ? "player" : view == View::VolumeOverlay ? "volume" : "lock");
  return true;
}

void BackgroundAudio::closeOverlay(const bool redraw, const bool discardInputs) {
  if (!hasModal()) return;
#if INX_HAS_FRONTLIGHT || FREEINK_DEVICE_X4PRO || FREEINK_DEVICE_MURPHY_M4 || FREEINK_DEVICE_PICCO || FREEINK_DEVICE_EEGO_A4
  if (!player_->inheritedLightDrawer_) navigation::globalLightDrawer(*renderer_).dismiss();
#endif
  player_->inheritedLightDrawer_ = false;
  player_->metadataVisible_ = false;
  player_->suppressMetadataBackRelease_ = false;
  player_->volumePopupVisible_ = false;
  player_->volumePopupUntilMs_ = 0;
  view_ = View::Background;
  player_->background_ = true;
  player_->tocDrawerVisible_ = false;
  player_->dismissToc_ = {};
  player_->onGoBack_ = {};
  renderer_->setOrientation(pageOrientation_);
  input_->setInvertDirectionalAxes180(pageInvert_);
  renderer_->setRenderMode(pageMode_);
  renderer_->setDarkMode(pageDark_);
  updateViewport();
  if (page_ && pageBytes_ == renderer_->getBufferSize())
    std::memcpy(renderer_->getFrameBuffer(), page_.get(), pageBytes_);
  page_.reset();
  if (discardInputs) {
    input_->discardPendingTouchTap();
    input_->discardPendingSwipe();
    input_->discardPendingButtonEdges();
    input_->ignoreCurrentTouch();
  }
  if (suspend_) suspend_(false);
  if (redraw) {
    if (lightDrawerOpen(*renderer_)) {
      renderer_->displayBuffer();
    } else {
      if (redraw_) redraw_();


      renderer_->displayBuffer();
    }
  }
  INX_SERIAL.printf("[AUDIO][MINI] overlay-closed position_ms=%lu\n",
                    static_cast<unsigned long>(player_->playbackPositionMs_.load()));
}

void BackgroundAudio::beforeNavigation() { if (hasModal()) closeOverlay(false); }
bool BackgroundAudio::interceptSleep() {
  if (!active() || view_ != View::Background) return false;
  return openOverlay(View::LockOverlay);
}

bool BackgroundAudio::handleInput() {
  if (!active() || !renderer_ || !input_ || view_ == View::Player) return false;
  if (view_ == View::VolumeOverlay) {
    const auto volume = player_->volumePercent_;
    if (player_->handleVolumeInput()) {
      if (volume != player_->volumePercent_) {
        if (page_ && pageBytes_ == renderer_->getBufferSize())
          std::memcpy(renderer_->getFrameBuffer(), page_.get(), pageBytes_);
        player_->refreshVolumePopup();
      }
      return true;
    }
    const bool otherInput = input_->wasAnyPressed() || input_->wasAnyReleased() || input_->wasTouchActivity() ||
        input_->wasTouchSwipeUpForRenderer(*renderer_) || input_->wasTouchSwipeDownForRenderer(*renderer_) ||
        input_->wasTouchSwipeLeftForRenderer(*renderer_) || input_->wasTouchSwipeRightForRenderer(*renderer_);
    if (millis() >= player_->volumePopupUntilMs_ || otherInput) closeOverlay(true, false);
    else return true;
  }
  if (hasModal()) {
    player_->loop();
    if (view_ == View::LockOverlay && !player_->softLock_.locked()) closeOverlay();
    return true;
  }
  if (view_ != View::Background) return false;
  if (!reading_ && player_->handleVolumeInput()) {
    if (player_->volumePopupVisible_) openOverlay(View::VolumeOverlay);
    return true;
  }

  auto& r = *renderer_;
  const bool drawer = lightDrawerOpen(r);
  if (!drawer) return false;
  if (input_->wasTouchSwipeUpForRenderer(r)) { miniTouch_ = false; return false; }
  const bool compact = false;
  float nx = 0, ny = 0;
  const auto layout = miniLayout(r, compact);
  const auto inside = [&](float x, float y) {
    const int xx = x * r.getScreenWidth(), yy = y * r.getScreenHeight();
    return xx >= layout.x && xx < layout.x + layout.width && yy >= layout.y && yy < layout.y + layout.height;
  };
  if (!compact && (input_->wasTouchSwipeLeftInScreen(r, nx, ny) || input_->wasTouchSwipeRightInScreen(r, nx, ny)) && inside(nx, ny)) {
    miniTouch_ = false;
    input_->discardPendingTouchTap();
    input_->discardPendingSwipe();
    closeMini();
    return true;
  }
  if (input_->wasTouchPressedInScreen(r, nx, ny) && inside(nx, ny)) miniTouch_ = true;
  const bool tap = input_->wasTouchTapInScreen(r, nx, ny);
  const bool inMini = tap && inside(nx, ny);
  if (!miniTouch_ && !inMini) {
    if (tap) input_->restoreTouchTapInScreen(r, nx, ny);
    return false;
  }
  if (input_->isTouchPressed()) return true;
  miniTouch_ = false;
  input_->discardPendingTouchTap();
  input_->discardPendingSwipe();
  if (inMini) {
    const int tapX = nx * r.getScreenWidth(), tapY = ny * r.getScreenHeight();
    if (compact && std::abs(tapX - layout.closeX) <= 22 && std::abs(tapY - layout.closeY) <= 24) {
      closeMini();
      return true;
    }
    if (compact && (tapY < layout.coverY || tapY >= layout.coverY + layout.coverSize ||
                    tapX < layout.coverX || tapX >= layout.right)) return true;
    if (!compact) {
      const int hit = std::max(24, layout.height * 17 / 100 + 6);
      if (std::abs(tapX - layout.closeX) <= hit && std::abs(tapY - layout.controlY) <= hit) {
        pendingActions_.push_back(0);
        tick();
      } else openOverlay(View::PlayerOverlay);
    } else if (tapX < layout.left) {
      openOverlay(View::PlayerOverlay);
    } else {
      const int count = compact ? 7 : 6;
      const int slot = std::min(count - 1, std::max(0, (tapX - layout.left) * count / (layout.right - layout.left)));
      if (slot == 6) closeMini();
      else if (slot == 5) openOverlay(View::TocOverlay);
      else {
        static constexpr int actions[] = {-10, -1, 0, 1, 10};
        pendingActions_.push_back(actions[slot]);
        tick();
      }
    }
    return true;
  }
  return true;
}

void BackgroundAudio::closeMini() {
  if (!active()) return;
  const auto orientation = renderer_->getOrientation();
  const bool invert = input_->invertDirectionalAxes180();
  if (suspend_) suspend_(true);
  // This path composes the restored drawer/page below. Do not present the
  // cleared teardown frame before that finished replacement is ready.
  stop(/*redraw=*/false);
  renderer_->setOrientation(orientation);
  input_->setInvertDirectionalAxes180(invert);
  if (reading_ && viewportChanged_) viewportChanged_();
  else if (lightDrawerOpen(*renderer_)) {
#if INX_HAS_FRONTLIGHT || FREEINK_DEVICE_X4PRO || FREEINK_DEVICE_MURPHY_M4 || FREEINK_DEVICE_PICCO || FREEINK_DEVICE_EEGO_A4
    auto& drawer = navigation::globalLightDrawer(*renderer_);
    drawer.restoreStoredFrameForRender();
    drawer.render();
    renderer_->displayBuffer();
#endif
  } else if (redraw_) redraw_();
  if (suspend_) suspend_(false);
}
