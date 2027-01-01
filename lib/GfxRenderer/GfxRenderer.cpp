/**
 * @file GfxRenderer.cpp
 * @brief Definitions for GfxRenderer.
 */

#include "GfxRenderer.h"

#include <Utf8.h>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <memory>
#include <vector>

#if defined(ARDUINO_ARCH_ESP32)
#include <esp_heap_caps.h>
#endif

#include "../../src/system/ScreenComponents.h"

namespace {

uint8_t* allocateBwSnapshotChunk(const size_t bytes) {
#if defined(ARDUINO_ARCH_ESP32)
  if (void* memory = heap_caps_malloc(bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT)) {
    return static_cast<uint8_t*>(memory);
  }
  return static_cast<uint8_t*>(heap_caps_malloc(bytes, MALLOC_CAP_8BIT));
#else
  return static_cast<uint8_t*>(std::malloc(bytes));
#endif
}

void freeBwSnapshotChunk(void* memory) {
  if (!memory) return;
#if defined(ARDUINO_ARCH_ESP32)
  heap_caps_free(memory);
#else
  std::free(memory);
#endif
}

}

GfxRenderer::GfxRenderer(HalDisplay& halDisplay)
    : display(halDisplay),
      renderMode(BW),
      orientation(Portrait),
      rectangle(*this),
      line(*this),
      circle(*this),
      icon(*this),
      polygon(*this),
      bitmap(*this),
      text(*this),
      ui(*this) {}

GfxRenderer::~GfxRenderer() {
  freeBwBufferChunks();
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
  if (gray16Buffer_) {
    freeBwSnapshotChunk(gray16Buffer_);
    gray16Buffer_ = nullptr;
  }
  freeBwSnapshotChunk(gray16TextMask_);
  gray16TextMask_ = nullptr;
#endif
}

void GfxRenderer::begin() {
  panelWidth = display.getDisplayWidth();
  panelHeight = display.getDisplayHeight();
  panelWidthBytes = display.getDisplayWidthBytes();
  frameBufferSize = display.getBufferSize();
  bwBufferChunks.assign((frameBufferSize + BW_BUFFER_CHUNK_SIZE - 1) / BW_BUFFER_CHUNK_SIZE, nullptr);
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
  const size_t requiredGray16Bytes = (static_cast<size_t>(panelWidth) * panelHeight + 1u) / 2u;
  if (requiredGray16Bytes != gray16BufferSize_) {
    if (gray16Buffer_) freeBwSnapshotChunk(gray16Buffer_);
    gray16Buffer_ = nullptr;
    freeBwSnapshotChunk(gray16TextMask_);
    gray16TextMask_ = nullptr;
    gray16BufferSize_ = requiredGray16Bytes;
  }
#endif
}

void GfxRenderer::insertFont(const int fontId, EpdFontFamily font) {
  auto it =
      std::find_if(fontSlots.begin(), fontSlots.end(), [fontId](const FontSlot& slot) { return slot.id == fontId; });
  if (it != fontSlots.end()) {
    it->family = std::move(font);
    return;
  }
  fontSlots.emplace_back(fontId, std::move(font));
}

const EpdFontFamily* GfxRenderer::findFontFamily(const int fontId) const {
  const auto it =
      std::find_if(fontSlots.begin(), fontSlots.end(), [fontId](const FontSlot& slot) { return slot.id == fontId; });
  return it == fontSlots.end() ? nullptr : &it->family;
}

ExternalFont* GfxRenderer::findStreamingFont(const EpdFontData* data) const {
  if (!data) {
    return nullptr;
  }
  const auto it = std::find_if(streamingFontSlots.begin(), streamingFontSlots.end(),
                               [data](const StreamingFontSlot& slot) { return slot.data == data; });
  return it == streamingFontSlots.end() ? nullptr : it->stream.get();
}

__attribute__((optimize("O2"))) void GfxRenderer::rotateCoordinates(const int x, const int y, int* rotatedX,
                                                                    int* rotatedY) const {
  switch (orientation) {
    case Portrait: {
      *rotatedX = y;
      *rotatedY = panelHeight - 1 - x;
      break;
    }
    case LandscapeClockwise: {
      *rotatedX = panelWidth - 1 - x;
      *rotatedY = panelHeight - 1 - y;
      break;
    }
    case PortraitInverted: {
      *rotatedX = panelWidth - 1 - y;
      *rotatedY = x;
      break;
    }
    case LandscapeCounterClockwise: {
      *rotatedX = x;
      *rotatedY = y;
      break;
    }
  }
}

bool GfxRenderer::mapDisplayRegion(const DisplayRegion& region, uint16_t* x, uint16_t* y, uint16_t* width,
                                   uint16_t* height) const {
  if (!x || !y || !width || !height || region.width <= 0 || region.height <= 0) return false;

  const int left = std::max(0, region.x);
  const int top = std::max(0, region.y);
  const int right = std::min(getScreenWidth(), region.x + region.width);
  const int bottom = std::min(getFullScreenHeight(), region.y + region.height);
  if (left >= right || top >= bottom) return false;

  const int logicalX[4] = {left, right - 1, left, right - 1};
  const int logicalY[4] = {top, top, bottom - 1, bottom - 1};
  int minX = panelWidth;
  int minY = panelHeight;
  int maxX = -1;
  int maxY = -1;
  for (size_t i = 0; i < 4; ++i) {
    int physicalX = 0;
    int physicalY = 0;
    rotateCoordinates(logicalX[i], logicalY[i], &physicalX, &physicalY);
    minX = std::min(minX, physicalX);
    minY = std::min(minY, physicalY);
    maxX = std::max(maxX, physicalX);
    maxY = std::max(maxY, physicalY);
  }

  minX = std::max(0, minX) & ~7;
  minY = std::max(0, minY);
  maxX = std::min(panelWidth - 1, maxX);
  maxY = std::min(panelHeight - 1, maxY);
  if (minX > maxX || minY > maxY) return false;

  const int endX = std::min(static_cast<int>(panelWidth), (maxX + 8) & ~7);
  *x = static_cast<uint16_t>(minX);
  *y = static_cast<uint16_t>(minY);
  *width = static_cast<uint16_t>(endX - minX);
  *height = static_cast<uint16_t>(maxY - minY + 1);
  return *width != 0 && *height != 0;
}

