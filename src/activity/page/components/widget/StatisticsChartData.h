#pragma once

#include <array>
#include <cstdint>
#include <string>
#include <vector>

#include "state/Statistics.h"

namespace StatisticsChartData {
#if defined(FREEINK_DEVICE_METALIO_EINK4_PLUS) && FREEINK_DEVICE_METALIO_EINK4_PLUS
inline constexpr int kTopBookCount = 6;
#else
inline constexpr int kTopBookCount = 4;
#endif
struct Book {
  std::string cachePath;
  uint64_t timeMs = 0;
};
struct Snapshot {
  uint32_t referenceDate = 0;
  int64_t referenceDay = 0;
  int64_t weekStart = 0;
  bool rtcAvailable = false;
  uint64_t dailyGoalMs = 0;
  std::array<uint64_t, 28> daily{};  // Oldest first, ending on referenceDate.
  std::array<uint64_t, 7> week{};    // Monday first.
  std::array<uint64_t, 3> totals{};  // Last 28, 14, 7 calendar days.
  std::array<uint64_t, 3> previous{};
  uint64_t bookTotalMs = 0;
  uint64_t bookPreviousMs = 0;
  std::array<Book, kTopBookCount> books{};
};
// A missing RTC uses the latest valid recorded date; missing days remain zero.
Snapshot build(const std::vector<ReadingHistoryEntry>& history,
               const std::vector<ReadingHistoryBookEntry>& books, uint32_t rtcDate, unsigned goalMinutes);
Snapshot preview();
}
