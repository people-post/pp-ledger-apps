// The rows a signer sees for a transfer, where no chain is read.
#include "core/Amounts.h"
#include "core/TransferFacts.h"

#include "ledger/ledger/AccountIds.h"

#include <gtest/gtest.h>

using namespace apps;

namespace {

TransferFacts reviewed() {
  TransferFacts f;
  f.balances = false;
  f.money.known = true;
  f.money.from = pp::ledger::AccountIds::ID_RESERVE;
  f.money.to = 2'000'000'000;
  f.money.amount = 100;
  f.money.fee = 3;
  f.payer = accountLabel(*f.money.from);
  f.payee = accountLabel(*f.money.to);
  f.needed = 2;
  f.keys = 3;
  f.held = 1;
  f.deadline = "soon";
  return f;
}

std::vector<std::string> labels(const TransferFacts &facts) {
  std::vector<std::string> out;
  for (const auto &[label, value] : confirmationLines(facts)) {
    out.push_back(label);
  }
  return out;
}

std::string rowOf(const TransferFacts &facts, const std::string &label) {
  for (const auto &[name, value] : confirmationLines(facts)) {
    if (name == label) {
      return value;
    }
  }
  return "<missing>";
}

} // namespace

TEST(CoreTransferFactsTest, WithoutBalancesTheRowsStillStateWhatTheOperationDoes) {
  const TransferFacts f = reviewed();
  EXPECT_EQ(rowOf(f, "Paying account"), "Reserve (1)");
  EXPECT_EQ(rowOf(f, "Receiving account"), "2,000,000,000");
  EXPECT_EQ(rowOf(f, "Amount"), "100 native");
  EXPECT_EQ(rowOf(f, "Fee (as set in the operation)"), "3 native");
  EXPECT_EQ(rowOf(f, "Total taken from the paying account"), "103 native");
  EXPECT_EQ(rowOf(f, "Signatures needed"), "2 of 3 keys");
  EXPECT_EQ(rowOf(f, "Sign before"), "soon");
}

TEST(CoreTransferFactsTest, WithoutBalancesNoBalanceRowIsListed) {
  for (const auto &label : labels(reviewed())) {
    EXPECT_EQ(label.find("balance"), std::string::npos) << label;
  }
  TransferFacts withBalances = reviewed();
  withBalances.balances = true;
  EXPECT_EQ(labels(withBalances).size(), labels(reviewed()).size() + 4);
}

TEST(CoreTransferFactsTest, AnAccountIsNamedWithItsNumberAndItsDomain) {
  EXPECT_EQ(accountLabel(pp::ledger::AccountIds::ID_REGISTRAR),
            "Registrar (" + formatAmount(pp::ledger::AccountIds::ID_REGISTRAR) + ")");
  EXPECT_EQ(accountLabel(1'048'600, "abcd.pp"), "1,048,600, abcd.pp");
  EXPECT_EQ(accountLabel(1'048'600), "1,048,600");
}

TEST(CoreTransferFactsTest, AFeeIsCalledTheChainsMinimumOnlyWhenTheCallerSaysSo) {
  TransferFacts f = reviewed();
  f.feeIsMinimum = true;
  EXPECT_EQ(rowOf(f, "Fee (the chain's minimum, not selectable)"), "3 native");
  EXPECT_EQ(rowOf(f, "Fee (as set in the operation)"), "<missing>");
}
