/**
 * @file Section.cpp
 * @brief Definitions for Section.
 */

#include "Section.h"

#include <Arduino.h>
#include <FsHelpers.h>
#include <SDCardManager.h>
#include <Serialization.h>

#include <algorithm>
#include <cstring>
#include <exception>
#include <new>

#if defined(ARDUINO_ARCH_ESP32)
#include <esp_heap_caps.h>
#include <esp_task_wdt.h>
#endif

#include "Page.h"
#include "ImagePrefetch.h"
#include "../../../src/system/EpubPerf.h"
#include "hyphenation/Hyphenator.h"
#include "parsers/ChapterHtmlSlimParser.h"

namespace {

#if defined(FREEINK_DEVICE_METALIO_EINK4_PLUS) && FREEINK_DEVICE_METALIO_EINK4_PLUS
constexpr uint8_t SECTION_FILE_VERSION = 113;
#else
constexpr uint8_t SECTION_FILE_VERSION = 113;
#endif


constexpr uint32_t HEADER_SIZE = sizeof(uint8_t) + sizeof(int) + sizeof(float) + sizeof(float) + sizeof(bool) +
                                 sizeof(uint8_t) + sizeof(uint16_t) + sizeof(uint16_t) + sizeof(bool) + sizeof(bool) +
                                 sizeof(bool) + sizeof(bool) + sizeof(uint32_t) + sizeof(uint16_t) + sizeof(uint32_t);
constexpr uint32_t MAX_CACHED_PAGE_OFFSETS = UINT16_MAX;

class ProgressiveParseSink final : public Print {
 public:
  explicit ProgressiveParseSink(ChapterHtmlSlimParser& parser) : parser_(parser) {}

  size_t write(const uint8_t* data, const size_t size) override {
    if (!data || size == 0 || !parser_.feedParse(data, size)) {
      ok_ = false;
      return 0;
    }
    bytes_ += size;
    return size;
  }

  size_t write(const uint8_t value) override { return write(&value, 1); }
  bool ok() const { return ok_; }
  size_t bytes() const { return bytes_; }

 private:
  ChapterHtmlSlimParser& parser_;
  bool ok_ = true;
  size_t bytes_ = 0;
};

class ProgressiveXmlSink final : public Print {
 public:
  ProgressiveXmlSink(std::vector<uint8_t, EpubPsramAllocator<uint8_t>>& buffer, const size_t offset,
                     const size_t expected)
      : buffer_(buffer), offset_(offset), expected_(expected) {}

  size_t write(const uint8_t* data, const size_t size) override {
    if (!data || size == 0 || offset_ > expected_ || size > expected_ - offset_ - written_) return 0;
    std::memcpy(buffer_.data() + offset_ + written_, data, size);
    written_ += size;
    return size;
  }

  size_t write(const uint8_t value) override { return write(&value, 1); }
  size_t written() const { return written_; }

 private:
  std::vector<uint8_t, EpubPsramAllocator<uint8_t>>& buffer_;
  size_t offset_ = 0;
  size_t expected_ = 0;
  size_t written_ = 0;
};
}

Section::Section(const std::shared_ptr<Epub>& epubIn, const int spineIndexIn, GfxRenderer& rendererIn)
    : epub(epubIn),
      spineIndex(spineIndexIn),
      renderer(rendererIn),
      filePath(epubIn->getCachePath() + "/sections/" + std::to_string(spineIndexIn) + ".bin") {}

Section::Section(const std::string& cachePath, const int spineIndexIn, GfxRenderer& rendererIn)
    : epub(nullptr),
      spineIndex(spineIndexIn),
      renderer(rendererIn),
      filePath(cachePath + "/sections/" + std::to_string(spineIndexIn) + ".bin") {}

Section::~Section() {
  if (progressiveParser_) progressiveParser_->cancelParse();
  progressiveParser_.reset();



  progressiveItemStream_.reset();
  progressiveXml_.reset();
  progressiveXmlLoaded_ = false;
  progressivePages_.clear();
  progressiveSourcePath_.clear();
  progressiveXmlOffset_ = 0;
  const bool removeIncompleteProgressive = progressiveActive_;
  const std::string incompleteProgressivePath = progressiveFilePath_;
  progressiveActive_ = false;
  progressivePartial_ = false;
  progressivePsramMode_ = false;
  progressiveFilePath_.clear();
  clearPageCache();
  EpubImagePrefetch::IoLock ioLock;
  if (file) {
    file.close();
  }
  if (removeIncompleteProgressive && !incompleteProgressivePath.empty()) {
    INX_SERIAL.printf("[%lu] [SCT][PROGRESSIVE] preserving incomplete file on teardown: %s\n", millis(),
                      incompleteProgressivePath.c_str());
  }
}

bool Section::startProgressiveSegment(const uint8_t segmentIndex) {
  if (!epub) return false;
  if (file) {
    file.sync();
    file.close();
  }
  progressiveSegmentIndex_ = segmentIndex;
  progressiveFilePath_ = filePath + ".part." + std::to_string(static_cast<unsigned>(segmentIndex));


  if (!SdMan.openFileForWrite("SCT", progressiveFilePath_, file)) return false;
  if (segmentIndex == 0) {


  }
  INX_SERIAL.printf("[%lu] [SCT][PROGRESSIVE] segment=%u path=%s\n", millis(),
                    static_cast<unsigned>(segmentIndex), progressiveFilePath_.c_str());
  return true;
}

void Section::clearPageCache() {
  for (CachedPage& entry : pageCache) {
    entry.page.reset();
    entry.pageIndex = -1;
    entry.usedAt = 0;
  }
  pageCacheClock = 0;
}

/**
 * Handles completion of a page during section creation.
 * Serializes the page to the section file and increments the page count.
 *
 * @param page Unique pointer to the completed page
 * @return The file position where the page was written, or 0 on failure
 */
