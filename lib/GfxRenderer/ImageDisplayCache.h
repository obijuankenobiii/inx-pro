#pragma once

/**
 * @file ImageDisplayCache.h
 * @brief Raw display-pixel cache for rendered image rectangles.
 */

#include <cstdint>
#include <functional>
#include <string>

#include "BitmapRender.h"
#include "ImageRenderMode.h"

class GfxRenderer;

enum class ImageDisplayCacheNamespace : uint8_t { Default, Library, Widgets, Book };

struct ImageDisplayCacheOptions {
  bool cropToFill = false;
  ImageRenderMode mode = ImageRenderMode::OneBit;
  uint8_t renderPlane = 0;
  uint8_t cropAnchor = 128;
  uint8_t cropAnchorY = 128;
  BitmapRender::RoundedOutside roundedOutside = BitmapRender::RoundedOutside::None;
  uint8_t cacheVariant = 0;
  bool quality = false;
  ImageDisplayCacheNamespace cacheNamespace = ImageDisplayCacheNamespace::Default;
};

class ImageDisplayCache {
 public:
  static bool renderIfAvailable(GfxRenderer& renderer, const std::string& sourcePath, int x, int y, int width,
                                int height, const ImageDisplayCacheOptions& options);
  static bool renderNamedIfAvailable(GfxRenderer& renderer, const std::string& cachePath, int x, int y, int width,
                                     int height);
  /** Load a durable display cache entry into the PSRAM front cache without drawing it. */
  static bool preloadIfAvailable(GfxRenderer& renderer, const std::string& sourcePath, int x, int y, int width,
                                 int height, const ImageDisplayCacheOptions& options);
  static bool renderResizedFromCache(GfxRenderer& renderer, const std::string& sourcePath,
                                     const std::string& targetPath, int x, int y, int width, int height,
                                     const ImageDisplayCacheOptions& sourceOptions,
                                     const ImageDisplayCacheOptions& targetOptions, bool persistTargetCache = true);
  static bool displayTwoBitIfAvailable(GfxRenderer& renderer, const std::string& sourcePath, int x, int y, int width,
                                       int height, const ImageDisplayCacheOptions& options, bool quality = false,
                                       bool fastQuality = false);
  static bool hasCachedTwoBit(GfxRenderer& renderer, const std::string& sourcePath, int x, int y, int width, int height,
                              const ImageDisplayCacheOptions& options, bool quality = false);

  /**
   * One-file grayscale cache: both bit-planes live in a single entry (one hash, one SD open), the same
   * shape as XTC's own page format (one read gets both planes) instead of two independently-hashed cache
   * files. `options.renderPlane` is ignored for these - a combined entry isn't plane-specific.
   */
  static bool hasCombinedTwoBit(GfxRenderer& renderer, const std::string& sourcePath, int x, int y, int width,
                                int height, const ImageDisplayCacheOptions& options);
  /** Reads both planes from the one combined file and drives the full two-pass grayscale display, same
   * contract as displayTwoBitIfAvailable() - single SD open instead of two. */
  static bool renderCombinedTwoBit(GfxRenderer& renderer, const std::string& sourcePath, int x, int y, int width,
                                   int height, const ImageDisplayCacheOptions& options, bool quality,
                                   bool fastQuality, const std::function<void()>& overlay = {},
                                   bool allowWindowedQualityWithOverlay = false);
  /** Captures the plane currently in the framebuffer into an in-memory scratch slot (call once per pass,
   * right after rendering it, before the next pass overwrites the framebuffer). */
  static bool captureTwoBitPlane(GfxRenderer& renderer, int x, int y, int width, int height, bool isMsbPlane);
  /** Writes both previously-captured planes as one combined cache entry and clears the scratch slots.
   * No-op (returns false) unless both planes were captured first. */
  static bool commitTwoBitCombined(GfxRenderer& renderer, const std::string& sourcePath, int x, int y, int width,
                                   int height, const ImageDisplayCacheOptions& options);
  /** Discards any in-progress capture without writing it (e.g. a failed/aborted render). */
  static void cancelTwoBitCapture();

  static bool store(GfxRenderer& renderer, const std::string& sourcePath, int x, int y, int width, int height,
                    const ImageDisplayCacheOptions& options);
  static bool storeNamed(GfxRenderer& renderer, const std::string& cachePath, int x, int y, int width, int height);
  static bool storeAsync(GfxRenderer& renderer, const std::string& sourcePath, int x, int y, int width, int height,
                         const ImageDisplayCacheOptions& options);
  /** Invalidates in-memory metadata and pending writes after the durable cache is cleared. */
  static void invalidate();
  /**
   * Writes at most `maximumJobs` previously captured cache planes from the
   * owning UI task. SD/SPI transactions must not cross FreeRTOS tasks.
   */
  static void flushDeferredWrites(uint8_t maximumJobs = 1);
  static bool hasCached(GfxRenderer& renderer, const std::string& sourcePath, int x, int y, int width, int height,
                        const ImageDisplayCacheOptions& options);

#if defined(FREEINK_DEVICE_METALIO_EINK4_PLUS) && FREEINK_DEVICE_METALIO_EINK4_PLUS
  /** Native Metalio 4bpp image cache. The payload stores two 4-bit gray levels per byte. */
  static bool hasGray16(GfxRenderer& renderer, const std::string& sourcePath, int x, int y,
                        int width, int height, const ImageDisplayCacheOptions& options);
  static bool renderGray16IfAvailable(GfxRenderer& renderer, const std::string& sourcePath, int x, int y,
                                      int width, int height, const ImageDisplayCacheOptions& options,
                                      bool fast = false, bool compose = false);
  static bool storeGray16(GfxRenderer& renderer, const std::string& sourcePath, int x, int y, int width, int height,
                          const ImageDisplayCacheOptions& options, const uint8_t* levels);
#endif

 private:
  static std::string pathFor(GfxRenderer& renderer, const std::string& sourcePath, int x, int y, int width, int height,
                             const ImageDisplayCacheOptions& options);
  static std::string legacyPathFor(GfxRenderer& renderer, const std::string& sourcePath, int x, int y, int width,
                                   int height, const ImageDisplayCacheOptions& options);
  static std::string pathForCombined(GfxRenderer& renderer, const std::string& sourcePath, int x, int y, int width,
                                     int height, const ImageDisplayCacheOptions& options);
  static std::string legacyPathForCombined(GfxRenderer& renderer, const std::string& sourcePath, int x, int y,
                                           int width, int height, const ImageDisplayCacheOptions& options);
};
