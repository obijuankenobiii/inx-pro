/**
 * @file Statistics.cpp
 * @brief Definitions for Statistics.
 */

#include "state/Statistics.h"

#include <Arduino.h>
#include <HalGPIO.h>
#include <SDCardManager.h>
#include <Serialization.h>

#include <algorithm>
#include <cstring>
#include <string>
#include <vector>

#include "util/SdIoMutex.h"

extern HalGPIO gpio;

static const char* STATS_DIR = "/.system";
static const char* statistics_FILE = "/.system/statistics.bin";

constexpr uint32_t STATS_FILE_VERSION = 2;
constexpr uint32_t STATS_MAGIC_NUMBER = 0x53544154;
constexpr uint32_t GLOBAL_STATS_FILE_VERSION = 3;
constexpr size_t MAX_READING_HISTORY_ENTRIES = 370;
constexpr uint32_t READING_HISTORY_BOOKS_MAGIC = 0x5248424B;
constexpr uint8_t READING_HISTORY_BOOKS_VERSION = 1;
constexpr size_t MAX_READING_HISTORY_BOOK_ENTRIES = 2048;
constexpr char readingHistoryBooksFile[] = "/.system/reading_history_books.bin";
constexpr char readingHistoryBooksTempFile[] = "/.system/reading_history_books.bin.tmp";
constexpr uint32_t READING_TIME_OF_DAY_MAGIC = 0x52544F44;
constexpr uint8_t READING_TIME_OF_DAY_VERSION = 1;
constexpr size_t MAX_READING_TIME_OF_DAY_ENTRIES = 4096;
constexpr char readingTimeOfDayFile[] = "/.system/reading_time_of_day.bin";
constexpr char readingTimeOfDayTempFile[] = "/.system/reading_time_of_day.bin.tmp";
constexpr uint32_t BOOK_LIST_METADATA_MAGIC = 0x424C5354;
constexpr uint8_t BOOK_LIST_METADATA_VERSION = 1;
constexpr uint32_t MAX_BOOK_LIST_METADATA_ENTRIES = 4096;
constexpr char bookListMetadataFile[] = "/.system/book_list.bin";
constexpr char bookListMetadataTempFile[] = "/.system/book_list.bin.tmp";

GlobalReadingStats cachedGlobalStats;
std::vector<ReadingHistoryEntry> readingHistory;
bool globalStatsLoaded = false;
bool readingHistoryDirty = false;
std::vector<ReadingHistoryBookEntry> readingHistoryBooks;
bool readingHistoryBooksLoaded = false;
bool readingHistoryBooksDirty = false;

struct ReadingTimeOfDayEntry {
  std::string bookPath;
  uint32_t morningMs = 0;
  uint32_t noonMs = 0;
  uint32_t eveningMs = 0;
};

std::vector<ReadingTimeOfDayEntry> readingTimeOfDay;
bool readingTimeOfDayLoaded = false;
bool readingTimeOfDayDirty = false;

/**
 * RAII wrapper for FsFile that ensures file is closed when object goes out of scope.
 */
class FileGuard {
 private:
  FsFile& file;

 public:
  explicit FileGuard(FsFile& f) : file(f) {}
  ~FileGuard() {
    if (file) {
      file.close();
    }
  }
  FileGuard(const FileGuard&) = delete;
  FileGuard& operator=(const FileGuard&) = delete;
};

void loadReadingTimeOfDay() {
  SdIoMutex::Lock ioLock;
  if (readingTimeOfDayLoaded) return;
  readingTimeOfDayLoaded = true;
  readingTimeOfDay.clear();

  FsFile file;
  FileGuard guard(file);
  if (!SdMan.openFileForRead("RTOD", readingTimeOfDayFile, file)) return;

  uint32_t magic = 0;
  uint8_t version = 0;
  uint8_t reserved[3] = {};
  uint32_t entryCount = 0;
  if (file.read(&magic, sizeof(magic)) != sizeof(magic) ||
      file.read(&version, sizeof(version)) != sizeof(version) ||
      file.read(reserved, sizeof(reserved)) != sizeof(reserved) ||
      file.read(&entryCount, sizeof(entryCount)) != sizeof(entryCount) ||
      magic != READING_TIME_OF_DAY_MAGIC || version != READING_TIME_OF_DAY_VERSION ||
      entryCount > MAX_READING_TIME_OF_DAY_ENTRIES) {
    readingTimeOfDay.clear();
    return;
  }

  for (uint32_t index = 0; index < entryCount; ++index) {
    ReadingTimeOfDayEntry entry;
    uint32_t pathLength = 0;
    if (file.read(&pathLength, sizeof(pathLength)) != sizeof(pathLength) || pathLength == 0 || pathLength > 1024 ||
        file.read(&entry.morningMs, sizeof(entry.morningMs)) != sizeof(entry.morningMs) ||
        file.read(&entry.noonMs, sizeof(entry.noonMs)) != sizeof(entry.noonMs) ||
        file.read(&entry.eveningMs, sizeof(entry.eveningMs)) != sizeof(entry.eveningMs)) {
      readingTimeOfDay.clear();
      return;
    }
    entry.bookPath.resize(pathLength);
    if (file.read(&entry.bookPath[0], pathLength) != pathLength) {
      readingTimeOfDay.clear();
      return;
    }
    readingTimeOfDay.push_back(std::move(entry));
  }
}

