#pragma once
#include <vector>

#include "../Activity.h"
#include "BookReadingStats.h"
#include "GlobalReadingStats.h"
#include "RecentBooksStore.h"

// Home supplies the selected book and its current stats. Keep a stable
// snapshot of the navigation order while the stats view is open.
class FlowStatsActivity final : public Activity {
  std::vector<RecentBook> nav;
  BookReadingStats currentStats;
  GlobalReadingStats globalStats;
  int currentIndex = 0;
  float currentProgressPercent = -1.0f;

  void moveBy(int delta);

 public:
  FlowStatsActivity(GfxRenderer& renderer, MappedInputManager& mappedInput, const RecentBook& book,
                    const BookReadingStats& stats, const GlobalReadingStats& global)
      : Activity("FlowStats", renderer, mappedInput), nav(1, book), currentStats(stats), globalStats(global) {}

  void onEnter() override;
  void loop() override;
  void render(RenderLock&&) override;
  bool allowPowerAsConfirmInReaderMode() const override { return true; }
};
