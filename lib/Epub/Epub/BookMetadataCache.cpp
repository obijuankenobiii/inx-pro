/**
 * @file BookMetadataCache.cpp
 * @brief Definitions for BookMetadataCache.
 */

#include "BookMetadataCache.h"

#include <HardwareSerial.h>
#include <Serialization.h>
#include <ZipFile.h>

#include <algorithm>
#include <cctype>
#include <cstring>
#include <vector>

#include "FsHelpers.h"
#include "../../../src/util/SdIoMutex.h"

namespace {
constexpr uint8_t BOOK_CACHE_VERSION = 10;
constexpr char bookBinFile[] = "/book.bin";
constexpr char tmpBookBinFile[] = "/book.bin.tmp";
constexpr char tmpSpineBinFile[] = "/spine.bin.tmp";
constexpr char tmpTocBinFile[] = "/toc.bin.tmp";
constexpr char tmpCssBinFile[] = "/css.bin.tmp";
constexpr char tmpContainerFile[] = "/.container.tmp";
constexpr char tmpOpfFile[] = "/.opf.tmp";
constexpr char tmpCssExtractFile[] = "/.css.tmp";
constexpr char imageMetadataFile[] = "/image_dimensions.bin";
constexpr char imageMetadataTempFile[] = "/image_dimensions.bin.tmp";
constexpr uint32_t kImageMetadataMagic = 0x444D4949;
constexpr uint8_t kImageMetadataVersion = 1;
constexpr uint16_t kMaxImageMetadataEntries = 256;
constexpr uint16_t kMaxImageMetadataPathBytes = 384;
constexpr size_t kMaxOpfCssScanBytes = 64 * 1024;
constexpr size_t kMaxParsedCssBytes = 128 * 1024;
constexpr uint16_t kMaxMetadataTags = 256;
constexpr uint16_t kMaxMetadataFields = 128;
constexpr uint8_t kMaxMetadataAttributes = 16;
constexpr uint32_t kMaxMetadataStringBytes = 64 * 1024;

class StringSink final : public Print {
 public:
  explicit StringSink(std::string& target) : target_(target) {}

  size_t write(const uint8_t* data, const size_t size) override {
    if (!data || size == 0) return 0;
    target_.append(reinterpret_cast<const char*>(data), size);
    return size;
  }

  size_t write(const uint8_t value) override { return write(&value, 1); }

 private:
  std::string& target_;
};

uint32_t metadataStringSize(const std::string& value) {
  return sizeof(uint32_t) + static_cast<uint32_t>(value.size());
}

uint32_t serializedMetadataSize(const BookMetadataCache::BookMetadata& metadata) {
  uint32_t size = metadataStringSize(metadata.title) + metadataStringSize(metadata.author) +
                  metadataStringSize(metadata.description) + metadataStringSize(metadata.language) +
                  metadataStringSize(metadata.coverItemHref) + metadataStringSize(metadata.textReferenceHref) +
                  metadataStringSize(metadata.titleSort) + metadataStringSize(metadata.authorSort) +
                  metadataStringSize(metadata.series) + metadataStringSize(metadata.seriesIndex) +
                  metadataStringSize(metadata.rating) + metadataStringSize(metadata.publisher) +
                  metadataStringSize(metadata.publicationDate) + metadataStringSize(metadata.calibreTimestamp) +
                  metadataStringSize(metadata.calibreUuid) + sizeof(uint16_t) + sizeof(uint16_t);

  const size_t tagCount = std::min(metadata.tags.size(), static_cast<size_t>(kMaxMetadataTags));
  for (size_t i = 0; i < tagCount; ++i) size += metadataStringSize(metadata.tags[i]);

  const size_t fieldCount = std::min(metadata.fields.size(), static_cast<size_t>(kMaxMetadataFields));
  for (size_t i = 0; i < fieldCount; ++i) {
    const auto& field = metadata.fields[i];
    const size_t attributeCount = std::min(field.attributes.size(), static_cast<size_t>(kMaxMetadataAttributes));
    size += metadataStringSize(field.name) + metadataStringSize(field.value) + sizeof(uint8_t);
    for (size_t j = 0; j < attributeCount; ++j) {
      size += metadataStringSize(field.attributes[j].name) + metadataStringSize(field.attributes[j].value);
    }
  }
  return size;
}

bool readMetadataString(FsFile& file, std::string& value) {
  if (file.position() + sizeof(uint32_t) > file.size()) return false;
  uint32_t length = 0;
  if (file.read(reinterpret_cast<uint8_t*>(&length), sizeof(length)) != sizeof(length) ||
      length > kMaxMetadataStringBytes || file.position() + length > file.size()) {
    return false;
  }
  value.resize(length);
  return length == 0 || file.read(reinterpret_cast<uint8_t*>(&value[0]), length) == length;
}

bool readCssString(FsFile& file, std::string& value, const uint32_t maxLength) {
  uint32_t length = 0;
  if (file.read(reinterpret_cast<uint8_t*>(&length), sizeof(length)) != sizeof(length) || length > maxLength) {
    value.clear();
    return false;
  }
  value.resize(length);
  return length == 0 || file.read(reinterpret_cast<uint8_t*>(&value[0]), length) == length;
}

bool readMetadataStringVector(FsFile& file, std::vector<std::string>& values, const uint16_t maxCount) {
  uint16_t count = 0;
  if (file.position() + sizeof(count) > file.size() ||
      file.read(reinterpret_cast<uint8_t*>(&count), sizeof(count)) != sizeof(count) || count > maxCount) {
    return false;
  }
  values.clear();
  values.reserve(count);
  for (uint16_t i = 0; i < count; ++i) {
    std::string value;
    if (!readMetadataString(file, value)) return false;
    values.push_back(std::move(value));
  }
  return true;
}

std::string normaliseTocTitle(const std::string& title) {
  std::string result;
  result.reserve(title.size());

  bool pendingSpace = false;
  for (const unsigned char ch : title) {
    if (std::isspace(ch) != 0) {
      pendingSpace = !result.empty();
      continue;
    }
    if (pendingSpace) {
      result.push_back(' ');
      pendingSpace = false;
    }
    result.push_back(static_cast<char>(ch));
  }

  return result;
}
}

bool BookMetadataCache::beginWrite() {
  buildMode = true;
  writeFailed = false;
  spineCount = 0;
  tocCount = 0;
  cssCount = 0;
  spineIndexByHref.clear();
  memorySpineEntries.clear();
  memoryTocEntries.clear();
  memoryCssEntries.clear();
  memoryLoaded = false;
  INX_SERIAL.printf("[%lu] [BMC] Entering write mode\n", millis());
  return true;
}

bool BookMetadataCache::beginContentOpfPass() {
  INX_SERIAL.printf("[%lu] [BMC] Beginning content opf pass\n", millis());
  spineFile.close();
  return true;
}