__attribute__((optimize("O2"))) void GfxRenderer::drawPixel(const int x, const int y, const bool state) const {
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
  if (renderMode == NATIVE_GRAY16 && gray16Buffer_) {
    drawGrayscale16Pixel(x, y, state ? 15 : 0);
    return;
  }
#endif
  uint8_t* frameBuffer = display.getFrameBuffer();

  if (!frameBuffer) {
    INX_SERIAL.printf("[%lu] [GFX] !! No framebuffer\n", millis());
    return;
  }

  if (x < 0 || x >= getScreenWidth() || y < 0 || y >= getFullScreenHeight()) {
    return;
  }

  int rotatedX = 0;
  int rotatedY = 0;
  rotateCoordinates(x, y, &rotatedX, &rotatedY);

  if (rotatedX < 0 || rotatedX >= panelWidth || rotatedY < 0 || rotatedY >= panelHeight) {
    return;
  }

  const uint32_t byteIndex = rotatedY * panelWidthBytes + (rotatedX / 8);
  const uint8_t bitPosition = 7 - (rotatedX % 8);

  const bool outputState = darkMode && !imageRendering ? !state : state;
  if (outputState) {
    frameBuffer[byteIndex] &= ~(1 << bitPosition);
  } else {
    frameBuffer[byteIndex] |= 1 << bitPosition;
  }
}

bool GfxRenderer::readPixel(const int x, const int y) const {
  const uint8_t* frameBuffer = display.getFrameBuffer();
  if (!frameBuffer) {
    return false;
  }

  int rotatedX = 0;
  int rotatedY = 0;
  rotateCoordinates(x, y, &rotatedX, &rotatedY);
  if (rotatedX < 0 || rotatedX >= panelWidth || rotatedY < 0 || rotatedY >= panelHeight) {
    return false;
  }

  const uint32_t byteIndex = rotatedY * panelWidthBytes + (rotatedX / 8);
  const uint8_t bitPosition = 7 - (rotatedX % 8);
  return (frameBuffer[byteIndex] & (1 << bitPosition)) == 0;
}

bool GfxRenderer::readPackedRow1bpp(const int x, const int y, const int width, uint8_t* outRow) const {
  if (!outRow || width <= 0) {
    return false;
  }
  const int rowBytes = (width + 7) / 8;
  memset(outRow, 0, static_cast<size_t>(rowBytes));

  const uint8_t* frameBuffer = display.getFrameBuffer();
  if (!frameBuffer) {
    return false;
  }





  if (orientation == Portrait && x >= 0 && y >= 0 && x + width <= panelHeight && y < panelWidth) {
    const uint32_t physicalByte = static_cast<uint32_t>(y) / 8;
    const uint8_t physicalBit = static_cast<uint8_t>(1u << (7 - (y % 8)));
    for (int col = 0; col < width; ++col) {
      const int physicalY = panelHeight - 1 - (x + col);
      if (physicalY < 0 || physicalY >= panelHeight) continue;
      const uint32_t byteIndex = static_cast<uint32_t>(physicalY) * panelWidthBytes + physicalByte;
      if ((frameBuffer[byteIndex] & physicalBit) == 0) {
        outRow[col / 8] |= static_cast<uint8_t>(0x80 >> (col % 8));
      }
    }
    return true;
  }

  if (orientation == PortraitInverted && x >= 0 && y >= 0 && x + width <= panelHeight && y < panelWidth) {
    const uint32_t physicalByte = static_cast<uint32_t>(panelWidth - 1 - y) / 8;
    const uint8_t physicalBit = static_cast<uint8_t>(1u << (7 - ((panelWidth - 1 - y) % 8)));
    for (int col = 0; col < width; ++col) {
      const int physicalY = x + col;
      if (physicalY < 0 || physicalY >= panelHeight) continue;
      const uint32_t byteIndex = static_cast<uint32_t>(physicalY) * panelWidthBytes + physicalByte;
      if ((frameBuffer[byteIndex] & physicalBit) == 0) {
        outRow[col / 8] |= static_cast<uint8_t>(0x80 >> (col % 8));
      }
    }
    return true;
  }

  for (int col = 0; col < width; col++) {
    int rotatedX = 0;
    int rotatedY = 0;
    rotateCoordinates(x + col, y, &rotatedX, &rotatedY);
    if (rotatedX < 0 || rotatedX >= panelWidth || rotatedY < 0 || rotatedY >= panelHeight) {
      continue;
    }
    const uint32_t byteIndex = rotatedY * panelWidthBytes + (rotatedX / 8);
    const uint8_t bitPosition = 7 - (rotatedX % 8);
    if ((frameBuffer[byteIndex] & (1 << bitPosition)) == 0) {
      outRow[col / 8] |= static_cast<uint8_t>(0x80 >> (col % 8));
    }
  }
  return true;
}