void saveReadingTimeOfDay() {
  SdIoMutex::Lock ioLock;
  if (!readingTimeOfDayDirty) return;
  SdMan.mkdir(STATS_DIR);

  FsFile file;
  bool writeOk = false;
  {
    FileGuard guard(file);
    if (SdMan.openFileForWrite("RTOD", readingTimeOfDayTempFile, file)) {
      const uint32_t entryCount = std::min<uint32_t>(readingTimeOfDay.size(), MAX_READING_TIME_OF_DAY_ENTRIES);
      const uint8_t reserved[3] = {};
      const uint32_t magic = READING_TIME_OF_DAY_MAGIC;
      const uint8_t version = READING_TIME_OF_DAY_VERSION;
      writeOk = file.write(&magic, sizeof(magic)) == sizeof(magic) &&
                file.write(&version, sizeof(version)) == sizeof(version) &&
                file.write(reserved, sizeof(reserved)) == sizeof(reserved) &&
                file.write(&entryCount, sizeof(entryCount)) == sizeof(entryCount);
      for (uint32_t index = 0; writeOk && index < entryCount; ++index) {
        const ReadingTimeOfDayEntry& entry = readingTimeOfDay[index];
        const uint32_t pathLength = static_cast<uint32_t>(entry.bookPath.size());
        writeOk = pathLength > 0 && pathLength <= 1024 &&
                  file.write(&pathLength, sizeof(pathLength)) == sizeof(pathLength) &&
                  file.write(&entry.morningMs, sizeof(entry.morningMs)) == sizeof(entry.morningMs) &&
                  file.write(&entry.noonMs, sizeof(entry.noonMs)) == sizeof(entry.noonMs) &&
                  file.write(&entry.eveningMs, sizeof(entry.eveningMs)) == sizeof(entry.eveningMs) &&
                  file.write(entry.bookPath.data(), pathLength) == pathLength;
      }
      writeOk = writeOk && file.sync();
    }
  }

  if (writeOk) {
    if (SdIoMutex::publishFile(readingTimeOfDayTempFile, readingTimeOfDayFile)) {
      readingTimeOfDayDirty = false;
    } else {
      SdMan.remove(readingTimeOfDayTempFile);
    }
  } else {
    SdMan.remove(readingTimeOfDayTempFile);
  }
}

void recordReadingTimeOfDayMs(const uint32_t elapsedMs, const std::string& bookPath) {
  if (elapsedMs == 0 || bookPath.empty()) return;
  HalGPIO::DateTime dateTime;
  if (!gpio.readDateTime(dateTime)) return;

  loadReadingTimeOfDay();
  auto entry = std::find_if(readingTimeOfDay.begin(), readingTimeOfDay.end(), [&bookPath](const auto& value) {
    return value.bookPath == bookPath;
  });
  if (entry == readingTimeOfDay.end()) {
    readingTimeOfDay.push_back({bookPath, 0, 0, 0});
    entry = readingTimeOfDay.end() - 1;
  }

  uint32_t* bucket = dateTime.hour < 12 ? &entry->morningMs : (dateTime.hour < 18 ? &entry->noonMs : &entry->eveningMs);
  const uint32_t room = UINT32_MAX - *bucket;
  *bucket += std::min(room, elapsedMs);
  readingTimeOfDayDirty = true;
}

uint32_t makeDateKey(const HalGPIO::DateTime& dateTime) {
  return static_cast<uint32_t>(dateTime.year) * 10000UL + static_cast<uint32_t>(dateTime.month) * 100UL +
         dateTime.day;
}

bool currentRtcDateKey(uint32_t& dateKey) {
#ifdef SIMULATOR
  (void)dateKey;
  return false;
#else
  HalGPIO::DateTime dateTime;
  if (!gpio.readDateTime(dateTime) || dateTime.year < 2000 || dateTime.month < 1 || dateTime.month > 12 ||
      dateTime.day < 1 || dateTime.day > 31) {
    return false;
  }
  dateKey = makeDateKey(dateTime);
  return true;
#endif
}