bool BookMetadataCache::endContentOpfPass() {
  spineFile.close();
  return true;
}

bool BookMetadataCache::beginTocPass() {
  INX_SERIAL.printf("[%lu] [BMC] Beginning toc pass\n", millis());
  spineFile.close();
  tocFile.close();
  memoryTocEntries.clear();
  return true;
}

void BookMetadataCache::appendSyntheticTocFromSpineIfEmpty() {
  if (!buildMode || spineCount == 0 || tocCount > 0) {
    return;
  }
  for (int i = 0; i < spineCount; ++i) {
    if (i >= static_cast<int>(memorySpineEntries.size())) break;
    const SpineEntry& se = memorySpineEntries[i];
    const std::string title = "Chapter " + std::to_string(i + 1);
    const TocEntry entry(title, se.href, "", 1, static_cast<int16_t>(i));
    memoryTocEntries.push_back(entry);
    ++tocCount;
  }
  INX_SERIAL.printf("[%lu] [BMC] Synthetic TOC: %d spine entries (no nav/ncx rows)\n", millis(), spineCount);
}

bool BookMetadataCache::endTocPass() {
  tocFile.close();
  spineFile.close();

  return true;
}

bool BookMetadataCache::beginCssPass() {
  if (!buildMode) {
    INX_SERIAL.printf("[%lu] [BMC] beginCssPass called but not in build mode\n", millis());
    return false;
  }

  INX_SERIAL.printf("[%lu] [BMC] Beginning CSS extraction pass\n", millis());

  cssCount = 0;
  cssFile.close();
  memoryCssEntries.clear();
  return true;
}

bool BookMetadataCache::endCssPass() {
  if (cssFile) {
    cssFile.close();
  }
  INX_SERIAL.printf("[%lu] [BMC] Extracted %d CSS files\n", millis(), cssCount);
  return true;
}

bool BookMetadataCache::endWrite() {
  if (!buildMode) {
    INX_SERIAL.printf("[%lu] [BMC] endWrite called but not in build mode\n", millis());
    return false;
  }

  buildMode = false;
  INX_SERIAL.printf("[%lu] [BMC] Wrote %d spine, %d TOC, %d CSS entries\n", millis(), spineCount, tocCount, cssCount);
  return true;
}

void BookMetadataCache::abortWrite() {
  bookFile.close();
  spineFile.close();
  tocFile.close();
  cssFile.close();
  buildMode = false;
}

bool BookMetadataCache::materializeMemoryCacheTemps() {
  if (!memoryLoaded) return true;

  const std::string spinePath = cachePath + tmpSpineBinFile;
  const std::string tocPath = cachePath + tmpTocBinFile;
  const std::string cssPath = cachePath + tmpCssBinFile;
  FsFile output;

  if (!SdMan.openFileForWrite("BMC", spinePath, output)) return false;
  writeFailed = false;
  for (const SpineEntry& entry : memorySpineEntries) writeSpineEntry(output, entry);
  output.sync();
  output.close();
  if (writeFailed) return false;

  if (!SdMan.openFileForWrite("BMC", tocPath, output)) return false;
  writeFailed = false;
  for (const TocEntry& entry : memoryTocEntries) writeTocEntry(output, entry);
  output.sync();
  output.close();
  if (writeFailed) return false;

  if (memoryCssEntries.empty()) {
    SdMan.remove(cssPath.c_str());
    return true;
  }
  if (!SdMan.openFileForWrite("BMC", cssPath, output)) return false;
  writeFailed = false;
  for (const CssEntry& entry : memoryCssEntries) writeCssEntry(output, entry);
  output.sync();
  output.close();
  return !writeFailed;
}

