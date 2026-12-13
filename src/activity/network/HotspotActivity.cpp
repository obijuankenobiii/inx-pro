/**
 * @file HotspotActivity.cpp
 * @brief Definitions for HotspotActivity.
 */

#include "HotspotActivity.h"

#include <DNSServer.h>
#include <ESPmDNS.h>
#include <GfxRenderer.h>
#include <WiFi.h>
#include <esp_heap_caps.h>
#include <esp_task_wdt.h>
#include <qrcode.h>

#include "activity/page/SubPage.h"
#include "system/Fonts.h"
#include "system/LanguageManager.h"
#include "system/MappedInputManager.h"
#include "system/ScreenComponents.h"

namespace {
constexpr const char* AP_SSID = "inx";
constexpr const char* AP_HOSTNAME = "inx";
constexpr uint8_t AP_CHANNEL = 1;
constexpr uint8_t AP_MAX_CONNECTIONS = 4;

DNSServer* dnsServer = nullptr;
constexpr uint16_t DNS_PORT = 53;

constexpr int CONTENT_MARGIN = 25;
constexpr int LINE_SPACING = 28;
constexpr int SMALL_SPACING = 25;
constexpr int SECTION_SPACING = 40;
constexpr int BOTTOM_AREA_HEIGHT = 80;

constexpr int QR_VERSION = 4;
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
// The Plus panel has enough width to give the pairing code a larger, easier-
// to-scan module size without changing the layout on smaller readers.
constexpr int QR_PIXEL_SIZE = 7;
#else
constexpr int QR_PIXEL_SIZE = 5;
#endif
constexpr int QR_SIZE = QR_PIXEL_SIZE * 33;
constexpr uint32_t STACK_SIZE = 8192;

/**
 * @brief Renders the header section for the activity
 * @param renderer Graphics renderer instance
 * @param startY Starting Y coordinate
 * @param title Header title text
 * @param subtitle Optional subtitle text
 */
int renderActivityHeader(const GfxRenderer& renderer, int startY, const char* title) {
  (void)startY;
  return SubPage::header(renderer, title, "Hotspot");
}

/**
 * @brief Truncates a string to a maximum length, adding ellipsis if needed
 * @param str Input string to truncate
 * @param maxLength Maximum allowed length
 * @return Truncated string with ellipsis if original exceeds maxLength
 */
std::string truncateString(const std::string& str, int maxLength) {
  if (str.length() <= maxLength) return str;
  std::string result = str;
  result.replace(maxLength - 3, result.length() - (maxLength - 3), "...");
  return result;
}
}

/**
 * @brief Static trampoline function for FreeRTOS task creation
 * @param param Pointer to HotspotActivity instance
 */
void HotspotActivity::taskTrampoline(void* param) {
  auto* self = static_cast<HotspotActivity*>(param);
  self->displayTaskLoop();
}

void HotspotActivity::startupTaskTrampoline(void* param) {
  auto* self = static_cast<HotspotActivity*>(param);
  self->startAccessPoint();
  self->startupTaskHandle = nullptr;
  vTaskDeleteWithCaps(nullptr);
}

/**
 * @brief Initializes the activity when entering, sets up access point and web server
 */
