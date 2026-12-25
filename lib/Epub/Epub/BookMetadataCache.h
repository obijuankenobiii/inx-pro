#pragma once

/**
 * @file BookMetadataCache.h
 * @brief Public interface and types for BookMetadataCache.
 */

#include <SDCardManager.h>

#include "PsramAllocator.h"

#include <algorithm>
#include <functional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

class ZipFile;

class BookMetadataCache {
 private:
  struct SpineHrefHash {
    using is_transparent = void;
    size_t operator()(const std::string_view value) const noexcept {
      return std::hash<std::string_view>{}(value);
    }
  };

  struct SpineHrefEqual {
    using is_transparent = void;
    bool operator()(const std::string_view left, const std::string_view right) const noexcept { return left == right; }
  };

  using SpineIndexMap = std::unordered_map<
      EpubPsramString, int16_t, SpineHrefHash, SpineHrefEqual,
      EpubPsramAllocator<std::pair<const EpubPsramString, int16_t>>>;

 public:
  static void* operator new(std::size_t size) { return epubPsramObjectAllocate(size); }
  static void operator delete(void* pointer) noexcept { epubPsramObjectFree(pointer); }

  struct MetadataAttribute {
    std::string name;
    std::string value;
  };

  /** One original OPF metadata element, including its attributes. This keeps
   * Calibre and publisher-specific fields available even before the firmware
   * has dedicated accessors for them. */
  struct MetadataField {
    std::string name;
    std::string value;
    std::vector<MetadataAttribute> attributes;
  };

  struct BookMetadata {
    std::string title;
    std::string author;
    std::string description;
    std::string language;
    std::string coverItemHref;
    std::string textReferenceHref;
    std::string titleSort;
    std::string authorSort;
    std::string series;
    /** Kept as text to preserve Calibre's numeric formatting, e.g. "3.00". */
    std::string seriesIndex;
    std::string rating;
    std::string publisher;
    std::string publicationDate;
    std::string calibreTimestamp;
    std::string calibreUuid;
    std::vector<std::string> tags;
    std::vector<MetadataField> fields;
  };

  struct SpineEntry {
    std::string href;
    size_t cumulativeSize;
    int16_t tocIndex;

    SpineEntry() : cumulativeSize(0), tocIndex(-1) {}
    SpineEntry(std::string href, const size_t cumulativeSize, const int16_t tocIndex)
        : href(std::move(href)), cumulativeSize(cumulativeSize), tocIndex(tocIndex) {}
  };

  struct TocEntry {
    std::string title;
    std::string href;
    std::string anchor;
    uint8_t level;
    int16_t spineIndex;

    TocEntry() : level(0), spineIndex(-1) {}
    TocEntry(std::string title, std::string href, std::string anchor, const uint8_t level, const int16_t spineIndex)
        : title(std::move(title)),
          href(std::move(href)),
          anchor(std::move(anchor)),
          level(level),
          spineIndex(spineIndex) {}
  };

  struct CssEntry {
    std::string path;
    std::string content;
    uint32_t size;

    CssEntry() : size(0) {}
    CssEntry(std::string path, std::string content, const uint32_t size)
        : path(std::move(path)), content(std::move(content)), size(size) {}
  };

  struct ImageMetadataEntry {
    std::string path;
    uint16_t width = 0;
    uint16_t height = 0;
    uint8_t format = 0;
    bool valid = false;
  };

 private:
  std::string cachePath;
  uint32_t lutOffset;
  uint16_t spineCount;
  uint16_t tocCount;
  uint16_t cssCount;
  bool loaded;
  bool temporaryLoaded;
  bool memoryLoaded;
  bool buildMode;
  mutable bool writeFailed;

  FsFile bookFile;
  FsFile temporarySpineFile;
  FsFile temporaryTocFile;
  FsFile temporaryCssFile;

  FsFile spineFile;
  FsFile tocFile;
  FsFile cssFile;


  SpineIndexMap spineIndexByHref;
  // A cache miss must not rewrite the SD card while the reader is opening.
  // Keep the parsed metadata in memory for this session and commit it only
  // after a clean reader exit.
  std::vector<SpineEntry> memorySpineEntries;
  std::vector<TocEntry> memoryTocEntries;
  std::vector<CssEntry> memoryCssEntries;

  static constexpr uint32_t MAX_CSS_SIZE = 1024 * 1024;

  static uint64_t fnvHash64(const std::string& s) {
    uint64_t hash = 14695981039346656037ull;
    for (char c : s) {
      hash ^= static_cast<uint8_t>(c);
      hash *= 1099511628211ull;
    }
    return hash;
  }

  uint32_t writeSpineEntry(FsFile& file, const SpineEntry& entry) const;
  uint32_t writeTocEntry(FsFile& file, const TocEntry& entry) const;
  uint32_t writeCssEntry(FsFile& file, const CssEntry& entry) const;
  SpineEntry readSpineEntry(FsFile& file) const;
  TocEntry readTocEntry(FsFile& file) const;
  CssEntry readCssEntry(FsFile& file) const;
  bool materializeMemoryCacheTemps();

 public:
  BookMetadata coreMetadata;

  explicit BookMetadataCache(std::string cachePath)
      : cachePath(std::move(cachePath)),
        lutOffset(0),
        spineCount(0),
        tocCount(0),
        cssCount(0),
        loaded(false),
        temporaryLoaded(false),
        memoryLoaded(false),
        buildMode(false),
        writeFailed(false) {}
  ~BookMetadataCache() = default;

  bool beginWrite();
  bool beginContentOpfPass();
  void createSpineEntry(const std::string& href);
  bool endContentOpfPass();
  bool beginTocPass();
  void createTocEntry(const std::string& title, const std::string& href, const std::string& anchor, uint8_t level);
  /** If no TOC rows were produced from nav/ncx, add one entry per spine item so readers can still navigate. */
  void appendSyntheticTocFromSpineIfEmpty();
  bool endTocPass();

  bool beginCssPass();
  void createCssEntry(const std::string& path, const std::string& content);
  bool endCssPass();

  bool extractAndCacheCssFiles(const std::string& epubPath, ZipFile* reusableZip = nullptr,
                               const std::string* opfPath = nullptr, const std::string* opfContent = nullptr);

  bool endWrite();
  void abortWrite();
  bool cleanupTmpFiles() const;

  /** Session-discovered image dimensions live beside book.bin so reopening a
   * book never needs to re-inflate image ZIP entries merely for layout. */
  bool loadImageMetadata(std::vector<ImageMetadataEntry>& out) const;
  bool saveImageMetadata(const std::vector<ImageMetadataEntry>& entries) const;

  bool buildBookBin(const BookMetadata& metadata,
                    const std::function<bool(const std::string&, size_t*)>& sizeLookup = {});
  std::vector<std::string> spineHrefsForBuild() const;

  bool activateBuiltCache(const BookMetadata& metadata);
  bool activateTemporaryCache(const BookMetadata& metadata);
  void closeTemporaryCache();
  // Close all cache files before shared application state is written on exit.
  // The metadata remains in RAM, so readers of the already-loaded book keep
  // working without holding an SD handle open.
  void closeFilesForExit();

  bool load();
  SpineEntry getSpineEntry(int index);
  TocEntry getTocEntry(int index);

  CssEntry getCssEntry(int index);
  std::string getCssContent(const std::string& cssPath);
  std::vector<std::string> getAllCssPaths();

  int getSpineCount() const { return spineCount; }
  int getTocCount() const { return tocCount; }
  int getCssCount() const { return cssCount; }
  bool isLoaded() const { return loaded; }
};
