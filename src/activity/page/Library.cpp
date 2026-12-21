#include "Library.h"
#include "system/UiLayout.h"

#include <ArduinoJson.h>
#include <BitmapRender.h>
#include <GfxRenderer.h>
#include <SDCardManager.h>
#include <Epub/BookMetadataCache.h>
#include <esp_heap_caps.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <functional>
#include <map>
#include <string>
#include <utility>

#include <esp_task_wdt.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

#include "components/global/PopUp.h"
#include "components/global/Button.h"
#include "components/global/Sidebar.h"
#include "components/global/Toggle.h"
#include "components/library/AllBooksLibrary.h"
#include "images/Filter.h"
#include "images/Hamburger.h"
#include "images/LibraryFilterLeft.h"
#include "images/LibraryFilterRight.h"
#include "images/LibraryViewGrid.h"
#include "images/LibraryViewList.h"
#include "images/LibraryViewThumb.h"
#include "images/Refresh.h"
#include "images/Search.h"
#include "images/SortAsc.h"
#include "images/SortDesc.h"
#include "state/BookState.h"
#include "state/EpubNotesIndex.h"
#include "state/RecentBooks.h"
#include "state/Session.h"
#include "state/SystemSetting.h"
#include "system/LanguageManager.h"
#include "activity/settings/SettingsListLayout.h"
#include "views/Library/Thumb3x2Layout.h"
#include "views/Library/ThumbLayout.h"
#include "util/MetadataIndex.h"
#include "system/Fonts.h"
#include "system/MappedInputManager.h"
#include "system/PluginManager.h"
#include "system/ScreenComponents.h"
#include "util/LibraryIndexRefresh.h"
#include "util/SdIoMutex.h"

extern void onGoToLibrary(const std::string& path);
extern void onGoToMetadataGenerator();
extern void openBookDetails(const std::string& bookPath, const std::string& cachePath,
                            const std::string& libraryPath);

namespace {
std::map<std::string, int> gLibraryPage;

constexpr int kFilterCategoryCount = 5;
constexpr int kFilterMenuRowCount = kFilterCategoryCount + 1;
constexpr int kRefreshIconSize = UiLayout::ICON_SIZE;
constexpr int kCaretSourceWidth = 32;
constexpr int kCaretSourceHeight = 30;
constexpr int kCaretIconSize = 30;
constexpr int kLibraryControlInset = UiLayout::PAGE_INSET;
#if defined(FREEINK_DEVICE_EEGO_A4) && FREEINK_DEVICE_EEGO_A4
constexpr int kLibraryControlListInset = 20;
#else
constexpr int kLibraryControlListInset = UiLayout::PAGE_INSET;
#endif
#if defined(FREEINK_DEVICE_METALIO_EINK4_PLUS) && FREEINK_DEVICE_METALIO_EINK4_PLUS


constexpr int kControlTabPaddingHeight = 20 + 20;


constexpr int kLibraryPopupRowHeight = 100;
#else

constexpr int kLibraryPopupRowHeight = 0;
#endif

constexpr bool audioLibrarySupported() {
#if defined(FREEINK_DEVICE_METALIO_EINK4_PLUS) && FREEINK_DEVICE_METALIO_EINK4_PLUS
  return true;
#else
  return false;
#endif
}
constexpr int kSortVisibleRows = 6;
#if defined(FREEINK_DEVICE_METALIO_EINK4_PLUS) && FREEINK_DEVICE_METALIO_EINK4_PLUS
constexpr int kControlRadioRadius = 15;
constexpr int kControlRadioInnerRadius = 11;
constexpr int kControlRadioSelectedRadius = 6;
#else
constexpr int kControlRadioRadius = 10;
constexpr int kControlRadioInnerRadius = 7;
constexpr int kControlRadioSelectedRadius = 4;
#endif
bool gLibraryInitialLoadPending = true;

bool libraryHamburgerHit(const GfxRenderer& renderer, const int x, const int y) {
  constexpr int touchPadding = 10;
  const int iconX = renderer.getScreenWidth() - UiLayout::PAGE_INSET - navigation::Menu::iconSize;
  return x >= iconX - touchPadding && x < iconX + navigation::Menu::iconSize + touchPadding &&
         y >= navigation::Menu::headerContentTop - touchPadding &&
         y < navigation::Menu::headerContentTop + navigation::Menu::iconSize + touchPadding;
}

ButtonBounds buildLibraryButtonBounds(const GfxRenderer& renderer) {
  const int font = systemFontId();
  const int width = std::min(renderer.getScreenWidth() - UiLayout::PAGE_INSET * 2,
                             Button::width(renderer, "Build Library", font));
  constexpr int buttonGap = 28;
  const int lineHeight = renderer.text.getLineHeight(font);
  const int groupHeight = lineHeight * 2 + buttonGap + Button::height;
  const int groupTop = navigation::Menu::height +
                       std::max(12, (renderer.getScreenHeight() - navigation::Menu::height - groupHeight) / 2);
  const int buttonY = groupTop + lineHeight * 2 + buttonGap;
  return {(renderer.getScreenWidth() - width) / 2, buttonY, width, Button::height};
}

ButtonBounds metadataGeneratorButtonBounds(const GfxRenderer& renderer) {
  const int font = systemFontId();
  const char* label = LanguageManager::translateText("Generate Metadata");
  const int width = std::min(renderer.getScreenWidth() - UiLayout::PAGE_INSET * 2,
                             Button::width(renderer, label ? label : "Generate Metadata", font));
  const int lineHeight = renderer.text.getLineHeight(font);
  return {(renderer.getScreenWidth() - width) / 2, renderer.getScreenHeight() / 2 + lineHeight + 20, width,
          Button::height};
}

int controlTabFontId() {
#if defined(FREEINK_DEVICE_METALIO_EINK4_PLUS) && FREEINK_DEVICE_METALIO_EINK4_PLUS
  return systemFontIdForPointSize(20);
#else
  return systemFontId();
#endif
}

int controlListItemHeight(const GfxRenderer& renderer) {
#if defined(FREEINK_DEVICE_METALIO_EINK4_PLUS) && FREEINK_DEVICE_METALIO_EINK4_PLUS
  return kControlTabPaddingHeight + renderer.text.getLineHeight(controlTabFontId());
#else
  (void)renderer;
  return SettingsListLayout::kRowHeight;
#endif
}

void logLibraryHeap(const char* phase, const LibraryIndex::BookVector& items,
                    const LibraryIndex::BookVector& books) {
#if defined(ARDUINO_ARCH_ESP32)
  INX_SERIAL.printf("[%lu] [LIBRARY][RAM] phase=%s internal=%u largest=%u psram=%u items=%u/%u books=%u/%u\n",
                    millis(), phase, static_cast<unsigned>(heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT)),
                    static_cast<unsigned>(heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT)),
                    static_cast<unsigned>(heap_caps_get_free_size(MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT)),
                    static_cast<unsigned>(items.size()), static_cast<unsigned>(items.capacity()),
                    static_cast<unsigned>(books.size()), static_cast<unsigned>(books.capacity()));
#else
  (void)phase;
  (void)items;
  (void)books;
#endif
}

struct FilterDrawerLayout {
  int x;
  int y;
  int width;
  int height;
  int headerHeight;
  int doneHeight;
  int rowHeight;
  int visibleRows;
};

struct FilterFooterLayout {
  ButtonBounds back;
  ButtonBounds clear;
  ButtonBounds done;
  int caretSize;
  bool hasBack;
};

struct ControlModalLayout {
  int x;
  int y;
  int width;
  int height;
  int tabY;
  int tabHeight;
  int contentY;
};

ControlModalLayout controlModalLayout(const GfxRenderer& renderer) {
  constexpr int horizontalScreenMargin = kLibraryControlInset;
  constexpr int bottomMargin = UiLayout::PAGE_INSET;
  const int screenHeight = renderer.getScreenHeight();
  const int screenWidth = renderer.getScreenWidth();
  const int x = horizontalScreenMargin;
  const int width = std::max(1, screenWidth - horizontalScreenMargin * 2);
  constexpr int sortRowCount = kSortVisibleRows;
  const int tabHeight = controlListItemHeight(renderer);
  const int contentHeight = tabHeight + sortRowCount * controlListItemHeight(renderer);
  const int y = std::max(navigation::Menu::height + 10, screenHeight - bottomMargin - contentHeight);
  const int height = std::max(1, screenHeight - bottomMargin - y);
  const int tabY = y;
  const int contentY = tabY + tabHeight;
  return {x, y, width, height, tabY, tabHeight, contentY};
}

FilterDrawerLayout filterDrawerLayout(const GfxRenderer& renderer, const int rowCount) {
  constexpr int maxVisibleRows = 6;
  const ControlModalLayout modal = controlModalLayout(renderer);
  constexpr int headerHeight = 0;
  const int doneHeight = controlListItemHeight(renderer);
  const int rowHeight = controlListItemHeight(renderer);
  const int y = modal.contentY;
  const int availableRows = std::max(1, (modal.y + modal.height - y - headerHeight - doneHeight) / rowHeight);
  const int visibleRows = std::min({std::max(1, rowCount), availableRows, maxVisibleRows});
  const int height = std::max(headerHeight + visibleRows * rowHeight + doneHeight, modal.y + modal.height - y);
  return {modal.x, y, modal.width, height, headerHeight, doneHeight, rowHeight, visibleRows};
}

void renderFilterScrollbar(const GfxRenderer& renderer, const FilterDrawerLayout& drawer, const int totalRows,
                           const int visibleRows, const int scrollOffset) {
  if (totalRows <= visibleRows || visibleRows <= 0) return;
  constexpr int barWidth = 2;
  const int trackY = drawer.y + drawer.headerHeight;
  const int trackHeight = visibleRows * drawer.rowHeight;
  const int thumbHeight = std::max(12, trackHeight * visibleRows / totalRows);
  const int maxOffset = totalRows - visibleRows;
  const int thumbY = trackY + (trackHeight - thumbHeight) * scrollOffset / maxOffset;
  const int barX = drawer.x + drawer.width - 5;
  renderer.rectangle.fill(barX, trackY, barWidth, trackHeight,
                          static_cast<int>(GfxRenderer::FillTone::Gray), true);
  renderer.rectangle.fill(barX, thumbY, barWidth, thumbHeight,
                          static_cast<int>(GfxRenderer::FillTone::Ink), true);
}

FilterFooterLayout filterFooterLayout(const GfxRenderer& renderer, const FilterDrawerLayout& drawer,
                                      const bool hasBack, const int font) {
  constexpr int backLeftMargin = kLibraryControlInset;
  constexpr int backButtonGap = 8;
  constexpr int backTouchWidth = 48;
  const int caretSize = 28;
  const int buttonSpace = std::max(1, drawer.width -
                                         (hasBack ? backLeftMargin + backTouchWidth + backButtonGap : 0));
  const int maxButtonWidth = std::max(1, buttonSpace / 2);
  const int doneWidth = std::min(Button::width(renderer, "Done", font), maxButtonWidth);
  const int clearWidth = std::min(Button::width(renderer, "Clear", font), maxButtonWidth);
  const int footerY = drawer.y + drawer.height - drawer.doneHeight;
  const int doneX = drawer.x + drawer.width - doneWidth;
  const int clearX = doneX - clearWidth;
  const ButtonBounds back{drawer.x + backLeftMargin, footerY, backTouchWidth, drawer.doneHeight};
  const ButtonBounds clear{clearX, footerY, clearWidth, drawer.doneHeight};
  const ButtonBounds done{doneX, footerY, doneWidth, drawer.doneHeight};
  return {back, clear, done, caretSize, hasBack};
}

void renderControlTab(const GfxRenderer& renderer, const ControlModalLayout& modal, const int index,
                      const int tabCount,
                      const char* label, const uint8_t* icon, const bool selected) {
  const int font = controlTabFontId();
  const EpdFontFamily::Style tabFont = EpdFontFamily::REGULAR;
  const char* translatedLabel = LanguageManager::translateText(label ? label : "");
  const int x = modal.x + modal.width * index / tabCount;
  const int nextX = modal.x + modal.width * (index + 1) / tabCount;
  const int width = nextX - x;
  const int textWidth = renderer.text.getWidth(font, translatedLabel ? translatedLabel : "", tabFont);
  constexpr int iconSize = 24;
  constexpr int iconGap = 11;
  const int contentWidth = iconSize + iconGap + textWidth;
  const int tabCenterY = modal.tabY + modal.tabHeight / 2;
  const int textY = tabCenterY - renderer.text.getLineHeight(font) / 2;
  const int contentX = x + (width - contentWidth) / 2;
  const int iconY = tabCenterY - iconSize / 2;
  renderer.bitmap.iconScaled(icon, contentX, iconY, 40, 40, iconSize, iconSize);
  const int textX = contentX + iconSize + iconGap;
  renderer.text.render(font, textX, textY, translatedLabel ? translatedLabel : "", true, tabFont);
  if (selected) {
    const int dividerY = modal.tabY + modal.tabHeight;
    renderer.rectangle.fill(contentX, dividerY - 1, std::max(1, contentWidth), 2, true);
  }
}
}
extern void openReaderFromCallback(const std::string& path, std::function<void()> returnToCaller);
extern void openSearchFromCallback(std::function<void()> returnToCaller);

