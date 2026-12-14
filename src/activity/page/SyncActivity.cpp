/**
 * @file SyncActivity.cpp
 * @brief Definitions for SyncActivity.
 */

#include "SyncActivity.h"

#include <algorithm>

#include <BoardConfig.h>

#include <GfxRenderer.h>

#include "activity/settings/DeviceInfoActivity.h"
#include "activity/settings/KOReaderSettingsActivity.h"
#include "activity/settings/OtaUpdateActivity.h"
#include "activity/settings/WifiManagerActivity.h"
#if FREEINK_CAP_BLE_HID_HOST
#include "activity/settings/BluetoothActivity.h"
#endif
#if FREEINK_CAP_USB_MSC
#include "activity/network/UsbFileTransferActivity.h"
#endif
#include "images/DeviceManagementIcons.h"
#include "images/DeviceManagementCustomIcons.h"
#include "images/DeviceManagementWifi.h"
#include "images/LibraryFilterRight.h"
#include "state/SystemSetting.h"
#include "system/Fonts.h"
#include "system/LanguageManager.h"
#include "system/MappedInputManager.h"
#include "activity/settings/SettingsListLayout.h"

extern void onGoToHome();

namespace {
struct DeviceItem {
  const char* label;
  const char* description;
  const uint8_t* icon;
  const char* tag;
};

constexpr int kSideMargin = UiLayout::PAGE_INSET;
constexpr int kDividerInset = UiLayout::PAGE_INSET;
constexpr int kSubtitleGap = 5;
constexpr int kRowHeight = SettingsListLayout::kRowHeight;
constexpr int kCompactRowHeight = SettingsListLayout::kRowHeight;

int rowHeight() { return SETTINGS.hiddenMenu == 0 ? kCompactRowHeight : kRowHeight; }

constexpr int kTabY = SettingsListLayout::kTabStripTop;
constexpr int kTabHeight = Button::height + 25;
constexpr int kTabCount = 2;
constexpr int kActionCaretSize = 30;

int tabX(const GfxRenderer& renderer, const int index) {
  return renderer.getScreenWidth() * index / kTabCount;
}

void renderTab(const GfxRenderer& renderer, const int index, const char* label, const bool selected) {
  const int x = tabX(renderer, index);
  const int width = tabX(renderer, index + 1) - x;
  const int font = systemFontId();
  const int padding = SettingsListLayout::kListTextInset;
  // Keep the standard settings truncation, but reserve only one inset so the
  // short tab labels have the same usable width as the settings tabs.
  const char* translatedLabel = LanguageManager::translateText(label ? label : "");
  const std::string shown = renderer.text.truncate(font, translatedLabel ? translatedLabel : "",
                                                   std::max(1, width - padding));
  const int textWidth = renderer.text.getWidth(font, shown.c_str(), EpdFontFamily::REGULAR);
  const int textY = kTabY + (kTabHeight - renderer.text.getLineHeight(font)) / 2;
  const int textX = x + padding;
  if (selected) {
    renderer.text.render(font, textX, textY, shown.c_str(), true, EpdFontFamily::REGULAR);
    const int highlightInset = UiLayout::PAGE_INSET;
    renderer.rectangle.fill(x + highlightInset, kTabY + kTabHeight - 3,
                            std::max(1, width - 2 * highlightInset), 2, true);
  } else {
    renderer.text.renderGray(font, textX, textY, shown.c_str(), true, EpdFontFamily::REGULAR);
  }
}

void renderTabs(const GfxRenderer& renderer, const int selectedTab) {
  renderer.line.render(0, kTabY + kTabHeight - 1, renderer.getScreenWidth() - 1,
                       kTabY + kTabHeight - 1, true, LineRender::Style::Dotted);
  renderTab(renderer, 0, "Transfer", selectedTab == 0);
  renderTab(renderer, 1, "Manage", selectedTab == 1);
}

#if FREEINK_CAP_USB_MSC
constexpr int kCalibreIndex = 1;
constexpr int kUsbFileTransferIndex = 2;
constexpr int kCreateHotspotIndex = 3;
constexpr DeviceItem fileTransferItems[] = {
    {"Wireless Connection", "Manage books, settings, and files from your browser", DeviceManagementManageWifi, nullptr},
    {"Calibre", "Send books to the device from Calibre", DeviceManagementCalibreTransfer, nullptr},
    {"Connect to PC", "Transfer books directly over USB", DeviceManagementUsbTransfer, nullptr},
    {"Create Hotspot", "Create a hotspot for wireless device management", DeviceManagementHotspot, nullptr},
};
#else
constexpr int kCalibreIndex = 1;
constexpr int kCreateHotspotIndex = 2;
constexpr DeviceItem fileTransferItems[] = {
    {"Wireless Connection", "Manage books, settings, and files from your browser", DeviceManagementManageWifi, nullptr},
    {"Calibre", "Send books to the device from Calibre", DeviceManagementCalibreTransfer, nullptr},
    {"Create Hotspot", "Create a hotspot for wireless device management", DeviceManagementHotspot, nullptr},
};
#endif

#if FREEINK_CAP_BLE_HID_HOST
constexpr int kWifiIndex = 1;
constexpr int kBluetoothIndex = 2;
constexpr int kKoReaderSyncIndex = 3;
constexpr int kCheckForUpdatesIndex = 4;
constexpr int kDeviceInformationIndex = 5;
constexpr DeviceItem menuItems[] = {
    {"Transfer", "Wi-fi, Calibre, USB, and hotspot", DeviceManagementFileTransfer, nullptr},
    {"Wifi Credentials", "Manage saved WiFi networks", DeviceManagementWifi, nullptr},
    {"Bluetooth Devices", "Connect BLE remotes and map buttons", DeviceManagementBluetooth, nullptr},
    {"KOReader Sync", "Synchronize reading progress with KOReader", DeviceManagementKoreaderSync, nullptr},
    {"Check for updates", "Check for firmware updates", DeviceManagementUpdates, nullptr},
    {"Device Information", "View device and firmware information", DeviceManagementDeviceInfo, nullptr},
};
#else
constexpr int kWifiIndex = 1;
constexpr int kKoReaderSyncIndex = 2;
constexpr int kCheckForUpdatesIndex = 3;
constexpr int kDeviceInformationIndex = 4;
constexpr DeviceItem menuItems[] = {
    {"Transfer", "Wi-fi, Calibre, USB, and hotspot", DeviceManagementFileTransfer, nullptr},
    {"Wifi Credentials", "Manage saved WiFi networks", DeviceManagementWifi, nullptr},
    {"KOReader Sync", "Synchronize reading progress with KOReader", DeviceManagementKoreaderSync, nullptr},
    {"Check for updates", "Check for firmware updates", DeviceManagementUpdates, nullptr},
    {"Device Information", "View device and firmware information", DeviceManagementDeviceInfo, nullptr},
};
#endif

constexpr int fileTransferItemCount = static_cast<int>(sizeof(fileTransferItems) / sizeof(fileTransferItems[0]));
constexpr int menuItemCount = static_cast<int>(sizeof(menuItems) / sizeof(menuItems[0]));
constexpr int manageItemCount = menuItemCount - 1;
}

