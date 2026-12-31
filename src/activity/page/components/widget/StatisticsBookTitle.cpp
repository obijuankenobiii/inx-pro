#include "StatisticsBookTitle.h"

#include <Epub/BookMetadataCache.h>

#include "state/RecentBooks.h"
#include "state/Statistics.h"

namespace {
std::string filenameTitle(const std::string& path) {
  const auto slash = path.find_last_of("/\\");
  const auto start = slash == std::string::npos ? 0 : slash + 1;
  const auto dot = path.find_last_of('.');
  return dot != std::string::npos && dot > start ? path.substr(start, dot - start) : std::string{};
}
}

std::string statisticsBookTitle(const std::string& cachePath) {
  std::string sourcePath;
  for (const auto& book : RECENT_BOOKS.getBooks()) {
    if (book.cachePath != cachePath && book.path != cachePath) continue;
    if (!book.title.empty()) return book.title;
    sourcePath = book.path;
    break;
  }
  BookReadingStats stats;
  if (loadBookStats(cachePath.c_str(), stats)) {
    if (!stats.title.empty()) return stats.title;
    if (sourcePath.empty()) sourcePath = stats.path;
  }
  BookMetadataCache metadata(cachePath);
  if (metadata.load() && !metadata.coreMetadata.title.empty()) return metadata.coreMetadata.title;
  return filenameTitle(sourcePath);
}
