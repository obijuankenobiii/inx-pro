/**
 * @file ImageDisplayCache.cpp
 * @brief Definitions for ImageDisplayCache.
 */

#include "ImageDisplayCache.h"

#include <Arduino.h>
#include <SDCardManager.h>
#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>
#include <freertos/semphr.h>

#include <algorithm>
#include <array>
#include <cstdio>
#include <cstring>
#include <memory>
#include <new>

#include <esp_heap_caps.h>

#include "GfxRenderer.h"
#include "../../src/util/SdIoMutex.h"
#include "../../src/system/EpubPerf.h"

namespace {
constexpr uint32_t kMagic = 0x43445249;
constexpr uint16_t kVersion = 2;  // Full-detail progressive JPEG pixels.
constexpr uint32_t kCombinedMagic = 0x32435249;
#if defined(FREEINK_DEVICE_METALIO_EINK4_PLUS) && FREEINK_DEVICE_METALIO_EINK4_PLUS
constexpr uint32_t kGray16Magic = 0x34445249;
#endif
constexpr const char* kCacheDir = "/.system/cache";
constexpr size_t kIoBufferSize = 16384;
constexpr size_t kAsyncCacheQueueLength = 24;
constexpr size_t kRamCacheSlots = 64;
constexpr size_t kRamCacheByteBudget = 512 * 1024;
constexpr uint8_t kWidgetCacheContentVersion = 4;

#if defined(FREEINK_DEVICE_METALIO_EINK4_PLUS) && FREEINK_DEVICE_METALIO_EINK4_PLUS



constexpr bool kPreferRamDisplayCache = true;
#else
constexpr bool kPreferRamDisplayCache = false;
#endif



constexpr size_t kSourceSizeCacheSlots = 64;

std::string bookMetadataFolder(const std::string& sourcePath) {
  constexpr const char* kMetadataRoots[] = {"/.metadata/epub/", "/.metadata/xtc/", "/.metadata/pdf/"};
  for (const char* root : kMetadataRoots) {
    const size_t rootStart = sourcePath.find(root);
    if (rootStart == std::string::npos) continue;
    const size_t bookStart = rootStart + strlen(root);
    const size_t bookEnd = sourcePath.find('/', bookStart);
    if (bookEnd == std::string::npos || bookEnd == bookStart) continue;
    return sourcePath.substr(0, bookEnd);
  }
  return "";
}

std::string fixedBookCachePath(const std::string& sourcePath, const ImageDisplayCacheOptions& options,
                               const bool combined) {
  if (options.cacheNamespace != ImageDisplayCacheNamespace::Library ||
      options.roundedOutside != BitmapRender::RoundedOutside::None || options.cacheVariant != 0) {
    return "";
  }

  const std::string folder = bookMetadataFolder(sourcePath);
  if (folder.empty()) return "";

  const char* stem = options.cacheNamespace == ImageDisplayCacheNamespace::Library ? "library" : "widgets";
  char filename[40];
  if (combined) {
    snprintf(filename, sizeof(filename), "%s-%s.idrc2", stem, options.quality ? "gray2" : "gray");
    return folder + "/" + filename;
  }

  if (options.mode == ImageRenderMode::TwoBit) {
    const bool msb = options.renderPlane == static_cast<uint8_t>(GfxRenderer::GRAYSCALE_MSB) ||
                     options.renderPlane == static_cast<uint8_t>(GfxRenderer::GRAY2_MSB);
    snprintf(filename, sizeof(filename), "%s-%s-%s.idrc", stem, options.quality ? "gray2" : "gray",
             msb ? "msb" : "lsb");
  } else {
    snprintf(filename, sizeof(filename), "%s.idrc", stem);
  }
  return folder + "/" + filename;
}

struct CacheHeader {
  uint32_t magic;
  uint16_t version;
  uint16_t headerSize;
  uint16_t width;
  uint16_t height;
  uint16_t rowBytes;
  uint16_t reserved;
};

struct CombinedCacheHeader {
  uint32_t magic;
  uint16_t version;
  uint16_t headerSize;
  uint16_t width;
  uint16_t height;
  uint16_t rowBytes;
  uint16_t reserved;
};

struct VisibleRect {
  int x = 0;
  int y = 0;
  int width = 0;
  int height = 0;
  int sourceOffsetX = 0;
  int sourceOffsetY = 0;
};

uint32_t fnv1aAdd(uint32_t hash, uint8_t byte);
uint32_t fnv1aAddUint32(uint32_t hash, uint32_t value);

uint32_t fixedWidgetCacheKey(const std::string& sourcePath, const int width, const int height,
                             const VisibleRect& visible, const ImageDisplayCacheOptions& options,
                             const bool combined) {




  uint32_t hash = 2166136261u;
  for (const char c : sourcePath) hash = fnv1aAdd(hash, static_cast<uint8_t>(c));
  hash = fnv1aAddUint32(hash, static_cast<uint32_t>(width));
  hash = fnv1aAddUint32(hash, static_cast<uint32_t>(height));
  hash = fnv1aAddUint32(hash, static_cast<uint32_t>(visible.sourceOffsetX));
  hash = fnv1aAddUint32(hash, static_cast<uint32_t>(visible.sourceOffsetY));
  hash = fnv1aAddUint32(hash, static_cast<uint32_t>(visible.width));
  hash = fnv1aAddUint32(hash, static_cast<uint32_t>(visible.height));
  hash = fnv1aAdd(hash, options.cropToFill ? 1 : 0);
  hash = fnv1aAdd(hash, options.cropAnchor);
  hash = fnv1aAdd(hash, options.cropAnchorY);
  hash = fnv1aAdd(hash, static_cast<uint8_t>(options.mode));
  hash = fnv1aAdd(hash, options.renderPlane);
  hash = fnv1aAdd(hash, static_cast<uint8_t>(options.roundedOutside));
  hash = fnv1aAdd(hash, options.cacheVariant);
  hash = fnv1aAdd(hash, options.quality ? 1 : 0);
  hash = fnv1aAdd(hash, combined ? 1 : 0);
  hash = fnv1aAdd(hash, kWidgetCacheContentVersion);
  return hash;
}

std::string fixedWidgetCachePath(const std::string& sourcePath, const int width, const int height,
                                 const VisibleRect& visible, const ImageDisplayCacheOptions& options,
                                 const bool combined) {
  if (options.cacheNamespace != ImageDisplayCacheNamespace::Widgets || sourcePath.empty()) return "";
  const std::string folder = bookMetadataFolder(sourcePath);
  if (folder.empty()) return "";

  const uint32_t key = fixedWidgetCacheKey(sourcePath, width, height, visible, options, combined);
  char filename[32];
  snprintf(filename, sizeof(filename), "widget-%08lx.%s", static_cast<unsigned long>(key),
           combined ? "irdc2" : "irdc");
  return folder + "/" + filename;
}

bool isWidgetCachePath(const std::string& cachePath) {
  if (cachePath.find("/.system/cache/widgets/") != std::string::npos) return true;
  const size_t slash = cachePath.find_last_of('/');
  if (slash == std::string::npos) return false;
  const std::string filename = cachePath.substr(slash + 1);
  return filename.compare(0, 7, "widget-") == 0 &&
         (filename.find(".irdc") != std::string::npos);
}

struct AsyncCacheJob {
  std::string cachePath;
  uint32_t generation = 0;
  uint16_t width = 0;
  uint16_t height = 0;
  uint16_t rowBytes = 0;
  uint8_t* rows = nullptr;
  bool quality = false;
};

struct RamCacheEntry {
  std::string path;
  std::array<std::string, 4> lookupPaths{};
  uint8_t nextLookupPath = 0;
  uint16_t width = 0;
  uint16_t height = 0;
  uint16_t rowBytes = 0;
  uint8_t* rows = nullptr;
  size_t bytes = 0;
  uint32_t usedAt = 0;
};

bool matchesRamCachePath(const RamCacheEntry& entry, const std::string& path) {
  if (path.empty()) return false;
  return entry.path == path ||
         std::find(entry.lookupPaths.begin(), entry.lookupPaths.end(), path) != entry.lookupPaths.end();
}

struct SourceSizeCacheEntry {
  std::string path;
  uint32_t size = 0;
  uint32_t readAt = 0;
};

struct CombinedCaptureState {
  uint8_t* lsbRows = nullptr;
  uint8_t* msbRows = nullptr;
  int width = 0;
  int height = 0;
  int rowBytes = 0;
  bool haveLsb = false;
  bool haveMsb = false;
};
CombinedCaptureState gCombinedCapture;

void resetCombinedCapture() {
  if (gCombinedCapture.lsbRows) heap_caps_free(gCombinedCapture.lsbRows);
  if (gCombinedCapture.msbRows) heap_caps_free(gCombinedCapture.msbRows);
  gCombinedCapture = CombinedCaptureState{};
}

struct CacheState {
  std::array<RamCacheEntry, kRamCacheSlots> ramCache{};
  std::array<SourceSizeCacheEntry, kSourceSizeCacheSlots> sourceSizeCache{};
  SemaphoreHandle_t ramCacheMutex = nullptr;
  size_t ramCacheBytes = 0;
  uint32_t ramCacheClock = 0;
};

QueueHandle_t gAsyncCacheQueue = nullptr;
SemaphoreHandle_t gAsyncCacheInitMutex = nullptr;
CacheState* gCacheState = nullptr;
uint32_t gCacheGeneration = 0;

CacheState* cacheState() {
  if (gCacheState) {
    return gCacheState;
  }

  void* storage = heap_caps_malloc(sizeof(CacheState), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (!storage) {
    storage = heap_caps_malloc(sizeof(CacheState), MALLOC_CAP_8BIT);
  }
  if (!storage) {
    return nullptr;
  }
  gCacheState = new (storage) CacheState();
  return gCacheState;
}

bool lockRamCache() {
  CacheState* state = cacheState();
  if (!state) {
    return false;
  }
  if (!state->ramCacheMutex) {
    state->ramCacheMutex = xSemaphoreCreateMutex();
  }
  return state->ramCacheMutex && xSemaphoreTake(state->ramCacheMutex, pdMS_TO_TICKS(1000)) == pdTRUE;
}

void unlockRamCache() {
  if (gCacheState && gCacheState->ramCacheMutex) {
    xSemaphoreGive(gCacheState->ramCacheMutex);
  }
}

uint32_t fnv1aAdd(uint32_t hash, const uint8_t byte) {
  hash ^= byte;
  return hash * 16777619u;
}

uint32_t fnv1aAddUint32(uint32_t hash, const uint32_t value) {
  hash = fnv1aAdd(hash, static_cast<uint8_t>(value & 0xFF));
  hash = fnv1aAdd(hash, static_cast<uint8_t>((value >> 8) & 0xFF));
  hash = fnv1aAdd(hash, static_cast<uint8_t>((value >> 16) & 0xFF));
  return fnv1aAdd(hash, static_cast<uint8_t>((value >> 24) & 0xFF));
}

uint32_t sourceSize(const std::string& path) {
  SourceSizeCacheEntry* target = nullptr;
  CacheState* state = cacheState();
  if (state) {
    for (SourceSizeCacheEntry& entry : state->sourceSizeCache) {
      if (entry.path == path) {
        return entry.size;
      }
      if (!target && entry.path.empty()) {
        target = &entry;
      }
    }
    if (!target) {
      target = &*std::min_element(state->sourceSizeCache.begin(), state->sourceSizeCache.end(),
                                  [](const SourceSizeCacheEntry& a, const SourceSizeCacheEntry& b) {
                                    return a.readAt < b.readAt;
                                  });
    }
  }

  FsFile file;
  if (!SdMan.openFileForRead("IDC", path, file)) {
    if (target) {
      target->path = path;
      target->size = 0;
      target->readAt = millis();
    }
    return 0;
  }
  const uint32_t size = static_cast<uint32_t>(file.size());
  file.close();
  if (target) {
    target->path = path;
    target->size = size;
    target->readAt = millis();
  }
  return size;
}

uint8_t* allocateCacheRows(const size_t bytes) {
  if (auto* psram = static_cast<uint8_t*>(heap_caps_malloc(bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT))) {
    return psram;
  }
  return static_cast<uint8_t*>(heap_caps_malloc(bytes, MALLOC_CAP_8BIT));
}

void freeCacheRows(uint8_t* rows) {
  heap_caps_free(rows);
}

bool packedRowsAllInk(const uint8_t* rows, const int width, const int height, const int rowBytes) {
  if (!rows || width <= 0 || height <= 0 || rowBytes <= 0) {
    return false;
  }
  for (int row = 0; row < height; ++row) {
    const uint8_t* rowData = rows + static_cast<size_t>(row) * rowBytes;
    for (int col = 0; col < width; ++col) {
      if ((rowData[col / 8] & (0x80 >> (col % 8))) == 0) {
        return false;
      }
    }
  }
  return true;
}

void clearRamEntry(CacheState& state, RamCacheEntry& entry) {
  if (entry.rows) {
    freeCacheRows(entry.rows);
  }
  state.ramCacheBytes -= std::min(state.ramCacheBytes, entry.bytes);
  entry = RamCacheEntry{};
}

void rememberRamCacheLookup(const std::string& storedPath, const std::string& requestedPath) {
  CacheState* state = cacheState();
  if (requestedPath.empty() || !state || !lockRamCache()) return;
  for (RamCacheEntry& entry : state->ramCache) {
    if (!entry.rows || !matchesRamCachePath(entry, storedPath)) continue;
    if (!matchesRamCachePath(entry, requestedPath)) {
      entry.lookupPaths[entry.nextLookupPath] = requestedPath;
      entry.nextLookupPath = (entry.nextLookupPath + 1) % entry.lookupPaths.size();
    }
    break;
  }
  unlockRamCache();
}

bool drawRamCache(GfxRenderer& renderer, const std::string& path, const VisibleRect& visible) {
  CacheState* state = cacheState();
  if (!state || !lockRamCache()) {
    return false;
  }

  RamCacheEntry* hit = nullptr;
  for (RamCacheEntry& entry : state->ramCache) {
    if (entry.rows && matchesRamCachePath(entry, path) && entry.width == visible.width &&
        entry.height == visible.height &&
        entry.rowBytes == static_cast<uint16_t>((visible.width + 7) / 8)) {
      hit = &entry;
      break;
    }
  }
  if (!hit) {
    unlockRamCache();
    return false;
  }

  if (packedRowsAllInk(hit->rows, visible.width, visible.height, hit->rowBytes)) {
    clearRamEntry(*state, *hit);
    unlockRamCache();
    return false;
  }

  hit->usedAt = ++state->ramCacheClock;
  for (int row = 0; row < visible.height; ++row) {
    renderer.drawPackedRow1bpp(visible.x, visible.y + row, visible.width,
                               hit->rows + static_cast<size_t>(row) * hit->rowBytes);
  }
  unlockRamCache();
  return true;
}

bool hasRamCache(const std::string& path) {
  CacheState* state = cacheState();
  if (!state || !lockRamCache()) {
    return false;
  }
  const bool found = std::any_of(state->ramCache.begin(), state->ramCache.end(), [&path](const RamCacheEntry& entry) {
    return entry.rows && matchesRamCachePath(entry, path);
  });
  unlockRamCache();
  return found;
}

void putRamCache(const std::string& path, const CacheHeader& header, const uint8_t* rows) {
  if (path.empty() || !rows || header.width == 0 || header.height == 0 || header.rowBytes == 0) {
    return;
  }
  const size_t bytes = static_cast<size_t>(header.height) * header.rowBytes;
  CacheState* state = cacheState();
  if (!state || bytes > kRamCacheByteBudget || !lockRamCache()) {
    return;
  }

  RamCacheEntry* target = nullptr;
  for (RamCacheEntry& entry : state->ramCache) {
    if (entry.rows && matchesRamCachePath(entry, path)) {
      clearRamEntry(*state, entry);
      target = &entry;
      break;
    }
    if (!target && !entry.rows) {
      target = &entry;
    }
  }
  while (state->ramCacheBytes + bytes > kRamCacheByteBudget || !target) {
    RamCacheEntry* oldest = nullptr;
    for (RamCacheEntry& entry : state->ramCache) {
      if (entry.rows && (!oldest || entry.usedAt < oldest->usedAt)) {
        oldest = &entry;
      }
    }
    if (!oldest) {
      unlockRamCache();
      return;
    }
    clearRamEntry(*state, *oldest);
    target = oldest;
  }

  uint8_t* copy = allocateCacheRows(bytes);
  if (copy) {
    memcpy(copy, rows, bytes);
    target->path = path;
    target->width = header.width;
    target->height = header.height;
    target->rowBytes = header.rowBytes;
    target->rows = copy;
    target->bytes = bytes;
    target->usedAt = ++state->ramCacheClock;
    state->ramCacheBytes += bytes;
  }
  unlockRamCache();
}

bool cachePathAvailable(const std::string& path) {
  return hasRamCache(path) || SdMan.exists(path.c_str());
}

uint32_t cacheHashFor(const std::string& sourcePath, const int width, const int height, const VisibleRect& visible,
                      const ImageDisplayCacheOptions& options, const bool includeSourceSize,
                      const bool includeWidgetVersion) {
  uint32_t hash = 2166136261u;
  for (const char c : sourcePath) {
    hash = fnv1aAdd(hash, static_cast<uint8_t>(c));
  }
  if (includeSourceSize) {
    hash = fnv1aAddUint32(hash, sourceSize(sourcePath));
  }
  hash = fnv1aAddUint32(hash, static_cast<uint32_t>(width));
  hash = fnv1aAddUint32(hash, static_cast<uint32_t>(height));
  hash = fnv1aAddUint32(hash, static_cast<uint32_t>(visible.sourceOffsetX));
  hash = fnv1aAddUint32(hash, static_cast<uint32_t>(visible.sourceOffsetY));
  hash = fnv1aAddUint32(hash, static_cast<uint32_t>(visible.width));
  hash = fnv1aAddUint32(hash, static_cast<uint32_t>(visible.height));
  hash = fnv1aAdd(hash, options.cropToFill ? 1 : 0);
  if (options.cropAnchor != 128) {
    hash = fnv1aAdd(hash, options.cropAnchor);
  }
  if (options.cropAnchorY != 128) {
    hash = fnv1aAdd(hash, options.cropAnchorY);
  }
  hash = fnv1aAdd(hash, static_cast<uint8_t>(options.mode));
  hash = fnv1aAdd(hash, options.renderPlane);
  hash = fnv1aAdd(hash, static_cast<uint8_t>(options.roundedOutside));
  hash = fnv1aAdd(hash, options.cacheVariant);
  hash = fnv1aAdd(hash, options.quality ? 1 : 0);
  if (includeWidgetVersion && options.cacheNamespace == ImageDisplayCacheNamespace::Widgets) {
    hash = fnv1aAdd(hash, kWidgetCacheContentVersion);
  }
  return hash;
}

uint32_t cacheHash(const std::string& sourcePath, const int width, const int height, const VisibleRect& visible,
                   const ImageDisplayCacheOptions& options) {
  return cacheHashFor(sourcePath, width, height, visible, options, false, false);
}

uint32_t legacyCacheHash(const std::string& sourcePath, const int width, const int height,
                         const VisibleRect& visible, const ImageDisplayCacheOptions& options) {
  return cacheHashFor(sourcePath, width, height, visible, options, true, true);
}

uint32_t cacheHashCombined(const std::string& sourcePath, const int width, const int height,
                           const VisibleRect& visible, const ImageDisplayCacheOptions& options) {
  uint32_t hash = 2166136261u;
  for (const char c : sourcePath) {
    hash = fnv1aAdd(hash, static_cast<uint8_t>(c));
  }
  hash = fnv1aAddUint32(hash, sourceSize(sourcePath));
  hash = fnv1aAddUint32(hash, static_cast<uint32_t>(width));
  hash = fnv1aAddUint32(hash, static_cast<uint32_t>(height));
  hash = fnv1aAddUint32(hash, static_cast<uint32_t>(visible.sourceOffsetX));
  hash = fnv1aAddUint32(hash, static_cast<uint32_t>(visible.sourceOffsetY));
  hash = fnv1aAddUint32(hash, static_cast<uint32_t>(visible.width));
  hash = fnv1aAddUint32(hash, static_cast<uint32_t>(visible.height));
  hash = fnv1aAdd(hash, options.cropToFill ? 1 : 0);
  if (options.cropAnchor != 128) {
    hash = fnv1aAdd(hash, options.cropAnchor);
  }
  if (options.cropAnchorY != 128) {
    hash = fnv1aAdd(hash, options.cropAnchorY);
  }
  hash = fnv1aAdd(hash, static_cast<uint8_t>(options.mode));
  hash = fnv1aAdd(hash, options.renderPlane);
  hash = fnv1aAdd(hash, static_cast<uint8_t>(options.roundedOutside));
  hash = fnv1aAdd(hash, options.cacheVariant);
  hash = fnv1aAdd(hash, options.quality ? 1 : 0);
  return hash;
}

bool ensureCacheDir(const std::string& path) {
  const size_t slash = path.find_last_of('/');
  if (slash == std::string::npos) {
    return false;
  }
  const std::string dir = path.substr(0, slash);
  if (dir.empty() || dir == "/") {
    return true;
  }

  auto isDirectory = [](const std::string& p) {
    if (!SdMan.exists(p.c_str())) {
      return false;
    }
    FsFile file = SdMan.open(p.c_str());
    const bool ok = file && file.isDirectory();
    file.close();
    return ok;
  };

  if (isDirectory(dir)) {
    return true;
  }

  size_t pos = 1;
  while (pos < dir.length()) {
    const size_t next = dir.find('/', pos);
    const std::string segment = dir.substr(0, next == std::string::npos ? dir.length() : next);
    if (!segment.empty() && segment != "/" && !isDirectory(segment)) {
      if (!SdMan.mkdir(segment.c_str()) && !isDirectory(segment)) {
        INX_SERIAL.printf("[%lu] [IDC] Failed to create cache dir segment: %s\n", millis(), segment.c_str());
        return false;
      }
      vTaskDelay(pdMS_TO_TICKS(1));
    }
    if (next == std::string::npos) {
      break;
    }
    pos = next + 1;
  }

  if (!isDirectory(dir)) {
    INX_SERIAL.printf("[%lu] [IDC] Cache dir missing after mkdir: %s\n", millis(), dir.c_str());
    return false;
  }
  return true;
}

bool writePackedCacheFile(const AsyncCacheJob& job) {
  SdIoMutex::Lock ioLock;
  if (job.generation != gCacheGeneration || job.cachePath.empty() || !job.rows || job.width == 0 || job.height == 0 ||
      job.rowBytes == 0) {
    return false;
  }
  if (!ensureCacheDir(job.cachePath)) {
    return false;
  }

  const std::string tempPath = job.cachePath + ".tmp";
  FsFile file;
  if (!SdMan.openFileForWrite("IDC", tempPath, file)) {
    if (job.quality) {
      INX_SERIAL.printf("[%lu] [IDC-Q] async store open failed path=%s\n", millis(), tempPath.c_str());
    }
    return false;
  }

  const CacheHeader header = {.magic = kMagic,
                              .version = kVersion,
                              .headerSize = sizeof(CacheHeader),
                              .width = job.width,
                              .height = job.height,
                              .rowBytes = job.rowBytes,
                              .reserved = 0};
  if (file.write(&header, sizeof(header)) != sizeof(header)) {
    file.close();
    SdMan.remove(tempPath.c_str());
    return false;
  }
  vTaskDelay(pdMS_TO_TICKS(1));

  const size_t totalBytes = static_cast<size_t>(job.height) * job.rowBytes;
  size_t offset = 0;
  while (offset < totalBytes) {
    const size_t chunk = std::min(kIoBufferSize, totalBytes - offset);
    if (file.write(job.rows + offset, chunk) != chunk) {
      file.close();
      SdMan.remove(tempPath.c_str());
      return false;
    }
    offset += chunk;
    yield();
  }
  file.close();
  SdMan.remove(job.cachePath.c_str());
  if (!SdMan.rename(tempPath.c_str(), job.cachePath.c_str())) {
    SdMan.remove(tempPath.c_str());
    return false;
  }
  return true;
}

bool ensureDeferredCacheQueue() {
  if (gAsyncCacheQueue) {
    return true;
  }
  if (!gAsyncCacheInitMutex) {
    gAsyncCacheInitMutex = xSemaphoreCreateMutex();
  }
  if (!gAsyncCacheInitMutex || xSemaphoreTake(gAsyncCacheInitMutex, pdMS_TO_TICKS(1000)) != pdTRUE) {
    return false;
  }

  bool ready = gAsyncCacheQueue != nullptr;
  if (!ready) {
    if (!gAsyncCacheQueue) {
      gAsyncCacheQueue = xQueueCreate(kAsyncCacheQueueLength, sizeof(AsyncCacheJob*));
    }
    ready = gAsyncCacheQueue != nullptr;
  }
  xSemaphoreGive(gAsyncCacheInitMutex);
  return ready;
}

bool visibleBounds(GfxRenderer& renderer, const int x, const int y, const int width, const int height,
                   VisibleRect& out) {
  if (width <= 0 || height <= 0) {
    return false;
  }
  const int screenW = renderer.getScreenWidth();
  const int screenH = renderer.getFullScreenHeight();
  const int x1 = std::max(0, x);
  const int y1 = std::max(0, y);
  const int x2 = std::min(screenW, x + width);
  const int y2 = std::min(screenH, y + height);
  if (x2 <= x1 || y2 <= y1) {
    return false;
  }
  out.x = x1;
  out.y = y1;
  out.width = x2 - x1;
  out.height = y2 - y1;
  out.sourceOffsetX = x1 - x;
  out.sourceOffsetY = y1 - y;
  return true;
}

const char* planeName(const ImageDisplayCacheOptions& options) {
  switch (static_cast<GfxRenderer::RenderMode>(options.renderPlane)) {
    case GfxRenderer::GRAYSCALE_LSB:
      return "GRAYSCALE_LSB";
    case GfxRenderer::GRAYSCALE_MSB:
      return "GRAYSCALE_MSB";
    case GfxRenderer::GRAY2_LSB:
      return "GRAY2_LSB";
    case GfxRenderer::GRAY2_MSB:
      return "GRAY2_MSB";
    case GfxRenderer::BW:
    default:
      return "BW";
  }
}

bool loadSdCacheIntoRam(const std::string& cachePath, const VisibleRect& visible,
                        const ImageDisplayCacheOptions& options) {
  if (!SdMan.exists(cachePath.c_str())) {
    return false;
  }

  FsFile file;
  if (!SdMan.openFileForRead("IDC", cachePath, file)) {
    if (options.quality) {
      INX_SERIAL.printf("[%lu] [IDC-Q] cache open failed plane=%s path=%s\n", millis(), planeName(options),
                        cachePath.c_str());
    }
    return false;
  }

  CacheHeader header;
  const bool headerOk = file.read(&header, sizeof(header)) == sizeof(header) && header.magic == kMagic &&
                        header.version == kVersion && header.headerSize == sizeof(CacheHeader) &&
                        header.width == visible.width && header.height == visible.height &&
                        header.rowBytes == static_cast<uint16_t>((visible.width + 7) / 8);
  if (!headerOk) {
    if (options.quality) {
      INX_SERIAL.printf(
          "[%lu] [IDC-Q] cache header invalid plane=%s path=%s magic=%08lx ver=%u header=%u wh=%ux%u row=%u "
          "expected=%dx%d/%d\n",
          millis(), planeName(options), cachePath.c_str(), static_cast<unsigned long>(header.magic), header.version,
          header.headerSize, header.width, header.height, header.rowBytes, visible.width, visible.height,
          (visible.width + 7) / 8);
    }
    file.close();
    return false;
  }

  const size_t dataBytes = static_cast<size_t>(visible.height) * header.rowBytes;
  const uint64_t expectedFileSize = sizeof(CacheHeader) + static_cast<uint64_t>(dataBytes);
  if (static_cast<uint64_t>(file.size()) != expectedFileSize) {
    if (options.quality) {
      INX_SERIAL.printf("[%lu] [IDC-Q] cache size invalid plane=%s path=%s got=%lu expected=%lu\n", millis(),
                        planeName(options), cachePath.c_str(), static_cast<unsigned long>(file.size()),
                        static_cast<unsigned long>(expectedFileSize));
    }
    file.close();
    SdMan.remove(cachePath.c_str());
    return false;
  }

  std::unique_ptr<uint8_t, decltype(&freeCacheRows)> rows(allocateCacheRows(dataBytes), freeCacheRows);
  if (!rows) {
    file.close();
    return false;
  }

  size_t offset = 0;
  while (offset < dataBytes) {
    const size_t chunk = std::min(kIoBufferSize, dataBytes - offset);
    if (file.read(rows.get() + offset, chunk) != chunk) {
      if (options.quality) {
        INX_SERIAL.printf("[%lu] [IDC-Q] cache read failed plane=%s path=%s offset=%lu/%lu\n", millis(),
                          planeName(options), cachePath.c_str(), static_cast<unsigned long>(offset),
                          static_cast<unsigned long>(dataBytes));
      }
      file.close();
      SdMan.remove(cachePath.c_str());
      return false;
    }
    offset += chunk;
  }
  file.close();
  if (packedRowsAllInk(rows.get(), visible.width, visible.height, header.rowBytes)) {
    SdMan.remove(cachePath.c_str());
    return false;
  }
  putRamCache(cachePath, header, rows.get());
  return hasRamCache(cachePath);
}

bool loadNamedCacheIntoRam(const std::string& cachePath, VisibleRect* visible,
                           const ImageDisplayCacheOptions& options) {
  if (!visible || !SdMan.exists(cachePath.c_str())) return false;

  FsFile file;
  if (!SdMan.openFileForRead("IDC", cachePath, file)) return false;

  CacheHeader header;
  const bool headerOk = file.read(&header, sizeof(header)) == sizeof(header) && header.magic == kMagic &&
                        header.version == kVersion && header.headerSize == sizeof(CacheHeader) && header.width > 0 &&
                        header.height > 0 && header.rowBytes == static_cast<uint16_t>((header.width + 7) / 8);
  const size_t dataBytes = headerOk ? static_cast<size_t>(header.height) * header.rowBytes : 0;
  const uint64_t expectedFileSize = sizeof(CacheHeader) + static_cast<uint64_t>(dataBytes);
  if (!headerOk || static_cast<uint64_t>(file.size()) != expectedFileSize) {
    file.close();
    return false;
  }

  std::unique_ptr<uint8_t, decltype(&freeCacheRows)> rows(allocateCacheRows(dataBytes), freeCacheRows);
  if (!rows) {
    file.close();
    return false;
  }
  size_t offset = 0;
  while (offset < dataBytes) {
    const size_t chunk = std::min(kIoBufferSize, dataBytes - offset);
    if (file.read(rows.get() + offset, chunk) != chunk) {
      file.close();
      return false;
    }
    offset += chunk;
  }
  file.close();
  if (packedRowsAllInk(rows.get(), header.width, header.height, header.rowBytes)) return false;

  putRamCache(cachePath, header, rows.get());
  if (!hasRamCache(cachePath)) return false;
  *visible = VisibleRect{0, 0, header.width, header.height, 0, 0};
  (void)options;
  return true;
}

bool copyRamCacheRows(const std::string& cachePath, const VisibleRect& visible, uint8_t** outRows) {
  if (!outRows) return false;
  *outRows = nullptr;
  CacheState* state = cacheState();
  if (!state || !lockRamCache()) return false;

  RamCacheEntry* hit = nullptr;
  for (RamCacheEntry& entry : state->ramCache) {
    if (entry.rows && matchesRamCachePath(entry, cachePath) && entry.width == visible.width &&
        entry.height == visible.height &&
        entry.rowBytes == static_cast<uint16_t>((visible.width + 7) / 8)) {
      hit = &entry;
      break;
    }
  }
  if (!hit || packedRowsAllInk(hit->rows, visible.width, visible.height, hit->rowBytes)) {
    unlockRamCache();
    return false;
  }

  const size_t bytes = static_cast<size_t>(visible.height) * hit->rowBytes;
  uint8_t* rows = allocateCacheRows(bytes);
  if (rows) {
    memcpy(rows, hit->rows, bytes);
    hit->usedAt = ++state->ramCacheClock;
    *outRows = rows;
  }
  unlockRamCache();
  return rows != nullptr;
}

bool renderSdCacheDirect(GfxRenderer& renderer, const std::string& cachePath, const VisibleRect& visible) {
  if (!SdMan.exists(cachePath.c_str())) {
    return false;
  }

  FsFile file;
  if (!SdMan.openFileForRead("IDC", cachePath, file)) {
    return false;
  }

  CacheHeader header;
  const bool headerOk = file.read(&header, sizeof(header)) == sizeof(header) && header.magic == kMagic &&
                        header.version == kVersion && header.headerSize == sizeof(CacheHeader) &&
                        header.width == visible.width && header.height == visible.height &&
                        header.rowBytes == static_cast<uint16_t>((visible.width + 7) / 8);
  const uint64_t expectedFileSize = sizeof(CacheHeader) +
                                    static_cast<uint64_t>(visible.height) * header.rowBytes;
  if (!headerOk || static_cast<uint64_t>(file.size()) != expectedFileSize) {
    file.close();
    return false;
  }

  std::unique_ptr<uint8_t[]> row(new (std::nothrow) uint8_t[header.rowBytes]);
  if (!row) {
    file.close();
    return false;
  }

  bool allInk = true;
  for (int y = 0; y < visible.height; ++y) {
    if (file.read(row.get(), header.rowBytes) != header.rowBytes) {
      file.close();
      return false;
    }
    for (int x = 0; x < visible.width; ++x) {
      if ((row[x / 8] & (0x80 >> (x % 8))) == 0) {
        allInk = false;
        break;
      }
    }
    renderer.drawPackedRow1bpp(visible.x, visible.y + y, visible.width, row.get());
  }
  file.close();
  return !allInk;
}

#if defined(FREEINK_DEVICE_METALIO_EINK4_PLUS) && FREEINK_DEVICE_METALIO_EINK4_PLUS
std::string gray16CachePath(GfxRenderer& renderer, const std::string& sourcePath, const int x, const int y,
                            const int width, const int height, const ImageDisplayCacheOptions& options) {
  VisibleRect visible;
  if (!visibleBounds(renderer, x, y, width, height, visible)) return "";




  uint32_t hash = cacheHashFor(sourcePath, width, height, visible, options, true, false);
  hash = fnv1aAdd(hash, 0x35);

  char name[48];
  const char* group = options.cacheNamespace == ImageDisplayCacheNamespace::Library
                          ? "library"
                          : options.cacheNamespace == ImageDisplayCacheNamespace::Widgets ? "widgets" : "book";
  if (options.cacheNamespace == ImageDisplayCacheNamespace::Default) {
    snprintf(name, sizeof(name), "/%02lx/%08lx.irdc4", static_cast<unsigned long>((hash >> 24) & 0xFF),
             static_cast<unsigned long>(hash));
    return std::string(kCacheDir) + name;
  }
  snprintf(name, sizeof(name), "/%s/%02lx/%08lx.irdc4", group,
           static_cast<unsigned long>((hash >> 24) & 0xFF), static_cast<unsigned long>(hash));
  return std::string(kCacheDir) + name;
}
#endif

}

std::string ImageDisplayCache::pathFor(GfxRenderer& renderer, const std::string& sourcePath, const int x, const int y,
                                       const int width, const int height, const ImageDisplayCacheOptions& options) {
  VisibleRect visible;
  if (!visibleBounds(renderer, x, y, width, height, visible)) {
    return "";
  }
  const std::string fixedPath = fixedBookCachePath(sourcePath, options, false);
  if (!fixedPath.empty()) {
    return fixedPath;
  }
  const std::string fixedWidgetPath = fixedWidgetCachePath(sourcePath, width, height, visible, options, false);
  if (!fixedWidgetPath.empty()) {
    return fixedWidgetPath;
  }
  const uint32_t hash = cacheHash(sourcePath, width, height, visible, options);
  char name[48];
  const char* group = options.cacheNamespace == ImageDisplayCacheNamespace::Library
                          ? "library"
                          : options.cacheNamespace == ImageDisplayCacheNamespace::Widgets ? "widgets" : "book";
  if (options.cacheNamespace == ImageDisplayCacheNamespace::Default) {
    snprintf(name, sizeof(name), "/%02lx/%08lx.irdc", static_cast<unsigned long>((hash >> 24) & 0xFF),
             static_cast<unsigned long>(hash));
    return std::string(kCacheDir) + name;
  }
  snprintf(name, sizeof(name), "/%s/%02lx/%08lx.irdc", group, static_cast<unsigned long>((hash >> 24) & 0xFF),
           static_cast<unsigned long>(hash));
  return std::string(kCacheDir) + name;
}

std::string ImageDisplayCache::legacyPathFor(GfxRenderer& renderer, const std::string& sourcePath, const int x,
                                             const int y, const int width, const int height,
                                             const ImageDisplayCacheOptions& options) {
  if (!fixedBookCachePath(sourcePath, options, false).empty()) {
    return "";
  }
  if (options.roundedOutside != BitmapRender::RoundedOutside::None && options.cacheVariant == 0) {
    ImageDisplayCacheOptions unroundedOptions = options;
    unroundedOptions.roundedOutside = BitmapRender::RoundedOutside::None;
    const std::string fixedPath = fixedBookCachePath(sourcePath, unroundedOptions, false);
    if (!fixedPath.empty()) return fixedPath;
  }
  VisibleRect visible;
  if (!visibleBounds(renderer, x, y, width, height, visible)) {
    return "";
  }
  if (options.roundedOutside != BitmapRender::RoundedOutside::None && options.cacheVariant == 0) {
    ImageDisplayCacheOptions unroundedOptions = options;
    unroundedOptions.roundedOutside = BitmapRender::RoundedOutside::None;
    const std::string fixedWidgetPath =
        fixedWidgetCachePath(sourcePath, width, height, visible, unroundedOptions, false);
    if (!fixedWidgetPath.empty() && cachePathAvailable(fixedWidgetPath)) return fixedWidgetPath;
  }
  const uint32_t hash = legacyCacheHash(sourcePath, width, height, visible, options);
  char name[48];
  snprintf(name, sizeof(name), "/%02lx/%08lx.irdc", static_cast<unsigned long>((hash >> 24) & 0xFF),
           static_cast<unsigned long>(hash));
  return std::string(kCacheDir) + name;
}

std::string ImageDisplayCache::pathForCombined(GfxRenderer& renderer, const std::string& sourcePath, const int x,
                                               const int y, const int width, const int height,
                                               const ImageDisplayCacheOptions& options) {
  VisibleRect visible;
  if (!visibleBounds(renderer, x, y, width, height, visible)) {
    return "";
  }
  const std::string fixedPath = fixedBookCachePath(sourcePath, options, true);
  if (!fixedPath.empty()) {
    return fixedPath;
  }
  const std::string fixedWidgetPath = fixedWidgetCachePath(sourcePath, width, height, visible, options, true);
  if (!fixedWidgetPath.empty()) {
    return fixedWidgetPath;
  }
  const uint32_t hash = cacheHashCombined(sourcePath, width, height, visible, options);
  char name[48];
  const char* group = options.cacheNamespace == ImageDisplayCacheNamespace::Library
                          ? "library"
                          : options.cacheNamespace == ImageDisplayCacheNamespace::Widgets ? "widgets" : "book";
  if (options.cacheNamespace == ImageDisplayCacheNamespace::Default) {
    snprintf(name, sizeof(name), "/%02lx/%08lx.irdc2", static_cast<unsigned long>((hash >> 24) & 0xFF),
             static_cast<unsigned long>(hash));
    return std::string(kCacheDir) + name;
  }
  snprintf(name, sizeof(name), "/%s/%02lx/%08lx.irdc2", group, static_cast<unsigned long>((hash >> 24) & 0xFF),
           static_cast<unsigned long>(hash));
  return std::string(kCacheDir) + name;
}

std::string ImageDisplayCache::legacyPathForCombined(GfxRenderer& renderer, const std::string& sourcePath, const int x,
                                                     const int y, const int width, const int height,
                                                     const ImageDisplayCacheOptions& options) {
  if (!fixedBookCachePath(sourcePath, options, true).empty()) {
    return "";
  }
  if (options.roundedOutside != BitmapRender::RoundedOutside::None && options.cacheVariant == 0) {
    ImageDisplayCacheOptions unroundedOptions = options;
    unroundedOptions.roundedOutside = BitmapRender::RoundedOutside::None;
    const std::string fixedPath = fixedBookCachePath(sourcePath, unroundedOptions, true);
    if (!fixedPath.empty()) return fixedPath;
  }
  VisibleRect visible;
  if (!visibleBounds(renderer, x, y, width, height, visible)) {
    return "";
  }
  if (options.roundedOutside != BitmapRender::RoundedOutside::None && options.cacheVariant == 0) {
    ImageDisplayCacheOptions unroundedOptions = options;
    unroundedOptions.roundedOutside = BitmapRender::RoundedOutside::None;
    const std::string fixedWidgetPath =
        fixedWidgetCachePath(sourcePath, width, height, visible, unroundedOptions, true);
    if (!fixedWidgetPath.empty() && cachePathAvailable(fixedWidgetPath)) return fixedWidgetPath;
  }
  const uint32_t hash = cacheHashCombined(sourcePath, width, height, visible, options);
  char name[48];
  snprintf(name, sizeof(name), "/%02lx/%08lx.irdc2", static_cast<unsigned long>((hash >> 24) & 0xFF),
           static_cast<unsigned long>(hash));
  return std::string(kCacheDir) + name;
}

bool ImageDisplayCache::renderIfAvailable(GfxRenderer& renderer, const std::string& sourcePath, const int x,
                                          const int y, const int width, const int height,
                                          const ImageDisplayCacheOptions& options) {
  SdIoMutex::Lock ioLock;
  VisibleRect visible;
  if (!visibleBounds(renderer, x, y, width, height, visible)) {
    return false;
  }

  const std::string requestedPath = pathFor(renderer, sourcePath, x, y, width, height, options);
  if (requestedPath.empty()) {
    return false;
  }
  const unsigned long startedAt = micros();
  const bool traceWidgetCache = options.cacheNamespace == ImageDisplayCacheNamespace::Widgets;
  const auto reportWidgetCache = [&](const char* source, const std::string& cachePath) {
    if (traceWidgetCache) {
      INX_SERIAL.printf("[%lu] [IDC][WIDGETS] source=%s cache=%s elapsed=%luus\n", millis(), source,
                        cachePath.c_str(), micros() - startedAt);
    }
  };

  const auto renderAndApplyRoundedMask = [&]() {
    if (options.roundedOutside != BitmapRender::RoundedOutside::None) {
      renderer.bitmap.maskRoundedOutside(x, y, width, height, options.roundedOutside);
    }
    return true;
  };

  if (drawRamCache(renderer, requestedPath, visible)) {
    reportWidgetCache("ram", requestedPath);
    return renderAndApplyRoundedMask();
  }
  const bool preferRamCache =
      kPreferRamDisplayCache &&
      (options.cacheNamespace == ImageDisplayCacheNamespace::Library ||
       options.cacheNamespace == ImageDisplayCacheNamespace::Widgets);
  if (preferRamCache && loadSdCacheIntoRam(requestedPath, visible, options) &&
      drawRamCache(renderer, requestedPath, visible)) {
    reportWidgetCache("sd-to-ram", requestedPath);
    return renderAndApplyRoundedMask();
  }
  if (renderSdCacheDirect(renderer, requestedPath, visible)) {
    reportWidgetCache("sd", requestedPath);
    return renderAndApplyRoundedMask();
  }

  const std::string legacyPath = legacyPathFor(renderer, sourcePath, x, y, width, height, options);
  if (!legacyPath.empty() && legacyPath != requestedPath) {
    if (drawRamCache(renderer, legacyPath, visible)) {
      rememberRamCacheLookup(legacyPath, requestedPath);
      reportWidgetCache("legacy-ram", legacyPath);
      return renderAndApplyRoundedMask();
    }
    if (preferRamCache && loadSdCacheIntoRam(legacyPath, visible, options) &&
        drawRamCache(renderer, legacyPath, visible)) {
      rememberRamCacheLookup(legacyPath, requestedPath);
      reportWidgetCache("legacy-sd-to-ram", legacyPath);
      return renderAndApplyRoundedMask();
    }
    if (renderSdCacheDirect(renderer, legacyPath, visible)) {
      reportWidgetCache("legacy-sd", legacyPath);
      return renderAndApplyRoundedMask();
    }
  }
  return false;
}

bool ImageDisplayCache::renderNamedIfAvailable(GfxRenderer& renderer, const std::string& cachePath, const int x,
                                               const int y, const int width, const int height) {
  SdIoMutex::Lock ioLock;
  VisibleRect visible;
  if (cachePath.empty() || !visibleBounds(renderer, x, y, width, height, visible)) return false;
  if (drawRamCache(renderer, cachePath, visible)) return true;
  return renderSdCacheDirect(renderer, cachePath, visible);
}

bool ImageDisplayCache::preloadIfAvailable(GfxRenderer& renderer, const std::string& sourcePath, const int x,
                                           const int y, const int width, const int height,
                                           const ImageDisplayCacheOptions& options) {
  SdIoMutex::Lock ioLock;
  VisibleRect visible;
  if (!visibleBounds(renderer, x, y, width, height, visible)) {
    return false;
  }
  const std::string cachePath = pathFor(renderer, sourcePath, x, y, width, height, options);
  if (cachePath.empty() || hasRamCache(cachePath)) {
    return !cachePath.empty();
  }
  if (loadSdCacheIntoRam(cachePath, visible, options)) {
    return true;
  }
  const std::string legacyPath = legacyPathFor(renderer, sourcePath, x, y, width, height, options);
  if (legacyPath.empty()) {
    return false;
  }
  if (legacyPath == cachePath || hasRamCache(legacyPath)) {
    if (legacyPath != cachePath) rememberRamCacheLookup(legacyPath, cachePath);
    return legacyPath != cachePath;
  }
  if (!loadSdCacheIntoRam(legacyPath, visible, options)) return false;
  rememberRamCacheLookup(legacyPath, cachePath);
  return true;
}

bool ImageDisplayCache::renderResizedFromCache(GfxRenderer& renderer, const std::string& sourcePath,
                                               const std::string& targetPath, const int x, const int y,
                                               const int width, const int height,
                                               const ImageDisplayCacheOptions& sourceOptions,
                                               const ImageDisplayCacheOptions& targetOptions,
                                               const bool persistTargetCache) {
  if (sourcePath.empty() || targetPath.empty() || width <= 0 || height <= 0) return false;

  VisibleRect resizedSourceVisible;
  const bool rendered = [&]() {
    SdIoMutex::Lock ioLock;
  VisibleRect& sourceVisible = resizedSourceVisible;
  std::string loadedPath;
  const auto loadSourceCache = [&](const int sourceX, const int sourceY, const int sourceWidth,
                                   const int sourceHeight) {
    VisibleRect visible;
    if (!visibleBounds(renderer, sourceX, sourceY, sourceWidth, sourceHeight, visible)) return false;

    if (sourceOptions.cacheNamespace == ImageDisplayCacheNamespace::Book) {
      const size_t slash = sourcePath.find_last_of('/');
      if (slash != std::string::npos) {
        const std::string namedPath = sourcePath.substr(0, slash) + "/cover.idrc";
        VisibleRect namedVisible;
        if (loadNamedCacheIntoRam(namedPath, &namedVisible, sourceOptions)) {
          INX_SERIAL.printf("[%lu] [IDC][COVER] source-hit path=%s rect=%d,%d %dx%d\n", millis(), namedPath.c_str(),
                            namedVisible.x, namedVisible.y, namedVisible.width, namedVisible.height);
          sourceVisible = namedVisible;
          loadedPath = namedPath;
          return true;
        }
      }
      if (!bookMetadataFolder(sourcePath).empty()) {
        return false;
      }
    }

    const std::string requestedPath =
        pathFor(renderer, sourcePath, sourceX, sourceY, sourceWidth, sourceHeight, sourceOptions);
    if (requestedPath.empty()) return false;

    if (hasRamCache(requestedPath) || loadSdCacheIntoRam(requestedPath, visible, sourceOptions)) {
      sourceVisible = visible;
      loadedPath = requestedPath;
      return true;
    }

    const std::string legacyPath =
        legacyPathFor(renderer, sourcePath, sourceX, sourceY, sourceWidth, sourceHeight, sourceOptions);
    if (legacyPath.empty() || legacyPath == requestedPath ||
        (!hasRamCache(legacyPath) && !loadSdCacheIntoRam(legacyPath, visible, sourceOptions)))
      return false;
    sourceVisible = visible;
    loadedPath = legacyPath;
    return true;
  };

  const int screenWidth = renderer.getScreenWidth();
  const int screenHeight = renderer.getFullScreenHeight();
  constexpr int kBookCoverCachePadding = 20;
  const bool loadedInsetBookCache =
      sourceOptions.cacheNamespace == ImageDisplayCacheNamespace::Book && screenWidth > kBookCoverCachePadding * 2 &&
      screenHeight > kBookCoverCachePadding * 2 &&
      loadSourceCache(kBookCoverCachePadding, kBookCoverCachePadding, screenWidth - kBookCoverCachePadding * 2,
                      screenHeight - kBookCoverCachePadding * 2);
  if (!loadedInsetBookCache && !loadSourceCache(0, 0, screenWidth, screenHeight)) return false;

  uint8_t* sourceRows = nullptr;
  if (!copyRamCacheRows(loadedPath, sourceVisible, &sourceRows)) return false;

  VisibleRect targetVisible;
  if (!visibleBounds(renderer, x, y, width, height, targetVisible)) {
    freeCacheRows(sourceRows);
    return false;
  }

  const int sourceWidth = sourceVisible.width;
  const int sourceHeight = sourceVisible.height;
  int cropWidth = sourceWidth;
  int cropHeight = sourceHeight;
  int cropX = 0;
  int cropY = 0;
  if (targetOptions.cropToFill && sourceWidth > 0 && sourceHeight > 0) {
    const float sourceRatio = static_cast<float>(sourceWidth) / static_cast<float>(sourceHeight);
    const float targetRatio = static_cast<float>(width) / static_cast<float>(height);
    if (sourceRatio > targetRatio) {
      cropWidth = std::max(1, static_cast<int>(std::lround(sourceHeight * targetRatio)));
      cropX = std::max(0, static_cast<int>((sourceWidth - cropWidth) *
                                           std::clamp(static_cast<float>(targetOptions.cropAnchor) / 255.0f, 0.0f,
                                                      1.0f)));
    } else if (sourceRatio < targetRatio) {
      cropHeight = std::max(1, static_cast<int>(std::lround(sourceWidth / targetRatio)));
      cropY = std::max(0, static_cast<int>((sourceHeight - cropHeight) *
                                           std::clamp(static_cast<float>(targetOptions.cropAnchorY) / 255.0f, 0.0f,
                                                      1.0f)));
    }
  }

  const int sourceRowBytes = (sourceWidth + 7) / 8;
  const int targetRowBytes = (targetVisible.width + 7) / 8;
  std::unique_ptr<uint8_t[]> targetRow(new (std::nothrow) uint8_t[targetRowBytes]);
  if (!targetRow) {
    freeCacheRows(sourceRows);
    return false;
  }

  std::unique_ptr<int[]> errorRow(new (std::nothrow) int[static_cast<size_t>(width) + 2]());
  std::unique_ptr<int[]> nextErrorRow(new (std::nothrow) int[static_cast<size_t>(width) + 2]());
  if (!errorRow || !nextErrorRow) {
    freeCacheRows(sourceRows);
    return false;
  }




  for (int outputY = 0; outputY < height; ++outputY) {
    memset(targetRow.get(), 0, static_cast<size_t>(targetRowBytes));
    std::fill(nextErrorRow.get(), nextErrorRow.get() + width + 2, 0);
    for (int outputX = 0; outputX < width; ++outputX) {
      const int sourceX0 = cropX + (outputX * cropWidth) / width;
      const int sourceX1 = cropX + ((outputX + 1) * cropWidth + width - 1) / width;
      const int sourceY0 = cropY + (outputY * cropHeight) / height;
      const int sourceY1 = cropY + ((outputY + 1) * cropHeight + height - 1) / height;
      const int sampleX0 = std::clamp(sourceX0, cropX, cropX + cropWidth - 1);
      const int sampleX1 = std::clamp(std::max(sourceX1, sourceX0 + 1), sampleX0 + 1, cropX + cropWidth);
      const int sampleY0 = std::clamp(sourceY0, cropY, cropY + cropHeight - 1);
      const int sampleY1 = std::clamp(std::max(sourceY1, sourceY0 + 1), sampleY0 + 1, cropY + cropHeight);

      uint32_t ink = 0;
      uint32_t samples = 0;
      for (int sourceY = sampleY0; sourceY < sampleY1; ++sourceY) {
        for (int sourceX = sampleX0; sourceX < sampleX1; ++sourceX) {
          const uint8_t sourceByte = sourceRows[static_cast<size_t>(sourceY) * sourceRowBytes + sourceX / 8];
          ink += (sourceByte & (0x80 >> (sourceX % 8))) != 0 ? 1u : 0u;
          ++samples;
        }
      }
      const int coverage = samples == 0 ? 255 : static_cast<int>((ink * 255u) / samples);
      const int adjusted = std::clamp(coverage + errorRow[outputX + 1], 0, 255);
      const bool inkPixel = adjusted >= 128;
      const int quantized = inkPixel ? 255 : 0;
      const int error = adjusted - quantized;
      errorRow[outputX + 2] += (error * 7) / 16;
      nextErrorRow[outputX] += (error * 3) / 16;
      nextErrorRow[outputX + 1] += (error * 5) / 16;
      nextErrorRow[outputX + 2] += error / 16;

      if (outputX >= targetVisible.sourceOffsetX &&
          outputX < targetVisible.sourceOffsetX + targetVisible.width && inkPixel) {
        const int targetX = outputX - targetVisible.sourceOffsetX;
        targetRow[targetX / 8] |= static_cast<uint8_t>(0x80 >> (targetX % 8));
      }
    }
    if (outputY >= targetVisible.sourceOffsetY &&
        outputY < targetVisible.sourceOffsetY + targetVisible.height) {
      renderer.drawPackedRow1bpp(targetVisible.x, targetVisible.y + outputY - targetVisible.sourceOffsetY,
                                 targetVisible.width, targetRow.get());
    }
    std::swap(errorRow, nextErrorRow);
  }
  freeCacheRows(sourceRows);

  if (targetOptions.roundedOutside != BitmapRender::RoundedOutside::None) {
    renderer.bitmap.maskRoundedOutside(x, y, width, height, targetOptions.roundedOutside);
  }
    return true;
  }();
  if (!rendered) return false;
  if (persistTargetCache) {
    storeAsync(renderer, targetPath, x, y, width, height, targetOptions);
  }
  INX_SERIAL.printf("[%lu] [IDC][RESIZE] source=%s sourceRect=%d,%d %dx%d target=%s rect=%d,%d %dx%d\n", millis(),
                    sourcePath.c_str(), resizedSourceVisible.x, resizedSourceVisible.y, resizedSourceVisible.width,
                    resizedSourceVisible.height,
                    targetPath.c_str(), x, y, width, height);
  return true;
}

bool ImageDisplayCache::displayTwoBitIfAvailable(GfxRenderer& renderer, const std::string& sourcePath, const int x,
                                                 const int y, const int width, const int height,
                                                 const ImageDisplayCacheOptions& options, const bool quality,
                                                 const bool fastQuality) {
  SdIoMutex::Lock ioLock;
  const unsigned long hqStartedAt = millis();
  unsigned long hqCacheCheckMs = 0;
  unsigned long hqPrepareMs = 0;
  unsigned long hqLsbRenderMs = 0;
  unsigned long hqLsbCopyMs = 0;
  unsigned long hqMsbRenderMs = 0;
  unsigned long hqMsbCopyMs = 0;
  unsigned long hqDisplayMs = 0;
  unsigned long hqCleanupMs = 0;
  ImageDisplayCacheOptions lsbOptions = options;
  lsbOptions.mode = ImageRenderMode::TwoBit;
  lsbOptions.renderPlane = static_cast<uint8_t>(quality ? GfxRenderer::GRAY2_LSB : GfxRenderer::GRAYSCALE_LSB);
  lsbOptions.quality = quality;

  ImageDisplayCacheOptions msbOptions = options;
  msbOptions.mode = ImageRenderMode::TwoBit;
  msbOptions.renderPlane = static_cast<uint8_t>(quality ? GfxRenderer::GRAY2_MSB : GfxRenderer::GRAYSCALE_MSB);
  msbOptions.quality = quality;

  const std::string lsbPath = pathFor(renderer, sourcePath, x, y, width, height, lsbOptions);
  const std::string msbPath = pathFor(renderer, sourcePath, x, y, width, height, msbOptions);
  hqCacheCheckMs = millis() - hqStartedAt;
  if (lsbPath.empty() || msbPath.empty() || !cachePathAvailable(lsbPath) || !cachePathAvailable(msbPath)) {
    return false;
  }

  const bool useFastQuality = quality && fastQuality;
  const bool useWindow = quality && renderer.supportsWindowedQuality();
  const GfxRenderer::DisplayRegion window{x, y, width, height};

  if (quality) {
    if (useWindow) renderer.prepareQualityGrayscaleWindow(window);
    else renderer.prepareQualityGrayscale();
  }
  hqPrepareMs = millis() - hqStartedAt - hqCacheCheckMs;

  if (useWindow) renderer.clearRect(window, 0xFF);
  else renderer.clearScreen(quality ? 0xFF : 0x00);
  renderer.setRenderMode(quality ? GfxRenderer::GRAY2_LSB : GfxRenderer::GRAYSCALE_LSB);
  if (!renderIfAvailable(renderer, sourcePath, x, y, width, height, lsbOptions)) {
    renderer.setRenderMode(GfxRenderer::BW);
    return false;
  }
  hqLsbRenderMs = millis() - hqStartedAt - hqCacheCheckMs - hqPrepareMs;
  renderer.copyGrayscaleLsbBuffers();
  hqLsbCopyMs = millis() - hqStartedAt - hqCacheCheckMs - hqPrepareMs - hqLsbRenderMs;

  if (useWindow) renderer.clearRect(window, 0xFF);
  else renderer.clearScreen(quality ? 0xFF : 0x00);
  renderer.setRenderMode(quality ? GfxRenderer::GRAY2_MSB : GfxRenderer::GRAYSCALE_MSB);
  if (!renderIfAvailable(renderer, sourcePath, x, y, width, height, msbOptions)) {
    renderer.setRenderMode(GfxRenderer::BW);
    return false;
  }
  hqMsbRenderMs = millis() - hqStartedAt - hqCacheCheckMs - hqPrepareMs - hqLsbRenderMs - hqLsbCopyMs;
  renderer.copyGrayscaleMsbBuffers();
  hqMsbCopyMs = millis() - hqStartedAt - hqCacheCheckMs - hqPrepareMs - hqLsbRenderMs - hqLsbCopyMs - hqMsbRenderMs;

  if (useWindow) {
    renderer.displayGrayBufferWindow(window, true, useFastQuality);
  } else if (useFastQuality) {
    renderer.displayGrayBufferFastQuality();
  } else {
    renderer.displayGrayBuffer(quality);
  }
  hqDisplayMs = millis() - hqStartedAt - hqCacheCheckMs - hqPrepareMs - hqLsbRenderMs - hqLsbCopyMs - hqMsbRenderMs - hqMsbCopyMs;
  renderer.setRenderMode(GfxRenderer::BW);
  if (useWindow) renderer.syncWriteBufferFromActive();
  else renderer.clearScreen(0xFF);
  renderer.cleanupGrayscaleWithFrameBuffer();
  hqCleanupMs = millis() - hqStartedAt - hqCacheCheckMs - hqPrepareMs - hqLsbRenderMs - hqLsbCopyMs - hqMsbRenderMs - hqMsbCopyMs - hqDisplayMs;

  if (quality) {
    INX_SERIAL.printf(
        "[PICCO][HQ-TIMING] cached two-bit window=%d fast=%d cache=%lu ms prepare=%lu ms lsb_render=%lu ms lsb_copy=%lu ms msb_render=%lu ms msb_copy=%lu ms display=%lu ms cleanup=%lu ms total=%lu ms\n",
        useWindow ? 1 : 0, useFastQuality ? 1 : 0, hqCacheCheckMs, hqPrepareMs, hqLsbRenderMs, hqLsbCopyMs,
        hqMsbRenderMs, hqMsbCopyMs, hqDisplayMs, hqCleanupMs, millis() - hqStartedAt);
  }

  return true;
}

bool ImageDisplayCache::hasCachedTwoBit(GfxRenderer& renderer, const std::string& sourcePath, const int x, const int y,
                                        const int width, const int height, const ImageDisplayCacheOptions& options,
                                        const bool quality) {
  SdIoMutex::Lock ioLock;
  ImageDisplayCacheOptions lsbOptions = options;
  lsbOptions.mode = ImageRenderMode::TwoBit;
  lsbOptions.renderPlane = static_cast<uint8_t>(quality ? GfxRenderer::GRAY2_LSB : GfxRenderer::GRAYSCALE_LSB);
  lsbOptions.quality = quality;

  ImageDisplayCacheOptions msbOptions = options;
  msbOptions.mode = ImageRenderMode::TwoBit;
  msbOptions.renderPlane = static_cast<uint8_t>(quality ? GfxRenderer::GRAY2_MSB : GfxRenderer::GRAYSCALE_MSB);
  msbOptions.quality = quality;

  const std::string lsbPath = pathFor(renderer, sourcePath, x, y, width, height, lsbOptions);
  const std::string msbPath = pathFor(renderer, sourcePath, x, y, width, height, msbOptions);
  return !lsbPath.empty() && !msbPath.empty() && cachePathAvailable(lsbPath) && cachePathAvailable(msbPath);
}

bool ImageDisplayCache::hasCombinedTwoBit(GfxRenderer& renderer, const std::string& sourcePath, const int x,
                                          const int y, const int width, const int height,
                                          const ImageDisplayCacheOptions& options) {
  SdIoMutex::Lock ioLock;
  const std::string path = pathForCombined(renderer, sourcePath, x, y, width, height, options);
  return !path.empty() && SdMan.exists(path.c_str());
}

bool ImageDisplayCache::renderCombinedTwoBit(GfxRenderer& renderer, const std::string& sourcePath, const int x,
                                             const int y, const int width, const int height,
                                             const ImageDisplayCacheOptions& options, const bool quality,
                                             const bool fastQuality, const std::function<void()>& overlay,
                                             const bool allowWindowedQualityWithOverlay) {
  SdIoMutex::Lock ioLock;
  const unsigned long hqStartedAt = millis();
  unsigned long hqFileReadMs = 0;
  unsigned long hqPrepareMs = 0;
  unsigned long hqLsbDrawMs = 0;
  unsigned long hqLsbCopyMs = 0;
  unsigned long hqMsbDrawMs = 0;
  unsigned long hqMsbCopyMs = 0;
  unsigned long hqDisplayMs = 0;
  unsigned long hqCleanupMs = 0;
  VisibleRect visible;
  if (!visibleBounds(renderer, x, y, width, height, visible)) {
    return false;
  }

  ImageDisplayCacheOptions combinedOptions = options;
  combinedOptions.quality = quality;
  const std::string path = pathForCombined(renderer, sourcePath, x, y, width, height, combinedOptions);
  if (path.empty()) {
    return false;
  }

  FsFile file;
  if (!SdMan.openFileForRead("IDC", path, file)) {
    return false;
  }

  const int expectedRowBytes = (visible.width + 7) / 8;
  CombinedCacheHeader header;
  const bool headerOk = file.read(&header, sizeof(header)) == sizeof(header) && header.magic == kCombinedMagic &&
                        header.version == kVersion && header.headerSize == sizeof(CombinedCacheHeader) &&
                        header.width == visible.width && header.height == visible.height &&
                        header.rowBytes == expectedRowBytes;
  if (!headerOk) {
    file.close();
    return false;
  }

  const size_t planeBytes = static_cast<size_t>(header.height) * header.rowBytes;
  const uint64_t expectedFileSize = sizeof(CombinedCacheHeader) + static_cast<uint64_t>(planeBytes) * 2;
  if (static_cast<uint64_t>(file.size()) != expectedFileSize) {
    file.close();
    SdMan.remove(path.c_str());
    return false;
  }

  std::unique_ptr<uint8_t, decltype(&freeCacheRows)> lsbRows(allocateCacheRows(planeBytes), freeCacheRows);
  std::unique_ptr<uint8_t, decltype(&freeCacheRows)> msbRows(allocateCacheRows(planeBytes), freeCacheRows);
  if (!lsbRows || !msbRows) {
    file.close();
    return false;
  }

  auto readPlane = [&](uint8_t* rows) {
    size_t offset = 0;
    while (offset < planeBytes) {
      const size_t chunk = std::min(kIoBufferSize, planeBytes - offset);
      if (file.read(rows + offset, chunk) != chunk) {
        return false;
      }
      offset += chunk;
    }
    return true;
  };
  if (!readPlane(lsbRows.get()) || !readPlane(msbRows.get())) {
    file.close();
    SdMan.remove(path.c_str());
    return false;
  }
  if (packedRowsAllInk(lsbRows.get(), visible.width, visible.height, header.rowBytes) &&
      packedRowsAllInk(msbRows.get(), visible.width, visible.height, header.rowBytes)) {
    file.close();
    SdMan.remove(path.c_str());
    return false;
  }
  file.close();
  hqFileReadMs = millis() - hqStartedAt;

  const bool useWindow = quality && renderer.supportsWindowedQuality() &&
                         (!overlay || allowWindowedQualityWithOverlay);
  const GfxRenderer::DisplayRegion window{x, y, width, height};
  if (quality) {
    if (useWindow) renderer.prepareQualityGrayscaleWindow(window);
    else renderer.prepareQualityGrayscale();
  }
  hqPrepareMs = millis() - hqStartedAt - hqFileReadMs;

  if (useWindow) renderer.clearRect(window, 0xFF);
  else renderer.clearScreen(quality ? 0xFF : 0x00);
  renderer.setRenderMode(quality ? GfxRenderer::GRAY2_LSB : GfxRenderer::GRAYSCALE_LSB);
  for (int row = 0; row < visible.height; ++row) {
    renderer.drawPackedRow1bpp(visible.x, visible.y + row, visible.width,
                               lsbRows.get() + static_cast<size_t>(row) * header.rowBytes);
  }
  if (overlay) overlay();
  hqLsbDrawMs = millis() - hqStartedAt - hqFileReadMs - hqPrepareMs;
  renderer.copyGrayscaleLsbBuffers();
  hqLsbCopyMs = millis() - hqStartedAt - hqFileReadMs - hqPrepareMs - hqLsbDrawMs;

  if (useWindow) renderer.clearRect(window, 0xFF);
  else renderer.clearScreen(quality ? 0xFF : 0x00);
  renderer.setRenderMode(quality ? GfxRenderer::GRAY2_MSB : GfxRenderer::GRAYSCALE_MSB);
  for (int row = 0; row < visible.height; ++row) {
    renderer.drawPackedRow1bpp(visible.x, visible.y + row, visible.width,
                               msbRows.get() + static_cast<size_t>(row) * header.rowBytes);
  }
  if (overlay) overlay();
  hqMsbDrawMs = millis() - hqStartedAt - hqFileReadMs - hqPrepareMs - hqLsbDrawMs - hqLsbCopyMs;
  renderer.copyGrayscaleMsbBuffers();
  hqMsbCopyMs = millis() - hqStartedAt - hqFileReadMs - hqPrepareMs - hqLsbDrawMs - hqLsbCopyMs - hqMsbDrawMs;

  if (useWindow) {
    renderer.displayGrayBufferWindow(window, true, quality && fastQuality);
  } else if (quality && fastQuality) {
    renderer.displayGrayBufferFastQuality();
  } else {
    renderer.displayGrayBuffer(quality);
  }
  hqDisplayMs = millis() - hqStartedAt - hqFileReadMs - hqPrepareMs - hqLsbDrawMs - hqLsbCopyMs - hqMsbDrawMs - hqMsbCopyMs;
  renderer.setRenderMode(GfxRenderer::BW);
  if (useWindow) renderer.syncWriteBufferFromActive();
  else renderer.clearScreen(0xFF);
  renderer.cleanupGrayscaleWithFrameBuffer();
  hqCleanupMs = millis() - hqStartedAt - hqFileReadMs - hqPrepareMs - hqLsbDrawMs - hqLsbCopyMs - hqMsbDrawMs - hqMsbCopyMs - hqDisplayMs;

  if (quality) {
    INX_SERIAL.printf(
        "[PICCO][HQ-TIMING] combined window=%d fast=%d file_read=%lu ms prepare=%lu ms lsb_draw=%lu ms lsb_copy=%lu ms msb_draw=%lu ms msb_copy=%lu ms display=%lu ms cleanup=%lu ms total=%lu ms\n",
        useWindow ? 1 : 0, fastQuality && quality ? 1 : 0, hqFileReadMs, hqPrepareMs, hqLsbDrawMs, hqLsbCopyMs,
        hqMsbDrawMs, hqMsbCopyMs, hqDisplayMs, hqCleanupMs, millis() - hqStartedAt);
  }

  return true;
}

bool ImageDisplayCache::captureTwoBitPlane(GfxRenderer& renderer, const int x, const int y, const int width,
                                           const int height, const bool isMsbPlane) {
  SdIoMutex::Lock ioLock;
  VisibleRect visible;
  if (!visibleBounds(renderer, x, y, width, height, visible)) {
    return false;
  }

  if (gCombinedCapture.width != visible.width || gCombinedCapture.height != visible.height) {
    resetCombinedCapture();
  }

  const int rowBytes = (visible.width + 7) / 8;
  const size_t planeBytes = static_cast<size_t>(rowBytes) * visible.height;
  uint8_t*& target = isMsbPlane ? gCombinedCapture.msbRows : gCombinedCapture.lsbRows;
  if (!target) {
    target = allocateCacheRows(planeBytes);
    if (!target) {
      return false;
    }
  }

  for (int row = 0; row < visible.height; ++row) {
    renderer.readPackedRow1bpp(visible.x, visible.y + row, visible.width, target + static_cast<size_t>(row) * rowBytes);
  }

  gCombinedCapture.width = visible.width;
  gCombinedCapture.height = visible.height;
  gCombinedCapture.rowBytes = rowBytes;
  if (isMsbPlane) {
    gCombinedCapture.haveMsb = true;
  } else {
    gCombinedCapture.haveLsb = true;
  }
  return true;
}

bool ImageDisplayCache::commitTwoBitCombined(GfxRenderer& renderer, const std::string& sourcePath, const int x,
                                             const int y, const int width, const int height,
                                             const ImageDisplayCacheOptions& options) {
  SdIoMutex::Lock ioLock;
  if (!gCombinedCapture.haveLsb || !gCombinedCapture.haveMsb) {
    return false;
  }

  VisibleRect visible;
  if (!visibleBounds(renderer, x, y, width, height, visible) || visible.width != gCombinedCapture.width ||
      visible.height != gCombinedCapture.height) {
    resetCombinedCapture();
    return false;
  }

  const std::string path = pathForCombined(renderer, sourcePath, x, y, width, height, options);
  if (path.empty() || !ensureCacheDir(path)) {
    resetCombinedCapture();
    return false;
  }

  const std::string tempPath = path + ".tmp";
  FsFile file;
  if (!SdMan.openFileForWrite("IDC", tempPath, file)) {
    resetCombinedCapture();
    return false;
  }

  const CombinedCacheHeader header = {.magic = kCombinedMagic,
                                      .version = kVersion,
                                      .headerSize = sizeof(CombinedCacheHeader),
                                      .width = static_cast<uint16_t>(gCombinedCapture.width),
                                      .height = static_cast<uint16_t>(gCombinedCapture.height),
                                      .rowBytes = static_cast<uint16_t>(gCombinedCapture.rowBytes),
                                      .reserved = 0};
  if (file.write(&header, sizeof(header)) != sizeof(header)) {
    file.close();
    SdMan.remove(tempPath.c_str());
    resetCombinedCapture();
    return false;
  }

  const size_t planeBytes = static_cast<size_t>(gCombinedCapture.rowBytes) * gCombinedCapture.height;
  auto writePlane = [&](const uint8_t* rows) {
    size_t offset = 0;
    while (offset < planeBytes) {
      const size_t chunk = std::min(kIoBufferSize, planeBytes - offset);
      if (file.write(rows + offset, chunk) != chunk) {
        return false;
      }
      offset += chunk;
      vTaskDelay(pdMS_TO_TICKS(1));
    }
    return true;
  };
  if (!writePlane(gCombinedCapture.lsbRows) || !writePlane(gCombinedCapture.msbRows)) {
    file.close();
    SdMan.remove(tempPath.c_str());
    resetCombinedCapture();
    return false;
  }

  file.close();
  SdMan.remove(path.c_str());
  const bool renamed = SdMan.rename(tempPath.c_str(), path.c_str());
  if (!renamed) {
    SdMan.remove(tempPath.c_str());
  }
  resetCombinedCapture();
  return renamed;
}

void ImageDisplayCache::cancelTwoBitCapture() {
  resetCombinedCapture();
}

bool ImageDisplayCache::store(GfxRenderer& renderer, const std::string& sourcePath, const int x, const int y,
                              const int width, const int height, const ImageDisplayCacheOptions& options) {
  SdIoMutex::Lock ioLock;
  VisibleRect visible;
  if (!visibleBounds(renderer, x, y, width, height, visible)) {
    return false;
  }

  const std::string cachePath = pathFor(renderer, sourcePath, x, y, width, height, options);
  if (cachePath.empty()) {
    if (options.quality) {
      INX_SERIAL.printf("[%lu] [IDC-Q] store path empty plane=%s src=%s rect=%d,%d %dx%d\n", millis(), planeName(options),
                    sourcePath.c_str(), x, y, width, height);
    }
    return false;
  }
  if (!ensureCacheDir(cachePath)) {
    return false;
  }

  const std::string tempPath = cachePath + ".tmp";
  FsFile file;
  if (!SdMan.openFileForWrite("IDC", tempPath, file)) {
    if (options.quality) {
      INX_SERIAL.printf("[%lu] [IDC-Q] store open failed plane=%s path=%s\n", millis(), planeName(options),
                    cachePath.c_str());
    }
    return false;
  }

  const int rowBytes = (visible.width + 7) / 8;
  if (rowBytes > static_cast<int>(kIoBufferSize)) {
    file.close();
    SdMan.remove(tempPath.c_str());
    return false;
  }
  const size_t dataBytes = static_cast<size_t>(rowBytes) * static_cast<size_t>(visible.height);
  std::unique_ptr<uint8_t, decltype(&freeCacheRows)> rows(allocateCacheRows(dataBytes), freeCacheRows);
  if (!rows) {
    file.close();
    SdMan.remove(tempPath.c_str());
    return false;
  }

  const CacheHeader header = {.magic = kMagic,
                              .version = kVersion,
                              .headerSize = sizeof(CacheHeader),
                              .width = static_cast<uint16_t>(visible.width),
                              .height = static_cast<uint16_t>(visible.height),
                              .rowBytes = static_cast<uint16_t>(rowBytes),
                              .reserved = 0};
  if (file.write(&header, sizeof(header)) != sizeof(header)) {
    file.close();
    SdMan.remove(tempPath.c_str());
    return false;
  }

  for (int row = 0; row < visible.height; ++row) {
    renderer.readPackedRow1bpp(visible.x, visible.y + row, visible.width,
                               rows.get() + static_cast<size_t>(row) * rowBytes);
  }

  if (packedRowsAllInk(rows.get(), visible.width, visible.height, rowBytes)) {
    file.close();
    SdMan.remove(tempPath.c_str());
    return false;
  }

  const int rowsPerWrite = std::max(1, static_cast<int>(kIoBufferSize) / rowBytes);
  for (int rowBase = 0; rowBase < visible.height; rowBase += rowsPerWrite) {
    const int rowsThisWrite = std::min(rowsPerWrite, visible.height - rowBase);
    const int bytesThisWrite = rowsThisWrite * rowBytes;
    const uint8_t* writeAt = rows.get() + static_cast<size_t>(rowBase) * rowBytes;
    if (file.write(writeAt, bytesThisWrite) != static_cast<size_t>(bytesThisWrite)) {
      if (options.quality) {
        INX_SERIAL.printf("[%lu] [IDC-Q] store row write failed plane=%s path=%s row=%d/%d\n", millis(), planeName(options),
                      cachePath.c_str(), rowBase, visible.height);
      }
      file.close();
      SdMan.remove(tempPath.c_str());
      return false;
    }
    vTaskDelay(pdMS_TO_TICKS(1));
  }

  file.close();
  vTaskDelay(pdMS_TO_TICKS(1));
  SdMan.remove(cachePath.c_str());
  vTaskDelay(pdMS_TO_TICKS(1));
  if (!SdMan.rename(tempPath.c_str(), cachePath.c_str())) {
    SdMan.remove(tempPath.c_str());
    return false;
  }

  putRamCache(cachePath, header, rows.get());
  return true;
}

bool ImageDisplayCache::storeNamed(GfxRenderer& renderer, const std::string& cachePath, const int x, const int y,
                                   const int width, const int height) {
  SdIoMutex::Lock ioLock;
  VisibleRect visible;
  if (cachePath.empty() || !visibleBounds(renderer, x, y, width, height, visible)) return false;
  if (!ensureCacheDir(cachePath)) return false;

  const int rowBytes = (visible.width + 7) / 8;
  const size_t dataBytes = static_cast<size_t>(rowBytes) * static_cast<size_t>(visible.height);
  std::unique_ptr<uint8_t, decltype(&freeCacheRows)> rows(allocateCacheRows(dataBytes), freeCacheRows);
  if (!rows) return false;
  for (int row = 0; row < visible.height; ++row) {
    renderer.readPackedRow1bpp(visible.x, visible.y + row, visible.width,
                               rows.get() + static_cast<size_t>(row) * rowBytes);
  }
  if (packedRowsAllInk(rows.get(), visible.width, visible.height, rowBytes)) return false;

  const CacheHeader header = {.magic = kMagic,
                              .version = kVersion,
                              .headerSize = sizeof(CacheHeader),
                              .width = static_cast<uint16_t>(visible.width),
                              .height = static_cast<uint16_t>(visible.height),
                              .rowBytes = static_cast<uint16_t>(rowBytes),
                              .reserved = 0};
  const std::string tempPath = cachePath + ".tmp";
  FsFile file;
  if (!SdMan.openFileForWrite("IDC", tempPath, file)) return false;
  if (file.write(&header, sizeof(header)) != sizeof(header)) {
    file.close();
    SdMan.remove(tempPath.c_str());
    return false;
  }
  const size_t rowsPerWrite = std::max<size_t>(1, kIoBufferSize / static_cast<size_t>(rowBytes));
  for (size_t rowBase = 0; rowBase < static_cast<size_t>(visible.height); rowBase += rowsPerWrite) {
    const size_t rowsThisWrite = std::min(rowsPerWrite, static_cast<size_t>(visible.height) - rowBase);
    const size_t bytesThisWrite = rowsThisWrite * static_cast<size_t>(rowBytes);
    if (file.write(rows.get() + rowBase * static_cast<size_t>(rowBytes), bytesThisWrite) != bytesThisWrite) {
      file.close();
      SdMan.remove(tempPath.c_str());
      return false;
    }
  }
  file.close();
  SdMan.remove(cachePath.c_str());
  if (!SdMan.rename(tempPath.c_str(), cachePath.c_str())) {
    SdMan.remove(tempPath.c_str());
    return false;
  }
  putRamCache(cachePath, header, rows.get());
  INX_SERIAL.printf("[%lu] [IDC][COVER] stored path=%s rect=%d,%d %dx%d\n", millis(), cachePath.c_str(), x, y, width,
                    height);
  return true;
}

bool ImageDisplayCache::storeAsync(GfxRenderer& renderer, const std::string& sourcePath, const int x, const int y,
                                   const int width, const int height, const ImageDisplayCacheOptions& options) {
  SdIoMutex::Lock ioLock;

  VisibleRect visible;
  if (!visibleBounds(renderer, x, y, width, height, visible)) {
    return false;
  }
  const std::string cachePath = pathFor(renderer, sourcePath, x, y, width, height, options);
  if (cachePath.empty()) {
    return false;
  }

  const size_t rowBytes = (static_cast<size_t>(visible.width) + 7u) / 8u;
  const size_t totalBytes = rowBytes * static_cast<size_t>(visible.height);
  uint8_t* packedRows = allocateCacheRows(totalBytes);
  if (!packedRows) {
    return false;
  }

  for (int row = 0; row < visible.height; ++row) {
    renderer.readPackedRow1bpp(visible.x, visible.y + row, visible.width, packedRows + row * rowBytes);
    if ((row & 31) == 31) {
      yield();
    }
  }

  if (packedRowsAllInk(packedRows, visible.width, visible.height, static_cast<int>(rowBytes))) {
    freeCacheRows(packedRows);
    return false;
  }

  if (!ensureDeferredCacheQueue()) {
    freeCacheRows(packedRows);
    return false;
  }

  auto* job = new (std::nothrow) AsyncCacheJob();
  if (!job) {
    freeCacheRows(packedRows);
    return false;
  }
  job->cachePath = cachePath;
  job->generation = gCacheGeneration;
  job->width = static_cast<uint16_t>(visible.width);
  job->height = static_cast<uint16_t>(visible.height);
  job->rowBytes = static_cast<uint16_t>(rowBytes);
  job->rows = packedRows;
  job->quality = options.quality;

  const CacheHeader header = {.magic = kMagic,
                              .version = kVersion,
                              .headerSize = sizeof(CacheHeader),
                              .width = job->width,
                              .height = job->height,
                              .rowBytes = job->rowBytes,
                              .reserved = 0};
  putRamCache(cachePath, header, packedRows);

  if (xQueueSend(gAsyncCacheQueue, &job, 0) != pdTRUE) {
    if (isWidgetCachePath(cachePath)) {
      INX_SERIAL.printf("[%lu] [IDC][WIDGETS] queue full path=%s\n", millis(), cachePath.c_str());
    }
    freeCacheRows(packedRows);
    delete job;
    return false;
  }
  if (isWidgetCachePath(cachePath)) {
    INX_SERIAL.printf("[%lu] [IDC][WIDGETS] queued path=%s\n", millis(), cachePath.c_str());
  }
  return true;
}

void ImageDisplayCache::invalidate() {
  SdIoMutex::Lock ioLock;
  ++gCacheGeneration;

  if (gAsyncCacheQueue) {
    AsyncCacheJob* job = nullptr;
    while (xQueueReceive(gAsyncCacheQueue, &job, 0) == pdTRUE) {
      if (!job) continue;
      freeCacheRows(job->rows);
      delete job;
    }
  }

  CacheState* state = cacheState();
  if (!state || !lockRamCache()) return;
  for (RamCacheEntry& entry : state->ramCache) clearRamEntry(*state, entry);
  for (SourceSizeCacheEntry& entry : state->sourceSizeCache) entry = SourceSizeCacheEntry{};
  unlockRamCache();
}

void ImageDisplayCache::flushDeferredWrites(const uint8_t maximumJobs) {
  if (!gAsyncCacheQueue || maximumJobs == 0) {
    return;
  }

  for (uint8_t i = 0; i < maximumJobs; ++i) {
    AsyncCacheJob* job = nullptr;
    if (xQueueReceive(gAsyncCacheQueue, &job, 0) != pdTRUE || !job) {
      return;
    }
    const bool written = writePackedCacheFile(*job);
    if (isWidgetCachePath(job->cachePath)) {
      INX_SERIAL.printf("[%lu] [IDC][WIDGETS] flush path=%s written=%d\n", millis(), job->cachePath.c_str(),
                        written ? 1 : 0);
    }
    freeCacheRows(job->rows);
    delete job;
    yield();
  }
}

bool ImageDisplayCache::hasCached(GfxRenderer& renderer, const std::string& sourcePath, const int x, const int y,
                                  const int width, const int height, const ImageDisplayCacheOptions& options) {
  SdIoMutex::Lock ioLock;
  const std::string cachePath = pathFor(renderer, sourcePath, x, y, width, height, options);
  if (!cachePath.empty() && cachePathAvailable(cachePath)) return true;
  const std::string legacyPath = legacyPathFor(renderer, sourcePath, x, y, width, height, options);
  return !legacyPath.empty() && legacyPath != cachePath && cachePathAvailable(legacyPath);
}

#if defined(FREEINK_DEVICE_METALIO_EINK4_PLUS) && FREEINK_DEVICE_METALIO_EINK4_PLUS
bool ImageDisplayCache::hasGray16(GfxRenderer& renderer, const std::string& sourcePath, const int x,
                                 const int y, const int width, const int height,
                                 const ImageDisplayCacheOptions& options) {
  SdIoMutex::Lock ioLock;
  if (!renderer.supportsGray16Image()) return false;
  const std::string path = gray16CachePath(renderer, sourcePath, x, y, width, height, options);
  return !path.empty() && SdMan.exists(path.c_str());
}

bool ImageDisplayCache::renderGray16IfAvailable(GfxRenderer& renderer, const std::string& sourcePath, const int x,
                                                const int y, const int width, const int height,
                                                const ImageDisplayCacheOptions& options, const bool fast, const bool compose) {
  SdIoMutex::Lock ioLock;
  if (!renderer.supportsGray16Image()) return false;

  const std::string path = gray16CachePath(renderer, sourcePath, x, y, width, height, options);
  if (path.empty() || !SdMan.exists(path.c_str())) return false;

  const uint16_t nativeWidth = renderer.getPanelWidth();
  const uint16_t nativeHeight = renderer.getPanelHeight();
  const uint16_t rowBytes = static_cast<uint16_t>((nativeWidth + 1u) / 2u);
  const size_t dataBytes = static_cast<size_t>(nativeHeight) * rowBytes;

  FsFile file;
  if (!SdMan.openFileForRead("IDC", path, file)) return false;

  CacheHeader header;
  const bool headerOk = file.read(&header, sizeof(header)) == sizeof(header) && header.magic == kGray16Magic &&
                        header.version == kVersion && header.headerSize == sizeof(CacheHeader) &&
                        header.width == nativeWidth && header.height == nativeHeight && header.rowBytes == rowBytes;
  const uint64_t expectedSize = sizeof(CacheHeader) + static_cast<uint64_t>(dataBytes);
  if (!headerOk || static_cast<uint64_t>(file.size()) != expectedSize) {
    file.close();
    SdMan.remove(path.c_str());
    return false;
  }

  std::unique_ptr<uint8_t, decltype(&freeCacheRows)> levels(allocateCacheRows(dataBytes), freeCacheRows);
  if (!levels) {
    file.close();
    return false;
  }
  size_t offset = 0;
  while (offset < dataBytes) {
    const size_t chunk = std::min(kIoBufferSize, dataBytes - offset);
    if (file.read(levels.get() + offset, chunk) != chunk) {
      file.close();
      SdMan.remove(path.c_str());
      return false;
    }
    offset += chunk;
  }
  file.close();

  if (compose) return renderer.composeGrayscale16Image(levels.get(), {x, y, width, height});
  const bool fullScreen = x == 0 && y == 0 && width == renderer.getScreenWidth() &&
                          height == renderer.getFullScreenHeight();
  const bool displayed = fullScreen
                             ? renderer.displayGray16Image(levels.get(), true, fast)
                             : renderer.displayGray16ImageWindow(levels.get(), {x, y, width, height}, true, fast);
  if (displayed) {
    INX_SERIAL.printf("[%lu] [IDC][GRAY16] hit path=%s bytes=%lu\n", millis(), path.c_str(),
                      static_cast<unsigned long>(dataBytes));
  }
  return displayed;
}

bool ImageDisplayCache::storeGray16(GfxRenderer& renderer, const std::string& sourcePath, const int x, const int y,
                                    const int width, const int height, const ImageDisplayCacheOptions& options,
                                    const uint8_t* levels) {
  SdIoMutex::Lock ioLock;
  if (!levels || !renderer.supportsGray16Image()) return false;

  VisibleRect visible;
  if (!visibleBounds(renderer, x, y, width, height, visible)) return false;

  const std::string path = gray16CachePath(renderer, sourcePath, x, y, width, height, options);
  if (path.empty() || !ensureCacheDir(path)) return false;

  const uint16_t nativeWidth = renderer.getPanelWidth();
  const uint16_t nativeHeight = renderer.getPanelHeight();
  const uint16_t rowBytes = static_cast<uint16_t>((nativeWidth + 1u) / 2u);
  const size_t dataBytes = static_cast<size_t>(nativeHeight) * rowBytes;
  const std::string tempPath = path + ".tmp";

  FsFile file;
  if (!SdMan.openFileForWrite("IDC", tempPath, file)) return false;
  const CacheHeader header = {.magic = kGray16Magic,
                              .version = kVersion,
                              .headerSize = sizeof(CacheHeader),
                              .width = nativeWidth,
                              .height = nativeHeight,
                              .rowBytes = rowBytes,
                              .reserved = 0};
  if (file.write(&header, sizeof(header)) != sizeof(header)) {
    file.close();
    SdMan.remove(tempPath.c_str());
    return false;
  }

  size_t offset = 0;
  while (offset < dataBytes) {
    const size_t chunk = std::min(kIoBufferSize, dataBytes - offset);
    if (file.write(levels + offset, chunk) != chunk) {
      file.close();
      SdMan.remove(tempPath.c_str());
      return false;
    }
    offset += chunk;
    vTaskDelay(pdMS_TO_TICKS(1));
  }
  file.close();
  SdMan.remove(path.c_str());
  if (!SdMan.rename(tempPath.c_str(), path.c_str())) {
    SdMan.remove(tempPath.c_str());
    return false;
  }
  INX_SERIAL.printf("[%lu] [IDC][GRAY16] stored path=%s bytes=%lu\n", millis(), path.c_str(),
                    static_cast<unsigned long>(dataBytes));
  return true;
}
#endif
