#include "BookFusionBrowserActivity.h"

#include <Epub.h>
#include <GfxRenderer.h>
#include <I18n.h>
#include <Logging.h>
#include <TrustedTime.h>
#include <WiFi.h>

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <string>

#include "BookFusionBookIdStore.h"
#include "BookFusionTokenStore.h"
#include "MappedInputManager.h"
#include "SilentRestart.h"
#include "activities/ActivityManager.h"
#include "activities/network/WifiSelectionActivity.h"
#include "activities/util/ConfirmationActivity.h"
#include "activities/util/KeyboardEntryActivity.h"
#include "components/TouchHeaderBackButton.h"
#include "components/UITheme.h"
#include "fontIds.h"
#include "network/HttpDownloader.h"
#include "util/StringUtils.h"

namespace {
constexpr int PAGE_ITEMS = BookFusionSearchResult::MAX_BOOKS + 2;  // Search, eight books, next page.

Rect libraryRows(const GfxRenderer& renderer, const MappedInputManager& input) {
  const auto& metrics = UITheme::getInstance().getMetrics();
  const auto header = TouchHeaderBackButton::headerRect(renderer, input);
  const int top = (input.hasTouch() ? header.y + header.height : metrics.topPadding + metrics.headerHeight) +
                  metrics.verticalSpacing;
  return Rect{0, top, renderer.getScreenWidth(),
              renderer.getScreenHeight() - top - metrics.buttonHintsHeight - metrics.verticalSpacing};
}

int rowHeight(const Rect& area) { return std::clamp(area.height / PAGE_ITEMS, 1, 110); }
}  // namespace

void BookFusionBrowserActivity::onEnter() {
  Activity::onEnter();

  if (!BF_TOKEN_STORE.hasToken()) {
    state = ERROR;
    strlcpy(errorMsg, tr(STR_BF_NO_TOKEN_MSG), sizeof(errorMsg));
    requestUpdate();
    return;
  }

  if (WiFi.status() == WL_CONNECTED) {
    onWifiSelectionComplete(true);
    return;
  }

  state = WIFI_SELECTION;
  startActivityForResult(std::make_unique<WifiSelectionActivity>(renderer, mappedInput),
                         [this](const ActivityResult& result) { onWifiSelectionComplete(!result.isCancelled); });
}

void BookFusionBrowserActivity::onExit() {
  Activity::onExit();
  WiFi.mode(WIFI_OFF);
}

void BookFusionBrowserActivity::onWifiSelectionComplete(bool success) {
  if (!success) {
    state = ERROR;
    strlcpy(errorMsg, tr(STR_WIFI_CONN_FAILED), sizeof(errorMsg));
    requestUpdate();
    return;
  }
  // Defer TLS until the Wi-Fi selection screen and callback have unwound.
  {
    RenderLock lock(*this);
    state = LOADING;
    currentPage = scanPage = 1;
    matchPages.clear();
  }
  requestUpdate();
}

void BookFusionBrowserActivity::queuePage(int page, std::string term) {
  {
    RenderLock lock(*this);
    query = std::move(term);
    currentPage = scanPage = page;
    matchPages.clear();
    scanning = false;
    state = LOADING;
  }
  // The next loop draws the loading screen before starting HTTPS.
}

void BookFusionBrowserActivity::openSearch() {
  startActivityForResult(
      std::make_unique<KeyboardEntryActivity>(renderer, mappedInput, tr(STR_SEARCH), query, 80),
      [this](const ActivityResult& result) {
        if (result.isCancelled) {
          requestUpdate();
          return;
        }
        auto term = std::get<KeyboardResult>(result.data).text;
        const auto first = term.find_first_not_of(" ");
        term = first == std::string::npos ? "" : term.substr(first, term.find_last_not_of(" ") - first + 1);
        if (query.empty()) browsePage = currentPage;
        const int page = term.empty() ? browsePage : 1;
        queuePage(page, std::move(term));
      });
}

