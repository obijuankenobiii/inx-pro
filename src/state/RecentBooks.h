#pragma once

/**
 * @file RecentBooks.h
 * @brief Public interface and types for RecentBooks.
 */

#include <string>
#include <vector>
#include <cstdint>

#include "Epub/PsramAllocator.h"

struct RecentBook {
  std::string path;
  std::string cachePath;
  std::string title;
  std::string author;
  float progress = -1.0f;


  std::string thumbnailPath;
  std::string description;
  std::string rating;
  uint16_t thumbnailWidth = 0;
  uint16_t thumbnailHeight = 0;
  uint8_t uiMetadataReady = 0;

  RecentBook() = default;

  RecentBook(const std::string& p, const std::string& cp, const std::string& t, const std::string& a,
             float prog = -1.0f)
      : path(p), cachePath(cp), title(t), author(a), progress(prog) {}

  bool operator==(const RecentBook& other) const { return path == other.path; }
};

using RecentBookVector = std::vector<RecentBook, EpubPsramAllocator<RecentBook>>;

class RecentBooks {
  static RecentBooks instance;
  RecentBookVector recentBooks;

 public:
  ~RecentBooks() = default;

  /**
   * @brief Get the singleton instance
   */
  static RecentBooks& getInstance() { return instance; }

  /**
   * @brief Add or update a book in the recent list
   * @param path Full path to the EPUB file
   * @param cachePath Path to the book's cache directory
   * @param title Book title
   * @param author Book author
   * @param progress Reading progress (0.0-1.0, -1.0 if unknown)
   */
  void addBook(const std::string& path, const std::string& cachePath, const std::string& title,
               const std::string& author, float progress = -1.0f, bool saveNow = true,
               bool refreshMetadata = true);

  /** Add an audiobook without treating it as the device's last-read book. */
  void addAudio(const std::string& path, const std::string& thumbnailPath, const std::string& title,
                const std::string& author, float progress = -1.0f, bool saveNow = true);

  /**
   * @brief Update reading progress for an existing book
   * @param path Full path to the EPUB file
   * @param progress Reading progress (0.0-1.0)
   */
  void updateProgress(const std::string& path, float progress, bool saveNow = true);

  /**
   * @brief Remove a book from the recent list
   * @param path Full path to the EPUB file
   */
  void removeBook(const std::string& path);

  /**
   * @brief Repoint an existing entry's path/cachePath after a rename/move. No-op if oldPath isn't tracked.
   * @param oldPath Previous full path to the EPUB file
   * @param newPath New full path to the EPUB file
   * @param newCachePath New cache directory path
   */
  void renamePath(const std::string& oldPath, const std::string& newPath, const std::string& newCachePath);

  /**
   * @brief Clear all recent books from memory and optionally persist the empty list
   */
  void clear(bool saveNow = true);

  /**
   * @brief Get the list of recent books (most recent first)
   */
  const RecentBookVector& getBooks() const { return recentBooks; }

  /**
   * @brief Get the number of recent books
   */
  int getCount() const { return static_cast<int>(recentBooks.size()); }

  /**
   * @brief Save recent books to file
   */
  bool saveToFile() const;

  /**
   * @brief Load recent books from file
   */
  bool loadFromFile();
};

#define RECENT_BOOKS RecentBooks::getInstance()
