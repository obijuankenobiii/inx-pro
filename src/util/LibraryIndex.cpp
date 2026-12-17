#include "LibraryIndex.h"

#include <Arduino.h>

#include <algorithm>
#include <array>
#include <cctype>
#include <cstring>
#include <strings.h>
#include <unordered_map>
#include <cmath>

#include "SdIoMutex.h"
#include "state/BookProgress.h"
#include "state/RecentBooks.h"
#include "util/AudioFolderCover.h"

namespace {

constexpr char indexPath[] = "/.metadata/library/library.idx";
constexpr char folderIndexPath[] = "/.metadata/library/folder.idx";
constexpr char thumbnailIndexPath[] = "/.metadata/library/thumb3x2.idx";
constexpr char searchPath[] = "/.metadata/library/search";
constexpr char searchMagic[] = "LIXS";
constexpr char folderIndexMagic[] = "FLDX";
constexpr char thumbnailIndexMagic[] = "T3IX";
// The record layout is unchanged; version 3 invalidates indexes created
// before standalone image files were included in the library scan.
constexpr uint8_t indexVersion = 3;
constexpr uint8_t legacyIndexVersion = 1;
constexpr uint8_t searchVersion = 1;
constexpr uint8_t folderIndexVersion = 3;
constexpr uint8_t thumbnailIndexVersion = 2;
constexpr uint8_t folderRecordMarker = 0xFD;
constexpr int bucketCount = 26;

uint32_t cachedThumbnailSourceSize = 0;
LibraryIndex::BookVector cachedThumbnailBooks;

template <typename StringT>
bool readText(FsFile& file, const size_t length, StringT& value) {
  value.clear();
  if (length == 0) return true;

  std::vector<char, EpubPsramAllocator<char>> buffer(length + 1, '\0');
  if (file.read(buffer.data(), length) != length) return false;
  value.assign(buffer.data(), length);
  return true;
}

bool skipText(FsFile& file, const size_t length) {
  return file.seek(file.position() + length);
}

std::string lower(const std::string& value) {
  std::string out = value;
  for (char& c : out) {
    c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  }
  return out;
}

bool isIndexedFileExtension(const char* name) {
  if (!name) return false;
  const char* extension = strrchr(name, '.');
  if (!extension) return false;
  return strcasecmp(extension, ".epub") == 0 || strcasecmp(extension, ".txt") == 0 ||
         strcasecmp(extension, ".md") == 0 || strcasecmp(extension, ".xtc") == 0 ||
         strcasecmp(extension, ".xtch") == 0 || strcasecmp(extension, ".pdf") == 0 ||
         strcasecmp(extension, ".mp3") == 0 || strcasecmp(extension, ".m4a") == 0 ||
         strcasecmp(extension, ".m4b") == 0 || strcasecmp(extension, ".jpg") == 0 ||
         strcasecmp(extension, ".jpeg") == 0 || strcasecmp(extension, ".png") == 0 ||
         strcasecmp(extension, ".bmp") == 0;
}

bool isStandaloneImagePath(const std::string& path) {
  const std::string value = lower(path);
  return (value.size() >= 4 && (value.compare(value.size() - 4, 4, ".jpg") == 0 ||
                               value.compare(value.size() - 4, 4, ".png") == 0 ||
                               value.compare(value.size() - 4, 4, ".bmp") == 0)) ||
         (value.size() >= 5 && value.compare(value.size() - 5, 5, ".jpeg") == 0);
}

uint32_t folderHash(const std::string& value) {
  uint32_t hash = 2166136261u;
  for (const unsigned char c : value) {
    hash ^= c;
    hash *= 16777619u;
  }
  return hash | 1u;
}

std::string parentPath(const std::string& path) {
  if (path.empty() || path == "/") return "/";
  const size_t slash = path.find_last_of('/');
  if (slash == std::string::npos || slash == 0) return "/";
  return path.substr(0, slash);
}

template <typename StringT>
bool writeSizedText(FsFile& file, const StringT& value) {
  const uint16_t length = static_cast<uint16_t>(std::min<size_t>(value.size(), UINT16_MAX));
  return file.write(&length, sizeof(length)) == sizeof(length) &&
         (length == 0 || file.write(value.data(), length) == length);
}

template <typename StringT>
bool readSizedText(FsFile& file, StringT& value) {
  uint16_t length = 0;
  if (file.read(&length, sizeof(length)) != sizeof(length)) return false;
  return readText(file, length, value);
}

int matchScore(const std::string& query, const LibraryIndex::Book& book) {
  if (query.empty()) return 0;

  const std::string needle = lower(query);
  const std::string title = lower(LibraryIndex::toStdString(book.title));
  const std::string folder = lower(LibraryIndex::toStdString(book.folder));
  const std::string path = lower(LibraryIndex::toStdString(book.path));

  if (title == needle) return 0;
  if (title.rfind(needle, 0) == 0) return 10;
  if (title.find(needle) != std::string::npos) return 20;
  if (folder.find(needle) != std::string::npos) return 40;
  if (path.find(needle) != std::string::npos) return 60;

  size_t at = 0;
  int gaps = 0;
  for (const char c : needle) {
    const size_t found = title.find(c, at);
    if (found == std::string::npos) return -1;
    gaps += static_cast<int>(found - at);
    at = found + 1;
  }
  return 100 + gaps;
}

bool readBook(FsFile& file, LibraryIndex::Book& book) {
  uint16_t pathLength = 0;
  if (file.read(&pathLength, sizeof(pathLength)) != sizeof(pathLength)) return false;
  if (!readText(file, pathLength, book.path)) return false;

  uint8_t nameLength = 0;
  if (file.read(&nameLength, sizeof(nameLength)) != sizeof(nameLength)) return false;
  if (!skipText(file, nameLength)) return false;

  uint8_t titleLength = 0;
  if (file.read(&titleLength, sizeof(titleLength)) != sizeof(titleLength)) return false;
  if (!readText(file, titleLength, book.title)) return false;

  uint8_t folderLength = 0;
  if (file.read(&folderLength, sizeof(folderLength)) != sizeof(folderLength)) return false;
  return readText(file, folderLength, book.folder);
}

bool readDirectory(FsFile& file, const uint8_t version, std::string& path, uint16_t& entryCount,
                   uint16_t& bookCount, uint16_t& folderCount) {
  uint16_t pathLength = 0;
  if (file.read(&pathLength, sizeof(pathLength)) != sizeof(pathLength) || !readText(file, pathLength, path)) {
    return false;
  }

  entryCount = 0;
  bookCount = 0;
  folderCount = 0;
  if (file.read(&entryCount, sizeof(entryCount)) != sizeof(entryCount)) return false;
  if (version == legacyIndexVersion) return true;
  return file.read(&bookCount, sizeof(bookCount)) == sizeof(bookCount) &&
         file.read(&folderCount, sizeof(folderCount)) == sizeof(folderCount);
}

std::string folderName(const std::string& path) {
  if (path.empty() || path == "/") return "Library";
  const size_t slash = path.find_last_of('/');
  const std::string name = slash == std::string::npos ? path : path.substr(slash + 1);
  return name.empty() ? "Library" : name;
}

bool readEntry(FsFile& file, const uint8_t marker, const uint8_t version, LibraryIndex::Book& book, bool& found) {
  found = false;
  if (marker == 0x01) {
    book = {};
    found = readBook(file, book);
    return found;
  }
  if (marker == 0xFF) {
    std::string path;
    uint16_t entryCount = 0;
    uint16_t bookCount = 0;
    uint16_t folderCount = 0;
    if (!readDirectory(file, version, path, entryCount, bookCount, folderCount)) return false;
    if (path == "/" || entryCount == 0) return true;
    book = {};
    book.type = LibraryIndex::Book::Type::FOLDER;
    book.path = path;
    book.title = folderName(path);
    const size_t slash = path.find_last_of('/');
    book.folder = slash <= 0 ? "Library" : path.substr(0, slash);
    book.bookCount = bookCount;
    book.folderCount = folderCount;
    book.hasMetadata = version == indexVersion;
    found = true;
    return true;
  }
  return marker == 0xFE;
}

bool readIndexHeader(FsFile& file, uint8_t& version);

bool writeFolderBook(FsFile& file, const LibraryIndex::Book& book) {
  const uint8_t marker = book.type == LibraryIndex::Book::Type::FOLDER ? 0xFF : 0x01;
  if (file.write(&marker, sizeof(marker)) != sizeof(marker) || !writeSizedText(file, book.path) ||
      !writeSizedText(file, book.title) || !writeSizedText(file, book.folder) ||
      !writeSizedText(file, book.author) || !writeSizedText(file, book.rating) ||
      !writeSizedText(file, book.thumbnailPath)) {
    return false;
  }

  const uint8_t hasMetadata = book.hasMetadata ? 1 : 0;
  const uint8_t progressCached = book.progressCached ? 1 : 0;
  if (file.write(&hasMetadata, sizeof(hasMetadata)) != sizeof(hasMetadata) ||
      file.write(&progressCached, sizeof(progressCached)) != sizeof(progressCached) ||
      file.write(&book.progressPercent, sizeof(book.progressPercent)) != sizeof(book.progressPercent)) {
    return false;
  }
  if (book.type != LibraryIndex::Book::Type::FOLDER) return true;

  if (file.write(&book.bookCount, sizeof(book.bookCount)) != sizeof(book.bookCount) ||
      file.write(&book.folderCount, sizeof(book.folderCount)) != sizeof(book.folderCount) ||
      !writeSizedText(file, book.firstBookPath) || !writeSizedText(file, book.singleBookTitle)) {
    return false;
  }
  for (const LibraryIndex::String& coverBookPath : book.coverBookPaths) {
    if (!writeSizedText(file, coverBookPath)) return false;
  }
  return true;
}

bool readFolderBook(FsFile& file, LibraryIndex::Book& book) {
  uint8_t marker = 0;
  if (file.read(&marker, sizeof(marker)) != sizeof(marker) || (marker != 0x01 && marker != 0xFF)) return false;

  book = {};
  book.type = marker == 0xFF ? LibraryIndex::Book::Type::FOLDER : LibraryIndex::Book::Type::BOOK;
  if (!readSizedText(file, book.path) || !readSizedText(file, book.title) || !readSizedText(file, book.folder) ||
      !readSizedText(file, book.author) || !readSizedText(file, book.rating) ||
      !readSizedText(file, book.thumbnailPath)) {
    return false;
  }

  uint8_t hasMetadata = 0;
  uint8_t progressCached = 0;
  if (file.read(&hasMetadata, sizeof(hasMetadata)) != sizeof(hasMetadata) ||
      file.read(&progressCached, sizeof(progressCached)) != sizeof(progressCached) ||
      file.read(&book.progressPercent, sizeof(book.progressPercent)) != sizeof(book.progressPercent)) {
    return false;
  }
  book.hasMetadata = hasMetadata != 0;
  book.progressCached = progressCached != 0;
  if (book.type != LibraryIndex::Book::Type::FOLDER) return true;

  if (file.read(&book.bookCount, sizeof(book.bookCount)) != sizeof(book.bookCount) ||
      file.read(&book.folderCount, sizeof(book.folderCount)) != sizeof(book.folderCount) ||
      !readSizedText(file, book.firstBookPath) || !readSizedText(file, book.singleBookTitle)) {
    return false;
  }
  for (LibraryIndex::String& coverBookPath : book.coverBookPaths) {
    if (!readSizedText(file, coverBookPath)) return false;
  }
  return true;
}

bool writeThumbnailIndex(const std::unordered_map<std::string, LibraryIndex::Book>& books,
                         const uint32_t sourceSize) {
  const std::string temporaryPath = std::string(thumbnailIndexPath) + ".tmp";
  SdMan.remove(temporaryPath.c_str());
  FsFile output = SdMan.open(temporaryPath.c_str(), O_WRITE | O_CREAT | O_TRUNC);
  if (!output) return false;

  const uint8_t version = thumbnailIndexVersion;
  const uint32_t count = static_cast<uint32_t>(books.size());
  bool written = output.write(thumbnailIndexMagic, 4) == 4 &&
                 output.write(&version, sizeof(version)) == sizeof(version) &&
                 output.write(&sourceSize, sizeof(sourceSize)) == sizeof(sourceSize) &&
                 output.write(&count, sizeof(count)) == sizeof(count);
  if (written) {
    for (const auto& pair : books) {
      if (!writeFolderBook(output, pair.second)) {
        written = false;
        break;
      }
    }
  }
  output.close();
  if (!written) {
    SdMan.remove(temporaryPath.c_str());
    return false;
  }
  SdMan.remove(thumbnailIndexPath);
  if (!SdMan.rename(temporaryPath.c_str(), thumbnailIndexPath)) {
    SdMan.remove(temporaryPath.c_str());
    return false;
  }
  return true;
}

struct FolderSummary {
  std::string firstBookPath;
  std::string singleBookTitle;
  std::array<std::string, 4> coverBookPaths{};
  uint32_t bookCount = 0;
};

std::string indexedThumbnailPath(const std::string& bookPath) {
  if (isStandaloneImagePath(bookPath)) return bookPath;
  const std::string folderCover = AudioFolderCover::find(bookPath);
  if (!folderCover.empty()) return folderCover;

  std::string extension = bookPath;
  std::transform(extension.begin(), extension.end(), extension.begin(), [](const unsigned char character) {
    return static_cast<char>(std::tolower(character));
  });
  const bool xtc = extension.size() >= 4 && extension.compare(extension.size() - 4, 4, ".xtc") == 0;
  const char* roots[] = {xtc ? "/.metadata/xtc" : "/.metadata/epub",
                         xtc ? "/.metadata/epub" : "/.metadata/xtc"};
  const char* names[] = {"thumb.jpg", "thumb.png", "thumb.bmp", "cover.jpg", "cover.png", "cover.bmp"};
  for (const char* root : roots) {
    const std::string directory = std::string(root) + "/" + std::to_string(std::hash<std::string>{}(bookPath));
    for (const char* name : names) {
      const std::string path = directory + "/" + name;
      if (SdMan.exists(path.c_str())) return path;
    }
    if (SdMan.exists((directory + "/library.idrc").c_str()) ||
        SdMan.exists((directory + "/cover.idrc").c_str())) {
      return directory + "/cover.jpg";
    }
  }
  return {};
}

float indexedProgressPercent(const std::string& path, bool& cached) {
  for (const RecentBook& recent : RECENT_BOOKS.getBooks()) {
    if (recent.path == path && recent.progress >= 0.0f) {
      cached = true;
      return std::max(0.0f, std::min(100.0f, recent.progress * 100.0f));
    }
  }

  BookProgress progress("/.metadata/epub/" + std::to_string(std::hash<std::string>{}(path)));
  BookProgress::Data data;
  if (!progress.load(data)) {
    cached = true;
    return 0.0f;
  }
  cached = true;
  return std::max(0.0f, std::min(100.0f, data.progressPercent));
}

bool buildFolderIndex() {
  FsFile source = SdMan.open(indexPath, O_READ);
  uint8_t version = 0;
  if (!source || !readIndexHeader(source, version)) {
    if (source) source.close();
    return false;
  }
  const uint32_t sourceSize = static_cast<uint32_t>(source.size());

  std::unordered_map<std::string, std::vector<LibraryIndex::Book>> children;
  std::unordered_map<std::string, LibraryIndex::Book> books;
  while (source.available()) {
    uint8_t marker = 0;
    if (source.read(&marker, sizeof(marker)) != sizeof(marker)) {
      source.close();
      return false;
    }
    LibraryIndex::Book entry;
    bool found = false;
    if (!readEntry(source, marker, version, entry, found)) {
      source.close();
      return false;
    }
    if (!found) continue;
    if (entry.type == LibraryIndex::Book::Type::FOLDER) {
      children[parentPath(LibraryIndex::toStdString(entry.path))].push_back(std::move(entry));
    } else {
      const std::string entryPath = LibraryIndex::toStdString(entry.path);
      entry.thumbnailPath = indexedThumbnailPath(entryPath).c_str();
      entry.progressPercent = indexedProgressPercent(entryPath, entry.progressCached);
      books[entryPath] = entry;
      children[parentPath(entryPath)].push_back(std::move(entry));
    }
  }
  source.close();

  if (!writeThumbnailIndex(books, sourceSize)) {
    INX_SERIAL.printf("[LIBRARY] Thumbnail index unavailable; using folder.idx fallback\n");
  }

  std::unordered_map<std::string, FolderSummary> summaries;
  for (const auto& pair : books) {
    const LibraryIndex::Book& book = pair.second;
    std::string folder = parentPath(LibraryIndex::toStdString(book.path));
    while (true) {
      FolderSummary& summary = summaries[folder];
      ++summary.bookCount;
      if (summary.firstBookPath.empty()) summary.firstBookPath = LibraryIndex::toStdString(book.path);
      if (summary.bookCount == 1) {
        summary.singleBookTitle = LibraryIndex::toStdString(book.title);
      } else if (summary.bookCount == 2) {
        summary.singleBookTitle.clear();
      }
      for (std::string& coverBookPath : summary.coverBookPaths) {
        if (coverBookPath.empty()) {
          coverBookPath = LibraryIndex::toStdString(book.path);
          break;
        }
      }
      if (folder == "/") break;
      folder = parentPath(folder);
    }
  }

  for (auto& pair : children) {
    for (LibraryIndex::Book& child : pair.second) {
      if (child.type != LibraryIndex::Book::Type::FOLDER) continue;
      const auto summary = summaries.find(LibraryIndex::toStdString(child.path));
      if (summary == summaries.end()) continue;
      child.firstBookPath = summary->second.firstBookPath;
      child.singleBookTitle = summary->second.singleBookTitle;
      for (size_t coverIndex = 0; coverIndex < child.coverBookPaths.size(); ++coverIndex) {
        child.coverBookPaths[coverIndex] = summary->second.coverBookPaths[coverIndex].c_str();
      }
      const auto firstBook = books.find(summary->second.firstBookPath);
      child.thumbnailPath = firstBook == books.end() ? "" : firstBook->second.thumbnailPath.c_str();
      child.bookCount = static_cast<uint16_t>(std::min<uint32_t>(summary->second.bookCount, UINT16_MAX));
      child.hasMetadata = true;
    }
  }

  if (children.find("/") == children.end()) children["/"] = {};
  const size_t recordCount = children.size();
  size_t bucketCountForFolders = 1;
  while (bucketCountForFolders < std::max<size_t>(64, recordCount * 2)) bucketCountForFolders <<= 1;

  const std::string temporaryPath = std::string(folderIndexPath) + ".tmp";
  SdMan.remove(temporaryPath.c_str());
  FsFile output = SdMan.open(temporaryPath.c_str(), O_WRITE | O_CREAT | O_TRUNC);
  if (!output) return false;

  const uint8_t folderVersion = folderIndexVersion;
  const uint32_t bucketCountValue = static_cast<uint32_t>(bucketCountForFolders);
  const uint32_t recordCountValue = static_cast<uint32_t>(recordCount);
  bool written = output.write(folderIndexMagic, 4) == 4 &&
                 output.write(&folderVersion, sizeof(folderVersion)) == sizeof(folderVersion) &&
                 output.write(&sourceSize, sizeof(sourceSize)) == sizeof(sourceSize) &&
                 output.write(&bucketCountValue, sizeof(bucketCountValue)) == sizeof(bucketCountValue) &&
                 output.write(&recordCountValue, sizeof(recordCountValue)) == sizeof(recordCountValue);
  const uint32_t tableOffset = output.position();
  std::vector<std::pair<uint32_t, uint32_t>> table(bucketCountForFolders, {0, 0});
  if (written) {
    for (size_t i = 0; i < bucketCountForFolders; ++i) {
      const uint32_t zero = 0;
      written = output.write(&zero, sizeof(zero)) == sizeof(zero) &&
                output.write(&zero, sizeof(zero)) == sizeof(zero);
      if (!written) break;
    }
  }

  if (written) {
    for (const auto& pair : children) {
      const uint32_t recordOffset = output.position();
      const uint8_t marker = folderRecordMarker;
      const uint16_t entryCount = static_cast<uint16_t>(std::min<size_t>(pair.second.size(), UINT16_MAX));
      written = output.write(&marker, sizeof(marker)) == sizeof(marker) && writeSizedText(output, pair.first) &&
                output.write(&entryCount, sizeof(entryCount)) == sizeof(entryCount);
      if (!written) break;
      for (size_t index = 0; index < entryCount; ++index) {
        if (!writeFolderBook(output, pair.second[index])) {
          written = false;
          break;
        }
      }
      if (!written) break;

      const uint32_t hash = folderHash(pair.first);
      size_t slot = hash & (bucketCountForFolders - 1);
      bool placed = false;
      for (size_t probe = 0; probe < bucketCountForFolders; ++probe) {
        if (table[slot].first == 0) {
          table[slot] = {hash, recordOffset};
          placed = true;
          break;
        }
        slot = (slot + 1) & (bucketCountForFolders - 1);
      }
      if (!placed) {
        written = false;
        break;
      }
    }
  }

  if (written) {
    output.seek(tableOffset);
    for (const auto& entry : table) {
      written = output.write(&entry.first, sizeof(entry.first)) == sizeof(entry.first) &&
                output.write(&entry.second, sizeof(entry.second)) == sizeof(entry.second);
      if (!written) break;
    }
  }
  output.close();
  if (!written) {
    SdMan.remove(temporaryPath.c_str());
    return false;
  }
  SdMan.remove(folderIndexPath);
  if (!SdMan.rename(temporaryPath.c_str(), folderIndexPath)) {
    SdMan.remove(temporaryPath.c_str());
    return false;
  }
  return true;
}

bool readIndexHeader(FsFile& file, uint8_t& version) {
  char magic[4] = {};
  return file.read(magic, sizeof(magic)) == sizeof(magic) && memcmp(magic, "LIBX", sizeof(magic)) == 0 &&
         file.read(&version, sizeof(version)) == sizeof(version) &&
         (version == legacyIndexVersion || version == indexVersion);
}

int bucket(const char value) {
  const char letter = static_cast<char>(std::tolower(static_cast<unsigned char>(value)));
  return letter >= 'a' && letter <= 'z' ? letter - 'a' : -1;
}

std::string bucketPath(const int index, const bool temporary = false) {
  std::string path = std::string(searchPath) + "/" + static_cast<char>('a' + index) + ".idx";
  if (temporary) path += ".tmp";
  return path;
}

void removeSearchIndex() {
  for (int index = 0; index < bucketCount; ++index) {
    const std::string path = bucketPath(index);
    const std::string temporary = bucketPath(index, true);
    SdMan.remove(path.c_str());
    SdMan.remove(temporary.c_str());
  }
}

void addOffset(const LibraryIndex::Book& book, const uint32_t offset,
               std::array<std::vector<uint32_t>, bucketCount>& offsets) {
  std::array<bool, bucketCount> used{};
  const auto addText = [&used, &offsets](const std::string& text) {
    for (const char value : text) {
      const int index = bucket(value);
      if (index >= 0) used[static_cast<size_t>(index)] = true;
    }
  };
  addText(LibraryIndex::toStdString(book.title));
  addText(LibraryIndex::toStdString(book.folder));
  addText(LibraryIndex::toStdString(book.path));
  for (int index = 0; index < bucketCount; ++index) {
    if (used[static_cast<size_t>(index)]) offsets[static_cast<size_t>(index)].push_back(offset);
  }
}

bool writeSearchIndex(const std::array<std::vector<uint32_t>, bucketCount>& offsets, const uint32_t sourceSize) {
  SdMan.mkdir(searchPath);
  for (int index = 0; index < bucketCount; ++index) {
    const std::string temporary = bucketPath(index, true);
    const std::string path = bucketPath(index);
    SdMan.remove(temporary.c_str());
    FsFile file = SdMan.open(temporary.c_str(), O_WRITE | O_CREAT | O_TRUNC);
    if (!file) return false;

    const uint32_t count = static_cast<uint32_t>(offsets[static_cast<size_t>(index)].size());
    bool written = file.write(searchMagic, 4) == 4 && file.write(&searchVersion, sizeof(searchVersion)) == sizeof(searchVersion) &&
                   file.write(&sourceSize, sizeof(sourceSize)) == sizeof(sourceSize) &&
                   file.write(&count, sizeof(count)) == sizeof(count);
    if (written && count > 0) {
      const size_t bytes = static_cast<size_t>(count) * sizeof(uint32_t);
      written = file.write(offsets[static_cast<size_t>(index)].data(), bytes) == bytes;
    }
    file.close();
    if (!written) {
      SdMan.remove(temporary.c_str());
      return false;
    }
    SdMan.remove(path.c_str());
    if (!SdMan.rename(temporary.c_str(), path.c_str())) {
      SdMan.remove(temporary.c_str());
      return false;
    }
  }
  return true;
}

bool buildSearchIndex() {
  FsFile file = SdMan.open(indexPath, O_READ);
  uint8_t version = 0;
  if (!file || !readIndexHeader(file, version)) {
    if (file) file.close();
    return false;
  }

  const uint32_t sourceSize = static_cast<uint32_t>(file.size());
  std::array<std::vector<uint32_t>, bucketCount> offsets;
  int entries = 0;
  while (file.available()) {
    const uint32_t offset = file.position();
    uint8_t marker = 0;
    if (file.read(&marker, sizeof(marker)) != sizeof(marker)) break;
    LibraryIndex::Book book;
    bool found = false;
    if (!readEntry(file, marker, version, book, found)) {
      file.close();
      return false;
    }
    if (found) addOffset(book, offset, offsets);
    if (++entries % 64 == 0) vTaskDelay(pdMS_TO_TICKS(1));
  }
  file.close();
  return writeSearchIndex(offsets, sourceSize);
}

bool readSearchOffsets(const int index, const uint32_t sourceSize, std::vector<uint32_t>& offsets) {
  offsets.clear();
  if (index < 0 || index >= bucketCount) return false;
  FsFile file = SdMan.open(bucketPath(index).c_str(), O_READ);
  if (!file) return false;

  char magic[4] = {};
  uint8_t version = 0;
  uint32_t indexedSize = 0;
  uint32_t count = 0;
  bool valid = file.read(magic, sizeof(magic)) == sizeof(magic) && memcmp(magic, searchMagic, sizeof(magic)) == 0 &&
               file.read(&version, sizeof(version)) == sizeof(version) && version == searchVersion &&
               file.read(&indexedSize, sizeof(indexedSize)) == sizeof(indexedSize) && indexedSize == sourceSize &&
               file.read(&count, sizeof(count)) == sizeof(count);
  const uint32_t remaining = valid && file.size() >= file.position()
                                 ? static_cast<uint32_t>(file.size() - file.position())
                                 : 0;
  valid = valid && count <= remaining / sizeof(uint32_t);
  if (valid && count > 0) {
    offsets.resize(count);
    valid = file.read(offsets.data(), static_cast<size_t>(count) * sizeof(uint32_t)) ==
            static_cast<size_t>(count) * sizeof(uint32_t);
  }
  file.close();
  if (!valid) offsets.clear();
  return valid;
}

struct Match {
  int score;
  LibraryIndex::Book book;
};

void addMatch(const std::string& query, LibraryIndex::Book&& book, std::vector<Match>& matches) {
  const int score = matchScore(query, book);
  if (score >= 0) matches.push_back({score, std::move(book)});
}

bool scanIndex(FsFile& file, const uint8_t version, const std::string& query, std::vector<Match>& matches) {
  while (file.available()) {
    uint8_t marker = 0;
    if (file.read(&marker, sizeof(marker)) != sizeof(marker)) return false;
    LibraryIndex::Book book;
    bool found = false;
    if (!readEntry(file, marker, version, book, found)) return false;
    if (found) addMatch(query, std::move(book), matches);
  }
  return true;
}

}