void BookFusionBrowserActivity::loadPage(int page) {
  // One static screen for the whole scan. Never refresh for every eight
  // records, and finish drawing before the first TLS request starts.
  if (!scanning) {
    {
      RenderLock lock(*this);
      state = LOADING;
      scanPage = page;
      selectedIndex = 0;
      scanning = !query.empty();
      refreshResults = scanning;
    }
    requestUpdateAndWait();
  }

  // The X4 can lose its clock on power-off. Give SNTP time to set it
  // before the first verified HTTPS request. Never bypass verification.
  if (!trustedtime::trustedNow()) trustedtime::syncNow(5000);
  auto err = BookFusionSyncClient::searchBooks(page, searchResult, query);
  if (err == BookFusionSyncClient::CERT_FAILED && trustedtime::syncNow(5000)) {
    err = BookFusionSyncClient::searchBooks(page, searchResult, query);
  } else if (err == BookFusionSyncClient::CONNECT_FAILED || err == BookFusionSyncClient::TLS_FAILED ||
             err == BookFusionSyncClient::RESPONSE_FAILED) {
    // Search is read-only. Retry once after releasing the previous TLS session.
    delay(500);
    err = BookFusionSyncClient::searchBooks(page, searchResult, query);
  }

  if (!query.empty() &&
      (err == BookFusionSyncClient::NOT_FOUND || (err == BookFusionSyncClient::OK && searchResult.count == 0)) &&
      searchResult.hasMore) {
    // Yield to the input loop between HTTPS requests so Back can stop a scan.
    RenderLock lock(*this);
    scanPage = page + 1;
    return;
  }
  scanning = false;
  if (page > 1 && err == BookFusionSyncClient::NOT_FOUND) {
    {
      RenderLock lock(*this);
      state = BROWSING;
      selectedIndex = searchResult.count;
    }
    showResults();
    return;
  }
  if (err != BookFusionSyncClient::OK) {
    {
      RenderLock lock(*this);
      state = ERROR;
      retryLibrary = err != BookFusionSyncClient::AUTH_FAILED && err != BookFusionSyncClient::NO_TOKEN;
      strlcpy(errorMsg, BookFusionSyncClient::errorString(err), sizeof(errorMsg));
    }
    requestUpdate();
    return;
  }

  if (searchResult.count == 0 && query.empty()) {
    {
      RenderLock lock(*this);
      state = ERROR;
      strlcpy(errorMsg, tr(STR_BF_NO_BOOKS), sizeof(errorMsg));
    }
    requestUpdate();
    return;
  }

  {
    RenderLock lock(*this);
    state = BROWSING;
    currentPage = page;
    if (!query.empty() && searchResult.count && (matchPages.empty() || matchPages.back() != page))
      matchPages.push_back(page);
  }
  showResults();
}

void BookFusionBrowserActivity::showResults() {
  if (query.empty()) {
    requestUpdate();
    return;
  }
  requestUpdateAndWait();
  resultsShownAt = millis();
  cleanupPending = true;
}

void BookFusionBrowserActivity::confirmLink(int index) {
  const auto& book = searchResult.books[index];
  const std::string label = std::string(book.title) + " " + book.authors;
  startActivityForResult(std::make_unique<ConfirmationActivity>(renderer, mappedInput, tr(STR_BF_LINK_BOOK), label),
                         [this, id = book.id](const ActivityResult& result) {
                           if (result.isCancelled) {
                             requestUpdate();
                           } else if (BookFusionBookIdStore::saveBookId(linkPath.c_str(), id)) {
                             finish();
                           } else {
                             state = ERROR;
                             strlcpy(errorMsg, tr(STR_BF_LINK_FAILED), sizeof(errorMsg));
                             requestUpdate();
                           }
                         });
}

