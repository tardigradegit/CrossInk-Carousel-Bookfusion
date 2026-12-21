#include "BookFusionTokenStore.h"

#include <HalStorage.h>
#include <Logging.h>
#include <ObfuscationUtils.h>

#include "BookFusionJsonIO.h"

BookFusionTokenStore BookFusionTokenStore::instance;

namespace {
constexpr char BF_FILE_JSON[] = "/.crosspoint/bookfusion.json";
}  // namespace

bool BookFusionTokenStore::saveToFile() const {
  Storage.mkdir("/.crosspoint");
  return BookFusionJsonIO::save(*this, BF_FILE_JSON);
}

bool BookFusionTokenStore::loadFromFile() {
  if (!Storage.exists(BF_FILE_JSON)) {
    LOG_DBG("BFS", "No BookFusion token file found");
    return false;
  }

  String json = Storage.readFile(BF_FILE_JSON);
  if (json.isEmpty()) {
    LOG_DBG("BFS", "BookFusion token file is empty");
    return false;
  }

  return BookFusionJsonIO::load(*this, json.c_str());
}

void BookFusionTokenStore::setToken(const std::string& token) {
  if (accessToken != token) {
    autoSend = false;
    uploadKey.clear();
  }
  accessToken = token;
  LOG_DBG("BFS", "BookFusion token set (%zu chars)", token.size());
}

void BookFusionTokenStore::clearToken() {
  setToken({});
  saveToFile();
  LOG_DBG("BFS", "BookFusion token cleared");
}

bool BookFusionTokenStore::setAutoSend(bool value) {
  const bool old = autoSend;
  autoSend = value;
  if (saveToFile()) return true;
  autoSend = old;
  return false;
}

bool BookFusionTokenStore::setUploadKey(std::string value) {
  uploadKey.swap(value);
  if (saveToFile()) return true;
  uploadKey.swap(value);
  return false;
}