int64_t civilToDay(const int year, unsigned month, const unsigned day) {
  int adjustedYear = year - (month <= 2);
  const int era = (adjustedYear >= 0 ? adjustedYear : adjustedYear - 399) / 400;
  const unsigned yearOfEra = static_cast<unsigned>(adjustedYear - era * 400);
  const unsigned monthOfYear = static_cast<unsigned>(static_cast<int>(month) + (month > 2 ? -3 : 9));
  const unsigned dayOfYear = (153 * monthOfYear + 2) / 5 + day - 1;
  const unsigned dayOfEra = yearOfEra * 365 + yearOfEra / 4 - yearOfEra / 100 + dayOfYear;
  return static_cast<int64_t>(era) * 146097 + static_cast<int64_t>(dayOfEra) - 719468;
}

uint32_t dayToCivil(const int64_t day) {
  const int64_t shifted = day + 719468;
  const int era = static_cast<int>((shifted >= 0 ? shifted : shifted - 146096) / 146097);
  const unsigned dayOfEra = static_cast<unsigned>(shifted - static_cast<int64_t>(era) * 146097);
  const unsigned dayOfYear = (dayOfEra - dayOfEra / 1460 + dayOfEra / 36524 - dayOfEra / 146096) / 365;
  const int year = era * 400 + static_cast<int>(dayOfYear);
  const unsigned dayOfYearAdjusted = dayOfEra - (365 * dayOfYear + dayOfYear / 4 - dayOfYear / 100);
  const unsigned month = (5 * dayOfYearAdjusted + 2) / 153;
  const unsigned dayOfMonth = dayOfYearAdjusted - (153 * month + 2) / 5 + 1;
  const int actualYear = year + (month >= 10 ? 1 : 0);
  const unsigned actualMonth = static_cast<unsigned>(static_cast<int>(month) + (month < 10 ? 3 : -9));
  return static_cast<uint32_t>(actualYear) * 10000UL + actualMonth * 100UL + dayOfMonth;
}

bool loadGlobalFile(GlobalReadingStats& stats) {
  SdIoMutex::Lock ioLock;
  memset(&stats, 0, sizeof(stats));
  readingHistory.clear();

  FsFile file;
  FileGuard guard(file);
  if (!SdMan.openFileForRead("STATS", statistics_FILE, file)) return false;

  uint32_t firstWord = 0;
  if (file.read(&firstWord, sizeof(firstWord)) != sizeof(firstWord)) return false;

  if (firstWord == STATS_MAGIC_NUMBER) {
    uint32_t version = 0;
    uint32_t entryCount = 0;
    if (file.read(&version, sizeof(version)) != sizeof(version) || version != GLOBAL_STATS_FILE_VERSION ||
        file.read(&stats, sizeof(stats)) != sizeof(stats) ||
        file.read(&entryCount, sizeof(entryCount)) != sizeof(entryCount) ||
        entryCount > MAX_READING_HISTORY_ENTRIES) {
      return false;
    }
    readingHistory.reserve(entryCount);
    for (uint32_t i = 0; i < entryCount; ++i) {
      ReadingHistoryEntry entry;
      if (file.read(&entry, sizeof(entry)) != sizeof(entry)) {
        readingHistory.clear();
        return false;
      }
      if (entry.dateKey != 0 && entry.readingTimeMs != 0) readingHistory.push_back(entry);
    }
    return true;
  }

  memcpy(&stats, &firstWord, sizeof(firstWord));
  return file.read(reinterpret_cast<uint8_t*>(&stats) + sizeof(firstWord), sizeof(stats) - sizeof(firstWord)) ==
         sizeof(stats) - sizeof(firstWord);
}

void loadReadingHistoryBooks() {
  SdIoMutex::Lock ioLock;
  if (readingHistoryBooksLoaded) return;
  readingHistoryBooksLoaded = true;
  readingHistoryBooks.clear();

  FsFile file;
  FileGuard guard(file);
  if (!SdMan.openFileForRead("RHBK", readingHistoryBooksFile, file)) return;

  uint32_t magic = 0;
  uint8_t version = 0;
  uint8_t reserved[3] = {};
  uint32_t entryCount = 0;
  if (file.read(&magic, sizeof(magic)) != sizeof(magic) ||
      file.read(&version, sizeof(version)) != sizeof(version) ||
      file.read(reserved, sizeof(reserved)) != sizeof(reserved) ||
      file.read(&entryCount, sizeof(entryCount)) != sizeof(entryCount) || magic != READING_HISTORY_BOOKS_MAGIC ||
      version != READING_HISTORY_BOOKS_VERSION || entryCount > MAX_READING_HISTORY_BOOK_ENTRIES) {
    readingHistoryBooks.clear();
    return;
  }

  for (uint32_t i = 0; i < entryCount; ++i) {
    ReadingHistoryBookEntry entry;
    uint32_t pathLength = 0;
    if (file.read(&entry.dateKey, sizeof(entry.dateKey)) != sizeof(entry.dateKey) ||
        file.read(&entry.readingTimeMs, sizeof(entry.readingTimeMs)) != sizeof(entry.readingTimeMs) ||
        file.read(&pathLength, sizeof(pathLength)) != sizeof(pathLength) || pathLength > 1024) {
      readingHistoryBooks.clear();
      return;
    }
    if (pathLength > 0) {
      entry.bookPath.resize(pathLength);
      if (file.read(entry.bookPath.data(), pathLength) != pathLength) {
        readingHistoryBooks.clear();
        return;
      }
    }
    if (entry.dateKey != 0 && entry.readingTimeMs != 0 && !entry.bookPath.empty()) {
      readingHistoryBooks.push_back(std::move(entry));
    }
  }
}

