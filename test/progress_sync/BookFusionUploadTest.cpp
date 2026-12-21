#include <HalStorage.h>
#include <esp_http_client.h>
#include <gtest/gtest.h>

#include "../../src/network/BookFusionUpload.h"

namespace {
using namespace BookFusionUpload;
std::vector<std::string> urls;
std::vector<FakeHttp> requests;
std::string storageUrl;
int initStatus;
class Upload : public testing::Test {
 protected:
  void SetUp() override {
    files["/a & b.epub"] = std::string(9000, 'x') + std::string("\0end", 4);
    storageUrl = "https://bucket.s3.amazonaws.com/";
    initStatus = 201;
    urls.clear();
    requests.clear();
    onRequest = [](const char* url, FakeHttp& response) {
      urls.emplace_back(url);
      response = {};
      if (urls.size() == 1) {
        response.status = initStatus;
        response.body = "{\"url\":\"" + storageUrl + "\",\"params\":{\"key\":\"k/1\",\"policy\":\"test\"}}";
      } else if (urls.size() == 2) {
        response.status = 204;
      } else {
        response.status = 201;
        response.body = R"({"id":89})";
      }
    };
    onResponse = [](const FakeHttp& h) { requests.push_back(h); };
  }
  void TearDown() override {
    fake = {};
    onRequest = nullptr;
    onResponse = nullptr;
    files.clear();
  }
  Result sendBook() { return send("/a & b.epub", "Title & more", "Author", "sample"); }
};

TEST_F(Upload, StreamsBinaryAndOnlyAuthenticatesToBookFusion) {
  ASSERT_EQ(sendBook(), Sent);
  ASSERT_EQ(requests.size(), 3u);
  EXPECT_EQ(urls[0], "https://www.bookfusion.com/calibre-api/v1/uploads/init");
  EXPECT_EQ(urls[1], storageUrl);
  EXPECT_EQ(urls[2], "https://www.bookfusion.com/calibre-api/v1/uploads/finalize");
  for (const auto& r : requests) EXPECT_TRUE(r.verified);
  EXPECT_EQ(requests[0].auth, "Basic c2FtcGxlOg==");
  EXPECT_NE(requests[0].sent.find("a%20%26%20b.epub"), std::string::npos);
  EXPECT_TRUE(requests[1].auth.empty());
  EXPECT_NE(requests[1].sent.find(files.at("/a & b.epub")), std::string::npos);
  EXPECT_EQ(requests[2].auth, requests[0].auth);
  EXPECT_NE(requests[2].sent.find("key=k%2F1"), std::string::npos);
  EXPECT_NE(requests[2].sent.find("Title%20%26%20more"), std::string::npos);
}
TEST_F(Upload, RejectedBookStopsBeforeStorage) {
  initStatus = 422;
  EXPECT_EQ(sendBook(), Rejected);
  EXPECT_EQ(requests.size(), 1u);
}
TEST_F(Upload, RefusesUntrustedStorageHost) {
  storageUrl = "https://bucket.s3.amazonaws.com.example.org/";
  EXPECT_EQ(sendBook(), Failed);
  EXPECT_EQ(requests.size(), 1u);
}
}  // namespace
