#include "LightDrawer.h"

#if INX_HAS_FRONTLIGHT || FREEINK_DEVICE_X4PRO || FREEINK_DEVICE_MURPHY_M4 || FREEINK_DEVICE_PICCO || \
    FREEINK_DEVICE_EEGO_A4 || FREEINK_DEVICE_METALIO_EINK4_PLUS

#include <Arduino.h>
#include <GfxRenderer.h>

#include <algorithm>
#include <string>

#include "Menu.h"
#include "images/LibraryFilterLeft.h"
#include "images/LibraryFilterRight.h"
#include "images/LightOff.h"
#include "images/LightOn.h"
#include "images/Moon.h"
#include "images/Sun.h"
#include "system/Fonts.h"
#include "system/Frontlight.h"
#include "system/FrontlightPreferences.h"
#include "system/BackgroundAudio.h"
#include "system/ScreenComponents.h"
#include "state/SystemSetting.h"

namespace navigation {
namespace {
constexpr int lightButtonSize = Menu::iconSize;
constexpr int lightButtonY = Menu::headerContentTop;
constexpr int lightButtonRightMargin = Menu::leftMargin;
constexpr int lightButtonGap = 10;
constexpr int lightCaretSize = 30;
constexpr int lightCaretGap = 8;
constexpr int lightCaretTouchWidth = 60;
constexpr int lightCaretTouchHeight = 72;
constexpr int lightKnobRadius = 15;
constexpr int lightKnobBorder = 2;
constexpr int kLightBrightnessLabelY = 110;
constexpr int kLightBrightnessY = 176;
constexpr int kLightTemperatureLabelY = 230;
constexpr int kLightTemperatureY = 296;
constexpr int lightIndicatorWidth = 96;
constexpr int lightIndicatorHeight = 6;
constexpr int lightIndicatorBottomMargin = 20;
constexpr int lightIconSourceSize = 40;



bool hasTemperatureSlider() { return frontlight.hasColorTemperature(); }
bool hasBalanceSlider() {
#if FREEINK_DEVICE_EEGO_A4
  return hasTemperatureSlider();
#else
  return false;
#endif
}
int lightDrawerHeight() {
#if FREEINK_DEVICE_EEGO_A4
  return hasBalanceSlider() ? 500 : 340;
#elif FREEINK_DEVICE_METALIO_EINK4_PLUS
  return hasTemperatureSlider() ? 570 : 430;
#else
  return hasTemperatureSlider() ? 380 : 240;
#endif
}

int lightTrackX(const int width) {
  (void)width;
  return UiLayout::PAGE_INSET + lightCaretSize + lightCaretGap;
}

int lightTrackWidth(const int width) {
  // Keep the complete control (left caret, track, right caret) inside the
  // device width. The page inset is the only device-specific input; this
  // automatically fits short-wide Eego panels and the larger Metalio panel.
  return std::max(1, width - 2 * (UiLayout::PAGE_INSET + lightCaretSize + lightCaretGap));
}

int lightBrightnessLabelY() {
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
  return 120;
#else
  return kLightBrightnessLabelY;
#endif
}

int lightBrightnessY() {
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
  return 210;
#else
  return kLightBrightnessY;
#endif
}

int lightTemperatureLabelY() {
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
  return 270;
#else
  return kLightTemperatureLabelY;
#endif
}

int lightTemperatureY() {
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
  return 360;
#else
  return kLightTemperatureY;
#endif
}

int lightSoundLabelY() {
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
  return 420;
#else
  return 0;
#endif
}

int lightSoundY() {
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
  return 510;
#else
  return 0;
#endif
}

int lightBalanceLabelY() {
#if FREEINK_DEVICE_EEGO_A4
  return 350;
#else
  return 0;
#endif
}

int lightBalanceY() {
#if FREEINK_DEVICE_EEGO_A4
  return 416;
#else
  return 0;
#endif
}

int lightSliderY(const uint8_t control) {
  if (control == 0) return lightBrightnessY();
  if (control == 1) return lightTemperatureY();
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
  if (control == 2) return lightSoundY();
#endif
  return lightBalanceY();
}

int lightSliderValue(const uint8_t control) {
  if (control == 0) return frontlight.brightness();
  if (control == 1) return frontlight.colorTemperature();
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
  if (control == 2) return BackgroundAudio::instance().volumePercent();
#endif
#if FREEINK_DEVICE_EEGO_A4
  return frontlight.eegoBalance();
#else
  return 50;
#endif
}

void setLightSliderValue(const uint8_t control, const int value) {
  if (control == 0) {
    frontlight.setBrightness(static_cast<uint8_t>(value));
  } else if (control == 1) {
    frontlight.setColorTemperature(static_cast<uint8_t>(value));
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
  } else if (control == 2) {
    BackgroundAudio::instance().setVolumePercent(static_cast<uint8_t>(value));
#elif FREEINK_DEVICE_EEGO_A4
  } else {
    frontlight.setEegoBalance(static_cast<uint8_t>(value));
#endif
  }
}

int lightValueFromTrack(const int tapX, const uint8_t control, const int width) {
  const int trackX = lightTrackX(width);
  const int trackWidth = lightTrackWidth(width);
  const int clamped = std::max(trackX, std::min(trackX + trackWidth, tapX));
  const float fraction = static_cast<float>(clamped - trackX) / static_cast<float>(trackWidth);
  return control == 0 ? frontlight_ui::percentFromFraction(fraction)
                    : static_cast<int>(fraction * 100.0f + 0.5f);
}

void drawLightCarets(const GfxRenderer& renderer, const int y, const int width) {
  const int trackX = lightTrackX(width);
  const int trackWidth = lightTrackWidth(width);
  const int caretY = y - lightCaretSize / 2;
  renderer.bitmap.icon(LibraryFilterLeft, trackX - lightCaretGap - lightCaretSize, caretY, lightCaretSize,
                       lightCaretSize);
  renderer.bitmap.icon(LibraryFilterRight, trackX + trackWidth + lightCaretGap, caretY, lightCaretSize,
                       lightCaretSize);
}

void drawLightTrackBody(const GfxRenderer& renderer, const int y, const int value, const int width,
                        const bool brightness) {
  const int trackX = lightTrackX(width);
  const int trackWidth = lightTrackWidth(width);
  const float fraction = brightness ? frontlight_ui::fractionFromPercent(value)
                                   : static_cast<float>(value) / 100.0f;
  const int markerX = trackX + static_cast<int>(trackWidth * fraction);
  constexpr int activeTrackHeight = 8;
  constexpr int inactiveTrackHeight = 4;
  if (markerX > trackX) {
    renderer.rectangle.fill(trackX, y - activeTrackHeight / 2, markerX - trackX, activeTrackHeight,
                            static_cast<int>(GfxRenderer::FillTone::Ink), true);
  }
  if (markerX < trackX + trackWidth) {
    renderer.rectangle.fill(markerX, y - inactiveTrackHeight / 2,
                            trackX + trackWidth - markerX, inactiveTrackHeight,
                            static_cast<int>(GfxRenderer::FillTone::Gray), true);
  }
  renderer.circle.render(markerX, y, lightKnobRadius, true);
  renderer.circle.render(markerX, y, lightKnobRadius - lightKnobBorder, false);
}

void drawLightTrack(const GfxRenderer& renderer, const int y, const int value, const int width,
                    const bool brightness) {
  drawLightCarets(renderer, y, width);
  drawLightTrackBody(renderer, y, value, width, brightness);
}

void drawLightDrawerIndicator(const GfxRenderer& renderer, const int width) {
  const int x = (width - lightIndicatorWidth) / 2;
  const int y = lightDrawerHeight() - lightIndicatorBottomMargin - lightIndicatorHeight;
  const int radius = lightIndicatorHeight / 2;
  const int middleWidth = lightIndicatorWidth - 2 * radius;
  renderer.rectangle.fill(x + radius, y, middleWidth, lightIndicatorHeight,
                          static_cast<int>(GfxRenderer::FillTone::Ink), true);
  renderer.circle.render(x + radius, y + radius, radius, true);
  renderer.circle.render(x + lightIndicatorWidth - radius - 1, y + radius, radius, true);
}

/**
 * Band holding both carets, the whole track, and the knob at any position along it. It is
 * blanked before the drag's frame is stored, so the stored frame carries every pixel of
 * the screen except the throbber.
 */
constexpr int lightSliderStripHalfHeight = lightKnobRadius + 2;
constexpr int lightSliderStripHeight = lightSliderStripHalfHeight * 2;

void clearLightSliderRow(const GfxRenderer& renderer, const int trackY, const int width) {
  const int stripX = lightTrackX(width) - lightCaretGap - lightCaretSize;
  const int stripWidth = lightTrackWidth(width) + 2 * (lightCaretGap + lightCaretSize);
  renderer.rectangle.fill(stripX, trackY - lightSliderStripHalfHeight, stripWidth,
                          lightSliderStripHeight, static_cast<int>(GfxRenderer::FillTone::Paper));
  drawLightCarets(renderer, trackY, width);
}

bool isInCaret(const int tapX, const int tapY, const int trackY, const bool right, const int width) {
  const int trackX = lightTrackX(width);
  const int trackWidth = lightTrackWidth(width);
  const int caretX = right ? trackX + trackWidth + lightCaretGap : trackX - lightCaretGap - lightCaretSize;
  const int touchX = caretX - (lightCaretTouchWidth - lightCaretSize) / 2;
  return tapX >= touchX && tapX < touchX + lightCaretTouchWidth &&
         tapY >= trackY - lightCaretTouchHeight / 2 && tapY < trackY + lightCaretTouchHeight / 2;
}

void saveLightPreferences() {
  frontlight_preferences::Settings settings;
  frontlight_preferences::load(settings);
  if (frontlight.brightness() > 0) {
    settings.brightness = frontlight.brightness();
  }
  settings.enabled = frontlight.brightness() > 0 ? 1 : 0;
  settings.warmPercent = frontlight.colorTemperature();
#if FREEINK_DEVICE_EEGO_A4
  settings.eegoBalance = frontlight.eegoBalance();
#endif
  frontlight_preferences::save(settings);
}
}

LightDrawer& globalLightDrawer(GfxRenderer& renderer) {
  static LightDrawer drawer(renderer);
  return drawer;
}

LightDrawer::LightDrawer(GfxRenderer& renderer) : drawerRenderer(renderer) {}

void LightDrawer::refreshAfterSliderChange() const {
  drawerRenderer.syncWriteBufferFromActive();
  render();
  drawerRenderer.displayBufferAsync(HalDisplay::FAST_REFRESH);
  drawerRenderer.syncWriteBufferFromActive();
}

/**
 * Stores the page frame for the duration of the drawer.
 */
void LightDrawer::storeDrawerFrame() const {


  drawerRenderer.syncWriteBufferFromActive();
  drawerRenderer.freeBwBufferChunks();
  drawerFrameStored = drawerRenderer.storeBwBuffer();
  frameRestorePending = false;
}

void LightDrawer::releaseDrawerFrame() const {
  if (!drawerFrameStored) return;
  drawerRenderer.freeBwBufferChunks();
  drawerFrameStored = false;
}

void LightDrawer::dismiss() const {
  open = false;
  sliderDragging = false;
  sliderDragChanged = false;
  frameRestorePending = false;
  sliderRepaintPending = false;
  releaseDrawerFrame();
}

bool LightDrawer::restoreStoredFrameForRender() const {
  if (!drawerFrameStored || (!open && !frameRestorePending)) return false;
  if (!drawerRenderer.copyStoredBwToFramebuffer()) {
    releaseDrawerFrame();
    frameRestorePending = false;
    return false;
  }
  if (!open) {
    frameRestorePending = false;
    releaseDrawerFrame();
  }
  return true;
}

/**
 * Restores the stored frame over the old throbber, draws the knob at the new value, and
 * pushes it. displayBufferAsync() drains any still-running refresh before starting the
 * next one, so this self-throttles to the panel's refresh rate and always shows the newest
 * knob position rather than queueing intermediate ones.
 */
void LightDrawer::renderSliderRowLive() const {
  if (!open || !frontlight.present()) return;







  if (drawerRenderer.isRefreshBusy()) {
    sliderRepaintPending = true;
    return;
  }
  sliderRepaintPending = false;

  const int width = drawerRenderer.getScreenWidth();
  const bool brightness = sliderControl == 0;
  const int trackY = lightSliderY(sliderControl);
  const int value = lightSliderValue(sliderControl);



  drawerRenderer.syncWriteBufferFromActive();




  clearLightSliderRow(drawerRenderer, trackY, width);
  drawLightTrackBody(drawerRenderer, trackY, value, width, brightness);

  drawerRenderer.displayBufferAsync(HalDisplay::FAST_REFRESH);
}

void LightDrawer::render() const {
  if (!open || !frontlight.present()) return;

  const int width = drawerRenderer.getScreenWidth();
  ScreenComponents::drawWhiteOverlay(drawerRenderer, lightDrawerHeight());
  drawerRenderer.rectangle.fill(0, 0, width, lightDrawerHeight(),
                                static_cast<int>(GfxRenderer::FillTone::Paper));
  drawerRenderer.rectangle.render(0, 0, width, lightDrawerHeight(), true);
  const int titleFont = systemFontIdForPointSize(16);
  const int titleY = Menu::headerContentTop + (Menu::iconSize - drawerRenderer.text.getLineHeight(titleFont)) / 2;
  drawerRenderer.text.render(titleFont, Menu::leftMargin, titleY, "Light", true, EpdFontFamily::BOLD);

  const bool on = frontlight.brightness() > 0;
  const int lightButtonX = width - lightButtonRightMargin - lightButtonSize;
  const int darkModeButtonX = lightButtonX - lightButtonGap - lightButtonSize;
  const uint8_t* modeIcon = drawerRenderer.isDarkMode() ? Sun : Moon;
  drawerRenderer.bitmap.iconScaled(modeIcon, darkModeButtonX, lightButtonY, lightIconSourceSize, lightIconSourceSize,
                                    lightButtonSize, lightButtonSize);
  drawerRenderer.bitmap.iconScaled(on ? LightOn : LightOff, lightButtonX, lightButtonY, lightIconSourceSize,
                                   lightIconSourceSize, lightButtonSize, lightButtonSize);

  const int labelFont = systemFontId();
  drawerRenderer.text.render(labelFont, UiLayout::PAGE_INSET, lightBrightnessLabelY(), "Brightness", true);
  const std::string brightnessValue = std::to_string(frontlight.brightness()) + "%";
  const int brightnessValueWidth = drawerRenderer.text.getWidth(labelFont, brightnessValue.c_str());
  drawerRenderer.text.render(labelFont, width - UiLayout::PAGE_INSET - brightnessValueWidth, lightBrightnessLabelY(),
                             brightnessValue.c_str(), true);
  drawLightTrack(drawerRenderer, lightBrightnessY(), frontlight.brightness(), width, true);
  if (hasTemperatureSlider()) {
    drawerRenderer.text.render(labelFont, UiLayout::PAGE_INSET, lightTemperatureLabelY(), "Cool", true);
    const int warmWidth = drawerRenderer.text.getWidth(labelFont, "Warm");
    drawerRenderer.text.render(labelFont, width - UiLayout::PAGE_INSET - warmWidth, lightTemperatureLabelY(), "Warm", true);
    drawLightTrack(drawerRenderer, lightTemperatureY(), frontlight.colorTemperature(), width, false);
  }
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
  drawerRenderer.text.render(labelFont, UiLayout::PAGE_INSET, lightSoundLabelY(), "Sound", true);
  const std::string soundValue = std::to_string(BackgroundAudio::instance().volumePercent()) + "%";
  const int soundWidth = drawerRenderer.text.getWidth(labelFont, soundValue.c_str());
  drawerRenderer.text.render(labelFont, width - UiLayout::PAGE_INSET - soundWidth, lightSoundLabelY(), soundValue.c_str(), true);
  drawLightTrack(drawerRenderer, lightSoundY(), BackgroundAudio::instance().volumePercent(), width, false);
#endif
#if FREEINK_DEVICE_EEGO_A4
  if (hasBalanceSlider()) {
    drawerRenderer.text.render(labelFont, UiLayout::PAGE_INSET, lightBalanceLabelY(), "Balance", true);
    const std::string balanceValue = std::to_string(frontlight.eegoBalance()) + "%";
    const int balanceWidth = drawerRenderer.text.getWidth(labelFont, balanceValue.c_str());
    drawerRenderer.text.render(labelFont, width - UiLayout::PAGE_INSET - balanceWidth, lightBalanceLabelY(),
                               balanceValue.c_str(), true);
    drawLightTrack(drawerRenderer, lightBalanceY(), frontlight.eegoBalance(), width, false);
  }
#endif
  drawLightDrawerIndicator(drawerRenderer, width);
}

constexpr float kOpenFromTopMaxNy = 0.15f;

LightDrawer::Action LightDrawer::handleInput(MappedInputManager& input, const bool allowOpen) const {
  if (open && input.wasReleased(MappedInputManager::Button::Back)) {
    if (sliderDragChanged) saveLightPreferences();
    sliderDragging = false;
    sliderDragChanged = false;
    sliderRepaintPending = false;
    open = false;
    frameRestorePending = true;
    return Action::Closed;
  }
  if (open && sliderDragging) {
    if (input.isTouchPressed()) {
      float nx = 0.0f;
      float ny = 0.0f;
      if (input.isTouchHeldInScreen(drawerRenderer, nx, ny)) {
        const int value = lightValueFromTrack(static_cast<int>(nx * drawerRenderer.getScreenWidth()),
                                              sliderControl, drawerRenderer.getScreenWidth());
        const int current = lightSliderValue(sliderControl);
        if (value != current) {
          setLightSliderValue(sliderControl, value);
          sliderDragChanged = true;
          sliderRepaintPending = true;
        }
      }




#if !FREEINK_DEVICE_PICCO
      if (sliderRepaintPending) renderSliderRowLive();
#endif
      return Action::Adjusted;
    }

    sliderDragging = false;
    sliderRepaintPending = false;
    if (sliderDragChanged) {
      saveLightPreferences();
      refreshAfterSliderChange();
    }
    sliderDragChanged = false;
    return Action::Adjusted;
  }

  if (open) {
    float nx = 0.0f;
    float ny = 0.0f;
    if (input.wasTouchPressedInScreen(drawerRenderer, nx, ny)) {
      const int x = static_cast<int>(nx * drawerRenderer.getScreenWidth());
      const int y = static_cast<int>(ny * drawerRenderer.getScreenHeight());
      const int width = drawerRenderer.getScreenWidth();
      const int brightnessY = lightBrightnessY();
      const int temperatureY = lightTemperatureY();
      const int balanceY = lightBalanceY();
      const int soundY = lightSoundY();
      const int trackX = lightTrackX(width);
      const int trackWidth = lightTrackWidth(width);



      const bool onCaret = isInCaret(x, y, brightnessY, false, width) ||
                           isInCaret(x, y, brightnessY, true, width) ||
                           isInCaret(x, y, temperatureY, false, width) ||
                           isInCaret(x, y, temperatureY, true, width) ||
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
                           isInCaret(x, y, soundY, false, width) ||
                           isInCaret(x, y, soundY, true, width) ||
#endif
                           (hasBalanceSlider() && (isInCaret(x, y, balanceY, false, width) ||
                                                   isInCaret(x, y, balanceY, true, width)));
      const bool inBrightnessTrack = !onCaret && y >= brightnessY - 24 && y <= brightnessY + 24 &&
                                     x >= trackX - lightKnobRadius && x <= trackX + trackWidth + lightKnobRadius;
      const bool inTemperatureTrack = !onCaret && hasTemperatureSlider() && y >= temperatureY - 24 &&
                                      y <= temperatureY + 24 && x >= trackX - lightKnobRadius &&
                                      x <= trackX + trackWidth + lightKnobRadius;
      const bool inBalanceTrack = !onCaret && hasBalanceSlider() && y >= balanceY - 24 && y <= balanceY + 24 &&
                                  x >= trackX - lightKnobRadius && x <= trackX + trackWidth + lightKnobRadius;
      const bool inSoundTrack =
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
          !onCaret && y >= soundY - 24 && y <= soundY + 24 && x >= trackX - lightKnobRadius &&
          x <= trackX + trackWidth + lightKnobRadius;
#else
          false;
#endif
      if (inBrightnessTrack || inTemperatureTrack || inBalanceTrack || inSoundTrack) {
        sliderControl = inBrightnessTrack ? 0 : (inTemperatureTrack ? 1 : 2);
        sliderDragging = true;
        sliderDragChanged = false;


        const int value = lightValueFromTrack(x, sliderControl, width);
        const int current = lightSliderValue(sliderControl);
        if (value != current) {
          setLightSliderValue(sliderControl, value);
          sliderDragChanged = true;
        }


#if !FREEINK_DEVICE_PICCO
        renderSliderRowLive();
#endif
        return Action::Adjusted;
      }
    }
  }

  if (open && frontlight_ui::handleEdgeSwipe(input, drawerRenderer)) {
    return Action::Adjusted;
  }
  if (open && input.wasTouchSwipeUpForRenderer(drawerRenderer)) {
    open = false;
    frameRestorePending = true;
    return Action::Closed;
  }
  if (!open && allowOpen) {
    float startNx = 0.0f;
    float startNy = 0.0f;
    if (input.wasTouchSwipeDownInScreen(drawerRenderer, startNx, startNy)) {
      const bool fromTop = startNy <= kOpenFromTopMaxNy;
      INX_SERIAL.printf("[LIGHTDRAWER] swipe-down start nx=%.3f ny=%.3f fromTop=%d\n", startNx, startNy, fromTop);
      if (fromTop) {
        storeDrawerFrame();
        open = true;
        return Action::Opened;
      }
    } else if (input.wasTouchSwipeDownForRenderer(drawerRenderer)) {
      INX_SERIAL.printf("[LIGHTDRAWER] swipe-down with NO start position available\n");
      storeDrawerFrame();
      open = true;
      return Action::Opened;
    }
  }
  return Action::None;
}

LightDrawer::Action LightDrawer::handleTap(const int tapX, const int tapY) const {
  const int width = drawerRenderer.getScreenWidth();
  const int lightButtonX = drawerRenderer.getScreenWidth() - lightButtonRightMargin - lightButtonSize;
  const int darkModeButtonX = lightButtonX - lightButtonGap - lightButtonSize;
  if (tapX < 0 || tapX >= drawerRenderer.getScreenWidth() || tapY < 0 || tapY >= lightDrawerHeight()) {
    open = false;
    frameRestorePending = true;
    return Action::Closed;
  }

  if (tapX >= darkModeButtonX && tapX < darkModeButtonX + lightButtonSize && tapY >= lightButtonY &&
      tapY < lightButtonY + lightButtonSize) {



    drawerRenderer.setDarkMode(!drawerRenderer.isDarkMode());
    if (drawerFrameStored) {
      if (drawerRenderer.copyStoredBwToFramebuffer()) {
        drawerRenderer.invertScreen();
        drawerRenderer.freeBwBufferChunks();
        drawerFrameStored = drawerRenderer.storeBwBuffer();
      } else {
        releaseDrawerFrame();
        frameRestorePending = false;
      }
    }
    SETTINGS.darkMode = drawerRenderer.isDarkMode() ? 1 : 0;
    SETTINGS.saveToFile();
    return Action::DarkModeChanged;
  }

  if (tapX >= lightButtonX && tapX < lightButtonX + lightButtonSize && tapY >= lightButtonY &&
      tapY < lightButtonY + lightButtonSize) {
    frontlight_ui::toggle();
    saveLightPreferences();
    return Action::LightChanged;
  }

  if (isInCaret(tapX, tapY, lightBrightnessY(), false, width) ||
      isInCaret(tapX, tapY, lightBrightnessY(), true, width)) {
    const bool increase = isInCaret(tapX, tapY, lightBrightnessY(), true, width);
    const int next = std::max(0, std::min(100, frontlight.brightness() + (increase ? 5 : -5)));
    frontlight.setBrightness(static_cast<uint8_t>(next));
    drawerRenderer.syncWriteBufferFromActive();
    saveLightPreferences();
    return Action::Opened;
  }

  if (hasTemperatureSlider() && (isInCaret(tapX, tapY, lightTemperatureY(), false, width) ||
      isInCaret(tapX, tapY, lightTemperatureY(), true, width))) {
    const bool increase = isInCaret(tapX, tapY, lightTemperatureY(), true, width);
    const int next = frontlight_ui::stepPercent(frontlight.colorTemperature(), increase);
    frontlight.setColorTemperature(static_cast<uint8_t>(next));
    drawerRenderer.syncWriteBufferFromActive();
    saveLightPreferences();
    return Action::Opened;
  }

#if FREEINK_DEVICE_EEGO_A4
  if (hasBalanceSlider() && (isInCaret(tapX, tapY, lightBalanceY(), false, width) ||
                             isInCaret(tapX, tapY, lightBalanceY(), true, width))) {
    const bool increase = isInCaret(tapX, tapY, lightBalanceY(), true, width);
    const int next = std::max(0, std::min(100, frontlight.eegoBalance() + (increase ? 5 : -5)));
    frontlight.setEegoBalance(static_cast<uint8_t>(next));
    drawerRenderer.syncWriteBufferFromActive();
    saveLightPreferences();
    return Action::Opened;
  }
#endif

#if FREEINK_DEVICE_METALIO_EINK4_PLUS
  if (isInCaret(tapX, tapY, lightSoundY(), false, width) ||
      isInCaret(tapX, tapY, lightSoundY(), true, width)) {
    const bool increase = isInCaret(tapX, tapY, lightSoundY(), true, width);
    const int next = std::max(0, std::min(100, int(BackgroundAudio::instance().volumePercent()) +
                                                       (increase ? 5 : -5)));
    BackgroundAudio::instance().setVolumePercent(static_cast<uint8_t>(next));
    drawerRenderer.syncWriteBufferFromActive();
    return Action::Opened;
  }
#endif

  if (tapY >= lightBrightnessY() - 24 && tapY <= lightBrightnessY() + 24) {
    frontlight.setBrightness(static_cast<uint8_t>(lightValueFromTrack(tapX, 0, width)));
    drawerRenderer.syncWriteBufferFromActive();
    saveLightPreferences();
    return Action::Opened;
  }

  if (hasTemperatureSlider() && tapY >= lightTemperatureY() - 24 && tapY <= lightTemperatureY() + 24) {
    frontlight.setColorTemperature(static_cast<uint8_t>(lightValueFromTrack(tapX, 1, width)));
    drawerRenderer.syncWriteBufferFromActive();
    saveLightPreferences();
    return Action::Opened;
  }

#if FREEINK_DEVICE_EEGO_A4
  if (hasBalanceSlider() && tapY >= lightBalanceY() - 24 && tapY <= lightBalanceY() + 24) {
    frontlight.setEegoBalance(static_cast<uint8_t>(lightValueFromTrack(tapX, 2, width)));
    drawerRenderer.syncWriteBufferFromActive();
    saveLightPreferences();
    return Action::Opened;
  }
#endif

#if FREEINK_DEVICE_METALIO_EINK4_PLUS
  if (tapY >= lightSoundY() - 24 && tapY <= lightSoundY() + 24) {
    BackgroundAudio::instance().setVolumePercent(
        static_cast<uint8_t>(lightValueFromTrack(tapX, 2, width)));
    drawerRenderer.syncWriteBufferFromActive();
    return Action::Opened;
  }
#endif

  return Action::Opened;
}

}

#endif