void BookFusionBrowserActivity::startDownload(int bookIndex) {
  const auto& book = searchResult.books[bookIndex];

  {
    RenderLock lock(*this);
    state = DOWNLOADING;
    downloadProgress = 0;
    downloadTotal = 0;
    strlcpy(downloadTitle, book.title, sizeof(downloadTitle));
  }
  requestUpdateAndWait();

  // Fetch the pre-signed download URL from BookFusion.
  std::string downloadUrl;
  const auto urlErr = BookFusionSyncClient::getDownloadUrl(book.id, downloadUrl);
  if (urlErr != BookFusionSyncClient::OK) {
    {
      RenderLock lock(*this);
      state = ERROR;
      if (urlErr == BookFusionSyncClient::NOT_FOUND) {
        strlcpy(errorMsg, tr(STR_BF_BOOK_UNAVAILABLE), sizeof(errorMsg));
      } else {
        strlcpy(errorMsg, BookFusionSyncClient::errorString(urlErr), sizeof(errorMsg));
      }
    }
    requestUpdate();
    return;
  }

  // Build destination path: "/Title - Author.ext" (sanitized).
  std::string baseName = book.title;
  if (book.authors[0] != '\0') {
    baseName += " - ";
    baseName += book.authors;
  }

  char ext[8] = "epub";
  if (book.format[0] != '\0') {
    size_t i = 0;
    for (; i < sizeof(ext) - 1 && book.format[i] != '\0'; i++) {
      ext[i] = static_cast<char>(tolower(static_cast<unsigned char>(book.format[i])));
    }
    ext[i] = '\0';
  }

  const std::string filename = "/" + StringUtils::sanitizeFilename(baseName) + "." + ext;
  LOG_DBG("BFB", "Downloading book_id=%lu -> %s", static_cast<unsigned long>(book.id), filename.c_str());

  lastProgressUpdateMs = 0;
  HttpDownloader::DownloadOptions options;
  options.stageAsPart = true;
  options.checkFreeSpace = true;
  options.bufferSize = 1024;
  options.httpReceiveBufferSize = 2048;
  options.maxAttempts = 3;
  options.allowUrl = [](std::string_view url, void*) { return url.substr(0, 8) == "https://"; };
  HttpRequestDiagnostics diagnostics;
  const auto dlResult = HttpDownloader::downloadToFile(
      downloadUrl, filename,
      [this](const size_t downloaded, const size_t total) {
        const unsigned long currentMs = millis();
        downloadProgress = downloaded;
        downloadTotal = total;
        if (lastProgressUpdateMs == 0 || currentMs - lastProgressUpdateMs >= 2000) {
          lastProgressUpdateMs = currentMs;
          requestUpdate(true);
        }
      },
      nullptr, "", "", options, &diagnostics);

  if (dlResult != HttpDownloader::OK) {
    {
      RenderLock lock(*this);
      state = ERROR;
      if (dlResult == HttpDownloader::INSUFFICIENT_SPACE) {
        strlcpy(errorMsg, "Not enough SD card space", sizeof(errorMsg));
      } else if (dlResult == HttpDownloader::FILE_ERROR || diagnostics.callbackRejected) {
        strlcpy(errorMsg, "SD card write failed", sizeof(errorMsg));
      } else if (diagnostics.status >= 300) {
        snprintf(errorMsg, sizeof(errorMsg), "Book download HTTP %d", diagnostics.status);
      } else {
        strlcpy(errorMsg, diagnostics.status > 0 ? "Book transfer interrupted" : "Book server connection failed",
                sizeof(errorMsg));
      }
    }
    requestUpdate();
    return;
  }

  // Save sidecar so BookFusionSyncActivity can find the book_id for this file.
  BookFusionBookIdStore::saveBookId(filename.c_str(), book.id);

  // Invalidate any stale EPUB cache for this path.
  Epub epub(filename, "/.crosspoint");
  epub.clearCache();

  LOG_DBG("BFB", "Download complete, sidecar saved for book_id=%lu", static_cast<unsigned long>(book.id));

  {
    RenderLock lock(*this);
    state = DOWNLOAD_COMPLETE;
  }
  requestUpdate(true);
}

void BookFusionBrowserActivity::leave() {
  if (!networkBoot) {
    finish();
    return;
  }
  if (returnToReader)
    silentRestartToReader();
  else
    silentRestart();
}

