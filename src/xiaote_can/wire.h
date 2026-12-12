#pragma once
#include <stdint.h>
#include <stddef.h>
#include <string.h>

namespace xiaote_display {
// A complete 25-byte status frame plus the ATT write command header.
constexpr uint16_t minWriteMtu = 28;

inline uint8_t checksum(const uint8_t *data, size_t n) {
  uint8_t sum = 0;
  for (size_t i = 0; i < n; ++i) sum += data[i];
  return sum;
}

template <size_t N>
inline void seal(uint8_t (&frame)[N]) {
  frame[N - 1] = checksum(frame, N - 1);
}

inline bool validName(const char *s) {
  constexpr char prefix[] = "XiaoteScreen_";
  if (!s || strncmp(s, prefix, sizeof(prefix) - 1) != 0) return false;
  size_t n = strlen(s);
  if (n < sizeof(prefix) || n > 31) return false;
  for (size_t i = sizeof(prefix) - 1; i < n; ++i) {
    char c = s[i];
    if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
          (c >= '0' && c <= '9') || c == '-' || c == '_')) return false;
  }
  return true;
}

}  // namespace xiaote_display