namespace {

std::string parent(const std::string& value) {
  const size_t slash = value.find_last_of('/');
  if (slash == std::string::npos || slash == 0) return "/";
  return value.substr(0, slash);
}

std::string cleanPath(std::string value) {
  while (value.size() > 1 && value.back() == '/') value.pop_back();
  return value.empty() ? "/" : value;
}

bool isChild(const std::string& value, const std::string& base) {
  const std::string cleanBase = cleanPath(base);
  if (value == cleanBase) return false;
  const std::string prefix = cleanBase == "/" ? "/" : cleanBase + "/";
  if (value.compare(0, prefix.size(), prefix) != 0) return false;
  return value.find('/', prefix.size()) == std::string::npos;
}

bool isDescendant(const std::string& value, const std::string& base) {
  const std::string cleanBase = cleanPath(base);
  if (value == cleanBase) return false;
  const std::string prefix = cleanBase == "/" ? "/" : cleanBase + "/";
  return value.compare(0, prefix.size(), prefix) == 0;
}

const LibraryIndex::Book* singleBookInFolder(const std::string& folder,
                                             const LibraryIndex::BookVector& books) {
  const std::string prefix = folder == "/" ? "/" : folder + "/";
  const LibraryIndex::Book* result = nullptr;
  for (const LibraryIndex::Book& book : books) {
    if (book.type != LibraryIndex::Book::Type::BOOK ||
        LibraryIndex::toStdString(book.path).compare(0, prefix.size(), prefix) != 0) {
      continue;
    }
    if (result != nullptr) return nullptr;
    result = &book;
  }
  return result;
}

std::string lower(std::string value) {
  std::transform(value.begin(), value.end(), value.begin(), [](const unsigned char c) {
    return static_cast<char>(std::tolower(c));
  });
  return value;
}

std::string formatSeriesPosition(std::string value) {
  const size_t decimal = value.find('.');
  if (decimal == std::string::npos) return value;
  while (value.size() > decimal + 1 && value.back() == '0') value.pop_back();
  if (value.size() == decimal + 1) value.pop_back();
  return value;
}




int naturalCompare(const std::string& left, const std::string& right) {
  size_t leftPos = 0;
  size_t rightPos = 0;
  while (leftPos < left.size() && rightPos < right.size()) {
    const unsigned char leftChar = static_cast<unsigned char>(left[leftPos]);
    const unsigned char rightChar = static_cast<unsigned char>(right[rightPos]);
    if (std::isdigit(leftChar) && std::isdigit(rightChar)) {
      const size_t leftRunStart = leftPos;
      const size_t rightRunStart = rightPos;
      while (leftPos < left.size() &&
             std::isdigit(static_cast<unsigned char>(left[leftPos]))) {
        ++leftPos;
      }
      while (rightPos < right.size() &&
             std::isdigit(static_cast<unsigned char>(right[rightPos]))) {
        ++rightPos;
      }

      size_t leftSignificant = leftRunStart;
      size_t rightSignificant = rightRunStart;
      while (leftSignificant + 1 < leftPos && left[leftSignificant] == '0') ++leftSignificant;
      while (rightSignificant + 1 < rightPos && right[rightSignificant] == '0') ++rightSignificant;

      const size_t leftDigits = leftPos - leftSignificant;
      const size_t rightDigits = rightPos - rightSignificant;
      if (leftDigits != rightDigits) return leftDigits < rightDigits ? -1 : 1;

      const int digitsComparison = left.compare(leftSignificant, leftDigits,
                                                right, rightSignificant, rightDigits);
      if (digitsComparison != 0) return digitsComparison < 0 ? -1 : 1;


      const size_t leftRunLength = leftPos - leftRunStart;
      const size_t rightRunLength = rightPos - rightRunStart;
      if (leftRunLength != rightRunLength) return leftRunLength < rightRunLength ? -1 : 1;
      continue;
    }

    const char leftLower = static_cast<char>(std::tolower(leftChar));
    const char rightLower = static_cast<char>(std::tolower(rightChar));
    if (leftLower != rightLower) return leftLower < rightLower ? -1 : 1;
    ++leftPos;
    ++rightPos;
  }

  if (leftPos == left.size() && rightPos == right.size()) return 0;
  return leftPos == left.size() ? -1 : 1;
}

char firstLetter(const std::string& value) {
  for (const unsigned char c : value) {
    if (std::isalpha(c)) return static_cast<char>(std::toupper(c));
  }
  return 0;
}

bool endsWith(const std::string& value, const char* suffix) {
  const size_t length = std::char_traits<char>::length(suffix);
  return value.size() >= length && value.compare(value.size() - length, length, suffix) == 0;
}

bool isDeletableFolder(const LibraryIndex::Book& item) {
  if (item.type != LibraryIndex::Book::Type::FOLDER || item.path.empty() || item.path == "/") return false;
  return item.path.compare(0, std::string("/.metadata/").size(), "/.metadata/") != 0;
}

bool matchesTypeFilter(const std::string& path, const std::string& category) {
  if (category.empty()) return true;
  const std::string value = lower(path);
  if (category == "epub") return endsWith(value, ".epub");
  if (category == "pdf") return endsWith(value, ".pdf");
  if (category == "txt") return endsWith(value, ".txt") || endsWith(value, ".md");
  if (category == "xtc") return endsWith(value, ".xtc") || endsWith(value, ".xtch");
  if (category == "mp3") return endsWith(value, ".mp3");
  if (category == "m4b") return endsWith(value, ".m4b");
  return true;
}

bool isAudioPath(const std::string& path) {
  const std::string value = lower(path);
  return endsWith(value, ".mp3") || endsWith(value, ".m4a") || endsWith(value, ".m4b");
}

std::string audioFileTitle(const std::string& path) {
  const size_t slash = path.find_last_of('/');
  const size_t start = slash == std::string::npos ? 0 : slash + 1;
  const size_t dot = path.find_last_of('.');
  const size_t end = dot == std::string::npos || dot < start ? path.size() : dot;
  return path.substr(start, end - start);
}

bool loadAudioFromIndex(const std::string& directory, LibraryIndex::BookVector& results) {
  const unsigned long startedAt = micros();
  LibraryIndex::BookVector indexed;
  if (!LibraryIndex::search("", indexed, LibraryIndex::all)) return false;

  std::map<std::string, bool> audioFolders;
  for (const LibraryIndex::Book& item : indexed) {
    if (item.type != LibraryIndex::Book::Type::BOOK) continue;
    const std::string itemPath = LibraryIndex::toStdString(item.path);
    if (!isAudioPath(itemPath)) continue;

    if (parent(itemPath) == directory) {
      LibraryIndex::Book audio = item;
      audio.title = audioFileTitle(itemPath).c_str();
      audio.folder = directory.c_str();
      results.push_back(std::move(audio));
    }

    std::string folder = parent(itemPath);
    while (folder != directory && folder != "/") {
      audioFolders[folder] = true;
      folder = parent(folder);
    }
  }

  for (const LibraryIndex::Book& item : indexed) {
    if (item.type != LibraryIndex::Book::Type::FOLDER) continue;
    const std::string folderPath = LibraryIndex::toStdString(item.path);
    if (parent(folderPath) != directory || audioFolders.find(folderPath) == audioFolders.end()) continue;
    results.push_back(item);
  }

  INX_SERIAL.printf("[%lu] [LIBRARY-INDEX] audio path=%s items=%d indexed=%d elapsed=%luus\n", millis(),
                    directory.c_str(), static_cast<int>(results.size()), static_cast<int>(indexed.size()),
                    micros() - startedAt);
  return true;
}

float ratingValue(const std::string& value) {
  char* end = nullptr;
  const float rating = std::strtof(value.c_str(), &end);
  if (end == value.c_str() || !std::isfinite(rating) || rating < 0.0f) return -1.0f;
  return rating;
}

std::string dataPath(const std::string& bookPath) {
  const std::string value = lower(bookPath);
  const std::string hash = std::to_string(std::hash<std::string>{}(bookPath));
  if (endsWith(value, ".xtc") || endsWith(value, ".xtch")) return "/.metadata/xtc/" + hash;
  if (endsWith(value, ".txt") || endsWith(value, ".md")) return "/.system/txt_" + hash;
  if (endsWith(value, ".pdf")) return "/.metadata/pdf/" + hash;
  return "/.metadata/epub/" + hash;
}

bool removeTree(const std::string& path, int& removed) {
  if (!SdMan.exists(path.c_str())) return true;

  FsFile directory = SdMan.open(path.c_str());
  if (!directory) return false;
  if (!directory.isDirectory()) {
    directory.close();
    if (!SdMan.remove(path.c_str())) return false;
    ++removed;
    return true;
  }

  char name[128] = {};
  while (true) {
    FsFile entry = directory.openNextFile();
    if (!entry) break;
    const bool isDirectory = entry.isDirectory();
    entry.getName(name, sizeof(name));
    entry.close();

    const std::string child = path + "/" + name;
    const bool done = isDirectory ? removeTree(child, removed) : SdMan.remove(child.c_str());
    if (!done) {
      directory.close();
      return false;
    }
    ++removed;
    if ((removed & 7) == 0) {
      esp_task_wdt_reset();
      vTaskDelay(pdMS_TO_TICKS(1));
    }
  }
  directory.close();
  return SdMan.removeDir(path.c_str());
}

}

Library::Library(GfxRenderer& renderer, MappedInputManager& mappedInput, std::string path,
                 PluginManager::LibraryMenuLink pluginMenu)
    : UiPage("Library", renderer, mappedInput),
      path(cleanPath(std::move(path))),
      pluginMenu_(std::move(pluginMenu)),
      pluginMode_(!pluginMenu_.id.empty()),
      grid(renderer, mappedInput, items, [this](const int index, const bool longPress) { select(index, longPress); },
           [this](const LibraryIndex::Book& book) { return isFavorite(book); },
           [this](const int x, const int y) { routeMenuAction(navigation::Menu::handleTap(x, y)); }),
      list(renderer, mappedInput, items, [this](const int index, const bool longPress) { select(index, longPress); },
           [this](const LibraryIndex::Book& book) { return isFavorite(book); },
           [this](const int x, const int y) { routeMenuAction(navigation::Menu::handleTap(x, y)); }),
      listThumb(renderer, mappedInput, items, books,
                [this](const int index, const bool longPress) { select(index, longPress); },
                [this](const LibraryIndex::Book& book) { return isFavorite(book); },
                [this](const int x, const int y) { routeMenuAction(navigation::Menu::handleTap(x, y)); },
                [this](const LibraryIndex::Book& book) {
                  const std::vector<std::string> covers = groupCovers(book, 1);
                  return covers.empty() ? std::string() : covers.front();
                },
                [this] { return stateFilter != StateFilter::None; }),
      thumb(renderer, mappedInput, items, books,
            [this](const int index, const bool longPress) { select(index, longPress); },
            [this](const LibraryIndex::Book& book) { return isFavorite(book); },
            [this](const int x, const int y) { routeMenuAction(navigation::Menu::handleTap(x, y)); },
            [this](const LibraryIndex::Book& group, const int limit) { return groupCovers(group, limit); }) {}

void Library::onEnter() {
  UiPage::onEnter();
  logLibraryHeap("enter", items, books);
  switch (SETTINGS.libraryMode) {
    case SystemSetting::LIBRARY_LIST:
      view = View::List;
      break;
    case SystemSetting::LIBRARY_GRID:
      view = View::Grid;
      break;
    case SystemSetting::LIBRARY_THUMBNAIL:
      view = View::Thumb;
      break;
    case SystemSetting::LIBRARY_LIST_THUMBNAIL:
      view = View::ListThumb;
      break;
    case SystemSetting::LIBRARY_THUMBNAIL_3X2:
      view = View::Thumb3x2;
      break;
    default:
      view = View::Grid;
      SETTINGS.libraryMode = SystemSetting::LIBRARY_GRID;
      SETTINGS.saveToFile();
      break;
  }
  sort = static_cast<Sort>(std::min<int>(SETTINGS.librarySortMode, sortCount() - 1));
  resetFilterSelections();
  filterCategory_ = FilterCategory::Categories;
  filterMetadataGroups_.clear();
  filterMetadataIndexAvailable_ = false;
  filterScrollOffset_ = 0;
  sortOpen = false;
  filterOpen = false;
  controlModalOpen = false;
  controlTab = ControlTab::View;
  listThumbDeferImageDecode_ = view == View::ListThumb;
  listThumbWarmupPending_ = false;
  thumbDeferImageDecode_ = view == View::Thumb || view == View::Thumb3x2;
  thumbWarmupPending_ = false;
  popupBook = -1;
  folderDeleteConfirm = false;
  sidebarOpen = false;
  stateFilter = StateFilter::None;
  activePluginGroup_.clear();
  metadataGroupKey_.clear();
  metadataIndexAvailable_ = false;
  sidebarScrollOffset_ = 0;
  allBooksMode = false;


  thumb.setLayout(view == View::Thumb3x2 ? views::library::thumb3x2Layout()
                                        : views::library::standardThumbLayout());



  loading = false;
  items.clear();
  books.clear();
  resetViews();

  if (path == "/" && !pluginMode_ && SETTINGS.libraryViewMode == SystemSetting::LIBRARY_VIEW_PLUGIN) {
    PluginManager::LibraryMenuLink savedPluginMenu;
    if (PluginManager::findLibraryMenuPlugin(savedPluginMenu)) {
      pluginMenu_ = std::move(savedPluginMenu);
      pluginMode_ = true;
    } else {
      SETTINGS.libraryViewMode = SystemSetting::LIBRARY_VIEW_FOLDERS;
      SETTINGS.saveToFile();
    }
  }

  if (pluginMode_) {
    stateFilter = StateFilter::Plugin;
    if (SETTINGS.libraryViewMode != SystemSetting::LIBRARY_VIEW_PLUGIN) {
      SETTINGS.libraryViewMode = SystemSetting::LIBRARY_VIEW_PLUGIN;
      SETTINGS.saveToFile();
    }
  } else if (path != "/") {
    if (SETTINGS.libraryViewMode != SystemSetting::LIBRARY_VIEW_FOLDERS &&
        (!audioLibrarySupported() || SETTINGS.libraryViewMode != SystemSetting::LIBRARY_VIEW_AUDIO)) {
      SETTINGS.libraryViewMode = SystemSetting::LIBRARY_VIEW_FOLDERS;
      SETTINGS.saveToFile();
    }
    if (audioLibrarySupported() && SETTINGS.libraryViewMode == SystemSetting::LIBRARY_VIEW_AUDIO) {
      stateFilter = StateFilter::Audio;
    }
  } else {
    switch (SETTINGS.libraryViewMode) {
      case SystemSetting::LIBRARY_VIEW_BOOKS:
        allBooksMode = true;
        break;
      case SystemSetting::LIBRARY_VIEW_FAVORITES:
        stateFilter = StateFilter::Favorites;
        break;
      case SystemSetting::LIBRARY_VIEW_READING:
        stateFilter = StateFilter::Reading;
        break;
      case SystemSetting::LIBRARY_VIEW_FINISHED:
        stateFilter = StateFilter::Finished;
        break;
      case SystemSetting::LIBRARY_VIEW_AUTHORS:
        stateFilter = StateFilter::Metadata;
        metadataKind_ = MetadataIndex::Kind::Authors;
        break;
      case SystemSetting::LIBRARY_VIEW_TAGS:
        stateFilter = StateFilter::Metadata;
        metadataKind_ = MetadataIndex::Kind::Tags;
        break;
      case SystemSetting::LIBRARY_VIEW_SERIES:
        stateFilter = StateFilter::Metadata;
        metadataKind_ = MetadataIndex::Kind::Series;
        break;
      case SystemSetting::LIBRARY_VIEW_AUDIO:
        if (audioLibrarySupported()) {
          stateFilter = StateFilter::Audio;
        } else {
          SETTINGS.libraryViewMode = SystemSetting::LIBRARY_VIEW_FOLDERS;
          SETTINGS.saveToFile();
        }
        break;
      default:
        if (SETTINGS.libraryViewMode != SystemSetting::LIBRARY_VIEW_FOLDERS) {
          SETTINGS.libraryViewMode = SystemSetting::LIBRARY_VIEW_FOLDERS;
          SETTINGS.saveToFile();
        }
        break;
    }
  }
  loading = gLibraryInitialLoadPending;
  gLibraryInitialLoadPending = false;
  if (!loading) load();
}

