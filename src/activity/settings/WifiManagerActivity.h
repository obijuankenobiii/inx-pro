#pragma once

#include <functional>

#include "activity/ActivityWithSubactivity.h"

/** Manages saved Wi-Fi networks and the preferred default network. */
class WifiManagerActivity final : public ActivityWithSubactivity {
 public:
  WifiManagerActivity(GfxRenderer& renderer, MappedInputManager& mappedInput, std::function<void()> onBack)
      : ActivityWithSubactivity("WifiManager", renderer, mappedInput), onBack_(std::move(onBack)) {}

  void onEnter() override;
  void onExit() override;
  void loop() override;

 private:
  std::function<void()> onBack_;
  int scrollOffset_ = 0;
  bool wifiSelectionCompleted_ = false;

  void render();
  void startAddNetwork();
  void setDefault(int index);
  void removeNetwork(int index);
};