uint32_t Section::onPageComplete(std::unique_ptr<Page> page, const std::function<void(Page&, uint16_t)>& pageBuiltFn) {
  EpubImagePrefetch::IoLock ioLock;
  if (!page) {
    progressiveWriteFailed_ = progressiveActive_;
    return 0;
  }
  if (progressiveActive_ && progressivePsramMode_) {
    if (pageBuiltFn) pageBuiltFn(*page, pageCount);
    page->bindEpub(epub);
    try {
      progressivePages_.push_back(std::move(page));
    } catch (...) {
      progressivePsramMode_ = false;
      progressiveWriteFailed_ = true;
      INX_SERIAL.printf("[%lu] [SCT][PROGRESSIVE-PSRAM] page retention OOM page=%u\n", millis(),
                        static_cast<unsigned>(pageCount));
      return 0;
    }
    ++pageCount;
    return pageCount;
  }
  if (!progressivePsramMode_ && !file) {
    INX_SERIAL.printf("[%lu] [SCT] File not open for writing page %d\n", millis(), pageCount);
    progressiveWriteFailed_ = progressiveActive_;
    return 0;
  }
  if (progressiveActive_ && !progressivePsramMode_ && progressiveSegmentIndex_ < 9 &&
      progressiveSegmentTargetBytes_ > 0 &&
      progressiveXmlOffset_ >= progressiveNextSegmentBoundary_ && !progressivePageOffsets_.empty()) {
    if (!startProgressiveSegment(static_cast<uint8_t>(progressiveSegmentIndex_ + 1))) {
      progressiveWriteFailed_ = true;
      return 0;
    }
    progressiveNextSegmentBoundary_ += progressiveSegmentTargetBytes_;
  }
#if defined(ARDUINO_ARCH_ESP32)
  if (progressiveActive_) {
    const uint32_t appendEnd = file.size();
    if (!file.seek(appendEnd) || file.position() != appendEnd) {
      INX_SERIAL.printf("[%lu] [SCT][PROGRESSIVE-WRITE] append seek failed page=%u end=%lu pos=%lu\n", millis(),
                        static_cast<unsigned>(pageCount), static_cast<unsigned long>(appendEnd),
                        static_cast<unsigned long>(file.position()));
      progressiveWriteFailed_ = true;
      return 0;
    }
  }
#endif
  const uint32_t position = file.position();
  if (pageBuiltFn) {
    pageBuiltFn(*page, pageCount);
  }
  const uint32_t serializeStart = progressiveActive_ ? millis() : 0;
  if (!page->serialize(file)) {
    INX_SERIAL.printf("[%lu] [SCT] Failed to serialize page %d\n", millis(), pageCount);
    progressiveWriteFailed_ = progressiveActive_;
    return 0;
  }
#if defined(ARDUINO_ARCH_ESP32)
  if (file.getWriteError()) {
    INX_SERIAL.printf("[%lu] [SCT][PROGRESSIVE-WRITE] write error page=%u start=%lu size=%lu\n", millis(),
                      static_cast<unsigned>(pageCount), static_cast<unsigned long>(position),
                      static_cast<unsigned long>(file.size()));
    progressiveWriteFailed_ = progressiveActive_;
    return 0;
  }
#endif



  if (progressiveActive_) {
    progressiveFileDirty_ = true;
    if (++progressivePagesSinceSync_ >= 4) {
      file.sync();
      progressivePagesSinceSync_ = 0;
      progressiveFileDirty_ = false;
    }
  }
  if (progressiveActive_) progressiveSerializeMs_ += millis() - serializeStart;
  if (progressiveActive_) {
    progressivePageOffsets_.push_back(position);
    progressivePageFiles_.push_back(progressiveFilePath_);
  }
  pageCount++;
  return position;
}

/**
 * Writes the header information to the section file.
 * Includes version, rendering settings, page count, and LUT offset.
 *
 * @param fontId Font identifier for text rendering
 * @param lineCompression Line spacing factor
 * @param extraParagraphSpacing Whether to add extra spacing between paragraphs
 * @param paragraphAlignment Default paragraph alignment
 * @param viewportWidth Available width for layout
 * @param viewportHeight Available height for layout
 * @param hyphenationEnabled Whether hyphenation is enabled
 */
void Section::writeSectionFileHeader(const int fontId, const float lineCompression, const float wordSpacing,
                                     const bool extraParagraphSpacing, const uint8_t paragraphAlignment,
                                     const uint16_t viewportWidth, const uint16_t viewportHeight,
                                     const bool hyphenationEnabled, const bool respectCssParagraphIndent,
                                     const bool bionicReadingEnabled, const bool hideWatermark) {
  if (!file) return;
  serialization::writePod(file, SECTION_FILE_VERSION);
  serialization::writePod(file, fontId);
  serialization::writePod(file, lineCompression);
  serialization::writePod(file, wordSpacing);
  serialization::writePod(file, extraParagraphSpacing);
  serialization::writePod(file, paragraphAlignment);
  serialization::writePod(file, viewportWidth);
  serialization::writePod(file, viewportHeight);
  serialization::writePod(file, hyphenationEnabled);
  serialization::writePod(file, respectCssParagraphIndent);
  serialization::writePod(file, bionicReadingEnabled);
  serialization::writePod(file, hideWatermark);
  serialization::writePod(file, Hyphenator::cacheSignature());
  serialization::writePod(file, pageCount);
  serialization::writePod(file, static_cast<uint32_t>(0));
}

/**
 * Loads and verifies a section file from disk.
 * Checks file version and ensures all rendering settings match the current request.
 *
 * @param fontId Font identifier to verify against
 * @param lineCompression Line spacing factor to verify against
 * @param extraParagraphSpacing Paragraph spacing setting to verify against
 * @param paragraphAlignment Paragraph alignment to verify against
 * @param viewportWidth Viewport width to verify against
 * @param viewportHeight Viewport height to verify against
 * @param hyphenationEnabled Hyphenation setting to verify against
 * @return true if section file exists and settings match, false otherwise
 */