void Library::load() {
  logLibraryHeap("before-load", items, books);
  items.clear();
  resetViews();
  books.clear();
  pluginGroupByPath_.clear();
  pluginOrderByPath_.clear();
  pluginBooksByGroup_.clear();
  pluginNameByGroup_.clear();
  metadataKeyByGroup_.clear();
  favorites.clear();
  metadataIndexAvailable_ = false;
  for (const BookState::Book& book : BOOK_STATE.getFavoriteBooks()) {
    favorites.insert(book.path);
  }
  const bool hasMetadataFilter = std::any_of(
      metadataFilters_.begin(), metadataFilters_.end(),
      [](const MetadataFilterSelection& selection) { return !selection.selectedKeys.empty(); });
  if (stateFilter == StateFilter::Plugin) {
    std::string output;
    std::string error;
    if (!PluginManager::invokeString(pluginMenu_.id.c_str(), pluginMenu_.function.c_str(), nullptr, output, error)) return;

    JsonDocument document;
    if (deserializeJson(document, output) != DeserializationError::Ok || !document.is<JsonArray>()) return;
    std::unordered_map<std::string, std::vector<LibraryIndex::Book>> groupedBooks;
    for (JsonObject record : document.as<JsonArray>()) {
      const char* pathValue = record["path"] | "";
      if (!pathValue || !pathValue[0]) continue;
      const std::string bookPath = cleanPath(pathValue);
      LibraryIndex::Book item;
      item.type = LibraryIndex::Book::Type::BOOK;
      item.path = bookPath;
      item.folder = parent(bookPath);
      const char* titleValue = record["title"] | "";
      const char* authorValue = record["author"] | "";
      if (titleValue && titleValue[0]) item.title = titleValue;
      if (authorValue && authorValue[0]) item.author = authorValue;

      const char* groupValue = record[pluginMenu_.groupField.c_str()] | "";
      const std::string groupName = groupValue ? groupValue : "";
      if (groupName.empty()) continue;
      pluginGroupByPath_[bookPath] = groupName;
      pluginOrderByPath_[bookPath] = record[pluginMenu_.orderField.c_str()] | 0.0f;
      groupedBooks[groupName].push_back(std::move(item));
    }

    for (auto& group : groupedBooks) {
      const int groupSize = static_cast<int>(group.second.size());
      for (size_t index = 0; index < group.second.size(); ++index) {
        LibraryIndex::Book& book = group.second[index];
        const auto order = pluginOrderByPath_.find(cleanPath(LibraryIndex::toStdString(book.path)));
        const int position = order != pluginOrderByPath_.end() && order->second > 0
                                 ? order->second
                                 : static_cast<int>(index) + 1;
        book.badge = "#" + std::to_string(position) + "/" + std::to_string(groupSize);
      }
      const std::string groupPath = "/.metadata/plugin-groups/" + pluginMenu_.id + "/" +
                                    std::to_string(std::hash<std::string>{}(group.first));
      pluginBooksByGroup_[groupPath] = LibraryIndex::BookVector(group.second.begin(), group.second.end());
      pluginNameByGroup_[groupPath] = group.first;
      if (activePluginGroup_.empty()) {
        LibraryIndex::Book folder;
        folder.type = LibraryIndex::Book::Type::FOLDER;
        folder.path = groupPath;
        folder.title = group.first;
        folder.folder = "/";
        folder.bookCount = static_cast<uint16_t>(std::min<size_t>(group.second.size(), 65535));
        folder.hasMetadata = true;
        items.push_back(std::move(folder));
      } else if (activePluginGroup_ == groupPath) {
        items.assign(group.second.begin(), group.second.end());
      }
    }
    books.clear();
  } else if (stateFilter == StateFilter::Metadata) {
    std::vector<MetadataIndex::Group> groups;
    if (metadataGroupKey_.empty()) {
      metadataIndexAvailable_ = MetadataIndex::loadGroups(metadataKind_, groups);
    } else {
      MetadataIndex::Group group;
      metadataIndexAvailable_ = MetadataIndex::findGroup(metadataKind_, metadataGroupKey_, group);
      if (metadataIndexAvailable_) groups.push_back(std::move(group));
    }
    if (!metadataIndexAvailable_) return;

    if (metadataGroupKey_.empty()) {
      items.reserve(groups.size());
      const char* kindName = metadataKind_ == MetadataIndex::Kind::Authors ? "authors" :
                             metadataKind_ == MetadataIndex::Kind::Tags ? "tags" : "series";
      for (const MetadataIndex::Group& group : groups) {
        LibraryIndex::Book folder;
        folder.type = LibraryIndex::Book::Type::FOLDER;
        folder.path = std::string("/.metadata/library/") + kindName + "/" +
                      std::to_string(std::hash<std::string>{}(group.key));
        folder.title = group.label;
        folder.folder = "/";
        folder.bookCount = static_cast<uint16_t>(std::min<uint32_t>(group.count, 65535));
        folder.hasMetadata = true;
      metadataKeyByGroup_[LibraryIndex::toStdString(folder.path)] = group.key;
        items.push_back(std::move(folder));
      }
    } else {
      for (const MetadataIndex::Group& group : groups) {
        std::vector<MetadataIndex::Entry> entries;
        if (!MetadataIndex::loadGroup(metadataKind_, group, entries)) return;
        items.reserve(entries.size());
        for (size_t i = 0; i < entries.size(); ++i) {
          MetadataIndex::Entry& entry = entries[i];
          LibraryIndex::Book book;
          book.type = LibraryIndex::Book::Type::BOOK;
          book.path = cleanPath(std::move(entry.path));
          book.title = std::move(entry.title);
          book.author = std::move(entry.author);
          book.folder = parent(LibraryIndex::toStdString(book.path));
          if (metadataKind_ == MetadataIndex::Kind::Series) {
            const std::string position = entry.order.empty() ? std::to_string(i + 1)
                                                             : formatSeriesPosition(entry.order);
            book.badge = "#" + position + "/" + std::to_string(group.count);
          }
          items.push_back(std::move(book));
        }
      }
    }
    books.clear();
  } else if (stateFilter == StateFilter::Audio) {
    if (!loadAudioFromIndex(path, items)) return;
    books.clear();
  } else if (stateFilter != StateFilter::None) {
    if (!LibraryIndex::search("", items, LibraryIndex::all)) return;

    PsramStringSet matchingPaths;
    if (stateFilter == StateFilter::Favorites) {
      matchingPaths = favorites;
    } else {
      const std::vector<BookState::Book> stateBooks =
          stateFilter == StateFilter::Reading ? BOOK_STATE.getReadingBooks() : BOOK_STATE.getFinishedBooks();
      matchingPaths.reserve(stateBooks.size());
      for (const BookState::Book& book : stateBooks) {
        matchingPaths.insert(cleanPath(book.path));
      }
    }

    items.erase(std::remove_if(items.begin(), items.end(), [&matchingPaths](const LibraryIndex::Book& item) {
                  return item.type != LibraryIndex::Book::Type::BOOK ||
                         matchingPaths.find(cleanPath(LibraryIndex::toStdString(item.path))) == matchingPaths.end();
                }),
                items.end());
    books.clear();
  } else if (hasMetadataFilter) {


    if (!LibraryIndex::search("", items, LibraryIndex::all)) return;
    items.erase(std::remove_if(items.begin(), items.end(), [](const LibraryIndex::Book& item) {
                  return item.type != LibraryIndex::Book::Type::BOOK;
                }),
                items.end());
    books.clear();
  } else if (allBooksMode) {
    if (!AllBooksLibrary::load(items)) return;
    books.clear();
  } else {
    const bool simpleFolderView = stateFilter == StateFilter::None && !pluginMode_ && !allBooksMode &&
                                  !hasMetadataFilter && !titleFilters_.any() && !typeFilters_.any();
    const unsigned long folderIndexStartedAt = simpleFolderView ? micros() : 0;
    const bool folderIndexHit = simpleFolderView && LibraryIndex::loadFolder(path, items);
    if (folderIndexHit) {
      books.clear();
      INX_SERIAL.printf("[%lu] [LIBRARY-INDEX] folder-hit path=%s items=%d elapsed=%luus\n", millis(), path.c_str(),
                        static_cast<int>(items.size()), micros() - folderIndexStartedAt);
    } else {
      if (simpleFolderView) {
        INX_SERIAL.printf("[%lu] [LIBRARY-INDEX] folder-miss path=%s fallback=library.idx\n", millis(), path.c_str());
      }
      if (!LibraryIndex::search("", books, LibraryIndex::all)) return;

      for (const auto& item : books) {
        if (item.type == LibraryIndex::Book::Type::BOOK) {
          if (parent(LibraryIndex::toStdString(item.path)) == path) items.push_back(item);
        } else if (isChild(LibraryIndex::toStdString(item.path), path)) {
          items.push_back(item);
        }
      }
    }
  }

  if (SETTINGS.hideFinishedBooks != 0 && stateFilter == StateFilter::None) {
    PsramStringSet finishedPaths;
    for (const BookState::Book& book : BOOK_STATE.getFinishedBooks()) {
      finishedPaths.insert(cleanPath(book.path));
    }
    items.erase(std::remove_if(items.begin(), items.end(), [&finishedPaths](const LibraryIndex::Book& item) {
                  return item.type == LibraryIndex::Book::Type::BOOK &&
                         finishedPaths.find(cleanPath(LibraryIndex::toStdString(item.path))) != finishedPaths.end();
                }),
                items.end());
  }

  if (titleFilters_.any()) {
    items.erase(std::remove_if(items.begin(), items.end(), [this](const LibraryIndex::Book& item) {
                  const char initial = firstLetter(LibraryIndex::toStdString(item.title));
                  return initial < 'A' || initial > 'Z' || !titleFilters_.test(initial - 'A');
                }),
                items.end());
  }

  for (const MetadataFilterSelection& selection : metadataFilters_) {
    if (selection.selectedKeys.empty()) continue;
    items.erase(std::remove_if(items.begin(), items.end(), [&selection](const LibraryIndex::Book& item) {
                  if (item.type != LibraryIndex::Book::Type::BOOK) return true;
                    const std::string path = cleanPath(LibraryIndex::toStdString(item.path));
                  return selection.pathMatchCounts.find(std::string_view(path)) == selection.pathMatchCounts.end();
                }),
                items.end());
  }

  if (typeFilters_.any()) {
    items.erase(std::remove_if(items.begin(), items.end(), [this](const LibraryIndex::Book& item) {
                  if (item.type != LibraryIndex::Book::Type::BOOK) return false;
                  for (int index = 0; index < (audioLibrarySupported() ? 6 : 4); ++index) {
                    if (typeFilters_.test(index) &&
                        matchesTypeFilter(LibraryIndex::toStdString(item.path), typeFilterCategory(index))) {
                      return false;
                    }
                  }
                  return true;
                }),
                items.end());
  }

  if (std::none_of(items.begin(), items.end(), [](const LibraryIndex::Book& item) {
        return item.type == LibraryIndex::Book::Type::FOLDER;
      })) {
    LibraryIndex::BookVector().swap(books);
  }

  if (sort == Sort::RatingLowHigh || sort == Sort::RatingHighLow) {
    for (LibraryIndex::Book& item : items) {
      if (item.type != LibraryIndex::Book::Type::BOOK) continue;
      BookMetadataCache metadata(dataPath(LibraryIndex::toStdString(item.path)));
      if (metadata.load()) item.rating = metadata.coreMetadata.rating.c_str();
    }
  }

  if (stateFilter != StateFilter::Metadata) {
    std::stable_sort(items.begin(), items.end(), [this](const LibraryIndex::Book& left,
                                                         const LibraryIndex::Book& right) {
    if (stateFilter == StateFilter::Plugin) {
      const std::string leftPath = cleanPath(LibraryIndex::toStdString(left.path));
      const std::string rightPath = cleanPath(LibraryIndex::toStdString(right.path));
      const auto leftGroup = pluginGroupByPath_.find(leftPath);
      const auto rightGroup = pluginGroupByPath_.find(rightPath);
      const std::string leftName = leftGroup == pluginGroupByPath_.end() ? "" : leftGroup->second;
      const std::string rightName = rightGroup == pluginGroupByPath_.end() ? "" : rightGroup->second;
      if (leftName != rightName) return leftName < rightName;
      const auto leftOrder = pluginOrderByPath_.find(leftPath);
      const auto rightOrder = pluginOrderByPath_.find(rightPath);
        const float leftValue = leftOrder == pluginOrderByPath_.end() ? 0.0f : leftOrder->second;
        const float rightValue = rightOrder == pluginOrderByPath_.end() ? 0.0f : rightOrder->second;
      if (leftValue != rightValue) return leftValue < rightValue;
    }
    const std::string leftTitle = lower(LibraryIndex::toStdString(left.title));
    const std::string rightTitle = lower(LibraryIndex::toStdString(right.title));
    const std::string leftFolder = lower(left.folder.empty() ? parent(LibraryIndex::toStdString(left.path))
                                                              : LibraryIndex::toStdString(left.folder));
    const std::string rightFolder = lower(right.folder.empty() ? parent(LibraryIndex::toStdString(right.path))
                                                                : LibraryIndex::toStdString(right.folder));
    if (sort == Sort::AuthorAZ || sort == Sort::AuthorZA) {
      const std::string leftAuthor = lower(LibraryIndex::toStdString(left.author));
      const std::string rightAuthor = lower(LibraryIndex::toStdString(right.author));
      const int authorComparison = naturalCompare(leftAuthor, rightAuthor);
      if (authorComparison != 0) {
        return sort == Sort::AuthorAZ ? authorComparison < 0 : authorComparison > 0;
      }
    }
    if (sort == Sort::FolderAZ || sort == Sort::FolderZA) {
      const int folderComparison = naturalCompare(leftFolder, rightFolder);
      if (folderComparison != 0) {
        return sort == Sort::FolderAZ ? folderComparison < 0 : folderComparison > 0;
      }
    }
    if (sort == Sort::RatingLowHigh || sort == Sort::RatingHighLow) {
      const float leftRating = ratingValue(LibraryIndex::toStdString(left.rating));
      const float rightRating = ratingValue(LibraryIndex::toStdString(right.rating));
      if (leftRating != rightRating) {
        if (leftRating < 0.0f) return false;
        if (rightRating < 0.0f) return true;
        return sort == Sort::RatingLowHigh ? leftRating < rightRating : leftRating > rightRating;
      }
    }
    const int titleComparison = naturalCompare(leftTitle, rightTitle);
    if (sort == Sort::TitleZA || sort == Sort::FolderZA || sort == Sort::AuthorZA ||
        sort == Sort::RatingHighLow) {
      return titleComparison > 0;
    }
    return titleComparison < 0;
    });
  }
  resetViews();
  thumb.setRoot(path == "/" && !allBooksMode);
  restorePage();
  if (view == View::Thumb || view == View::Thumb3x2) {
    const unsigned long startedAt = micros();
    thumb.load();
    INX_SERIAL.printf("[%lu] [LIBRARY][THUMB-TIMING] mode=%s phase=load page=%d/%d items=%d elapsed=%luus\n",
                      millis(), view == View::Thumb3x2 ? "3x2" : "2x2", thumb.currentPage() + 1,
                      thumb.totalPages(), static_cast<int>(items.size()), micros() - startedAt);
  }
  logLibraryHeap("after-load", items, books);
}

