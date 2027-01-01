#include "StatisticsChartData.h"

#include <algorithm>
#include <map>

namespace StatisticsChartData {
namespace {
bool validDate(uint32_t date) {
  return date >= 20000101U && date <= 99991231U && readingDayToDate(readingDateToDay(date)) == date;
}
}

Snapshot build(const std::vector<ReadingHistoryEntry>& history,
               const std::vector<ReadingHistoryBookEntry>& books, uint32_t rtcDate, unsigned goalMinutes) {
  Snapshot result;
  result.rtcAvailable = validDate(rtcDate);
  result.referenceDate = result.rtcAvailable ? rtcDate : 0;
  if (!result.rtcAvailable) {
    for (const auto& entry : history)
      if (validDate(entry.dateKey)) result.referenceDate = std::max(result.referenceDate, entry.dateKey);
    for (const auto& entry : books)
      if (validDate(entry.dateKey)) result.referenceDate = std::max(result.referenceDate, entry.dateKey);
  }
  result.dailyGoalMs = static_cast<uint64_t>(goalMinutes) * 60000ULL;
  if (!result.referenceDate) return result;
  result.referenceDay = readingDateToDay(result.referenceDate);
  const int weekday = static_cast<int>(((result.referenceDay + 3) % 7 + 7) % 7);
  result.weekStart = result.referenceDay - weekday;
  constexpr int windows[] = {28, 14, 7};
  for (const auto& entry : history) {
    if (!validDate(entry.dateKey)) continue;
    const int64_t day = readingDateToDay(entry.dateKey);
    const int64_t age = result.referenceDay - day;
    if (age < 0) continue;  // Do not count future-dated records against today's goal.
    if (age < 28) result.daily[27 - age] += entry.readingTimeMs;
    if (day >= result.weekStart && day < result.weekStart + 7) result.week[day - result.weekStart] += entry.readingTimeMs;
    for (int i = 0; i < 3; ++i) {
      if (age < windows[i]) result.totals[i] += entry.readingTimeMs;
      else if (age < 2 * windows[i]) result.previous[i] += entry.readingTimeMs;
    }
  }
  std::map<std::string, uint64_t> bookTimes;
  for (const auto& entry : books) {
    if (!validDate(entry.dateKey) || entry.bookPath.empty() || !entry.readingTimeMs) continue;
    const int64_t age = result.referenceDay - readingDateToDay(entry.dateKey);
    if (age >= 0 && age < 7) {
      bookTimes[entry.bookPath] += entry.readingTimeMs;
      result.bookTotalMs += entry.readingTimeMs;
    } else if (age >= 7 && age < 14) result.bookPreviousMs += entry.readingTimeMs;
  }
  std::vector<Book> ranking;
  ranking.reserve(bookTimes.size());
  for (const auto& entry : bookTimes) ranking.push_back({entry.first, entry.second});
  std::sort(ranking.begin(), ranking.end(), [](const Book& a, const Book& b) {
    return a.timeMs != b.timeMs ? a.timeMs > b.timeMs : a.cachePath < b.cachePath;
  });
  for (size_t i = 0; i < std::min(ranking.size(), result.books.size()); ++i) result.books[i] = std::move(ranking[i]);
  return result;
}

Snapshot preview() {
  std::vector<ReadingHistoryEntry> history;
  std::vector<ReadingHistoryBookEntry> books;
  const int64_t last = readingDateToDay(20261223);
  constexpr unsigned minutes[] = {12, 26, 18, 32, 8, 0, 24, 16, 38, 20, 12, 14, 29, 22};
  for (int i = 55; i >= 0; --i) history.push_back({readingDayToDate(last - i), minutes[i % 14] * 60000U});
  constexpr unsigned bookMinutes[] = {50, 39, 28, 17, 12, 8};
  for (int i = 0; i < kTopBookCount; ++i)
    books.push_back({20261223, bookMinutes[i] * 60000U, std::to_string(i)});
  return build(history, books, 20261223, 25);
}
}
