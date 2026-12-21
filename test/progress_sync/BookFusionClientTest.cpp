#include <esp_http_client.h>
#include <gtest/gtest.h>

#include "../../src/network/HttpRequestBuffer.h"
#include "BookFusionSyncClient.h"
#include "BookFusionTokenStore.h"

extern "C" esp_err_t esp_crt_bundle_attach(void*) { return ESP_OK; }
BookFusionTokenStore BookFusionTokenStore::instance;
void BookFusionTokenStore::setToken(const std::string& token) { accessToken = token; }
using Client = BookFusionSyncClient;

TEST(BookFusion, FiltersUnmodifiedLibraryByFullTitleAndAuthor) {
  BF_TOKEN_STORE.setToken("test");
  BookFusionSearchResult result;
  fake.body = R"([{"id":1,"title":"Other"},{"id":2,"title":"The Long Night"},
                  {"id":3,"authors":[{"name":"A"},{"name":"Night Owl"}]},
                  {"id":4,"title":"12345678901234567890123456789012345678901234567890123456789012345night"}])";
  ASSERT_EQ(Client::searchBooks(1, result, "NIGHT"), Client::OK);
  EXPECT_EQ(result.count, 3);
  EXPECT_EQ(result.books[0].id, 2u);
  EXPECT_EQ(result.books[1].id, 3u);
  EXPECT_EQ(result.books[2].id, 4u);
  EXPECT_EQ(fake.sent.find("\"query\""), std::string::npos);
  ASSERT_EQ(Client::searchBooks(1, result, "missing"), Client::OK);
  EXPECT_EQ(result.count, 0);
  EXPECT_FALSE(result.hasMore);
  ASSERT_EQ(Client::searchBooks(1, result), Client::OK);
  EXPECT_EQ(result.count, 4);
}

TEST(BookFusion, SkipsUnmatchedPagesAndPreservesLastHitAtEnd) {
  BF_TOKEN_STORE.setToken("test");
  BookFusionSearchResult result;
  fake.body = R"([{"id":1},{"id":2},{"id":3},{"id":4},{"id":5},{"id":6},{"id":7},{"id":8}])";
  ASSERT_EQ(Client::searchBooks(1, result, "needle"), Client::OK);
  EXPECT_EQ(result.count, 0);
  EXPECT_TRUE(result.hasMore);
  ASSERT_EQ(Client::searchBooks(2, result, "needle"), Client::NOT_FOUND);
  EXPECT_TRUE(result.hasMore);
  fake.body = R"([{"id":9,"title":"Needle"},{"id":10},{"id":11},{"id":12},{"id":13},{"id":14},{"id":15},{"id":16}])";
  ASSERT_EQ(Client::searchBooks(3, result, "needle"), Client::OK);
  EXPECT_EQ(result.count, 1);
  EXPECT_TRUE(result.hasMore);
  fake.body = R"([{"id":17,"title":"Other"}])";
  ASSERT_EQ(Client::searchBooks(4, result, "needle"), Client::NOT_FOUND);
  EXPECT_FALSE(result.hasMore);
  EXPECT_EQ(result.count, 1);
  EXPECT_EQ(result.books[0].id, 9u);
}

TEST(BookFusion, CloseOnlySendsValidProgressAheadOfCloud) {
  const BookFusionPosition here{50, 0.5f, 5};
  EXPECT_TRUE(Client::shouldSendOnClose(here, {}, Client::NOT_FOUND));
  EXPECT_TRUE(Client::shouldSendOnClose(here, {40, 0.4f, 4}, Client::OK));
  EXPECT_FALSE(Client::shouldSendOnClose(here, {60, 0.6f, 6}, Client::OK));
  EXPECT_FALSE(Client::shouldSendOnClose(here, {40, 0.6f, 6}, Client::OK));
  EXPECT_FALSE(Client::shouldSendOnClose(here, here, Client::OK));
  EXPECT_FALSE(Client::shouldSendOnClose(here, {}, Client::NETWORK_ERROR));
  EXPECT_FALSE(Client::shouldSendOnClose({}, {}, Client::NOT_FOUND));
  fake = {};
  BF_TOKEN_STORE.setToken("test");
  BookFusionPosition remote;
  fake.body = R"({"percentage":5})";
  EXPECT_EQ(Client::getProgress(1, remote), Client::JSON_ERROR);
  fake = {};
}

TEST(BookFusion, ReadsAndUploadsPositionOnlyOnRequest) {
  BF_TOKEN_STORE.setToken("test");
  fake = {};
  fake.status = 404;
  BookFusionPosition remote;
  EXPECT_EQ(Client::getProgress(42, remote), Client::NOT_FOUND);
  EXPECT_TRUE(fake.sent.empty());
  fake.status = 200;
  fake.body = R"({"percentage":32.5,"chapter_index":4,"page_position_in_book":0.25})";
  ASSERT_EQ(Client::getProgress(42, remote), Client::OK);
  EXPECT_FLOAT_EQ(remote.percentage, 32.5f);
  EXPECT_EQ(remote.chapterIndex, 4);
  EXPECT_FLOAT_EQ(remote.pagePositionInBook, 0.25f);
  EXPECT_TRUE(fake.sent.empty());
  fake.status = 201;
  ASSERT_EQ(Client::setProgress(42, {50.5f, 0.5f, 8}), Client::OK);
  EXPECT_NE(fake.sent.find(R"("percentage":50.5)"), std::string::npos);
  EXPECT_NE(fake.sent.find(R"("chapter_index":8)"), std::string::npos);
  EXPECT_NE(fake.sent.find(R"("page_position_in_book":0.5)"), std::string::npos);
  EXPECT_EQ(fake.auth, "Bearer test");
  fake.status = 401;
  EXPECT_EQ(Client::setProgress(42, remote), Client::AUTH_FAILED);
  fake = {};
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