void Library::open(const int index) {
  if (index < 0 || index >= static_cast<int>(items.size())) return;
  const LibraryIndex::Book& item = items[static_cast<size_t>(index)];
  if (item.type == LibraryIndex::Book::Type::FOLDER) {
    if (stateFilter == StateFilter::Plugin && activePluginGroup_.empty() &&
        (pluginBooksByGroup_.find(LibraryIndex::toStdString(item.path)) != pluginBooksByGroup_.end() ||
         pluginNameByGroup_.find(LibraryIndex::toStdString(item.path)) != pluginNameByGroup_.end())) {
      activePluginGroup_ = LibraryIndex::toStdString(item.path);
      thumb.setPage(0);
      load();
      updateRequired = true;
      return;
    }
    if (stateFilter == StateFilter::Metadata && metadataGroupKey_.empty()) {
      const auto group = metadataKeyByGroup_.find(LibraryIndex::toStdString(item.path));
      if (group == metadataKeyByGroup_.end()) return;
      metadataGroupKey_ = group->second;
      thumb.setPage(0);
      load();
      updateRequired = true;
      return;
    }
    rememberPage();
    onGoToLibrary(LibraryIndex::toStdString(item.path));
  } else {
    const std::string libraryPath = path;
    openReaderFromCallback(LibraryIndex::toStdString(item.path), [libraryPath] { onGoToLibrary(libraryPath); });
  }
}

void Library::loop() {



  if (controlModalOpen) {
    if (controlModalInput()) return;
    renderPage();
    return;
  }
  if (menuInput()) return;

  if (loading) {
    if (updateRequired) {
      renderPage();
      return;
    }
    loading = false;
    load();
    updateRequired = true;
    return;
  }

  if (refreshing && !LibraryIndexRefresh::isRunning()) {
    refreshing = false;
    load();
    updateRequired = true;
  }

  if (popupBook >= 0) {
    if (popupBook >= static_cast<int>(items.size())) {
      popupBook = -1;
      updateRequired = true;
    } else if (popupInput()) {
      return;
    }
    renderPage();
    return;
  }

  if (sidebarOpen) {
    if (handleSidebarInput()) return;
    renderPage();
    return;
  }

  if (handleSidebarTap()) return;

  const bool horizontalSwipe = mappedInput.wasTouchSwipeLeft() || mappedInput.wasTouchSwipeRight();

  if (!isOpen() && horizontalSwipe) {
    if (stateFilter == StateFilter::Plugin && !activePluginGroup_.empty() && mappedInput.wasTouchSwipeRight()) {
      activePluginGroup_.clear();
      thumb.setPage(0);
      load();
      updateRequired = true;
      return;
    }
    if (stateFilter == StateFilter::Metadata && !metadataGroupKey_.empty() && mappedInput.wasTouchSwipeRight()) {
      metadataGroupKey_.clear();
      thumb.setPage(0);
      load();
      updateRequired = true;
      return;
    }
    if (path != "/") {
      rememberPage();
      onGoToLibrary(parent(path));
    }
    return;
  }

  if (isOpen()) {
    renderPage();
    return;
  }




  if (items.empty() && !LibraryIndex::hasIndex() && stateFilter == StateFilter::None) {
    float tapNx = 0.0f;
    float tapNy = 0.0f;
    if (mappedInput.wasTouchTapInScreen(renderer, tapNx, tapNy)) {
      const int tapX = static_cast<int>(tapNx * renderer.getScreenWidth());
      const int tapY = static_cast<int>(tapNy * renderer.getScreenHeight());
      const ButtonBounds button = buildLibraryButtonBounds(renderer);
      if (tapX >= button.x && tapX < button.x + button.width && tapY >= button.y &&
          tapY < button.y + button.height) {
        refreshing = true;
        LibraryIndexRefresh::start(renderer, this, "Updating...");
        updateRequired = true;
        return;
      }
    }
  }

  if (items.empty() && stateFilter == StateFilter::Metadata && !metadataIndexAvailable_) {
    float tapNx = 0.0f;
    float tapNy = 0.0f;
    if (mappedInput.wasTouchTapInScreen(renderer, tapNx, tapNy)) {
      const int tapX = static_cast<int>(tapNx * renderer.getScreenWidth());
      const int tapY = static_cast<int>(tapNy * renderer.getScreenHeight());
      const ButtonBounds button = metadataGeneratorButtonBounds(renderer);
      if (tapX >= button.x && tapX < button.x + button.width && tapY >= button.y &&
          tapY < button.y + button.height) {
        onGoToMetadataGenerator();
        return;
      }
    }
  }



  if ((listThumbWarmupPending_ || thumbWarmupPending_) && !mappedInput.wasTouchActivity()) {
    listThumbWarmupPending_ = false;
    thumbWarmupPending_ = false;
    updateRequired = true;
    renderPage();
  }

  bool handled = false;
  switch (view) {
    case View::List:
      handled = list.handleInput();
      break;
    case View::Grid:
      handled = grid.handleInput();
      break;
    case View::ListThumb:
      handled = listThumb.handleInput();
      break;
    case View::Thumb:
      handled = thumb.handleInput();
      break;
    case View::Thumb3x2:
      handled = thumb.handleInput();
      break;
  }
  if (handled) {
    if (view == View::ListThumb) {


      listThumbDeferImageDecode_ = true;
      listThumbWarmupPending_ = false;
    }
    if (view == View::Thumb || view == View::Thumb3x2) {



      thumbDeferImageDecode_ = true;
      thumbWarmupPending_ = false;
      thumbTimingPassesRemaining_ = 2;
    }
    updateRequired = true;
    return;
  }
  if (updateRequired) {
    renderPage();
    return;
  }
  if (view == View::Thumb || view == View::Thumb3x2) {
    const char* mode = view == View::Thumb3x2 ? "3x2" : "2x2";
    const unsigned long startedAt = micros();
    if (thumb.loadNext()) {
      updateRequired = true;
      INX_SERIAL.printf("[%lu] [LIBRARY][THUMB-TIMING] mode=%s phase=load-next elapsed=%luus\n", millis(), mode,
                        micros() - startedAt);
    }
  }
  renderPage();
}

void Library::content() {
  if (loading) {
    ScreenComponents::drawThreeToneLoadingIndicator(renderer, renderer.getScreenWidth() / 2,
                                                    renderer.getScreenHeight() / 2);
    return;
  }
  if (items.empty()) {
    const bool needsBuild = stateFilter == StateFilter::None && !LibraryIndex::hasIndex();
    const char* message = needsBuild
                              ? "Build Library"
                              : stateFilter == StateFilter::Plugin
                              ? "No items in this plugin view"
                              : (stateFilter == StateFilter::Metadata && !metadataIndexAvailable_
                                     ? "Generate Metadata in Settings first"
                                     : (stateFilter == StateFilter::Metadata ? "No metadata groups found"
                                                                            : (LibraryIndex::hasIndex()
                                                                                   ? "No books in this folder"
                                                                                   : "Build the library index first")));
    const int font = systemFontId();
    if (needsBuild) {
      constexpr int buttonGap = 28;
      const int lineHeight = renderer.text.getLineHeight(font);
      const int groupHeight = lineHeight * 2 + buttonGap + Button::height;
      const int groupTop = navigation::Menu::height +
                           std::max(12, (renderer.getScreenHeight() - navigation::Menu::height - groupHeight) / 2);
      const int subtitleY = groupTop;
      const char* emptySubtitle = LanguageManager::translateText("Add books to your library");
      const char* emptySubtitleContinuation = LanguageManager::translateText("to get started");
      renderer.text.centered(font, subtitleY, emptySubtitle ? emptySubtitle : "Add books to your library");
      renderer.text.centered(font, subtitleY + lineHeight,
                            emptySubtitleContinuation ? emptySubtitleContinuation : "to get started");
      Button::render(renderer, buildLibraryButtonBounds(renderer), "Build Library", false, font);
    } else {
      const char* translated = LanguageManager::translateText(message);
      const char* shownMessage = translated ? translated : message;
      if (stateFilter == StateFilter::Metadata && !metadataIndexAvailable_) {
        const char* first = LanguageManager::translateText("Generate metadata");
        const char* second = LanguageManager::translateText("in settings first");
        const int lineHeight = renderer.text.getLineHeight(font);
        const int firstY = renderer.getScreenHeight() / 2 - lineHeight;
        renderer.text.centered(font, firstY, first ? first : "Generate metadata");
        renderer.text.centered(font, firstY + lineHeight, second ? second : "in settings first");
        const char* buttonLabel = LanguageManager::translateText("Generate Metadata");
        Button::render(renderer, metadataGeneratorButtonBounds(renderer),
                       buttonLabel ? buttonLabel : "Generate Metadata", false, font);
      } else {
        const int messageY = renderer.getScreenHeight() / 2 - renderer.text.getLineHeight(font) / 2;
        renderer.text.centered(font, messageY, shownMessage);
      }
    }
    return;
  }
  const auto renderThumb = [this](const char* mode) {
    const bool shouldLogTiming = thumbTimingPassesRemaining_ > 0;
    const bool deferred = thumbDeferImageDecode_;
    const unsigned long startedAt = shouldLogTiming ? micros() : 0;
    renderer.setDeferImageDecode(deferred);
    const bool needsDecode = thumb.render();
    renderer.setDeferImageDecode(false);
    if (thumbDeferImageDecode_) {
      thumbDeferImageDecode_ = false;
      thumbWarmupPending_ = needsDecode;
      if (!needsDecode) thumbTimingPassesRemaining_ = 0;
    }
    if (shouldLogTiming) {
      if (thumbTimingPassesRemaining_ > 0) --thumbTimingPassesRemaining_;
      INX_SERIAL.printf("[%lu] [LIBRARY][THUMB-TIMING] mode=%s phase=render page=%d/%d deferred=%d elapsed=%luus\n",
                        millis(), mode, thumb.currentPage() + 1, thumb.totalPages(), deferred ? 1 : 0,
                        micros() - startedAt);
    }
  };
  switch (view) {
    case View::List:
      list.render();
      break;
    case View::Grid:
      grid.render();
      break;
    case View::ListThumb:
      renderer.setDeferImageDecode(listThumbDeferImageDecode_);
      {
        const bool needsDecode = listThumb.render();
        if (listThumbDeferImageDecode_) listThumbWarmupPending_ = needsDecode;
      }
      renderer.setDeferImageDecode(false);
      if (listThumbDeferImageDecode_) {
        listThumbDeferImageDecode_ = false;
      }
      break;
    case View::Thumb:
      renderThumb("2x2");
      break;
    case View::Thumb3x2:
      renderThumb("3x2");
      break;
  }
}

std::vector<std::string> Library::groupCovers(const LibraryIndex::Book& group, const int limit) const {
  std::vector<std::string> covers;
  if (group.type != LibraryIndex::Book::Type::FOLDER || limit <= 0) {
    return covers;
  }

  if (stateFilter == StateFilter::Plugin) {
  const auto booksForGroup = pluginBooksByGroup_.find(LibraryIndex::toStdString(group.path));
    if (booksForGroup == pluginBooksByGroup_.end()) return covers;
    const char* names[] = {"cover.jpg", "cover.png", "thumb.jpg", "thumb.png", "thumb.bmp", "cover.bmp"};
    for (const LibraryIndex::Book& book : booksForGroup->second) {
      const std::string directory = dataPath(LibraryIndex::toStdString(book.path));
      for (const char* name : names) {
        const std::string coverPath = directory + "/" + name;
        if (!SdMan.exists(coverPath.c_str())) continue;
        covers.push_back(coverPath);
        break;
      }
      if (static_cast<int>(covers.size()) >= limit) break;
    }
    return covers;
  }

  if (stateFilter != StateFilter::Metadata ||
      (metadataKind_ != MetadataIndex::Kind::Authors && metadataKind_ != MetadataIndex::Kind::Series &&
       metadataKind_ != MetadataIndex::Kind::Tags)) {
    return covers;
  }
  const auto metadataKey = metadataKeyByGroup_.find(LibraryIndex::toStdString(group.path));
  if (metadataKey == metadataKeyByGroup_.end()) return covers;

  MetadataIndex::Group groupIndex;
  if (!MetadataIndex::findGroup(metadataKind_, metadataKey->second, groupIndex)) return covers;
  std::vector<MetadataIndex::Entry> entries;
  if (!MetadataIndex::loadGroup(metadataKind_, groupIndex, entries, 64)) return covers;

  const char* names[] = {"thumb.jpg", "thumb.png", "thumb.bmp", "cover.jpg", "cover.png", "cover.bmp"};
  for (const MetadataIndex::Entry& entry : entries) {
    const std::string directory = dataPath(entry.path);
    for (const char* name : names) {
      const std::string thumbnailPath = directory + "/" + name;
      if (!SdMan.exists(thumbnailPath.c_str())) continue;
      covers.push_back(thumbnailPath);
      break;
    }
    if (static_cast<int>(covers.size()) >= limit) break;
  }
  return covers;
}

void Library::title() const {
  const int hamburgerX = renderer.getScreenWidth() - UiLayout::PAGE_INSET - navigation::Menu::iconSize;
  renderer.bitmap.iconScaled(Hamburger, hamburgerX, navigation::Menu::headerContentTop,
                             40, 40, navigation::Menu::iconSize, navigation::Menu::iconSize);

  const char* seriesLabel = LanguageManager::translateText("Series");
  const char* heading = "Library";
  switch (stateFilter) {
    case StateFilter::Favorites:
      heading = "Favorites";
      break;
    case StateFilter::Reading:
      heading = "Reading";
      break;
    case StateFilter::Finished:
      heading = "Finished";
      break;
    case StateFilter::Metadata:
      heading = metadataKind_ == MetadataIndex::Kind::Authors
                    ? "Authors"
                    : (metadataKind_ == MetadataIndex::Kind::Tags ? "Tags" : seriesLabel);
      break;
    case StateFilter::Plugin:
      heading = pluginMenu_.label.empty() ? "Library" : pluginMenu_.label.c_str();
      break;
    case StateFilter::Audio:
      heading = "Audiobooks";
      break;
    case StateFilter::None:
      if (allBooksMode) heading = "All books";
      break;
  }

#if defined(FREEINK_DEVICE_METALIO_EINK4_PLUS) && FREEINK_DEVICE_METALIO_EINK4_PLUS

  const int font = systemFontIdForPointSize(20);
#else
  const int font = systemFontIdForPointSize(16);
#endif
  const int textY = navigation::Menu::headerContentTop +
                    (navigation::Menu::iconSize - renderer.text.getLineHeight(font)) / 2;
  const int textX = navigation::Menu::leftMargin;
  const int maxTextWidth = std::max(8, headerStatusLeft() - 20 - textX);
  const char* translatedHeading = LanguageManager::translateText(heading);
  const std::string shown = renderer.text.truncate(font, translatedHeading ? translatedHeading : "", maxTextWidth,
                                                   EpdFontFamily::BOLD);
  renderer.text.render(font, textX, textY, shown.c_str(), true, EpdFontFamily::BOLD);
}