bool Section::loadSectionFile(const int fontId, const float lineCompression, const float wordSpacing,
                              const bool extraParagraphSpacing, const uint8_t paragraphAlignment,
                              const uint16_t viewportWidth, const uint16_t viewportHeight,
                              const bool hyphenationEnabled, const bool respectCssParagraphIndent,
                              const bool bionicReadingEnabled, const bool hideWatermark) {
  EpubImagePrefetch::IoLock ioLock;
  const std::string backupPath = filePath + ".bak";




  if (!SdMan.exists(filePath.c_str()) && SdMan.exists(backupPath.c_str())) {
    if (!SdMan.rename(backupPath.c_str(), filePath.c_str())) {
      INX_SERIAL.printf("[%lu] [SCT] failed to recover section cache: %s\n", millis(), backupPath.c_str());
    }
  }

  if (file) {
    file.close();
  }
  lutOffset = 0;
  pageOffsets.clear();
  clearPageCache();

  if (epub) Hyphenator::setPreferredLanguage(epub->getLanguage());

  if (!SdMan.openFileForRead("SCT", filePath, file)) return false;

  uint8_t version;
  serialization::readPod(file, version);
  if (version != SECTION_FILE_VERSION) {
    file.close();
    INX_SERIAL.printf("[%lu] [SCT] preserving stale section cache spine=%d reason=version file=%s\n", millis(),
                      spineIndex, filePath.c_str());
    return false;
  }

  int storedFontId;
  float storedLineCompression;
  float storedWordSpacing = 1.0f;
  bool storedExtraParagraphSpacing;
  uint8_t storedParagraphAlignment;
  uint16_t storedViewportWidth;
  uint16_t storedViewportHeight;
  bool storedHyphenationEnabled;
  bool storedRespectCssIndent = false;
  bool storedBionicReadingEnabled = false;
  bool storedHideWatermark = false;
  uint32_t storedHyphenationSignature = 0;
  uint16_t storedPageCount;
  uint32_t storedLutOffset;

  serialization::readPod(file, storedFontId);
  serialization::readPod(file, storedLineCompression);
  serialization::readPod(file, storedWordSpacing);
  serialization::readPod(file, storedExtraParagraphSpacing);
  serialization::readPod(file, storedParagraphAlignment);
  serialization::readPod(file, storedViewportWidth);
  serialization::readPod(file, storedViewportHeight);
  serialization::readPod(file, storedHyphenationEnabled);
  serialization::readPod(file, storedRespectCssIndent);
  serialization::readPod(file, storedBionicReadingEnabled);
  serialization::readPod(file, storedHideWatermark);
  serialization::readPod(file, storedHyphenationSignature);
  serialization::readPod(file, storedPageCount);
  serialization::readPod(file, storedLutOffset);

  bool settingsMatch = true;
  settingsMatch &= (storedFontId == fontId);
  settingsMatch &= (abs(storedLineCompression - lineCompression) < 0.001f);
  settingsMatch &= (abs(storedWordSpacing - wordSpacing) < 0.001f);
  settingsMatch &= (storedExtraParagraphSpacing == extraParagraphSpacing);
  settingsMatch &= (storedParagraphAlignment == paragraphAlignment);
  settingsMatch &= (storedViewportWidth == viewportWidth);
  settingsMatch &= (storedViewportHeight == viewportHeight);
  settingsMatch &= (storedHyphenationEnabled == hyphenationEnabled);
  settingsMatch &= (storedRespectCssIndent == respectCssParagraphIndent);
  settingsMatch &= (storedBionicReadingEnabled == bionicReadingEnabled);
  settingsMatch &= (storedHideWatermark == hideWatermark);
  settingsMatch &= (storedHyphenationSignature == Hyphenator::cacheSignature());

  if (!settingsMatch) {
    file.close();
    INX_SERIAL.printf("[%lu] [SCT] preserving stale section cache spine=%d reason=settings file=%s\n", millis(),
                      spineIndex, filePath.c_str());
    return false;
  }

  pageCount = storedPageCount;
  lutOffset = storedLutOffset;

  const uint64_t lutEnd = static_cast<uint64_t>(lutOffset) +
                          static_cast<uint64_t>(pageCount) * sizeof(uint32_t);
  if (pageCount == 0 || pageCount > MAX_CACHED_PAGE_OFFSETS || lutOffset < HEADER_SIZE ||
      lutEnd > file.size()) {
    INX_SERIAL.printf("[%lu] [SCT] loadSectionFile: invalid empty section cache spine=%d pages=%u lut=%lu file=%s\n",
                  millis(), spineIndex, static_cast<unsigned>(pageCount), static_cast<unsigned long>(lutOffset),
                  filePath.c_str());
    file.close();
    return false;
  }

  try {
    pageOffsets.resize(pageCount);
    file.seek(lutOffset);
    for (uint16_t i = 0; i < pageCount; ++i) {
      serialization::readPod(file, pageOffsets[i]);
      if (pageOffsets[i] < HEADER_SIZE || pageOffsets[i] >= lutOffset) {
        pageOffsets.clear();
        break;
      }
    }
  } catch (...) {
    pageOffsets.clear();
  }
  if (pageOffsets.size() != pageCount) {
    INX_SERIAL.printf("[%lu] [SCT] loadSectionFile: invalid page LUT spine=%d file=%s\n", millis(), spineIndex,
                      filePath.c_str());
    file.close();
    return false;
  }

  if (SdMan.exists(backupPath.c_str())) SdMan.remove(backupPath.c_str());

  return true;
}

bool Section::loadSectionFileForPreview(int* outFontId) {
  EpubImagePrefetch::IoLock ioLock;
  if (file) {
    file.close();
  }
  lutOffset = 0;
  pageOffsets.clear();
  pageCount = 0;
  clearPageCache();

  if (!SdMan.openFileForRead("SCT", filePath, file)) return false;

  uint8_t version = 0;
  serialization::readPod(file, version);
  if (version != SECTION_FILE_VERSION) {
    file.close();
    return false;
  }

  int storedFontId = 0;
  float storedLineCompression = 1.0f;
  float storedWordSpacing = 1.0f;
  bool storedExtraParagraphSpacing = false;
  uint8_t storedParagraphAlignment = 0;
  uint16_t storedViewportWidth = 0;
  uint16_t storedViewportHeight = 0;
  bool storedHyphenationEnabled = false;
  bool storedRespectCssIndent = false;
  bool storedBionicReadingEnabled = false;
  bool storedHideWatermark = false;
  uint32_t storedHyphenationSignature = 0;
  uint16_t storedPageCount = 0;
  uint32_t storedLutOffset = 0;

  serialization::readPod(file, storedFontId);
  serialization::readPod(file, storedLineCompression);
  serialization::readPod(file, storedWordSpacing);
  serialization::readPod(file, storedExtraParagraphSpacing);
  serialization::readPod(file, storedParagraphAlignment);
  serialization::readPod(file, storedViewportWidth);
  serialization::readPod(file, storedViewportHeight);
  serialization::readPod(file, storedHyphenationEnabled);
  serialization::readPod(file, storedRespectCssIndent);
  serialization::readPod(file, storedBionicReadingEnabled);
  serialization::readPod(file, storedHideWatermark);
  serialization::readPod(file, storedHyphenationSignature);
  serialization::readPod(file, storedPageCount);
  serialization::readPod(file, storedLutOffset);

  pageCount = storedPageCount;
  lutOffset = storedLutOffset;
  if (outFontId != nullptr) {
    *outFontId = storedFontId;
  }
  return pageCount > 0 && lutOffset != 0;
}

std::unique_ptr<Page> Section::loadCachedPage(const std::string& cachePath, const int spineIndex,
                                              const int pageNumber) {
  EpubImagePrefetch::IoLock ioLock;
  if (spineIndex < 0 || pageNumber < 0) {
    return nullptr;
  }

  FsFile sectionFile;
  const std::string path = cachePath + "/sections/" + std::to_string(spineIndex) + ".bin";
  if (!SdMan.openFileForRead("SCT", path, sectionFile)) {
    return nullptr;
  }

  uint8_t version = 0;
  serialization::readPod(sectionFile, version);
  if (version != SECTION_FILE_VERSION) {
    sectionFile.close();
    return nullptr;
  }

  int storedFontId = 0;
  float storedLineCompression = 1.0f;
  float storedWordSpacing = 1.0f;
  bool storedExtraParagraphSpacing = false;
  uint8_t storedParagraphAlignment = 0;
  uint16_t storedViewportWidth = 0;
  uint16_t storedViewportHeight = 0;
  bool storedHyphenationEnabled = false;
  bool storedRespectCssIndent = false;
  bool storedBionicReadingEnabled = false;
  bool storedHideWatermark = false;
  uint32_t storedHyphenationSignature = 0;
  uint16_t storedPageCount = 0;
  uint32_t storedLutOffset = 0;

  serialization::readPod(sectionFile, storedFontId);
  serialization::readPod(sectionFile, storedLineCompression);
  serialization::readPod(sectionFile, storedWordSpacing);
  serialization::readPod(sectionFile, storedExtraParagraphSpacing);
  serialization::readPod(sectionFile, storedParagraphAlignment);
  serialization::readPod(sectionFile, storedViewportWidth);
  serialization::readPod(sectionFile, storedViewportHeight);
  serialization::readPod(sectionFile, storedHyphenationEnabled);
  serialization::readPod(sectionFile, storedRespectCssIndent);
  serialization::readPod(sectionFile, storedBionicReadingEnabled);
  serialization::readPod(sectionFile, storedHideWatermark);
  serialization::readPod(sectionFile, storedHyphenationSignature);
  serialization::readPod(sectionFile, storedPageCount);
  serialization::readPod(sectionFile, storedLutOffset);

  if (storedPageCount == 0 || storedLutOffset == 0 || pageNumber >= static_cast<int>(storedPageCount)) {
    sectionFile.close();
    return nullptr;
  }

  uint32_t pagePos = 0;
  sectionFile.seek(storedLutOffset + sizeof(uint32_t) * pageNumber);
  serialization::readPod(sectionFile, pagePos);
  if (pagePos == 0) {
    sectionFile.close();
    return nullptr;
  }

  sectionFile.seek(pagePos);
  auto page = Page::deserialize(sectionFile);
  sectionFile.close();
  return page;
}

