// Metalio E-Ink4 Plus touch orientation.
// BoardConfig maps the portrait-mounted FT6336U into the panel-native 1216x684
// frame.  The renderer's default logical orientation is portrait, so the
// native landscape frame still needs the same quarter-turn as X4 Pro.

#include "TouchOrientation.h"

namespace inx::touch {

HalGPIO::TouchSwipe toDefaultOrientation(const HalGPIO::TouchSwipe swipe) {
  switch (swipe) {
    case HalGPIO::TouchSwipe::Up: return HalGPIO::TouchSwipe::Right;
    case HalGPIO::TouchSwipe::Down: return HalGPIO::TouchSwipe::Left;
    case HalGPIO::TouchSwipe::Left: return HalGPIO::TouchSwipe::Up;
    case HalGPIO::TouchSwipe::Right: return HalGPIO::TouchSwipe::Down;
    case HalGPIO::TouchSwipe::None: return HalGPIO::TouchSwipe::None;
  }
  return HalGPIO::TouchSwipe::None;
}

HalGPIO::TouchSwipe forOrientation(const GfxRenderer::Orientation orientation, const HalGPIO::TouchSwipe swipe) {
  if (swipe == HalGPIO::TouchSwipe::None) return swipe;
  switch (orientation) {
    case GfxRenderer::Orientation::Portrait:
      return toDefaultOrientation(swipe);
    case GfxRenderer::Orientation::LandscapeClockwise:
      switch (swipe) {
        case HalGPIO::TouchSwipe::Up: return HalGPIO::TouchSwipe::Down;
        case HalGPIO::TouchSwipe::Down: return HalGPIO::TouchSwipe::Up;
        case HalGPIO::TouchSwipe::Left: return HalGPIO::TouchSwipe::Right;
        case HalGPIO::TouchSwipe::Right: return HalGPIO::TouchSwipe::Left;
        case HalGPIO::TouchSwipe::None: return HalGPIO::TouchSwipe::None;
      }
      break;
    case GfxRenderer::Orientation::PortraitInverted:
      switch (swipe) {
        case HalGPIO::TouchSwipe::Up: return HalGPIO::TouchSwipe::Left;
        case HalGPIO::TouchSwipe::Down: return HalGPIO::TouchSwipe::Right;
        case HalGPIO::TouchSwipe::Left: return HalGPIO::TouchSwipe::Down;
        case HalGPIO::TouchSwipe::Right: return HalGPIO::TouchSwipe::Up;
        case HalGPIO::TouchSwipe::None: return HalGPIO::TouchSwipe::None;
      }
      break;
    case GfxRenderer::Orientation::LandscapeCounterClockwise:
      return swipe;
  }
  return HalGPIO::TouchSwipe::None;
}

void nativeToScreen(const GfxRenderer::Orientation orientation, const float nativeNx, const float nativeNy,
                    float& nx, float& ny) {
  switch (orientation) {
    case GfxRenderer::Orientation::Portrait: nx = 1.0f - nativeNy; ny = nativeNx; break;
    case GfxRenderer::Orientation::LandscapeClockwise: nx = 1.0f - nativeNx; ny = 1.0f - nativeNy; break;
    case GfxRenderer::Orientation::PortraitInverted: nx = nativeNy; ny = 1.0f - nativeNx; break;
    case GfxRenderer::Orientation::LandscapeCounterClockwise: nx = nativeNx; ny = nativeNy; break;
  }
}

void screenToNative(const GfxRenderer::Orientation orientation, const float screenNx, const float screenNy,
                    float& nx, float& ny) {
  switch (orientation) {
    case GfxRenderer::Orientation::Portrait: nx = screenNy; ny = 1.0f - screenNx; break;
    case GfxRenderer::Orientation::LandscapeClockwise: nx = 1.0f - screenNx; ny = 1.0f - screenNy; break;
    case GfxRenderer::Orientation::PortraitInverted: nx = 1.0f - screenNy; ny = screenNx; break;
    case GfxRenderer::Orientation::LandscapeCounterClockwise: nx = screenNx; ny = screenNy; break;
  }
}

}  // namespace inx::touch
