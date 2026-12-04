/**
 * @file KOReaderSyncClient.cpp
 * @brief Definitions for KOReaderSyncClient using native esp_http_client.
 */

#include "KOReaderSyncClient.h"

#include <Arduino.h>
#include <ArduinoJson.h>
#include <HardwareSerial.h>
#include <Utf8.h>

#include <ctime>
#include <algorithm>
#include <cstdio>
#include <sstream>

#include "KOReaderCredentialStore.h"
#include <MD5Builder.h>
#ifndef SIMULATOR
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
#include "sha/sha_core.h"
#else
#include "mbedtls/sha256.h"
#endif
#endif
#ifndef SIMULATOR
#include "esp_http_client.h"
#include <esp_heap_caps.h>

extern "C" {
extern esp_err_t esp_crt_bundle_attach(void* conf);
}
#endif

int KOReaderSyncClient::lastHttpCode = 0;

namespace {

constexpr char DEVICE_NAME[] = "CrossPoint";
constexpr char DEVICE_ID[] = "crosspoint-reader";
// KOReader responses are accumulated by the event handler, so the transport
// buffers can stay small and leave more internal DRAM available for TLS.
constexpr int HTTP_BUF_SIZE = 1024;
// mbedTLS working buffers are PSRAM-backed on PSRAM targets. Keep a
// conservative internal-heap floor for Wi-Fi/lwIP and small TLS metadata, but
// do not reject a request merely because the old all-internal 55 KB threshold
// is unavailable.
constexpr uint32_t MIN_HEAP_FOR_TLS = 32000;
constexpr size_t METADATA_FIELD_MAX_BYTES = 512;
constexpr size_t CLIPPING_BATCH_SIZE = 50;

bool hasTlsHeap(const char* operation) {
#ifdef SIMULATOR
  (void)operation;
  return true;
#else
  const size_t internalFree = heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
  const size_t internalLargest = heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
  const size_t psramFree = heap_caps_get_free_size(MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
#if FREEINK_DEVICE_PICCO
  INX_SERIAL.printf("[%lu] [PICCO][KOSYNC][RAM] op=%s internal=%u largest=%u psram=%u threshold=%u\n", millis(),
                    operation ? operation : "request", static_cast<unsigned>(internalFree),
                    static_cast<unsigned>(internalLargest), static_cast<unsigned>(psramFree),
                    static_cast<unsigned>(MIN_HEAP_FOR_TLS));
#endif
  if (internalFree < MIN_HEAP_FOR_TLS) {
    INX_SERIAL.printf("[%lu] [KOSync] Insufficient internal heap for TLS: %u bytes free\n", millis(),
                      static_cast<unsigned>(internalFree));
    return false;
  }
  return true;
#endif
}

std::string stableStatsDeviceId() {
#ifdef SIMULATOR
  return "crosspoint-simulator";
#else
  char id[48];
  const uint64_t mac = ESP.getEfuseMac();
  snprintf(id, sizeof(id), "crosspoint-%012llx", static_cast<unsigned long long>(mac & 0xFFFFFFFFFFFFULL));
  return id;
#endif
}

std::string md5Hex(const std::string& value) {
  MD5Builder md5;
  md5.begin();
  md5.add(value.c_str());
  md5.calculate();
  return std::string(md5.toString().c_str());
}

std::string clippingId(const KOReaderClipping& clipping) {
  const std::string seed = std::to_string(clipping.createdAt) + clipping.text;
#ifdef SIMULATOR
  return md5Hex(seed).substr(0, 16);
#else
  unsigned char digest[32] = {};
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
  // ESP32-S31 ships the mbedTLS 4/PSA headers without the legacy
  // mbedtls/sha256.h compatibility header.  The SDK SHA engine provides the
  // same SHA-256 result without allocating a legacy context.
  esp_sha(SHA2_256, reinterpret_cast<const unsigned char*>(seed.data()), seed.size(), digest);
#else
  mbedtls_sha256_context context;
  mbedtls_sha256_init(&context);
  if (mbedtls_sha256_starts(&context, 0) != 0 ||
      mbedtls_sha256_update(&context, reinterpret_cast<const unsigned char*>(seed.data()), seed.size()) != 0 ||
      mbedtls_sha256_finish(&context, digest) != 0) {
    mbedtls_sha256_free(&context);
    return "";
  }
  mbedtls_sha256_free(&context);
#endif
  char id[17] = {};
  for (size_t i = 0; i < 8; ++i) {
    snprintf(id + i * 2, 3, "%02x", digest[i]);
  }
  return id;
#endif
}

KOReaderSyncClient::Error errorForHttpCode(const int httpCode) {
  if (httpCode == 401) return KOReaderSyncClient::AUTH_FAILED;
  if (httpCode == 404) return KOReaderSyncClient::NOT_FOUND;
  if (httpCode < 0) return KOReaderSyncClient::NETWORK_ERROR;
  return KOReaderSyncClient::SERVER_ERROR;
}

bool hasStatsCounterAck(const std::string& responseBody) {
  JsonDocument doc;
  if (deserializeJson(doc, responseBody)) {
    return false;
  }
  return (doc["counter_ids"] | 0) == 1;
}

void addMetadataField(JsonObject& metadata, const char* key, std::string value) {
  if (value.empty()) {
    return;
  }
  utf8TruncateBytes(value, METADATA_FIELD_MAX_BYTES);
  metadata[key] = value;
}

#ifndef SIMULATOR

struct KoreaderCtx {
  std::string* responseBody;
};

esp_err_t koreaderEventHandler(esp_http_client_event_t* event) {
#if FREEINK_DEVICE_PICCO
  if (event->event_id == HTTP_EVENT_ERROR || event->event_id == HTTP_EVENT_ON_CONNECTED ||
      event->event_id == HTTP_EVENT_ON_FINISH || event->event_id == HTTP_EVENT_DISCONNECTED) {
    INX_SERIAL.printf("[%lu] [PICCO][KOSYNC][HTTP] event=%d\n", millis(), static_cast<int>(event->event_id));
  }
#endif
  if (event->event_id == HTTP_EVENT_ON_DATA && event->data && event->data_len > 0) {
    auto* ctx = static_cast<KoreaderCtx*>(event->user_data);
    if (ctx && ctx->responseBody) {
      ctx->responseBody->append(static_cast<const char*>(event->data), event->data_len);
    }
  }
  return ESP_OK;
}

int doRequest(const std::string& url, const std::string& method, const std::string* body, std::string* responseBody) {
  const unsigned long requestStartedAt = millis();
#if FREEINK_DEVICE_PICCO
  INX_SERIAL.printf("[%lu] [PICCO][KOSYNC][HTTP] start method=%s url=%s body_bytes=%u heap=%u\n", requestStartedAt,
                    method.c_str(), url.c_str(), static_cast<unsigned>(body ? body->size() : 0),
                    static_cast<unsigned>(ESP.getFreeHeap()));
#endif
  KoreaderCtx ctx = {responseBody};
  esp_http_client_config_t cfg = {};
  cfg.url = url.c_str();
  cfg.event_handler = koreaderEventHandler;
  cfg.user_data = &ctx;
  cfg.timeout_ms = 15000;
  cfg.crt_bundle_attach = esp_crt_bundle_attach;
  cfg.keep_alive_enable = false;
  cfg.buffer_size = HTTP_BUF_SIZE;
  cfg.buffer_size_tx = HTTP_BUF_SIZE;
  cfg.disable_auto_redirect = false;
  cfg.username = KOREADER_STORE.getUsername().c_str();
  cfg.password = KOREADER_STORE.getPassword().c_str();
  cfg.auth_type = HTTP_AUTH_TYPE_BASIC;

  esp_http_client_handle_t client = esp_http_client_init(&cfg);
  if (!client) {
    INX_SERIAL.printf("[%lu] [KOSync] Failed to init HTTP client\n", millis());
#if FREEINK_DEVICE_PICCO
    INX_SERIAL.printf("[%lu] [PICCO][KOSYNC][HTTP] init-failed elapsed=%lu heap=%u\n", millis(),
                      millis() - requestStartedAt, static_cast<unsigned>(ESP.getFreeHeap()));
#endif
    return -1;
  }

  esp_http_client_set_header(client, "Accept", "application/vnd.koreader.v1+json");
  esp_http_client_set_header(client, "x-auth-user", KOREADER_STORE.getUsername().c_str());
  esp_http_client_set_header(client, "x-auth-key", KOREADER_STORE.getMd5Password().c_str());

  if (method == "POST") {
    esp_http_client_set_method(client, HTTP_METHOD_POST);
  } else if (method == "PUT") {
    esp_http_client_set_method(client, HTTP_METHOD_PUT);
  } else {
    esp_http_client_set_method(client, HTTP_METHOD_GET);
  }

  if (body) {
    esp_http_client_set_header(client, "Content-Type", "application/json");
    esp_http_client_set_post_field(client, body->c_str(), body->size());
  }

  esp_err_t err = esp_http_client_perform(client);
  const int status = esp_http_client_get_status_code(client);
  KOReaderSyncClient::lastHttpCode = status;
  if (err != ESP_OK) {
    INX_SERIAL.printf("[%lu] [KOSync] perform failed: %s status=%d\n", millis(), esp_err_to_name(err), status);
#if FREEINK_DEVICE_PICCO
    INX_SERIAL.printf("[%lu] [PICCO][KOSYNC][HTTP] failed elapsed=%lu err=%s status=%d response_bytes=%u heap=%u\n",
                      millis(), millis() - requestStartedAt, esp_err_to_name(err), status,
                      static_cast<unsigned>(responseBody ? responseBody->size() : 0),
                      static_cast<unsigned>(ESP.getFreeHeap()));
#endif
    esp_http_client_cleanup(client);
    return -1;
  }

#if FREEINK_DEVICE_PICCO
  INX_SERIAL.printf("[%lu] [PICCO][KOSYNC][HTTP] complete elapsed=%lu status=%d response_bytes=%u heap=%u\n", millis(),
                    millis() - requestStartedAt, status, static_cast<unsigned>(responseBody ? responseBody->size() : 0),
                    static_cast<unsigned>(ESP.getFreeHeap()));
#endif
  esp_http_client_cleanup(client);
  return status;
}

#else

int doRequest(const std::string& url, const std::string& method, const std::string* body, std::string* responseBody) {
  (void)url;
  (void)method;
  (void)body;
  (void)responseBody;
  INX_SERIAL.printf("[%lu] [KOSync] Simulator does not support KOReaderSync HTTP requests\n", millis());
  return -1;
}

#endif

}

KOReaderSyncClient::Error KOReaderSyncClient::authenticate() {
  lastHttpCode = 0;
  if (!KOREADER_STORE.hasCredentials()) {
    INX_SERIAL.printf("[%lu] [KOSync] No credentials configured\n", millis());
    return NO_CREDENTIALS;
  }

  std::string url = KOREADER_STORE.getBaseUrl() + "/users/auth";
  if (!hasTlsHeap("authenticate")) return LOW_MEMORY;

  const int httpCode = doRequest(url, "GET", nullptr, nullptr);
  INX_SERIAL.printf("[%lu] [KOSync] Auth response: %d\n", millis(), httpCode);

  if (httpCode == 200) {
    return OK;
  } else if (httpCode == 401) {
    return AUTH_FAILED;
  } else if (httpCode == 404) {
    return NOT_FOUND;
  } else if (httpCode < 0) {
    return NETWORK_ERROR;
  }
  return SERVER_ERROR;
}

KOReaderSyncClient::Error KOReaderSyncClient::createUser() {
  lastHttpCode = 0;
  if (!KOREADER_STORE.hasCredentials()) {
    INX_SERIAL.printf("[%lu] [KOSync] No credentials configured\n", millis());
    return NO_CREDENTIALS;
  }

  const std::string url = KOREADER_STORE.getBaseUrl() + "/users/create";
  if (!hasTlsHeap("create-user")) return LOW_MEMORY;

  JsonDocument doc;
  doc["username"] = KOREADER_STORE.getUsername();
  doc["password"] = KOREADER_STORE.getMd5Password();
  std::string body;
  serializeJson(doc, body);

  INX_SERIAL.printf("[%lu] [KOSync] Creating account at %s\n", millis(), url.c_str());
  const int httpCode = doRequest(url, "POST", &body, nullptr);
  INX_SERIAL.printf("[%lu] [KOSync] Create user response: %d\n", millis(), httpCode);

  if (httpCode >= 200 && httpCode < 300) {
    return OK;
  }
  if (httpCode == 402) {
    return USER_EXISTS;
  }
  if (httpCode < 0) {
    return NETWORK_ERROR;
  }
  return SERVER_ERROR;
}

KOReaderSyncClient::Error KOReaderSyncClient::getProgress(const std::string& documentHash,
                                                          KOReaderProgress& outProgress) {
  lastHttpCode = 0;
  if (!KOREADER_STORE.hasCredentials()) {
    INX_SERIAL.printf("[%lu] [KOSync] No credentials configured\n", millis());
    return NO_CREDENTIALS;
  }

  std::string url = KOREADER_STORE.getBaseUrl() + "/syncs/progress/" + documentHash;
  if (!hasTlsHeap("get-progress")) return LOW_MEMORY;

  std::string responseBody;
  const int httpCode = doRequest(url, "GET", nullptr, &responseBody);

  if (httpCode == 200) {
    JsonDocument doc;
    const DeserializationError error = deserializeJson(doc, responseBody);

    if (error) {
      INX_SERIAL.printf("[%lu] [KOSync] JSON parse failed: %s\n", millis(), error.c_str());
      return JSON_ERROR;
    }

    outProgress.document = documentHash;
    outProgress.progress = doc["progress"].as<std::string>();
    outProgress.percentage = doc["percentage"].as<float>();
    outProgress.device = doc["device"].as<std::string>();
    outProgress.deviceId = doc["device_id"].as<std::string>();
    outProgress.timestamp = doc["timestamp"].as<int64_t>();

    INX_SERIAL.printf("[%lu] [KOSync] Got progress: %.2f%% at %s\n", millis(), outProgress.percentage * 100,
                  outProgress.progress.c_str());
    return OK;
  }

  INX_SERIAL.printf("[%lu] [KOSync] Get progress response: %d\n", millis(), httpCode);

  if (httpCode == 401) {
    return AUTH_FAILED;
  } else if (httpCode == 404) {
    return NOT_FOUND;
  } else if (httpCode < 0) {
    return NETWORK_ERROR;
  }
  return SERVER_ERROR;
}

KOReaderSyncClient::Error KOReaderSyncClient::updateProgress(const KOReaderProgress& progress) {
  lastHttpCode = 0;
  if (!KOREADER_STORE.hasCredentials()) {
    INX_SERIAL.printf("[%lu] [KOSync] No credentials configured\n", millis());
    return NO_CREDENTIALS;
  }

  std::string url = KOREADER_STORE.getBaseUrl() + "/syncs/progress";
  if (!hasTlsHeap("update-progress")) return LOW_MEMORY;

  JsonDocument doc;
  doc["document"] = progress.document;
  doc["progress"] = progress.progress;
  doc["percentage"] = progress.percentage;
  doc["device"] = DEVICE_NAME;
  doc["device_id"] = DEVICE_ID;

  if (!progress.title.empty() || !progress.authors.empty() || !progress.filename.empty()) {
    JsonObject metadata = doc["metadata"].to<JsonObject>();
    addMetadataField(metadata, "filename", progress.filename);
    addMetadataField(metadata, "title", progress.title);
    addMetadataField(metadata, "authors", progress.authors);
  }

  std::string body;
  serializeJson(doc, body);

  INX_SERIAL.printf("[%lu] [KOSync] Request body: %s\n", millis(), body.c_str());

  const int httpCode = doRequest(url, "PUT", &body, nullptr);
  INX_SERIAL.printf("[%lu] [KOSync] Update progress response: %d\n", millis(), httpCode);

  if (httpCode == 200 || httpCode == 202) {
    return OK;
  } else if (httpCode == 401) {
    return AUTH_FAILED;
  } else if (httpCode == 404) {
    return NOT_FOUND;
  } else if (httpCode < 0) {
    return NETWORK_ERROR;
  }
  return SERVER_ERROR;
}

KOReaderSyncClient::Error KOReaderSyncClient::getClippings(const std::string& documentHash,
                                                           std::vector<KOReaderClipping>& outClippings) {
  outClippings.clear();
  lastHttpCode = 0;
  if (!KOREADER_STORE.hasCredentials()) return NO_CREDENTIALS;
  if (!hasTlsHeap("get-clippings")) return LOW_MEMORY;

  uint64_t cursor = 0;
  for (int request = 0; request < 64; ++request) {
    const std::string url = KOREADER_STORE.getBaseUrl() + "/api/v1/clippings/" + documentHash +
                            "?cursor=" + std::to_string(cursor) + "&limit=50&format=reader";
    std::string responseBody;
    const int httpCode = doRequest(url, "GET", nullptr, &responseBody);
    if (httpCode != 200) {
      INX_SERIAL.printf("[%lu] [KOSync][CLIPPINGS] fetch response=%d cursor=%llu\n", millis(), httpCode,
                        static_cast<unsigned long long>(cursor));
      return errorForHttpCode(httpCode);
    }

    JsonDocument doc;
    const DeserializationError parseError = deserializeJson(doc, responseBody);
    if (parseError) {
      INX_SERIAL.printf("[%lu] [KOSync][CLIPPINGS] fetch JSON error=%s\n", millis(), parseError.c_str());
      return JSON_ERROR;
    }

    JsonArray items = doc["items"].as<JsonArray>();
    for (JsonObject item : items) {
      KOReaderClipping clipping;
      clipping.id = item["id"].as<std::string>();
      clipping.spine = item["spine"] | 0;
      clipping.startPage = item["start_page"] | 0;
      clipping.endPage = item["end_page"] | clipping.startPage;
      clipping.startWord = item["start_word"] | 0xFFFF;
      clipping.endWord = item["end_word"] | 0xFFFF;
      clipping.chapter = item["chapter"].as<std::string>();
      clipping.text = item["text"].as<std::string>();
      clipping.note = item["note"].as<std::string>();
      clipping.createdAt = item["created_at"] | 0;
      clipping.updatedAt = item["updated_at"] | clipping.createdAt;
      clipping.deleted = (item["deleted"] | 0) != 0;
      if (!clipping.id.empty() || !clipping.text.empty()) {
        outClippings.push_back(std::move(clipping));
      }
    }

    const bool more = (doc["more"] | false);
    if (!more) break;
    const uint64_t nextCursor = doc["cursor"] | (doc["until"] | cursor);
    if (nextCursor <= cursor) break;
    cursor = nextCursor;
  }

  INX_SERIAL.printf("[%lu] [KOSync][CLIPPINGS] fetched=%u\n", millis(),
                    static_cast<unsigned>(outClippings.size()));
  return OK;
}

std::string KOReaderSyncClient::clippingIdFor(const KOReaderClipping& clipping) {
  return clippingId(clipping);
}

KOReaderSyncClient::Error KOReaderSyncClient::updateClippings(
    const std::string& documentHash, const std::vector<KOReaderClipping>& clippings) {
  lastHttpCode = 0;
  if (!KOREADER_STORE.hasCredentials()) return NO_CREDENTIALS;
  if (!hasTlsHeap("upload-clippings")) return LOW_MEMORY;

  if (clippings.empty()) {
    return OK;
  }

  const std::string url = KOREADER_STORE.getBaseUrl() + "/api/v1/clippings/" + documentHash;
  for (size_t offset = 0; offset < clippings.size(); offset += CLIPPING_BATCH_SIZE) {
    JsonDocument doc;
    JsonArray items = doc["items"].to<JsonArray>();
    const size_t end = std::min(clippings.size(), offset + CLIPPING_BATCH_SIZE);
    for (size_t i = offset; i < end; ++i) {
      const KOReaderClipping& clipping = clippings[i];
      JsonObject item = items.add<JsonObject>();
      const std::string id = clipping.id.empty() ? clippingId(clipping) : clipping.id;
      if (id.empty()) continue;
      item["id"] = id;
      if (clipping.deleted) {
        item["deleted"] = 1;
        continue;
      }
      item["spine"] = clipping.spine;
      item["start_page"] = clipping.startPage;
      item["end_page"] = clipping.endPage;
      if (clipping.startWord != 0xFFFF) item["start_word"] = clipping.startWord;
      if (clipping.endWord != 0xFFFF) item["end_word"] = clipping.endWord;
      item["text"] = clipping.text;
      if (!clipping.chapter.empty()) item["chapter"] = clipping.chapter;
      if (!clipping.note.empty()) item["note"] = clipping.note;
      item["created_at"] = clipping.createdAt;
    }

    std::string body;
    serializeJson(doc, body);
    std::string responseBody;
    const int httpCode = doRequest(url, "PUT", &body, &responseBody);
    if (httpCode != 200 && httpCode != 202) {
      INX_SERIAL.printf("[%lu] [KOSync][CLIPPINGS] upload response=%d batch=%u\n", millis(), httpCode,
                        static_cast<unsigned>(items.size()));
      return errorForHttpCode(httpCode);
    }
  }

  INX_SERIAL.printf("[%lu] [KOSync][CLIPPINGS] uploaded=%u\n", millis(),
                    static_cast<unsigned>(clippings.size()));
  return OK;
}

KOReaderSyncClient::Error KOReaderSyncClient::updateGlobalStats(const KOReaderGlobalStats& stats) {
  lastHttpCode = 0;
  if (!KOREADER_STORE.hasCredentials()) return NO_CREDENTIALS;
  if (!hasTlsHeap("get-book-stats")) return LOW_MEMORY;

  JsonDocument doc;
  doc["device_id"] = stableStatsDeviceId();
  doc["device"] = DEVICE_NAME;
  doc["counter_id"] = md5Hex(stableStatsDeviceId() + ":global");
  doc["v"] = 5;
  doc["sessions"] = stats.sessions;
  doc["seconds"] = stats.seconds;
  doc["pages"] = stats.pages;
  doc["completed"] = stats.completed;
  JsonArray tod = doc["tod"].to<JsonArray>();
  for (uint32_t value : stats.timeOfDaySeconds) tod.add(value);
  JsonArray dow = doc["dow"].to<JsonArray>();
  for (uint32_t value : stats.dayOfWeekSeconds) dow.add(value);

  std::string body;
  serializeJson(doc, body);
  std::string responseBody;
  const int httpCode = doRequest(KOREADER_STORE.getBaseUrl() + "/api/v1/stats/counters/global", "PUT", &body,
                                 &responseBody);
  INX_SERIAL.printf("[%lu] [KOSync][STATS] global response=%d bytes=%u\n", millis(), httpCode,
                    static_cast<unsigned>(responseBody.size()));
  if (httpCode != 200 && httpCode != 202) return errorForHttpCode(httpCode);
  return hasStatsCounterAck(responseBody) ? OK : JSON_ERROR;
}

KOReaderSyncClient::Error KOReaderSyncClient::updateBookStats(const KOReaderBookStats& stats) {
  lastHttpCode = 0;
  if (!KOREADER_STORE.hasCredentials()) return NO_CREDENTIALS;
  if (!hasTlsHeap("get-global-stats")) return LOW_MEMORY;

  JsonDocument doc;
  doc["device_id"] = stableStatsDeviceId();
  JsonArray items = doc["items"].to<JsonArray>();
  JsonObject item = items.add<JsonObject>();
  item["document"] = stats.document;
  item["counter_id"] = md5Hex(stableStatsDeviceId() + ":book:" + stats.document);
  item["v"] = 5;
  item["sessions"] = stats.sessions;
  item["seconds"] = stats.seconds;
  item["pages"] = stats.pages;
  item["completed"] = stats.completed;
  item["avg_fwd"] = stats.averageForwardSeconds;
  item["pace_n"] = stats.paceSampleCount;
  item["eta"] = stats.etaSeconds;
  item["start_manual"] = false;
  item["finish_manual"] = false;
  item["start_date"] = stats.startDate;
  item["finished_date"] = stats.finishedDate;
  JsonArray tod = item["tod"].to<JsonArray>();
  for (uint32_t value : stats.timeOfDaySeconds) tod.add(value);
  JsonArray dow = item["dow"].to<JsonArray>();
  for (uint32_t value : stats.dayOfWeekSeconds) dow.add(value);

  std::string body;
  serializeJson(doc, body);
  std::string responseBody;
  const int httpCode = doRequest(KOREADER_STORE.getBaseUrl() + "/api/v1/stats/counters/books", "PUT", &body,
                                 &responseBody);
  INX_SERIAL.printf("[%lu] [KOSync][STATS] book response=%d document=%s bytes=%u\n", millis(), httpCode,
                    stats.document.c_str(), static_cast<unsigned>(responseBody.size()));
  if (httpCode != 200 && httpCode != 202) return errorForHttpCode(httpCode);
  return hasStatsCounterAck(responseBody) ? OK : JSON_ERROR;
}

const char* KOReaderSyncClient::errorString(Error error) {
  switch (error) {
    case OK:
      return "Success";
    case NO_CREDENTIALS:
      return "No credentials configured";
    case NETWORK_ERROR:
      return "Network error";
    case AUTH_FAILED:
      return "Authentication failed";
    case SERVER_ERROR:
      return "Server error (try again later)";
    case JSON_ERROR:
      return "JSON parse error";
    case NOT_FOUND:
      return "No progress found (first time reading this book?)";
    case LOW_MEMORY:
      return "Not enough memory for sync - please retry";
    case USER_EXISTS:
      return "Username is already registered";
    default:
      return "Unknown error";
  }
}
