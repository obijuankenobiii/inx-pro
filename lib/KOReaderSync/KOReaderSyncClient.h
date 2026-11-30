#pragma once

/**
 * @file KOReaderSyncClient.h
 * @brief Public interface and types for KOReaderSyncClient.
 */

#include <string>
#include <cstdint>
#include <vector>

/**
 * Progress data from KOReader sync server.
 */
struct KOReaderProgress {
  std::string document;
  std::string progress;
  float percentage;
  std::string device;
  std::string deviceId;
  int64_t timestamp;
  std::string title;
  std::string authors;
  std::string filename;
};

/** One CrossPoint clipping/highlight record. */
struct KOReaderClipping {
  std::string id;
  uint16_t spine = 0;
  uint16_t startPage = 0;
  uint16_t endPage = 0;
  uint16_t startWord = 0xFFFF;
  uint16_t endWord = 0xFFFF;
  std::string chapter;
  std::string text;
  std::string note;
  uint32_t createdAt = 0;
  uint32_t updatedAt = 0;
  bool deleted = false;
};

/** Snapshot of the local book counters accepted by CrossPoint's stats API. */
struct KOReaderBookStats {
  std::string document;
  uint32_t sessions = 0;
  uint32_t seconds = 0;
  uint32_t pages = 0;
  bool completed = false;
  uint32_t averageForwardSeconds = 0;
  uint32_t paceSampleCount = 0;
  uint32_t etaSeconds = 0;
  uint32_t startDate = 0;
  uint32_t finishedDate = 0;
  uint32_t timeOfDaySeconds[4] = {};
  uint32_t dayOfWeekSeconds[7] = {};
};

/** Snapshot of the local aggregate counters accepted by CrossPoint's stats API. */
struct KOReaderGlobalStats {
  uint32_t sessions = 0;
  uint32_t seconds = 0;
  uint32_t pages = 0;
  uint32_t completed = 0;
  uint32_t timeOfDaySeconds[4] = {};
  uint32_t dayOfWeekSeconds[7] = {};
};

/**
 * HTTP client for KOReader sync API.
 *
 * Base URL: https://sync.crosspointreader.com/
 *
 * API Endpoints:
 *   GET /users/auth - Authenticate (validate credentials)
 *   GET /syncs/progress/:document - Get progress for a document
 *   PUT /syncs/progress - Update progress for a document
 *
 * Authentication:
 *   x-auth-user: username
 *   x-auth-key: MD5 hash of password
 */
class KOReaderSyncClient {
 public:
  enum Error {
    OK = 0,
    NO_CREDENTIALS,
    NETWORK_ERROR,
    AUTH_FAILED,
    SERVER_ERROR,
    JSON_ERROR,
    NOT_FOUND,
    LOW_MEMORY,
    USER_EXISTS
  };

  /**
   * Authenticate with the sync server (validate credentials).
   * @return OK on success, error code on failure
   */
  static Error authenticate();

  /** Register a new account using the stored credentials (POST /users/create). */
  static Error createUser();

  /**
   * Get reading progress for a document.
   * @param documentHash The document hash (from KOReaderDocumentId)
   * @param outProgress Output: the progress data
   * @return OK on success, NOT_FOUND if no progress exists, error code on failure
   */
  static Error getProgress(const std::string& documentHash, KOReaderProgress& outProgress);

  /**
   * Update reading progress for a document.
   * @param progress The progress data to upload
   * @return OK on success, error code on failure
   */
  static Error updateProgress(const KOReaderProgress& progress);

  /** Fetch all clippings changed on the server for a document. */
  static Error getClippings(const std::string& documentHash, std::vector<KOReaderClipping>& outClippings);

  /** Upload local clipping snapshots in server-sized batches. */
  static Error updateClippings(const std::string& documentHash,
                               const std::vector<KOReaderClipping>& clippings);

  /** Return the deterministic CrossPoint clipping id for a clipping payload. */
  static std::string clippingIdFor(const KOReaderClipping& clipping);

  /** Upload this device's global reading-statistics snapshot. */
  static Error updateGlobalStats(const KOReaderGlobalStats& stats);

  /** Upload this device's per-book reading-statistics snapshot. */
  static Error updateBookStats(const KOReaderBookStats& stats);

  /**
   * Get human-readable error message.
   */
  static const char* errorString(Error error);

  /** HTTP status code from the last request, for diagnostics. */
  static int lastHttpCode;
};