bool LibraryIndex::hasIndex() { return SdMan.exists(indexPath); }

bool LibraryIndex::deleteIndex() {
  removeSearchIndex();
  cachedThumbnailSourceSize = 0;
  cachedThumbnailBooks.clear();
  const bool removedIndex = SdMan.remove(indexPath);
  SdMan.remove(folderIndexPath);
  SdMan.remove((std::string(folderIndexPath) + ".tmp").c_str());
  SdMan.remove(thumbnailIndexPath);
  SdMan.remove((std::string(thumbnailIndexPath) + ".tmp").c_str());
  return removedIndex;
}

int LibraryIndex::countBooks(FsFile& dir, const int depth) {
  if (depth > 32) {
    return 0;
  }

  int count = 0;
  dir.rewindDirectory();
  char name[256];
  FsFile file;
  while (openNextEntry(dir, file)) {
    file.getName(name, sizeof(name));
    if (shouldSkipEntry(name)) {
      file.close();
      continue;
    }

    if (file.isDirectory()) {
      count += countBooks(file, depth + 1);
    } else {
      if (isIndexedFileExtension(name)) {
        ++count;
      }
    }
    file.close();
  }
  return count;
}

void LibraryIndex::indexAll(const std::function<void(int, int, const char*)>& progress) {
  SdIoMutex::Lock lock;
  cachedThumbnailSourceSize = 0;
  cachedThumbnailBooks.clear();
  if (!SdMan.exists("/.metadata")) {
    SdMan.mkdir("/.metadata");
  }
  if (!SdMan.exists("/.metadata/library")) {
    SdMan.mkdir("/.metadata/library");
  }
  SdMan.remove(indexPath);
  SdMan.remove(folderIndexPath);
  SdMan.remove((std::string(folderIndexPath) + ".tmp").c_str());
  SdMan.remove(thumbnailIndexPath);
  SdMan.remove((std::string(thumbnailIndexPath) + ".tmp").c_str());
  removeSearchIndex();

  vTaskDelay(10 / portTICK_PERIOD_MS);

  int totalBooks = 0;
  FsFile root = SdMan.open("/");
  if (root) {
    totalBooks = countBooks(root);
    root.close();
  }

  if (totalBooks == 0) {
    if (progress) {
      progress(0, 0, "No books found");
    }
    return;
  }

  if (progress) {
    progress(0, totalBooks, "");
  }

  FsFile index = SdMan.open(indexPath, O_WRITE | O_CREAT | O_TRUNC);
  if (!index) {
    if (progress) {
      progress(0, 0, "Failed to create index");
    }
    return;
  }

  index.write("LIBX", 4);
  uint8_t version = indexVersion;
  index.write(&version, 1);

  root = SdMan.open("/");
  if (root) {
    int currentBook = 0;
    indexDirectory(root, index, currentBook, totalBooks, progress, std::string("/"), 0);
    root.close();
  }

  index.close();
  if (!buildSearchIndex()) {
    INX_SERIAL.printf("[LIBRARY] Search index unavailable; using library.idx scan\n");
  }
  if (!buildFolderIndex()) {
    INX_SERIAL.printf("[LIBRARY] Folder index unavailable; using library.idx scan\n");
  }
  if (progress) {
    progress(totalBooks, totalBooks, "Indexing complete!");
  }
}