void saveReadingHistoryBooks() {
  SdIoMutex::Lock ioLock;
  if (!readingHistoryBooksDirty) return;
  SdMan.mkdir(STATS_DIR);

  FsFile file;
  bool writeOk = false;
  {
    FileGuard guard(file);
    if (SdMan.openFileForWrite("RHBK", readingHistoryBooksTempFile, file)) {
      const uint32_t magic = READING_HISTORY_BOOKS_MAGIC;
      const uint8_t version = READING_HISTORY_BOOKS_VERSION;
      const uint8_t reserved[3] = {};
      const uint32_t entryCount = static_cast<uint32_t>(readingHistoryBooks.size());
      writeOk = file.write(&magic, sizeof(magic)) == sizeof(magic) &&
                file.write(&version, sizeof(version)) == sizeof(version) &&
                file.write(reserved, sizeof(reserved)) == sizeof(reserved) &&
                file.write(&entryCount, sizeof(entryCount)) == sizeof(entryCount);
      for (const ReadingHistoryBookEntry& entry : readingHistoryBooks) {
        const uint32_t pathLength = static_cast<uint32_t>(entry.bookPath.size());
        if (!writeOk || file.write(&entry.dateKey, sizeof(entry.dateKey)) != sizeof(entry.dateKey) ||
            file.write(&entry.readingTimeMs, sizeof(entry.readingTimeMs)) != sizeof(entry.readingTimeMs) ||
            file.write(&pathLength, sizeof(pathLength)) != sizeof(pathLength) ||
            (pathLength > 0 && file.write(entry.bookPath.data(), pathLength) != pathLength)) {
          writeOk = false;
          break;
        }
      }
      writeOk = writeOk && file.sync();
    }
  }
  if (writeOk) {
    if (SdIoMutex::publishFile(readingHistoryBooksTempFile, readingHistoryBooksFile)) {
      readingHistoryBooksDirty = false;
    } else {
      SdMan.remove(readingHistoryBooksTempFile);
    }
  } else {
    SdMan.remove(readingHistoryBooksTempFile);
  }
}

std::vector<BookListMetadata> loadBookListMetadata() {
  SdIoMutex::Lock ioLock;
  std::vector<BookListMetadata> books;
  FsFile file;
  FileGuard guard(file);
  if (!SdMan.openFileForRead("BOOKLIST", bookListMetadataFile, file)) {
    return books;
  }

  uint32_t magic = 0;
  uint8_t version = 0;
  uint8_t reserved[3] = {};
  uint32_t entryCount = 0;
  if (file.read(&magic, sizeof(magic)) != sizeof(magic) ||
      file.read(&version, sizeof(version)) != sizeof(version) ||
      file.read(reserved, sizeof(reserved)) != sizeof(reserved) ||
      file.read(&entryCount, sizeof(entryCount)) != sizeof(entryCount) ||
      magic != BOOK_LIST_METADATA_MAGIC || version != BOOK_LIST_METADATA_VERSION ||
      entryCount > MAX_BOOK_LIST_METADATA_ENTRIES) {
    return books;
  }

  books.reserve(entryCount);
  for (uint32_t index = 0; index < entryCount; ++index) {
    BookListMetadata book;
    serialization::readString(file, book.thumbnailPath);
    serialization::readString(file, book.title);
    serialization::readString(file, book.description);
    serialization::readPod(file, book.progressPercent);
    books.push_back(std::move(book));
  }
  return books;
}

