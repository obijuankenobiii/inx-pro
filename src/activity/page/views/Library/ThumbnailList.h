#pragma once

#include <functional>
#include <string>
#include <unordered_map>
#include <vector>

#include "util/LibraryIndex.h"
#include "system/UiLayout.h"

class GfxRenderer;
class MappedInputManager;

namespace views {
namespace library {

/** A Statistics-style book list with cover thumbnails and no progress column. */
class ThumbnailList final {
 public:
  ThumbnailList(GfxRenderer& renderer, MappedInputManager& mappedInput,
                const LibraryIndex::BookVector& items, const LibraryIndex::BookVector& books,
                std::function<void(int, bool)> select,
                std::function<bool(const LibraryIndex::Book&)> isFavorite,
                std::function<void(int, int)> outsideTap,
                std::function<std::string(const LibraryIndex::Book&)> customThumbnail,
                std::function<bool()> stripLeadingFolderSlash);

  void reset();
  bool handleInput();
  bool render() const;
  int currentPage() const { return page; }
  int totalPages() const { return pageCount(); }
  void setPage(int value);

 private:


#if defined(FREEINK_DEVICE_METALIO_EINK4_PLUS) && FREEINK_DEVICE_METALIO_EINK4_PLUS
  static constexpr int metalioTopInset = 0;
  static constexpr int metalioBottomInset = 30;
  static constexpr int thumbnailHeight = 200;
  static constexpr int thumbnailWidth = 123;
  static constexpr int metalioItemVerticalPadding = 10;
  static constexpr int normalRowHeight = thumbnailHeight + metalioItemVerticalPadding;
  static constexpr int renderedThumbnailHeight = (normalRowHeight * 90 * 95) / 10000;
#else
  static constexpr int normalRowHeight = 129;
  static constexpr int thumbnailWidth = 82;
  static constexpr int thumbnailHeight = 104;
#endif
  static constexpr int sideMargin = UiLayout::PAGE_INSET;
#if defined(FREEINK_DEVICE_METALIO_EINK4_PLUS) && FREEINK_DEVICE_METALIO_EINK4_PLUS
  static constexpr int textGap = 30;
#else
  static constexpr int textGap = 14;
#endif
  static constexpr int caretSize = 30;

  GfxRenderer& renderer;
  MappedInputManager& mappedInput;
  const LibraryIndex::BookVector& items;
  const LibraryIndex::BookVector& books;
  std::function<void(int, bool)> select;
  std::function<bool(const LibraryIndex::Book&)> isFavorite;
  std::function<void(int, int)> outsideTap;
  std::function<std::string(const LibraryIndex::Book&)> customThumbnail;
  std::function<bool()> stripLeadingFolderSlash;
  mutable std::unordered_map<std::string, std::string> resolvedThumbnailPaths_;
  mutable std::unordered_map<std::string, std::vector<std::string>> candidatePaths_;
  int page = 0;

  int top() const;
  int bottomInset() const;
  int rowHeight() const;
  int visibleRows() const;
  int pageCount() const;
  int itemAt(int x, int y) const;
  static std::string titleFor(const LibraryIndex::Book& book);
  std::string thumbnailPathFor(const LibraryIndex::Book& book) const;
  bool renderThumbnail(const LibraryIndex::Book& book, int x, int y, int height, bool favorite) const;
};

}
}