bool BookMetadataCache::buildBookBin(const BookMetadata& metadata,
                                     const std::function<bool(const std::string&, size_t*)>& sizeLookup) {
  SdIoMutex::Lock ioLock;
  if (writeFailed) {
    INX_SERIAL.printf("[%lu] [BMC] Refusing to commit cache after a failed temporary write\n", millis());
    return false;
  }
  if (!materializeMemoryCacheTemps()) {
    INX_SERIAL.printf("[%lu] [BMC] failed to materialize memory cache for clean-exit commit\n", millis());
    return false;
  }
  const std::string bookPath = cachePath + bookBinFile;
  const std::string tempBookPath = cachePath + tmpBookBinFile;
  SdMan.remove(tempBookPath.c_str());
  if (!SdMan.openFileForWrite("BMC", tempBookPath, bookFile)) {
    return false;
  }

  if (!SdMan.openFileForRead("BMC", cachePath + tmpSpineBinFile, spineFile)) {
    bookFile.close();
    SdMan.remove(tempBookPath.c_str());
    return false;
  }

  if (!SdMan.openFileForRead("BMC", cachePath + tmpTocBinFile, tocFile)) {
    bookFile.close();
    spineFile.close();
    SdMan.remove(tempBookPath.c_str());
    return false;
  }

  bool hasCss = false;
  if (SdMan.exists((cachePath + tmpCssBinFile).c_str())) {
    if (!SdMan.openFileForRead("BMC", cachePath + tmpCssBinFile, cssFile)) {
      INX_SERIAL.printf("[%lu] [BMC] Warning: Could not open CSS temp file\n", millis());
    } else {
      hasCss = true;
      cssFile.seek(0);
    }
  }

  constexpr uint32_t headerASize =
      sizeof(BOOK_CACHE_VERSION) + sizeof(uint32_t) + sizeof(spineCount) + sizeof(tocCount) + sizeof(cssCount);
  const uint32_t metadataSize = serializedMetadataSize(metadata);
  const uint32_t lutSize = sizeof(uint32_t) * spineCount + sizeof(uint32_t) * tocCount + sizeof(uint32_t) * cssCount;
  lutOffset = headerASize + metadataSize;

  bool writeOk = true;
  const auto writeBookPod = [&writeOk, this](const auto& value) {
    if (!serialization::writePod(bookFile, value)) writeOk = false;
  };
  const auto writeBookString = [&writeOk, this](const std::string& value) {
    if (!serialization::writeString(bookFile, value)) writeOk = false;
  };

  writeBookPod(BOOK_CACHE_VERSION);
  writeBookPod(lutOffset);
  writeBookPod(spineCount);
  writeBookPod(tocCount);
  writeBookPod(cssCount);

  writeBookString(metadata.title);
  writeBookString(metadata.author);
  writeBookString(metadata.description);
  writeBookString(metadata.language);
  writeBookString(metadata.coverItemHref);
  writeBookString(metadata.textReferenceHref);
  writeBookString(metadata.titleSort);
  writeBookString(metadata.authorSort);
  writeBookString(metadata.series);
  writeBookString(metadata.seriesIndex);
  writeBookString(metadata.rating);
  writeBookString(metadata.publisher);
  writeBookString(metadata.publicationDate);
  writeBookString(metadata.calibreTimestamp);
  writeBookString(metadata.calibreUuid);

  const uint16_t tagCount = static_cast<uint16_t>(std::min(metadata.tags.size(), static_cast<size_t>(kMaxMetadataTags)));
  writeBookPod(tagCount);
  for (uint16_t i = 0; i < tagCount; ++i) writeBookString(metadata.tags[i]);

  const uint16_t fieldCount =
      static_cast<uint16_t>(std::min(metadata.fields.size(), static_cast<size_t>(kMaxMetadataFields)));
  writeBookPod(fieldCount);
  for (uint16_t i = 0; i < fieldCount; ++i) {
    const auto& field = metadata.fields[i];
    writeBookString(field.name);
    writeBookString(field.value);
    const uint8_t attributeCount =
        static_cast<uint8_t>(std::min(field.attributes.size(), static_cast<size_t>(kMaxMetadataAttributes)));
    writeBookPod(attributeCount);
    for (uint8_t j = 0; j < attributeCount; ++j) {
      writeBookString(field.attributes[j].name);
      writeBookString(field.attributes[j].value);
    }
  }

  spineFile.seek(0);
  for (int i = 0; i < spineCount; i++) {
    uint32_t pos = spineFile.position();
    auto spineEntry = readSpineEntry(spineFile);
    writeBookPod(pos + lutOffset + lutSize);
    if ((i & 31) == 31) delay(1);
  }

  std::vector<int16_t> firstTocIndexForSpine(spineCount, -1);
  tocFile.seek(0);
  for (int i = 0; i < tocCount; i++) {
    uint32_t pos = tocFile.position();
    auto tocEntry = readTocEntry(tocFile);
    writeBookPod(pos + lutOffset + lutSize + static_cast<uint32_t>(spineFile.position()));
    if (tocEntry.spineIndex >= 0 && tocEntry.spineIndex < static_cast<int16_t>(spineCount) &&
        firstTocIndexForSpine[tocEntry.spineIndex] == -1) {
      firstTocIndexForSpine[tocEntry.spineIndex] = static_cast<int16_t>(i);
    }
    if ((i & 31) == 31) delay(1);
  }

  if (hasCss) {
    cssFile.seek(0);
    uint32_t cssOffset =
        lutOffset + lutSize + static_cast<uint32_t>(spineFile.position()) + static_cast<uint32_t>(tocFile.position());
    for (int i = 0; i < cssCount; i++) {
      uint32_t pos = cssFile.position();
      auto cssEntry = readCssEntry(cssFile);
      writeBookPod(pos + cssOffset);
      if ((i & 31) == 31) delay(1);
    }
  } else {
    for (int i = 0; i < cssCount; i++) {
      writeBookPod(static_cast<uint32_t>(0));
      if ((i & 31) == 31) delay(1);
    }
  }

  uint32_t cumSize = 0;
  spineFile.seek(0);
  int lastSpineTocIndex = -1;
  int missingTocCount = 0;
  int missingSizeCount = 0;
  for (int i = 0; i < spineCount; i++) {
    auto spineEntry = readSpineEntry(spineFile);

    spineEntry.tocIndex = firstTocIndexForSpine[i];

    if (spineEntry.tocIndex == -1) {
      ++missingTocCount;
      spineEntry.tocIndex = lastSpineTocIndex;
    }
    lastSpineTocIndex = spineEntry.tocIndex;

    size_t itemSize = 0;
    const std::string path = FsHelpers::normalisePath(spineEntry.href);
    if (!sizeLookup || !sizeLookup(path, &itemSize)) {
      ++missingSizeCount;
    }

    cumSize += itemSize;
    spineEntry.cumulativeSize = cumSize;

    writeSpineEntry(bookFile, spineEntry);
    if (writeFailed) writeOk = false;
    if ((i & 31) == 31) delay(1);
  }

  if (missingTocCount > 0) {
    INX_SERIAL.printf("[%lu] [BMC] TOC fallback used for %d spine items\n", millis(), missingTocCount);
  }
  if (missingSizeCount > 0) {
    INX_SERIAL.printf("[%lu] [BMC] ZIP size unavailable for %d spine items\n", millis(), missingSizeCount);
  }

  tocFile.seek(0);
  for (int i = 0; i < tocCount; i++) {
    auto tocEntry = readTocEntry(tocFile);
    writeTocEntry(bookFile, tocEntry);
    if (writeFailed) writeOk = false;
    if ((i & 31) == 31) delay(1);
  }

  if (hasCss) {
    cssFile.seek(0);
    for (int i = 0; i < cssCount; i++) {
      auto cssEntry = readCssEntry(cssFile);
      writeCssEntry(bookFile, cssEntry);
      if (writeFailed) writeOk = false;
      if ((i & 31) == 31) delay(1);
    }
    cssFile.close();
  }

  bookFile.sync();
  if (!writeOk) {
    bookFile.close();
    spineFile.close();
    tocFile.close();
    SdMan.remove(tempBookPath.c_str());
    INX_SERIAL.printf("[%lu] [BMC] Cache write failed; temporary book.bin discarded\n", millis());
    return false;
  }
  bookFile.close();
  spineFile.close();
  tocFile.close();

  const std::string backupPath = bookPath + ".bak";
  SdMan.remove(backupPath.c_str());
  const bool hadBook = SdMan.exists(bookPath.c_str());
  if (hadBook && !SdMan.rename(bookPath.c_str(), backupPath.c_str())) {
    SdMan.remove(tempBookPath.c_str());
    INX_SERIAL.printf("[%lu] [BMC] Failed to stage existing book.bin cache: %s\n", millis(), bookPath.c_str());
    return false;
  }
  if (!SdMan.rename(tempBookPath.c_str(), bookPath.c_str())) {
    if (hadBook) SdMan.rename(backupPath.c_str(), bookPath.c_str());
    SdMan.remove(tempBookPath.c_str());
    INX_SERIAL.printf("[%lu] [BMC] Failed to commit book.bin cache: %s\n", millis(), bookPath.c_str());
    return false;
  }

  if (hadBook) {
    BookMetadataCache validator(cachePath);
    if (!validator.load()) {
      SdMan.remove(bookPath.c_str());
      SdMan.rename(backupPath.c_str(), bookPath.c_str());
      INX_SERIAL.printf("[%lu] [BMC] Validation failed; restored previous book.bin cache: %s\n", millis(),
                    bookPath.c_str());
      return false;
    }
  }
  SdMan.remove(backupPath.c_str());

  INX_SERIAL.printf("[%lu] [BMC] Successfully built book.bin\n", millis());
  return true;
}

