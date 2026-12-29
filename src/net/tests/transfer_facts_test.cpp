// The confirmation page's rows and the Send form's token options.
#include "net/TransferFacts.h"

#include <gtest/gtest.h>

using namespace apps::net;

namespace {

std::string rowOf(const TransferFacts &facts, const std::string &label) {
  for (const auto &[name, value] : confirmationLines(facts)) {
    if (name == label) {
      return value;
    }
  }
  return "<missing>";
}

TransferFacts nativeSend() {
  TransferFacts f;
  f.money.known = true;
  f.money.to = 2'000'000'000;
  f.money.amount = 100;
  f.money.fee = 3;
  f.payer = "Savings (1,073,741,900)";
  f.payee = "2,000,000,000";
  f.payerNative = 1000;
  f.payerToken = 1000;
  f.payeeToken = 50;
  f.needed = 2;
  f.keys = 3;
  f.held = 1;
  f.deadline = "soon";
  return f;
}

} // namespace

TEST(TransferFactsTest, TokenOptionsListNativeFirstAndSkipEmptyOnes) {
  const std::map<uint64_t, int64_t> balances = {{0, 0}, {1'048'600, 5}, {1'048'700, 0}, {1'048'800, -3}, {1'048'900, 9}};
  const auto options = tokenOptions(balances, {{1'048'600, "ABCD"}});
  ASSERT_EQ(options.size(), 3u);
  EXPECT_EQ(options[0].value, "0");
  EXPECT_EQ(options[0].label, "native");
  EXPECT_EQ(options[1].value, "1048600");
  EXPECT_EQ(options[1].label, "ABCD");
  EXPECT_EQ(options[2].label, "token 1,048,900");
}

TEST(TransferFactsTest, TokenOptionsOfNothingOfferTheNativeToken) {
  const auto options = tokenOptions({}, {{0, "PP"}});
  ASSERT_EQ(options.size(), 1u);
  EXPECT_EQ(options[0].label, "PP");
}

TEST(TransferFactsTest, NativeSendTakesAmountAndFeeFromOneBalance) {
  const TransferFacts f = nativeSend();
  EXPECT_EQ(rowOf(f, "Total taken from the paying account"), "103 native");
  EXPECT_EQ(rowOf(f, "Paying account balance before"), "1,000 native");
  EXPECT_EQ(rowOf(f, "Paying account balance after"), "897 native");
  EXPECT_EQ(rowOf(f, "Receiving account balance before"), "50 native");
  EXPECT_EQ(rowOf(f, "Receiving account balance after"), "150 native");
  EXPECT_EQ(rowOf(f, "Signatures needed"), "2 of 3 keys");
  EXPECT_EQ(rowOf(f, "Held by this wallet"), "1");
}

TEST(TransferFactsTest, TokenSendKeepsTheFeeSeparate) {
  TransferFacts f = nativeSend();
  f.money.token = 1'048'600;
  f.symbol = "ABCD";
  f.payerToken = 500;
  f.payeeToken = 7;
  EXPECT_EQ(rowOf(f, "Total taken from the paying account"), "100 ABCD; 3 native");
  EXPECT_EQ(rowOf(f, "Paying account balance after"), "400 ABCD; 997 native");
  EXPECT_EQ(rowOf(f, "Receiving account balance after"), "107 ABCD");
}

TEST(TransferFactsTest, UnknownBalancesAreSaidNotGuessed) {
  TransferFacts f = nativeSend();
  f.payerNative.reset();
  f.payeeToken.reset();
  EXPECT_EQ(rowOf(f, "Paying account balance before"), "unknown");
  EXPECT_EQ(rowOf(f, "Paying account balance after"), "unknown");
  EXPECT_EQ(rowOf(f, "Receiving account balance before"), "unknown");
  EXPECT_EQ(rowOf(f, "Receiving account balance after"), "unknown");
}

TEST(TransferFactsTest, ABalanceThatDoesNotCoverItIsSaid) {
  TransferFacts f = nativeSend();
  f.payerNative = 50;
  EXPECT_EQ(rowOf(f, "Paying account balance after"), "not enough: the chain would refuse it");
}

TEST(TransferFactsTest, ANewAccountStartsFromNothing) {
  TransferFacts f = nativeSend();
  f.money.newAccount = true;
  f.payee = "1,073,741,999";
  f.payeeToken.reset();
  EXPECT_EQ(rowOf(f, "Receiving account"), "1,073,741,999 (new account)");
  EXPECT_EQ(rowOf(f, "Receiving account balance before"), "none: the account does not exist yet");
  EXPECT_EQ(rowOf(f, "Receiving account balance after"), "100 native");
}

TEST(TransferFactsTest, AKeyReplacementOnlyPaysTheFee) {
  TransferFacts f;
  f.money.known = true;
  f.money.fee = 4;
  f.payer = "Savings (1)";
  f.payerNative = 10;
  EXPECT_EQ(rowOf(f, "Receiving account"), "none: nothing goes to another account");
  EXPECT_EQ(rowOf(f, "Total taken from the paying account"), "4 native");
  EXPECT_EQ(rowOf(f, "Paying account balance after"), "6 native");
  EXPECT_EQ(rowOf(f, "Receiving account balance before"), "<missing>");
}

TEST(TransferFactsTest, MovingEverythingLeavesNothing) {
  TransferFacts f = nativeSend();
  f.money.everything = true;
  f.money.amount.reset();
  EXPECT_EQ(rowOf(f, "Amount"), "everything the account holds");
  EXPECT_EQ(rowOf(f, "Paying account balance after"), "nothing left");
  EXPECT_EQ(rowOf(f, "Receiving account balance after"), "unknown");
}
