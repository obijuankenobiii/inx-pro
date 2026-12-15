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



// 110: heading margin must not push a first-child chapter banner down.
// Metalio uses a larger EPUB body-image extraction profile; invalidate its
// serialized pages so they do not retain paths and dimensions from 500x820.
#if defined(FREEINK_DEVICE_METALIO_EINK4_PLUS) && FREEINK_DEVICE_METALIO_EINK4_PLUS
constexpr uint8_t SECTION_FILE_VERSION = 111;
#else
constexpr uint8_t SECTION_FILE_VERSION = 110;
#endif


constexpr uint32_t HEADER_SIZE = sizeof(uint8_t) + sizeof(int) + sizeof(float) + sizeof(float) + sizeof(bool) +
                                 sizeof(uint8_t) + sizeof(uint16_t) + sizeof(uint16_t) + sizeof(bool) + sizeof(bool) +
                                 sizeof(bool) + sizeof(uint32_t) + sizeof(uint16_t) + sizeof(uint32_t);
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
  ProgressiveXmlSink(std::vector<uint8_t, EpubPsramAllocator<uint8_t>>& buffer, const size_t expected)
      : buffer_(buffer), expected_(expected) {}

  size_t write(const uint8_t* data, const size_t size) override {
    if (!data || size == 0 || size > expected_ - written_) return 0;
    std::memcpy(buffer_.data() + written_, data, size);
    written_ += size;
    return size;
  }

  size_t write(const uint8_t value) override { return write(&value, 1); }
  size_t written() const { return written_; }

 private:
  std::vector<uint8_t, EpubPsramAllocator<uint8_t>>& buffer_;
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
  // Release the ZIP stream before touching the partial section file. Keeping
  // the stream alive while removing .part can leave the SD/ZIP backend with
  // an active handle during activity teardown.
  progressiveItemStream_.reset();
  progressiveXml_.reset();
  progressiveSourcePath_.clear();
  progressiveXmlOffset_ = 0;
  const bool removeIncompleteProgressive = progressiveActive_;
  const std::string incompleteProgressivePath = progressiveFilePath_;
  progressiveActive_ = false;
  progressiveFilePath_.clear();
  clearPageCache();
  EpubImagePrefetch::IoLock ioLock;
  if (file) {
    file.close();
  }
  if (removeIncompleteProgressive && !incompleteProgressivePath.empty()) {
    SdMan.remove(incompleteProgressivePath.c_str());
  }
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
  if (!file) {
    INX_SERIAL.printf("[%lu] [SCT] File not open for writing page %d\n", millis(), pageCount);
    progressiveWriteFailed_ = progressiveActive_;
    return 0;
  }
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
  // Keep the partial chapter readable without forcing an SD sync for every
  // page. The foreground uses the same open handle, so sync periodically and
  // again whenever a reader needs an uncached record.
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
                                     const bool bionicReadingEnabled) {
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
                              const bool bionicReadingEnabled) {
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
    clearCache();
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
  settingsMatch &= (storedHyphenationSignature == Hyphenator::cacheSignature());

  if (!settingsMatch) {
    file.close();
    clearCache();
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
    clearCache();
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
    clearCache();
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
                                const bool warmImageQuality, const int warmImageYOffset) {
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
      warmImageDisplayCache, warmImageRenderMode, warmImageQuality, warmImageYOffset, popupFn);

  visitor.internalPath = localPath;

  Hyphenator::setPreferredLanguage(epub->getLanguage());

  if (!SdMan.openFileForWrite("SCT", filePath, file)) return false;

  writeSectionFileHeader(fontId, lineCompression, wordSpacing, extraParagraphSpacing, paragraphAlignment, viewportWidth,
                         viewportHeight, hyphenationEnabled, respectCssParagraphIndent, bionicReadingEnabled);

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
  epub->flushImageMetadata();
  return true;
}

