#pragma once

#include <cstddef>
#include <vector>

#include "BookFusionSyncClient.h"
#include "activities/Activity.h"
#include "util/ButtonNavigator.h"

/**
 * Browse and download books from the user's BookFusion library.
 *
 * Shows the user's library eight books at a time (paginated).
 * Selecting a book fetches a pre-signed download URL, streams the EPUB
 * to the SD card, and writes a BookFusion sidecar via BookFusionBookIdStore
 * so that progress sync works immediately after download.
 *
 * Requires a linked BookFusion account (token in BF_TOKEN_STORE).
 */
class BookFusionBrowserActivity final : public Activity {
 public:
  explicit BookFusionBrowserActivity(GfxRenderer& renderer, MappedInputManager& mappedInput, bool networkBoot = false,
                                     bool returnToReader = false)
      : Activity("BookFusionBrowser", renderer, mappedInput),
        networkBoot(networkBoot),
        returnToReader(returnToReader) {}

  // In link mode a selection saves the cloud ID without downloading the EPUB.
  void linkTo(const std::string& path) { linkPath = path; }
  void onEnter() override;
  void onExit() override;
  void loop() override;
  void render(RenderLock&&) override;
  bool preventAutoSleep() override { return true; }

 private:
  enum State { WIFI_SELECTION, LOADING, BROWSING, DOWNLOADING, DOWNLOAD_COMPLETE, ERROR };

  const bool networkBoot;
  const bool returnToReader;
  bool retryLibrary = false;
  void leave();
  State state = WIFI_SELECTION;
  ButtonNavigator buttonNavigator;

  BookFusionSearchResult searchResult;
  int selectedIndex = 0;
  int currentPage = 1;
  int browsePage = 1;
  int scanPage = 1;
  bool scanning = false;
  bool refreshResults = false;
  bool cleanupPending = false;
  unsigned long resultsShownAt = 0;
  void showResults();
  std::vector<int> matchPages;
  std::string query;
  std::string linkPath;
  void confirmLink(int index);
  void openSearch();
  void queuePage(int page, std::string term);

  unsigned long lastProgressUpdateMs = 0;  // Throttle progress updates
  char downloadTitle[64] = {};
  size_t downloadProgress = 0;
  size_t downloadTotal = 0;

  char errorMsg[128] = {};

  void onWifiSelectionComplete(bool success);
  void loadPage(int page);
  void startDownload(int bookIndex);
};
