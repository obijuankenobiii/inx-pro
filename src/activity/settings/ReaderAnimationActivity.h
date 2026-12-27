#pragma once

#include <functional>
#include <string>
#include <vector>

#include "activity/ActivityWithSubactivity.h"

class ReaderAnimationActivity final : public ActivityWithSubactivity {
 public:
  ReaderAnimationActivity(GfxRenderer& renderer, MappedInputManager& mappedInput, std::function<void()> onClose);

  void onEnter() override;
  void loop() override;

 private:
  void renderPage();
  void render();
  void openSelector(int row);
  void renderSelector();
  void handleSelectorInput();
  void close();

  std::function<void()> onClose_;
  bool selectorOpen_ = false;
  std::string selectorTitle_;
  std::vector<std::string> selectorOptions_;
  std::function<void(int)> selectorCommit_;
  int selectorSelected_ = 0;
  int selectorScroll_ = 0;
};