bool LibraryIndex::search(const std::string& query, BookVector& results, const size_t limit) {
  SdIoMutex::Lock lock;
  results.clear();
  if (!hasIndex() || limit == 0) return false;

  FsFile file = SdMan.open(indexPath, O_READ);
  if (!file) return false;
  uint8_t version = 0;
  if (!readIndexHeader(file, version)) {
    file.close();
    return false;
  }

  if (query.empty()) {
    file.seek(5);
    while (file.available()) {
      uint8_t marker = 0;
      if (file.read(&marker, sizeof(marker)) != sizeof(marker)) {
        file.close();
        results.clear();
        return false;
      }
      Book book;
      bool found = false;
      if (!readEntry(file, marker, version, book, found)) {
        file.close();
        results.clear();
        return false;
      }
      if (found) {
        results.push_back(std::move(book));
      }
    }
    file.close();

    std::sort(results.begin(), results.end(), [](const Book& left, const Book& right) {
      return lower(LibraryIndex::toStdString(left.title)) < lower(LibraryIndex::toStdString(right.title));
    });
    if (results.size() > limit) {
      results.resize(limit);
    }
    return true;
  }

  std::vector<Match> matches;
  bool searched = false;
  const int index = query.empty() ? -1 : bucket(query.front());
  std::vector<uint32_t> offsets;
  if (index >= 0 && readSearchOffsets(index, static_cast<uint32_t>(file.size()), offsets)) {
    searched = true;
    for (const uint32_t offset : offsets) {
      if (!file.seek(offset)) {
        searched = false;
        break;
      }
      uint8_t marker = 0;
      if (file.read(&marker, sizeof(marker)) != sizeof(marker)) {
        searched = false;
        break;
      }
      Book book;
      bool found = false;
      if (!readEntry(file, marker, version, book, found) || !found) {
        searched = false;
        break;
      }
      addMatch(query, std::move(book), matches);
    }
  }
  if (!searched) {
    matches.clear();
    file.seek(5);
    if (!scanIndex(file, version, query, matches)) {
      file.close();
      return false;
    }
  }
  file.close();

  std::sort(matches.begin(), matches.end(), [](const Match& left, const Match& right) {
    if (left.score != right.score) return left.score < right.score;
    return lower(LibraryIndex::toStdString(left.book.title)) <
           lower(LibraryIndex::toStdString(right.book.title));
  });

  const size_t count = std::min(limit, matches.size());
  results.reserve(count);
  for (size_t i = 0; i < count; ++i) {
    results.push_back(std::move(matches[i].book));
  }
  return true;
}

