#include "BookFusionUpload.h"

#include <Arduino.h>
#include <ArduinoJson.h>
#include <HalStorage.h>
#include <base64.h>
#include <esp_crt_bundle.h>
#include <esp_http_client.h>
#include <esp_random.h>
#if __has_include(<mbedtls/sha256.h>)
#include <mbedtls/sha256.h>
#else
#define MBEDTLS_DECLARE_PRIVATE_IDENTIFIERS
#include <mbedtls/private/sha256.h>
#endif
#include <algorithm>
#include <memory>

namespace BookFusionUpload {
namespace {
constexpr size_t kChunk = 4096;
constexpr char kHex[] = "0123456789abcdef";
constexpr char kUploads[] = "https://www.bookfusion.com/calibre-api/v1/uploads/";

std::string encode(const std::string& value) {
  constexpr char digits[] = "0123456789ABCDEF";
  std::string out;
  for (unsigned char c : value) {
    if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' || c == '_' ||
        c == '.' || c == '~') {
      out += c;
    } else {
      out += '%';
      out += digits[c >> 4];
      out += digits[c & 15];
    }
  }
  return out;
}

struct Digest {
  mbedtls_sha256_context ctx;
  Digest() { mbedtls_sha256_init(&ctx); }
  ~Digest() { mbedtls_sha256_free(&ctx); }
  bool start() { return mbedtls_sha256_starts(&ctx, 0) == 0; }
  bool add(const uint8_t* buf, size_t size) { return mbedtls_sha256_update(&ctx, buf, size) == 0; }
  std::string finish() {
    uint8_t data[32];
    if (mbedtls_sha256_finish(&ctx, data) != 0) return {};
    std::string hex;
    for (uint8_t c : data) {
      hex += kHex[c >> 4];
      hex += kHex[c & 15];
    }
    return hex;
  }
};

struct Post {
  esp_http_client_handle_t client = nullptr;
  ~Post() {
    if (client) esp_http_client_cleanup(client);
  }
  bool open(const std::string& url, const std::string& type, size_t length, const std::string& auth = {}) {
    esp_http_client_config_t cfg{};
    cfg.url = url.c_str();
    cfg.method = HTTP_METHOD_POST;
    cfg.disable_auto_redirect = true;
    cfg.crt_bundle_attach = esp_crt_bundle_attach;
    cfg.timeout_ms = 30000;
    cfg.buffer_size_tx = 2048 + url.size();
    client = esp_http_client_init(&cfg);
    return client && esp_http_client_set_header(client, "Content-Type", type.c_str()) == ESP_OK &&
           esp_http_client_set_header(client, "Accept", "application/json") == ESP_OK &&
           (auth.empty() || esp_http_client_set_header(client, "Authorization", auth.c_str()) == ESP_OK) &&
           esp_http_client_open(client, length) == ESP_OK;
  }
  bool write(const char* data, size_t size) {
    while (size) {
      const int n = esp_http_client_write(client, data, size);
      if (n <= 0) return false;
      size -= n;
      data += n;
    }
    return true;
  }
  int status() {
    if (esp_http_client_fetch_headers(client) < 0) return -1;
    return esp_http_client_get_status_code(client);
  }
};

int form(const char* step, const std::string& auth, const std::string& body, JsonDocument& response) {
  Post post;
  if (!post.open(std::string(kUploads) + step, "application/x-www-form-urlencoded", body.size(), auth) ||
      !post.write(body.data(), body.size()))
    return -1;
  const int status = post.status();
  if (status != 201) return status;
  std::string json;
  char buf[512];
  while (json.size() < 16384) {
    const int n = esp_http_client_read(post.client, buf, sizeof(buf));
    if (n < 0) return -1;
    if (n == 0) break;
    json.append(buf, n);
  }
  if (json.size() >= 16384 || deserializeJson(response, json) || response.overflowed()) return -1;
  return status;
}

// Storage gets only the signed multipart fields, never the reader token or Calibre key.
bool sendFile(const std::string& url, JsonObject params, const std::string& path, size_t size, uint8_t* buf) {
  if (url.compare(0, 8, "https://") != 0 || url.size() > 4096) return false;
  const std::string host = url.substr(8, url.find('/', 8) - 8);
  if (host.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789.-") != std::string::npos ||
      (host.size() <= 14 || host.compare(host.size() - 14, 14, ".amazonaws.com") != 0))
    return false;
  const std::string boundary = "----CrossInk" + std::to_string(esp_random()) + std::to_string(esp_random());
  std::string prefix;
  for (JsonPair param : params) {
    std::string key = param.key().c_str();
    if (key.find_first_of("\"\r\n") != std::string::npos || !param.value().is<const char*>()) return false;
    prefix += "--" + boundary + "\r\nContent-Disposition: form-data; name=\"" + key + "\"\r\n\r\n";
    prefix += param.value().as<const char*>();
    prefix += "\r\n";
  }
  std::string name = path.substr(path.find_last_of('/') + 1);
  for (char& c : name) {
    if (c == '"' || c == '\\' || c == '\r' || c == '\n') c = '_';
  }
  prefix += "--" + boundary + "\r\nContent-Disposition: form-data; name=\"file\"; filename=\"" + name +
            "\"\r\nContent-Type: application/epub+zip\r\n\r\n";
  const std::string suffix = "\r\n--" + boundary + "--\r\n";
  FsFile file;
  if (!Storage.openFileForRead("BF", path.c_str(), file) || file.fileSize64() != size) return false;
  Post upload;
  if (!upload.open(url, "multipart/form-data; boundary=" + boundary, prefix.size() + size + suffix.size()) ||
      !upload.write(prefix.data(), prefix.size()))
    return false;
  while (size) {
    const size_t count = std::min(size, kChunk);
    if (file.read(buf, count) != int(count) || !upload.write(reinterpret_cast<char*>(buf), count)) return false;
    size -= count;
    delay(1);
  }
  return upload.write(suffix.data(), suffix.size()) && upload.status() == 204;
}
}  // namespace

