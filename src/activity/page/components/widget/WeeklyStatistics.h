#pragma once

#include "state/HomeTheme.h"
#include "StatisticsChartData.h"
#include <array>
#include <string>

class GfxRenderer;

/** Reading-history charts for Home and sleep widgets, with sample data only in previews. */
class WeeklyStatistics final {
 public:
  explicit WeeklyStatistics(GfxRenderer& renderer) : renderer_(renderer) {}

  void render(int x, int y, int width, int height, bool compact = false, HomeTheme::StatisticsStyle style = HomeTheme::StatisticsStyle::BarChart,
              bool showSummary = true) const;
  void preview(int x, int y, int width, int height, bool compact = false, HomeTheme::StatisticsStyle style = HomeTheme::StatisticsStyle::BarChart,
               bool showSummary = true) const;

 private:
  void renderContent(int x, int y, int width, int height, bool sample, bool compact, bool lineChart,
                     bool showSummary) const;

  void renderCard(int x, int y, int width, int height, bool sample, bool compact,
                  HomeTheme::StatisticsStyle style, bool showSummary) const;
  mutable std::array<std::string, StatisticsChartData::kTopBookCount> titlePaths_{};
  mutable std::array<std::string, StatisticsChartData::kTopBookCount> titles_{};
  mutable unsigned long titleLoadedAt_ = 0;
  GfxRenderer& renderer_;
};
