#pragma once

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>

// The default Device Name is the model name plus a short tag that tells two
// readers of the same model apart ("CrossInk X4 7F3A"). Progress sync sends
// this name as the KOSync "device" field, so without the tag two X4s both
// report "CrossInk X4" until someone renames one of them.
//
// The tag is a hash of the factory MAC rather than MAC bytes, so a third-party
// sync server that is shown the name learns nothing about the hardware
// address. Pure functions with no hardware access, so host tests can run them.
namespace DefaultDeviceName {

constexpr size_t kTagChars = 4;

// FNV-1a over the six MAC bytes, folded to 16 bits.
constexpr uint16_t tagFromMac(const uint8_t (&mac)[6]) {
  uint32_t hash = 2166136261u;
  for (const uint8_t byte : mac) {
    hash ^= byte;
    hash *= 16777619u;
  }
  return static_cast<uint16_t>((hash >> 16) ^ (hash & 0xFFFFu));
}

// Writes "<model> <TAG>" into out, which holds maxLength characters plus the
// terminator. When that is too long, a leading "CrossInk " (any case) is
// dropped from the model first. If it still does not fit, out gets the model
// alone and the function returns false.
inline bool format(const char* model, const uint16_t tag, char* out, const size_t maxLength) {
  if (!out || maxLength == 0) return false;
  out[0] = '\0';
  if (!model) return false;

  constexpr char kPrefix[] = "CrossInk ";
  constexpr size_t kPrefixLength = sizeof(kPrefix) - 1;
  constexpr size_t kSuffixLength = 1 + kTagChars;  // space + tag

  const char* base = model;
  if (std::strlen(base) + kSuffixLength > maxLength && std::strlen(base) > kPrefixLength) {
    bool hasPrefix = true;
    for (size_t i = 0; i < kPrefixLength; i++) {
      const char a = base[i] >= 'A' && base[i] <= 'Z' ? static_cast<char>(base[i] - 'A' + 'a') : base[i];
      const char b = kPrefix[i] >= 'A' && kPrefix[i] <= 'Z' ? static_cast<char>(kPrefix[i] - 'A' + 'a') : kPrefix[i];
      if (a != b) {
        hasPrefix = false;
        break;
      }
    }
    if (hasPrefix) base += kPrefixLength;
  }

  if (std::strlen(base) + kSuffixLength > maxLength) {
    std::snprintf(out, maxLength + 1, "%s", model);
    return false;
  }
  std::snprintf(out, maxLength + 1, "%s %04X", base, static_cast<unsigned>(tag));
  return true;
}

}  // namespace DefaultDeviceName
