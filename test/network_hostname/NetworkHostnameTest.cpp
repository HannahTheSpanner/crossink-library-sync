#include <gtest/gtest.h>

#include <string>

#include "NetworkHostname.h"

namespace {
std::string clean(const char* in, bool* ok = nullptr) {
  char out[NetworkHostname::kMaxLength + 1];
  const bool result = NetworkHostname::sanitise(in, out, sizeof(out));
  if (ok) *ok = result;
  return out;
}
}  // namespace

TEST(NetworkHostname, KeepsValidNamesAsTyped) {
  EXPECT_EQ(clean("hannah-x4pro"), "hannah-x4pro");
  EXPECT_EQ(clean("Bedroom-X3"), "Bedroom-X3");
}

TEST(NetworkHostname, SeparatorsBecomeSingleHyphens) {
  EXPECT_EQ(clean("Hannah X4 Pro"), "Hannah-X4-Pro");
  EXPECT_EQ(clean("my_reader.local"), "my-reader-local");
  EXPECT_EQ(clean("a  -_ b"), "a-b");
}

TEST(NetworkHostname, DropsOtherCharacters) {
  EXPECT_EQ(clean("Hannah's X4 Pro"), "Hannahs-X4-Pro");
  EXPECT_EQ(clean("Lesegerät"), "Lesegert");
  EXPECT_EQ(clean("x4/pro?"), "x4pro");
}

TEST(NetworkHostname, NeverStartsOrEndsWithHyphen) {
  EXPECT_EQ(clean("  -x4- "), "x4");
  EXPECT_EQ(clean("---"), "");
}

TEST(NetworkHostname, EmptyOrUnusableInputGivesNoName) {
  bool ok = true;
  EXPECT_EQ(clean("", &ok), "");
  EXPECT_FALSE(ok);
  EXPECT_EQ(clean("'!?", &ok), "");
  EXPECT_FALSE(ok);
  EXPECT_EQ(clean(nullptr, &ok), "");
  EXPECT_FALSE(ok);
}

TEST(NetworkHostname, LimitsLengthWithoutTrailingHyphen) {
  const std::string full(32, 'a');
  EXPECT_EQ(clean((full + "bbbb").c_str()), full);
  // A separator that would land at character 32 is not kept on its own.
  const std::string thirtyOne(31, 'a');
  EXPECT_EQ(clean((thirtyOne + " b").c_str()), thirtyOne);
}

TEST(NetworkHostname, SmallBufferStillTerminates) {
  char out[4];
  EXPECT_TRUE(NetworkHostname::sanitise("abcdef", out, sizeof(out)));
  EXPECT_STREQ(out, "abc");
}