/**
 * Creates a new section file by parsing the HTML content and building pages.
 * Streams chapter HTML directly from the EPUB into Expat, so pagination can
 * begin before the entire chapter has been materialized on the SD card.
 * Images are converted during layout unless skipImages is true.
 *
 * @param fontId Font identifier for text rendering
 * @param headerFontId Font identifier for header rendering
 * @param lineCompression Line spacing factor
 * @param extraParagraphSpacing Whether to add extra spacing between paragraphs
 * @param paragraphAlignment Default paragraph alignment
 * @param viewportWidth Available width for layout
 * @param viewportHeight Available height for layout
 * @param hyphenationEnabled Whether hyphenation is enabled
 * @param popupFn Optional callback for progress popups during image conversion
 * @param skipImages If true, skip processing new images and only use existing cached images
 * @return true if section file was successfully created, false otherwise
 */
bool Section::createSectionFile(const int fontId, const int headerFontId, const int maxFontId,
                                const float lineCompression, const float wordSpacing, const bool extraParagraphSpacing,
                                const uint8_t paragraphAlignment, const uint16_t viewportWidth,
                                const uint16_t viewportHeight, const bool hyphenationEnabled,
                                const bool respectCssParagraphIndent, const bool bionicReadingEnabled,
                                const std::function<void()>& popupFn, bool skipImages,
                                const std::function<void(Page&, uint16_t)>& pageBuiltFn,
                                const bool warmImageDisplayCache, const ImageRenderMode warmImageRenderMode,
                                const bool warmImageQuality, const int warmImageYOffset,
                                const bool hideWatermark) {
  // Serialize the section-file transaction with the parser and cache tasks.
  // The mutex is recursive, so page callbacks and EPUB item reads remain safe.
  EpubImagePrefetch::IoLock ioLock;
  clearPageCache();
  pageOffsets.clear();
  pageCount = 0;
  const auto localPath = epub->getSpineItem(spineIndex).href;

  std::string contentBasePath = "";
  size_t lastSlash = localPath.find_last_of('/');
  if (lastSlash != std::string::npos) {
    contentBasePath = localPath.substr(0, lastSlash);
  }

  SdMan.mkdir((epub->getCachePath() + "/sections").c_str());

  std::vector<uint32_t> lut;

  ChapterHtmlSlimParser visitor(
      localPath, *epub, epub->getCachePath(), contentBasePath, renderer, fontId, headerFontId, maxFontId,
      lineCompression, wordSpacing, extraParagraphSpacing, paragraphAlignment, viewportWidth, viewportHeight,
      hyphenationEnabled, respectCssParagraphIndent, bionicReadingEnabled,
      [this, &lut, &pageBuiltFn](std::unique_ptr<Page> page) {
        lut.emplace_back(this->onPageComplete(std::move(page), pageBuiltFn));
      },
      warmImageDisplayCache, warmImageRenderMode, warmImageQuality, warmImageYOffset, popupFn, hideWatermark);

  visitor.internalPath = localPath;

  Hyphenator::setPreferredLanguage(epub->getLanguage());

  if (!SdMan.openFileForWrite("SCT", filePath, file)) return false;

  writeSectionFileHeader(fontId, lineCompression, wordSpacing, extraParagraphSpacing, paragraphAlignment, viewportWidth,
                         viewportHeight, hyphenationEnabled, respectCssParagraphIndent, bionicReadingEnabled,
                         hideWatermark);

  bool success = false;
  try {
    success = visitor.parseAndBuildPages(skipImages);
  } catch (const std::bad_alloc& e) {
#if defined(ARDUINO_ARCH_ESP32)
    INX_SERIAL.printf("[%lu] [SCT] createSectionFile: OOM while parsing spine=%d href=%s (%s) heap=%u psram=%u largest=%u\n",
                  millis(), spineIndex, localPath.c_str(), e.what(), static_cast<unsigned>(ESP.getFreeHeap()),
                  static_cast<unsigned>(heap_caps_get_free_size(MALLOC_CAP_SPIRAM)),
                  static_cast<unsigned>(heap_caps_get_largest_free_block(MALLOC_CAP_8BIT)));
#else
    INX_SERIAL.printf("[%lu] [SCT] createSectionFile: OOM while parsing spine=%d href=%s (%s)\n", millis(), spineIndex,
                  localPath.c_str(), e.what());
#endif
    success = false;
  } catch (const std::exception& e) {
    INX_SERIAL.printf("[%lu] [SCT] createSectionFile: exception while parsing spine=%d href=%s (%s)\n", millis(),
                  spineIndex, localPath.c_str(), e.what());
    success = false;
  } catch (...) {
    INX_SERIAL.printf("[%lu] [SCT] createSectionFile: unknown exception while parsing spine=%d href=%s\n", millis(),
                  spineIndex, localPath.c_str());
    success = false;
  }
  if (!success) {
    INX_SERIAL.printf(
        "[%lu] [SCT] createSectionFile: parser returned false spine=%d href=%s file=%s book=%s title=%s pages=%u "
        "\n",
        millis(), spineIndex, localPath.c_str(), filePath.c_str(), epub->getPath().c_str(), epub->getTitle().c_str(),
        static_cast<unsigned>(pageCount));
    file.close();
    SdMan.remove(filePath.c_str());
    return false;
  }

  if (pageCount == 0) {
    INX_SERIAL.printf("[%lu] [SCT] createSectionFile: zero-page section spine=%d href=%s book=%s title=%s\n", millis(),
                  spineIndex, localPath.c_str(), epub->getPath().c_str(), epub->getTitle().c_str());
    file.close();
    SdMan.remove(filePath.c_str());
    return false;
  }

  for (const uint32_t& pos : lut) {
    if (pos == 0) {
      INX_SERIAL.printf("[%lu] [SCT] createSectionFile: invalid LUT entry (page offset 0) spine=%d — discarding section\n",
                    millis(), spineIndex);
      file.close();
      SdMan.remove(filePath.c_str());
      return false;
    }
  }

  {
    EpubImagePrefetch::IoLock ioLock;
    const uint32_t lutOffset = file.position();
    for (const uint32_t& pos : lut) {
      serialization::writePod(file, pos);
    }
    file.seek(HEADER_SIZE - sizeof(uint32_t) - sizeof(pageCount));
    serialization::writePod(file, pageCount);
    serialization::writePod(file, lutOffset);
    file.close();
  }
  // Keep image dimensions in the active session. Persisting the image cache
  // during book open adds another SD write/rename transaction.
  return true;
}

