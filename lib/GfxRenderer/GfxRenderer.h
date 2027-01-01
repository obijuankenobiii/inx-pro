#pragma once
#include <atomic>

/**
 * @file GfxRenderer.h
 * @brief Public interface and types for GfxRenderer.
 */

#include <EpdFontFamily.h>
#include <HalDisplay.h>

#include <functional>
#include <memory>
#include <utility>
#include <vector>

#include "../../src/system/ExternalFont.h"
#include "BitmapRender.h"
#include "Circle.h"
#include "IconRender.h"
#include "LineRender.h"
#include "PolygonRender.h"
#include "RectangleRender.h"
#include "TextRender.h"
#include "UiRender.h"

#ifndef INX_VIEWABLE_MARGIN_TOP
#define INX_VIEWABLE_MARGIN_TOP 9
#endif
#ifndef INX_VIEWABLE_MARGIN_RIGHT
#define INX_VIEWABLE_MARGIN_RIGHT 3
#endif
#ifndef INX_VIEWABLE_MARGIN_BOTTOM
#define INX_VIEWABLE_MARGIN_BOTTOM 3
#endif
#ifndef INX_VIEWABLE_MARGIN_LEFT
#define INX_VIEWABLE_MARGIN_LEFT 3
#endif

class GfxRenderer {
 public:
  enum RenderMode {
    BW,
    GRAYSCALE_LSB,
    GRAYSCALE_MSB,
    GRAY2_LSB,
    GRAY2_MSB,
    NATIVE_GRAY16,
  };

  enum Orientation { Portrait, LandscapeClockwise, PortraitInverted, LandscapeCounterClockwise };

  enum ImageOrientation { None, Rotate90CW, Rotate180, Rotate270CW };

  struct DisplayRegion {
    int x;
    int y;
    int width;
    int height;
  };

 private:
  static constexpr size_t BW_BUFFER_CHUNK_SIZE = 8000;

  HalDisplay& display;
  RenderMode renderMode;
  Orientation orientation;
  bool darkMode = false;
  bool imageRendering = false;
  bool deferImageDecode = false;
  uint32_t deferredImageDecodeCount_ = 0;
  std::atomic<int> reservedBottomInset_{0};
  void (*frameOverlay_)(void*) = nullptr;
  void* frameOverlayContext_ = nullptr;
  mutable bool composingOverlay_ = false;
  void composeFrameOverlay() const;
  uint16_t panelWidth = HalDisplay::DISPLAY_WIDTH;
  uint16_t panelHeight = HalDisplay::DISPLAY_HEIGHT;
  uint16_t panelWidthBytes = HalDisplay::DISPLAY_WIDTH_BYTES;
  uint32_t frameBufferSize = HalDisplay::BUFFER_SIZE;
  std::vector<uint8_t*> bwBufferChunks;
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
  uint8_t* gray16Buffer_ = nullptr;
  uint8_t* gray16TextMask_ = nullptr;
  size_t gray16BufferSize_ = 0;
#endif
  struct FontSlot {
    int id;
    EpdFontFamily family;
    FontSlot(int fontId, EpdFontFamily font) : id(fontId), family(std::move(font)) {}
  };
  struct StreamingFontSlot {
    const EpdFontData* data = nullptr;
    std::unique_ptr<ExternalFont> stream;
    StreamingFontSlot(const EpdFontData* fontData, std::unique_ptr<ExternalFont> fontStream)
        : data(fontData), stream(std::move(fontStream)) {}
  };
  std::vector<FontSlot> fontSlots;
  std::vector<StreamingFontSlot> streamingFontSlots;

  friend class BitmapRender;
  friend class TextRender;

  void rotateCoordinates(int x, int y, int* rotatedX, int* rotatedY) const;
  bool mapDisplayRegion(const DisplayRegion& region, uint16_t* x, uint16_t* y, uint16_t* width,
                        uint16_t* height) const;

 public:
  explicit GfxRenderer(HalDisplay& halDisplay);
  ~GfxRenderer();