void GfxRenderer::drawPackedRow1bpp(const int x, const int y, const int width, const uint8_t* row) const {
  if (!row || width <= 0) {
    return;
  }
  uint8_t* frameBuffer = display.getFrameBuffer();
  if (!frameBuffer) {
    return;
  }




  if (orientation == LandscapeCounterClockwise && x >= 0 && y >= 0 && x % 8 == 0 && width % 8 == 0 &&
      x + width <= panelWidth && y < panelHeight) {
    uint8_t* destination = frameBuffer + static_cast<uint32_t>(y) * panelWidthBytes + x / 8;
    const bool invert = darkMode && !imageRendering;
    const int rowBytes = width / 8;
    for (int byte = 0; byte < rowBytes; ++byte) {
      const uint8_t inkBits = row[byte];
      destination[byte] = invert ? inkBits : static_cast<uint8_t>(~inkBits);
    }
    return;
  }

  if (orientation == Portrait && x >= 0 && y >= 0 && x + width <= panelHeight && y < panelWidth) {
    const uint32_t physicalByte = static_cast<uint32_t>(y) / 8;
    const uint8_t physicalBit = static_cast<uint8_t>(1u << (7 - (y % 8)));
    const bool invert = darkMode && !imageRendering;
    for (int col = 0; col < width; ++col) {
      const int physicalY = panelHeight - 1 - (x + col);
      if (physicalY < 0 || physicalY >= panelHeight) continue;
      const bool ink = (row[col / 8] & (0x80 >> (col % 8))) != 0;
      const bool outputInk = invert ? !ink : ink;
      uint8_t& destination = frameBuffer[static_cast<uint32_t>(physicalY) * panelWidthBytes + physicalByte];
      if (outputInk) destination &= static_cast<uint8_t>(~physicalBit);
      else destination |= physicalBit;
    }
    return;
  }

  if (orientation == PortraitInverted && x >= 0 && y >= 0 && x + width <= panelHeight && y < panelWidth) {
    const int physicalX = panelWidth - 1 - y;
    const uint32_t physicalByte = static_cast<uint32_t>(physicalX) / 8;
    const uint8_t physicalBit = static_cast<uint8_t>(1u << (7 - (physicalX % 8)));
    const bool invert = darkMode && !imageRendering;
    for (int col = 0; col < width; ++col) {
      const int physicalY = x + col;
      if (physicalY < 0 || physicalY >= panelHeight) continue;
      const bool ink = (row[col / 8] & (0x80 >> (col % 8))) != 0;
      const bool outputInk = invert ? !ink : ink;
      uint8_t& destination = frameBuffer[static_cast<uint32_t>(physicalY) * panelWidthBytes + physicalByte];
      if (outputInk) destination &= static_cast<uint8_t>(~physicalBit);
      else destination |= physicalBit;
    }
    return;
  }

  for (int col = 0; col < width; col++) {
    int rotatedX;
    int rotatedY;
    switch (orientation) {
      case Portrait:
        rotatedX = y;
        rotatedY = panelHeight - 1 - (x + col);
        break;
      case LandscapeClockwise:
        rotatedX = panelWidth - 1 - (x + col);
        rotatedY = panelHeight - 1 - y;
        break;
      case PortraitInverted:
        rotatedX = panelWidth - 1 - y;
        rotatedY = x + col;
        break;
      case LandscapeCounterClockwise:
      default:
        rotatedX = x + col;
        rotatedY = y;
        break;
    }
    if (rotatedX < 0 || rotatedX >= panelWidth || rotatedY < 0 || rotatedY >= panelHeight) {
      continue;
    }
    const bool ink = (row[col / 8] & (0x80 >> (col % 8))) != 0;
    const uint32_t byteIndex = rotatedY * panelWidthBytes + (rotatedX / 8);
    const uint8_t bitPosition = 7 - (rotatedX % 8);
    const bool outputInk = darkMode && !imageRendering ? !ink : ink;
    if (outputInk) {
      frameBuffer[byteIndex] &= static_cast<uint8_t>(~(1 << bitPosition));
    } else {
      frameBuffer[byteIndex] |= static_cast<uint8_t>(1 << bitPosition);
    }
  }
}

void GfxRenderer::clearScreen(const uint8_t color) const {
  if (!ScreenComponents::readerLinkBackButtonVisible()) {
    ScreenComponents::resetPageHeaderBackButton();
  }
  const uint8_t outputColor = darkMode && !imageRendering && renderMode == BW ? static_cast<uint8_t>(~color) : color;
  display.clearScreen(outputColor);
}

void GfxRenderer::invertScreen() const {
  uint8_t* buffer = display.getFrameBuffer();
  if (!buffer) {
    INX_SERIAL.printf("[%lu] [GFX] !! No framebuffer in invertScreen\n", millis());
    return;
  }
  for (uint32_t i = 0; i < frameBufferSize; i++) {
    buffer[i] = ~buffer[i];
  }
}

void GfxRenderer::invertRect(const DisplayRegion& region) const {
  uint8_t* buffer = display.getFrameBuffer();
  if (!buffer || region.width <= 0 || region.height <= 0) return;

  const int left = std::max(0, region.x);
  const int top = std::max(0, region.y);
  const int right = std::min(getScreenWidth(), region.x + region.width);
  const int bottom = std::min(getFullScreenHeight(), region.y + region.height);
  if (left >= right || top >= bottom) return;

  for (int logicalY = top; logicalY < bottom; ++logicalY) {
    for (int logicalX = left; logicalX < right; ++logicalX) {
      int physicalX = 0;
      int physicalY = 0;
      rotateCoordinates(logicalX, logicalY, &physicalX, &physicalY);
      if (physicalX < 0 || physicalX >= panelWidth || physicalY < 0 || physicalY >= panelHeight) continue;
      const uint32_t byteIndex = static_cast<uint32_t>(physicalY) * panelWidthBytes + (physicalX / 8);
      buffer[byteIndex] ^= static_cast<uint8_t>(1u << (7 - (physicalX % 8)));
    }
  }
}

void GfxRenderer::composeFrameOverlay() const {
  if (!frameOverlay_ || composingOverlay_) return;
  composingOverlay_ = true;
  frameOverlay_(frameOverlayContext_);
  composingOverlay_ = false;
}

void GfxRenderer::displayBuffer(const HalDisplay::RefreshMode refreshMode) const {
  composeFrameOverlay();
  display.displayBuffer(refreshMode);
}

void GfxRenderer::displayWindow(const DisplayRegion& region, const HalDisplay::RefreshMode refreshMode) const {
  composeFrameOverlay();
  uint16_t x = 0;
  uint16_t y = 0;
  uint16_t width = 0;
  uint16_t height = 0;
  if (mapDisplayRegion(region, &x, &y, &width, &height)) {
    display.displayWindow(x, y, width, height, refreshMode);
  }
}