void Library::select(const int index, const bool longPress) {
  if (index < 0 || index >= static_cast<int>(items.size())) return;
  if (longPress && (items[static_cast<size_t>(index)].type == LibraryIndex::Book::Type::BOOK ||
                    isDeletableFolder(items[static_cast<size_t>(index)]))) {
    popupBook = index;
    folderDeleteConfirm = false;
    sortOpen = false;
    filterOpen = false;
    updateRequired = true;
    return;
  }
  open(index);
}

void Library::popup() const {
  const LibraryIndex::Book& book = items[static_cast<size_t>(popupBook)];
  if (folderDeleteConfirm) {
    const PopUpBounds box = PopUp::bounds(renderer, 1, 0, kLibraryPopupRowHeight);
    PopUp::background(renderer, box);
    PopUp::title(renderer, box, "Delete " + LibraryIndex::toStdString(book.title) + "?");

    const int actionY = box.y + box.header;
    const int halfWidth = box.width / 2;
    const int font = systemFontId();
    const int textY = actionY + (box.row - renderer.text.getLineHeight(font)) / 2;
    const int yesWidth = renderer.text.getWidth(font, "Yes");
    const int noWidth = renderer.text.getWidth(font, "No");
    renderer.text.render(font, box.x + (halfWidth - yesWidth) / 2, textY, "Yes", true);
    renderer.text.render(font, box.x + halfWidth + (box.width - halfWidth - noWidth) / 2, textY, "No", true);
    renderer.line.render(box.x + halfWidth, actionY, box.x + halfWidth, actionY + box.row, true,
                         LineRender::Style::Dotted);
    PopUp::border(renderer, box);
    return;
  }

  const bool folder = book.type == LibraryIndex::Book::Type::FOLDER;
  const std::vector<std::string> actions = folder
                                             ? std::vector<std::string>{"Delete"}
                                             : std::vector<std::string>{
                                                   LanguageManager::translateText("View details"),
                                                   isFavorite(book) ? "Remove favorite" : "Mark as favorite",
                                                   "Mark as completed",
                                                   "Delete Book", "Reset"};
  const PopUpBounds box = PopUp::bounds(renderer, static_cast<int>(actions.size()), 0, kLibraryPopupRowHeight);
  PopUp::background(renderer, box);
  PopUp::title(renderer, box, book.title.empty() ? "Book" : LibraryIndex::toStdString(book.title));
  PopUp::list(renderer, box, actions, -1, 0);
  PopUp::border(renderer, box);
}

bool Library::popupInput() {
  if (mappedInput.wasPressed(MappedInputManager::Button::Back) ||
      (mappedInput.hasTouch() && mappedInput.wasTouchSwipeUp())) {
    popupBook = -1;
    folderDeleteConfirm = false;
    updateRequired = true;
    return true;
  }
  if (!mappedInput.hasTouch()) return false;

  float tapX = 0.0f;
  float tapY = 0.0f;
  if (!mappedInput.wasTouchTapInScreen(renderer, tapX, tapY)) return false;

  const LibraryIndex::Book book = items[static_cast<size_t>(popupBook)];
  if (folderDeleteConfirm) {
    const PopUpBounds box = PopUp::bounds(renderer, 1, 0, kLibraryPopupRowHeight);
    const int x = static_cast<int>(tapX * renderer.getScreenWidth());
    const int y = static_cast<int>(tapY * renderer.getScreenHeight());
    if (x < box.x || x >= box.x + box.width || y < box.y || y >= box.y + box.height) {
      popupBook = -1;
      folderDeleteConfirm = false;
      updateRequired = true;
      return true;
    }
    if (y < box.y + box.header) return true;
    const int actionY = box.y + box.header;
    if (y >= actionY && y < actionY + box.row) {
      if (x < box.x + box.width / 2) {
        eraseFolder(book);
      } else {
        popupBook = -1;
        folderDeleteConfirm = false;
        updateRequired = true;
      }
    }
    return true;
  }

  const bool folder = book.type == LibraryIndex::Book::Type::FOLDER;
  const int actionCount = folder ? 1 : 5;
  const PopUpBounds box = PopUp::bounds(renderer, actionCount, 0, kLibraryPopupRowHeight);
  const int x = static_cast<int>(tapX * renderer.getScreenWidth());
  const int y = static_cast<int>(tapY * renderer.getScreenHeight());
  if (x < box.x || x >= box.x + box.width || y < box.y || y >= box.y + box.height) {
    popupBook = -1;
    folderDeleteConfirm = false;
    updateRequired = true;
    return true;
  }

  const int action = (y - box.y - box.header) / box.row;
  if (action < 0 || action >= actionCount) return true;
  if (folder) {
    if (action == 0) {
      folderDeleteConfirm = true;
      updateRequired = true;
    }
    return true;
  }
  if (action == 0) {
    const std::string libraryPath = path;
    popupBook = -1;
    folderDeleteConfirm = false;
    updateRequired = true;
    const std::string bookPath = LibraryIndex::toStdString(book.path);
    openBookDetails(bookPath, dataPath(bookPath), libraryPath);
  } else if (action == 1) {
    markFavorite(book);
  } else if (action == 2) {
    markCompleted(book);
  } else if (action == 3) {
    erase(book);
  } else {
    reset(book);
  }
  return true;
}

bool Library::isFavorite(const LibraryIndex::Book& book) const {
  return book.type == LibraryIndex::Book::Type::BOOK &&
         favorites.find(LibraryIndex::toStdString(book.path)) != favorites.end();
}

void Library::markFavorite(const LibraryIndex::Book& book) {
  const bool wasFavorite = isFavorite(book);
  const std::string bookPath = LibraryIndex::toStdString(book.path);
  BOOK_STATE.toggleFavorite(bookPath, LibraryIndex::toStdString(book.title));
  if (wasFavorite) {
    favorites.erase(bookPath);
  } else {
    favorites.insert(bookPath);
  }
  popupBook = -1;
  updateRequired = true;
}

void Library::markCompleted(const LibraryIndex::Book& book) {
  const std::string bookPath = LibraryIndex::toStdString(book.path);
  BOOK_STATE.setFinished(bookPath, true, LibraryIndex::toStdString(book.title));
  RECENT_BOOKS.updateProgress(bookPath, 1.0f);
  popupBook = -1;
  load();
  updateRequired = true;
}

void Library::reset(const LibraryIndex::Book& book) {
  int removed = 0;
  {
    SdIoMutex::Lock lock;
    removeTree(dataPath(LibraryIndex::toStdString(book.path)), removed);
  }
  const std::string bookPath = LibraryIndex::toStdString(book.path);
  RECENT_BOOKS.removeBook(bookPath);
  BOOK_STATE.setReading(bookPath, false);
  BOOK_STATE.setFinished(bookPath, false);
  if (APP_STATE.lastRead == bookPath) {
    APP_STATE.lastRead.clear();
    APP_STATE.saveToFile();
  }
  EpubNotesIndex::invalidate();
  popupBook = -1;
  load();
  updateRequired = true;
}

void Library::erase(const LibraryIndex::Book& book) {
  bool deleted = false;
  {
    SdIoMutex::Lock lock;
    const std::string bookPath = LibraryIndex::toStdString(book.path);
    deleted = !SdMan.exists(bookPath.c_str()) || SdMan.remove(bookPath.c_str());
  }
  if (!deleted) {
    popupBook = -1;
    updateRequired = true;
    return;
  }

  reset(book);
  const std::string bookPath = LibraryIndex::toStdString(book.path);
  BOOK_STATE.removeBook(bookPath);
  RECENT_BOOKS.removeBook(bookPath);
  favorites.erase(bookPath);

  items.erase(std::remove_if(items.begin(), items.end(), [&bookPath](const LibraryIndex::Book& item) {
                return LibraryIndex::toStdString(item.path) == bookPath;
              }),
              items.end());
  books.erase(std::remove_if(books.begin(), books.end(), [&bookPath](const LibraryIndex::Book& item) {
                return LibraryIndex::toStdString(item.path) == bookPath;
              }),
              books.end());
  resetViews();
  restorePage();
  if (view == View::Thumb || view == View::Thumb3x2) thumb.load();
  refreshing = true;
  LibraryIndexRefresh::start(renderer, this);
  updateRequired = true;
}

void Library::eraseFolder(const LibraryIndex::Book& folder) {
  if (!isDeletableFolder(folder)) {
    popupBook = -1;
    folderDeleteConfirm = false;
    updateRequired = true;
    return;
  }

  bool deleted = false;
  int removed = 0;
  const std::string folderPath = LibraryIndex::toStdString(folder.path);
  {
    SdIoMutex::Lock lock;
    deleted = removeTree(folderPath, removed);
  }
  if (!deleted) {
    popupBook = -1;
    folderDeleteConfirm = false;
    updateRequired = true;
    return;
  }

  const std::string prefix = folderPath + "/";
  for (const LibraryIndex::Book& item : books) {
    if (item.type != LibraryIndex::Book::Type::BOOK ||
        LibraryIndex::toStdString(item.path).compare(0, prefix.size(), prefix) != 0) {
      continue;
    }
    const std::string itemPath = LibraryIndex::toStdString(item.path);
    BOOK_STATE.removeBook(itemPath);
    RECENT_BOOKS.removeBook(itemPath);
    favorites.erase(itemPath);
  }
  EpubNotesIndex::invalidate();
  for (int viewIndex = static_cast<int>(View::List); viewIndex <= static_cast<int>(View::Thumb3x2); ++viewIndex) {
    gLibraryPage.erase(folderPath + "|view=" + std::to_string(viewIndex));
  }
  items.erase(std::remove_if(items.begin(), items.end(), [&folderPath](const LibraryIndex::Book& item) {
                return LibraryIndex::toStdString(item.path) == folderPath;
              }),
              items.end());
  books.erase(std::remove_if(books.begin(), books.end(), [&prefix](const LibraryIndex::Book& item) {
                return LibraryIndex::toStdString(item.path).compare(0, prefix.size(), prefix) == 0;
              }),
              books.end());

  popupBook = -1;
  folderDeleteConfirm = false;
  resetViews();
  restorePage();
  if (view == View::Thumb || view == View::Thumb3x2) thumb.load();
  refreshing = true;
  LibraryIndexRefresh::start(renderer, this);
  updateRequired = true;
}

void Library::search() {
  const std::string libraryPath = path;
  openSearchFromCallback([libraryPath] { onGoToLibrary(libraryPath); });
}

void Library::refresh() {
  if (LibraryIndexRefresh::isRunning()) return;
  refreshing = true;
  LibraryIndexRefresh::start(renderer, this);
}

int Library::miniMenuX() const {
  if (SETTINGS.hiddenMenu != 0) {
    constexpr int bottomBarButtonCount = 3;
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
    return std::max(0, renderer.getScreenWidth() - bottomButtonSize * bottomBarButtonCount);
#else
    constexpr int bottomBarRightMargin = UiLayout::PAGE_INSET;
    return std::max(0, renderer.getScreenWidth() - bottomBarRightMargin - buttonSize * bottomBarButtonCount);
#endif
  }
  return std::max(0, renderer.getScreenWidth() - buttonSize);
}

int Library::miniMenuY() const {
  if (SETTINGS.hiddenMenu != 0) {
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
    return renderer.getScreenHeight() - bottomBarHeight;
#else
    return renderer.getScreenHeight() - bottomBarHeight;
#endif
  }
  return (renderer.getScreenHeight() - (buttonSize * 2 + buttonGap)) / 2;
}

