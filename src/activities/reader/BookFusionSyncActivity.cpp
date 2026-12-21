#include "BookFusionSyncActivity.h"

#include <GfxRenderer.h>
#include <I18n.h>
#include <Logging.h>
#include <TrustedTime.h>
#include <WiFi.h>

#include <algorithm>
#include <cstdio>

#include "BookFusionBookIdStore.h"
#include "BookFusionSyncClient.h"
#include "BookFusionTokenStore.h"
#include "MappedInputManager.h"
#include "activities/network/WifiSelectionActivity.h"
#include "activities/settings/BookFusionBrowserActivity.h"
#include "activities/util/ConfirmationActivity.h"
#include "components/TouchHeaderBackButton.h"
#include "components/TouchRegistry.h"
#include "components/UITheme.h"
#include "fontIds.h"
#include "network/BookFusionUpload.h"

namespace {
void wifiOff() {
  WiFi.disconnect(false);
  delay(100);
  WiFi.mode(WIFI_OFF);
  delay(100);
}

// Use the fractional chapter position so a font/layout change on either
// device does not force an estimated page number into the new chapter.
BookFusionPosition crossPointToBf(const std::shared_ptr<Epub>& epub, int spine, int page, int total) {
  const int count = epub->getSpineItemsCount();
  if (spine < 0 || spine >= count || page < 0 || total <= 0 || page > total) return {};
  const float fraction = static_cast<float>(page) / total;
  BookFusionPosition bf;
  bf.percentage = epub->calculateProgress(spine, fraction) * 100.0f;
  bf.chapterIndex = spine;
  bf.pagePositionInBook = (spine + fraction) / count;
  return bf;
}
}  // namespace

void BookFusionSyncActivity::onWifiSelectionComplete(const bool success) {
  if (!success) {
    LOG_DBG("BFSync", "WiFi connection failed");
    ActivityResult result;
    result.isCancelled = true;
    setResult(std::move(result));
    finish();
    return;
  }

  LOG_DBG("BFSync", "WiFi connected, starting sync");

  {
    RenderLock lock(*this);
    state = SYNCING;
    statusMessage = (fileUpload ? tr(STR_BF_UPLOADING_FILE) : tr(STR_FETCH_PROGRESS));
  }
  requestUpdateAndWait();

  if (fileUpload)
    uploadFile();
  else
    performSync();
}

void BookFusionSyncActivity::performSync() {
  if (!trustedtime::trustedNow()) trustedtime::syncNow(5000);
  if (currentSpineIndex < 0 || currentSpineIndex >= epub->getSpineItemsCount() || currentPage < 0 ||
      totalPagesInSpine <= 0 || currentPage > totalPagesInSpine ||
      (currentPage == totalPagesInSpine && (!autoSend || currentSpineIndex + 1 != epub->getSpineItemsCount()))) {
    state = SYNC_FAILED;
    statusMessage = tr(STR_BF_OPEN_PAGE);
    requestUpdate();
    return;
  }
  localPosition = crossPointToBf(epub, currentSpineIndex, currentPage, totalPagesInSpine);
  const auto result = BookFusionSyncClient::getProgress(bookId, remotePosition);

  if (result == BookFusionSyncClient::OK) {
    remoteSpine = remotePosition.chapterIndex;
    remoteFraction = remotePosition.pagePositionInBook * epub->getSpineItemsCount() - remoteSpine;
    if (remoteSpine < 0 || remoteSpine >= epub->getSpineItemsCount() || remoteFraction < -0.001f ||
        remoteFraction > 1.001f) {
      state = SYNC_FAILED;
      statusMessage = tr(STR_BF_EDITION);
      requestUpdate();
      return;
    }
    remoteFraction = std::clamp(remoteFraction + 0.000001f, 0.0f, 1.0f);
  }
  if (autoSend && (result == BookFusionSyncClient::OK || result == BookFusionSyncClient::NOT_FOUND)) {
    if (BookFusionSyncClient::shouldSendOnClose(localPosition, remotePosition, result)) {
      performUpload();
    } else {
      finish();
    }
    return;
  }

  if (result == BookFusionSyncClient::NOT_FOUND) {
    {
      RenderLock lock(*this);
      state = NO_REMOTE_PROGRESS;
    }
    requestUpdate(true);
    return;
  }

  if (result != BookFusionSyncClient::OK) {
    {
      RenderLock lock(*this);
      state = SYNC_FAILED;
      statusMessage = BookFusionSyncClient::errorString(result);
    }
    requestUpdate(true);
    return;
  }

  {
    RenderLock lock(*this);
    state = SHOWING_RESULT;
    // Default to whichever side is further ahead
    selectedOption = (localPosition.percentage > remotePosition.percentage) ? 1 : 0;
  }
  requestUpdate(true);
}