std::vector<std::string> BookMetadataCache::spineHrefsForBuild() const {
  std::vector<std::string> hrefs;
  if (spineCount == 0) return hrefs;
  if (memoryLoaded || buildMode) {
    hrefs.reserve(memorySpineEntries.size());
    for (const SpineEntry& entry : memorySpineEntries) hrefs.push_back(entry.href);
    return hrefs;
  }
  SdIoMutex::Lock ioLock;
  FsFile file;
  if (!SdMan.openFileForRead("BMC", cachePath + tmpSpineBinFile, file)) return hrefs;
  hrefs.reserve(spineCount);
  for (uint16_t i = 0; i < spineCount; ++i) {
    const SpineEntry entry = readSpineEntry(file);
    if (entry.href.empty()) {
      hrefs.clear();
      break;
    }
    hrefs.push_back(entry.href);
  }
  file.close();
  return hrefs;
}

bool BookMetadataCache::activateBuiltCache(const BookMetadata& metadata) {
  SdIoMutex::Lock ioLock;
  closeTemporaryCache();
  const std::string path = cachePath + bookBinFile;
  if (!SdMan.openFileForRead("BMC", path, bookFile)) {
    loaded = false;
    return false;
  }
  coreMetadata = metadata;
  loaded = true;
  temporaryLoaded = false;
  memoryLoaded = false;
  INX_SERIAL.printf("[%lu] [BMC] Activated in-memory cache: %d spine, %d TOC, %d CSS entries\n", millis(),
                    spineCount, tocCount, cssCount);
  return true;
}

bool BookMetadataCache::activateTemporaryCache(const BookMetadata& metadata) {
  closeTemporaryCache();
  coreMetadata = metadata;
  loaded = true;
  temporaryLoaded = false;
  memoryLoaded = true;
  INX_SERIAL.printf("[%lu] [BMC] Activated memory-only cache: %d spine, %d TOC, %d CSS entries\n", millis(), spineCount,
                    tocCount, cssCount);
  return true;
}

void BookMetadataCache::closeTemporaryCache() {
  temporarySpineFile.close();
  temporaryTocFile.close();
  temporaryCssFile.close();
  temporaryLoaded = false;
}

void BookMetadataCache::closeFilesForExit() {
  bookFile.close();
  temporarySpineFile.close();
  temporaryTocFile.close();
  temporaryCssFile.close();
  spineFile.close();
  tocFile.close();
  cssFile.close();
  temporaryLoaded = false;
  buildMode = false;
}

bool BookMetadataCache::cleanupTmpFiles() const {
  SdIoMutex::Lock ioLock;
  if (SdMan.exists((cachePath + tmpSpineBinFile).c_str())) {
    SdMan.remove((cachePath + tmpSpineBinFile).c_str());
  }
  if (SdMan.exists((cachePath + tmpTocBinFile).c_str())) {
    SdMan.remove((cachePath + tmpTocBinFile).c_str());
  }
  if (SdMan.exists((cachePath + tmpCssBinFile).c_str())) {
    SdMan.remove((cachePath + tmpCssBinFile).c_str());
  }
  if (SdMan.exists((cachePath + tmpBookBinFile).c_str())) {
    SdMan.remove((cachePath + tmpBookBinFile).c_str());
  }
  SdMan.remove((cachePath + tmpContainerFile).c_str());
  SdMan.remove((cachePath + tmpOpfFile).c_str());
  SdMan.remove((cachePath + tmpCssExtractFile).c_str());
  return true;
}

bool BookMetadataCache::loadImageMetadata(std::vector<ImageMetadataEntry>& out) const {
  SdIoMutex::Lock ioLock;
  out.clear();
  FsFile file;
  const std::string path = cachePath + imageMetadataFile;
  if (!SdMan.exists(path.c_str())) {
    return true;
  }
  if (!SdMan.openFileForRead("BMC", path, file)) {
    return false;
  }

  uint32_t magic = 0;
  uint8_t version = 0;
  uint16_t count = 0;
  serialization::readPod(file, magic);
  serialization::readPod(file, version);
  serialization::readPod(file, count);
  if (magic != kImageMetadataMagic || version != kImageMetadataVersion || count > kMaxImageMetadataEntries) {
    file.close();
    return false;
  }

  out.reserve(count);
  for (uint16_t i = 0; i < count; ++i) {
    uint16_t pathBytes = 0;
    serialization::readPod(file, pathBytes);
    if (pathBytes == 0 || pathBytes > kMaxImageMetadataPathBytes || file.available() < pathBytes + 6) {
      out.clear();
      file.close();
      return false;
    }
    ImageMetadataEntry entry;
    entry.path.resize(pathBytes);
    if (file.read(&entry.path[0], pathBytes) != pathBytes) {
      out.clear();
      file.close();
      return false;
    }
    uint8_t valid = 0;
    serialization::readPod(file, entry.width);
    serialization::readPod(file, entry.height);
    serialization::readPod(file, entry.format);
    serialization::readPod(file, valid);
    entry.valid = valid != 0;
    out.push_back(std::move(entry));
  }
  file.close();
  return true;
}

bool BookMetadataCache::saveImageMetadata(const std::vector<ImageMetadataEntry>& entries) const {
  SdIoMutex::Lock ioLock;
  if (entries.size() > kMaxImageMetadataEntries) {
    return false;
  }
  const std::string path = cachePath + imageMetadataFile;
  const std::string tempPath = cachePath + imageMetadataTempFile;
  FsFile file;
  if (!SdMan.openFileForWrite("BMC", tempPath, file)) {
    return false;
  }
  serialization::writePod(file, kImageMetadataMagic);
  serialization::writePod(file, kImageMetadataVersion);
  const uint16_t count = static_cast<uint16_t>(entries.size());
  serialization::writePod(file, count);
  bool ok = true;
  for (const ImageMetadataEntry& entry : entries) {
    if (entry.path.empty() || entry.path.size() > kMaxImageMetadataPathBytes || entry.width == 0 || entry.height == 0) {
      ok = false;
      break;
    }
    const uint16_t pathBytes = static_cast<uint16_t>(entry.path.size());
    serialization::writePod(file, pathBytes);
    if (file.write(entry.path.data(), pathBytes) != pathBytes) {
      ok = false;
      break;
    }
    serialization::writePod(file, entry.width);
    serialization::writePod(file, entry.height);
    serialization::writePod(file, entry.format);
    const uint8_t valid = entry.valid ? 1 : 0;
    serialization::writePod(file, valid);
  }
  file.sync();
  file.close();
  if (!ok) {
    SdMan.remove(tempPath.c_str());
    return false;
  }
  if (SdMan.exists(path.c_str())) {
    SdMan.remove(path.c_str());
  }
  if (!SdMan.rename(tempPath.c_str(), path.c_str())) {
    SdMan.remove(tempPath.c_str());
    return false;
  }
  return true;
}

