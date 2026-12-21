#include "BookFusionSyncClient.h"

#include <ArduinoJson.h>
#include <Logging.h>
#include <esp_http_client.h>

#include <cstdio>
#include <cstring>
#include <strings.h>

#include "BookFusionTokenStore.h"

// Same device trust bundle and HTTP implementation as CrossInk's OTA client.
extern "C" esp_err_t esp_crt_bundle_attach(void* conf);

namespace {
// ArduinoJson pulls from a bounded buffer. esp_http_client_read handles TLS
// record boundaries and HTTP chunk framing, including long signed URLs.
class Response {
  esp_http_client_handle_t client = nullptr;
  char buffer[512];
  int cursor = 0;
  int length = 0;

 public:
  BookFusionSyncClient::Error failure = BookFusionSyncClient::START_FAILED;
  Response() = default;
  Response(const Response&) = delete;
  Response& operator=(const Response&) = delete;
  ~Response() {
    if (client) esp_http_client_cleanup(client);
  }

  int request(const char* url, const JsonDocument* body, bool authenticated = true) {
    esp_http_client_config_t cfg{};
    cfg.url = url;
    cfg.crt_bundle_attach = esp_crt_bundle_attach;
    // The bearer header may exceed the SDK default once the HTTP method,
    // hostname and content headers are included. Allow one complete header.
    cfg.buffer_size_tx = authenticated ? 1024 + BF_TOKEN_STORE.getToken().size() : 1024;
    cfg.timeout_ms = 30000;
    cfg.method = body ? HTTP_METHOD_POST : HTTP_METHOD_GET;
    cfg.disable_auto_redirect = true;
    client = esp_http_client_init(&cfg);
    if (!client || esp_http_client_set_header(client, "Accept", BookFusionSyncClient::API_ACCEPT) != ESP_OK) return -1;
    if (authenticated) {
      const std::string bearer = "Bearer " + BF_TOKEN_STORE.getToken();
      if (esp_http_client_set_header(client, "Authorization", bearer.c_str()) != ESP_OK) return -1;
    }
    std::string payload;
    if (body) {
      if (body->overflowed() || esp_http_client_set_header(client, "Content-Type", "application/json") != ESP_OK)
        return -1;
      serializeJson(*body, payload);
    }
    const auto opened = esp_http_client_open(client, payload.size());
    if (opened != ESP_OK) {
      int tls = 0, flags = 0;
      esp_http_client_get_and_clear_last_tls_error(client, &tls, &flags);
      LOG_ERR("BFS", "Open failed: err=%d tls=%d flags=%d", static_cast<int>(opened), tls, flags);
      failure = flags ? BookFusionSyncClient::CERT_FAILED
                : tls ? BookFusionSyncClient::TLS_FAILED
                      : BookFusionSyncClient::CONNECT_FAILED;
      return -1;
    }
    failure = BookFusionSyncClient::SEND_FAILED;
    size_t sent = 0;
    while (sent < payload.size()) {
      int n = esp_http_client_write(client, payload.data() + sent, payload.size() - sent);
      if (n <= 0) return -1;
      sent += n;
    }
    failure = BookFusionSyncClient::RESPONSE_FAILED;
    const auto headerResult = esp_http_client_fetch_headers(client);
    if (headerResult < 0) {
      LOG_ERR("BFS", "Fetching response headers failed: %lld", static_cast<long long>(headerResult));
      return -1;
    }
    return esp_http_client_get_status_code(client);
  }

  int read() {
    if (length < 0) return -1;
    if (cursor >= length) {
      length = esp_http_client_read(client, buffer, sizeof(buffer));
      cursor = 0;
      if (length <= 0) return -1;
    }
    return static_cast<unsigned char>(buffer[cursor++]);
  }
  size_t readBytes(char* dest, size_t count) {
    size_t n = 0;
    while (n < count) {
      const int c = read();
      if (c < 0) break;
      dest[n++] = static_cast<char>(c);
    }
    return n;
  }
};
}  // namespace