void BookFusionSyncActivity::performUpload() {
  {
    RenderLock lock(*this);
    state = UPLOADING;
    statusMessage = tr(STR_UPLOAD_PROGRESS);
  }
  requestUpdateAndWait();

  const auto result = BookFusionSyncClient::setProgress(bookId, localPosition);

  if (result != BookFusionSyncClient::OK) {
    wifiOff();
    {
      RenderLock lock(*this);
      state = SYNC_FAILED;
      statusMessage = BookFusionSyncClient::errorString(result);
    }
    requestUpdate();
    return;
  }

  if (autoSend) {
    finish();
    return;
  }
  wifiOff();
  {
    RenderLock lock(*this);
    state = UPLOAD_COMPLETE;
  }
  requestUpdate(true);
}

void BookFusionSyncActivity::onEnter() {
  Activity::onEnter();

  if (!BF_TOKEN_STORE.hasToken()) {
    state = NO_TOKEN;
    requestUpdate();
    return;
  }

  bookId = BookFusionBookIdStore::loadBookId(epubPath.c_str());
  if (bookId == 0) {
    state = NOT_A_BF_BOOK;
    requestUpdate();
    return;
  }

  connect();
}

void BookFusionSyncActivity::chooseBookAction(int option) {
  if (option == 0) {
    auto picker = std::make_unique<BookFusionBrowserActivity>(renderer, mappedInput);
    picker->linkTo(epubPath);
    startActivityForResult(std::move(picker), [this](const ActivityResult&) {
      bookId = BookFusionBookIdStore::loadBookId(epubPath.c_str());
      if (bookId) {
        fileUpload = false;
        connect();
      } else {
        requestUpdate();
      }
    });
    return;
  }
  if (BF_TOKEN_STORE.getUploadKey().empty()) {
    state = SYNC_FAILED;
    statusMessage = tr(STR_BF_NEED_KEY);
    requestUpdate();
    return;
  }
  startActivityForResult(
      std::make_unique<ConfirmationActivity>(renderer, mappedInput, tr(STR_BF_UPLOAD_FILE), epub->getTitle()),
      [this](const ActivityResult& result) {
        if (result.isCancelled) {
          requestUpdate();
          return;
        }
        fileUpload = true;
        connect();
      });
}

void BookFusionSyncActivity::uploadFile() {
  if (!trustedtime::trustedNow()) trustedtime::syncNow(5000);
  const auto result =
      BookFusionUpload::send(epubPath, epub->getTitle(), epub->getAuthor(), BF_TOKEN_STORE.getUploadKey());
  wifiOff();
  {
    RenderLock lock(*this);
    state = (result == BookFusionUpload::Sent || result == BookFusionUpload::Rejected) ? FILE_SENT : SYNC_FAILED;
    switch (result) {
      case BookFusionUpload::Sent:
        statusMessage = tr(STR_BF_FILE_SENT);
        break;
      case BookFusionUpload::Rejected:
        statusMessage = tr(STR_BF_REJECTED);
        break;
      case BookFusionUpload::AuthError:
        statusMessage = tr(STR_BF_BAD_KEY);
        break;
      default:
        statusMessage = tr(STR_BF_FILE_FAILED);
        break;
    }
  }
  requestUpdate();
}

void BookFusionSyncActivity::connect() {
  if (WiFi.status() == WL_CONNECTED) {
    onWifiSelectionComplete(true);
    return;
  }

  startActivityForResult(std::make_unique<WifiSelectionActivity>(renderer, mappedInput),
                         [this](const ActivityResult& result) { onWifiSelectionComplete(!result.isCancelled); });
}

