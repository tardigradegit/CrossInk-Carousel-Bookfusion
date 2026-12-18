#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "components/themes/lyra/LyraCarouselTheme.h"

class GfxRenderer;

// Flow ("iPod-style") carousel theme. Inherits LyraTheme wholesale and only
// overrides the home-screen recent-book carousel. Ported from the Lua-fork
// FlowTheme; date / today-clock / per-book reading-time chrome have been
// removed because their stats subsystems do not exist in this firmware.
namespace LyraFlowMetrics {
constexpr ThemeMetrics values = [] {
  ThemeMetrics v = LyraMetrics::values;
  // X3-tuned values: cover (392 tall) + tight progress bar + title + author.
  // The rect bottom is laid out to match the home menu icon-strip top
  // (HomeActivity computes that at pageHeight − buttonHintsHeight − 16 −
  // iconCellSize = 792 − 40 − 16 − 56 = 680; with topPadding = 41 the rect
  // height that aligns to it is 680 − 41 = 639). Centering title/author
  // inside the rect therefore equals centering them between the time row
  // and the menu icon-strip top.
  v.homeCoverHeight = 480;       // matches the 3-cover variant's center cover height.
                                 // Bumped 392 → 480 so thumbs are generated FRESH
                                 // from the original EPUB cover at the larger size,
                                 // giving a sharper image than upscaling the old
                                 // 392-tall thumb at render time. First home enter
                                 // after upgrade will regenerate all thumbs once.
  v.homeCoverTileHeight = 639;
  v.homeRecentBooksCount = 5;    // upper bound for both Flow layouts: the
                                 // 5-cover variant uses all 5; the 3-cover
                                 // variant ignores idx3 and idx5 at draw time.
                                 // Keeping the cap at 5 means switching from
                                 // 3 → 5 instantly fills out all five covers
                                 // instead of leaving two empty slots until
                                 // the next home re-enter.
  v.homeTopPadding = 41;         // header height unchanged from X4 — battery icon at
                                 // y+5 doesn't need more vertical room on the wider
                                 // panel, and keeping the header tight preserves
                                 // menu space below the (taller) carousel.
  v.homeMenuTopOffset = 16;      // No more time-read line under the cover, so
                                 // this gap collapses to a standard 16 px
                                 // (matches metrics.verticalSpacing).
  return v;
}();
}  // namespace LyraFlowMetrics

class LyraFlowTheme : public LyraCarouselTheme {
 public:
  void drawRecentBookCover(GfxRenderer& renderer, Rect rect, const std::vector<RecentBook>& recentBooks,
                           int selectorIndex, bool& coverRendered, bool& coverBufferStored, bool& bufferRestored,
                           const std::function<bool()>& storeCoverBuffer, const BookReadingStats* stats = nullptr,
                           float progressPercent = -1.0f,
                           const GlobalReadingStats* = nullptr, const char* = nullptr) const override;
 private:
  mutable int cachedCenterCoverX = 0;
  mutable int cachedCenterCoverY = 0;
  mutable int cachedActualCoverWidth = 0;
  mutable int cachedActualCoverHeight = 0;

};