bool saveBookListMetadata(const std::vector<BookListMetadata>& books) {
  SdIoMutex::Lock ioLock;
  SdMan.mkdir(STATS_DIR);

  FsFile file;
  bool writeOk = false;
  {
    FileGuard guard(file);
    if (SdMan.openFileForWrite("BOOKLIST", bookListMetadataTempFile, file)) {
      const uint32_t entryCount = std::min<uint32_t>(books.size(), MAX_BOOK_LIST_METADATA_ENTRIES);
      const uint32_t magic = BOOK_LIST_METADATA_MAGIC;
      const uint8_t version = BOOK_LIST_METADATA_VERSION;
      const uint8_t reserved[3] = {};
      writeOk = file.write(&magic, sizeof(magic)) == sizeof(magic) &&
                file.write(&version, sizeof(version)) == sizeof(version) &&
                file.write(reserved, sizeof(reserved)) == sizeof(reserved) &&
                file.write(&entryCount, sizeof(entryCount)) == sizeof(entryCount);
      for (uint32_t index = 0; writeOk && index < entryCount; ++index) {
        const BookListMetadata& book = books[index];
        writeOk = serialization::writeString(file, book.thumbnailPath) &&
                  serialization::writeString(file, book.title) &&
                  serialization::writeString(file, book.description) &&
                  serialization::writePod(file, book.progressPercent);
      }
      writeOk = writeOk && file.sync();
    }
  }

  if (!writeOk) {
    SdMan.remove(bookListMetadataTempFile);
    return false;
  }
  if (!SdIoMutex::publishFile(bookListMetadataTempFile, bookListMetadataFile)) {
    SdMan.remove(bookListMetadataTempFile);
    return false;
  }
  return true;
}

/**
 * Saves reading statistics for a specific book to a binary file in its cache directory.
 * Uses a temporary file and atomic rename to prevent corruption.
 *
 * @param cachePath Path to the book's cache directory
 * @param stats The book reading statistics to save
 */
void saveBookStats(const char* cachePath, const BookReadingStats& stats) {
  if (!cachePath) return;
  SdIoMutex::Lock ioLock;

  const std::string cacheDirectory(cachePath);
  if (!SdMan.mkdir(cacheDirectory.c_str()) && !SdMan.exists(cacheDirectory.c_str())) {
    INX_SERIAL.printf("[%lu] [STATS] cache directory unavailable: %s\n", millis(), cachePath);
    return;
  }

  std::string statsPath = std::string(cachePath) + "/statistics.bin";
  std::string tempPath = statsPath + ".tmp";

  bool writeSuccess = false;

  {
    FsFile file;
    FileGuard guard(file);

    if (SdMan.openFileForWrite("STATS", tempPath.c_str(), file)) {
      uint32_t magic = STATS_MAGIC_NUMBER;
      uint32_t version = STATS_FILE_VERSION;

      const auto writeBytes = [&file](const void* data, const size_t size) {
        return file.write(data, size) == size;
      };

      writeSuccess = writeBytes(&magic, sizeof(magic)) && writeBytes(&version, sizeof(version)) &&
                     writeBytes(&stats.totalReadingTimeMs, sizeof(stats.totalReadingTimeMs)) &&
                     writeBytes(&stats.totalPagesRead, sizeof(stats.totalPagesRead)) &&
                     writeBytes(&stats.totalChaptersRead, sizeof(stats.totalChaptersRead)) &&
                     writeBytes(&stats.lastReadTimeMs, sizeof(stats.lastReadTimeMs)) &&
                     writeBytes(&stats.progressPercent, sizeof(stats.progressPercent)) &&
                     writeBytes(&stats.lastSpineIndex, sizeof(stats.lastSpineIndex)) &&
                     writeBytes(&stats.lastPageNumber, sizeof(stats.lastPageNumber)) &&
                     writeBytes(&stats.avgPageTimeMs, sizeof(stats.avgPageTimeMs)) &&
                     writeBytes(&stats.sessionCount, sizeof(stats.sessionCount));

      const uint32_t pathLength = stats.path.length();
      const uint32_t titleLength = stats.title.length();
      const uint32_t authorLength = stats.author.length();
      writeSuccess = writeSuccess && writeBytes(&pathLength, sizeof(pathLength)) &&
                     (pathLength == 0 || writeBytes(stats.path.c_str(), pathLength)) &&
                     writeBytes(&titleLength, sizeof(titleLength)) &&
                     (titleLength == 0 || writeBytes(stats.title.c_str(), titleLength)) &&
                     writeBytes(&authorLength, sizeof(authorLength)) &&
                     (authorLength == 0 || writeBytes(stats.author.c_str(), authorLength));

      const bool synced = writeSuccess && file.sync();
      const bool closed = file.close();
      writeSuccess = writeSuccess && synced && closed;
      if (!writeSuccess) {
        INX_SERIAL.printf("[%lu] [STATS] incomplete write preserved old file: %s\n", millis(), statsPath.c_str());
      }
    } else {
      INX_SERIAL.printf("[%lu] [STATS] open failed cache=%s dir=%d old=%d tmp=%d\n", millis(), cachePath,
                        SdMan.exists(cacheDirectory.c_str()), SdMan.exists(statsPath.c_str()),
                        SdMan.exists(tempPath.c_str()));
    }
  }

  if (writeSuccess) {
    const std::string backupPath = statsPath + ".bak";
    const bool hadPrevious = SdMan.exists(statsPath.c_str());
    bool published = false;

    // Publish only after the temporary file is fully closed. Keep the previous
    // complete record recoverable if either rename fails.
    if ((!SdMan.exists(backupPath.c_str()) || SdMan.remove(backupPath.c_str())) &&
        (!hadPrevious || SdMan.rename(statsPath.c_str(), backupPath.c_str()))) {
      published = SdMan.rename(tempPath.c_str(), statsPath.c_str());
      if (published) {
        if (hadPrevious) SdMan.remove(backupPath.c_str());
      } else if (hadPrevious) {
        SdMan.rename(backupPath.c_str(), statsPath.c_str());
      }
    }

    if (!published) {
      INX_SERIAL.printf("[%lu] [STATS] publish failed; old file retained: %s\n", millis(), statsPath.c_str());
    }
  }
}

