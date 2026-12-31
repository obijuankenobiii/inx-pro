#pragma once
#include <cstdint>
#include <cstdlib>
#include <functional>
#include <memory>
#include <string>
#include <vector>
#include <GfxRenderer.h>

class Mp3ReaderActivity;
class MappedInputManager;

/** One playback owner survives navigation; screen activities only attach views. */
class BackgroundAudio {
 public:
  static BackgroundAudio& instance();
  ~BackgroundAudio();
  void bind(GfxRenderer& renderer, MappedInputManager& input);
  void setUiCallbacks(std::function<bool()> redraw, std::function<void(bool)> suspend,
                      std::function<bool(const std::function<void()>&)> stable, std::function<void()> viewportChanged = {});
  void setReadingContext(bool reading);
  /** Allow the mini player only after the reader has presented its first page. */
  void notifyReadingPageRendered();
  void open(const std::string& path, std::function<void()> back,
            std::function<void(const std::string&)> openAudio = {});
  void leavePlayer();
  void loopPlayer();
  bool handleInput();
  void tick();
  bool interceptSleep();
  void beforeNavigation();
  void stop(bool redraw = true);
  bool active() const;
  bool isSoftLocked() const;
  bool keepsAwake() const;
  bool hasModal() const;
  uint8_t volumePercent() const;
  void setVolumePercent(uint8_t percent);
  void showVolumeOverlay();
  bool hasAudioToc() const;
  int audioTocCount() const;
  std::string audioTocTitle(int index) const;
  uint32_t audioTocStartMs(int index) const;
  int audioCurrentChapter() const;
  bool audioPaused() const;
  void audioSelectChapter(int index);
  void audioSeekSeconds(int seconds);
  void audioTogglePlayback();

 private:
  BackgroundAudio();
  void loadVolumePreference();
  void saveVolumePreference() const;
  enum class View { None, Player, Background, PlayerOverlay, TocOverlay, LockOverlay, VolumeOverlay };
  View view_ = View::None;
  GfxRenderer* renderer_ = nullptr;
  MappedInputManager* input_ = nullptr;
  std::unique_ptr<Mp3ReaderActivity> player_;
  std::function<bool()> redraw_;
  std::function<void(bool)> suspend_;
  std::function<bool(const std::function<void()>&)> stable_;
  std::unique_ptr<uint8_t, decltype(&std::free)> page_{nullptr, &std::free};
  size_t pageBytes_ = 0;
  GfxRenderer::Orientation pageOrientation_ = GfxRenderer::Portrait;
  GfxRenderer::RenderMode pageMode_ = GfxRenderer::BW;
  bool pageDark_ = false;
  bool pageInvert_ = false;
  std::function<void()> viewportChanged_;
  std::vector<int> pendingActions_;
  bool reading_ = false;
  bool readingPageReady_ = false;
  bool miniTouch_ = false;
  bool miniPaused_ = false;
  bool volumeUp_ = false, volumeDown_ = false;
  uint8_t volumePercent_ = 80;
  uint32_t lastMiniRenderMs_ = 0;
  int miniHeight() const;
  void updateViewport();
  void renderMini();
  void closeMini();
  void refreshMini();
  bool openOverlay(View view);
  void closeOverlay(bool redraw = true, bool discardInputs = true);
  void pumpPlayback();
};