bool LibraryIndex::loadFolder(const std::string& path, BookVector& results) {
  SdIoMutex::Lock lock;
  results.clear();

  FsFile file = SdMan.open(folderIndexPath, O_READ);
  if (!file) return false;

  char magic[4] = {};
  uint8_t version = 0;
  uint32_t sourceSize = 0;
  uint32_t bucketCountValue = 0;
  uint32_t recordCount = 0;
  const bool headerValid = file.read(magic, sizeof(magic)) == sizeof(magic) &&
                           memcmp(magic, folderIndexMagic, sizeof(magic)) == 0 &&
                           file.read(&version, sizeof(version)) == sizeof(version) &&
                           version == folderIndexVersion && file.read(&sourceSize, sizeof(sourceSize)) == sizeof(sourceSize) &&
                           file.read(&bucketCountValue, sizeof(bucketCountValue)) == sizeof(bucketCountValue) &&
                           file.read(&recordCount, sizeof(recordCount)) == sizeof(recordCount);
  FsFile libraryFile = SdMan.open(indexPath, O_READ);
  const bool sourceValid = libraryFile && static_cast<uint32_t>(libraryFile.size()) == sourceSize;
  if (libraryFile) libraryFile.close();
  if (!headerValid || !sourceValid || bucketCountValue < 2 || (bucketCountValue & (bucketCountValue - 1)) != 0 ||
      recordCount == 0) {
    file.close();
    return false;
  }

  const uint32_t tableOffset = file.position();
  const uint32_t hash = folderHash(path);
  for (uint32_t probe = 0; probe < bucketCountValue; ++probe) {
    const uint32_t slot = (hash + probe) & (bucketCountValue - 1);
    if (!file.seek(tableOffset + slot * sizeof(uint32_t) * 2)) {
      file.close();
      return false;
    }

    uint32_t storedHash = 0;
    uint32_t recordOffset = 0;
    if (file.read(&storedHash, sizeof(storedHash)) != sizeof(storedHash) ||
        file.read(&recordOffset, sizeof(recordOffset)) != sizeof(recordOffset)) {
      file.close();
      return false;
    }
    if (storedHash == 0) break;
    if (storedHash != hash) continue;

    if (!file.seek(recordOffset)) {
      file.close();
      return false;
    }
    uint8_t marker = 0;
    std::string recordPath;
    uint16_t entryCount = 0;
    if (file.read(&marker, sizeof(marker)) != sizeof(marker) || marker != folderRecordMarker ||
        !readSizedText(file, recordPath) || file.read(&entryCount, sizeof(entryCount)) != sizeof(entryCount)) {
      file.close();
      return false;
    }

    if (recordPath != path) {
      for (uint16_t index = 0; index < entryCount; ++index) {
        Book ignored;
        if (!readFolderBook(file, ignored)) {
          file.close();
          return false;
        }
      }
      continue;
    }

    results.reserve(entryCount);
    for (uint16_t index = 0; index < entryCount; ++index) {
      Book entry;
      if (!readFolderBook(file, entry)) {
        results.clear();
        file.close();
        return false;
      }
      results.push_back(std::move(entry));
    }
    file.close();
    return true;
  }

  file.close();
  return false;
}

