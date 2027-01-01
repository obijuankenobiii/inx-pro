#pragma once

#include "system/UiLayout.h"

#include <functional>
#include <vector>

#include "util/LibraryIndex.h"

class GfxRenderer;
class MappedInputManager;

namespace views {
namespace library {

class List final {
 public:
  List(GfxRenderer& renderer, MappedInputManager& mappedInput,
       const LibraryIndex::BookVector& items, std::function<void(int, bool)> select,
       std::function<bool(const LibraryIndex::Book&)> isFavorite,
       std::function<void(int, int)> outsideTap);

  void reset();
  bool handleInput();
  void render() const;
  int currentPage() const { return page; }
  int totalPages() const { return pageCount(); }
  void setPage(int value);

 private:
  static constexpr int sideMargin = UiLayout::PAGE_INSET;

  GfxRenderer& renderer;
  MappedInputManager& mappedInput;
  const LibraryIndex::BookVector& items;
  std::function<void(int, bool)> select;
  std::function<bool(const LibraryIndex::Book&)> isFavorite;
  std::function<void(int, int)> outsideTap;
  int page = 0;

  int top() const;
  int availableHeight() const;
  int itemsPerPage() const;
  int rowTop(int row) const;
  int rowHeight(int row) const;
  int pageCount() const;
  int itemAt(int x, int y) const;
};

}
}
