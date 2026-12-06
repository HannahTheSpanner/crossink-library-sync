#include <gtest/gtest.h>

#include <cstring>
#include <string>

#include "DefaultDeviceName.h"

namespace {
// CrossPointSettings::MAX_DEVICE_NAME_LENGTH: the setting holds 20 characters.
constexpr size_t kMaxLength = 20;

std::string build(const char* model, const uint16_t tag, bool* fitted = nullptr) {
  char out[kMaxLength + 1];
  std::memset(out, 'x', sizeof(out));
  const bool ok = DefaultDeviceName::format(model, tag, out, kMaxLength);
  if (fitted) *fitted = ok;
  return out;
}
}  // namespace

TEST(DefaultDeviceName, AppendsFourHexDigitTag) {
  EXPECT_EQ(build("CrossInk X4", 0x7F3A), "CrossInk X4 7F3A");
  EXPECT_EQ(build("CrossInk X3", 0x000B), "CrossInk X3 000B");
  EXPECT_EQ(build("Sticky", 0xFFFF), "Sticky FFFF");
}

TEST(DefaultDeviceName, LongestModelThatFitsUsesEveryCharacter) {
  const std::string name = build("CrossInk X4 Pro", 0x1234);
  EXPECT_EQ(name, "CrossInk X4 Pro 1234");
  EXPECT_EQ(name.size(), kMaxLength);
}

TEST(DefaultDeviceName, DropsBrandPrefixWhenTooLongInAnyCase) {
  bool fitted = false;
  EXPECT_EQ(build("Crossink EEGO A4", 0xABCD, &fitted), "EEGO A4 ABCD");
  EXPECT_TRUE(fitted);
  EXPECT_EQ(build("CROSSINK Long Model", 0x0001), "Long Model 0001");
}

TEST(DefaultDeviceName, KeepsModelAloneWhenNothingFits) {
  bool fitted = true;
  EXPECT_EQ(build("Some Very Long Model", 0x0001, &fitted), "Some Very Long Model");
  EXPECT_FALSE(fitted);
}

TEST(DefaultDeviceName, NullModelGivesEmptyName) {
  bool fitted = true;
  EXPECT_EQ(build(nullptr, 0x0001, &fitted), "");
  EXPECT_FALSE(fitted);
}

TEST(DefaultDeviceName, TagIsStableAndSeparatesNeighbouringReaders) {
  constexpr uint8_t a[6] = {0x58, 0xCF, 0x79, 0x10, 0x20, 0x30};
  constexpr uint8_t b[6] = {0x58, 0xCF, 0x79, 0x10, 0x20, 0x31};
  static_assert(DefaultDeviceName::tagFromMac(a) == DefaultDeviceName::tagFromMac(a));
  EXPECT_NE(DefaultDeviceName::tagFromMac(a), DefaultDeviceName::tagFromMac(b));
}

TEST(DefaultDeviceName, TagDoesNotExposeMacBytes) {
  // The last two MAC bytes would be the obvious short ID; the tag must not be them.
  constexpr uint8_t mac[6] = {0x58, 0xCF, 0x79, 0x10, 0xA3, 0xD0};
  EXPECT_NE(DefaultDeviceName::tagFromMac(mac), 0xA3D0);
  EXPECT_NE(DefaultDeviceName::tagFromMac(mac), 0xD0A3);
}