bool LibraryIndex::loadThumbnailBooks(BookVector& results) {
  SdIoMutex::Lock lock;
  results.clear();

  FsFile file = SdMan.open(thumbnailIndexPath, O_READ);
  if (!file) return false;

  char magic[4] = {};
  uint8_t version = 0;
  uint32_t sourceSize = 0;
  uint32_t count = 0;
  const bool headerValid = file.read(magic, sizeof(magic)) == sizeof(magic) &&
                           memcmp(magic, thumbnailIndexMagic, sizeof(magic)) == 0 &&
                           file.read(&version, sizeof(version)) == sizeof(version) &&
                           version == thumbnailIndexVersion && file.read(&sourceSize, sizeof(sourceSize)) == sizeof(sourceSize) &&
                           file.read(&count, sizeof(count)) == sizeof(count);
  FsFile libraryFile = SdMan.open(indexPath, O_READ);
  const bool sourceValid = libraryFile && static_cast<uint32_t>(libraryFile.size()) == sourceSize;
  if (libraryFile) libraryFile.close();
  if (!headerValid || !sourceValid) {
    file.close();
    return false;
  }

  if (cachedThumbnailSourceSize == sourceSize && cachedThumbnailBooks.size() == count) {
    results = cachedThumbnailBooks;
    file.close();
    return true;
  }

  BookVector loaded;
  loaded.reserve(count);
  for (uint32_t index = 0; index < count; ++index) {
    Book book;
    if (!readFolderBook(file, book) || book.type != Book::Type::BOOK) {
      file.close();
      return false;
    }
    loaded.push_back(std::move(book));
  }
  file.close();
  cachedThumbnailSourceSize = sourceSize;
  cachedThumbnailBooks = std::move(loaded);
  results = cachedThumbnailBooks;
  return true;
}

