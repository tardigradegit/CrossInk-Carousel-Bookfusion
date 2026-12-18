#include "LyraFlowTheme.h"

#include <Bitmap.h>
#include <GfxRenderer.h>
#include <HalStorage.h>
#include <I18n.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "RecentBooksStore.h"
#include "activities/reader/BookReadingStats.h"
#include "activities/reader/GlobalReadingStats.h"
#include "components/UITheme.h"
#include "fontIds.h"

namespace {
// Two carousel layouts the user can switch between via Settings → Display →
// Carousel Size. Constants are file-scope so they're addressable by the lambda
// inside drawRecentBookCover; the function picks one at entry by reading
// SETTINGS.flowCarouselSize. Thumbnails are always generated at the larger
// (480-px) homeCoverHeight so the 3-cover layout uses them 1:1 and the
// 5-cover layout simply downscales.
struct CarouselLayout {
  int centerW;
  int centerH;
  int sideW;
  int sideInnerH;
  int sideOuterH;
  int sideXNear;       // inset for near (or only) side cover
  int sideXFar;        // inset for far side cover (used only in 5-cover)
  int coverTopOffset;  // top inset of cover within the carousel rect
  bool fiveCover;
};
constexpr CarouselLayout LAYOUT_3 = {
    /*centerW*/ 330,
    /*centerH*/ 480,
    /*sideW*/ 140,
    /*sideInnerH*/ 440,
    /*sideOuterH*/ 390,  // ~12% taper
    /*sideXNear*/ 29,
    /*sideXFar*/ 29,  // unused
    /*coverTopOffset*/ 28,
    /*fiveCover*/ false,
};
constexpr CarouselLayout LAYOUT_5 = {
    /*centerW*/ 270,
    /*centerH*/ 392,
    /*sideW*/ 82,
    /*sideInnerH*/ 353,
    /*sideOuterH*/ 314,
    /*sideXNear*/ 79,
    /*sideXFar*/ 29,
    /*coverTopOffset*/ 48,
    /*fiveCover*/ true,
};
constexpr int bookCornerRadius = 6;

// Erase pixels outside a rounded-corner mask so a rectangular bitmap blit
// looks like a rounded book cover. Same trick as the reference FlowTheme.
void cutRoundedCorners(const GfxRenderer& renderer, int x, int y, int w, int h, int r) {
  const int rSq = r * r;
  for (int dy = 0; dy < r; dy++) {
    for (int dx = 0; dx < r; dx++) {
      const int distSq = (r - dx) * (r - dx) + (r - dy) * (r - dy);
      if (distSq > rSq) {
        renderer.drawPixel(x + dx, y + dy, false);
        renderer.drawPixel(x + w - 1 - dx, y + dy, false);
        renderer.drawPixel(x + w - 1 - dx, y + h - 1 - dy, false);
        renderer.drawPixel(x + dx, y + h - 1 - dy, false);
      }
    }
  }
}
}  // namespace

