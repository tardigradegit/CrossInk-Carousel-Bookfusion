#pragma once
#include <string>

namespace BookFusionUpload {
enum Result { Failed, AuthError, Rejected, Sent };
Result send(const std::string& path, const std::string& title, const std::string& author, const std::string& apiKey);
}  // namespace BookFusionUpload