void BookFusionBrowserActivity::loop() {
  if (state == LOADING) {
    if (!query.empty() && (TouchHeaderBackButton::wasTapped(mappedInput, renderer) ||
                           mappedInput.wasReleased(MappedInputManager::Button::Back))) {
      queuePage(browsePage, {});
      return;
    }
    loadPage(scanPage);
    return;
  }
  if (state == WIFI_SELECTION || state == DOWNLOADING) {
    return;
  }

  if (state == ERROR) {
    if (TouchHeaderBackButton::wasTapped(mappedInput, renderer) ||
        mappedInput.wasReleased(MappedInputManager::Button::Back)) {
      leave();
    } else if (retryLibrary && (mappedInput.wasReleased(MappedInputManager::Button::Confirm) || [&] {
                 int x, y;
                 return mappedInput.wasScreenTapped(x, y) && y > renderer.getScreenHeight() / 2;
               }())) {
      if (linkPath.empty() && !networkBoot && activityManager.restartToBookFusion(returnToReader)) return;
      {
        RenderLock lock(*this);
        retryLibrary = false;
        state = WIFI_SELECTION;
      }
      if (WiFi.status() == WL_CONNECTED)
        loadPage(scanPage);
      else
        startActivityForResult(std::make_unique<WifiSelectionActivity>(renderer, mappedInput),
                               [this](const ActivityResult& result) { onWifiSelectionComplete(!result.isCancelled); });
    }
    return;
  }

  if (state == DOWNLOAD_COMPLETE) {
    int x, y;
    if (mappedInput.wasScreenTapped(x, y) || mappedInput.wasReleased(MappedInputManager::Button::Back) ||
        mappedInput.wasReleased(MappedInputManager::Button::Confirm)) {
      {
        RenderLock lock(*this);
        state = BROWSING;
      }
      requestUpdate();
    }
    return;
  }

  if (state == BROWSING) {
    const int totalItems = 1 + searchResult.count + (searchResult.hasMore ? 1 : 0);

    // Only the first idle interval after a completed search gets a cleanup
    // pass. Never re-arm from render(), a selection change or a download.
    if (cleanupPending) {
      int tx, ty;
      if (mappedInput.wasAnyPressed() || mappedInput.wasAnyReleased() || mappedInput.wasScreenTouchDown(tx, ty) ||
          mappedInput.isScreenTouchHeld(tx, ty) || mappedInput.wasScreenTouchReleased()) {
        cleanupPending = false;
      } else if (millis() - resultsShownAt >= 3000) {
        cleanupPending = false;
        {
          RenderLock lock(*this);
          refreshResults = true;
        }
        requestUpdate();
      }
    }

    if (TouchHeaderBackButton::wasTapped(mappedInput, renderer) ||
        mappedInput.wasReleased(MappedInputManager::Button::Back)) {
      if (matchPages.size() > 1) {
        matchPages.pop_back();
        loadPage(matchPages.back());
      } else if (!query.empty()) {
        queuePage(browsePage, {});
      } else if (currentPage > 1) {
        loadPage(currentPage - 1);
      } else {
        leave();
      }
      return;
    }

    int tapped = -1;
    int x, y;
    if (mappedInput.wasScreenTapped(x, y)) {
      const Rect area = libraryRows(renderer, mappedInput);
      if (x >= 0 && x < area.width && y >= area.y && y < area.y + area.height) tapped = (y - area.y) / rowHeight(area);
    }
    const bool tappedRow = tapped >= 0 && tapped < totalItems;
    if (tappedRow) selectedIndex = tapped;
    if (tappedRow || mappedInput.wasReleased(MappedInputManager::Button::Confirm)) {
      if (selectedIndex == 0) {
        openSearch();
      } else if (selectedIndex <= searchResult.count) {
        if (linkPath.empty())
          startDownload(selectedIndex - 1);
        else
          confirmLink(selectedIndex - 1);
      } else if (searchResult.hasMore) {
        loadPage(currentPage + 1);
      }
      return;
    }

    buttonNavigator.onNextRelease([this, totalItems] {
      selectedIndex = ButtonNavigator::nextIndex(selectedIndex, totalItems);
      requestUpdate();
    });

    buttonNavigator.onPreviousRelease([this, totalItems] {
      selectedIndex = ButtonNavigator::previousIndex(selectedIndex, totalItems);
      requestUpdate();
    });

    buttonNavigator.onNextContinuous([this, totalItems] {
      selectedIndex = ButtonNavigator::nextPageIndex(selectedIndex, totalItems, PAGE_ITEMS);
      requestUpdate();
    });

    buttonNavigator.onPreviousContinuous([this, totalItems] {
      selectedIndex = ButtonNavigator::previousPageIndex(selectedIndex, totalItems, PAGE_ITEMS);
      requestUpdate();
    });
  }
}

