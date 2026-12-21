#include <esp_http_client.h>
#include <gtest/gtest.h>

#include "../../src/network/HttpRequestBuffer.h"
#include "BookFusionSyncClient.h"
#include "BookFusionTokenStore.h"

extern "C" esp_err_t esp_crt_bundle_attach(void*) { return ESP_OK; }
BookFusionTokenStore BookFusionTokenStore::instance;
void BookFusionTokenStore::setToken(const std::string& token) { accessToken = token; }
using Client = BookFusionSyncClient;

TEST(BookFusion, SendsEscapedQueryAcrossPagesAndClearsForBrowsing) {
  BF_TOKEN_STORE.setToken("test");
  BookFusionSearchResult result;
  fake.body = R"([{"id":42,"title":"A match"}])";
  ASSERT_EQ(Client::searchBooks(2, result, "A \"match\""), Client::OK);
  EXPECT_NE(fake.sent.find(R"("query":"A \"match\"")"), std::string::npos);
  EXPECT_NE(fake.sent.find(R"("page":2)"), std::string::npos);
  EXPECT_EQ(result.books[0].id, 42u);
  fake.body = "[]";
  ASSERT_EQ(Client::searchBooks(1, result, "missing"), Client::OK);
  EXPECT_EQ(result.count, 0);
  ASSERT_EQ(Client::searchBooks(1, result), Client::OK);
  EXPECT_EQ(fake.sent.find("\"query\""), std::string::npos);
}

TEST(BookFusion, KeepsEveryItemAcrossPages) {
  BF_TOKEN_STORE.setToken("test");
  BookFusionSearchResult result;
  fake.body = "[";
  for (int i = 1; i <= 8; ++i) fake.body += (i == 1 ? "" : ",") + std::string("{\"id\":") + std::to_string(i) + "}";
  fake.body += "]";
  ASSERT_EQ(Client::searchBooks(1, result), Client::OK);
  EXPECT_NE(fake.sent.find("\"per_page\":8"), std::string::npos);
  EXPECT_EQ(result.count, 8);
  EXPECT_TRUE(result.hasMore);
  fake.body = "[]";
  EXPECT_EQ(Client::searchBooks(2, result), Client::NOT_FOUND);
  EXPECT_FALSE(result.hasMore);
  EXPECT_EQ(result.books[7].id, 8u);
  fake.body = R"([{"id":9,"authors":[{"name":"A"}]}])";
  ASSERT_EQ(Client::searchBooks(2, result), Client::OK);
  EXPECT_EQ(result.books[0].id, 9u);
  EXPECT_STREQ(result.books[0].authors, "A");
}

TEST(BookFusion, PreservesLongSignedUrlsAcrossShortReads) {
  BF_TOKEN_STORE.setToken("test");
  std::string url;
  const std::string expected = "https://example.org/?" + std::string(4700, 'x');
  fake.body = "{\"url\":\"" + expected + "\"}";
  ASSERT_EQ(Client::getDownloadUrl(3, url), Client::OK);
  EXPECT_EQ(url, expected);
  EXPECT_GT(httpGetTxBytes(url.size()), url.size() + 16);
  EXPECT_EQ(fake.auth, "Bearer test");
  EXPECT_TRUE(fake.verified);
  fake.body = R"({"url":"http://example.org"})";
  EXPECT_EQ(Client::getDownloadUrl(3, url), Client::JSON_ERROR);
}

TEST(BookFusion, BoundsRequestMemoryForRedirects) {
  EXPECT_EQ(httpGetTxBytes(100), 1024);
  EXPECT_GT(httpGetTxBytes(8192), 8192);
  EXPECT_EQ(httpGetTxBytes(8193), 0);
}

TEST(BookFusion, PairingNeverSendsSavedToken) {
  BF_TOKEN_STORE.setToken("test");
  BookFusionDeviceCodeResponse result;
  fake.body = R"({"device_code":"a","user_code":"b"})";
  ASSERT_EQ(Client::requestDeviceCode(result), Client::OK);
  EXPECT_TRUE(fake.auth.empty());
  EXPECT_STREQ(result.userCode, "b");
}

TEST(BookFusion, LibraryDistinguishesHandshakeWriteAndReplyFailures) {
  BF_TOKEN_STORE.setToken("test");
  BookFusionSearchResult result;
  fake.openResult = -1;
  EXPECT_EQ(Client::searchBooks(1, result), Client::CONNECT_FAILED);
  fake.tls = -2;
  EXPECT_EQ(Client::searchBooks(1, result), Client::TLS_FAILED);
  fake.flags = 1;
  EXPECT_EQ(Client::searchBooks(1, result), Client::CERT_FAILED);
  fake = {};
  fake.failWrite = true;
  EXPECT_EQ(Client::searchBooks(1, result), Client::SEND_FAILED);
  fake.failWrite = false;
  fake.headerResult = -1;
  EXPECT_EQ(Client::searchBooks(1, result), Client::RESPONSE_FAILED);
  fake = {};
  fake.status = 401;
  EXPECT_EQ(Client::searchBooks(1, result), Client::AUTH_FAILED);
  fake = {};
}

TEST(BookFusion, LibraryHasRoomForBearerHeaderAndChecksCertificates) {
  BF_TOKEN_STORE.setToken(std::string(511, 'x'));
  BookFusionSearchResult result;
  fake.body = R"([{"id":7}])";
  EXPECT_EQ(Client::searchBooks(1, result), Client::OK);
  EXPECT_TRUE(fake.verified);
  EXPECT_GT(fake.txSize, static_cast<int>(fake.auth.size() + 128));
  EXPECT_EQ(result.books[0].id, 7u);
  BF_TOKEN_STORE.setToken("test");
}
