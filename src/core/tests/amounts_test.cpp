#include "core/Amounts.h"
#include "core/UnitNames.h"
#include "core/TokenUnits.h"

#include <gtest/gtest.h>

#include <cstdint>
#include <limits>

using namespace apps;

// The units' names, from the one place that holds them (UnitNames.h): a new name changes no test here.
const std::string kPPTokens = apps::unitNamed(apps::kNativeUnit, false);
const std::string kPPToken = apps::unitNamed(apps::kNativeUnit, true);
const std::string kBaseUnits = apps::baseUnits();

namespace {
constexpr uint64_t kMaxBase = static_cast<uint64_t>(std::numeric_limits<int64_t>::max());
} // namespace

TEST(AmountsTest, NumbersAreWholeGroupedOrNot) {
  EXPECT_EQ(parseNumber("1,000,000").value(), 1'000'000u);
  EXPECT_EQ(parseNumber("1 000 000").value(), 1'000'000u);
  EXPECT_EQ(parseNumber("1_000").value(), 1'000u);
  EXPECT_EQ(parseNumber("42").value(), 42u);
  EXPECT_FALSE(parseNumber(""));
  EXPECT_FALSE(parseNumber("1.5"));
  EXPECT_FALSE(parseNumber("-3"));
  EXPECT_FALSE(parseNumber("12abc"));
  EXPECT_FALSE(parseNumber("9223372036854775808")); // 2^63
  EXPECT_EQ(parseNumber("9223372036854775807").value(), kMaxBase);
  EXPECT_EQ(formatNumber(1'234'567), "1,234,567");
}

TEST(AmountsTest, AnAmountReadsInItsTokensUnits) {
  EXPECT_EQ(formatUnits(1'000'000, 6), "1");
  EXPECT_EQ(formatUnits(1, 6), "0.000001");
  EXPECT_EQ(formatUnits(0, 6), "0");
  EXPECT_EQ(formatUnits(1'234'567'891, 6), "1,234.567891");
  EXPECT_EQ(formatUnits(1'500'000, 6), "1.5") << "trailing zeros dropped";
  EXPECT_EQ(formatUnits(1'234'567, 0), "1,234,567") << "a whole token";
  EXPECT_EQ(formatUnits(12'345, 2), "123.45");
  EXPECT_EQ(formatUnits(1, 18), "0.000000000000000001");
  EXPECT_EQ(formatUnits(std::numeric_limits<uint64_t>::max(), 6), "18,446,744,073,709.551615");
  EXPECT_EQ(formatUnits(std::numeric_limits<uint64_t>::max(), 18), "18.446744073709551615");
  EXPECT_EQ(formatUnits(std::numeric_limits<uint64_t>::max(), 0), "18,446,744,073,709,551,615");
}

TEST(AmountsTest, AnAmountIsTypedInItsTokensUnitsAndNeverRounded) {
  EXPECT_EQ(parseUnits("1", 6).value(), 1'000'000u);
  EXPECT_EQ(parseUnits("1,234.567891", 6).value(), 1'234'567'891u);
  EXPECT_EQ(parseUnits("1 234.5", 6).value(), 1'234'500'000u);
  EXPECT_EQ(parseUnits("0.000001", 6).value(), 1u);
  EXPECT_EQ(parseUnits(".5", 6).value(), 500'000u);
  EXPECT_EQ(parseUnits("  2.25 ", 2).value(), 225u);
  EXPECT_EQ(parseUnits("7", 0).value(), 7u);
  EXPECT_EQ(parseUnits("0.000000000000000001", 18).value(), 1u);

  const auto tooMany = parseUnits("1.0000001", 6);
  ASSERT_FALSE(tooMany);
  EXPECT_NE(tooMany.error().message.find("6 decimals"), std::string::npos) << tooMany.error().message;
  const auto whole = parseUnits("1.5", 0);
  ASSERT_FALSE(whole);
  EXPECT_NE(whole.error().message.find("whole"), std::string::npos) << whole.error().message;
  EXPECT_FALSE(parseUnits("1.50", 1)) << "a zero past the token's digits is a digit too: never rounded";

  for (const char *wrong : {"", " ", "-1", "+1", "1.", ".", "1.2.3", "1,5.x", "abc", "1e6", "1.-5"}) {
    EXPECT_FALSE(parseUnits(wrong, 6)) << "'" << wrong << "'";
  }
}

TEST(AmountsTest, AnAmountPastTheChainsMostIsRefused) {
  // 2^63-1 base units: the most an amount holds.
  EXPECT_EQ(parseUnits("9223372036854775807", 0).value(), kMaxBase);
  EXPECT_FALSE(parseUnits("9223372036854775808", 0));
  EXPECT_EQ(parseUnits("9,223,372,036,854.775807", 6).value(), kMaxBase);
  EXPECT_FALSE(parseUnits("9,223,372,036,854.775808", 6));
  EXPECT_FALSE(parseUnits("9,223,372,036,855", 6));
  EXPECT_EQ(parseUnits("9.223372036854775807", 18).value(), kMaxBase);
  EXPECT_FALSE(parseUnits("10", 18));
  EXPECT_FALSE(parseUnits("99999999999999999999999", 6)) << "past uint64_t while reading";
  EXPECT_FALSE(parseUnits("1", 19)) << "no token has more than 18";
  EXPECT_EQ(formatUnits(5, 19), "5 " + kBaseUnits) << "past 18, the base units said as such";
}

TEST(AmountsTest, WhatIsShownTypesBackToTheSameAmount) {
  for (const uint32_t decimals : {0u, 2u, 6u, 18u}) {
    for (const uint64_t value : {uint64_t{0}, uint64_t{1}, uint64_t{999}, uint64_t{1'000'000}, uint64_t{123'456'789},
                                 kMaxBase}) {
      const auto back = parseUnits(formatUnits(value, decimals), decimals);
      ASSERT_TRUE(back) << value << " at " << decimals << ": " << back.error().message;
      EXPECT_EQ(back.value(), value) << decimals;
    }
  }
}

TEST(UnitNamesTest, TheUnitsAreNamedHereAndEverywhereElseFromUnitNames) {
  // The one test that spells them (AD011): every other takes them from UnitNames.h, as every screen does.
  EXPECT_EQ(unitNamed(kNativeUnit, true), "PP token");
  EXPECT_EQ(unitNamed(kNativeUnit, false), "PP tokens");
  EXPECT_EQ(unitNamed(kBaseUnit, true), "base unit");
  EXPECT_EQ(unitNamed(kBaseUnit, false), "base units");
  EXPECT_EQ(baseUnitsNote(), "Amounts in this message are in base units.");
}

TEST(TokenUnitsTest, EveryTokenHasSixDecimals) {
  EXPECT_EQ(tokenDecimals(0), 6u);
  EXPECT_EQ(tokenDecimals(1ULL << 20), 6u);
}

TEST(TokenUnitsTest, ASendOfNothingIsRefusedInEveryToken) {
  for (const uint64_t token : {uint64_t{0}, uint64_t{1} << 20}) {
    for (const char *nothing : {"0", "0.0", "0.000000", "0,000"}) {
      auto amount = amountToSend(nothing, token);
      ASSERT_FALSE(amount) << nothing << " of token " << token;
      EXPECT_EQ(amount.error().message, "Type an amount above 0") << nothing << " of token " << token;
    }
    EXPECT_EQ(amountToSend("0.000001", token).value(), 1u) << "the least amount is a send";
    EXPECT_EQ(amountToSend("0.0000001", token).error().message, parseAmountOf("0.0000001", token).error().message)
        << "a typing slip keeps its own words";
  }
}

TEST(TokenUnitsTest, AFieldHoldsTheNumberAlone) {
  EXPECT_EQ(unitsText(2'000'000, 5), "2") << "no token name lands in a field";
  EXPECT_EQ(parseAmountOf(unitsText(1'234'567'891, 5), 5).value(), 1'234'567'891u) << "it reads back";
}

TEST(TokenUnitsTest, AnAmountFieldsHintSaysItsUnitAndAnExample) {
  EXPECT_EQ(unitsHint(0), "Amounts in " + kPPTokens + ", at most 6 decimals: 1.5 " + kPPTokens + " is 1,500,000 " +
                              kBaseUnits + ".");
  EXPECT_EQ(unitsHint(1073758537), "Amounts of token 1073758537, at most 6 decimals: 1.5 is 1,500,000 " + kBaseUnits +
                                       ".")
      << "another token: its number, no native unit";
}

TEST(TokenUnitsTest, AnAmountIsNamedWithItsToken) {
  EXPECT_EQ(amountText(1'500'000, 0), "1.5 " + kPPTokens) << "the native token's unit, by its name";
  EXPECT_EQ(amountText(1'000'000, 0), "1 " + kPPToken);
  EXPECT_EQ(amountText(1, 0), "0.000001 " + kPPTokens);
  EXPECT_EQ(amountText(2'000'000, 5), "2 of token 5");
  EXPECT_EQ(parseAmountOf("2.5", 5).value(), 2'500'000u);
  EXPECT_EQ(withBaseUnitsNote("The account cannot pay the fee (1,000)"),
            "The account cannot pay the fee (1,000). " + baseUnitsNote());
  EXPECT_EQ(withBaseUnitsNote("Refused."), "Refused.");
}

TEST(AmountsTest, ADeadlineBeyondTheChainsLongestWindowIsFlagged) {
  EXPECT_EQ(hoursOverLimit("24", 86400), "");
  EXPECT_EQ(hoursOverLimit("25", 86400), "The chain lets an operation wait at most 24 hours.");
  EXPECT_EQ(hoursOverLimit("25", 90000), ""); // 25 h exactly
  EXPECT_EQ(hoursOverLimit("26", 90000), "The chain lets an operation wait at most 25 hours.");
  EXPECT_EQ(hoursOverLimit("2", 5400), "The chain lets an operation wait at most 1 hour."); // 1.5 h: 1 whole hour
  EXPECT_EQ(hoursOverLimit("1,001", 3600000), "The chain lets an operation wait at most 1,000 hours.");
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