/**
 * Loads reading statistics for a specific book from its cache directory.
 * Validates file format using magic number and version.
 *
 * @param cachePath Path to the book's cache directory
 * @param stats Reference to populate with loaded statistics
 * @return true if statistics were successfully loaded, false otherwise
 */
bool loadBookStats(const char* cachePath, BookReadingStats& stats) {
  if (!cachePath) return false;
  SdIoMutex::Lock ioLock;
  std::string statsPath = std::string(cachePath) + "/statistics.bin";





  if (!SdMan.exists(statsPath.c_str())) return false;

  FsFile file;
  FileGuard guard(file);

  if (!SdMan.openFileForRead("STATS", statsPath.c_str(), file)) {
    return false;
  }

  uint32_t magic, version;
  if (file.read(&magic, sizeof(uint32_t)) != sizeof(uint32_t) || magic != STATS_MAGIC_NUMBER) {
    return false;
  }

  if (file.read(&version, sizeof(uint32_t)) != sizeof(uint32_t)) {
    return false;
  }

  file.read(&stats.totalReadingTimeMs, sizeof(uint32_t));
  file.read(&stats.totalPagesRead, sizeof(uint32_t));
  file.read(&stats.totalChaptersRead, sizeof(uint32_t));
  file.read(&stats.lastReadTimeMs, sizeof(uint32_t));
  file.read(&stats.progressPercent, sizeof(float));
  file.read(&stats.lastSpineIndex, sizeof(uint16_t));
  file.read(&stats.lastPageNumber, sizeof(uint16_t));
  file.read(&stats.avgPageTimeMs, sizeof(uint32_t));

  if (version >= 2) {
    file.read(&stats.sessionCount, sizeof(uint32_t));
  } else {
    stats.sessionCount = 0;
  }

  uint32_t pathLen;
  if (file.read(&pathLen, sizeof(uint32_t)) == sizeof(uint32_t) && pathLen < 512) {
    if (pathLen > 0) {
      stats.path.resize(pathLen);
      file.read(&stats.path[0], pathLen);
    } else {
      stats.path.clear();
    }
  }

  uint32_t titleLen;
  if (file.read(&titleLen, sizeof(uint32_t)) == sizeof(uint32_t) && titleLen < 512) {
    if (titleLen > 0) {
      stats.title.resize(titleLen);
      file.read(&stats.title[0], titleLen);
    } else {
      stats.title.clear();
    }
  }

  uint32_t authorLen;
  if (file.read(&authorLen, sizeof(uint32_t)) == sizeof(uint32_t) && authorLen < 512) {
    if (authorLen > 0) {
      stats.author.resize(authorLen);
      file.read(&stats.author[0], authorLen);
    } else {
      stats.author.clear();
    }
  }

  return true;
}

namespace {

void appendStatsFromCacheDir(std::vector<BookReadingStats>& result, const char* rootDir,
                             bool (*acceptName)(const char* name)) {
  SdIoMutex::Lock ioLock;
  FsFile root;
  FileGuard rootGuard(root);

  root = SdMan.open(rootDir);
  if (!root || !root.isDirectory()) {
    return;
  }

  root.rewindDirectory();
  char fileName[128];

  while (true) {
    FsFile entry;
    FileGuard entryGuard(entry);

    entry = root.openNextFile();
    if (!entry) {
      break;
    }

    if (!entry.isDirectory()) {
      continue;
    }

    entry.getName(fileName, sizeof(fileName));
    if (acceptName != nullptr && !acceptName(fileName)) {
      continue;
    }

    const std::string path = std::string(rootDir) + "/" + std::string(fileName);
    BookReadingStats stats;
    if (loadBookStats(path.c_str(), stats)) {
      stats.path = path;
      result.push_back(stats);
    }
  }
}

}

/**
 * Retrieves reading statistics for all books in the EPUB cache directory.
 * Scans through all subdirectories in /.metadata/epub and loads stats for each.
 *
 * @return Vector containing statistics for all books that have saved stats
 */