void GfxRenderer::displayBufferAsync(const HalDisplay::RefreshMode refreshMode) const {
  composeFrameOverlay();
  display.displayBufferAsync(refreshMode);
}

bool GfxRenderer::isRefreshBusy() const { return display.refreshBusy(); }

void GfxRenderer::syncWriteBufferFromActive() const {

  display.syncWriteBufferFromActive();
}

void GfxRenderer::waitRefreshComplete() const {
#if defined(SIMULATOR)
  display.waitRefreshComplete();
#else
  display.finishPendingRefresh();
#endif
}

void GfxRenderer::clearBothBuffers(const uint8_t color) const {
#if defined(FREEINK_DEVICE_METALIO_EINK4_PLUS) && FREEINK_DEVICE_METALIO_EINK4_PLUS
  display.clearBothBuffers(color);
#else
  display.clearScreen(color);
#endif
}

void GfxRenderer::clearRect(const DisplayRegion& region, const uint8_t color) const {
  uint8_t* frameBuffer = display.getFrameBuffer();
  if (!frameBuffer || region.width <= 0 || region.height <= 0) return;

  const bool ink = (color & 0x80) == 0;
  uint16_t physicalX = 0;
  uint16_t physicalY = 0;
  uint16_t physicalWidth = 0;
  uint16_t physicalHeight = 0;
  if (!mapDisplayRegion(region, &physicalX, &physicalY, &physicalWidth, &physicalHeight)) return;




  for (uint16_t row = physicalY; row < physicalY + physicalHeight; ++row) {
    for (uint16_t column = physicalX; column < physicalX + physicalWidth; ++column) {
      const uint32_t byteIndex = static_cast<uint32_t>(row) * panelWidthBytes + (column / 8);
      const uint8_t bit = static_cast<uint8_t>(1u << (7 - (column % 8)));
      if (ink) {
        frameBuffer[byteIndex] &= static_cast<uint8_t>(~bit);
      } else {
        frameBuffer[byteIndex] |= bit;
      }
    }
  }
}

int GfxRenderer::getScreenWidth() const {
  switch (orientation) {
    case Portrait:
    case PortraitInverted:

      return panelHeight;
    case LandscapeClockwise:
    case LandscapeCounterClockwise:

      return panelWidth;
  }
  return panelHeight;
}

int GfxRenderer::getScreenHeight() const {
  return std::max(1, getFullScreenHeight() - reservedBottomInset_.load());
}

int GfxRenderer::getFullScreenHeight() const {
  switch (orientation) {
    case Portrait:
    case PortraitInverted:

      return panelWidth;
    case LandscapeClockwise:
    case LandscapeCounterClockwise:

      return panelHeight;
  }
  return panelWidth;
}

uint8_t* GfxRenderer::getFrameBuffer() const { return display.getFrameBuffer(); }

size_t GfxRenderer::getBufferSize() const { return frameBufferSize; }

#if FREEINK_DEVICE_METALIO_EINK4_PLUS
bool GfxRenderer::beginGrayscale16(const bool textLayer) {
  if (!display.supportsGray16Image() || !gray16BufferSize_) return false;
  if (!gray16Buffer_) {
    gray16Buffer_ = allocateBwSnapshotChunk(gray16BufferSize_);
    if (!gray16Buffer_) {
      gray16BufferSize_ = 0;
      return false;
    }
  }
  const uint8_t* bw = display.getFrameBuffer();
  if (!bw) return false;
  if (textLayer && !gray16TextMask_) {
    gray16TextMask_ = allocateBwSnapshotChunk(frameBufferSize);
    if (!gray16TextMask_) return false;
  }
  if (gray16TextMask_) memset(gray16TextMask_, 0, frameBufferSize);

  // The renderer framebuffer is already panel-native.  Keep the same packing
  // contract as FreeInkDisplay's absolute image API: high nibble is the left
  // pixel, 0=paper and 15=ink.
  for (uint16_t y = 0; y < panelHeight; ++y) {
    const uint8_t* source = bw + static_cast<size_t>(y) * panelWidthBytes;
    uint8_t* target = gray16Buffer_ + static_cast<size_t>(y) * ((panelWidth + 1u) / 2u);
    for (uint16_t x = 0; x < panelWidth; x += 2) {
      const auto inkAt = [&](const uint16_t px) -> uint8_t {
        if (px >= panelWidth) return 0;
        return (source[px / 8u] & static_cast<uint8_t>(0x80u >> (px % 8u))) ? 0u : 15u;
      };
      target[x / 2u] = static_cast<uint8_t>((inkAt(x) << 4) | inkAt(static_cast<uint16_t>(x + 1u)));
    }
  }
  renderMode = NATIVE_GRAY16;
  return true;
}

void GfxRenderer::drawGrayscale16Pixel(const int x, const int y, uint8_t level) const {
  if (!gray16Buffer_ || x < 0 || x >= getScreenWidth() || y < 0 || y >= getFullScreenHeight()) return;
  int rotatedX = 0;
  int rotatedY = 0;
  rotateCoordinates(x, y, &rotatedX, &rotatedY);
  if (rotatedX < 0 || rotatedX >= panelWidth || rotatedY < 0 || rotatedY >= panelHeight) return;
  level = std::min<uint8_t>(15u, level);
  uint8_t& packed = gray16Buffer_[static_cast<size_t>(rotatedY) * ((panelWidth + 1u) / 2u) + rotatedX / 2u];
  if ((rotatedX & 1) == 0) {
    packed = static_cast<uint8_t>((level << 4) | (packed & 0x0Fu));
  } else {
    packed = static_cast<uint8_t>((packed & 0xF0u) | level);
  }
}

