#pragma once
#include <cstddef>

// ESP HTTP must fit the complete request line (including signed query) in TX.
// Leave space for framing and headers, and bound allocations on redirects.
constexpr int httpGetTxBytes(std::size_t urlBytes) {
  if (urlBytes > 8192) return 0;
  return urlBytes <= 768 ? 1024 : static_cast<int>(urlBytes + 256);
}