std::vector<BookReadingStats> getAllBooksStats() {
  std::vector<BookReadingStats> result;
  result.reserve(24);

  appendStatsFromCacheDir(result, "/.metadata/epub", nullptr);
  appendStatsFromCacheDir(result, "/.metadata/xtc", nullptr);

  return result;
}

/**
 * Retrieves reading statistics for a specific book.
 *
 * @param bookPath Path to the book's cache directory
 * @param stats Reference to populate with the book's statistics
 * @return true if statistics were successfully loaded, false otherwise
 */
bool getBookStats(const char* bookPath, BookReadingStats& stats) { return loadBookStats(bookPath, stats); }

/**
 * Loads global reading statistics from the main statistics file.
 * Zeros out the stats struct if read fails.
 *
 * @param stats Reference to populate with global statistics
 * @return true if statistics were successfully loaded, false otherwise
 */
bool loadGlobalStats(GlobalReadingStats& stats) {
  if (globalStatsLoaded) {
    stats = cachedGlobalStats;
    return true;
  }

  const bool loaded = loadGlobalFile(stats);
  cachedGlobalStats = stats;
  globalStatsLoaded = true;
  return loaded;
}

/**
 * Saves global reading statistics to the main statistics file.
 * Uses a temporary file and atomic rename to prevent corruption.
 * Creates the statistics directory if it doesn't exist.
 *
 * @param stats Global statistics to save
 */
void saveGlobalStats(const GlobalReadingStats& stats) {
  SdIoMutex::Lock ioLock;
  if (!globalStatsLoaded) {
    GlobalReadingStats existing;
    loadGlobalFile(existing);
    globalStatsLoaded = true;
  }
  cachedGlobalStats = stats;
  SdMan.mkdir(STATS_DIR);
  const std::string tempPath = std::string(statistics_FILE) + ".tmp";
  bool writeOk = false;
  {
    FsFile file;
    FileGuard guard(file);
    if (SdMan.openFileForWrite("STATS", tempPath.c_str(), file)) {
      const uint32_t magic = STATS_MAGIC_NUMBER;
      const uint32_t version = GLOBAL_STATS_FILE_VERSION;
      const uint32_t entryCount = static_cast<uint32_t>(readingHistory.size());
      writeOk = file.write(&magic, sizeof(magic)) == sizeof(magic) &&
                file.write(&version, sizeof(version)) == sizeof(version) &&
                file.write(&stats, sizeof(stats)) == sizeof(stats) &&
                file.write(&entryCount, sizeof(entryCount)) == sizeof(entryCount);
      for (const ReadingHistoryEntry& entry : readingHistory) {
        if (!writeOk || file.write(&entry, sizeof(entry)) != sizeof(entry)) {
          writeOk = false;
          break;
        }
      }
      writeOk = writeOk && file.sync();
    }
  }
  if (writeOk) {
    if (!SdIoMutex::publishFile(tempPath.c_str(), statistics_FILE)) {
      SdMan.remove(tempPath.c_str());
    } else {
      readingHistoryDirty = false;
    }
  } else {
    SdMan.remove(tempPath.c_str());
  }
}

/**
 * Generates global reading statistics by aggregating all individual book statistics.
 * Calculates totals for books started, finished, reading time, pages, chapters, and sessions.
 *
 * @return Aggregated global reading statistics
 */
GlobalReadingStats aggregateGlobalStatsFromBooks(const std::vector<BookReadingStats>& allBooks) {
  GlobalReadingStats global;
  memset(&global, 0, sizeof(GlobalReadingStats));
  for (const auto& book : allBooks) {
    global.totalBooksStarted++;
    global.totalReadingTimeMs += book.totalReadingTimeMs;
    global.totalPagesRead += book.totalPagesRead;
    global.totalChaptersRead += book.totalChaptersRead;
    global.totalSessions += book.sessionCount;
    if (book.progressPercent >= 99.0f) {
      global.totalBooksFinished++;
    }
  }
  return global;
}

GlobalReadingStats generateGlobalStats() { return aggregateGlobalStatsFromBooks(getAllBooksStats()); }

void recordReadingHistoryMs(const uint32_t elapsedMs) { recordReadingHistoryMs(elapsedMs, std::string()); }