void GfxRenderer::drawGrayscale16TextPixel(const int x, const int y, uint8_t level) const {
  if (!gray16TextMask_) {
    drawGrayscale16Pixel(x, y, level);
    return;
  }
  if (!gray16Buffer_ || x < 0 || x >= getScreenWidth() || y < 0 || y >= getFullScreenHeight()) return;
  int nx = 0, ny = 0;
  rotateCoordinates(x, y, &nx, &ny);
  if (nx < 0 || nx >= panelWidth || ny < 0 || ny >= panelHeight) return;
  const size_t pixel = static_cast<size_t>(ny) * panelWidth + nx;
  uint8_t& seen = gray16TextMask_[pixel / 8u];
  const uint8_t bit = static_cast<uint8_t>(0x80u >> (pixel & 7u));
  uint8_t& packed = gray16Buffer_[static_cast<size_t>(ny) * ((panelWidth + 1u) / 2u) + nx / 2u];
  const unsigned shift = (nx & 1) ? 0u : 4u;
  level = std::min<uint8_t>(15u, level);
  // First coverage replaces the B/W glyph underneath, preserving AA edges.
  // Later overlapping glyph rectangles must not whiten an earlier glyph.
  if (seen & bit) level = std::max<uint8_t>(level, (packed >> shift) & 15u);
  seen |= bit;
  packed = static_cast<uint8_t>((packed & ~(15u << shift)) | (level << shift));
}

bool GfxRenderer::commitGrayscale16Text(const uint8_t animationMode, const bool reverse, const uint8_t animationSpeed) {
  if (!gray16Buffer_ || renderMode != NATIVE_GRAY16) return false;
  // Mode 0 keeps the full 4-bit text buffer but uses a non-spatial GL16
  // presentation. Modes 1/2 select the spatial wipe animation.
  const uint8_t driverMode = animationMode == 0 ? 3 : animationMode;
  INX_SERIAL.printf("[%lu] [TEXT-AA] native gray16 commit animation=%s direction=%s speed=%u\n", millis(),
                    animationMode == 0 ? "none" : "spatial-wipe",
                    reverse ? "right-to-left" : "left-to-right", static_cast<unsigned>(animationSpeed));
  setTextAaAnimation(driverMode, reverse);
  display.setTextAaAnimationSpeed(animationSpeed);
  const bool shown = display.displayGray16Image(gray16Buffer_, true, false);
  display.setTextAaAnimation(false, false);
  renderMode = BW;
  return shown;
}

void GfxRenderer::cancelGrayscale16() {
  renderMode = BW;
}

bool GfxRenderer::commitGrayscale16Page(const uint8_t animationMode, const bool reverse, const uint8_t animationSpeed,
                                         const bool textAa) {
  if (!gray16Buffer_ || renderMode != NATIVE_GRAY16) return false;
  bool shown = false;
  if (textAa || animationMode != 0) {
    shown = commitGrayscale16Text(animationMode, reverse, animationSpeed);
  } else {
    display.setTextAaAnimation(0, false);
    shown = display.displayGray16Image(gray16Buffer_, true, false);
  }
  renderMode = BW;
  if (shown) {
    // Keep the facade's B/W baseline on this page as well. Otherwise a later
    // overlay sync could restore the blank image placeholder from before HQ.
    uint8_t* bw = display.getFrameBuffer();
    if (bw) {
      for (size_t byte = 0; byte < frameBufferSize; ++byte) {
        uint8_t pixels = 0;
        for (unsigned bit = 0; bit < 8; ++bit) {
          const size_t pixel = byte * 8u + bit;
          const uint8_t level = (gray16Buffer_[pixel / 2u] >> ((pixel & 1u) ? 0 : 4)) & 15;
          if (level < 8) pixels |= 0x80u >> bit;
        }
        bw[byte] = pixels;
      }
      display.cleanupGrayscaleBuffers(bw);
    }
  }
  return shown;
}

void GfxRenderer::quantizeGrayscale16Image(const DisplayRegion& region) {
  if (!gray16Buffer_ || renderMode != NATIVE_GRAY16) return;
  const size_t rowBytes = (panelWidth + 1u) / 2u;
  for (int y = std::max(0, region.y); y < std::min(getFullScreenHeight(), region.y + region.height); ++y) {
    for (int x = std::max(0, region.x); x < std::min(getScreenWidth(), region.x + region.width); ++x) {
      int nx = 0, ny = 0;
      rotateCoordinates(x, y, &nx, &ny);
      const uint8_t value = (gray16Buffer_[static_cast<size_t>(ny) * rowBytes + nx / 2u] >> ((nx & 1) ? 0 : 4)) & 15;
      drawGrayscale16Pixel(x, y, static_cast<uint8_t>(((value * 3u + 7u) / 15u) * 5u));
    }
  }
}

bool GfxRenderer::composeGrayscale16Image(const uint8_t* levels, const DisplayRegion& region) {
  if (!levels || !gray16Buffer_ || renderMode != NATIVE_GRAY16 || region.width <= 0 || region.height <= 0) return false;
  const int right = std::min(getScreenWidth(), region.x + region.width);
  const int bottom = std::min(getFullScreenHeight(), region.y + region.height);
  if (std::max(0, region.x) >= right || std::max(0, region.y) >= bottom) return false;
  for (int y = std::max(0, region.y); y < bottom; ++y) {
    for (int x = std::max(0, region.x); x < right; ++x) {
      int nx = 0, ny = 0;
      rotateCoordinates(x, y, &nx, &ny);
      const size_t pixel = static_cast<size_t>(ny) * panelWidth + nx;
      const uint8_t mask = (pixel & 1u) ? 0x0F : 0xF0;
      gray16Buffer_[pixel / 2u] = (gray16Buffer_[pixel / 2u] & ~mask) | (levels[pixel / 2u] & mask);
    }
  }
  return true;
}
#endif

void GfxRenderer::copyGrayscaleLsbBuffers() const { composeFrameOverlay(); display.copyGrayscaleLsbBuffers(display.getFrameBuffer()); }

