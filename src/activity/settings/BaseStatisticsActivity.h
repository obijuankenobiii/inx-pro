#pragma once

#include <functional>

#include "activity/Activity.h"
#include "SettingsListLayout.h"
#include "state/HomeTheme.h"

class BaseStatisticsActivity final : public Activity {
 public:
  using ApplyCallback = std::function<void(HomeTheme::StatisticsStyle, bool)>;

  BaseStatisticsActivity(GfxRenderer& renderer, MappedInputManager& mappedInput, HomeTheme::StatisticsStyle style, bool showSummary,
                         ApplyCallback onApply,
                         std::function<void()> onBack)
      : Activity("BaseStatistics", renderer, mappedInput), style_(style), showSummary_(showSummary),
        onApply_(std::move(onApply)),
        onBack_(std::move(onBack)) {}

  void onEnter() override;
  void loop() override;

 private:
  static constexpr int kRowHeight = SettingsListLayout::kRowHeight;

  bool stylePopup_ = false;
  HomeTheme::StatisticsStyle style_ = HomeTheme::StatisticsStyle::BarChart;
  int styleScroll_ = 0;
  bool showSummary_ = true;
  ApplyCallback onApply_;
  std::function<void()> onBack_;

  void render();
  void renderStylePopup();
  void close();
  void handleTouch(int x, int y);
};