void SyncActivity::onEnter() {
  UiPage::onEnter();
  showFileTransfer_ = true;
  selectedIndex_ = 0;
#if !defined(FREEINK_DEVICE_METALIO_EINK4_PLUS) || !FREEINK_DEVICE_METALIO_EINK4_PLUS
  SETTINGS.runHalfRefreshOnLoadIfEnabled(renderer, SystemSetting::RefreshOnLoadPage::Sync);
#endif
}

void SyncActivity::activateItem(const int index) {
  const int itemCount = showFileTransfer_ ? fileTransferItemCount : manageItemCount;
  if (index < 0 || index >= itemCount) return;

  if (!showFileTransfer_) {
    const int menuIndex = index + 1;
#if FREEINK_CAP_BLE_HID_HOST
    if (menuIndex == kBluetoothIndex) {
      enter(new BluetoothActivity(renderer, mappedInput, [this] {
        exit();
        updateRequired = true;
      }));
      return;
    }
#endif
    if (menuIndex == kWifiIndex) {
      enter(new WifiManagerActivity(renderer, mappedInput, [this] {
        exit();
        updateRequired = true;
      }));
      return;
    }
  }

  NetworkMode mode = NetworkMode::JOIN_NETWORK;
  if (showFileTransfer_ && index == kCalibreIndex) mode = NetworkMode::CONNECT_CALIBRE;
  if (showFileTransfer_ && index == kCreateHotspotIndex) mode = NetworkMode::CREATE_HOTSPOT;

#if FREEINK_CAP_USB_MSC
  if (showFileTransfer_ && index == kUsbFileTransferIndex) {
    enter(new UsbFileTransferActivity(renderer, mappedInput, [this] {
      exit();
      updateRequired = true;
    }));
    return;
  }
#endif

  if (!showFileTransfer_ && index + 1 == kKoReaderSyncIndex) {
    enter(new KOReaderSettingsActivity(renderer, mappedInput, [this] {
      exit();
      updateRequired = true;
    }));
    return;
  }
  if (!showFileTransfer_ && index + 1 == kCheckForUpdatesIndex) {
    enter(new OtaUpdateActivity(renderer, mappedInput, [this] {
      exit();
      updateRequired = true;
    }));
    return;
  }
  if (!showFileTransfer_ && index + 1 == kDeviceInformationIndex) {
    enter(new DeviceInfoActivity(renderer, mappedInput, [this] {
      exit();
      updateRequired = true;
    }));
    return;
  }

  if (onModeSelected) onModeSelected(mode);
}