void BookFusionSyncActivity::onExit() {
  Activity::onExit();
  wifiOff();
}

void BookFusionSyncActivity::render(RenderLock&&) {
  const auto pageWidth = renderer.getScreenWidth();
  const auto pageHeight = renderer.getScreenHeight();

  renderer.clearScreen();
  const int row = renderer.getLineHeight(UI_10_FONT_ID) + 5;
  if (mappedInput.hasTouch()) {
    TouchHeaderBackButton::draw(renderer, TouchHeaderBackButton::headerRect(renderer, mappedInput), tr(STR_BF_SYNC),
                                false);
  } else {
    renderer.drawCenteredText(UI_12_FONT_ID, 15, tr(STR_BF_SYNC), true, EpdFontFamily::BOLD);
  }

  if (state == NO_TOKEN) {
    renderer.drawCenteredText(UI_10_FONT_ID, (pageHeight / 2) - row, tr(STR_BF_NO_TOKEN_MSG), true,
                              EpdFontFamily::BOLD);
    renderer.drawCenteredText(UI_10_FONT_ID, (pageHeight / 2) + 10, tr(STR_BF_SETUP_HINT));
    const auto labels = mappedInput.mapLabels(tr(STR_BACK), "", "", "");
    GUI.drawButtonHints(renderer, labels.btn1, labels.btn2, labels.btn3, labels.btn4);
    renderer.displayBuffer();
    return;
  }

  if (state == NOT_A_BF_BOOK) {
    const int top = pageHeight / 2 - 90;
    for (int i = 0; i < 2; ++i) {
      const Rect box{20, top + 90 * i, pageWidth - 40, 78};
      renderer.drawRoundedRect(box.x, box.y, box.width, box.height, selectedOption == i ? 4 : 1, 12, true);
      renderer.drawCenteredText(UI_10_FONT_ID, box.y + (box.height - row) / 2,
                                (i == 0 ? tr(STR_BF_LINK_BOOK) : tr(STR_BF_UPLOAD_FILE)));
      TouchRegistry::getInstance().add(box, i, TouchRegistry::Item);
    }
    const auto labels = mappedInput.mapLabels(tr(STR_BACK), tr(STR_SELECT), tr(STR_DIR_UP), tr(STR_DIR_DOWN));
    GUI.drawButtonHints(renderer, labels.btn1, labels.btn2, labels.btn3, labels.btn4);
    renderer.displayBuffer();
    return;
  }

  if (state == SYNCING || state == UPLOADING) {
    renderer.drawCenteredText(UI_10_FONT_ID, (pageHeight - renderer.getLineHeight(UI_10_FONT_ID)) / 2,
                              statusMessage.c_str(), true, EpdFontFamily::BOLD);
    renderer.displayBuffer();
    return;
  }

  if (state == SHOWING_RESULT) {
    renderer.drawCenteredText(UI_10_FONT_ID, 120, tr(STR_PROGRESS_FOUND), true, EpdFontFamily::BOLD);

    const int remoteTocIndex = epub->getTocIndexForSpineIndex(remoteSpine);
    const int localTocIndex = epub->getTocIndexForSpineIndex(currentSpineIndex);
    const std::string remoteChapter = (remoteTocIndex >= 0)
                                          ? epub->getTocItem(remoteTocIndex).title
                                          : (std::string(tr(STR_SECTION_PREFIX)) + std::to_string(remoteSpine + 1));
    const std::string localChapter =
        (localTocIndex >= 0) ? epub->getTocItem(localTocIndex).title
                             : (std::string(tr(STR_SECTION_PREFIX)) + std::to_string(currentSpineIndex + 1));

    renderer.drawText(UI_10_FONT_ID, 20, 120 + row, tr(STR_BF_BROWSE_LIBRARY), true);
    char remoteChapterStr[128];
    snprintf(remoteChapterStr, sizeof(remoteChapterStr), "  %s", remoteChapter.c_str());
    renderer.drawText(UI_10_FONT_ID, 20, 120 + 2 * row, remoteChapterStr);
    char remotePageStr[64];
    snprintf(remotePageStr, sizeof(remotePageStr), "  %.2f%%", remotePosition.percentage);
    renderer.drawText(UI_10_FONT_ID, 20, 120 + 3 * row, remotePageStr);

    renderer.drawText(UI_10_FONT_ID, 20, 120 + 5 * row, tr(STR_STATS_THIS_DEVICE_SCREEN), true);
    char localChapterStr[128];
    snprintf(localChapterStr, sizeof(localChapterStr), "  %s", localChapter.c_str());
    renderer.drawText(UI_10_FONT_ID, 20, 120 + 6 * row, localChapterStr);
    char localPageStr[64];
    snprintf(localPageStr, sizeof(localPageStr), tr(STR_PAGE_TOTAL_OVERALL_FORMAT), currentPage + 1, totalPagesInSpine,
             localPosition.percentage);
    renderer.drawText(UI_10_FONT_ID, 20, 120 + 7 * row, localPageStr);

    const int optionY = 120 + 9 * row;
    const int optionHeight = mappedInput.hasTouch() ? 72 : 30;
    if (mappedInput.hasTouch()) {
      for (int i = 0; i < 2; ++i)
        TouchRegistry::getInstance().add(Rect{0, optionY - 2 + i * optionHeight, pageWidth, optionHeight}, i,
                                         TouchRegistry::Item);
    }

    if (selectedOption == 0) {
      renderer.fillRect(0, optionY - 2, pageWidth - 1, optionHeight);
    }
    renderer.drawText(UI_10_FONT_ID, 20, optionY, tr(STR_BF_USE_POSITION), selectedOption != 0);

    if (selectedOption == 1) {
      renderer.fillRect(0, optionY + optionHeight - 2, pageWidth - 1, optionHeight);
    }
    renderer.drawText(UI_10_FONT_ID, 20, optionY + optionHeight, tr(STR_BF_SEND_POSITION), selectedOption != 1);

    const auto labels = mappedInput.mapLabels(tr(STR_BACK), tr(STR_SELECT), tr(STR_DIR_UP), tr(STR_DIR_DOWN));
    GUI.drawButtonHints(renderer, labels.btn1, labels.btn2, labels.btn3, labels.btn4);
    renderer.displayBuffer();
    return;
  }

  if (state == NO_REMOTE_PROGRESS) {
    renderer.drawCenteredText(UI_10_FONT_ID, (pageHeight / 2) - row, tr(STR_NO_REMOTE_MSG), true, EpdFontFamily::BOLD);
    renderer.drawCenteredText(UI_10_FONT_ID, (pageHeight / 2) + 10, tr(STR_UPLOAD_PROMPT));
    if (mappedInput.hasTouch()) {
      const Rect upload{pageWidth / 2 - 110, pageHeight / 2 + 60, 220, 68};
      renderer.drawRoundedRect(upload.x, upload.y, upload.width, upload.height, 2, 10, true);
      renderer.drawCenteredText(UI_10_FONT_ID, upload.y + 20, tr(STR_UPLOAD));
      TouchRegistry::getInstance().add(upload, 1, TouchRegistry::Item);
    }
    const auto labels = mappedInput.mapLabels(tr(STR_BACK), tr(STR_UPLOAD), "", "");
    GUI.drawButtonHints(renderer, labels.btn1, labels.btn2, labels.btn3, labels.btn4);
    renderer.displayBuffer();
    return;
  }

  if (state == UPLOAD_COMPLETE) {
    renderer.drawCenteredText(UI_10_FONT_ID, (pageHeight - renderer.getLineHeight(UI_10_FONT_ID)) / 2,
                              tr(STR_UPLOAD_SUCCESS), true, EpdFontFamily::BOLD);
    const auto labels = mappedInput.mapLabels(tr(STR_BACK), "", "", "");
    GUI.drawButtonHints(renderer, labels.btn1, labels.btn2, labels.btn3, labels.btn4);
    renderer.displayBuffer();
    return;
  }

  if (state == FILE_SENT) {
    renderer.drawCenteredText(UI_10_FONT_ID, pageHeight / 2 - row, statusMessage.c_str());
    renderer.drawCenteredText(UI_10_FONT_ID, pageHeight / 2 + row, tr(STR_BF_LINK_BOOK));
    renderer.displayBuffer();
    return;
  }

  if (state == SYNC_FAILED) {
    renderer.drawCenteredText(UI_10_FONT_ID, (pageHeight / 2) - row, tr(STR_SYNC_FAILED_MSG), true,
                              EpdFontFamily::BOLD);
    renderer.drawCenteredText(UI_10_FONT_ID, (pageHeight / 2) + 10, statusMessage.c_str());
    const auto labels = mappedInput.mapLabels(tr(STR_BACK), "", "", "");
    GUI.drawButtonHints(renderer, labels.btn1, labels.btn2, labels.btn3, labels.btn4);
    renderer.displayBuffer();
    return;
  }
}