bool Section::beginProgressiveSectionFile(const int fontId, const int headerFontId, const int maxFontId,
                                           const float lineCompression, const float wordSpacing,
                                           const bool extraParagraphSpacing, const uint8_t paragraphAlignment,
                                           const uint16_t viewportWidth, const uint16_t viewportHeight,
                                           const bool hyphenationEnabled, const bool respectCssParagraphIndent,
                                           const bool bionicReadingEnabled, const bool skipImages) {
  if (!epub || progressiveActive_) return false;

  const std::string localPath = epub->getSpineItem(spineIndex).href;
  if (localPath.empty()) return false;

  EpubImagePrefetch::IoLock ioLock;
  if (file) file.close();
  SdMan.mkdir((epub->getCachePath() + "/sections").c_str());
  progressiveFilePath_ = filePath + ".part";
  if (SdMan.exists(progressiveFilePath_.c_str()) && !SdMan.remove(progressiveFilePath_.c_str())) {
    INX_SERIAL.printf("[%lu] [SCT] Failed to remove stale progressive file: %s\n", millis(),
                      progressiveFilePath_.c_str());
    progressiveFilePath_.clear();
    return false;
  }
  if (!SdMan.openFileForWrite("SCT", progressiveFilePath_, file)) {
    progressiveFilePath_.clear();
    return false;
  }

  clearPageCache();
  pageOffsets.clear();
  progressivePageOffsets_.clear();
  pageCount = 0;
  progressiveBytesRead_ = 0;
  progressiveParseMs_ = 0;
  progressiveSerializeMs_ = 0;
  progressivePagesSinceSync_ = 0;
  progressiveFileDirty_ = false;
  progressiveWriteFailed_ = false;
  writeSectionFileHeader(fontId, lineCompression, wordSpacing, extraParagraphSpacing, paragraphAlignment, viewportWidth,
                         viewportHeight, hyphenationEnabled, respectCssParagraphIndent, bionicReadingEnabled);

  std::string contentBasePath;
  const size_t lastSlash = localPath.find_last_of('/');
  if (lastSlash != std::string::npos) contentBasePath = localPath.substr(0, lastSlash);

  progressiveParser_ = std::unique_ptr<ChapterHtmlSlimParser>(new ChapterHtmlSlimParser(
      localPath, *epub, epub->getCachePath(), contentBasePath, renderer, fontId, headerFontId, maxFontId,
      lineCompression, wordSpacing, extraParagraphSpacing, paragraphAlignment, viewportWidth, viewportHeight,
      hyphenationEnabled, respectCssParagraphIndent, bionicReadingEnabled,
      [this](std::unique_ptr<Page> page) { onPageComplete(std::move(page), nullptr); }, false,
      ImageRenderMode::OneBit, false, 0, nullptr));
  progressiveParser_->internalPath = localPath;
  Hyphenator::setPreferredLanguage(epub->getLanguage());
  if (!progressiveParser_->beginParse(skipImages)) {
    progressiveParser_.reset();
    file.close();
    SdMan.remove(progressiveFilePath_.c_str());
    progressiveFilePath_.clear();
    return false;
  }




  progressiveSourcePath_ = localPath;
  progressiveItemStream_.reset();
  progressiveXml_.reset();
  progressiveXmlOffset_ = 0;
  progressiveActive_ = true;
  return true;
}

bool Section::closeProgressiveFile() {
  if (!progressiveActive_ || progressiveFilePath_.empty()) return false;
  if (!file) return true;
  EpubImagePrefetch::IoLock ioLock;
  file.sync();
  progressivePagesSinceSync_ = 0;
  progressiveFileDirty_ = false;
  file.close();
  return true;
}