uint32_t BookMetadataCache::writeSpineEntry(FsFile& file, const SpineEntry& entry) const {
  const uint32_t pos = file.position();
  std::vector<uint8_t> buffer;
  buffer.reserve(sizeof(uint32_t) + entry.href.size() + sizeof(entry.cumulativeSize) + sizeof(entry.tocIndex));
  const uint32_t length = static_cast<uint32_t>(entry.href.size());
  buffer.insert(buffer.end(), reinterpret_cast<const uint8_t*>(&length),
                reinterpret_cast<const uint8_t*>(&length) + sizeof(length));
  buffer.insert(buffer.end(), entry.href.begin(), entry.href.end());
  buffer.insert(buffer.end(), reinterpret_cast<const uint8_t*>(&entry.cumulativeSize),
                reinterpret_cast<const uint8_t*>(&entry.cumulativeSize) + sizeof(entry.cumulativeSize));
  buffer.insert(buffer.end(), reinterpret_cast<const uint8_t*>(&entry.tocIndex),
                reinterpret_cast<const uint8_t*>(&entry.tocIndex) + sizeof(entry.tocIndex));
  if (file.write(buffer.data(), buffer.size()) != buffer.size()) {
    writeFailed = true;
  }
  return pos;
}

uint32_t BookMetadataCache::writeTocEntry(FsFile& file, const TocEntry& entry) const {
  const uint32_t pos = file.position();
  std::vector<uint8_t> buffer;
  buffer.reserve(sizeof(uint32_t) * 3 + entry.title.size() + entry.href.size() + entry.anchor.size() +
                 sizeof(entry.level) + sizeof(entry.spineIndex));
  const auto appendString = [&buffer](const std::string& value) {
    const uint32_t length = static_cast<uint32_t>(value.size());
    buffer.insert(buffer.end(), reinterpret_cast<const uint8_t*>(&length),
                  reinterpret_cast<const uint8_t*>(&length) + sizeof(length));
    buffer.insert(buffer.end(), value.begin(), value.end());
  };
  appendString(entry.title);
  appendString(entry.href);
  appendString(entry.anchor);
  buffer.insert(buffer.end(), reinterpret_cast<const uint8_t*>(&entry.level),
                reinterpret_cast<const uint8_t*>(&entry.level) + sizeof(entry.level));
  buffer.insert(buffer.end(), reinterpret_cast<const uint8_t*>(&entry.spineIndex),
                reinterpret_cast<const uint8_t*>(&entry.spineIndex) + sizeof(entry.spineIndex));
  if (file.write(buffer.data(), buffer.size()) != buffer.size()) {
    writeFailed = true;
  }
  return pos;
}

uint32_t BookMetadataCache::writeCssEntry(FsFile& file, const CssEntry& entry) const {
  const uint32_t pos = file.position();
  std::vector<uint8_t> buffer;
  buffer.reserve(sizeof(uint32_t) * 2 + entry.path.size() + entry.content.size() + sizeof(entry.size));
  const auto appendString = [&buffer](const std::string& value) {
    const uint32_t length = static_cast<uint32_t>(value.size());
    buffer.insert(buffer.end(), reinterpret_cast<const uint8_t*>(&length),
                  reinterpret_cast<const uint8_t*>(&length) + sizeof(length));
    buffer.insert(buffer.end(), value.begin(), value.end());
  };
  appendString(entry.path);
  appendString(entry.content);
  buffer.insert(buffer.end(), reinterpret_cast<const uint8_t*>(&entry.size),
                reinterpret_cast<const uint8_t*>(&entry.size) + sizeof(entry.size));
  if (file.write(buffer.data(), buffer.size()) != buffer.size()) {
    writeFailed = true;
  }
  return pos;
}

void BookMetadataCache::createSpineEntry(const std::string& href) {
  if (!buildMode) {
    INX_SERIAL.printf("[%lu] [BMC] createSpineEntry called but not in build mode\n", millis());
    return;
  }

  const std::string canonicalHref = FsHelpers::normalisePath(FsHelpers::decodeUriPath(href));
  const SpineEntry entry(canonicalHref, 0, -1);
  memorySpineEntries.push_back(entry);
  spineIndexByHref.emplace(EpubPsramString(canonicalHref.c_str()), static_cast<int16_t>(spineCount));
  spineCount++;
}

void BookMetadataCache::createTocEntry(const std::string& title, const std::string& href, const std::string& anchor,
                                       const uint8_t level) {
  if (!buildMode) {
    INX_SERIAL.printf("[%lu] [BMC] createTocEntry called but not in build mode\n", millis());
    return;
  }

  const std::string canonicalHref = FsHelpers::normalisePath(FsHelpers::decodeUriPath(href));
  int16_t spineIndex = -1;
  const auto spineMatch = spineIndexByHref.find(canonicalHref);
  if (spineMatch != spineIndexByHref.end()) spineIndex = spineMatch->second;
  if (spineIndex == -1) {
    INX_SERIAL.printf("[%lu] [BMC] createTocEntry: Could not find spine item for TOC href %s canonical=%s\n", millis(),
                      href.c_str(), canonicalHref.c_str());
  }

  std::string normalizedTitle = normaliseTocTitle(title);
  if (normalizedTitle.empty() && spineIndex >= 0) {
    normalizedTitle = "Chapter " + std::to_string(spineIndex + 1);
  }
  const TocEntry entry(std::move(normalizedTitle), canonicalHref, FsHelpers::decodeUriPath(anchor), level, spineIndex);
  memoryTocEntries.push_back(entry);
  tocCount++;
}

void BookMetadataCache::createCssEntry(const std::string& path, const std::string& content) {
  if (!buildMode) {
    INX_SERIAL.printf("[%lu] [BMC] createCssEntry called but not in build mode\n", millis());
    return;
  }

  if (content.size() > kMaxParsedCssBytes) {
    INX_SERIAL.printf("[%lu] [BMC] CSS file too large: %s (%d bytes, max %d)\n", millis(), path.c_str(),
                  (int)content.size(), static_cast<int>(kMaxParsedCssBytes));
    return;
  }

  const CssEntry entry{path, content, static_cast<uint32_t>(content.size())};
  memoryCssEntries.push_back(entry);
  cssCount++;
}