void GfxRenderer::copyGrayscaleMsbBuffers() const { composeFrameOverlay(); display.copyGrayscaleMsbBuffers(display.getFrameBuffer()); }

void GfxRenderer::displayGrayBuffer(const bool quality, const bool trackForRevert) const {
#ifdef SIMULATOR
  (void)trackForRevert;
  display.displayGrayBuffer(quality);
#else
  display.displayGrayBuffer(quality, trackForRevert);
#endif
}

void GfxRenderer::displayGrayBufferFastQuality() const {
#ifdef SIMULATOR
  display.displayGrayBuffer(false);
#else
  display.displayGrayBufferFastQuality();
#endif
}

void GfxRenderer::displayGrayBufferWindow(const DisplayRegion& region, const bool quality,
                                          const bool fastQuality) const {
  uint16_t x = 0;
  uint16_t y = 0;
  uint16_t width = 0;
  uint16_t height = 0;
  if (mapDisplayRegion(region, &x, &y, &width, &height)) {
    const bool portrait = orientation == Portrait || orientation == PortraitInverted;
    const int expectedPhysicalWidth = portrait ? region.height : region.width;
    const int expectedPhysicalHeight = portrait ? region.width : region.height;
    INX_SERIAL.printf(
        "[%lu] [HQ-WINDOW] logical=%d,%d %dx%d physical=%u,%u %ux%u expected=%dx%d delta=%d,%d orient=%d fast=%d\n",
        millis(), region.x, region.y, region.width, region.height, x, y, width, height, expectedPhysicalWidth,
        expectedPhysicalHeight, static_cast<int>(width) - expectedPhysicalWidth,
        static_cast<int>(height) - expectedPhysicalHeight, static_cast<int>(orientation), fastQuality ? 1 : 0);
    display.displayGrayBufferWindow(x, y, width, height, quality, fastQuality);
  }
}

bool GfxRenderer::supportsWindowedQuality() const { return display.supportsWindowedQuality(); }

#if FREEINK_DEVICE_METALIO_EINK4_PLUS
bool GfxRenderer::displayGray16ImageWindow(const uint8_t* levels, const DisplayRegion& region,
                                            const bool turnOffScreen, const bool fast) const {
  uint16_t x = 0;
  uint16_t y = 0;
  uint16_t width = 0;
  uint16_t height = 0;
  if (!levels) return false;
  if (!mapDisplayRegion(region, &x, &y, &width, &height)) return false;
  // Callers hold a full panel-native image. The driver window API consumes a
  // tightly packed rectangle, not rows with the full-panel stride.
  const size_t rowBytes = width / 2u;
  uint8_t* window = allocateBwSnapshotChunk(rowBytes * height);
  if (!window) return false;
  for (uint16_t row = 0; row < height; ++row) {
    memcpy(window + row * rowBytes, levels + (static_cast<size_t>(y + row) * panelWidth + x) / 2u, rowBytes);
  }
  const bool shown = display.displayGray16ImageWindow(window, x, y, width, height, turnOffScreen, fast);
  freeBwSnapshotChunk(window);
  return shown;
}
#endif

void GfxRenderer::displayGrayscaleBase(const HalDisplay::RefreshMode fallback, const bool turnOffScreen) const {
  display.displayGrayscaleBase(fallback, turnOffScreen);
}

void GfxRenderer::prepareQualityGrayscale() const {
#ifdef SIMULATOR
  display.preconditionGrayscale();
#else
  display.prepareQualityGrayscale();
#endif
}

void GfxRenderer::prepareQualityGrayscaleWindow(const DisplayRegion& region) const {
#ifdef SIMULATOR
  (void)region;
  display.preconditionGrayscale();
#else
  uint16_t x = 0;
  uint16_t y = 0;
  uint16_t width = 0;
  uint16_t height = 0;
  if (mapDisplayRegion(region, &x, &y, &width, &height)) {
    display.prepareQualityGrayscaleWindow(x, y, width, height);
  } else {
    display.prepareQualityGrayscale();
  }
#endif
}

bool GfxRenderer::copyStoredBwToFramebuffer() const {
  for (const auto& chunk : bwBufferChunks) {
    if (!chunk) return false;
  }
  if (bwBufferChunks.empty()) return false;
  uint8_t* frameBuffer = display.getFrameBuffer();
  if (!frameBuffer) return false;
  for (size_t i = 0; i < bwBufferChunks.size(); i++) {
    const size_t offset = i * BW_BUFFER_CHUNK_SIZE;
    const size_t chunkSize = std::min(BW_BUFFER_CHUNK_SIZE, static_cast<size_t>(frameBufferSize) - offset);
    memcpy(frameBuffer + offset, bwBufferChunks[i], chunkSize);
  }
  return true;
}

void GfxRenderer::freeBwBufferChunks() {
  for (auto& bwBufferChunk : bwBufferChunks) {
    if (bwBufferChunk) {
      freeBwSnapshotChunk(bwBufferChunk);
      bwBufferChunk = nullptr;
    }
  }
}

/**
 * This should be called before grayscale buffers are populated.
 * A `restoreBwBuffer` call should always follow the grayscale render if this method was called.
 * Uses chunked allocation to avoid needing 48KB of contiguous memory.
 * Returns true if buffer was stored successfully, false if allocation failed.
 */