bool Section::beginProgressiveSectionFile(const int fontId, const int headerFontId, const int maxFontId,
                                           const float lineCompression, const float wordSpacing,
                                           const bool extraParagraphSpacing, const uint8_t paragraphAlignment,
                                           const uint16_t viewportWidth, const uint16_t viewportHeight,
                                           const bool hyphenationEnabled, const bool respectCssParagraphIndent,
                                           const bool bionicReadingEnabled, const bool skipImages,
                                           const bool hideWatermark) {
  if (!epub || progressiveActive_) return false;

  const std::string localPath = epub->getSpineItem(spineIndex).href;
  if (localPath.empty()) return false;

  EpubImagePrefetch::IoLock ioLock;
  if (file) file.close();
  progressiveFilePath_.clear();
  SdMan.mkdir((epub->getCachePath() + "/sections").c_str());

  clearPageCache();
  pageOffsets.clear();
  progressivePageOffsets_.clear();
  progressivePageFiles_.clear();
  progressivePages_.clear();
  progressiveSegmentIndex_ = 0;
  progressiveSegmentTargetBytes_ = 0;
  progressiveNextSegmentBoundary_ = 0;
  progressivePageOffsets_.reserve(MAX_CACHED_PAGE_OFFSETS);
  pageCount = 0;
  progressiveBytesRead_ = 0;
  progressiveParseMs_ = 0;
  progressiveSerializeMs_ = 0;
  progressivePagesSinceSync_ = 0;
  progressiveFileDirty_ = false;
  progressiveWriteFailed_ = false;
  progressivePsramMode_ = true;
  progressiveFontId_ = fontId;
  progressiveLineCompression_ = lineCompression;
  progressiveWordSpacing_ = wordSpacing;
  progressiveExtraParagraphSpacing_ = extraParagraphSpacing;
  progressiveParagraphAlignment_ = paragraphAlignment;
  progressiveViewportWidth_ = viewportWidth;
  progressiveViewportHeight_ = viewportHeight;
  progressiveHyphenationEnabled_ = hyphenationEnabled;
  progressiveRespectCssIndent_ = respectCssParagraphIndent;
  progressiveBionicReadingEnabled_ = bionicReadingEnabled;
  progressiveHideWatermark_ = hideWatermark;

  std::string contentBasePath;
  const size_t lastSlash = localPath.find_last_of('/');
  if (lastSlash != std::string::npos) contentBasePath = localPath.substr(0, lastSlash);

  progressiveParser_ = std::unique_ptr<ChapterHtmlSlimParser>(new ChapterHtmlSlimParser(
      localPath, *epub, epub->getCachePath(), contentBasePath, renderer, fontId, headerFontId, maxFontId,
      lineCompression, wordSpacing, extraParagraphSpacing, paragraphAlignment, viewportWidth, viewportHeight,
      hyphenationEnabled, respectCssParagraphIndent, bionicReadingEnabled,
      [this](std::unique_ptr<Page> page) {
        const uint16_t pagesBefore = pageCount;
        onPageComplete(std::move(page), nullptr);
        if (pageCount > pagesBefore && progressiveParser_) {
        }
      }, false,
      ImageRenderMode::OneBit, false, 0, nullptr, hideWatermark));
  progressiveParser_->internalPath = localPath;
  Hyphenator::setPreferredLanguage(epub->getLanguage());
  if (!progressiveParser_->beginParse(skipImages)) {
    progressiveParser_.reset();
    progressiveFilePath_.clear();
    return false;
  }




  progressiveSourcePath_ = localPath;
  progressiveItemStream_.reset();
  progressiveXml_.reset();
  progressiveXmlLoaded_ = false;
  progressiveXmlOffset_ = 0;
  progressiveActive_ = true;
  progressivePartial_ = false;
  return true;
}

bool Section::closeProgressiveFile() {
  if (!progressiveActive_) return false;
  if (progressivePsramMode_) return true;
  if (progressiveFilePath_.empty()) return false;





  if (!progressivePsramMode_ && !file) {
    INX_SERIAL.printf("[%lu] [SCT][PROGRESSIVE] handoff file already closed path=%s\n", millis(),
                      progressiveFilePath_.c_str());
    return true;
  }
  EpubImagePrefetch::IoLock ioLock;
  file.sync();
  progressivePagesSinceSync_ = 0;
  progressiveFileDirty_ = false;
  INX_SERIAL.printf("[%lu] [SCT][PROGRESSIVE] handoff keeps writer open path=%s\n", millis(),
                    progressiveFilePath_.c_str());
  return true;
}

bool Section::persistProgressivePages() {
  if (!progressivePsramMode_ || progressivePages_.empty() || progressiveWriteFailed_) return false;

  EpubImagePrefetch::IoLock ioLock;
  const std::string tempPath = filePath + ".resume.tmp";
  const std::string backupPath = filePath + ".bak";
  if (SdMan.exists(tempPath.c_str()) && !SdMan.remove(tempPath.c_str())) return false;

  FsFile output;
  if (!SdMan.openFileForWrite("SCT", tempPath, output)) return false;
  file = std::move(output);
  pageCount = static_cast<uint16_t>(std::min<size_t>(progressivePages_.size(), UINT16_MAX));
  writeSectionFileHeader(progressiveFontId_, progressiveLineCompression_, progressiveWordSpacing_,
                         progressiveExtraParagraphSpacing_, progressiveParagraphAlignment_, progressiveViewportWidth_,
                         progressiveViewportHeight_, progressiveHyphenationEnabled_, progressiveRespectCssIndent_,
                         progressiveBionicReadingEnabled_, progressiveHideWatermark_);
  progressivePageOffsets_.clear();
  progressivePageOffsets_.reserve(pageCount);
  bool ok = true;
  for (uint16_t index = 0; index < pageCount; ++index) {
    progressivePageOffsets_.push_back(file.position());
    if (!progressivePages_[index] || !progressivePages_[index]->serialize(file)) {
      ok = false;
      break;
    }
  }
  if (ok) {
    const uint32_t lutOffset = file.position();
    for (const uint32_t position : progressivePageOffsets_) serialization::writePod(file, position);
    file.sync();
    file.close();
    FsFile finalized = SdMan.open(tempPath.c_str(), O_RDWR);
    ok = finalized && finalized.seek(HEADER_SIZE - sizeof(uint32_t) - sizeof(pageCount)) &&
         finalized.write(reinterpret_cast<const uint8_t*>(&pageCount), sizeof(pageCount)) == sizeof(pageCount) &&
         finalized.write(reinterpret_cast<const uint8_t*>(&lutOffset), sizeof(lutOffset)) == sizeof(lutOffset);
    if (finalized) {
      finalized.sync();
      finalized.close();
    }
  } else {
    file.close();
  }
  if (!ok) {
    SdMan.remove(tempPath.c_str());
    return false;
  }

  const bool hadOld = SdMan.exists(filePath.c_str());
  if (hadOld) {
    if (SdMan.exists(backupPath.c_str()) && !SdMan.remove(backupPath.c_str())) {
      SdMan.remove(tempPath.c_str());
      return false;
    }
    if (!SdMan.rename(filePath.c_str(), backupPath.c_str())) {
      SdMan.remove(tempPath.c_str());
      return false;
    }
  }
  if (!SdMan.rename(tempPath.c_str(), filePath.c_str())) {
    if (hadOld && !SdMan.exists(filePath.c_str())) SdMan.rename(backupPath.c_str(), filePath.c_str());
    SdMan.remove(tempPath.c_str());
    return false;
  }
  if (hadOld && SdMan.exists(backupPath.c_str())) SdMan.remove(backupPath.c_str());
  INX_SERIAL.printf("[%lu] [SCT][PROGRESSIVE-PSRAM] persisted resume cache spine=%d pages=%u\n", millis(), spineIndex,
                    static_cast<unsigned>(pageCount));
  return true;
}

