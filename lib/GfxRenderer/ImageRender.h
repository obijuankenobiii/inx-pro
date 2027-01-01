#pragma once

/**
 * @file ImageRender.h
 * @brief Factory-style dispatch for rendering cached page images.
 */

#include <Bitmap.h>
#include <BitmapRender.h>
#include "ImageDisplayCache.h"
#include <ImageRenderMode.h>

#include <functional>
#include <string>

#include "GfxRenderer.h"
struct JpegLevelCapture;

class ImageRender {
 public:
  struct Options {
    ImageRenderMode mode = ImageRenderMode::OneBit;
    bool cropToFill = false;
    BitmapRender::RoundedOutside roundedOutside = BitmapRender::RoundedOutside::None;
    uint8_t cacheVariant = 0;
    bool useDisplayCache = true;
    bool asyncDisplayCache = false;
    bool quality = false;
    bool fastQuality = false;
    /** The callback only touches pixels inside the image window, so quality rendering may stay windowed. */
    bool allowWindowedQualityWithOverlay = false;
    /** Keep fully transparent PNG pixels untouched when drawing over an existing framebuffer. */
    bool preserveTransparency = false;
    float cropAnchorX = 0.5f;
    float cropAnchorY = 0.5f;
    ImageDisplayCacheNamespace cacheNamespace = ImageDisplayCacheNamespace::Default;
  };

  static ImageRender create(GfxRenderer& renderer, const std::string& path);
  static bool getDimensions(const std::string& path, int* outW, int* outH);

  bool getDimensions(int* outW, int* outH) const;
  bool render(int x, int y, int width, int height) const;
  bool render(int x, int y, int width, int height, const Options& options) const;
  bool render(int x, int y, int width, int height, ImageRenderMode mode) const;
  bool renderDisplayCacheOnly(int x, int y, int width, int height, const Options& options) const;
  /** Promotes an existing durable display cache entry into PSRAM without changing the framebuffer. */
  bool preloadDisplayCache(int x, int y, int width, int height, const Options& options) const;
  bool render(int x, int y, int width, int height, const Options& options, JpegLevelCapture* jpegCapture) const;
  bool displayCachedTwoBit(int x, int y, int width, int height, const Options& options, bool quality = false) const;
  bool hasCachedTwoBit(int x, int y, int width, int height, const Options& options, bool quality = false) const;
  bool hasCachedGrayscale(int x, int y, int width, int height, const Options& options, bool quality = false) const;
  bool displayGrayscale(int x, int y, int width, int height, const Options& options, bool quality,
                        const std::function<void()>& overlay = {}) const;

  static void displayGrayscale(GfxRenderer& renderer, bool quality, bool preserveText,
                               const std::function<void()>& drawPlane, bool fastQuality = false,
                               const GfxRenderer::DisplayRegion* window = nullptr);

 private:
  enum class Format { Bitmap, Jpeg, Png, Gif };

  ImageRender(GfxRenderer& renderer, const std::string& path, Format format)
      : renderer_(renderer), path_(path), format_(format) {}

  static Format detectFormat(const std::string& path);
  static bool getDimensionsForFormat(const std::string& path, Format format, int* outW, int* outH);
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
  bool composeNativeGrayscale(int x, int y, int width, int height, const Options& options) const;
#endif

  GfxRenderer& renderer_;
  // Factories may resolve a thumbnail to a locally constructed source path.
  // Retain ownership after create() returns and after callers release theirs.
  std::string path_;
  Format format_;
};