void Library::center() const {
  const int x = miniMenuX();
  const int y = miniMenuY();
  const int screenWidth = renderer.getScreenWidth();
  const bool bottomBar = SETTINGS.hiddenMenu != 0;
  const int bottomBarButtonCount = 3;
  const int bottomBarWidth = bottomButtonSize * bottomBarButtonCount;
  const int bottomBarCellWidth = bottomBarWidth / bottomBarButtonCount;
  const int containerWidth = bottomBar ? bottomBarWidth : buttonSize;
  const int containerHeight = bottomBar ? bottomBarHeight : buttonSize * 2 + buttonGap;
  if (bottomBar) {



    ScreenComponents::drawWhiteOverlay(renderer, y);
  }


  if (!bottomBar) {
    constexpr int circleRadius = 31;
    constexpr int circleGap = 20;
    constexpr int controlIconSize = 30;
    const int searchCenterX = screenWidth - navigation::Menu::leftMargin - navigation::Menu::iconSize / 2;
    const int searchCenterY = renderer.getScreenHeight() - navigation::Menu::bottomPadding -
                              navigation::Menu::searchCircleSize / 2 + 5;
    const int searchRadius = navigation::Menu::searchCircleSize / 2;
    const int refreshCenterY = searchCenterY - searchRadius - circleRadius - circleGap;
    const int caretCenterY = refreshCenterY - circleRadius * 2 - circleGap;
    const auto drawCircleOutline = [&](const int centerX, const int centerY) {
      for (int dy = -circleRadius; dy <= circleRadius; ++dy) {
        for (int dx = -circleRadius; dx <= circleRadius; ++dx) {
          const int distance = dx * dx + dy * dy;
          if (distance <= circleRadius * circleRadius && distance > (circleRadius - 2) * (circleRadius - 2)) {
            renderer.drawPixel(centerX + dx, centerY + dy, true);
          }
        }
      }
    };

    if (!audioFiltersHidden()) {
      renderer.circle.render(searchCenterX, caretCenterY, circleRadius, true);
      renderer.circle.render(searchCenterX, caretCenterY, circleRadius - 2, false);
      renderer.icon.render(LibraryFilterRight, searchCenterX - kCaretIconSize / 2,
                           caretCenterY - kCaretIconSize / 2, kCaretSourceWidth, kCaretSourceHeight,
                           IconRender::Orientation::Rotate180, true);
      drawCircleOutline(searchCenterX, caretCenterY);
    }

    renderer.circle.render(searchCenterX, refreshCenterY, circleRadius, true);
    renderer.circle.render(searchCenterX, refreshCenterY, circleRadius - 2, false);
    renderer.bitmap.iconScaled(Refresh, searchCenterX - kRefreshIconSize / 2,
                               refreshCenterY - kRefreshIconSize / 2, 40, 40,
                               kRefreshIconSize, kRefreshIconSize, BitmapRender::Orientation::None, false);
    drawCircleOutline(searchCenterX, refreshCenterY);
  } else {
    constexpr LineRender::Style borderStyle = LineRender::Style::Dotted;
    renderer.line.render(x + bottomBarCellWidth, y, x + bottomBarCellWidth, y + containerHeight, true, borderStyle);
    renderer.line.render(x + bottomBarCellWidth * 2, y, x + bottomBarCellWidth * 2, y + containerHeight, true,
                         borderStyle);
    renderer.line.render(x, y + containerHeight - 1, x + containerWidth, y + containerHeight - 1, true,
                         borderStyle);
    renderer.line.render(0, y, screenWidth - 1, y, true, borderStyle);

    int currentPage = 0;
    int totalPages = 1;
    switch (view) {
      case View::List:
        currentPage = list.currentPage();
        totalPages = list.totalPages();
        break;
      case View::Grid:
        currentPage = grid.currentPage();
        totalPages = grid.totalPages();
        break;
      case View::ListThumb:
        currentPage = listThumb.currentPage();
        totalPages = listThumb.totalPages();
        break;
      case View::Thumb:
        currentPage = thumb.currentPage();
        totalPages = thumb.totalPages();
        break;
      case View::Thumb3x2:
        currentPage = thumb.currentPage();
        totalPages = thumb.totalPages();
        break;
    }
    currentPage = std::max(0, std::min(currentPage, totalPages - 1));
    const std::string pagination = std::to_string(currentPage + 1) + " - " + std::to_string(totalPages);
    const int paginationFont = systemFontId();
    renderer.text.render(paginationFont, UiLayout::PAGE_INSET,
                         y + (containerHeight - renderer.text.getLineHeight(paginationFont)) / 2,
                         pagination.c_str(), true, EpdFontFamily::REGULAR);
  }
  if (bottomBar) {
    if (!audioFiltersHidden()) {
      const int caretX = x + (bottomBarCellWidth - kCaretIconSize) / 2;
      const int caretY = y + (containerHeight - kCaretIconSize) / 2;
      renderer.bitmap.iconScaled(LibraryFilterRight, caretX, caretY, kCaretSourceWidth, kCaretSourceHeight,
                                 kCaretIconSize, kCaretIconSize, BitmapRender::Orientation::Rotate270CW);
    }
    renderer.bitmap.iconScaled(Search, x + bottomBarCellWidth + (bottomBarCellWidth - kRefreshIconSize) / 2,
                               y + (containerHeight - kRefreshIconSize) / 2, 40, 40,
                               kRefreshIconSize, kRefreshIconSize);
    const int refreshX = x + bottomBarCellWidth * 2 + (bottomBarCellWidth - kRefreshIconSize) / 2;
    const int refreshY = y + (containerHeight - kRefreshIconSize) / 2;
    renderer.bitmap.iconScaled(Refresh, refreshX, refreshY, 40, 40, kRefreshIconSize, kRefreshIconSize);
  }
}

bool Library::handleSidebarTap() {
  if (!mappedInput.hasTouch()) return false;

  float tapNx = 0.0f;
  float tapNy = 0.0f;
  if (!mappedInput.wasTouchTapInScreen(renderer, tapNx, tapNy)) return false;

  const int tapX = static_cast<int>(tapNx * renderer.getScreenWidth());
  const int tapY = static_cast<int>(tapNy * renderer.getScreenHeight());
  if (libraryHamburgerHit(renderer, tapX, tapY)) {
    storeOverlayFrame();
    sidebarOpen = true;
    sidebarScrollOffset_ = 0;
    updateRequired = true;
    renderPage();
    return true;
  }

  mappedInput.restoreTouchTapInScreen(renderer, tapNx, tapNy);
  return false;
}

bool Library::handleSidebarInput() {
  if (mappedInput.wasPressed(MappedInputManager::Button::Back) || mappedInput.wasTouchSwipeLeft()) {
    restoreOverlayFrameOnClose();
    sidebarOpen = false;
    updateRequired = true;
    return true;
  }
  PluginManager::LibraryMenuLink pluginMenu;
  const bool hasPluginMenu = PluginManager::findLibraryMenuPlugin(pluginMenu);
  const size_t sidebarItemCount = hasPluginMenu ? (audioLibrarySupported() ? 10 : 9)
                                                : (audioLibrarySupported() ? 9 : 8);
  if (mappedInput.hasTouch() && (mappedInput.wasTouchSwipeUp() || mappedInput.wasTouchSwipeDown())) {
    const int maxOffset = std::max(0, static_cast<int>(sidebarItemCount) - Sidebar::visibleRows(renderer));
    const int step = std::max(1, Sidebar::visibleRows(renderer) - 1);
    const int nextOffset = std::max(0, std::min(maxOffset, sidebarScrollOffset_ +
        (mappedInput.wasTouchSwipeUp() ? step : -step)));
    if (nextOffset != sidebarScrollOffset_) {
      sidebarScrollOffset_ = nextOffset;
      updateRequired = true;
    }
    return true;
  }
  if (!mappedInput.hasTouch()) return false;

  float tapNx = 0.0f;
  float tapNy = 0.0f;
  if (!mappedInput.wasTouchTapInScreen(renderer, tapNx, tapNy)) return false;

  const int tapX = static_cast<int>(tapNx * renderer.getScreenWidth());
  const int tapY = static_cast<int>(tapNy * renderer.getScreenHeight());
  const int drawerWidth = Sidebar::width(renderer);
  const int drawerLeft = renderer.getScreenWidth() - drawerWidth;
  if (Sidebar::closeHitTest(renderer, tapX, tapY, true)) {
    restoreOverlayFrameOnClose();
    sidebarOpen = false;
    updateRequired = true;
    return true;
  }
  if (tapX < drawerLeft) {
    restoreOverlayFrameOnClose();
    sidebarOpen = false;
    updateRequired = true;
    return true;
  }

  const int item = Sidebar::hitTest(renderer, tapX, tapY, sidebarItemCount, sidebarScrollOffset_, true);
  if (audioLibrarySupported() && item == 2) {
    discardOverlayFrame();
    stateFilter = StateFilter::Audio;
    SETTINGS.libraryViewMode = SystemSetting::LIBRARY_VIEW_AUDIO;
    SETTINGS.saveToFile();
    pluginMode_ = false;
    metadataGroupKey_.clear();
    allBooksMode = false;
    sortOpen = false;
    filterOpen = false;
    popupBook = -1;
    thumb.setPage(0);
    sidebarOpen = false;
    load();
    updateRequired = true;
  } else
  if (item == 0 || item == 1) {
    discardOverlayFrame();
    stateFilter = StateFilter::None;
    pluginMode_ = false;
    metadataGroupKey_.clear();
    const bool showAllBooks = item == 0;
    SETTINGS.libraryViewMode = showAllBooks ? SystemSetting::LIBRARY_VIEW_BOOKS
                                           : SystemSetting::LIBRARY_VIEW_FOLDERS;
    SETTINGS.saveToFile();
    sidebarOpen = false;
    if (path != "/") {
      rememberPage();
      onGoToLibrary("/");
      return true;
    } else {
      allBooksMode = showAllBooks;
      sortOpen = false;
      filterOpen = false;
      popupBook = -1;
      thumb.setPage(0);
      load();
    }
    updateRequired = true;
  } else if (item >= (audioLibrarySupported() ? 3 : 2) &&
             item <= (audioLibrarySupported() ? 5 : 4)) {
    discardOverlayFrame();
    const int offset = item - (audioLibrarySupported() ? 3 : 2);
    stateFilter = offset == 0 ? StateFilter::Favorites
                              : (offset == 1 ? StateFilter::Reading : StateFilter::Finished);
    SETTINGS.libraryViewMode = offset == 0 ? SystemSetting::LIBRARY_VIEW_FAVORITES
                                           : (offset == 1 ? SystemSetting::LIBRARY_VIEW_READING
                                                          : SystemSetting::LIBRARY_VIEW_FINISHED);
    SETTINGS.saveToFile();
    pluginMode_ = false;
    metadataGroupKey_.clear();
    allBooksMode = false;
    sortOpen = false;
    filterOpen = false;
    popupBook = -1;
    thumb.setPage(0);
    sidebarOpen = false;
    load();
    updateRequired = true;
  } else if (item >= (audioLibrarySupported() ? 6 : 5) &&
             item <= (audioLibrarySupported() ? 8 : 7)) {
    discardOverlayFrame();
    const int offset = item - (audioLibrarySupported() ? 6 : 5);
    metadataKind_ = offset == 0 ? MetadataIndex::Kind::Authors
                                : (offset == 1 ? MetadataIndex::Kind::Tags : MetadataIndex::Kind::Series);
    SETTINGS.libraryViewMode = offset == 0 ? SystemSetting::LIBRARY_VIEW_AUTHORS
                                           : (offset == 1 ? SystemSetting::LIBRARY_VIEW_TAGS
                                                          : SystemSetting::LIBRARY_VIEW_SERIES);
    SETTINGS.saveToFile();
    metadataGroupKey_.clear();
    metadataIndexAvailable_ = false;
    stateFilter = StateFilter::Metadata;
    resetFilterSelections();
    filterCategory_ = FilterCategory::Categories;
    filterMetadataGroups_.clear();
    filterMetadataIndexAvailable_ = false;
    filterScrollOffset_ = 0;
    pluginMode_ = false;
    allBooksMode = false;
    sortOpen = false;
    filterOpen = false;
    popupBook = -1;
    thumb.setPage(0);
    sidebarOpen = false;
    sidebarScrollOffset_ = 0;
    load();
    updateRequired = true;
  } else if (hasPluginMenu && item == (audioLibrarySupported() ? 9 : 8)) {
    discardOverlayFrame();
    pluginMenu_ = pluginMenu;
    pluginMode_ = true;
    stateFilter = StateFilter::Plugin;
    SETTINGS.libraryViewMode = SystemSetting::LIBRARY_VIEW_PLUGIN;
    SETTINGS.saveToFile();
    path = "/";
    activePluginGroup_.clear();
    allBooksMode = false;
    sortOpen = false;
    filterOpen = false;
    popupBook = -1;
    thumb.setPage(0);
    sidebarOpen = false;
    sidebarScrollOffset_ = 0;
    load();
    updateRequired = true;
  }
  return true;
}

void Library::drawSidebar() const {
  PluginManager::LibraryMenuLink pluginMenu;
  const bool hasPluginMenu = PluginManager::findLibraryMenuPlugin(pluginMenu);
  const char* seriesLabel = LanguageManager::translateText("Series");
  const char* labels[11] = {"All books", "Folders", nullptr, "Favorites", "Reading", "Finished",
                            "Authors", "Tags", seriesLabel, nullptr, nullptr};
  if (audioLibrarySupported()) {
    labels[2] = "Audiobooks";
  } else {
    labels[2] = labels[3];
    labels[3] = labels[4];
    labels[4] = labels[5];
    labels[5] = labels[6];
    labels[6] = labels[7];
    labels[7] = labels[8];
  }
  const size_t baseCount = audioLibrarySupported() ? 9 : 8;
  const size_t pluginIndex = baseCount;
  if (hasPluginMenu) labels[pluginIndex] = pluginMenu.label.c_str();
  Sidebar::renderFrame(renderer, "View", true);
  Sidebar::renderTextList(renderer, labels, hasPluginMenu ? baseCount + 1 : baseCount, sidebarScrollOffset_, true);
}

navigation::Menu::Action Library::centerTap(const int tapX, const int tapY) const {
  const int x = miniMenuX();
  const int y = miniMenuY();
  const int touchPadding = refreshTouchPadding;
  if (SETTINGS.hiddenMenu != 0) {
    const int buttonWidth = bottomButtonSize;
    if (tapY >= y - touchPadding && tapY < y + bottomBarHeight + touchPadding) {
      if (tapX >= x - touchPadding && tapX < x + buttonWidth + touchPadding) {
        return audioFiltersHidden() ? navigation::Menu::Action::None : navigation::Menu::Action::Filter;
      }
      if (tapX >= x + buttonWidth - touchPadding && tapX < x + buttonWidth * 2 + touchPadding) {
        return navigation::Menu::Action::Search;
      }
      if (tapX >= x + buttonWidth * 2 - touchPadding && tapX < x + buttonWidth * 3 + touchPadding) {
        return navigation::Menu::Action::Refresh;
      }
    }
    return navigation::Menu::Action::None;
  }
  constexpr int circleRadius = 31;
  constexpr int circleGap = 20;
  const int searchCenterX = renderer.getScreenWidth() - navigation::Menu::leftMargin - navigation::Menu::iconSize / 2;
  const int searchCenterY = renderer.getScreenHeight() - navigation::Menu::bottomPadding -
                            navigation::Menu::searchCircleSize / 2 + 5;
  const int searchRadius = navigation::Menu::searchCircleSize / 2;
  const int refreshCenterY = searchCenterY - searchRadius - circleRadius - circleGap;
  const int caretCenterY = refreshCenterY - circleRadius * 2 - circleGap;
  const int hitRadius = circleRadius + touchPadding;
  const auto circleHit = [&](const int centerY) {
    const int dx = tapX - searchCenterX;
    const int dy = tapY - centerY;
    return dx * dx + dy * dy <= hitRadius * hitRadius;
  };
  if (circleHit(caretCenterY)) {
    return audioFiltersHidden() ? navigation::Menu::Action::None : navigation::Menu::Action::Filter;
  }
  if (circleHit(refreshCenterY)) {
    return navigation::Menu::Action::Refresh;
  }
  return navigation::Menu::Action::None;
}

bool Library::audioFiltersHidden() const {
#if defined(FREEINK_DEVICE_METALIO_EINK4_PLUS) && FREEINK_DEVICE_METALIO_EINK4_PLUS
  return false;
#else
  return stateFilter == StateFilter::Audio;
#endif
}

bool Library::menuAction(const navigation::Menu::Action action) {
  if (action == navigation::Menu::Action::View || action == navigation::Menu::Action::Sort ||
      action == navigation::Menu::Action::Filter) {
    if (action == navigation::Menu::Action::Filter && audioFiltersHidden()) return true;


    storeOverlayFrame();
    controlModalOpen = true;
    controlTab = action == navigation::Menu::Action::View
                     ? ControlTab::View
                     : (action == navigation::Menu::Action::Sort ? ControlTab::Sort : ControlTab::Filter);
    if (controlTab == ControlTab::Sort) {
      const int maxScroll = std::max(0, sortCount() - kSortVisibleRows);
      sortScrollOffset_ = std::min(maxScroll, std::max(0, sortIndex() - kSortVisibleRows + 1));
    }
    sortOpen = false;
    filterOpen = false;
    if (controlTab == ControlTab::Filter) openFilterCategory(FilterCategory::Categories);
    updateRequired = true;
    return true;
  }
  return false;
}

