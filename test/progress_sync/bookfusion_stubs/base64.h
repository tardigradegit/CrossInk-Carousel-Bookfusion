#pragma once
#include <openssl/evp.h>
#include <string>
namespace base64 {
inline std::string encode(const std::string& input) {
  std::string out(4 * ((input.size() + 2) / 3) + 1, 0);
  const auto length = EVP_EncodeBlock(reinterpret_cast<unsigned char*>(out.data()),
                                      reinterpret_cast<const unsigned char*>(input.data()), input.size());
  out.resize(length);
  return out;
}
}
