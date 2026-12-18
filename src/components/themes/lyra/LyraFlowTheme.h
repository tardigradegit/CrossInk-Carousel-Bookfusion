#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "components/themes/lyra/LyraCarouselTheme.h"

class GfxRenderer;

namespace LyraFlowMetrics {
constexpr ThemeMetrics values = [] {
  ThemeMetrics v = LyraMetrics::values;
  // Both layouts share the largest thumbnail so changing size needs no regeneration.
  v.homeCoverHeight = 480;
  v.homeCoverTileHeight = 639;
  v.homeRecentBooksCount = 5;
  v.homeTopPadding = 41;
  v.homeMenuTopOffset = 16;
  return v;
}();
}  // namespace LyraFlowMetrics

class LyraFlowTheme : public LyraCarouselTheme {
 public:
  void drawRecentBookCover(GfxRenderer& renderer, Rect rect, const std::vector<RecentBook>& recentBooks,
                           int selectorIndex, bool& coverRendered, bool& coverBufferStored, bool& bufferRestored,
                           const std::function<bool()>& storeCoverBuffer, const BookReadingStats* stats = nullptr,
                           float progressPercent = -1.0f, const GlobalReadingStats* = nullptr,
                           const char* = nullptr) const override;
};