bool Section::pumpProgressive(const uint32_t budgetMs) {
  if (progressivePumpInFlight_.exchange(true, std::memory_order_acquire)) {
    INX_SERIAL.printf("[%lu] [SCT][PROGRESSIVE] pump reentry blocked spine=%d pages=%u\n", millis(), spineIndex,
                      static_cast<unsigned>(pageCount));
    return pageCount > 0;
  }
  struct PumpGuard final {
    std::atomic<bool>& active;
    ~PumpGuard() { active.store(false, std::memory_order_release); }
  } pumpGuard{progressivePumpInFlight_};

  if (!progressiveActive_ || !progressiveParser_ || progressiveSourcePath_.empty()) return false;




  constexpr uint16_t kPagesPerPump = 4;
  const uint16_t pagesAtPumpStart = pageCount;

  INX_SERIAL.printf("[%lu] [SCT][PROGRESSIVE] pump begin spine=%d pages=%u offsets=%u file=%d dirty=%d\n", millis(),
                    spineIndex, static_cast<unsigned>(pageCount),
                    static_cast<unsigned>(progressivePageOffsets_.size()), file ? 1 : 0,
                    progressiveFileDirty_ ? 1 : 0);

#if defined(ARDUINO_ARCH_ESP32)


  const size_t kChunkBytes = budgetMs >= 16 ? 16 * 1024 : (budgetMs >= 4 ? 2 * 1024 : 1024);
#else
  const size_t kChunkBytes = budgetMs >= 16 ? 32 * 1024 : (budgetMs >= 4 ? 8 * 1024 : 2 * 1024);
#endif

  const std::string backupPath = filePath + ".bak";
  const auto fail = [this, &backupPath]() {
    INX_SERIAL.printf("[%lu] [SCT][PROGRESSIVE] pump failure spine=%d pages=%u offsets=%u source=%s xml_offset=%lu parser=%d hideWatermark=%d\n", millis(),
                      spineIndex, static_cast<unsigned>(pageCount),
                      static_cast<unsigned>(progressivePageOffsets_.size()), progressiveSourcePath_.c_str(),
                      static_cast<unsigned long>(progressiveXmlOffset_), progressiveParser_ ? 1 : 0,
                      progressiveHideWatermark_ ? 1 : 0);
    if (progressiveParser_) progressiveParser_->cancelParse();
    progressiveParser_.reset();
    progressiveItemStream_.reset();
    progressiveXml_.reset();
    progressiveXmlLoaded_ = false;
    progressiveSourcePath_.clear();
    progressiveXmlOffset_ = 0;
    progressivePagesSinceSync_ = 0;
    progressiveFileDirty_ = false;
    progressiveActive_ = false;
    EpubImagePrefetch::IoLock ioLock;
    if (file) file.close();
    if (!progressiveFilePath_.empty()) {
      INX_SERIAL.printf("[%lu] [SCT][PROGRESSIVE] preserving failed partial file: %s\n", millis(),
                        progressiveFilePath_.c_str());
    }



    if (!SdMan.exists(filePath.c_str()) && SdMan.exists(backupPath.c_str())) {
      SdMan.rename(backupPath.c_str(), filePath.c_str());
    }
    progressivePartial_ = (!progressivePages_.empty() || !progressivePageOffsets_.empty()) && pageCount > 0;
    lutOffset = 0;
    return false;
  };

  if (progressiveWriteFailed_) {
    INX_SERIAL.printf("[%lu] [SCT][PROGRESSIVE] aborting after write failure spine=%d pages=%u\n", millis(), spineIndex,
                      static_cast<unsigned>(pageCount));
    return fail();
  }



  if (budgetMs == 0) return pageCount > 0;

#if defined(ARDUINO_ARCH_ESP32)
  if (progressivePsramMode_ && heap_caps_get_free_size(MALLOC_CAP_SPIRAM) < 512 * 1024) {
    INX_SERIAL.printf("[%lu] [SCT][PROGRESSIVE-PSRAM] stopping before OOM spine=%d pages=%u free_psram=%u\n", millis(),
                      spineIndex, static_cast<unsigned>(pageCount),
                      static_cast<unsigned>(heap_caps_get_free_size(MALLOC_CAP_SPIRAM)));
    return fail();
  }
#endif

  if (!progressivePsramMode_ && !file) {
    EpubImagePrefetch::IoLock ioLock;
    file = SdMan.open(progressiveFilePath_.c_str(), O_RDWR);
    if (!file || !file.seek(file.size())) {
      INX_SERIAL.printf("[%lu] [SCT] progressive file reopen failed spine=%d path=%s\n", millis(), spineIndex,
                        progressiveFilePath_.c_str());
      return fail();
    }
  }

  // Keep the progressive path genuinely incremental.  Reading the complete
  // ZIP entry here made the first pump hold the layout/SD path for the whole
  // chapter, which blocked page turns while the log only showed "layout busy".
  if (!progressiveItemStream_) {
    progressiveItemStream_ = epub->openItemStream(progressiveSourcePath_);
    if (!progressiveItemStream_) {
      INX_SERIAL.printf("[%lu] [SCT] progressive item stream open failed spine=%d path=%s\n", millis(), spineIndex,
                        progressiveSourcePath_.c_str());
      return fail();
    }
  }

  const uint32_t parseStart = millis();
  ProgressiveParseSink sink(*progressiveParser_);
  Epub::ItemStream::Result streamResult = Epub::ItemStream::Result::Error;
  try {
    streamResult = progressiveItemStream_->pump(sink, kChunkBytes);
  } catch (const std::bad_alloc&) {
    INX_SERIAL.printf("[%lu] [SCT][PROGRESSIVE-PSRAM] parser allocation failed spine=%d pages=%u\n", millis(),
                      spineIndex, static_cast<unsigned>(pageCount));
    return fail();
  } catch (...) {
    INX_SERIAL.printf("[%lu] [SCT][PROGRESSIVE-PSRAM] parser exception spine=%d pages=%u\n", millis(), spineIndex,
                      static_cast<unsigned>(pageCount));
    return fail();
  }
  if (streamResult == Epub::ItemStream::Result::Error || !sink.ok()) {
    INX_SERIAL.printf("[%lu] [SCT] progressive item stream failed spine=%d pages=%u bytes=%lu\n", millis(), spineIndex,
                      static_cast<unsigned>(pageCount), static_cast<unsigned long>(sink.bytes()));
    return fail();
  }
  if (progressiveWriteFailed_ && !progressivePsramMode_) {
    INX_SERIAL.printf("[%lu] [SCT][PROGRESSIVE] parser stopped after page write failure spine=%d pages=%u\n", millis(),
                      spineIndex, static_cast<unsigned>(pageCount));
    return fail();
  }
  progressiveParseMs_ += millis() - parseStart;
  progressiveXmlOffset_ += sink.bytes();
  progressiveBytesRead_ += sink.bytes();
  if (pageCount >= pagesAtPumpStart + kPagesPerPump || streamResult == Epub::ItemStream::Result::More) {
    return pageCount > 0;
  }
  progressiveItemStream_.reset();
  bool finishOk = false;
  try {
    finishOk = progressiveParser_->finishParse();
  } catch (const std::bad_alloc&) {
    INX_SERIAL.printf("[%lu] [SCT][PROGRESSIVE-PSRAM] final parser allocation failed spine=%d pages=%u\n", millis(),
                      spineIndex, static_cast<unsigned>(pageCount));
    return fail();
  } catch (...) {
    INX_SERIAL.printf("[%lu] [SCT][PROGRESSIVE-PSRAM] final parser exception spine=%d pages=%u\n", millis(), spineIndex,
                      static_cast<unsigned>(pageCount));
    return fail();
  }
  if (!finishOk || (!progressivePsramMode_ && progressiveWriteFailed_) || pageCount == 0) return fail();

  if (progressivePsramMode_) {
    INX_SERIAL.printf("[%lu] [SCT][PROGRESSIVE-PSRAM] complete spine=%d pages=%u storage=memory-only\n", millis(),
                      spineIndex, static_cast<unsigned>(pageCount));
    progressiveParser_.reset();
    progressiveItemStream_.reset();
    progressiveXml_.reset();
    progressiveXmlLoaded_ = false;
    progressiveSourcePath_.clear();
    progressiveXmlOffset_ = 0;
    progressiveFilePath_.clear();
    progressiveActive_ = false;
    progressivePartial_ = false;
    return true;
  }

  EpubImagePrefetch::IoLock ioLock;



  if (progressiveSegmentIndex_ > 0) {
    if (file) {
      file.sync();
      file.close();
    }
    const std::string mergedPath = filePath + ".merged";
    if (SdMan.exists(mergedPath.c_str())) SdMan.remove(mergedPath.c_str());
    FsFile merged = SdMan.open(mergedPath.c_str(), O_RDWR | O_CREAT | O_TRUNC);
    if (!merged) return fail();
    std::vector<std::string> segments;
    for (const std::string& path : progressivePageFiles_) {
      if (segments.empty() || segments.back() != path) segments.push_back(path);
    }
    std::vector<uint32_t> segmentBases;
    uint32_t mergedSize = 0;
    std::array<uint8_t, 4096> copyBuffer{};
    for (const std::string& path : segments) {
      segmentBases.push_back(mergedSize);
      FsFile source = SdMan.open(path.c_str(), O_RDONLY);
      if (!source) {
        merged.close();
        return fail();
      }
      while (source.available()) {
        const size_t got = source.read(copyBuffer.data(), copyBuffer.size());
        if (got == 0 || merged.write(copyBuffer.data(), got) != got) {
          source.close();
          merged.close();
          return fail();
        }
        mergedSize += got;
      }
      source.close();
    }
    file = std::move(merged);
    for (size_t i = 0; i < progressivePageOffsets_.size(); ++i) {
      size_t segment = 0;
      while (segment + 1 < segments.size() && progressivePageFiles_[i] != segments[segment]) ++segment;
      progressivePageOffsets_[i] += segmentBases[segment];
    }
    progressiveFilePath_ = mergedPath;
  }
  lutOffset = file.position();
  for (const uint32_t position : progressivePageOffsets_) serialization::writePod(file, position);
  file.sync();
  file.close();






  FsFile finalized = SdMan.open(progressiveFilePath_.c_str(), O_RDWR);
  const bool headerPatched = finalized && finalized.seek(HEADER_SIZE - sizeof(uint32_t) - sizeof(pageCount)) &&
                             finalized.write(reinterpret_cast<const uint8_t*>(&pageCount), sizeof(pageCount)) ==
                                 sizeof(pageCount) &&
                             finalized.write(reinterpret_cast<const uint8_t*>(&lutOffset), sizeof(lutOffset)) ==
                                 sizeof(lutOffset);
  if (!headerPatched) {
    INX_SERIAL.printf("[%lu] [SCT] next chapter prefetch header finalize failed spine=%d pages=%u\n", millis(),
                      spineIndex, static_cast<unsigned>(pageCount));
    if (finalized) finalized.close();
    return fail();
  }
  finalized.sync();
  finalized.close();

  INX_SERIAL.printf("[%lu] [SCT] progressive timing spine=%d bytes=%lu pages=%u parse=%lu ms serialize=%lu ms\n",
                    millis(), spineIndex, static_cast<unsigned long>(progressiveBytesRead_),
                    static_cast<unsigned>(pageCount), static_cast<unsigned long>(progressiveParseMs_),
                    static_cast<unsigned long>(progressiveSerializeMs_));





  if (SdMan.exists(backupPath.c_str()) && !SdMan.remove(backupPath.c_str())) {
    INX_SERIAL.printf("[%lu] [SCT] next chapter prefetch stale backup cleanup failed spine=%d\n", millis(), spineIndex);
    return fail();
  }
  const bool hadOld = SdMan.exists(filePath.c_str());
  if (hadOld && !SdMan.rename(filePath.c_str(), backupPath.c_str())) {
    INX_SERIAL.printf("[%lu] [SCT] next chapter prefetch backup rename failed spine=%d\n", millis(), spineIndex);
    return fail();
  }
  if (!SdMan.rename(progressiveFilePath_.c_str(), filePath.c_str())) {
    INX_SERIAL.printf("[%lu] [SCT] next chapter prefetch publish failed spine=%d pages=%u\n", millis(), spineIndex,
                      static_cast<unsigned>(pageCount));
    return fail();
  }
  if (hadOld && SdMan.exists(backupPath.c_str()) && !SdMan.remove(backupPath.c_str())) {


    INX_SERIAL.printf("[%lu] [SCT] next chapter prefetch backup cleanup deferred spine=%d\n", millis(), spineIndex);
  }



  progressiveParser_.reset();
  progressiveItemStream_.reset();
  progressiveXml_.reset();
  progressiveXmlLoaded_ = false;
  progressiveSourcePath_.clear();
  progressiveXmlOffset_ = 0;
  progressiveFilePath_.clear();
  progressiveActive_ = false;
  return true;
}