bool GfxRenderer::storeBwBuffer() {
  const uint8_t* frameBuffer = display.getFrameBuffer();
  if (!frameBuffer) {
    INX_SERIAL.printf("[%lu] [GFX] !! No framebuffer in storeBwBuffer\n", millis());
    return false;
  }

  if (bwBufferChunks.empty()) {
    bwBufferChunks.assign((frameBufferSize + BW_BUFFER_CHUNK_SIZE - 1) / BW_BUFFER_CHUNK_SIZE, nullptr);
  }

  for (size_t i = 0; i < bwBufferChunks.size(); i++) {
    if (bwBufferChunks[i]) {
      INX_SERIAL.printf("[%lu] [GFX] !! BW buffer chunk %zu already stored - this is likely a bug, freeing chunk\n",
                    millis(), i);
      freeBwSnapshotChunk(bwBufferChunks[i]);
      bwBufferChunks[i] = nullptr;
    }

    const size_t offset = i * BW_BUFFER_CHUNK_SIZE;
    const size_t chunkSize = std::min(BW_BUFFER_CHUNK_SIZE, static_cast<size_t>(frameBufferSize) - offset);
    bwBufferChunks[i] = allocateBwSnapshotChunk(chunkSize);

    if (!bwBufferChunks[i]) {
      INX_SERIAL.printf("[%lu] [GFX] !! Failed to allocate BW buffer chunk %zu (%zu bytes)\n", millis(), i, chunkSize);

      freeBwBufferChunks();
      return false;
    }

    memcpy(bwBufferChunks[i], frameBuffer + offset, chunkSize);
  }

  return true;
}

/**
 * This can only be called if `storeBwBuffer` was called prior to the grayscale render.
 * It should be called to restore the BW buffer state after grayscale rendering is complete.
 * Uses chunked restoration to match chunked storage.
 */
void GfxRenderer::restoreBwBuffer() {
  bool missingChunks = false;
  for (const auto& bwBufferChunk : bwBufferChunks) {
    if (!bwBufferChunk) {
      missingChunks = true;
      break;
    }
  }

  if (missingChunks) {
    freeBwBufferChunks();
    return;
  }

  uint8_t* frameBuffer = display.getFrameBuffer();
  if (!frameBuffer) {
    INX_SERIAL.printf("[%lu] [GFX] !! No framebuffer in restoreBwBuffer\n", millis());
    freeBwBufferChunks();
    return;
  }

  for (size_t i = 0; i < bwBufferChunks.size(); i++) {
    if (!bwBufferChunks[i]) {
      INX_SERIAL.printf("[%lu] [GFX] !! BW buffer chunks not stored - this is likely a bug\n", millis());
      freeBwBufferChunks();
      return;
    }

    const size_t offset = i * BW_BUFFER_CHUNK_SIZE;
    const size_t chunkSize = std::min(BW_BUFFER_CHUNK_SIZE, static_cast<size_t>(frameBufferSize) - offset);
    memcpy(frameBuffer + offset, bwBufferChunks[i], chunkSize);
  }

  display.cleanupGrayscaleBuffers(frameBuffer);

  freeBwBufferChunks();
}

/**
 * Cleanup grayscale buffers using the current frame buffer.
 * Use this when BW buffer was re-rendered instead of stored/restored.
 */
void GfxRenderer::cleanupGrayscaleWithFrameBuffer() const {
  uint8_t* frameBuffer = display.getFrameBuffer();
  if (frameBuffer) {
    display.cleanupGrayscaleBuffers(frameBuffer);
  }
}

void GfxRenderer::setTextAaAnimation(const uint8_t mode, const bool reverse) const {
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
  uint8_t driverMode = mode;
  if ((orientation == LandscapeClockwise || orientation == LandscapeCounterClockwise) && (mode == 1 || mode == 2)) {
    // The panel's portrait-based wipe axes are perpendicular in landscape.
    driverMode = mode == 1 ? 2 : 1;
  }
  display.setTextAaAnimation(driverMode, reverse);
#else
  (void)mode;
  (void)reverse;
#endif
}

void GfxRenderer::renderGrayscalePasses(const bool quality, const bool preserveText,
                                        const std::function<void()>& drawPlane, const bool fastQuality,
                                        const DisplayRegion* window) {
  const bool useFastQuality = quality && fastQuality;
  const bool useWindow = quality && window != nullptr && supportsWindowedQuality();
  const unsigned long hqStartedAt = quality ? millis() : 0;
  unsigned long hqPrepareMs = 0;
  unsigned long hqLsbDrawMs = 0;
  unsigned long hqLsbCopyMs = 0;
  unsigned long hqMsbDrawMs = 0;
  unsigned long hqMsbCopyMs = 0;
  unsigned long hqDisplayMs = 0;
  unsigned long hqCleanupMs = 0;

  if (quality) {
    if (useWindow) prepareQualityGrayscaleWindow(*window);
    else prepareQualityGrayscale();
    hqPrepareMs = millis() - hqStartedAt;
  }

  setRenderMode(quality ? GRAY2_LSB : GRAYSCALE_LSB);
  const unsigned long lsbStartedAt = quality ? millis() : 0;
  drawPlane();
  if (quality) hqLsbDrawMs = millis() - lsbStartedAt;
  const unsigned long lsbCopyStartedAt = quality ? millis() : 0;
  copyGrayscaleLsbBuffers();
  if (quality) hqLsbCopyMs = millis() - lsbCopyStartedAt;

  setRenderMode(quality ? GRAY2_MSB : GRAYSCALE_MSB);
  const unsigned long msbStartedAt = quality ? millis() : 0;
  drawPlane();
  if (quality) hqMsbDrawMs = millis() - msbStartedAt;
  const unsigned long msbCopyStartedAt = quality ? millis() : 0;
  copyGrayscaleMsbBuffers();
  if (quality) hqMsbCopyMs = millis() - msbCopyStartedAt;

  const unsigned long displayStartedAt = quality ? millis() : 0;
  if (useWindow) {
    displayGrayBufferWindow(*window, true, useFastQuality);
  } else if (useFastQuality) {
    displayGrayBufferFastQuality();
  } else {
    displayGrayBuffer(quality, !preserveText);
  }
  if (quality) hqDisplayMs = millis() - displayStartedAt;
  setRenderMode(BW);

  const unsigned long cleanupStartedAt = quality ? millis() : 0;
  if (preserveText) {
    restoreBwBuffer();
  } else {
    if (useWindow) {


      syncWriteBufferFromActive();
    } else {
      clearScreen(0xFF);
    }
    cleanupGrayscaleWithFrameBuffer();
  }
  if (quality) {
    hqCleanupMs = millis() - cleanupStartedAt;
    INX_SERIAL.printf(
        "[PICCO][HQ-TIMING] passes window=%d fast=%d prepare=%lu ms lsb_draw=%lu ms lsb_copy=%lu ms msb_draw=%lu ms msb_copy=%lu ms display=%lu ms cleanup=%lu ms total=%lu ms\n",
        useWindow ? 1 : 0, useFastQuality ? 1 : 0, hqPrepareMs, hqLsbDrawMs, hqLsbCopyMs, hqMsbDrawMs,
        hqMsbCopyMs, hqDisplayMs, hqCleanupMs, millis() - hqStartedAt);
  }
}