void BookFusionSyncActivity::loop() {
  if (state == NOT_A_BF_BOOK || state == FILE_SENT) {
    if (TouchHeaderBackButton::wasTapped(mappedInput, renderer) ||
        mappedInput.wasReleased(MappedInputManager::Button::Back)) {
      finish();
      return;
    }
    int x, y;
    if (state == FILE_SENT) {
      if (mappedInput.wasScreenTapped(x, y) || mappedInput.wasReleased(MappedInputManager::Button::Confirm)) {
        state = NOT_A_BF_BOOK;
        selectedOption = 0;
        chooseBookAction(0);
      }
      return;
    }
    if (mappedInput.wasReleased(MappedInputManager::Button::Up) ||
        mappedInput.wasReleased(MappedInputManager::Button::Down) ||
        mappedInput.wasReleased(MappedInputManager::Button::Left) ||
        mappedInput.wasReleased(MappedInputManager::Button::Right)) {
      selectedOption ^= 1;
      requestUpdate();
    }
    int item = -1;
    if (mappedInput.wasItemTapped(item) && (item == 0 || item == 1))
      chooseBookAction(item);
    else if (mappedInput.wasReleased(MappedInputManager::Button::Confirm))
      chooseBookAction(selectedOption);
    return;
  }
  if (state == NO_TOKEN || state == SYNC_FAILED || state == UPLOAD_COMPLETE) {
    int x, y;
    if (mappedInput.wasScreenTapped(x, y) || mappedInput.wasReleased(MappedInputManager::Button::Back)) {
      ActivityResult result;
      result.isCancelled = true;
      setResult(std::move(result));
      finish();
    }
    return;
  }

  if ((state == SHOWING_RESULT || state == NO_REMOTE_PROGRESS) &&
      TouchHeaderBackButton::wasTapped(mappedInput, renderer)) {
    ActivityResult result;
    result.isCancelled = true;
    setResult(std::move(result));
    finish();
    return;
  }

  if (state == SHOWING_RESULT) {
    if (mappedInput.wasReleased(MappedInputManager::Button::Up) ||
        mappedInput.wasReleased(MappedInputManager::Button::Left) ||
        mappedInput.wasReleased(MappedInputManager::Button::Down) ||
        mappedInput.wasReleased(MappedInputManager::Button::Right)) {
      selectedOption = (selectedOption + 1) % 2;
      requestUpdate();
    }

    int tapped = -1;
    const bool tappedOption = mappedInput.wasItemTapped(tapped) && (tapped == 0 || tapped == 1);
    if (tappedOption) selectedOption = tapped;
    if (tappedOption || mappedInput.wasReleased(MappedInputManager::Button::Confirm)) {
      if (selectedOption == 0) {
        setResult(BookFusionPageResult{remoteSpine, remoteFraction});
        finish();
      } else {
        performUpload();
      }
    }

    if (mappedInput.wasReleased(MappedInputManager::Button::Back)) {
      ActivityResult result;
      result.isCancelled = true;
      setResult(std::move(result));
      finish();
    }
    return;
  }

  if (state == NO_REMOTE_PROGRESS) {
    int tapped = -1;
    if (mappedInput.wasReleased(MappedInputManager::Button::Confirm) ||
        (mappedInput.wasItemTapped(tapped) && tapped == 1)) {
      performUpload();
    }
    if (mappedInput.wasReleased(MappedInputManager::Button::Back)) {
      ActivityResult result;
      result.isCancelled = true;
      setResult(std::move(result));
      finish();
    }
    return;
  }
}