BookFusionSyncClient::Error BookFusionSyncClient::requestDeviceCode(BookFusionDeviceCodeResponse& out) {
  char url[128];
  snprintf(url, sizeof(url), "%s/api/user/auth/device", BASE_URL);
  LOG_DBG("BFS", "Requesting device code: %s", url);

  Response response;
  JsonDocument body;
  body["client_id"] = CLIENT_ID;
  const int httpCode = response.request(url, &body, false);
  LOG_DBG("BFS", "requestDeviceCode response: %d", httpCode);

  if (httpCode < 0) {
    return NETWORK_ERROR;
  }
  if (httpCode != 200) {
    return SERVER_ERROR;
  }

  JsonDocument doc;
  if (deserializeJson(doc, response) != DeserializationError::Ok) {
    LOG_ERR("BFS", "requestDeviceCode JSON parse error");
    return JSON_ERROR;
  }

  strlcpy(out.deviceCode, doc["device_code"] | "", sizeof(out.deviceCode));
  strlcpy(out.userCode, doc["user_code"] | "", sizeof(out.userCode));
  out.interval = doc["interval"] | 5;
  out.expiresIn = doc["expires_in"] | 600;

  return OK;
}

BookFusionSyncClient::Error BookFusionSyncClient::pollForToken(const char* deviceCode, char* outToken,
                                                               size_t tokenMaxLen) {
  char url[128];
  snprintf(url, sizeof(url), "%s/api/user/auth/token", BASE_URL);

  Response response;
  JsonDocument body;
  body["grant_type"] = DEVICE_CODE_GRANT_TYPE;
  body["client_id"] = CLIENT_ID;
  body["device_code"] = deviceCode;
  const int httpCode = response.request(url, &body, false);
  LOG_DBG("BFS", "pollForToken response: %d", httpCode);

  if (httpCode < 0) {
    return NETWORK_ERROR;
  }

  JsonDocument doc;
  if (deserializeJson(doc, response) != DeserializationError::Ok) {
    LOG_ERR("BFS", "pollForToken JSON parse error");
    return JSON_ERROR;
  }

  if (httpCode == 200) {
    const char* token = doc["access_token"] | "";
    if (token[0] == '\0') {
      return JSON_ERROR;
    }
    if (strlcpy(outToken, token, tokenMaxLen) >= tokenMaxLen) return JSON_ERROR;
    LOG_DBG("BFS", "Token received");
    return OK;
  }

  // Map OAuth error codes
  const char* errCode = doc["error"] | "";
  LOG_DBG("BFS", "pollForToken error: %s", errCode);

  if (strcmp(errCode, "authorization_pending") == 0) return PENDING;
  if (strcmp(errCode, "slow_down") == 0) return SLOW_DOWN;
  if (strcmp(errCode, "expired_token") == 0) return EXPIRED;
  if (strcmp(errCode, "access_denied") == 0) return DENIED;
  // BookFusion returns "invalid_grant" (HTTP 400) while authorization is still
  // pending — non-standard, but the official Lua plugin keeps polling on any
  // unrecognised error, so we do the same.
  if (strcmp(errCode, "invalid_grant") == 0) return PENDING;

  return SERVER_ERROR;
}

// --- Progress ---

BookFusionSyncClient::Error BookFusionSyncClient::getProgress(uint32_t bookId, BookFusionPosition& out) {
  if (!BF_TOKEN_STORE.hasToken()) {
    return NO_TOKEN;
  }

  char url[128];
  snprintf(url, sizeof(url), "%s/api/user/books/%lu/reading_position", BASE_URL, (unsigned long)bookId);
  LOG_DBG("BFS", "getProgress: %s", url);

  Response response;
  const int httpCode = response.request(url, nullptr);
  if (httpCode == 200) {
    JsonDocument doc;
    if (deserializeJson(doc, response) != DeserializationError::Ok) {
      LOG_ERR("BFS", "getProgress JSON parse error");
      return JSON_ERROR;
    }

    if (!doc["percentage"].is<float>() || !doc["chapter_index"].is<int>() ||
        !doc["page_position_in_book"].is<float>()) return JSON_ERROR;
    out.percentage = doc["percentage"].as<float>();
    out.chapterIndex = doc["chapter_index"] | 0;
    out.pagePositionInBook = doc["page_position_in_book"] | 0.0f;

    if (out.percentage < 0 || out.percentage > 100 || out.chapterIndex < 0 ||
        out.pagePositionInBook < 0 || out.pagePositionInBook > 1) return JSON_ERROR;
    LOG_DBG("BFS", "Remote progress: %.2f%%, chapter %d", out.percentage, out.chapterIndex);
    return OK;
  }

  LOG_DBG("BFS", "getProgress response: %d", httpCode);

  if (httpCode == 404) return NOT_FOUND;
  if (httpCode == 401) return AUTH_FAILED;
  if (httpCode < 0) return NETWORK_ERROR;
  return SERVER_ERROR;
}