/**
 * Loads a specific page from the section file.
 * Uses the look-up table to locate and deserialize the requested page.
 *
 * @return Section-owned page, or nullptr on failure
 */
Page* Section::loadPage(const int pageIndex) {



  EpubImagePrefetch::IoLock ioLock;

  const bool psramPages = static_cast<size_t>(pageIndex) < progressivePages_.size();
  if (psramPages) return progressivePages_[static_cast<size_t>(pageIndex)].get();
  const bool progressive = progressiveActive_ || progressivePartial_;
  const size_t availablePages = progressive ? progressivePageOffsets_.size() : pageCount;
  if (pageIndex < 0 || static_cast<size_t>(pageIndex) >= availablePages) {
    return nullptr;
  }

  for (CachedPage& entry : pageCache) {
    if (entry.page && entry.pageIndex == pageIndex) {
      entry.usedAt = ++pageCacheClock;
      return entry.page.get();
    }
  }

  if (!file) {
    if (progressive) {
      file = SdMan.open(progressiveFilePath_.c_str(), O_RDWR);
      if (!file || !file.seek(file.size())) return nullptr;
    } else if (!SdMan.openFileForRead("SCT", filePath, file)) {
      return nullptr;
    }
  }

  uint32_t pagePos = 0;
  FsFile* readFile = &file;
  FsFile progressiveReadFile;
  bool progressiveWriterClosed = false;
  uint32_t progressiveWritePosition = 0;
  if (progressive) {
    if (progressiveFileDirty_) {
      file.sync();
      progressivePagesSinceSync_ = 0;
      progressiveFileDirty_ = false;
    }
    progressiveWritePosition = file.size();
    pagePos = progressivePageOffsets_[static_cast<size_t>(pageIndex)];
    const std::string pageFile = pageIndex < static_cast<int>(progressivePageFiles_.size())
                                     ? progressivePageFiles_[static_cast<size_t>(pageIndex)]
                                     : progressiveFilePath_;





    file.close();
    progressiveWriterClosed = true;
    progressiveReadFile = SdMan.open(pageFile.c_str(), O_RDONLY);
    if (!progressiveReadFile) {
      if (progressiveWriterClosed) {
        file = SdMan.open(progressiveFilePath_.c_str(), O_RDWR);
        if (file && file.seek(file.size())) {
          progressiveWriterClosed = false;
        } else {
          progressiveWriteFailed_ = true;
        }
      } else {
        progressiveWriteFailed_ = true;
      }
      INX_SERIAL.printf("[%lu] [SCT][PROGRESSIVE-READ] fresh handle open failed page=%d path=%s writer=%s\n", millis(),
                        pageIndex, pageFile.c_str(), progressiveFilePath_.c_str());
      return nullptr;
    }
    readFile = &progressiveReadFile;
  } else if (pageIndex < static_cast<int>(pageOffsets.size())) {
    pagePos = pageOffsets[pageIndex];
  } else {
    if (lutOffset == 0) {
      file.seek(HEADER_SIZE - sizeof(uint32_t));
      serialization::readPod(file, lutOffset);
    }
    file.seek(lutOffset + sizeof(uint32_t) * pageIndex);
    serialization::readPod(file, pagePos);
  }

  if (pagePos == 0) {
    if (progressiveReadFile) progressiveReadFile.close();
    if (progressiveWriterClosed) {
      file = SdMan.open(progressiveFilePath_.c_str(), O_RDWR);
      if (!file || !file.seek(file.size())) progressiveWriteFailed_ = true;
    }
    return nullptr;
  }

  if (!readFile->seek(pagePos)) {
    if (progressiveReadFile) progressiveReadFile.close();
    if (progressiveWriterClosed) {
      file = SdMan.open(progressiveFilePath_.c_str(), O_RDWR);
      if (!file || !file.seek(file.size())) progressiveWriteFailed_ = true;
    }
    INX_SERIAL.printf("[%lu] [SCT][PROGRESSIVE-READ] seek failed page=%d pos=%lu size=%lu\n", millis(), pageIndex,
                      static_cast<unsigned long>(pagePos), static_cast<unsigned long>(file.size()));
    return nullptr;
  }
  auto page = Page::deserialize(*readFile);
  if (progressiveReadFile) progressiveReadFile.close();
  if (progressiveWriterClosed) {
    file = SdMan.open(progressiveFilePath_.c_str(), O_RDWR);
    if (!file || !file.seek(file.size())) progressiveWriteFailed_ = true;
  } else if (progressive) {
    file.seek(progressiveWritePosition);
  }
  if (!page) {
    if (progressive) {
      uint8_t raw[8] = {};
      const uint32_t endPosition = file.position();
      const bool rawSeek = file.seek(pagePos);
      const size_t rawRead = rawSeek ? file.read(raw, sizeof(raw)) : 0;
      file.seek(endPosition);
      INX_SERIAL.printf(
          "[%lu] [SCT][PROGRESSIVE-READ] deserialize failed page=%d pos=%lu size=%lu available=%u raw=%u "
          "bytes=%02X %02X %02X %02X %02X %02X %02X %02X\n",
          millis(), pageIndex, static_cast<unsigned long>(pagePos), static_cast<unsigned long>(file.size()),
          static_cast<unsigned>(progressivePageOffsets_.size()), static_cast<unsigned>(rawRead), raw[0], raw[1], raw[2],
          raw[3], raw[4], raw[5], raw[6], raw[7]);
    }
    return nullptr;
  }
  if (epub) {
    page->bindEpub(epub);
  }

  CachedPage* victim = &pageCache.front();
  for (CachedPage& entry : pageCache) {
    if (!entry.page) {
      victim = &entry;
      break;
    }
    if (entry.usedAt < victim->usedAt) {
      victim = &entry;
    }
  }
  victim->page = std::move(page);
  victim->pageIndex = pageIndex;
  victim->usedAt = ++pageCacheClock;

  return victim->page.get();
}

Page* Section::loadPageFromSectionFile() { return loadPage(currentPage); }

bool Section::preloadPage(const int pageIndex) { return loadPage(pageIndex) != nullptr; }

/**
 * Removes the section file from the filesystem.
 *
 * @return true if file was successfully removed or didn't exist, false on error
 */
bool Section::clearCache() const {
  EpubImagePrefetch::IoLock ioLock;
  if (SdMan.exists(filePath.c_str())) {
    return SdMan.remove(filePath.c_str());
  }
  return true;
}