void Library::closeControlModal() {
  if (!controlModalOpen) return;
  controlModalOpen = false;
  restoreOverlayFrameOnClose();
  updateRequired = true;
}

void Library::menu() {
  UiPage::menu();
  if (controlModalOpen) controlModal();
  if (popupBook >= 0 && popupBook < static_cast<int>(items.size())) popup();
  if (sidebarOpen) drawSidebar();
}

void Library::controlModal() const {
  const ControlModalLayout modal = controlModalLayout(renderer);
  ScreenComponents::drawWhiteOverlay(renderer, modal.y);
  renderer.rectangle.fill(modal.x, modal.y, modal.width, modal.height, false);
  const int tabDividerY = modal.tabY + modal.tabHeight;
  renderer.rectangle.fill(modal.x, tabDividerY, modal.width, 1,
                          static_cast<int>(GfxRenderer::FillTone::Gray), false);
  const uint8_t* sortIcon = sort == Sort::TitleZA || sort == Sort::FolderZA || sort == Sort::AuthorZA ||
                                     sort == Sort::RatingHighLow
                                 ? SortDesc
                                 : SortAsc;
  const int tabCount = audioFiltersHidden() ? 2 : 3;
  renderControlTab(renderer, modal, 0, tabCount, "View", viewIcon(), controlTab == ControlTab::View);
  renderControlTab(renderer, modal, 1, tabCount, "Sort", sortIcon, controlTab == ControlTab::Sort);
  if (!audioFiltersHidden()) {
    renderControlTab(renderer, modal, 2, tabCount, "Filter", Filter, controlTab == ControlTab::Filter);
  }

  switch (controlTab) {
    case ControlTab::View:
      viewDropdown();
      break;
    case ControlTab::Sort:
      sortDropdown();
      break;
    case ControlTab::Filter:
      filterPopup();
      break;
  }
  renderer.rectangle.render(modal.x, modal.y, modal.width, modal.height, true);
}

bool Library::controlModalInput() {
  if (mappedInput.wasPressed(MappedInputManager::Button::Back)) {
    if (controlTab == ControlTab::Filter && filterCategory_ != FilterCategory::Categories) {
      openFilterCategory(FilterCategory::Categories);
    } else {
      closeControlModal();
    }
    updateRequired = true;
    return true;
  }

  const ControlModalLayout modal = controlModalLayout(renderer);
  if (mappedInput.hasTouch()) {
    float swipeNx = 0.0f;
    float swipeNy = 0.0f;
    const bool swipeUp = mappedInput.wasTouchSwipeUpInScreen(renderer, swipeNx, swipeNy);
    const bool swipeDown = !swipeUp && mappedInput.wasTouchSwipeDownInScreen(renderer, swipeNx, swipeNy);
    if (swipeUp || swipeDown) {
      const int startX = static_cast<int>(swipeNx * renderer.getScreenWidth());
      const int startY = static_cast<int>(swipeNy * renderer.getScreenHeight());
      const bool insideModal = startX >= modal.x && startX < modal.x + modal.width && startY >= modal.y &&
                               startY < modal.y + modal.height;
      if (controlTab == ControlTab::Filter && insideModal) {
        const FilterDrawerLayout drawer = filterDrawerLayout(renderer, filterRowCount());
        const int maxScroll = std::max(0, filterRowCount() - drawer.visibleRows);
        const int scrollStep = std::max(1, drawer.visibleRows - 1);
        if (startX >= drawer.x && startX < drawer.x + drawer.width && startY >= drawer.y &&
            startY < drawer.y + drawer.height) {
          if (swipeUp) {
            filterScrollOffset_ = std::min(maxScroll, filterScrollOffset_ + scrollStep);
          } else if (filterScrollOffset_ > 0) {
            filterScrollOffset_ = std::max(0, filterScrollOffset_ - scrollStep);
          } else if (filterCategory_ != FilterCategory::Categories) {
            openFilterCategory(FilterCategory::Categories);
          }
        } else if (swipeDown) {
          closeControlModal();
        }
      } else if (controlTab == ControlTab::Sort && insideModal) {
        const int maxScroll = std::max(0, sortCount() - kSortVisibleRows);
        const int scrollStep = std::max(1, kSortVisibleRows - 1);
        if (swipeUp) {
          sortScrollOffset_ = std::min(maxScroll, sortScrollOffset_ + scrollStep);
        } else if (sortScrollOffset_ > 0) {
          sortScrollOffset_ = std::max(0, sortScrollOffset_ - scrollStep);
        } else {
          closeControlModal();
        }
      } else if (swipeDown) {
        closeControlModal();
      }
      updateRequired = true;
      return true;
    }

    float tapNx = 0.0f;
    float tapNy = 0.0f;
    if (mappedInput.wasTouchTapInScreen(renderer, tapNx, tapNy)) {
      const int tapX = static_cast<int>(tapNx * renderer.getScreenWidth());
      const int tapY = static_cast<int>(tapNy * renderer.getScreenHeight());
      if (tapX < modal.x || tapX >= modal.x + modal.width || tapY < modal.y || tapY >= modal.y + modal.height) {
        closeControlModal();
        return true;
      }
      if (tapY >= modal.tabY && tapY < modal.tabY + modal.tabHeight) {
        const int tabCount = audioFiltersHidden() ? 2 : 3;
        const int tab = std::min(tabCount - 1, std::max(0, (tapX - modal.x) * tabCount / modal.width));
        controlTab = tab == 0 ? ControlTab::View : (tab == 1 ? ControlTab::Sort : ControlTab::Filter);
        if (controlTab == ControlTab::Sort) {
          const int maxScroll = std::max(0, sortCount() - kSortVisibleRows);
          sortScrollOffset_ = std::min(maxScroll, std::max(0, sortIndex() - kSortVisibleRows + 1));
        }
        if (controlTab == ControlTab::Filter) openFilterCategory(FilterCategory::Categories);
        updateRequired = true;
        return true;
      }

      if (controlTab == ControlTab::View) {
        const int rowHeight = controlListItemHeight(renderer);
        const int listY = modal.contentY;
        const int listX = modal.x;
        const int listWidth = modal.width;
        if (tapX >= listX && tapX < listX + listWidth && tapY >= listY && tapY < listY + 5 * rowHeight) {
          applyView((tapY - listY) / rowHeight);
        }
        return true;
      }
      if (controlTab == ControlTab::Sort) {
        handleSortTap(tapX, tapY);
        return true;
      }
      handleFilterTap(tapX, tapY);
      return true;
    }
  }
  return false;
}

int Library::sortCount() const { return 8; }

int Library::sortIndex() const { return static_cast<int>(sort); }

const uint8_t* Library::viewIcon() const {
  switch (view) {
    case View::List:
      return LibraryViewList;
    case View::Grid:
      return LibraryViewGrid;
    case View::Thumb:
      return LibraryViewThumb;
      case View::Thumb3x2:
      return LibraryViewThumb;
    case View::ListThumb:
      return LibraryViewList;
    default:
      return LibraryViewGrid;
  }
}

int Library::currentPage() const {
  switch (view) {
    case View::List:
      return list.currentPage();
    case View::Grid:
      return grid.currentPage();
    case View::ListThumb:
      return listThumb.currentPage();
    case View::Thumb:
    case View::Thumb3x2:
      return thumb.currentPage();
  }
  return 0;
}

void Library::rememberPage() { gLibraryPage[pageKey()] = currentPage(); }

std::string Library::pageKey() const {
  return path + "|view=" + std::to_string(static_cast<int>(view));
}

void Library::restorePage() {
  const auto remembered = gLibraryPage.find(pageKey());
  const int page = remembered == gLibraryPage.end() ? 0 : remembered->second;
  switch (view) {
    case View::List:
      list.setPage(page);
      break;
    case View::Grid:
      grid.setPage(page);
      break;
    case View::ListThumb:
      listThumb.setPage(page);
      break;
    case View::Thumb:
    case View::Thumb3x2:
      thumb.setPage(page);
      break;
  }
}

void Library::resetViews() {
  grid.reset();
  list.reset();
  listThumb.reset();
  thumb.reset();
  if (view == View::ListThumb) {
    listThumbDeferImageDecode_ = true;
    listThumbWarmupPending_ = false;
  }
  if (view == View::Thumb || view == View::Thumb3x2) {
    thumbDeferImageDecode_ = true;
    thumbWarmupPending_ = false;
    thumbTimingPassesRemaining_ = 2;
  }
}

void Library::sortDropdown() const {
  const ControlModalLayout modal = controlModalLayout(renderer);
  constexpr int leftPadding = kLibraryControlListInset;
  constexpr int rightPadding = kLibraryControlListInset;
  constexpr int radioRadius = kControlRadioRadius;
  const int font = systemFontId();
  const int x = modal.x;
  const int y = modal.contentY;
  const int width = modal.width;
  const int rowHeight = controlListItemHeight(renderer);
  const char* names[] = {"Title", "Title", "Folder", "Folder", "Author", "Author", "Rating", "Rating"};
  const char* directions[] = {"A-Z", "Z-A", "A-Z", "Z-A", "A-Z", "Z-A", "1-10", "10-1"};
  for (int row = 0; row < kSortVisibleRows; ++row) {
    const int index = sortScrollOffset_ + row;
    if (index >= sortCount()) break;
    const int rowY = y + row * rowHeight;
    const bool selected = index == sortIndex();
    const int textY = rowY + (rowHeight - renderer.text.getLineHeight(font)) / 2;
    renderer.text.render(font, x + leftPadding, textY, names[index], true, EpdFontFamily::REGULAR);
    const int directionFont = systemFontIdForPointSize(8);
    const int directionWidth = renderer.text.getWidth(directionFont, directions[index]);
    const int directionY = rowY + (rowHeight - renderer.text.getLineHeight(directionFont)) / 2;
    renderer.text.render(directionFont, x + width - rightPadding - directionWidth - radioRadius * 2 - 16,
                         directionY, directions[index], true, EpdFontFamily::REGULAR);
    const int radioX = x + width - rightPadding - radioRadius;
    const int radioY = rowY + rowHeight / 2;
    renderer.circle.render(radioX, radioY, radioRadius, true);
    renderer.circle.render(radioX, radioY, kControlRadioInnerRadius, false);
    if (selected) renderer.circle.render(radioX, radioY, kControlRadioSelectedRadius, true);
    if (row + 1 < kSortVisibleRows && index + 1 < sortCount()) {
      renderer.line.render(x + kLibraryControlListInset, rowY + rowHeight,
                           x + width - kLibraryControlListInset, rowY + rowHeight, true,
                           LineRender::Style::Dotted);
    }
  }
}

void Library::handleSortTap(const int tapX, const int tapY) {
  const ControlModalLayout modal = controlModalLayout(renderer);
  const int x = modal.x;
  const int y = modal.contentY;
  const int width = modal.width;
  const int rowHeight = controlListItemHeight(renderer);
  if (tapX >= x && tapX < x + width && tapY >= y && tapY < y + kSortVisibleRows * rowHeight) {
    applySort(sortScrollOffset_ + (tapY - y) / rowHeight);
    return;
  }
  closeControlModal();
}

void Library::viewDropdown() const {
  const ControlModalLayout modal = controlModalLayout(renderer);
  const int rowHeight = controlListItemHeight(renderer);
  const int font = systemFontId();
  const int x = modal.x;
  const int y = modal.contentY;
  const int width = modal.width;
  const char* labels[] = {"List", "Grid", "Thumbnails", "Thumbnail list", "Thumbnails 3x2"};
  for (int index = 0; index < 5; ++index) {
    const int rowY = y + index * rowHeight;
    const bool selected = static_cast<int>(view) == index;
    const int iconSize = UiLayout::ICON_SIZE;
    const uint8_t* icon = index == 0 ? LibraryViewList
                                     : (index == 1 ? LibraryViewGrid
                                     : (index == 2 || index == 4 ? LibraryViewThumb : LibraryViewList));
    renderer.bitmap.iconScaled(icon, x + kLibraryControlListInset, rowY + (rowHeight - iconSize) / 2,
                               40, 40, iconSize, iconSize);
    const int textY = rowY + (rowHeight - renderer.text.getLineHeight(font)) / 2;
    renderer.text.render(font, x + kLibraryControlListInset + iconSize + 18, textY, labels[index], true,
                         EpdFontFamily::REGULAR);
    const int radioX = x + width - kLibraryControlListInset - kControlRadioRadius;
    const int radioY = rowY + rowHeight / 2;
    renderer.circle.render(radioX, radioY, kControlRadioRadius, true);
    renderer.circle.render(radioX, radioY, kControlRadioInnerRadius, false);
    if (selected) renderer.circle.render(radioX, radioY, kControlRadioSelectedRadius, true);
    if (index < 4) {
      renderer.line.render(x + kLibraryControlListInset, rowY + rowHeight,
                           x + width - kLibraryControlListInset, rowY + rowHeight, true,
                           LineRender::Style::Dotted);
    }
  }
}

void Library::applyView(const int index) {
  if (index < 0 || index >= 5) return;
  view = static_cast<View>(index);
  switch (view) {
    case View::List:
      SETTINGS.libraryMode = SystemSetting::LIBRARY_LIST;
      break;
    case View::Grid:
      SETTINGS.libraryMode = SystemSetting::LIBRARY_GRID;
      break;
    case View::Thumb:
      SETTINGS.libraryMode = SystemSetting::LIBRARY_THUMBNAIL;
      break;
    case View::ListThumb:
      SETTINGS.libraryMode = SystemSetting::LIBRARY_LIST_THUMBNAIL;
      break;
    case View::Thumb3x2:
      SETTINGS.libraryMode = SystemSetting::LIBRARY_THUMBNAIL_3X2;
      break;
  }
  thumb.setLayout(view == View::Thumb3x2 ? views::library::thumb3x2Layout()
                                        : views::library::standardThumbLayout());
  SETTINGS.saveToFile();
  discardOverlayFrame();
  load();
  updateRequired = true;
}

void Library::applySort(const int index) {
  if (index < 0 || index >= sortCount()) return;
  sort = static_cast<Sort>(index);
  SETTINGS.librarySortMode = static_cast<uint8_t>(index);
  SETTINGS.saveToFile();
  sortOpen = false;
  discardOverlayFrame();
  load();
  updateRequired = true;
}

void Library::applyFilter(const int index) {
  if (index < 0 || index >= 26) return;
  titleFilters_.flip(index);
  discardOverlayFrame();
  load();
  updateRequired = true;
}