void recordReadingHistoryMs(const uint32_t elapsedMs, const std::string& bookPath) {
  if (elapsedMs == 0) return;

  uint32_t today = 0;
  if (!currentRtcDateKey(today)) return;

  if (!globalStatsLoaded) {
    GlobalReadingStats ignored;
    loadGlobalStats(ignored);
  }

  auto it = std::find_if(readingHistory.begin(), readingHistory.end(),
                         [today](const ReadingHistoryEntry& entry) { return entry.dateKey == today; });
  if (it == readingHistory.end()) {
    readingHistory.push_back({today, elapsedMs});
  } else {
    const uint32_t room = UINT32_MAX - it->readingTimeMs;
    it->readingTimeMs += std::min(room, elapsedMs);
  }

  std::sort(readingHistory.begin(), readingHistory.end(),
            [](const ReadingHistoryEntry& lhs, const ReadingHistoryEntry& rhs) {
              return readingDateToDay(lhs.dateKey) < readingDateToDay(rhs.dateKey);
            });
  if (readingHistory.size() > MAX_READING_HISTORY_ENTRIES) {
    readingHistory.erase(readingHistory.begin(),
                         readingHistory.begin() + (readingHistory.size() - MAX_READING_HISTORY_ENTRIES));
  }
  readingHistoryDirty = true;

  if (bookPath.empty()) return;
  loadReadingHistoryBooks();
  auto bookIt = std::find_if(readingHistoryBooks.begin(), readingHistoryBooks.end(),
                             [today, &bookPath](const ReadingHistoryBookEntry& entry) {
                               return entry.dateKey == today && entry.bookPath == bookPath;
                             });
  if (bookIt == readingHistoryBooks.end()) {
    readingHistoryBooks.push_back({today, elapsedMs, bookPath});
  } else {
    const uint32_t room = UINT32_MAX - bookIt->readingTimeMs;
    bookIt->readingTimeMs += std::min(room, elapsedMs);
  }
  std::sort(readingHistoryBooks.begin(), readingHistoryBooks.end(),
            [](const ReadingHistoryBookEntry& lhs, const ReadingHistoryBookEntry& rhs) {
              if (lhs.dateKey != rhs.dateKey) return readingDateToDay(lhs.dateKey) < readingDateToDay(rhs.dateKey);
              return lhs.bookPath < rhs.bookPath;
            });
  if (readingHistoryBooks.size() > MAX_READING_HISTORY_BOOK_ENTRIES) {
    readingHistoryBooks.erase(readingHistoryBooks.begin(),
                              readingHistoryBooks.begin() +
                                  (readingHistoryBooks.size() - MAX_READING_HISTORY_BOOK_ENTRIES));
  }
  readingHistoryBooksDirty = true;
  recordReadingTimeOfDayMs(elapsedMs, bookPath);
}

void saveReadingHistory() {
  // Keep the complete statistics batch serialized with background EPUB I/O.
  // The individual loaders/savers also lock so direct callers are safe.
  SdIoMutex::Lock ioLock;
  if (readingHistoryDirty) {
    if (!globalStatsLoaded) {
      GlobalReadingStats ignored;
      loadGlobalStats(ignored);
    }
    saveGlobalStats(cachedGlobalStats);
  }
  saveReadingHistoryBooks();
  saveReadingTimeOfDay();
}

void clearReadingStatisticsState() {
  cachedGlobalStats = GlobalReadingStats();
  globalStatsLoaded = false;
  readingHistory.clear();
  readingHistoryDirty = false;
  readingHistoryBooks.clear();
  readingHistoryBooksLoaded = false;
  readingHistoryBooksDirty = false;
  readingTimeOfDay.clear();
  readingTimeOfDayLoaded = false;
  readingTimeOfDayDirty = false;
}

const std::vector<ReadingHistoryEntry>& getReadingHistory() {
  if (!globalStatsLoaded) {
    GlobalReadingStats ignored;
    loadGlobalStats(ignored);
  }
  return readingHistory;
}

const std::vector<ReadingHistoryBookEntry>& getReadingHistoryBooks() {
  loadReadingHistoryBooks();
  return readingHistoryBooks;
}

void getBookReadingTimeOfDay(const std::string& bookPath, uint32_t& morningMs, uint32_t& noonMs,
                             uint32_t& eveningMs) {
  morningMs = 0;
  noonMs = 0;
  eveningMs = 0;
  if (bookPath.empty()) return;
  loadReadingTimeOfDay();
  const auto entry = std::find_if(readingTimeOfDay.begin(), readingTimeOfDay.end(), [&bookPath](const auto& value) {
    return value.bookPath == bookPath;
  });
  if (entry == readingTimeOfDay.end()) return;
  morningMs = entry->morningMs;
  noonMs = entry->noonMs;
  eveningMs = entry->eveningMs;
}

int64_t readingDateToDay(const uint32_t dateKey) {
  const int year = static_cast<int>(dateKey / 10000UL);
  const unsigned month = static_cast<unsigned>((dateKey / 100UL) % 100UL);
  const unsigned day = static_cast<unsigned>(dateKey % 100UL);
  if (year < 1 || month < 1 || month > 12 || day < 1 || day > 31) return 0;
  return civilToDay(year, month, day);
}

uint32_t readingDayToDate(const int64_t day) { return dayToCivil(day); }
