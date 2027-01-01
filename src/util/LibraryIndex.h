#pragma once

#include <SDCardManager.h>

#include <array>
#include <functional>
#include <cstdint>
#include <limits>
#include <string>
#include <vector>

#include "Epub/PsramAllocator.h"

/** Builds and inspects the on-disk library.idx file. */
class LibraryIndex {
 public:
  static constexpr size_t all = std::numeric_limits<size_t>::max();
  using String = EpubPsramString;

  static std::string toStdString(const String& value) {
    return std::string(value.data(), value.size());
  }

  struct Book {
    enum class Type { BOOK, FOLDER };

    Type type = Type::BOOK;
    String path;
    String title;
    String folder;
    String author;
    /** Cached metadata rating used by the library's optional rating sort. */
    String rating;
    /** Optional transient UI badge supplied by a plugin-backed library view. */
    String badge;
    /** Cached reading progress attached when the index is hydrated for a UI. */
    float progressPercent = 0.0f;
    bool progressCached = false;
    uint16_t bookCount = 0;
    uint16_t folderCount = 0;
    bool hasMetadata = false;
    /** Folder-only summary used by the fast folder index. */
    String firstBookPath;
    String singleBookTitle;
    String thumbnailPath;
    std::array<String, 4> coverBookPaths{};
  };

  using BookVector = std::vector<Book, EpubPsramAllocator<Book>>;

  static bool hasIndex();
  static bool deleteIndex();
  static int countBooks(FsFile& dir, int depth = 0);
  static void indexAll(const std::function<void(int, int, const char*)>& progress);
  static bool search(const std::string& query, BookVector& results, size_t limit = 24);
  /** Loads only the direct children of a folder from the prebuilt folder.idx. */
  static bool loadFolder(const std::string& path, BookVector& results);
  /** Loads the flat thumbnail book index with progress already attached. */
  static bool loadThumbnailBooks(BookVector& results);

 private:
  static bool openNextEntry(FsFile& dir, FsFile& file);
  static bool shouldSkipEntry(const char* name);
  static void indexDirectory(FsFile& dir, FsFile& index, int& currentBook, int totalBooks,
                             const std::function<void(int, int, const char*)>& progress,
                             const std::string& currentPath, int depth);
  static std::string extractFolderName(const char* path);
  static std::string cleanFilename(const char* name);
};