void SyncActivity::loop() {


  if (!subActivity && menuInput()) return;

  if (!subActivity && mappedInput.hasTouch() && mappedInput.wasTouchSwipeUpForRenderer(renderer)) {
    return;
  }

  if (subActivity) {
    subActivity->loop();
    return;
  }

  if (isOpen()) {
    renderPage();
    return;
  }

  const int itemCount = showFileTransfer_ ? fileTransferItemCount : manageItemCount;
  if (mappedInput.hasTouch()) {
    float tapNx = 0.0f;
    float tapNy = 0.0f;
    if (mappedInput.wasTouchTapInScreen(renderer, tapNx, tapNy)) {
      const int tapX = static_cast<int>(tapNx * renderer.getScreenWidth());
      const int tapY = static_cast<int>(tapNy * renderer.getScreenHeight());
      const int tabTop = kTabY;
      const int listStartY = SettingsListLayout::kPanelListTop;
      const int contentBottom = renderer.getScreenHeight() - navigation::Menu::bottomInset() - 10;
      if (tapY >= tabTop && tapY < tabTop + kTabHeight) {
        const int tappedTab = std::min(kTabCount - 1, tapX * kTabCount / renderer.getScreenWidth());
        showFileTransfer_ = tappedTab == 0;
        selectedIndex_ = 0;
        updateRequired = true;
        renderPage();
        return;
      }
      const int currentRowHeight = rowHeight();
      const int tappedIndex = (tapY - listStartY) / currentRowHeight;

      if (tapY >= listStartY && tapY < contentBottom && tappedIndex >= 0 && tappedIndex < itemCount) {
        const DeviceItem* items = showFileTransfer_ ? fileTransferItems : menuItems + 1;
        INX_SERIAL.printf("[DEVICE][TOUCH] row=%d label=%s\n", tappedIndex, items[tappedIndex].label);
        selectedIndex_ = tappedIndex;
        activateItem(tappedIndex);
        renderPage();
        return;
      } else if (routeMenuAction(navigation::Menu::handleTap(tapX, tapY))) {
        return;
      }
    }
  }

  if (mappedInput.wasPressed(MappedInputManager::Button::Up)) {
    selectedIndex_ = (selectedIndex_ + itemCount - 1) % itemCount;
    updateRequired = true;
    renderPage();
    return;
  }
  if (mappedInput.wasPressed(MappedInputManager::Button::Down)) {
    selectedIndex_ = (selectedIndex_ + 1) % itemCount;
    updateRequired = true;
    renderPage();
    return;
  }
  if (mappedInput.wasPressed(MappedInputManager::Button::Confirm)) {
    activateItem(selectedIndex_);
    renderPage();
    return;
  }

  renderPage();
}

void SyncActivity::content() {
  const int screenWidth = renderer.getScreenWidth();
  const int screenHeight = renderer.getScreenHeight();
  const int listStartY = SettingsListLayout::kPanelListTop;
  const int currentRowHeight = rowHeight();
  const int titleFont = systemFontId();
  const int titleHeight = renderer.text.getLineHeight(titleFont);
  const int contentHeight = titleHeight;
  const int contentBottom = screenHeight - navigation::Menu::bottomInset() - 10;
  const DeviceItem* items = showFileTransfer_ ? fileTransferItems : menuItems + 1;
  const int itemCount = showFileTransfer_ ? fileTransferItemCount : manageItemCount;

  const int selectedTab = showFileTransfer_ ? 0 : 1;
  renderTabs(renderer, selectedTab);

  for (int index = 0; index < itemCount; ++index) {
    const int itemY = listStartY + index * currentRowHeight;
    if (itemY >= contentBottom || itemY + currentRowHeight <= listStartY) continue;

    const int maxTextWidth = std::max(8, screenWidth - kSideMargin * 2);

    const int titleY = itemY + (currentRowHeight - contentHeight) / 2;
    const char* label = LanguageManager::translateText(items[index].label);
    const std::string title = renderer.text.truncate(titleFont, label ? label : "", maxTextWidth,
                                                     EpdFontFamily::REGULAR);
    renderer.text.render(titleFont, kSideMargin, titleY, title.c_str(), true, EpdFontFamily::REGULAR);
    renderer.bitmap.icon(LibraryFilterRight, screenWidth - kSideMargin - kActionCaretSize,
                         itemY + (currentRowHeight - kActionCaretSize) / 2,
                         kActionCaretSize, kActionCaretSize);
    if (index + 1 < itemCount) {
      renderer.line.render(kDividerInset, itemY + currentRowHeight - 1, screenWidth - kSideMargin,
                           itemY + currentRowHeight - 1, true, LineRender::Style::Dotted);
    }
  }

  mappedInput.mapLabels("\xC2\xAB Back", "Open", "Up", "Down");
}

void SyncActivity::onExit() {
  exit();
  UiPage::onExit();
}

bool SyncActivity::back() {
  if (showFileTransfer_) {
    showFileTransfer_ = false;
    selectedIndex_ = 0;
    updateRequired = true;
    return true;
  }
  return UiPage::back();
}

void SyncActivity::enter(Activity* activity) {
  if (!activity) return;
  subActivity.reset(activity);
  subActivity->onEnter();
}

void SyncActivity::exit() {
  if (!subActivity) return;
  subActivity->onExit();
  subActivity.reset();
}
