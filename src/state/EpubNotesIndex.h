#pragma once

#include <SDCardManager.h>

namespace EpubNotesIndex {

constexpr const char* kPath = "/.metadata/epub/notes_index.json";
constexpr const char* kBookmarksIndexPath = "/.metadata/epub/bookmarks.idx";
constexpr const char* kHighlightsIndexPath = "/.metadata/epub/highlights.idx";
constexpr int kVersion = 6;

inline void invalidate() {
  if (SdMan.exists(kPath)) {
    SdMan.remove(kPath);
  }
  if (SdMan.exists(kBookmarksIndexPath)) {
    SdMan.remove(kBookmarksIndexPath);
  }
  if (SdMan.exists(kHighlightsIndexPath)) {
    SdMan.remove(kHighlightsIndexPath);
  }
}

}