bool BookMetadataCache::extractAndCacheCssFiles(const std::string& epubPath, ZipFile* reusableZip,
                                                const std::string* providedOpfPath,
                                                const std::string* providedOpfContent) {
  if (!buildMode) {
    INX_SERIAL.printf("[%lu] [BMC] extractAndCacheCssFiles called but not in build mode\n", millis());
    return false;
  }

  ZipFile ownedZip(epubPath);
  ZipFile* zip = reusableZip != nullptr ? reusableZip : &ownedZip;
  if (!zip->open()) {
    INX_SERIAL.printf("[%lu] [BMC] Could not open EPUB zip for CSS extraction\n", millis());
    return false;
  }




  const bool zipIndexReady = zip->loadAllFileStatSlims();
  if (!zipIndexReady) {
    INX_SERIAL.printf("[%lu] [BMC] Warning: ZIP central-directory index unavailable for CSS extraction\n", millis());
  }

  std::string opfPath = providedOpfPath ? *providedOpfPath : std::string();
  std::string opfContent = providedOpfContent ? *providedOpfContent : std::string();
  if (opfPath.empty()) {
    std::string containerPath = "META-INF/container.xml";
    size_t containerSize;
    if (!zip->getInflatedFileSize(containerPath.c_str(), &containerSize)) {
      INX_SERIAL.printf("[%lu] [BMC] Could not find container.xml\n", millis());
      zip->close();
      return false;
    }
    std::string containerContent;
    containerContent.reserve(containerSize);
    StringSink containerSink(containerContent);
    if (!zip->readFileToStream(containerPath.c_str(), containerSink, 16 * 1024)) {
      zip->close();
      return false;
    }
    size_t hrefPos = containerContent.find("full-path=\"");
    if (hrefPos == std::string::npos) hrefPos = containerContent.find("full-path='");
    if (hrefPos != std::string::npos) {
      hrefPos += 11;
      size_t hrefEnd = containerContent.find('"', hrefPos);
      if (hrefEnd == std::string::npos) hrefEnd = containerContent.find('\'', hrefPos);
      if (hrefEnd != std::string::npos) opfPath = containerContent.substr(hrefPos, hrefEnd - hrefPos);
    }
  }

  if (opfPath.empty()) {
    INX_SERIAL.printf("[%lu] [BMC] Could not find OPF path in container.xml\n", millis());
    zip->close();
    return false;
  }

  INX_SERIAL.printf("[%lu] [BMC] Found OPF: %s\n", millis(), opfPath.c_str());

  size_t opfSize = opfContent.size();
  if (opfContent.empty() && !zip->getInflatedFileSize(opfPath.c_str(), &opfSize)) {
    INX_SERIAL.printf("[%lu] [BMC] Could not get OPF size\n", millis());
    zip->close();
    return false;
  }

  if (opfSize > kMaxOpfCssScanBytes) {
    INX_SERIAL.printf("[%lu] [BMC] Skipping CSS extraction for large OPF (%u bytes)\n", millis(),
                  static_cast<unsigned>(opfSize));
    zip->close();
    return true;
  }

  if (opfContent.empty()) {
    opfContent.reserve(opfSize);
    StringSink opfSink(opfContent);
    if (!zip->readFileToStream(opfPath.c_str(), opfSink, 16 * 1024)) {
      zip->close();
      return false;
    }
  }

  size_t searchPos = 0;
  int cssFound = 0;

  while (true) {
    size_t itemPos = opfContent.find("<item", searchPos);
    if (itemPos == std::string::npos) break;

    size_t tagEnd = opfContent.find("/>", itemPos);
    if (tagEnd == std::string::npos) {
      tagEnd = opfContent.find(">", itemPos);
    }
    if (tagEnd == std::string::npos) {
      searchPos = itemPos + 5;
      continue;
    }

    size_t mediaPos = opfContent.find("media-type", itemPos);
    if (mediaPos == std::string::npos || mediaPos > tagEnd) {
      searchPos = itemPos + 5;
      continue;
    }

    bool isCss = false;
    size_t cssTypePos = opfContent.find("text/css", mediaPos);
    if (cssTypePos != std::string::npos && cssTypePos < tagEnd) {
      isCss = true;
    }
    if (!isCss) {
      cssTypePos = opfContent.find("application/x-css", mediaPos);
      if (cssTypePos != std::string::npos && cssTypePos < tagEnd) {
        isCss = true;
      }
    }

    if (isCss) {
      size_t hrefPos = opfContent.find("href=\"", itemPos);
      if (hrefPos == std::string::npos) {
        hrefPos = opfContent.find("href='", itemPos);
      }

      if (hrefPos != std::string::npos && hrefPos < tagEnd) {
        hrefPos += 6;
        size_t hrefEnd = opfContent.find('"', hrefPos);
        if (hrefEnd == std::string::npos) {
          hrefEnd = opfContent.find('\'', hrefPos);
        }

        if (hrefEnd != std::string::npos && hrefEnd < tagEnd) {
          std::string cssHref = opfContent.substr(hrefPos, hrefEnd - hrefPos);

          std::string basePath = opfPath;
          size_t lastSlash = basePath.find_last_of('/');
          if (lastSlash != std::string::npos) {
            basePath = basePath.substr(0, lastSlash + 1);
          } else {
            basePath = "";
          }

          std::string fullCssPath = basePath + cssHref;

          INX_SERIAL.printf("[%lu] [BMC] Found CSS file in manifest: %s\n", millis(), fullCssPath.c_str());

          size_t cssSize;
          if (zip->getInflatedFileSize(fullCssPath.c_str(), &cssSize)) {
            if (cssSize > kMaxParsedCssBytes) {
              INX_SERIAL.printf("[%lu] [BMC] Skipping large CSS file: %s (%u bytes)\n", millis(), fullCssPath.c_str(),
                            static_cast<unsigned>(cssSize));
              searchPos = itemPos + 5;
              continue;
            }
            std::string cssContent;
            cssContent.reserve(cssSize);
            StringSink cssSink(cssContent);
            if (zip->readFileToStream(fullCssPath.c_str(), cssSink, 16 * 1024) &&
                cssContent.size() <= kMaxParsedCssBytes) {
              createCssEntry(fullCssPath, cssContent);
              cssFound++;
            } else if (cssContent.size() > kMaxParsedCssBytes) {
              INX_SERIAL.printf("[%lu] [BMC] Skipping large CSS file: %s (%u bytes)\n", millis(),
                            fullCssPath.c_str(), static_cast<unsigned>(cssContent.size()));
            }
          } else {
            INX_SERIAL.printf("[%lu] [BMC] Could not get CSS file size: %s\n", millis(), fullCssPath.c_str());
          }
        }
      }
    }

    searchPos = itemPos + 5;
  }

  zip->close();
  INX_SERIAL.printf("[%lu] [BMC] Extracted %d CSS files from EPUB manifest\n", millis(), cssFound);
  return true;
}

