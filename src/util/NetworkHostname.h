#pragma once

#include <cstddef>

// The Hostname setting names the reader on the local network: in the router's
// client list (DHCP) and as <name>.local for the web portal (mDNS). Names may
// only hold letters, digits and hyphens, so whatever is typed is turned into a
// valid name here: spaces, underscores and dots become hyphens, anything else
// is dropped ("Hannah's X4 Pro" -> "Hannahs-X4-Pro"). Pure, so host tests can
// run it.
namespace NetworkHostname {

// DHCP hostnames are limited to 32 characters by lwIP; mDNS allows 63.
constexpr size_t kMaxLength = 32;
// The mDNS name CrossInk has always used when no hostname is set.
constexpr const char* kDefaultMdnsName = "crosspoint";

// Writes the cleaned-up form of in to out (capacity includes the terminator).
// Returns false, with out empty, when nothing usable is left.
inline bool sanitise(const char* in, char* out, const size_t outCapacity) {
  if (!out || outCapacity == 0) return false;
  out[0] = '\0';
  if (!in) return false;

  const size_t limit = outCapacity - 1 < kMaxLength ? outCapacity - 1 : kMaxLength;
  size_t len = 0;
  bool pendingHyphen = false;
  for (const char* p = in; *p && len < limit; ++p) {
    const char c = *p;
    const bool alnum = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9');
    if (alnum) {
      // A separator only counts between two kept characters, so names never
      // start with a hyphen and runs of separators collapse to one.
      if (pendingHyphen && len > 0) {
        if (len + 1 >= limit) break;
        out[len++] = '-';
      }
      pendingHyphen = false;
      out[len++] = c;
    } else if (c == '-' || c == ' ' || c == '_' || c == '.') {
      pendingHyphen = true;
    }
    // Everything else (punctuation, UTF-8 bytes) is dropped.
  }
  out[len] = '\0';
  return len > 0;
}

}  // namespace NetworkHostname
