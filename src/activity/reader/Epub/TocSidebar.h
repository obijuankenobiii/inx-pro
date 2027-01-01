#pragma once

#include <functional>
#include <cstdint>
#include <string>
#include <vector>

#include "activity/page/components/global/Button.h"
#include "EpubAnnotationRecord.h"
#include "activity/page/components/search/SearchKeyboard.h"

class Epub;
class EpubAnnotations;
class EpubBookmarks;
class GfxRenderer;
class MappedInputManager;

/** Reader-only, full-height sidebar for the EPUB table of contents. */
class TocSidebar {
 public:
  struct SearchResult {
    int spineIndex = 0;
    int pageNumber = 0;
    std::string label;
  };
  using Select = std::function<void(int spineIndex, int pageNumber)>;
  using Dismiss = std::function<void()>;
  using Sync = std::function<void()>;
  using Search = std::function<void(const std::string&, std::vector<SearchResult>&)>;
  using SearchLoading = std::function<void()>;
  using SearchNavigate = std::function<void(const std::string&, const std::vector<SearchResult>&)>;

  TocSidebar(GfxRenderer& renderer, Select onSelect, Dismiss onDismiss, Sync onSync, Search onSearch,
             SearchLoading onSearchLoading, SearchNavigate onSearchNavigate);

  void show(Epub* epub, int spineIndex, EpubBookmarks* bookmarks, EpubAnnotations* annotations);
  void showSearchMessage(const std::string& query, const std::string& message);
  void hide();
  bool isVisible() const { return visible; }
  bool lastDismissalRestoredFrame() const { return lastDismissalRestored; }
  void render();
  void handleInput(MappedInputManager& input);

 private:
  int width() const;
  int top() const;
  int height() const;
  int headerHeight() const;
  int footerHeight() const;
  int rowHeight() const;
  int visibleRows() const;
  int searchVisibleRows() const;
  int searchKeyboardTop() const;
  int maxScroll() const;
  bool hasChildren(int tocIndex);
  uint8_t levelAt(int tocIndex);
  void ensureRows(int count);
  void rows();
  void scrollBy(int rows);
  void select(int tocIndex);
  void selectNote(int spineIndex, int pageNumber);
  void renderNotes(bool bookmarksTab);
  void renderAudio();
  void renderSearch();
  void renderSearchIncremental();
  ButtonBounds syncButtonBounds() const;
  void releaseStoredFrame();

  GfxRenderer& renderer;
  Epub* epub = nullptr;
  EpubBookmarks* bookmarks = nullptr;
  EpubAnnotations* annotations = nullptr;
  Select onSelect;
  Dismiss onDismiss;
  Sync onSync;
  Search onSearch;
  SearchLoading onSearchLoading;
  SearchNavigate onSearchNavigate;
  bool visible = false;
  bool frameStored = false;
  bool frameStoredIsSearch = false;
  bool lastDismissalRestored = false;
  int scroll = 0;
  int currentTocIndex = -1;
  int tocCount = 0;
  int rowScanIndex = 0;
  int hiddenLevel = -1;
  std::vector<uint8_t> levels;
  std::vector<uint8_t> collapsed;
  std::vector<int> visibleItems;
  enum class Tab { Toc, Highlights, Bookmarks, Search, Audio };
  Tab tab = Tab::Toc;
  int noteScroll = 0;
  SearchKeyboard searchKeyboard;
  std::string searchQuery;
  std::string searchMessage;
  std::vector<SearchResult> searchResults;
  int searchScroll = 0;
};
