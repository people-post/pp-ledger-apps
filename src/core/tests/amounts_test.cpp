#include "core/Amounts.h"

#include <gtest/gtest.h>

using namespace apps;

TEST(AmountsTest, AmountsAreWholeUnitsGroupedOrNot) {
  EXPECT_EQ(parseAmount("1,000,000").value(), 1'000'000u);
  EXPECT_EQ(parseAmount("1 000 000").value(), 1'000'000u);
  EXPECT_EQ(parseAmount("1_000").value(), 1'000u);
  EXPECT_EQ(parseAmount("42").value(), 42u);
  EXPECT_FALSE(parseAmount(""));
  EXPECT_FALSE(parseAmount("1.5"));
  EXPECT_FALSE(parseAmount("-3"));
  EXPECT_FALSE(parseAmount("12abc"));
  EXPECT_FALSE(parseAmount("9223372036854775808")); // 2^63
  EXPECT_EQ(parseAmount("9223372036854775807").value(), 9223372036854775807u);
  EXPECT_EQ(formatAmount(1'234'567), "1,234,567");
}

TEST(AmountsTest, ADeadlineBeyondTheChainsLongestWindowIsFlagged) {
  EXPECT_EQ(hoursOverLimit("24", 86400), "");
  EXPECT_EQ(hoursOverLimit("25", 86400), "The chain lets an operation wait at most 24 hours.");
  EXPECT_EQ(hoursOverLimit("25", 90000), ""); // 25 h exactly
  EXPECT_EQ(hoursOverLimit("26", 90000), "The chain lets an operation wait at most 25 hours.");
  EXPECT_EQ(hoursOverLimit("1,000", 0), ""); // the longest is not known
  EXPECT_EQ(hoursOverLimit("many", 86400), ""); // not a number: Make says so
  EXPECT_EQ(hoursOverLimit("", 86400), "");
}

TEST(AmountsTest, ATipIsOldOnceMoreThanAnEpochHasPassed) {
  EXPECT_FALSE(olderThanEpoch(1000, 1600, 600)); // exactly one epoch
  EXPECT_TRUE(olderThanEpoch(1000, 1601, 600));
  EXPECT_FALSE(olderThanEpoch(1000, 900, 600)); // a tip ahead of the clock is not old
  EXPECT_FALSE(olderThanEpoch(1000, 99999, 0)); // epoch length unknown
}
