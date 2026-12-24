#pragma once

#include <cstddef>
#include <cstdio>

// The OPDS Browser's note under a page that had more entries than it can hold
// (adapted from CrossPoint #4767). Library sync streams every entry and never
// truncates, so only the browser shows it.
struct OpdsTruncationNotice {
  bool truncated = false;
  size_t shown = 0;
  size_t total = 0;  // 0 when the page's full size is unknown

  void clear() { *this = {}; }

  // "Showing first N of M" when both counts are known, else the generic text;
  // nullptr when the page was complete.
  const char* text(char* buffer, const size_t capacity, const char* countFormat, const char* generic) const {
    if (!truncated) return nullptr;
    if (shown != 0 && total > shown) {
      const int length =
          snprintf(buffer, capacity, countFormat, static_cast<unsigned>(shown), static_cast<unsigned>(total));
      if (length >= 0 && static_cast<size_t>(length) < capacity) return buffer;
    }
    return generic;
  }
};