void GfxRenderer::resetTransientReaderState() {
  freeBwBufferChunks();
  renderMode = BW;




  syncWriteBufferFromActive();
  cleanupGrayscaleWithFrameBuffer();
}

void GfxRenderer::getOrientedViewableTRBL(int* outTop, int* outRight, int* outBottom, int* outLeft) const {
  switch (orientation) {
    case Portrait:
      *outTop = VIEWABLE_MARGIN_TOP;
      *outRight = VIEWABLE_MARGIN_RIGHT;
      *outBottom = VIEWABLE_MARGIN_BOTTOM;
      *outLeft = VIEWABLE_MARGIN_LEFT;
      break;
    case LandscapeClockwise:
      *outTop = VIEWABLE_MARGIN_LEFT;
      *outRight = VIEWABLE_MARGIN_TOP;
      *outBottom = VIEWABLE_MARGIN_RIGHT;
      *outLeft = VIEWABLE_MARGIN_BOTTOM;
      break;
    case PortraitInverted:
      *outTop = VIEWABLE_MARGIN_BOTTOM;
      *outRight = VIEWABLE_MARGIN_LEFT;
      *outBottom = VIEWABLE_MARGIN_TOP;
      *outLeft = VIEWABLE_MARGIN_RIGHT;
      break;
    case LandscapeCounterClockwise:
      *outTop = VIEWABLE_MARGIN_RIGHT;
      *outRight = VIEWABLE_MARGIN_BOTTOM;
      *outBottom = VIEWABLE_MARGIN_LEFT;
      *outLeft = VIEWABLE_MARGIN_TOP;
      break;
  }
}

void GfxRenderer::insertStreamingFont(int fontId, std::unique_ptr<ExternalFont> streamingFont,
                                      const EpdFontFamily& font) {
  const EpdFontData* dataPtr = streamingFont->getData();
  EpdFontFamily streamingFamily = font;
  streamingFamily.setData(EpdFontFamily::REGULAR, dataPtr);
  auto streamIt = std::find_if(streamingFontSlots.begin(), streamingFontSlots.end(),
                               [dataPtr](const StreamingFontSlot& slot) { return slot.data == dataPtr; });
  if (streamIt != streamingFontSlots.end()) {
    streamIt->stream = std::move(streamingFont);
  } else {
    streamingFontSlots.emplace_back(dataPtr, std::move(streamingFont));
  }
  insertFont(fontId, streamingFamily);
}

void GfxRenderer::removeFont(int fontId) {
  auto it =
      std::find_if(fontSlots.begin(), fontSlots.end(), [fontId](const FontSlot& slot) { return slot.id == fontId; });
  if (it == fontSlots.end()) {
    return;
  }
  for (const auto style :
       {EpdFontFamily::REGULAR, EpdFontFamily::BOLD, EpdFontFamily::ITALIC, EpdFontFamily::BOLD_ITALIC}) {
    const EpdFontData* d = it->family.getLoadedData(style);
    if (d != nullptr) {
      streamingFontSlots.erase(std::remove_if(streamingFontSlots.begin(), streamingFontSlots.end(),
                                              [d](const StreamingFontSlot& slot) { return slot.data == d; }),
                               streamingFontSlots.end());
    }
  }
  fontSlots.erase(it);
}

void GfxRenderer::removeAllStreamingFonts() {
  if (streamingFontSlots.empty()) {
    return;
  }

  for (auto it = fontSlots.begin(); it != fontSlots.end();) {
    bool usesStreamingData = false;
    for (const auto style :
         {EpdFontFamily::REGULAR, EpdFontFamily::BOLD, EpdFontFamily::ITALIC, EpdFontFamily::BOLD_ITALIC}) {
      const EpdFontData* data = it->family.getLoadedData(style);
      const auto streamIt = std::find_if(streamingFontSlots.begin(), streamingFontSlots.end(),
                                         [data](const StreamingFontSlot& slot) { return slot.data == data; });
      if (data != nullptr && streamIt != streamingFontSlots.end()) {
        usesStreamingData = true;
        break;
      }
    }

    if (usesStreamingData) {
      it = fontSlots.erase(it);
    } else {
      ++it;
    }
  }

  streamingFontSlots.clear();
}

void GfxRenderer::addStreamingFontStyle(int fontId, EpdFontFamily::Style style,
                                        std::unique_ptr<ExternalFont> streamingFont) {
  auto it =
      std::find_if(fontSlots.begin(), fontSlots.end(), [fontId](const FontSlot& slot) { return slot.id == fontId; });
  if (it == fontSlots.end()) {
    INX_SERIAL.printf("[GFX] Can't add style to unknown font ID %d\n", fontId);
    return;
  }

  const EpdFontData* dataPtr = streamingFont->getData();
  auto streamIt = std::find_if(streamingFontSlots.begin(), streamingFontSlots.end(),
                               [dataPtr](const StreamingFontSlot& slot) { return slot.data == dataPtr; });
  if (streamIt != streamingFontSlots.end()) {
    streamIt->stream = std::move(streamingFont);
  } else {
    streamingFontSlots.emplace_back(dataPtr, std::move(streamingFont));
  }

  EpdFontFamily updatedFamily = it->family;
  updatedFamily.setData(style, dataPtr);
  it->family = updatedFamily;
}