Result send(const std::string& path, const std::string& title, const std::string& author, const std::string& apiKey) {
  if (apiKey.empty() || apiKey.find_first_of(":\r\n") != std::string::npos) return AuthError;
  FsFile file;
  if (!Storage.openFileForRead("BF", path.c_str(), file)) return Failed;
  const auto size = file.fileSize64();
  if (!size || size > 0x7ff00000u) return Failed;
  std::unique_ptr<uint8_t[]> buf(new (std::nothrow) uint8_t[kChunk]);
  Digest hash;
  if (!buf || !hash.start()) return Failed;
  for (size_t offset = 0; offset < size;) {
    const size_t count = std::min<size_t>(kChunk, size - offset);
    if (file.read(buf.get(), count) != int(count) || !hash.add(buf.get(), count)) return Failed;
    offset += count;
    if (offset % 65536 == 0) delay(1);
  }
  file.close();
  const std::string digest = hash.finish();
  const std::string metadata = title + author;
  if (digest.empty() || !hash.start() || !hash.add(reinterpret_cast<const uint8_t*>(metadata.data()), metadata.size()))
    return Failed;
  const std::string metaDigest = hash.finish();
  if (metaDigest.empty()) return Failed;
  const std::string auth = std::string("Basic ") + base64::encode((apiKey + ":").c_str()).c_str();
  JsonDocument data;
  const std::string filename = path.substr(path.find_last_of('/') + 1);
  const int status = form("init", auth, "filename=" + encode(filename) + "&digest=" + digest, data);
  if (status == 401 || status == 403) return AuthError;
  if (status == 422) return Rejected;
  if (status != 201) return Failed;
  const std::string key = data["params"]["key"] | "";
  if (key.empty() || !sendFile(data["url"] | "", data["params"].as<JsonObject>(), path, size, buf.get())) return Failed;
  data.clear();
  std::string body = "key=" + encode(key) + "&digest=" + digest + "&metadata[calibre_metadata_digest]=" + metaDigest;
  if (!title.empty()) body += "&metadata[title]=" + encode(title);
  if (!author.empty()) body += "&metadata[author_list][]=" + encode(author);
  // Calibre resource IDs may differ from the user's reading-position IDs.
  // Require explicit library selection before associating the local EPUB.
  if (form("finalize", auth, body, data) != 201 || data["id"].isNull()) return Failed;
  return Sent;
}
}  // namespace BookFusionUpload
