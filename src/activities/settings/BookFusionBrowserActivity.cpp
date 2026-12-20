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
#include "components/TouchHeaderBackButton.h"
#include "components/UITheme.h"
#include "fontIds.h"
#include "network/HttpDownloader.h"
#include "util/StringUtils.h"

namespace {
constexpr int PAGE_ITEMS = BookFusionSearchResult::MAX_BOOKS + 1;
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
    currentPage = 1;
  }
  requestUpdate();
}

void BookFusionBrowserActivity::loadPage(int page) {
  {
    RenderLock lock(*this);
    state = LOADING;
    selectedIndex = 0;
  }
  requestUpdate(true);

  // The X4 can lose its clock on power-off. Give SNTP time to set it
  // before the first verified HTTPS request. Never bypass verification.
  if (!trustedtime::trustedNow()) trustedtime::syncNow(5000);
  auto err = BookFusionSyncClient::searchBooks(page, searchResult);
  if (err == BookFusionSyncClient::CERT_FAILED && trustedtime::syncNow(5000)) {
    err = BookFusionSyncClient::searchBooks(page, searchResult);
  } else if (err == BookFusionSyncClient::CONNECT_FAILED || err == BookFusionSyncClient::TLS_FAILED ||
             err == BookFusionSyncClient::RESPONSE_FAILED) {
    // Search is read-only. Retry once after releasing the previous TLS session.
    delay(500);
    err = BookFusionSyncClient::searchBooks(page, searchResult);
  }

  if (page > 1 && err == BookFusionSyncClient::NOT_FOUND) {
    {
      RenderLock lock(*this);
      state = BROWSING;
      selectedIndex = std::max(0, searchResult.count - 1);
    }
    requestUpdate();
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

  if (searchResult.count == 0) {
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
  }
  requestUpdate();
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
    loadPage(currentPage);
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
      if (!networkBoot && activityManager.restartToBookFusion(returnToReader)) return;
      {
        RenderLock lock(*this);
        retryLibrary = false;
        state = WIFI_SELECTION;
      }
      if (WiFi.status() == WL_CONNECTED)
        loadPage(currentPage);
      else
        startActivityForResult(std::make_unique<WifiSelectionActivity>(renderer, mappedInput),
                               [this](const ActivityResult& result) { onWifiSelectionComplete(!result.isCancelled); });
    }
    return;
  }

  if (state == DOWNLOAD_COMPLETE) {
    if (TouchHeaderBackButton::wasTapped(mappedInput, renderer) ||
        mappedInput.wasReleased(MappedInputManager::Button::Back) ||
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
    const int totalItems = searchResult.count + (searchResult.hasMore ? 1 : 0);

    if (TouchHeaderBackButton::wasTapped(mappedInput, renderer) ||
        mappedInput.wasReleased(MappedInputManager::Button::Back)) {
      if (currentPage > 1) {
        loadPage(currentPage - 1);
      } else {
        leave();
      }
      return;
    }

    int tapped = -1;
    const bool tappedRow = mappedInput.wasItemTapped(tapped) && tapped >= 0 && tapped < totalItems;
    if (tappedRow) selectedIndex = tapped;
    if (tappedRow || mappedInput.wasReleased(MappedInputManager::Button::Confirm)) {
      if (selectedIndex < searchResult.count) {
        startDownload(selectedIndex);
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
    TouchHeaderBackButton::draw(renderer, header, tr(STR_BF_BROWSE_LIBRARY), false);
  else
    GUI.drawHeader(renderer, Rect{0, metrics.topPadding, pageWidth, metrics.headerHeight}, tr(STR_BF_BROWSE_LIBRARY));

  if (state == WIFI_SELECTION || state == LOADING) {
    renderer.drawCenteredText(UI_10_FONT_ID, pageHeight / 2, tr(STR_LOADING));
    const auto labels = mappedInput.mapLabels(tr(STR_BACK), "", "", "");
    GUI.drawButtonHints(renderer, labels.btn1, labels.btn2, labels.btn3, labels.btn4);
    renderer.displayBuffer();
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
    renderer.drawCenteredText(UI_10_FONT_ID, pageHeight / 2 - renderer.getLineHeight(UI_10_FONT_ID), tr(STR_BF_DOWNLOAD_COMPLETE), true,
                              EpdFontFamily::BOLD);
    const int maxWidth = pageWidth - 40;
    auto title = renderer.truncatedText(UI_10_FONT_ID, downloadTitle, maxWidth);
    renderer.drawCenteredText(UI_10_FONT_ID, pageHeight / 2 + 15, title.c_str());
    const auto labels = mappedInput.mapLabels(tr(STR_BACK), "", "", "");
    GUI.drawButtonHints(renderer, labels.btn1, labels.btn2, labels.btn3, labels.btn4);
    renderer.displayBuffer();
    return;
  }

  // BROWSING state — draw paginated book list via UITheme.
  const int totalItems = searchResult.count + (searchResult.hasMore ? 1 : 0);
  const int contentTop =
      (mappedInput.hasTouch() ? header.y + header.height : metrics.topPadding + metrics.headerHeight) +
      metrics.verticalSpacing;
  const int contentHeight = pageHeight - contentTop - metrics.buttonHintsHeight - metrics.verticalSpacing;

  GUI.drawList(
      renderer, Rect{0, contentTop, pageWidth, contentHeight}, totalItems, selectedIndex,
      [this](int index) -> std::string {
        if (index >= searchResult.count) return std::string(tr(STR_BF_NEXT_PAGE));
        const auto& book = searchResult.books[index];
        std::string text = book.title;
        if (book.authors[0] != '\0') {
          text += " \xe2\x80\x94 ";  // UTF-8 em-dash
          text += book.authors;
        }
        return text;
      },
      nullptr, nullptr, nullptr, true);

  const char* confirmLabel = (selectedIndex >= searchResult.count) ? tr(STR_OPEN) : tr(STR_DOWNLOAD);
  const auto labels = mappedInput.mapLabels(tr(STR_BACK), confirmLabel, tr(STR_DIR_UP), tr(STR_DIR_DOWN));
  GUI.drawButtonHints(renderer, labels.btn1, labels.btn2, labels.btn3, labels.btn4);
  renderer.displayBuffer();
}