void LyraFlowTheme::drawRecentBookCover(GfxRenderer& renderer, Rect rect, const std::vector<RecentBook>& recentBooks,
                                        int selectorIndex, bool& coverRendered, bool& coverBufferStored,
                                        bool& bufferRestored, const std::function<bool()>& storeCoverBuffer,
                                        const BookReadingStats* stats, float progressPercent, const GlobalReadingStats*,
                                        const char*) const {
  if (recentBooks.empty()) {
    drawEmptyRecents(renderer, rect);
    return;
  }

  // Pick the carousel layout for this render. SETTINGS.flowCarouselSize lets
  // the user toggle between the 3-cover (dominant center) and 5-cover
  // (original iPod stack) variants from Settings → Display. The local aliases
  // below shadow the layout fields so the rest of the function reads naturally
  // without dotting through `layout.X` everywhere.
  const auto& layout = (SETTINGS.flowCarouselSize == CrossPointSettings::CAROUSEL_5) ? LAYOUT_5 : LAYOUT_3;
  const int centerCoverWidth = layout.centerW;
  const int centerCoverHeight = layout.centerH;
  const int sideCoverWidth = layout.sideW;
  const int sideInnerHeight = layout.sideInnerH;
  const int sideOuterHeight = layout.sideOuterH;
  const int sideXLeftNear = layout.sideXNear;
  const int sideXRightEdgeNear = layout.sideXNear;
  const int sideXLeftFar = layout.sideXFar;
  const int sideXRightEdgeFar = layout.sideXFar;
  const int kCoverTopOffset = layout.coverTopOffset;
  const int pageWidth = renderer.getScreenWidth();
  const int centerX = pageWidth / 2;
  const int titleLh = renderer.getLineHeight(UI_12_FONT_ID);
  const int authorLh = renderer.getLineHeight(UI_10_FONT_ID);
  // In 3-cover mode, cap the navigable cycle at 3 so the modulo math (idx2,
  // idx4) wraps within the 3 most-recent books. HomeActivity matches this
  // cap so selectorIndex never exceeds the visible range. Books 4+ are still
  // loaded (for instant switch back to 5-cover) but unreachable from the
  // carousel in this mode.
  const int loadedCount = static_cast<int>(recentBooks.size());
  const int count = layout.fiveCover ? loadedCount : std::min(loadedCount, 3);

  // selectorIndex >= count means HomeActivity has navigated past the books and
  // is highlighting a menu item; in that case we keep the carousel visible but
  // drop the selection border. HomeActivity may encode the preferred center as
  // (count + lastBookIndex) so the carousel keeps the user's place when they
  // pop into the menu. Decode if in range, otherwise fall back to book 0.
  const bool hasSelection = (selectorIndex >= 0 && selectorIndex < count);
  int curIdx = 0;
  if (hasSelection) {
    curIdx = selectorIndex;
  } else {
    const int decoded = selectorIndex - count;
    if (decoded >= 0 && decoded < count) curIdx = decoded;
  }

  // Cover top is fixed near the top of the rect — title+author live beneath
  // the cover now, so there's no text above to dodge.
  const bool hasAuthorLine = !recentBooks[curIdx].author.empty();
  const int centerY = rect.y + kCoverTopOffset;

  // ────────────────────────────────────────────────────────────────────────
  // Buffer gate: skip the SD-heavy cover loading + chrome drawing when the
  // previous render's framebuffer was successfully cached and the centered
  // book hasn't changed. HomeActivity invalidates `coverRendered` and
  // `coverBufferStored` whenever the user scrolls within the carousel; menu
  // navigation (Left/Right) leaves them set so this branch is taken and
  // input feels responsive.
  if (!coverRendered || !bufferRestored) {
    // --- Side covers (perspective-projected, drawn outside-in so the center
    //     can land cleanly on top of any near-book overlap) ---
    auto drawStackedCover = [&](int idx, bool isLeft, bool isFar) {
      const int hL = isLeft ? sideInnerHeight : sideOuterHeight;
      const int hR = isLeft ? sideOuterHeight : sideInnerHeight;
      const int hMax = std::max(hL, hR);
      // Right-side positions mirror the left from the screen's right edge so
      // both sides stay symmetric on X3 (528 px) and X4 (480 px). isFar picks
      // between the far inset (5-cover only) and the near inset (both layouts).
      const int rightFarX = pageWidth - sideXRightEdgeFar - sideCoverWidth;
      const int rightNearX = pageWidth - sideXRightEdgeNear - sideCoverWidth;
      const int drawX = isLeft ? (isFar ? sideXLeftFar : sideXLeftNear) : (isFar ? rightFarX : rightNearX);
      const int drawY = centerY + (centerCoverHeight / 2) - (hMax / 2);

      bool drawn = false;
      if (!drawn) {
        const std::string coverPath =
            UITheme::getCoverThumbPath(recentBooks[idx].coverBmpPath, LyraFlowMetrics::values.homeCoverHeight);
        if (!coverPath.empty()) {
          FsFile file;
          if (Storage.openFileForRead("HOME", coverPath, file)) {
            Bitmap bitmap(file);
            if (bitmap.parseHeaders() == BmpReaderError::Ok) {
              // drawPerspectiveBitmap is OR-style (only writes black), so any
              // white area of the cover would show through to whatever side
              // cover was drawn beneath us. Pre-clear the bbox to opaque white.
              renderer.fillRect(drawX, drawY, sideCoverWidth, hMax, false);
              renderer.drawPerspectiveBitmap(bitmap, drawX, drawY, sideCoverWidth, hL, hR);
              drawn = true;
            }
            file.close();
          }
        }
      }
      if (!drawn) {
        // Solid-black placeholder silhouette so the carousel still has shape.
        renderer.fillRect(drawX, drawY, sideCoverWidth, hMax, true);
        return;  // outline would be invisible against solid black anyway
      }
      // 2px trapezoidal outline matching the perspective shape — keeps every
      // side book visibly framed so the center book reads as part of a row of
      // books, not a single floating cover. The trapezoid is column-centered
      // vertically inside the (sideCoverWidth × hMax) bbox.
      const int topL = (hMax - hL) / 2;
      const int topR = (hMax - hR) / 2;
      const int botL = topL + hL - 1;
      const int botR = topR + hR - 1;
      const int rightX = drawX + sideCoverWidth - 1;
      renderer.drawLine(drawX, drawY + topL, rightX, drawY + topR, 2, true);  // top edge (slanted)
      renderer.drawLine(drawX, drawY + botL, rightX, drawY + botR, 2, true);  // bottom edge (slanted)
      // Verticals use fillRect, not drawLine — drawLine ignores its thickness
      // arg for purely vertical strokes (x1 == x2), so the previous 4 px width
      // was rendering as 1 px regardless. fillRect gives explicit control.
      constexpr int verticalEdgeWidth = 2;
      renderer.fillRect(drawX, drawY + topL, verticalEdgeWidth, hL, true);                    // left edge
      renderer.fillRect(rightX - verticalEdgeWidth + 1, drawY + topR, verticalEdgeWidth, hR,  // right edge
                        true);
      // 2-px white halo just outside the 2-px black trapezoid. The carousel
      // stacks side covers with overlap (L-near overlays L-far, center overlays
      // both inner side covers), so neighboring cover pixels meet our outline
      // directly. A 2-px white ring erases those neighbor pixels along our
      // outer edge, creating a clean visual gap between cover frames without
      // having to widen the carousel layout. The halo is drawn AFTER the black
      // outline so the black is never nibbled by our halo, and it traces the
      // same slanted-top / slanted-bottom / vertical-sides shape as the black.
      // drawLine with thickness 2 paints rows y and y+1, so the top of the
      // halo (above the 2-px-thick top slant) starts at (drawY + topL - 2)
      // and goes through (drawY + topL - 1); the bottom halo (below the 2-px
      // bottom slant which sits at botL..botL+1) starts at (drawY + botL + 2)
      // and goes through (drawY + botL + 3).
      renderer.drawLine(drawX, drawY + topL - 2, rightX, drawY + topR - 2, 2, false);  // halo above top slant
      renderer.drawLine(drawX, drawY + botL + 2, rightX, drawY + botR + 2, 2, false);  // halo below bottom slant
      // Vertical halos extend from the topmost halo row through the bottommost
      // halo row, so the four halo segments meet cleanly at the trapezoid
      // corners. Width 2 mirrors the horizontal halos; height = hL/hR + 5
      // (cover height + 2 above + 2 below + 1 because endpoints are inclusive).
      renderer.fillRect(drawX - 2, drawY + topL - 2, 2, hL + 5, false);   // halo left of left edge
      renderer.fillRect(rightX + 1, drawY + topR - 2, 2, hR + 5, false);  // halo right of right edge
      // The bottom slant's perpendicular thickness leaks pixels into the two
      // rows starting just below the bbox bottom (the row at drawY + hMax
      // is part of the visible outline, so we leave it). Wipe rows hMax+1
      // and hMax+2 to catch the hangnail wherever it lands.
      renderer.fillRect(drawX, drawY + hMax + 1, sideCoverWidth, 2, false);
    };

    const int idx2 = (curIdx + count - 1) % count;  // left-near (or only left)
    const int idx4 = (curIdx + 1) % count;          // right-near (or only right)

    // 5-cover mode also draws the L-far and R-far books outside the near pair.
    // They're drawn first (outside-in) so the center+near can land cleanly on
    // top of any overlap. 3-cover mode skips this — just the immediate L/R
    // neighbours are drawn.
    if (layout.fiveCover) {
      const int idx3 = (curIdx + count - 2) % count;  // left-far
      const int idx5 = (curIdx + 2) % count;          // right-far
      if (count >= 5) drawStackedCover(idx3, true, true);
      if (count >= 4) drawStackedCover(idx5, false, true);
    }
    if (count >= 2) drawStackedCover(idx2, true, false);
    if (count >= 3) drawStackedCover(idx4, false, false);

    // --- Center cover. Peek the bitmap dimensions first so the slot, outline,
    //     and selection border match the cover's true aspect ratio (otherwise
    //     drawBitmap aspect-fits but our 220×320 chrome leaves a white sliver
    //     for narrower covers, e.g. 1720×2600 which is taller than 220:320). ---
    int actualCoverWidth = centerCoverWidth;
    int actualCoverHeight = centerCoverHeight;
    int centerSrcW = 0;
    int centerSrcH = 0;
    FsFile cf;
    bool centerOpenedFile = false;
    std::unique_ptr<Bitmap> centerBitmap;
    bool centerParsed = false;
    {
      {
        const std::string cp =
            UITheme::getCoverThumbPath(recentBooks[curIdx].coverBmpPath, LyraFlowMetrics::values.homeCoverHeight);
        if (!cp.empty() && Storage.openFileForRead("HOME", cp, cf)) {
          centerOpenedFile = true;
          centerBitmap = std::unique_ptr<Bitmap>(new Bitmap(cf));
        }
      }
      if (centerBitmap && centerBitmap->parseHeaders() == BmpReaderError::Ok && centerBitmap->getWidth() > 0 &&
          centerBitmap->getHeight() > 0) {
        centerSrcW = centerBitmap->getWidth();
        centerSrcH = centerBitmap->getHeight();
        centerParsed = true;
      }
    }
    if (centerParsed) {
      const float fitScale = std::min(static_cast<float>(centerCoverWidth) / static_cast<float>(centerSrcW),
                                      static_cast<float>(centerCoverHeight) / static_cast<float>(centerSrcH));
      actualCoverWidth = std::min(centerCoverWidth, static_cast<int>(std::round(centerSrcW * fitScale)));
      actualCoverHeight = std::min(centerCoverHeight, static_cast<int>(std::round(centerSrcH * fitScale)));
    }

    const int cX = centerX - actualCoverWidth / 2;
    // Vertical-center within the original 320-tall slot in case a cover is wider
    // than tall (very rare in practice).
    const int actualY = centerY + (centerCoverHeight - actualCoverHeight) / 2;

    // Clear behind it so any side-cover overlap doesn't bleed through.
    renderer.fillRect(cX, actualY, actualCoverWidth, actualCoverHeight, false);

    if (centerParsed) {
      renderer.drawBitmap(*centerBitmap, cX, actualY, actualCoverWidth, actualCoverHeight);
      cutRoundedCorners(renderer, cX, actualY, actualCoverWidth, actualCoverHeight, bookCornerRadius);
    } else {
      // Placeholder: black lower-2/3 with the cover icon, matches reference fallback.
      renderer.fillRoundedRect(cX, actualY + actualCoverHeight / 3, actualCoverWidth, 2 * actualCoverHeight / 3,
                               bookCornerRadius, false, false, true, true, Color::Black);
    }
    renderer.drawRoundedRect(cX, actualY, actualCoverWidth, actualCoverHeight, 2, bookCornerRadius, true);

    if (centerOpenedFile) cf.close();

    // Cache positions so the selection-border-only path below can redraw the
    // border on subsequent frames without re-running the SD load above.
    cachedCenterCoverX = cX;
    cachedCenterCoverY = actualY;
    cachedActualCoverWidth = actualCoverWidth;
    cachedActualCoverHeight = actualCoverHeight;

    // --- Title above the center cover (filename, no extension) ---
    std::string filename = recentBooks[curIdx].title.empty() ? recentBooks[curIdx].path : recentBooks[curIdx].title;
    if (recentBooks[curIdx].title.empty()) {
      const size_t lastSlash = filename.find_last_of('/');
      if (lastSlash != std::string::npos) filename = filename.substr(lastSlash + 1);
      const size_t lastDot = filename.find_last_of('.');
      if (lastDot != std::string::npos && lastDot > 0) filename = filename.substr(0, lastDot);
    }

    // Tight progress bar hugging the bottom of the cover (4 px gap). Same
    // 1-px-track + 3-px-fill family as the reader / battery bars. Width and
    // left edge follow the actual rendered cover (cX/actualCoverWidth) instead
    // of the slot dims, so the bar lines up flush with the unselected cover
    // edges — including books whose aspect makes the rendered cover narrower
    // than the 270-px slot.
    //
    // Two anchors here on purpose:
    //   * `progressBarTopY` follows the SLOT bottom; the time-read row + title
    //     /author block below the cover use this so their vertical rhythm stays
    //     identical regardless of how tall the rendered cover ends up being.
    //   * `barDrawY` follows the ACTUAL cover bottom so the bar visually hugs
    //     the cover even when the cover is shorter than the 392 slot height
    //     (e.g. 4:3 covers fit-scaled to a narrower rect). For covers that
    //     fill the slot fully (3:5 aspect) the two anchors are identical.
    const int progressBarTopY = centerY + centerCoverHeight + 8;
    const int barDrawY = actualY + actualCoverHeight + 8;
    constexpr int progressBarVisualHeight = 3;
    if (progressPercent >= 0.0f) {
      const float clamped = std::clamp(progressPercent, 0.0f, 100.0f);
      const int barLeftX = cX;
      const int barW = actualCoverWidth;
      const int fillW = static_cast<int>((barW * clamped) / 100.0f);
      // Track is the middle row of the 3-px fill band (was the bottom row) so
      // the unfilled track and the thicker filled portion share a horizontal
      // centerline. Visually: the thin line sits halfway through the thick
      // line's height instead of at its bottom edge.
      renderer.fillRect(barLeftX, barDrawY + 1, barW, 1, true);
      if (fillW > 0) {
        renderer.fillRect(barLeftX, barDrawY, fillW, progressBarVisualHeight, true);
      }
    }

    // YouTube/iPod-style time indicator under the progress bar. Elapsed time
    // hugs the bar's left edge, projected total hugs the right edge, so the
    // cover + bar + times cluster reads as one card. Both align to the actual
    // rendered cover (cX, actualCoverWidth) rather than the slot dims, so they
    // shift with narrower covers like the bar does.
    //
    // Edge cases (finished books / no useful projection) collapse to a single
    // centered time. Total page count isn't cheaply available in this codebase
    // (Epub::getBookSize returns bytes, not pages, and per-chapter page counts
    // depend on the user's font setup), so we don't try to extrapolate via
    // global pages/min for the unstarted case — single time is cleaner anyway.
    const int timeReadFontLh = renderer.getLineHeight(SMALL_FONT_ID);
    // The time row tracks the BAR (cover-anchored) so the bar↔time gap stays
    // constant regardless of cover aspect ratio. The +4 gap (was +6) matches
    // the 2-px-thick selection outline that hugs the cover bottom — the outline
    // visually pulls the bar 2 px closer to the cover edge, so the bar↔time
    // gap is tightened by the same 2 px to keep the cover/bar/time rhythm
    // symmetric. The title/author block below stays slot-anchored, so it keeps
    // its rhythm and gets a little extra breathing room when the cover is
    // shorter than the 392 slot.
    const int timeReadY = barDrawY + progressBarVisualHeight + 4;
    // Slot-anchored sibling used purely for the title/author block's vertical
    // placement — keeps that block at the same Y for every book regardless of
    // how tall the rendered cover ends up being.
    const int slotTimeReadY = progressBarTopY + progressBarVisualHeight + 4;
    {
      const uint32_t elapsedSecs = (stats != nullptr) ? stats->totalReadingSeconds : 0;
      const bool isCompleted = (stats != nullptr && stats->isCompleted);
      const bool inReadFolder = recentBooks[curIdx].path.find("/Read/") != std::string::npos;
      const bool finished = isCompleted || inReadFolder || (progressPercent >= 99.5f);

      auto formatHMM = [](uint32_t seconds, char* buf, size_t len) {
        const uint32_t hours = seconds / 3600;
        const uint32_t minutes = (seconds % 3600) / 60;
        snprintf(buf, len, "%u:%02u", static_cast<unsigned>(hours), static_cast<unsigned>(minutes));
      };

      char elapsedBuf[12];
      formatHMM(elapsedSecs, elapsedBuf, sizeof(elapsedBuf));

      if (finished || elapsedSecs == 0 || progressPercent < 0.1f) {
        // Single centered time — no useful right-side projection.
        const int w = renderer.getTextWidth(SMALL_FONT_ID, elapsedBuf);
        renderer.drawText(SMALL_FONT_ID, centerX - w / 2, timeReadY, elapsedBuf, true);
      } else {
        // Project total reading time. Two signals are available:
        //   (1) percent-based: elapsed × 100 / progressPercent. Naive — breaks
        //       when the user uses the chapter selector to skip the preface /
        //       intro / TOC, because progressPercent jumps several points in
        //       seconds. That ratio dominates the projection until enough real
        //       reading accumulates to wash it out, so an 8h book briefly
        //       projects as ~1h.
        //   (2) global-average: lifetime totalReadingSeconds / completedBooks.
        //       Independent of this book's % so chapter jumps don't pollute it.
        //
        // Strategy: use (2) while this book is "cold" (under COLD_START_SECS of
        // real reading). Once enough reading has accumulated to drown out the
        // jump artifact, switch to (1). When per-book turn data is available,
        // refine the global estimate with the user's pages/sec on this book vs.
        // their lifetime rate — captures dense vs. light books.
        constexpr uint32_t COLD_START_SECS = 10 * 60;
        uint32_t projectedSecs = 0;

        const GlobalReadingStats global = GlobalReadingStats::load();
        const bool haveGlobalAvg = (global.completedBooks >= 2 && global.totalReadingSeconds > 0);
        const bool bookCold = (elapsedSecs < COLD_START_SECS);

        if (bookCold && haveGlobalAvg) {
          const float avgBookSecsF =
              static_cast<float>(global.totalReadingSeconds) / static_cast<float>(global.completedBooks);

          // Refine with this book's pages/sec when there's enough sample to
          // trust it (>30s of reading and at least one turn). Page-turn count
          // survives chapter jumps — one jump = one navigation event, not
          // N pages of inflated turns — so this rate is robust here.
          float scaledSecsF = avgBookSecsF;
          if (stats != nullptr && stats->totalPagesTurned > 0 && stats->totalReadingSeconds >= 30 &&
              global.totalPagesTurned > 0) {
            const float globalPagesPerSec =
                static_cast<float>(global.totalPagesTurned) / static_cast<float>(global.totalReadingSeconds);
            const float bookPagesPerSec =
                static_cast<float>(stats->totalPagesTurned) / static_cast<float>(stats->totalReadingSeconds);
            if (bookPagesPerSec > 0.0f) {
              // speedRatio > 1 → user is slower on this book → project longer.
              const float speedRatio = globalPagesPerSec / bookPagesPerSec;
              scaledSecsF = avgBookSecsF * speedRatio;
            }
          }
          projectedSecs = static_cast<uint32_t>(scaledSecsF + 0.5f);
        } else {
          const float projectedSecsF = static_cast<float>(elapsedSecs) * 100.0f / progressPercent;
          projectedSecs = static_cast<uint32_t>(projectedSecsF + 0.5f);
        }

        char projectedBuf[12];
        formatHMM(projectedSecs, projectedBuf, sizeof(projectedBuf));
        const int projW = renderer.getTextWidth(SMALL_FONT_ID, projectedBuf);
        const int projectedLeftEdge = cX + actualCoverWidth - projW;
        // Elapsed on the bar's left edge, projected right-aligned with the bar's
        // right edge.
        renderer.drawText(SMALL_FONT_ID, cX, timeReadY, elapsedBuf, true);
        renderer.drawText(SMALL_FONT_ID, projectedLeftEdge, timeReadY, projectedBuf, true);
      }
    }

    // Title + author centered in the leftover vertical room between the time
    // line and the rect bottom (which is laid out to align with the menu strip
    // top — see LyraFlowMetrics::homeCoverTileHeight).
    // Use the slot-anchored time row Y here, not the cover-anchored one, so
    // the title/author block lands at a consistent Y for every cover aspect
    // ratio — the bar and time text may shift upward for shorter covers, but
    // the title block stays put.
    const int textAreaTop = slotTimeReadY + timeReadFontLh + 1;
    const int textAreaBottom = rect.y + rect.height;
    const int textAreaHeight = std::max(0, textAreaBottom - textAreaTop);
    const int titleBlockHeight = titleLh + (hasAuthorLine ? (1 + authorLh) : 0);
    const int titleTopY = textAreaTop + std::max(0, (textAreaHeight - titleBlockHeight) / 2);

    const std::string truncatedTitle =
        renderer.truncatedText(UI_12_FONT_ID, filename.c_str(), pageWidth - 40, EpdFontFamily::BOLD);
    const int titleWidth = renderer.getTextWidth(UI_12_FONT_ID, truncatedTitle.c_str(), EpdFontFamily::BOLD);
    renderer.drawText(UI_12_FONT_ID, centerX - titleWidth / 2, titleTopY, truncatedTitle.c_str(), true,
                      EpdFontFamily::BOLD);

    if (hasAuthorLine) {
      const int authorY = titleTopY + titleLh + 1;
      const std::string truncatedAuthor =
          renderer.truncatedText(UI_10_FONT_ID, recentBooks[curIdx].author.c_str(), pageWidth - 40);
      const int authorWidth = renderer.getTextWidth(UI_10_FONT_ID, truncatedAuthor.c_str());
      renderer.drawText(UI_10_FONT_ID, centerX - authorWidth / 2, authorY, truncatedAuthor.c_str(), true);
    }

    // Snapshot the cover + chrome (everything we just drew, minus the
    // selection border which is drawn per-frame below). The next render can
    // restore this in one memcpy and skip every SD I/O above.
    coverBufferStored = storeCoverBuffer();
    coverRendered = coverBufferStored;
  }  // end of `if (!coverRendered)` gate

  // Selection border drawn EVERY frame on the centered cover, regardless of
  // whether the cursor is currently on the carousel or has moved down into
  // the menu strip. Keeping the outline on at all times means the carousel
  // area is visually identical across carousel↔menu transitions and never
  // needs to repaint — only the menu strip's selection cell moves. The
  // border lives outside the cover-buffer cache so it overlays the restored
  // framebuffer cleanly each frame.
  if (cachedActualCoverWidth > 0) {
    renderer.drawRoundedRect(cachedCenterCoverX - 2, cachedCenterCoverY - 2, cachedActualCoverWidth + 4,
                             cachedActualCoverHeight + 4, 4, bookCornerRadius + 2, true);
    // 2-px white halo just outside the 4-px black selection outline — same
    // visual-separation trick used on the side covers. The center cover is
    // drawn AFTER all four side covers, so without this halo the side
    // covers' pixels sit flush against the centered cover's outer black
    // edge. Erasing a 2-px ring outside the outline carves a clean gap
    // between the centered cover and whatever side cover happened to
    // overlap that area. The selection outline is 4 px wide starting at
    // offset -2, so the halo sits at offset -4 with lineWidth=2 (its
    // outermost edge is 2 px beyond the selection outline's outermost edge).
    renderer.drawRoundedRect(cachedCenterCoverX - 4, cachedCenterCoverY - 4, cachedActualCoverWidth + 8,
                             cachedActualCoverHeight + 8, 2, bookCornerRadius + 4, false);
  }
}