bool BookMetadataCache::load() {
  SdIoMutex::Lock ioLock;
  memoryLoaded = false;
  temporaryLoaded = false;
  const std::string path = cachePath + bookBinFile;
  if (!SdMan.exists(path.c_str())) {
    return false;
  }
  if (!SdMan.openFileForRead("BMC", path, bookFile)) {
    return false;
  }

  uint8_t version;
  serialization::readPod(bookFile, version);
  if (version != BOOK_CACHE_VERSION) {
    INX_SERIAL.printf("[%lu] [BMC] Cache version mismatch: expected %d, got %d\n", millis(), BOOK_CACHE_VERSION, version);
    bookFile.close();
    return false;
  }

  serialization::readPod(bookFile, lutOffset);
  serialization::readPod(bookFile, spineCount);
  serialization::readPod(bookFile, tocCount);
  serialization::readPod(bookFile, cssCount);

  if (!readMetadataString(bookFile, coreMetadata.title) || !readMetadataString(bookFile, coreMetadata.author) ||
      !readMetadataString(bookFile, coreMetadata.description) || !readMetadataString(bookFile, coreMetadata.language) ||
      !readMetadataString(bookFile, coreMetadata.coverItemHref) ||
      !readMetadataString(bookFile, coreMetadata.textReferenceHref) ||
      !readMetadataString(bookFile, coreMetadata.titleSort) || !readMetadataString(bookFile, coreMetadata.authorSort) ||
      !readMetadataString(bookFile, coreMetadata.series) || !readMetadataString(bookFile, coreMetadata.seriesIndex) ||
      !readMetadataString(bookFile, coreMetadata.rating) || !readMetadataString(bookFile, coreMetadata.publisher) ||
      !readMetadataString(bookFile, coreMetadata.publicationDate) ||
      !readMetadataString(bookFile, coreMetadata.calibreTimestamp) || !readMetadataString(bookFile, coreMetadata.calibreUuid) ||
      !readMetadataStringVector(bookFile, coreMetadata.tags, kMaxMetadataTags)) {
    bookFile.close();
    return false;
  }

  uint16_t fieldCount = 0;
  if (bookFile.position() + sizeof(fieldCount) > bookFile.size() ||
      bookFile.read(reinterpret_cast<uint8_t*>(&fieldCount), sizeof(fieldCount)) != sizeof(fieldCount) ||
      fieldCount > kMaxMetadataFields) {
    bookFile.close();
    return false;
  }
  coreMetadata.fields.clear();
  coreMetadata.fields.reserve(fieldCount);
  for (uint16_t i = 0; i < fieldCount; ++i) {
    MetadataField field;
    uint8_t attributeCount = 0;
    if (!readMetadataString(bookFile, field.name) || !readMetadataString(bookFile, field.value) ||
        bookFile.position() + sizeof(attributeCount) > bookFile.size() ||
        bookFile.read(reinterpret_cast<uint8_t*>(&attributeCount), sizeof(attributeCount)) != sizeof(attributeCount) ||
        attributeCount > kMaxMetadataAttributes) {
      bookFile.close();
      return false;
    }
    field.attributes.reserve(attributeCount);
    for (uint8_t j = 0; j < attributeCount; ++j) {
      MetadataAttribute attribute;
      if (!readMetadataString(bookFile, attribute.name) || !readMetadataString(bookFile, attribute.value)) {
        bookFile.close();
        return false;
      }
      field.attributes.push_back(std::move(attribute));
    }
    coreMetadata.fields.push_back(std::move(field));
  }
  const uint64_t lutEnd = static_cast<uint64_t>(lutOffset) +
                          static_cast<uint64_t>(spineCount + tocCount + cssCount) * sizeof(uint32_t);
  if (bookFile.position() != lutOffset || lutOffset < bookFile.position() || lutEnd > bookFile.size()) {
    bookFile.close();
    return false;
  }

  const uint32_t lutEntries = static_cast<uint32_t>(spineCount) + static_cast<uint32_t>(tocCount) + cssCount;
  for (uint32_t i = 0; i < lutEntries; ++i) {
    uint32_t entryOffset = 0;
    if (!bookFile.seek(lutOffset + i * sizeof(uint32_t)) ||
        bookFile.read(reinterpret_cast<uint8_t*>(&entryOffset), sizeof(entryOffset)) != sizeof(entryOffset) ||
        entryOffset < lutEnd || entryOffset >= bookFile.size()) {
      bookFile.close();
      return false;
    }
  }

  loaded = true;
  // A partially written cache can have a valid header/LUT while containing
  // empty or unresolved TOC rows. Reject it so Epub::load() rebuilds it.
  for (int i = 0; i < static_cast<int>(tocCount); ++i) {
    const uint32_t tocLutPos = lutOffset + sizeof(uint32_t) * spineCount + sizeof(uint32_t) * i;
    if (!bookFile.seek(tocLutPos)) {
      loaded = false;
      bookFile.close();
      return false;
    }
    uint32_t tocEntryPos = 0;
    if (bookFile.read(reinterpret_cast<uint8_t*>(&tocEntryPos), sizeof(tocEntryPos)) != sizeof(tocEntryPos) ||
        tocEntryPos < lutEnd || tocEntryPos >= bookFile.size() || !bookFile.seek(tocEntryPos)) {
      INX_SERIAL.printf("[%lu] [BMC] invalid TOC cache offset index=%d\n", millis(), i);
      loaded = false;
      bookFile.close();
      return false;
    }
    const TocEntry entry = readTocEntry(bookFile);
    if (entry.title.empty() || entry.href.empty() || entry.spineIndex < 0 || entry.spineIndex >= spineCount) {
      INX_SERIAL.printf("[%lu] [BMC] invalid TOC cache row index=%d title=%s href=%s spine=%d\n", millis(), i,
                        entry.title.c_str(), entry.href.c_str(), entry.spineIndex);
      loaded = false;
      bookFile.close();
      return false;
    }
  }
  INX_SERIAL.printf("[%lu] [BMC] Loaded cache data: %d spine, %d TOC, %d CSS entries\n", millis(), spineCount, tocCount,
                cssCount);
  return true;
}

BookMetadataCache::SpineEntry BookMetadataCache::getSpineEntry(const int index) {
  if (!loaded) {
    INX_SERIAL.printf("[%lu] [BMC] getSpineEntry called but cache not loaded\n", millis());
    return {};
  }

  if (index < 0 || index >= static_cast<int>(spineCount)) {
    INX_SERIAL.printf("[%lu] [BMC] getSpineEntry index %d out of range\n", millis(), index);
    return {};
  }

  if (memoryLoaded) {
    if (static_cast<size_t>(index) >= memorySpineEntries.size()) return {};
    return memorySpineEntries[static_cast<size_t>(index)];
  }

  if (temporaryLoaded) {
    temporarySpineFile.seek(0);
    SpineEntry entry;
    for (int i = 0; i <= index; ++i) entry = readSpineEntry(temporarySpineFile);
    return entry;
  }
  bookFile.seek(lutOffset + sizeof(uint32_t) * index);
  uint32_t spineEntryPos;
  serialization::readPod(bookFile, spineEntryPos);
  bookFile.seek(spineEntryPos);
  return readSpineEntry(bookFile);
}