bool LibraryIndex::openNextEntry(FsFile& dir, FsFile& file) {
#ifdef SIMULATOR
  file = dir.openNextFile();
  return static_cast<bool>(file);
#else
  return file.openNext(&dir, O_RDONLY);
#endif
}

bool LibraryIndex::shouldSkipEntry(const char* name) {
  return name == nullptr || name[0] == '.' || strcmp(name, ".metadata") == 0 || strcasecmp(name, "sleep") == 0 ||
         strcasecmp(name, "fonts") == 0 || strcasecmp(name, "dictionaries") == 0;
}

void LibraryIndex::indexDirectory(FsFile& dir, FsFile& index, int& currentBook, const int totalBooks,
                                  const std::function<void(int, int, const char*)>& progress,
                                  const std::string& currentPath, const int depth) {
  if (depth > 32) {
    return;
  }

  dir.rewindDirectory();
  char name[256];

  uint8_t directoryMarker = 0xFF;
  index.write(&directoryMarker, 1);
  const uint16_t pathLength = static_cast<uint16_t>(currentPath.length());
  index.write(&pathLength, sizeof(pathLength));
  index.write(currentPath.c_str(), pathLength);

  uint16_t entryCount = 0;
  uint16_t bookCount = 0;
  uint16_t folderCount = 0;
  const uint32_t countPosition = index.position();
  index.write(&entryCount, sizeof(entryCount));
  const uint32_t bookCountPosition = index.position();
  index.write(&bookCount, sizeof(bookCount));
  const uint32_t folderCountPosition = index.position();
  index.write(&folderCount, sizeof(folderCount));

  FsFile file;
  while (openNextEntry(dir, file)) {
    file.getName(name, sizeof(name));
    if (shouldSkipEntry(name)) {
      file.close();
      continue;
    }

    const std::string itemPath = currentPath == "/" ? "/" + std::string(name) : currentPath + "/" + name;
    if (file.isDirectory()) {
      indexDirectory(file, index, currentBook, totalBooks, progress, itemPath, depth + 1);
      ++entryCount;
      ++folderCount;
    } else {
      if (isIndexedFileExtension(name)) {
        uint8_t bookMarker = 0x01;
        index.write(&bookMarker, 1);

        const uint16_t itemPathLength = static_cast<uint16_t>(itemPath.length());
        index.write(&itemPathLength, sizeof(itemPathLength));
        index.write(itemPath.c_str(), itemPathLength);

        const uint8_t nameLength = static_cast<uint8_t>(strlen(name));
        index.write(&nameLength, sizeof(nameLength));
        index.write(name, nameLength);

        const std::string displayName = cleanFilename(name);
        const uint8_t displayNameLength = static_cast<uint8_t>(displayName.length());
        index.write(&displayNameLength, sizeof(displayNameLength));
        index.write(displayName.c_str(), displayNameLength);

        const std::string folderName = extractFolderName(currentPath.c_str());
        const uint8_t folderNameLength = static_cast<uint8_t>(folderName.length());
        index.write(&folderNameLength, sizeof(folderNameLength));
        index.write(folderName.c_str(), folderNameLength);

        ++currentBook;
        ++entryCount;
        ++bookCount;
        if (progress) {
          progress(currentBook, totalBooks, name);
        }
      }
    }
    file.close();
  }

  const uint32_t endPosition = index.position();
  index.seek(countPosition);
  index.write(&entryCount, sizeof(entryCount));
  index.seek(bookCountPosition);
  index.write(&bookCount, sizeof(bookCount));
  index.seek(folderCountPosition);
  index.write(&folderCount, sizeof(folderCount));
  index.seek(endPosition);

  uint8_t endMarker = 0xFE;
  index.write(&endMarker, 1);
}

std::string LibraryIndex::extractFolderName(const char* path) {
  std::string result = path ? path : "";
  if (result.empty() || result == "/") {
    return "Root";
  }
  if (result.back() == '/') {
    result.pop_back();
  }
  const size_t slash = result.find_last_of('/');
  if (slash != std::string::npos) {
    const std::string folder = result.substr(slash + 1);
    return folder.empty() ? "Root" : folder;
  }
  return result;
}

std::string LibraryIndex::cleanFilename(const char* name) {
  std::string result = name ? name : "";
  const size_t dot = result.find_last_of('.');
  if (dot != std::string::npos) {
    result.resize(dot);
  }
  std::replace(result.begin(), result.end(), '_', ' ');
  std::replace(result.begin(), result.end(), '-', ' ');
  return result;
}
