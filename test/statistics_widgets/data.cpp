#include "activity/page/components/widget/StatisticsChartData.h"
#include <cassert>
#include <climits>
#include <iostream>

using namespace StatisticsChartData;
int main() {
  auto empty = build({}, {}, 0, 0);
  assert(empty.referenceDate == 0 && empty.dailyGoalMs == 0);
  auto today = build({}, {}, 20240229, 30);
  assert(today.referenceDate == 20240229 && today.rtcAvailable && today.dailyGoalMs == 1800000);
  const int64_t last = readingDateToDay(20240103);
  std::vector<ReadingHistoryEntry> history;
  for (int age = 0; age < 57; ++age) history.push_back({readingDayToDate(last - age), 60000});
  history.push_back({20240104, UINT_MAX}); // Future records must be excluded.
  history.push_back({20230229, UINT_MAX}); // Invalid civil date, not a new anchor.
  history.push_back({20241301, UINT_MAX});
  auto data = build(history, {}, 20240103, 1);
  assert(data.totals[0] == 28 * 60000 && data.previous[0] == 28 * 60000);
  assert(data.totals[1] == 14 * 60000 && data.previous[1] == 14 * 60000);
  assert(data.totals[2] == 7 * 60000 && data.previous[2] == 7 * 60000);
  assert(readingDayToDate(data.weekStart) == 20240101);
  assert(data.week[0] == 60000 && data.week[2] == 60000 && data.week[3] == 0);
  auto fallback = build({{20240102, 60000}, {20231231, 30000}, {20240102, 20000}, {20240230, UINT_MAX}}, {}, 0, 0);
  assert(!fallback.rtcAvailable && fallback.referenceDate == 20240102);
  assert(fallback.daily[27] == 80000 && fallback.daily[26] == 0 && fallback.daily[25] == 30000);
  auto leap = build({{20240228, 1}, {20240229, 2}, {20240301, 4}}, {}, 20240301, 0);
  assert(leap.daily[25] == 1 && leap.daily[26] == 2 && leap.daily[27] == 4);
  auto wide = build({{20240103, UINT_MAX}, {20240103, UINT_MAX}}, {}, 20240103, 255);
  assert(wide.daily[27] == uint64_t(UINT_MAX) * 2 && wide.totals[0] == uint64_t(UINT_MAX) * 2);
  std::vector<ReadingHistoryBookEntry> books = {
    {20240103, 500, "b"}, {20240102, 600, "b"}, {20240103, 1100, "a"},
    {20240103, 1000, "c"}, {20240103, 900, "d"}, {20240103, 800, "e"},
    {20240103, 700, "f"}, {20240103, 600, "g"},
    {20231226, UINT_MAX, "old"}, {20240104, UINT_MAX, "future"},
    {20240103, UINT_MAX, ""}, {20240230, UINT_MAX, "invalid"}};
  auto ranking = build({}, books, 20240103, 1);
  assert(ranking.books[0].cachePath == "a" && ranking.books[1].cachePath == "b");
  assert(ranking.books[0].timeMs == 1100 && ranking.books[1].timeMs == 1100);
  assert(ranking.books[2].cachePath == "c" && ranking.books[3].cachePath == "d");
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
  static_assert(kTopBookCount == 6);
  assert(ranking.books[4].cachePath == "e" && ranking.books[5].cachePath == "f");
#else
  static_assert(kTopBookCount == 4);
#endif
  const auto sample = preview();
  assert(sample.books.size() == kTopBookCount);
  for (int i = 0; i < kTopBookCount; ++i) {
    assert(!sample.books[i].cachePath.empty() && sample.books[i].timeMs > 0);
    if (i) assert(sample.books[i - 1].timeMs > sample.books[i].timeMs);
  }
  auto bookOnly = build({}, {{20240301, 400, "book"}}, 0, 0);
  assert(bookOnly.referenceDate == 20240301 && bookOnly.books[0].timeMs == 400 && bookOnly.bookTotalMs == 400);
  auto bookWindows = build({}, {{20240103, 1000, "a"}, {20231228, 2000, "b"}, {20231227, 3000, "c"},
                               {20231221, 4000, "d"}, {20231220, 5000, "e"}}, 20240103, 0);
  assert(bookWindows.bookTotalMs == 3000 && bookWindows.bookPreviousMs == 7000);
  std::cout << "Statistics data: windows, duplicates, dates, missing RTC, goals, wide totals and top books passed\n";
}
