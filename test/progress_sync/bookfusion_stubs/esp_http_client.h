#pragma once
#include <algorithm>
#include <cstring>
#include <string>

using esp_err_t = int;
constexpr int ESP_OK = 0, HTTP_METHOD_GET = 0, HTTP_METHOD_POST = 1;
struct esp_http_client_config_t {
  const char* url;
  int (*crt_bundle_attach)(void*);
  int timeout_ms, method, buffer_size_tx;
  bool disable_auto_redirect;
};
struct FakeHttp {
  std::string body, sent, auth;
  size_t offset = 0;
  int status = 200;
  int openResult = 0, tls = 0, flags = 0, headerResult = 0, txSize = 0;
  bool failWrite = false;
  bool verified = false;
};
inline FakeHttp fake;
inline void (*onRequest)(const char*, FakeHttp&) = nullptr;
inline void (*onResponse)(const FakeHttp&) = nullptr;
using esp_http_client_handle_t = FakeHttp*;
inline FakeHttp* esp_http_client_init(esp_http_client_config_t* cfg) {
  if (onRequest) onRequest(cfg->url, fake);
  fake.verified = cfg->crt_bundle_attach && cfg->disable_auto_redirect;
  fake.txSize = cfg->buffer_size_tx;
  fake.offset = 0;
  fake.sent.clear();
  fake.auth.clear();
  return &fake;
}
inline int esp_http_client_set_header(FakeHttp* h, const char* name, const char* val) {
  if (std::strcmp(name, "Authorization") == 0) h->auth = val;
  return ESP_OK;
}
inline int esp_http_client_open(FakeHttp* h, int) { return h->openResult; }
inline int esp_http_client_get_and_clear_last_tls_error(FakeHttp* h, int* tls, int* flags) {
  *tls = h->tls;
  *flags = h->flags;
  return ESP_OK;
}
inline int esp_http_client_write(FakeHttp* h, const char* data, int len) {
  if (h->failWrite) return -1;
  const int n = std::min(7, len);
  h->sent.append(data, n);
  return n;
}
inline int esp_http_client_fetch_headers(FakeHttp* h) { return h->headerResult; }
inline int esp_http_client_get_status_code(FakeHttp* h) { return h->status; }
inline int esp_http_client_read(FakeHttp* h, char* dst, int len) {
  const auto n = h->body.copy(dst, std::min(len, 11), h->offset);
  h->offset += n;
  return n;
}
inline void esp_http_client_cleanup(FakeHttp* h) { if (onResponse) onResponse(*h); }