const char* Library::typeFilterLabel(const int index) {
  switch (index) {
    case 0:
      return "EPUB";
    case 1:
      return "PDF";
    case 2:
      return "TXT";
    case 3:
      return "XTC";
    case 4:
      return "MP3";
    case 5:
      return "M4B";
    default:
      return "";
  }
}

const char* Library::typeFilterCategory(const int index) {
  switch (index) {
    case 0:
      return "epub";
    case 1:
      return "pdf";
    case 2:
      return "txt";
    case 3:
      return "xtc";
    case 4:
      return "mp3";
    case 5:
      return "m4b";
    default:
      return "";
  }
}

const char* Library::filterCategoryLabel(const FilterCategory category) {
  switch (category) {
    case FilterCategory::Categories: return "Filter";
    case FilterCategory::Title: return "Title";
    case FilterCategory::Type: return "Type";
    case FilterCategory::Author: return "Author";
    case FilterCategory::Series: return "Series";
    case FilterCategory::Tags: return "Tags";
    case FilterCategory::Options: return "Options";
  }
  return "Filter";
}

void Library::applyTypeFilter(const int index) {
  if (index < 0 || index >= (audioLibrarySupported() ? 6 : 4)) return;
  typeFilters_.flip(index);
  discardOverlayFrame();
  load();
  updateRequired = true;
}

int Library::metadataFilterIndex(const FilterCategory category) {
  switch (category) {
    case FilterCategory::Author: return 0;
    case FilterCategory::Series: return 1;
    case FilterCategory::Tags: return 2;
    default: return -1;
  }
}

int Library::filterRowCount() const {
  switch (filterCategory_) {
    case FilterCategory::Categories: return kFilterMenuRowCount;
    case FilterCategory::Title: return 26;
    case FilterCategory::Type: return audioLibrarySupported() ? 6 : 4;
    case FilterCategory::Options: return 1;
    case FilterCategory::Author:
    case FilterCategory::Series:
    case FilterCategory::Tags:
      return std::max(1, static_cast<int>(filterMetadataGroups_.size()));
  }
  return 0;
}

int Library::selectedFilterCount(const FilterCategory category) const {
  switch (category) {
    case FilterCategory::Title: return static_cast<int>(titleFilters_.count());
    case FilterCategory::Type: return static_cast<int>(typeFilters_.count());
    case FilterCategory::Options: return SETTINGS.hideFinishedBooks != 0 ? 1 : 0;
    case FilterCategory::Author:
    case FilterCategory::Series:
    case FilterCategory::Tags: {
      const int index = metadataFilterIndex(category);
      return index >= 0 ? static_cast<int>(metadataFilters_[index].selectedKeys.size()) : 0;
    }
    case FilterCategory::Categories:
      return 0;
  }
  return 0;
}

void Library::resetFilterSelections() {
  titleFilters_.reset();
  typeFilters_.reset();
  for (MetadataFilterSelection& selection : metadataFilters_) {
    selection.selectedKeys.clear();
    selection.pathMatchCounts.clear();
  }
}

void Library::openFilterCategory(const FilterCategory category) {
  filterCategory_ = category;
  filterScrollOffset_ = 0;
  filterMetadataGroups_.clear();
  filterMetadataIndexAvailable_ = false;

  const int index = metadataFilterIndex(category);
  if (index >= 0) {
    filterMetadataIndexAvailable_ = MetadataIndex::loadGroups(metadataFilters_[index].kind, filterMetadataGroups_);
  }
  updateRequired = true;
}

void Library::applyMetadataFilter(const int index) {
  if (index < 0 || index >= static_cast<int>(filterMetadataGroups_.size())) return;
  const int metadataIndex = metadataFilterIndex(filterCategory_);
  if (metadataIndex < 0) return;

  const MetadataIndex::Group& group = filterMetadataGroups_[static_cast<size_t>(index)];
  MetadataFilterSelection& selection = metadataFilters_[metadataIndex];
  const auto selectedKey = selection.selectedKeys.find(std::string_view(group.key));
  const bool wasSelected = selectedKey != selection.selectedKeys.end();
  std::vector<MetadataIndex::Entry> entries;
  if (!MetadataIndex::loadGroup(selection.kind, group, entries)) return;

  if (wasSelected) {
    selection.selectedKeys.erase(selectedKey);
    for (const MetadataIndex::Entry& entry : entries) {
      const std::string path = cleanPath(entry.path);
      const auto match = selection.pathMatchCounts.find(std::string_view(path));
      if (match == selection.pathMatchCounts.end()) continue;
      if (match->second <= 1) {
        selection.pathMatchCounts.erase(match);
      } else {
        --match->second;
      }
    }
  } else {
    selection.selectedKeys.insert(EpubPsramString(group.key.begin(), group.key.end()));
    for (const MetadataIndex::Entry& entry : entries) {
      const std::string path = cleanPath(entry.path);
      auto match = selection.pathMatchCounts.try_emplace(
          EpubPsramString(path.begin(), path.end()), 0).first;
      ++match->second;
    }
  }

  discardOverlayFrame();
  load();
  updateRequired = true;
}

void Library::clearFilters() {
  bool hasSelection = titleFilters_.any() || typeFilters_.any();
  for (const MetadataFilterSelection& selection : metadataFilters_) {
    hasSelection = hasSelection || !selection.selectedKeys.empty();
  }
  if (!hasSelection) return;
  resetFilterSelections();
  discardOverlayFrame();
  load();
  updateRequired = true;
}

void Library::filterPopup() const {
  const int rowCount = filterRowCount();
  const FilterDrawerLayout drawer = filterDrawerLayout(renderer, rowCount);
  const int maxScroll = std::max(0, rowCount - drawer.visibleRows);
  const int scroll = std::clamp(filterScrollOffset_, 0, maxScroll);
  constexpr int horizontalPadding = kLibraryControlListInset;
  const int font = systemFontId();

  const int lineHeight = renderer.text.getLineHeight(font);
  const int listY = drawer.y;
  static constexpr const char* kCategories[kFilterCategoryCount] = {
      "Title", "Type", "Author", "Series", "Tags"};
  const int metadataIndex = metadataFilterIndex(filterCategory_);
  const bool metadataHasValues = metadataIndex >= 0 && filterMetadataIndexAvailable_ &&
                                 !filterMetadataGroups_.empty();

  const int rowsToDraw = std::max(0, std::min(drawer.visibleRows, rowCount - scroll));
  for (int visibleRow = 0; visibleRow < rowsToDraw; ++visibleRow) {
    const int rowIndex = scroll + visibleRow;
    const int contentIndex = rowIndex;
    const int rowY = listY + visibleRow * drawer.rowHeight;
    const int textY = rowY + (drawer.rowHeight - lineHeight) / 2;
    bool checked = false;
    const char* label = nullptr;
    std::string value;
    char letterLabel[2] = {};

    if (filterCategory_ == FilterCategory::Categories) {
      if (contentIndex < kFilterCategoryCount) {
        label = kCategories[contentIndex];
        const FilterCategory category =
            static_cast<FilterCategory>(static_cast<int>(FilterCategory::Title) + contentIndex);
        const int count = selectedFilterCount(category);
        if (count > 0) value = std::to_string(count);
      } else {
        label = "Hide finished books";
        checked = SETTINGS.hideFinishedBooks != 0;
      }
    } else if (filterCategory_ == FilterCategory::Title) {
      letterLabel[0] = static_cast<char>('A' + contentIndex);
      label = letterLabel;
      checked = titleFilters_.test(contentIndex);
    } else if (filterCategory_ == FilterCategory::Type) {
      label = typeFilterLabel(contentIndex);
      checked = typeFilters_.test(contentIndex);
    } else if (metadataIndex >= 0) {
      if (!filterMetadataIndexAvailable_) {
        label = "No metadata index";
      } else if (filterMetadataGroups_.empty()) {
        label = "No metadata found";
      } else {
        const MetadataIndex::Group& group = filterMetadataGroups_[static_cast<size_t>(contentIndex)];
        label = group.label.c_str();
        checked = metadataFilters_[metadataIndex].selectedKeys.find(std::string_view(group.key)) !=
                  metadataFilters_[metadataIndex].selectedKeys.end();
      }
    } else if (filterCategory_ == FilterCategory::Options) {
      label = "Hide finished books";
      checked = SETTINGS.hideFinishedBooks != 0;
    }

    const bool isCategoryEntry = filterCategory_ == FilterCategory::Categories &&
                                 contentIndex >= 0 && contentIndex < kFilterCategoryCount;
    if (isCategoryEntry) {
      const char* translatedLabel = LanguageManager::translateText(label);
      const std::string shownLabel = renderer.text.truncate(
          font, translatedLabel ? translatedLabel : "", std::max(8, drawer.width - horizontalPadding * 2 - 60),
          EpdFontFamily::REGULAR);
      renderer.text.render(font, drawer.x + horizontalPadding, textY, shownLabel.c_str(), true,
                           EpdFontFamily::REGULAR);
      constexpr int caretSize = 30;
      const int arrowX = drawer.x + drawer.width - horizontalPadding - caretSize;
      const int arrowY = rowY + (drawer.rowHeight - caretSize) / 2;
      if (!value.empty()) {
        const int valueWidth = renderer.text.getWidth(font, value.c_str(), EpdFontFamily::REGULAR);
        renderer.text.render(font, arrowX - 16 - valueWidth, textY, value.c_str(), true,
                             EpdFontFamily::REGULAR);
      }
      renderer.bitmap.iconScaled(LibraryFilterRight, arrowX, arrowY, kCaretSourceWidth, kCaretSourceHeight,
                                 caretSize, caretSize);
    } else if (label) {
      const char* translatedLabel = LanguageManager::translateText(label);
      const ToggleBounds toggle = Toggle::bounds(drawer.x + drawer.width - horizontalPadding, rowY,
                                                 drawer.rowHeight);
      const int maxTextWidth = std::max(1, toggle.x - (drawer.x + horizontalPadding) - 12);
      const std::string shown = renderer.text.truncate(font, translatedLabel ? translatedLabel : "", maxTextWidth,
                                                       EpdFontFamily::REGULAR);
      renderer.text.render(font, drawer.x + horizontalPadding, textY, shown.c_str(), true,
                           EpdFontFamily::REGULAR);
      if ((filterCategory_ == FilterCategory::Categories && contentIndex == kFilterCategoryCount) ||
          (filterCategory_ != FilterCategory::Categories && filterCategory_ != FilterCategory::Author &&
          filterCategory_ != FilterCategory::Series &&
          filterCategory_ != FilterCategory::Tags)) {
        Toggle::render(renderer, toggle, checked);
      } else if ((filterCategory_ == FilterCategory::Author || filterCategory_ == FilterCategory::Series ||
                  filterCategory_ == FilterCategory::Tags) && metadataHasValues) {
        Toggle::render(renderer, toggle, checked);
      }
    }

    if (visibleRow + 1 < rowsToDraw) {
      renderer.line.render(drawer.x + horizontalPadding, rowY + drawer.rowHeight,
                           drawer.x + drawer.width - horizontalPadding, rowY + drawer.rowHeight, true,
                           LineRender::Style::Dotted);
    }
  }

  renderFilterScrollbar(renderer, drawer, rowCount, drawer.visibleRows, scroll);
  const int doneY = drawer.y + drawer.height - drawer.doneHeight;
  renderer.line.render(drawer.x, doneY, drawer.x + drawer.width, doneY, true);
  const FilterFooterLayout footer = filterFooterLayout(renderer, drawer,
                                                       filterCategory_ != FilterCategory::Categories, font);
  if (footer.hasBack) {
    const int caretX = footer.back.x + (footer.back.width - footer.caretSize) / 2;
    const int caretY = footer.back.y + (footer.back.height - footer.caretSize) / 2;
    renderer.bitmap.iconScaled(LibraryFilterLeft, caretX, caretY, kCaretSourceWidth, kCaretSourceHeight,
                               footer.caretSize, footer.caretSize);
  }
  Button::render(renderer, footer.clear, "Clear", false, font);
  Button::render(renderer, footer.done, "Done", true, font);
}

void Library::handleFilterTap(const int tapX, const int tapY) {
  const int rowCount = filterRowCount();
  const FilterDrawerLayout drawer = filterDrawerLayout(renderer, rowCount);

  if (tapY < drawer.y || tapY >= drawer.y + drawer.height || tapX < drawer.x || tapX >= drawer.x + drawer.width) {
    closeControlModal();
    return;
  }

  const int listY = drawer.y + drawer.headerHeight;
  const int doneY = drawer.y + drawer.height - drawer.doneHeight;
  if (tapY >= doneY) {
    const FilterFooterLayout footer = filterFooterLayout(
        renderer, drawer, filterCategory_ != FilterCategory::Categories, systemFontId());
    if (footer.hasBack && tapX >= footer.back.x && tapX < footer.back.x + footer.back.width) {
      openFilterCategory(FilterCategory::Categories);
    } else if (tapX >= footer.clear.x && tapX < footer.clear.x + footer.clear.width) {
      clearFilters();
    } else if (tapX >= footer.done.x && tapX < footer.done.x + footer.done.width) {
      closeControlModal();
    }
    return;
  }

  const int maxScroll = std::max(0, rowCount - drawer.visibleRows);
  if (tapY < listY) return;
  const int visibleRow = (tapY - listY) / drawer.rowHeight;
  const int rowIndex = std::clamp(filterScrollOffset_, 0, maxScroll) + visibleRow;
  if (visibleRow < 0 || visibleRow >= drawer.visibleRows || rowIndex >= rowCount) return;

  if (filterCategory_ == FilterCategory::Categories) {
    const FilterCategory categories[kFilterCategoryCount] = {
        FilterCategory::Title, FilterCategory::Type, FilterCategory::Author,
        FilterCategory::Series, FilterCategory::Tags};
    if (rowIndex < kFilterCategoryCount) {
      openFilterCategory(categories[rowIndex]);
    } else if (rowIndex == kFilterCategoryCount) {
      SETTINGS.hideFinishedBooks = SETTINGS.hideFinishedBooks == 0 ? 1 : 0;
      SETTINGS.saveToFile();
      discardOverlayFrame();
      load();
      updateRequired = true;
    }
    return;
  }

  const int contentIndex = rowIndex;
  if (filterCategory_ == FilterCategory::Title) {
    applyFilter(contentIndex);
  } else if (filterCategory_ == FilterCategory::Type) {
    applyTypeFilter(contentIndex);
  } else if (metadataFilterIndex(filterCategory_) >= 0 && filterMetadataIndexAvailable_) {
    applyMetadataFilter(contentIndex);
  } else if (filterCategory_ == FilterCategory::Options && contentIndex == 0) {
    SETTINGS.hideFinishedBooks = SETTINGS.hideFinishedBooks == 0 ? 1 : 0;
    SETTINGS.saveToFile();
    discardOverlayFrame();
    load();
    updateRequired = true;
  }
}