void BookFusionBrowserActivity::render(RenderLock&&) {
  renderer.clearScreen();

  const auto pageWidth = renderer.getScreenWidth();
  const auto pageHeight = renderer.getScreenHeight();
  const auto& metrics = UITheme::getInstance().getMetrics();

  const auto header = TouchHeaderBackButton::headerRect(renderer, mappedInput);
  if (mappedInput.hasTouch())
    TouchHeaderBackButton::draw(renderer, header, (linkPath.empty() ? tr(STR_BF_BROWSE_LIBRARY) : tr(STR_BF_LINK_BOOK)),
                                false);
  else
    GUI.drawHeader(renderer, Rect{0, metrics.topPadding, pageWidth, metrics.headerHeight},
                   (linkPath.empty() ? tr(STR_BF_BROWSE_LIBRARY) : tr(STR_BF_LINK_BOOK)));

  if (state == WIFI_SELECTION || state == LOADING) {
    if (query.empty()) {
      renderer.drawCenteredText(UI_10_FONT_ID, pageHeight / 2, tr(STR_LOADING));
    } else {
      const auto term = renderer.truncatedText(UI_10_FONT_ID, query.c_str(), pageWidth - 48);
      renderer.drawCenteredText(UI_10_FONT_ID, pageHeight / 2 - 60, tr(STR_BF_SEARCHING));
      renderer.drawCenteredText(UI_10_FONT_ID, pageHeight / 2, term.c_str());
    }
    const auto labels = mappedInput.mapLabels(tr(STR_BACK), "", "", "");
    GUI.drawButtonHints(renderer, labels.btn1, labels.btn2, labels.btn3, labels.btn4);
    renderer.displayBuffer(query.empty() ? HalDisplay::FAST_REFRESH : HalDisplay::FULL_REFRESH);
    return;
  }

  if (state == ERROR) {
    renderer.drawCenteredText(UI_10_FONT_ID, pageHeight / 2, errorMsg, true, EpdFontFamily::BOLD);
    if (mappedInput.hasTouch() && retryLibrary)
      renderer.drawCenteredText(UI_10_FONT_ID, pageHeight / 2 + 60, tr(STR_TAP_TO_RETRY));
    const auto labels = mappedInput.mapLabels(tr(STR_BACK), retryLibrary ? tr(STR_RETRY) : "", "", "");
    GUI.drawButtonHints(renderer, labels.btn1, labels.btn2, labels.btn3, labels.btn4);
    renderer.displayBuffer();
    return;
  }

  if (state == DOWNLOADING) {
    renderer.drawCenteredText(UI_10_FONT_ID, pageHeight / 2 - 40, tr(STR_DOWNLOADING));
    const int maxWidth = pageWidth - 40;
    auto title = renderer.truncatedText(UI_10_FONT_ID, downloadTitle, maxWidth);
    renderer.drawCenteredText(UI_10_FONT_ID, pageHeight / 2 - 10, title.c_str());
    if (downloadTotal > 0) {
      constexpr int barX = 50;
      constexpr int barHeight = 20;
      const int barWidth = pageWidth - 100;
      const int barY = pageHeight / 2 + 20;
      GUI.drawProgressBar(renderer, Rect{barX, barY, barWidth, barHeight}, downloadProgress, downloadTotal);
    }
    renderer.displayBuffer();
    return;
  }

  if (state == DOWNLOAD_COMPLETE) {
    renderer.drawCenteredText(UI_10_FONT_ID, pageHeight / 2 - renderer.getLineHeight(UI_10_FONT_ID),
                              tr(STR_BF_DOWNLOAD_COMPLETE), true, EpdFontFamily::BOLD);
    const int maxWidth = pageWidth - 40;
    auto title = renderer.truncatedText(UI_10_FONT_ID, downloadTitle, maxWidth);
    renderer.drawCenteredText(UI_10_FONT_ID, pageHeight / 2 + 15, title.c_str());
    const auto labels = mappedInput.mapLabels(tr(STR_BACK), "", "", "");
    GUI.drawButtonHints(renderer, labels.btn1, labels.btn2, labels.btn3, labels.btn4);
    renderer.displayBuffer();
    return;
  }

  // BROWSING state — draw paginated book list via UITheme.
  const int totalItems = 1 + searchResult.count + (searchResult.hasMore ? 1 : 0);
  const Rect area = libraryRows(renderer, mappedInput);
  const int height = rowHeight(area);
  const int line = renderer.getLineHeight(UI_10_FONT_ID);
  for (int i = 0; i < totalItems; ++i) {
    const int top = area.y + i * height;
    std::string label;
    if (i == 0) {
      label = tr(STR_SEARCH);
      if (!query.empty()) label += "  " + query;
    } else if (i > searchResult.count) {
      label = tr(STR_BF_NEXT_PAGE);
    } else {
      const auto& book = searchResult.books[i - 1];
      label = book.title;
      if (book.authors[0]) label += std::string(" — ") + book.authors;
    }
    if (selectedIndex == i) renderer.drawRoundedRect(12, top + 2, area.width - 24, height - 4, 2, 12, true);
    const auto text = renderer.truncatedText(UI_10_FONT_ID, label.c_str(), area.width - 64);
    renderer.drawText(UI_10_FONT_ID, 32, top + (height - line) / 2, text.c_str());
  }
  if (!searchResult.count) renderer.drawCenteredText(UI_10_FONT_ID, area.y + height + 16, tr(STR_LIBRARY_NO_RESULTS));

  const char* confirmLabel = selectedIndex == 0 ? tr(STR_SEARCH)
                             : selectedIndex > searchResult.count
                                 ? tr(STR_OPEN)
                                 : (linkPath.empty() ? tr(STR_DOWNLOAD) : tr(STR_BF_LINK_BOOK));
  const auto labels = mappedInput.mapLabels(tr(STR_BACK), confirmLabel, tr(STR_DIR_UP), tr(STR_DIR_DOWN));
  GUI.drawButtonHints(renderer, labels.btn1, labels.btn2, labels.btn3, labels.btn4);
  renderer.displayBuffer(refreshResults ? HalDisplay::FULL_REFRESH : HalDisplay::FAST_REFRESH);
  refreshResults = false;
}
