#pragma once

#include <functional>

#include "activity/Activity.h"
#include "SettingsListLayout.h"
#include "state/HomeTheme.h"

class BaseTodaysReadingActivity final : public Activity {
 public:
  using ApplyCallback = std::function<void(HomeTheme::TodaysReadingStyle, bool)>;

  BaseTodaysReadingActivity(GfxRenderer& renderer, MappedInputManager& mappedInput,
                            HomeTheme::TodaysReadingStyle style, bool showProgress, ApplyCallback onApply,
                            std::function<void()> onBack)
      : Activity("BaseTodaysReading", renderer, mappedInput), style_(style), showProgress_(showProgress),
        onApply_(std::move(onApply)), onBack_(std::move(onBack)) {}

  void onEnter() override;
  void loop() override;

 private:
  HomeTheme::TodaysReadingStyle style_ = HomeTheme::TodaysReadingStyle::Activity;
  bool stylePopup_ = false;
  bool showProgress_ = true;
  int contentTop_ = 0;
  ApplyCallback onApply_;
  std::function<void()> onBack_;

  void render();
  void renderStylePopup();
  void close();
  void handleTouch(int x, int y);
};