BookMetadataCache::TocEntry BookMetadataCache::getTocEntry(const int index) {
  if (!loaded) {
    INX_SERIAL.printf("[%lu] [BMC] getTocEntry called but cache not loaded\n", millis());
    return {};
  }

  if (index < 0 || index >= static_cast<int>(tocCount)) {
    INX_SERIAL.printf("[%lu] [BMC] getTocEntry index %d out of range\n", millis(), index);
    return {};
  }

  if (memoryLoaded) {
    if (static_cast<size_t>(index) >= memoryTocEntries.size()) return {};
    const TocEntry& entry = memoryTocEntries[static_cast<size_t>(index)];
    if (index < 4) {
      INX_SERIAL.printf("[%lu] [BMC][TOC-READ] index=%d source=memory valid=1 title_len=%u href_len=%u spine=%d\n",
                        millis(), index, static_cast<unsigned>(entry.title.size()),
                        static_cast<unsigned>(entry.href.size()), entry.spineIndex);
    }
    return entry;
  }

  if (temporaryLoaded) {
    const bool resetOk = temporaryTocFile.seek(0);
    TocEntry entry;
    for (int i = 0; i <= index; ++i) entry = readTocEntry(temporaryTocFile);
    if (index < 4) {
      INX_SERIAL.printf("[%lu] [BMC][TOC-READ] index=%d source=temporary valid=%d reset=%d size=%lu pos=%lu "
                        "title_len=%u href_len=%u spine=%d\n",
                        millis(), index, temporaryTocFile ? 1 : 0, resetOk ? 1 : 0,
                        static_cast<unsigned long>(temporaryTocFile.size()),
                        static_cast<unsigned long>(temporaryTocFile.position()),
                        static_cast<unsigned>(entry.title.size()), static_cast<unsigned>(entry.href.size()),
                        entry.spineIndex);
    }
    return entry;
  }
  const uint32_t lutPos = lutOffset + sizeof(uint32_t) * spineCount + sizeof(uint32_t) * index;
  const bool lutSeekOk = bookFile.seek(lutPos);
  uint32_t tocEntryPos = 0;
  const int lutBytes = bookFile.read(reinterpret_cast<uint8_t*>(&tocEntryPos), sizeof(tocEntryPos));
  const bool entrySeekOk = bookFile.seek(tocEntryPos);
  TocEntry entry = readTocEntry(bookFile);
  if (index < 4) {
    INX_SERIAL.printf("[%lu] [BMC][TOC-READ] index=%d source=book valid=%d size=%lu lut=%lu seek=%d bytes=%d "
                      "entry=%lu entry_seek=%d pos=%lu title_len=%u href_len=%u spine=%d\n",
                      millis(), index, bookFile ? 1 : 0, static_cast<unsigned long>(bookFile.size()),
                      static_cast<unsigned long>(lutPos), lutSeekOk ? 1 : 0, lutBytes,
                      static_cast<unsigned long>(tocEntryPos), entrySeekOk ? 1 : 0,
                      static_cast<unsigned long>(bookFile.position()), static_cast<unsigned>(entry.title.size()),
                      static_cast<unsigned>(entry.href.size()), entry.spineIndex);
  }
  return entry;
}

BookMetadataCache::CssEntry BookMetadataCache::getCssEntry(const int index) {
  if (!loaded) {
    INX_SERIAL.printf("[%lu] [BMC] getCssEntry called but cache not loaded\n", millis());
    return {};
  }

  if (index < 0 || index >= static_cast<int>(cssCount)) {
    INX_SERIAL.printf("[%lu] [BMC] getCssEntry index %d out of range\n", millis(), index);
    return {};
  }

  if (memoryLoaded) {
    if (static_cast<size_t>(index) >= memoryCssEntries.size()) return {};
    return memoryCssEntries[static_cast<size_t>(index)];
  }

  if (temporaryLoaded) {
    temporaryCssFile.seek(0);
    CssEntry entry;
    for (int i = 0; i <= index; ++i) entry = readCssEntry(temporaryCssFile);
    return entry;
  }
  bookFile.seek(lutOffset + sizeof(uint32_t) * spineCount + sizeof(uint32_t) * tocCount + sizeof(uint32_t) * index);
  uint32_t cssEntryPos;
  serialization::readPod(bookFile, cssEntryPos);
  bookFile.seek(cssEntryPos);
  return readCssEntry(bookFile);
}

std::string BookMetadataCache::getCssContent(const std::string& cssPath) {
  if (!loaded) {
    INX_SERIAL.printf("[%lu] [BMC] getCssContent called but cache not loaded\n", millis());
    return "";
  }

  for (int i = 0; i < static_cast<int>(cssCount); i++) {
    auto cssEntry = getCssEntry(i);
    if (cssEntry.path == cssPath) {
      return cssEntry.content;
    }
  }

  INX_SERIAL.printf("[%lu] [BMC] CSS file not found: %s\n", millis(), cssPath.c_str());
  return "";
}

std::vector<std::string> BookMetadataCache::getAllCssPaths() {
  std::vector<std::string> paths;
  if (!loaded) {
    INX_SERIAL.printf("[%lu] [BMC] getAllCssPaths called but cache not loaded\n", millis());
    return paths;
  }

  paths.reserve(cssCount);
  for (int i = 0; i < static_cast<int>(cssCount); i++) {
    auto cssEntry = getCssEntry(i);
    paths.push_back(cssEntry.path);
  }

  return paths;
}

BookMetadataCache::SpineEntry BookMetadataCache::readSpineEntry(FsFile& file) const {
  SpineEntry entry;
  serialization::readString(file, entry.href);
  serialization::readPod(file, entry.cumulativeSize);
  serialization::readPod(file, entry.tocIndex);
  return entry;
}

BookMetadataCache::TocEntry BookMetadataCache::readTocEntry(FsFile& file) const {
  TocEntry entry;
  serialization::readString(file, entry.title);
  serialization::readString(file, entry.href);
  serialization::readString(file, entry.anchor);
  serialization::readPod(file, entry.level);
  serialization::readPod(file, entry.spineIndex);
  return entry;
}

BookMetadataCache::CssEntry BookMetadataCache::readCssEntry(FsFile& file) const {
  CssEntry entry;
  if (!readCssString(file, entry.path, 1024) || !readCssString(file, entry.content, kMaxParsedCssBytes)) {
    entry.path.clear();
    entry.content.clear();
    entry.size = 0;
    return entry;
  }
  serialization::readPod(file, entry.size);
  return entry;
}
