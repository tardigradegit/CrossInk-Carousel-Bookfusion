#include "BookFusionJsonIO.h"

#include <ArduinoJson.h>
#include <HalStorage.h>
#include <Logging.h>
#include <ObfuscationUtils.h>

#include "BookFusionTokenStore.h"

namespace BookFusionJsonIO {

bool save(const BookFusionTokenStore& store, const char* path) {
  JsonDocument doc;
  doc["token_obf"] = obfuscation::obfuscateToBase64(store.accessToken);

  doc["send_on_close"] = store.autoSend;
  if (!store.uploadKey.empty()) doc["upload_obf"] = obfuscation::obfuscateToBase64(store.uploadKey);
  if (doc.overflowed()) return false;
  String json;
  serializeJson(doc, json);
  return Storage.writeFile(path, json);
}

bool load(BookFusionTokenStore& store, const char* json) {
  JsonDocument doc;
  auto error = deserializeJson(doc, json);
  if (error) {
    LOG_ERR("BFS", "JSON parse error loading BookFusion token: %s", error.c_str());
    return false;
  }

  bool ok = false;
  store.accessToken = obfuscation::deobfuscateFromBase64(doc["token_obf"] | "", &ok);
  if (!ok) {
    store.accessToken.clear();
    return false;
  }

  store.autoSend = doc["send_on_close"] | false;
  store.uploadKey.clear();
  if (doc["upload_obf"].is<const char*>()) {
    store.uploadKey = obfuscation::deobfuscateFromBase64(doc["upload_obf"].as<const char*>(), &ok);
    if (!ok) store.uploadKey.clear();
  }
  LOG_DBG("BFS", "Loaded BookFusion token");
  return true;
}

}  // namespace BookFusionJsonIO