void HotspotActivity::onEnter() {
  Activity::onEnter();

  INX_SERIAL.printf("[%lu] [HOTSPOT] Starting hotspot mode\n", millis());

  renderingMutex = xSemaphoreCreateMutex();
  updateRequired = true;
  state = HotspotState::STARTING;

  xTaskCreateWithCaps(&HotspotActivity::taskTrampoline, "HotspotTask", STACK_SIZE, this, 1, &displayTaskHandle,
                      MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);

  // Do not block the activity's input loop in WiFi/LocalServer startup.  On
  // Metalio the STARTING screen must still accept Back while the radio stack
  // is bringing up the AP; previously the synchronous call made “Please
  // wait…” impossible to leave.
  xTaskCreateWithCaps(&HotspotActivity::startupTaskTrampoline, "HotspotStart", STACK_SIZE, this, 1,
                      &startupTaskHandle, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
}

/**
 * @brief Cleans up resources when exiting the activity
 */
void HotspotActivity::onExit() {
  Activity::onExit();

  stopWebServer();
  MDNS.end();

  if (dnsServer) {
    dnsServer->stop();
    delete dnsServer;
    dnsServer = nullptr;
  }

  WiFi.softAPdisconnect(true);
  WiFi.mode(WIFI_OFF);
  delay(30);

  if (displayTaskHandle) {
    vTaskDeleteWithCaps(displayTaskHandle);
    displayTaskHandle = nullptr;
  }

  if (startupTaskHandle) {
    vTaskDeleteWithCaps(startupTaskHandle);
    startupTaskHandle = nullptr;
  }

  if (renderingMutex) {
    vSemaphoreDelete(renderingMutex);
    renderingMutex = nullptr;
  }
}

/**
 * @brief Starts the WiFi access point for client connections
 */
void HotspotActivity::startAccessPoint() {
  INX_SERIAL.printf("[%lu] [HOTSPOT] Starting Access Point...\n", millis());

  WiFi.mode(WIFI_AP);
  delay(100);

  bool apStarted = WiFi.softAP(AP_SSID, nullptr, AP_CHANNEL, false, AP_MAX_CONNECTIONS);

  if (!apStarted) {
    INX_SERIAL.printf("[%lu] [HOTSPOT] ERROR: Failed to start Access Point!\n", millis());
    state = HotspotState::ERROR;
    updateRequired = true;
    return;
  }

  delay(100);

  IPAddress apIP = WiFi.softAPIP();
  char ipStr[16];
  snprintf(ipStr, sizeof(ipStr), "%d.%d.%d.%d", apIP[0], apIP[1], apIP[2], apIP[3]);
  connectedIP = ipStr;
  connectedSSID = AP_SSID;

  INX_SERIAL.printf("[%lu] [HOTSPOT] Access Point started!\n", millis());
  INX_SERIAL.printf("[%lu] [HOTSPOT] SSID: %s\n", millis(), AP_SSID);
  INX_SERIAL.printf("[%lu] [HOTSPOT] IP: %s\n", millis(), connectedIP.c_str());

  if (MDNS.begin(AP_HOSTNAME)) {
    INX_SERIAL.printf("[%lu] [HOTSPOT] mDNS started: http://%s.local/\n", millis(), AP_HOSTNAME);
  }

  dnsServer = new DNSServer();
  dnsServer->setErrorReplyCode(DNSReplyCode::NoError);
  dnsServer->start(DNS_PORT, "*", apIP);
  INX_SERIAL.printf("[%lu] [HOTSPOT] DNS server started for captive portal\n", millis());

  startWebServer();
}

/**
 * @brief Initializes and starts the web server for file transfers
 */
void HotspotActivity::startWebServer() {
  INX_SERIAL.printf("[%lu] [HOTSPOT] Starting web server...\n", millis());

  webServer.reset(new LocalServer());
  webServer->begin();

  if (webServer->isRunning()) {
    INX_SERIAL.printf("[%lu] [HOTSPOT] Web server started successfully\n", millis());
    state = HotspotState::RUNNING;
    updateRequired = true;
  } else {
    INX_SERIAL.printf("[%lu] [HOTSPOT] ERROR: Failed to start web server!\n", millis());
    webServer.reset();
    state = HotspotState::ERROR;
    updateRequired = true;
  }
}

/**
 * @brief Stops the web server and cleans up resources
 */
void HotspotActivity::stopWebServer() {
  if (webServer && webServer->isRunning()) {
    webServer->stop();
  }
  webServer.reset();
}

/**
 * @brief Main loop processing DNS and web server requests
 */
void HotspotActivity::loop() {
  if (SubPage::closeInput(renderer, mappedInput, onGoBack)) return;

  if (mappedInput.hasTouch()) {
    float tapNx = 0.0f;
    float tapNy = 0.0f;
    if (mappedInput.wasTouchTapInScreen(renderer, tapNx, tapNy)) {
      if (onGoBack) onGoBack();
      return;
    }
  }

  if (state == HotspotState::RUNNING && webServer && webServer->isRunning()) {
    if (dnsServer) {
      dnsServer->processNextRequest();
    }

    esp_task_wdt_reset();



    constexpr int MAX_ITERATIONS = 8;
    for (int i = 0; i < MAX_ITERATIONS && webServer->isRunning(); i++) {
      webServer->handleClient();
      esp_task_wdt_reset();

      vTaskDelay(1 / portTICK_PERIOD_MS);
      if (mappedInput.wasPressed(MappedInputManager::Button::Back)) {
        if (onGoBack) onGoBack();
        return;
      }
    }
  }

  if (mappedInput.wasPressed(MappedInputManager::Button::Back)) {
    if (onGoBack) onGoBack();
  }
}

/**
 * @brief Background task loop that handles display updates
 */
void HotspotActivity::displayTaskLoop() {
  while (true) {
    if (updateRequired) {
      updateRequired = false;
      xSemaphoreTake(renderingMutex, portMAX_DELAY);
      render();
      xSemaphoreGive(renderingMutex);
    }
    vTaskDelay(10 / portTICK_PERIOD_MS);
  }
}

/**
 * @brief Draws a QR code at the specified position
 * @param x Top-left X coordinate
 * @param y Top-left Y coordinate
 * @param data String data to encode in QR code
 */
void HotspotActivity::drawQRCode(int x, int y, const std::string& data) const {
  QRCode qrcode;
  uint8_t qrcodeBytes[qrcode_getBufferSize(QR_VERSION)];

  qrcode_initText(&qrcode, qrcodeBytes, QR_VERSION, ECC_LOW, data.c_str());

  for (uint8_t cy = 0; cy < qrcode.size; cy++) {
    for (uint8_t cx = 0; cx < qrcode.size; cx++) {
      if (qrcode_getModule(&qrcode, cx, cy)) {
        renderer.rectangle.fill(x + QR_PIXEL_SIZE * cx, y + QR_PIXEL_SIZE * cy, QR_PIXEL_SIZE, QR_PIXEL_SIZE, true);
      }
    }
  }
}

/**
 * @brief Main rendering function that dispatches to appropriate state renderers
 */
void HotspotActivity::render() const {
  renderer.clearScreen();

  int screenHeight = renderer.getScreenHeight();
  int startY = 0;

  if (state == HotspotState::RUNNING) {
    renderServerRunning();
  } else if (state == HotspotState::STARTING) {
    const int contentStart = renderActivityHeader(renderer, startY, "File Transfer");

    int centerY = contentStart + (screenHeight - contentStart - BOTTOM_AREA_HEIGHT) / 2;

    renderer.text.centered(systemFontId(), centerY, LanguageManager::translateText("Please wait..."));

    auto labels = mappedInput.mapLabels("« Back", "", "", "");
  } else if (state == HotspotState::ERROR) {
    const int contentStart = renderActivityHeader(renderer, startY, "File Transfer");

    int centerY = contentStart + (screenHeight - contentStart - BOTTOM_AREA_HEIGHT) / 2;

    renderer.text.centered(systemFontId(), centerY - 20,
                           LanguageManager::translateText("Could not start hotspot"));
    renderer.text.centered(systemFontId(), centerY + 10, LanguageManager::translateText("Press Back to try again"));

    auto labels = mappedInput.mapLabels("« Back", "", "", "");
  }

  renderer.displayBuffer();
}

/**
 * @brief Renders the server running state UI with connection info and QR codes
 */
/**
 * @brief Renders the server running state UI with connection info and QR codes
 */
void HotspotActivity::renderServerRunning() const {
  int screenWidth = renderer.getScreenWidth();
  int screenHeight = renderer.getScreenHeight();
  int startY = 0;

  const int contentStart = renderActivityHeader(renderer, startY, "File Transfer");

  std::string hostnameUrl = std::string("http://") + AP_HOSTNAME + ".local/";
  std::string ipUrl = "http://" + connectedIP + "/";

  const int textX = CONTENT_MARGIN + 2;
  const int qrX = screenWidth - QR_SIZE - CONTENT_MARGIN;
  const int stepStride = QR_SIZE + 92;
  const int contentHeight = stepStride + QR_SIZE;
  const int availableBottom = screenHeight - BOTTOM_AREA_HEIGHT;
  const int verticalOffset = std::max(0, (availableBottom - contentStart - contentHeight) / 2);
  const int bodyTop = contentStart + verticalOffset;
  const int wifiY = bodyTop + 8;
  const int webY = wifiY + stepStride;
  const int labelFont = systemFontIdForPointSize(8);
  const int titleFont = systemFontIdForPointSize(14);
  const int bodyFont = systemFontIdForPointSize(12);
  const int bodyLineHeight = renderer.text.getLineHeight(bodyFont);
  const int ipOffset = 61 + bodyLineHeight + 8;
  const int textMaxWidth = std::max(1, qrX - textX - 20);
  const int smallTextFont = systemFontIdForPointSize(8);
  const std::string shownStep1 = renderer.text.truncate(
      labelFont, LanguageManager::translateText("STEP 1"), textMaxWidth, EpdFontFamily::BOLD);
  const std::string shownJoinWifi = renderer.text.truncate(
      titleFont, LanguageManager::translateText("Join WiFi"), textMaxWidth, EpdFontFamily::BOLD);
  const std::string shownStep2 = renderer.text.truncate(
      labelFont, LanguageManager::translateText("STEP 2"), textMaxWidth, EpdFontFamily::BOLD);
  const std::string shownOpenTransfer = renderer.text.truncate(
      titleFont, LanguageManager::translateText("Open Transfer"), textMaxWidth, EpdFontFamily::BOLD);

  renderer.text.render(labelFont, textX, wifiY, shownStep1.c_str(), true, EpdFontFamily::BOLD);
  renderer.text.render(titleFont, textX, wifiY + 24, shownJoinWifi.c_str(), true, EpdFontFamily::BOLD);
  const std::string shownSsid = renderer.text.truncate(bodyFont, connectedSSID.c_str(), textMaxWidth);
  const std::string shownIp = renderer.text.truncate(smallTextFont, connectedIP.c_str(), textMaxWidth);
  renderer.text.render(bodyFont, textX, wifiY + 61, shownSsid.c_str(), true);
  renderer.text.render(smallTextFont, textX, wifiY + ipOffset, shownIp.c_str());
  drawQRCode(qrX, wifiY, "WIFI:S:" + connectedSSID + ";;");

  renderer.text.render(labelFont, textX, webY, shownStep2.c_str(), true, EpdFontFamily::BOLD);
  renderer.text.render(titleFont, textX, webY + 24, shownOpenTransfer.c_str(), true, EpdFontFamily::BOLD);
  const std::string shownHostname = renderer.text.truncate(bodyFont, hostnameUrl.c_str(), textMaxWidth);
  const std::string shownWebIp = renderer.text.truncate(smallTextFont, ipUrl.c_str(), textMaxWidth);
  renderer.text.render(bodyFont, textX, webY + 61, shownHostname.c_str(), true);
  renderer.text.render(smallTextFont, textX, webY + ipOffset, shownWebIp.c_str());
  drawQRCode(qrX, webY, hostnameUrl);

  auto labels = mappedInput.mapLabels("« Back", "", "", "");
}