BookFusionSyncClient::Error BookFusionSyncClient::setProgress(uint32_t bookId, const BookFusionPosition& pos) {
  if (!BF_TOKEN_STORE.hasToken()) {
    return NO_TOKEN;
  }

  char url[128];
  snprintf(url, sizeof(url), "%s/api/user/books/%lu/reading_position", BASE_URL, (unsigned long)bookId);
  LOG_DBG("BFS", "setProgress: %s (%.2f%%)", url, pos.percentage);

  Response response;
  JsonDocument body;
  body["percentage"] = pos.percentage;
  body["chapter_index"] = pos.chapterIndex;
  body["page_position_in_book"] = pos.pagePositionInBook;
  const int httpCode = response.request(url, &body);
  LOG_DBG("BFS", "setProgress response: %d", httpCode);

  if (httpCode == 200 || httpCode == 201) return OK;
  if (httpCode == 401) return AUTH_FAILED;
  if (httpCode < 0) return NETWORK_ERROR;
  return SERVER_ERROR;
}

// --- Library Browse & Download ---

BookFusionSyncClient::Error BookFusionSyncClient::searchBooks(int page, BookFusionSearchResult& out,
                                                               const std::string& query) {
  if (!BF_TOKEN_STORE.hasToken()) return NO_TOKEN;

  char url[128];
  snprintf(url, sizeof(url), "%s/api/user/books/search", BASE_URL);

  Response response;
  JsonDocument reqBody;
  reqBody["page"] = page;
  reqBody["per_page"] = BookFusionSearchResult::MAX_BOOKS;
  reqBody["sort"] = "added_at-desc";
  const int httpCode = response.request(url, &reqBody);
  LOG_DBG("BFS", "searchBooks page=%d response: %d", page, httpCode);
  if (httpCode < 0) return response.failure;
  if (httpCode == 401) {
    return AUTH_FAILED;
  }
  if (httpCode != 200) {
    return SERVER_ERROR;
  }

  // Build a filter that discards every field except the four we display.
  // BookFusion books carry ~20 fields (cover URLs, descriptions, etc.); keeping
  // only what we need reduces JsonDocument heap from ~30 KB to ~5 KB.
  JsonDocument filter;
  filter[0]["id"] = true;
  filter[0]["title"] = true;
  filter[0]["format"] = true;
  filter[0]["authors"][0]["name"] = true;

  JsonDocument doc;
  const auto parseErr = deserializeJson(doc, response, DeserializationOption::Filter(filter));

  if (parseErr != DeserializationError::Ok) {
    LOG_ERR("BFS", "searchBooks JSON parse error: %s", parseErr.c_str());
    return JSON_ERROR;
  }

  if (!doc.is<JsonArray>()) {
    LOG_ERR("BFS", "searchBooks: expected JSON array");
    return JSON_ERROR;
  }

  JsonArray arr = doc.as<JsonArray>();
  // The server offsets by per_page. Never discard a lookahead item.
  // For an exact multiple, keep the last full page when the next is empty.
  if (page > 1 && arr.size() == 0) {
    out.hasMore = false;
    return NOT_FOUND;
  }
  // Page through the normal library. The server can ignore a query and
  // return unrelated books. Match before truncating the display fields.
  out.hasMore = arr.size() >= BookFusionSearchResult::MAX_BOOKS;
  int matches = 0;
  const auto contains = [&query](const char* text) {
    for (; *text; ++text) {
      if (strncasecmp(text, query.c_str(), query.size()) == 0) return true;
    }
    return false;
  };

  for (JsonObject book : arr) {
    if (matches >= BookFusionSearchResult::MAX_BOOKS) break;
    const uint32_t id = book["id"] | static_cast<uint32_t>(0);
    if (id == 0) continue;
    if (!query.empty() && !contains(book["title"] | "")) {
      bool found = false;
      for (JsonObject author : book["authors"].as<JsonArray>()) {
        if (contains(author["name"] | "")) {
          found = true;
          break;
        }
      }
      if (!found) continue;
    }

    BookFusionBook& b = out.books[matches++];
    b.id = id;

    strlcpy(b.title, book["title"] | "Untitled", sizeof(b.title));
    strlcpy(b.format, book["format"] | "epub", sizeof(b.format));

    // Concatenate author names from the authors array.
    b.authors[0] = '\0';
    JsonArray authors = book["authors"].as<JsonArray>();
    bool first = true;
    for (JsonObject author : authors) {
      const char* name = author["name"] | "";
      if (name[0] != '\0') {
        if (!first) strlcat(b.authors, ", ", sizeof(b.authors));
        strlcat(b.authors, name, sizeof(b.authors));
        first = false;
      }
    }

  }

  // Preserve the last visible matches while scanning subsequent pages.
  if (!query.empty() && page > 1 && matches == 0) return NOT_FOUND;
  out.count = matches;
  LOG_DBG("BFS", "searchBooks: %d books on page %d, hasMore=%d", out.count, page, out.hasMore);
  return OK;
}