  static constexpr int VIEWABLE_MARGIN_TOP = INX_VIEWABLE_MARGIN_TOP;
  static constexpr int VIEWABLE_MARGIN_RIGHT = INX_VIEWABLE_MARGIN_RIGHT;
  static constexpr int VIEWABLE_MARGIN_BOTTOM = INX_VIEWABLE_MARGIN_BOTTOM;
  static constexpr int VIEWABLE_MARGIN_LEFT = INX_VIEWABLE_MARGIN_LEFT;

  void insertFont(int fontId, EpdFontFamily font);
  void insertStreamingFont(int fontId, std::unique_ptr<ExternalFont> streamingFont, const EpdFontFamily& font);
  void removeFont(int fontId);
  void removeAllStreamingFonts();
  void addStreamingFontStyle(int fontId, EpdFontFamily::Style style, std::unique_ptr<ExternalFont> streamingFont);
  const EpdFontFamily* findFontFamily(int fontId) const;
  ExternalFont* findStreamingFont(const EpdFontData* data) const;

  void setOrientation(const Orientation o) { orientation = o; }
  Orientation getOrientation() const { return orientation; }
  void setDarkMode(bool enabled) { darkMode = enabled; }
  bool isDarkMode() const { return darkMode; }
  void setImageRendering(bool rendering) { imageRendering = rendering; }
  bool isImageRendering() const { return imageRendering; }
  /** Skip synchronous image decoding for a first-pass UI frame. */
  void setDeferImageDecode(bool defer) { deferImageDecode = defer; }
  bool shouldDeferImageDecode() const { return deferImageDecode; }
  void noteDeferredImageDecode() { ++deferredImageDecodeCount_; }
  uint32_t deferredImageDecodeCount() const { return deferredImageDecodeCount_; }

  int getScreenWidth() const;
  int getScreenHeight() const;
  /** Complete logical canvas, including space reserved for a sticky player. */
  int getFullScreenHeight() const;
  void setReservedBottomInset(int pixels) { reservedBottomInset_.store(pixels > 0 ? pixels : 0); }
  int reservedBottomInset() const { return reservedBottomInset_.load(); }
  void setFrameOverlay(void (*draw)(void*), void* context) { frameOverlay_ = draw; frameOverlayContext_ = context; }
  /** Native (unrotated) panel dimensions, as reported by the display at begin(). */
  uint16_t getPanelWidth() const { return panelWidth; }
  uint16_t getPanelHeight() const { return panelHeight; }
  void displayBuffer(const HalDisplay::RefreshMode refreshMode = HalDisplay::FAST_REFRESH) const;
  /** Refreshes only a logical-coordinate rectangle, expanded to panel byte boundaries. */
  void displayWindow(const DisplayRegion& region,
                     HalDisplay::RefreshMode refreshMode = HalDisplay::FAST_REFRESH) const;
  /** Starts a panel refresh and returns while the waveform is running. */
  void displayBufferAsync(const HalDisplay::RefreshMode refreshMode = HalDisplay::FAST_REFRESH) const;
  /** Synchronizes the writable framebuffer from the currently displayed frame for partial redraws. */
  void syncWriteBufferFromActive() const;
  /** Completes an async page refresh before the writable/active buffers are synchronized. */
  void waitRefreshComplete() const;
  /** True while the panel is still running a refresh started by displayBufferAsync(). */
  bool isRefreshBusy() const;
  void invertScreen() const;
  void invertRect(const DisplayRegion& region) const;
  void clearScreen(uint8_t color = 0xFF) const;
  /** Clears both the writable and active panel buffers where the HAL supports dual buffering. */
  void clearBothBuffers(uint8_t color = 0xFF) const;
  /** Clears only a logical-coordinate rectangle, preserving pixels outside it. */
  void clearRect(const DisplayRegion& region, uint8_t color = 0xFF) const;
  void begin();

  /** Solid ink/paper, or Gray (50% checkerboard dither in BW, similar to light fills in list UIs). */
  enum class FillTone : uint8_t { Paper, Ink, Gray };

  void drawPixel(int x, int y, bool state = true) const;
  bool readPixel(int x, int y) const;
  bool readPackedRow1bpp(int x, int y, int width, uint8_t* outRow) const;
  void drawPackedRow1bpp(int x, int y, int width, const uint8_t* row) const;

