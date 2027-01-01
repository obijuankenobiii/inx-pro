#pragma once

/**
 * @file ActivityWithSubactivity.h
 * @brief Public interface and types for ActivityWithSubactivity.
 */

#include <memory>

#include "Activity.h"

class ActivityWithSubactivity : public Activity {
 protected:
  std::unique_ptr<Activity> subActivity = nullptr;
  /** Exits and destroys the current subactivity, if any. */
  void exitActivity();
  /** Replaces the current subactivity with the given one and enters it. */
  void enterNewActivity(Activity* activity);

 public:
  /** Constructs an ActivityWithSubactivity with the given name and dependencies. */
  explicit ActivityWithSubactivity(std::string name, GfxRenderer& renderer, MappedInputManager& mappedInput)
      : Activity(std::move(name), renderer, mappedInput) {}

  /** Forwards the loop call to the active subactivity, if any. */
  void loop() override;
  /** Keeps the parent awake whenever its active subactivity is doing work. */
  bool preventAutoSleep() override { return subActivity && subActivity->preventAutoSleep(); }
  bool ownsPowerButton() const override { return subActivity && subActivity->ownsPowerButton(); }
  bool isSoftLocked() const override { return subActivity && subActivity->isSoftLocked(); }
  bool redrawAfterOverlay() override { return subActivity && subActivity->redrawAfterOverlay(); }
  void onContentViewportChanged() override { if (subActivity) subActivity->onContentViewportChanged(); }
  void suspendForOverlay(bool paused) override { if (subActivity) subActivity->suspendForOverlay(paused); }
  void prepareForSleep() override { if (subActivity) subActivity->prepareForSleep(); }
  bool withStableFrame(const std::function<void()>& draw) override {
    return subActivity ? subActivity->withStableFrame(draw) : Activity::withStableFrame(draw);
  }
  /** Cleans up the current subactivity on exit. */
  void onExit() override;
};