BookFusionSyncClient::Error BookFusionSyncClient::getDownloadUrl(uint32_t bookId, std::string& outUrl) {
  if (!BF_TOKEN_STORE.hasToken()) return NO_TOKEN;

  char url[128];
  snprintf(url, sizeof(url), "%s/api/user/books/%lu/download", BASE_URL, static_cast<unsigned long>(bookId));

  Response response;
  JsonDocument body;
  body.to<JsonObject>();
  const int httpCode = response.request(url, &body);
  LOG_DBG("BFS", "getDownloadUrl book=%lu response: %d", static_cast<unsigned long>(bookId), httpCode);

  if (httpCode < 0) {
    return NETWORK_ERROR;
  }
  if (httpCode == 401) {
    return AUTH_FAILED;
  }
  if (httpCode == 403 || httpCode == 404) {
    return NOT_FOUND;
  }
  if (httpCode != 200) {
    return SERVER_ERROR;
  }

  JsonDocument filter;
  filter["url"] = true;

  JsonDocument doc;
  const auto parseErr = deserializeJson(doc, response, DeserializationOption::Filter(filter));

  if (parseErr != DeserializationError::Ok) {
    LOG_ERR("BFS", "getDownloadUrl JSON parse error: %s", parseErr.c_str());
    return JSON_ERROR;
  }

  const char* dlUrl = doc["url"] | "";
  if (dlUrl[0] == '\0') {
    LOG_ERR("BFS", "getDownloadUrl: missing url field");
    return JSON_ERROR;
  }

  if (strncmp(dlUrl, "https://", 8) != 0) return JSON_ERROR;
  outUrl = dlUrl;
  LOG_DBG("BFS", "getDownloadUrl: ok");
  return OK;
}

const char* BookFusionSyncClient::errorString(Error error) {
  switch (error) {
    case OK:
      return "Success";
    case NO_TOKEN:
      return "Not logged in to BookFusion";
    case START_FAILED:
      return "Cannot start BookFusion request";
    case CONNECT_FAILED:
      return "Cannot reach BookFusion";
    case TLS_FAILED:
      return "Secure connection failed";
    case CERT_FAILED:
      return "Certificate check failed";
    case SEND_FAILED:
      return "Library request interrupted";
    case RESPONSE_FAILED:
      return "No reply from BookFusion";
    case NETWORK_ERROR:
      return "Network error";
    case AUTH_FAILED:
      return "Authentication failed";
    case SERVER_ERROR:
      return "Server error (try again later)";
    case JSON_ERROR:
      return "JSON parse error";
    case NOT_FOUND:
      return "No progress found";
    case PENDING:
      return "Authorization pending";
    case SLOW_DOWN:
      return "Slow down polling";
    case EXPIRED:
      return "Device code expired";
    case DENIED:
      return "Authorization denied";
    default:
      return "Unknown error";
  }
}