  void drawImage(const uint8_t bitmap[], int x, int y, int width, int height,
                 ImageOrientation imgOrientation = None) const;

  /** Pixels outside the rounded clip after `Bitmap.Draw` (same geometry as rounded `fillRect`). */
  enum class BitmapRoundedCornerOutside : uint8_t {
    None = 0,
    PaperOutside = 1,
    /** ~25% ink on screen even/even pixels outside rounded corners (matches Recent carousel dither). */
    SparseInkAlignedOutside = 2,
  };

 private:
 public:
  void setRenderMode(const RenderMode mode) { this->renderMode = mode; }
  RenderMode getRenderMode() const { return renderMode; }
  void copyGrayscaleLsbBuffers() const;
  void copyGrayscaleMsbBuffers() const;
  void displayGrayBuffer(bool quality = false, bool trackForRevert = true) const;
  void displayGrayBufferFastQuality() const;
  void displayGrayBufferWindow(const DisplayRegion& region, bool quality = true, bool fastQuality = false) const;
  bool supportsWindowedQuality() const;
  void displayGrayscaleBase(HalDisplay::RefreshMode fallback = HalDisplay::HALF_REFRESH,
                            bool turnOffScreen = false) const;
  void setTextAaAnimation(uint8_t mode, bool reverse = false) const;
  void prepareQualityGrayscale() const;
  void prepareQualityGrayscaleWindow(const DisplayRegion& region) const;
  bool storeBwBuffer();
  void restoreBwBuffer();
  bool copyStoredBwToFramebuffer() const;
  /** Drops a stored BW frame without restoring it or touching grayscale driver state. */
  void freeBwBufferChunks();
  void cleanupGrayscaleWithFrameBuffer() const;
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
  /** Begin RickyOS-style native 4bpp text rendering from the current B/W frame. */
  bool beginGrayscale16(bool textLayer = false);
  /** Paint one logical pixel into the native 4bpp frame (0 white .. 15 black). */
  void drawGrayscale16Pixel(int x, int y, uint8_t level) const;
  /** Replace B/W placeholders once, then combine overlapping glyph coverage. */
  void drawGrayscale16TextPixel(int x, int y, uint8_t level) const;
  /** Commit the native 4bpp frame with the Metalio text-turn waveform. */
  bool commitGrayscale16Text(uint8_t animationMode, bool reverse = false, uint8_t animationSpeed = 1);
  /** Commit composed AA text and HQ images together using one full-page quality waveform. */
  bool commitGrayscale16Page(uint8_t animationMode = 0, bool reverse = false, uint8_t animationSpeed = 1,
                             bool textAa = false);
  /** Keep Medium images at four tones inside a native-AA page. */
  void quantizeGrayscale16Image(const DisplayRegion& region);
  /** Copy only this image rectangle from a full native cache into the composed page. */
  bool composeGrayscale16Image(const uint8_t* levels, const DisplayRegion& region);
  void cancelGrayscale16();
  bool supportsGray16Image() const { return display.supportsGray16Image(); }
  const uint8_t* getGrayscale16Buffer() const { return gray16Buffer_; }
  bool displayGray16Image(const uint8_t* levels, bool turnOffScreen = true, bool fast = false) const {
    return display.displayGray16Image(levels, turnOffScreen, fast);
  }
  bool displayGray16ImageWindow(const uint8_t* levels, const DisplayRegion& region,
                                bool turnOffScreen = true, bool fast = false) const;
#endif

  void renderGrayscalePasses(bool quality, bool preserveText, const std::function<void()>& drawPlane,
                             bool fastQuality = false, const DisplayRegion* window = nullptr);
  /** Drop BW shadow chunks, grayscale HAL state, and force BW mode (call when leaving image-heavy readers). */
  void resetTransientReaderState();

  uint8_t* getFrameBuffer() const;
  size_t getBufferSize() const;
  void grayscaleRevert() const;
  void getOrientedViewableTRBL(int* outTop, int* outRight, int* outBottom, int* outLeft) const;

  RectangleRender rectangle;
  LineRender line;
  Circle circle;
  IconRender icon;
  PolygonRender polygon;
  BitmapRender bitmap;
  TextRender text;
  UiRender ui;
};