bool Section::pumpProgressive(const uint32_t budgetMs) {
  if (!progressiveActive_ || !progressiveParser_ || progressiveSourcePath_.empty()) return false;

#if defined(ARDUINO_ARCH_ESP32)
  // Seamless generation may run on the other ESP32 core. The parser callback
  // serializes page records through the open .part FsFile, so locking only
  // individual writes still lets the foreground page-turn path enter SdFat
  // while a page is being serialized. Keep the whole cooperative pump inside
  // the recursive SD/SPI lock on every ESP32 board; nested IoLock scopes below
  // remain valid for the same task.
  EpubImagePrefetch::IoLock progressivePumpIoLock;
#endif


#if defined(ARDUINO_ARCH_ESP32)
  const size_t kChunkBytes = budgetMs >= 4 ? 8 * 1024 : 4 * 1024;
#else
  const size_t kChunkBytes = budgetMs >= 4 ? 32 * 1024 : 4 * 1024;
#endif

  const std::string backupPath = filePath + ".bak";
  const auto fail = [this, &backupPath]() {
    if (progressiveParser_) progressiveParser_->cancelParse();
    progressiveParser_.reset();
    progressiveItemStream_.reset();
    progressiveXml_.reset();
    progressiveSourcePath_.clear();
    progressiveXmlOffset_ = 0;
    progressivePagesSinceSync_ = 0;
    progressiveFileDirty_ = false;
    progressiveActive_ = false;
    EpubImagePrefetch::IoLock ioLock;
    if (file) file.close();
    if (!progressiveFilePath_.empty()) SdMan.remove(progressiveFilePath_.c_str());



    if (!SdMan.exists(filePath.c_str()) && SdMan.exists(backupPath.c_str())) {
      SdMan.rename(backupPath.c_str(), filePath.c_str());
    }
    progressiveFilePath_.clear();
    progressivePageOffsets_.clear();
    pageCount = 0;
    lutOffset = 0;
    return false;
  };




  if (budgetMs == 0) return pageCount > 0;

  if (!file) {
    EpubImagePrefetch::IoLock ioLock;
    file = SdMan.open(progressiveFilePath_.c_str(), O_RDWR);
    if (!file || !file.seek(file.size())) {
      INX_SERIAL.printf("[%lu] [SCT] progressive file reopen failed spine=%d path=%s\n", millis(), spineIndex,
                        progressiveFilePath_.c_str());
      return fail();
    }
  }

  if (!progressiveXml_) {
    size_t expectedBytes = 0;
    if (!epub->getItemSize(progressiveSourcePath_, &expectedBytes) || expectedBytes == 0) {
      INX_SERIAL.printf("[%lu] [SCT] next chapter XML size lookup failed spine=%d\n", millis(), spineIndex);
      return fail();
    }
    auto xml = std::unique_ptr<ProgressiveXmlBuffer>(new (std::nothrow) ProgressiveXmlBuffer());
    if (!xml) return fail();
    try {
      xml->resize(expectedBytes);
    } catch (const std::bad_alloc&) {
      INX_SERIAL.printf("[%lu] [SCT] next chapter XML PSRAM allocation failed spine=%d bytes=%lu\n", millis(),
                        spineIndex, static_cast<unsigned long>(expectedBytes));
      return fail();
    }
    ProgressiveXmlSink sink(*xml, expectedBytes);
    const bool readOk = epub->readItemContentsToStream(progressiveSourcePath_, sink, 16 * 1024, expectedBytes);
    if (!readOk || sink.written() != expectedBytes) {
      INX_SERIAL.printf("[%lu] [SCT] next chapter XML short read spine=%d bytes=%lu expected=%lu\n", millis(),
                        spineIndex, static_cast<unsigned long>(sink.written()),
                        static_cast<unsigned long>(expectedBytes));
      return fail();
    }
    progressiveXml_ = std::move(xml);
    return pageCount > 0;
  }

  const size_t remaining = progressiveXml_->size() - progressiveXmlOffset_;
  const size_t chunk = std::min(kChunkBytes, remaining);
  const uint32_t parseStart = millis();
  if (chunk > 0 && !progressiveParser_->feedParse(progressiveXml_->data() + progressiveXmlOffset_, chunk)) {
    INX_SERIAL.printf("[%lu] [SCT] next chapter prefetch parser failed spine=%d pages=%u\n", millis(), spineIndex,
                      static_cast<unsigned>(pageCount));
    return fail();
  }
  progressiveParseMs_ += millis() - parseStart;
  progressiveXmlOffset_ += chunk;
  progressiveBytesRead_ += chunk;
  if (progressiveXmlOffset_ < progressiveXml_->size()) return pageCount > 0;
  if (!progressiveParser_->finishParse() || pageCount == 0) return fail();

  EpubImagePrefetch::IoLock ioLock;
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

  const bool progressive = progressiveActive_;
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
  uint32_t progressiveWritePosition = 0;
  if (progressive) {
    if (progressiveFileDirty_) {
      file.sync();
      progressivePagesSinceSync_ = 0;
      progressiveFileDirty_ = false;
    }
    progressiveWritePosition = file.position();
    pagePos = progressivePageOffsets_[static_cast<size_t>(pageIndex)];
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
    return nullptr;
  }

  readFile->seek(pagePos);
  auto page = Page::deserialize(*readFile);
  if (progressive) file.seek(progressiveWritePosition);
  if (!page) {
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
