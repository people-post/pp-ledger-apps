// The rows a signer sees for a transfer, where no chain is read.
#include "core/Amounts.h"
#include "core/Operations.h"
#include "core/TransferFacts.h"
#include "core/UnitNames.h"

#include "ledger/ledger/AccountIds.h"

#include <gtest/gtest.h>

using namespace apps;

namespace {

// The units' names, from the one place that holds them (UnitNames.h): a new name changes no test here.
const std::string kPPTokens = unitNamed(kNativeUnit, false);

TransferFacts reviewed() {
  TransferFacts f;
  f.balances = false;
  f.money.known = true;
  f.money.from = pp::ledger::AccountIds::ID_RESERVE;
  f.money.to = 2'000'000'000;
  // In base units: every token has 6 decimals (AD011), so 100'000'000 reads as 100.
  f.money.amount = 100'000'000;
  f.money.fee = 3'500;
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
  EXPECT_EQ(rowOf(f, "Receiving account"), "2000000000");
  EXPECT_EQ(rowOf(f, "Amount"), "100 " + kPPTokens);
  EXPECT_EQ(rowOf(f, "Fee (as set in the operation)"), "0.0035 " + kPPTokens);
  EXPECT_EQ(rowOf(f, "Total taken from the paying account"), "100.0035 " + kPPTokens);
  EXPECT_EQ(rowOf(f, "Signatures needed"), "2 of 3 keys");
  EXPECT_EQ(rowOf(f, "Sign before"), "soon");
}

TEST(CoreTransferFactsTest, WithoutSignaturesThePageStatesThemItself) {
  TransferFacts f = reviewed();
  f.signatures = false;
  EXPECT_EQ(rowOf(f, "Signatures needed"), "<missing>");
  EXPECT_EQ(rowOf(f, "Held by this wallet"), "<missing>");
  EXPECT_EQ(rowOf(f, "Sign before"), "<missing>");
  EXPECT_EQ(rowOf(f, "Amount"), "100 " + kPPTokens) << "what it moves is still listed";
  EXPECT_EQ(labels(f).size(), labels(reviewed()).size() - 3);
}

TEST(CoreTransferFactsTest, TheNativeTokenHasNoTokenRowAnotherHasItsSymbolAndNumber) {
  TransferFacts f = reviewed();
  EXPECT_EQ(rowOf(f, "Token"), "<missing>") << "the amount names the native token's unit";
  f.money.token = 1'048'600;
  EXPECT_EQ(rowOf(f, "Token"), "token 1048600") << "no symbol: its number";
  f.symbol = "ABCD";
  EXPECT_EQ(rowOf(f, "Token"), "ABCD (1048600)");
  f.everything = true;
  EXPECT_EQ(rowOf(f, "Token"), "every token the account holds");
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
            "Registrar (" + plainNumber(pp::ledger::AccountIds::ID_REGISTRAR) + ")");
  EXPECT_EQ(accountLabel(1'048'600, "abcd.pp"), "1048600, abcd.pp") << "an account number is never grouped";
  EXPECT_EQ(accountLabel(1'048'600), "1048600");
  EXPECT_EQ(accountTitle(1'048'600), "account 1048600");
  EXPECT_EQ(accountTitle(pp::ledger::AccountIds::ID_RESERVE), "Reserve");
  EXPECT_EQ(accountTitle(pp::ledger::AccountIds::ID_GENESIS), "Genesis (admin)");
}

TEST(CoreTransferFactsTest, AFeeIsCalledTheChainsMinimumOnlyWhenTheCallerSaysSo) {
  TransferFacts f = reviewed();
  f.feeIsMinimum = true;
  EXPECT_EQ(rowOf(f, "Fee (the chain's minimum, not selectable)"), "0.0035 " + kPPTokens);
  EXPECT_EQ(rowOf(f, "Fee (as set in the operation)"), "<missing>");
}

namespace {

/** What the reserve's operations share: 2 of 2 keys, a day to sign. */
pp::ledger::operation::Common reserveCommon() {
  namespace op = pp::ledger::operation;
  op::Common common;
  common.networkId = "test-net";
  common.signers.account = pp::ledger::AccountIds::ID_RESERVE;
  common.signers.minSignatures = 2;
  common.signers.publicKeys = {std::string(32, 'a'), std::string(32, 'b')};
  common.window = op::windowFrom(1'800'000'000, 86400);
  common.createdAt = 1'800'000'000;
  return common;
}

} // namespace

TEST(CoreTransferFactsTest, TheCheckRestatesATransfersToAmountAndFeeLinesAndNoOther) {
  namespace op = pp::ledger::operation;
  const op::Common common = reserveCommon();
  auto made = op::transfer(common, pp::ledger::AccountIds::ID_REGISTRAR, 1'500'000, 1);
  ASSERT_TRUE(made) << made.error().message;
  auto summarized = summarizeOperation(made.value());
  ASSERT_TRUE(summarized) << summarized.error().message;
  std::vector<std::string> dropped;
  std::vector<std::string> kept;
  for (const auto &line : saySummary(summarized.value().summary).lines) {
    (restatedByCheck(line.keyed.label.key) ? dropped : kept).push_back(line.label);
  }
  EXPECT_EQ(dropped, (std::vector<std::string>{"From", "To", "Amount", "Fee"})) << "the library's own keys for them";
  EXPECT_FALSE(kept.empty()) << "the record's other lines stay";
  EXPECT_TRUE(restatedByCheck("op.line.funded_by")) << "a new account's payer";
  EXPECT_FALSE(restatedByCheck(""));
  EXPECT_FALSE(restatedByCheck("op.line.account")) << "the account a record is about stays";
  EXPECT_FALSE(restatedByCheck("op.line.network"));
}

TEST(CoreTransferFactsTest, AFilesNameStatesOnlyWhatItsRecordHolds) {
  namespace op = pp::ledger::operation;
  const op::Common common = reserveCommon();
  auto one = op::transfer(common, pp::ledger::AccountIds::ID_REGISTRAR, 1'500'000, 1);
  ASSERT_TRUE(one) << one.error().message;
  EXPECT_EQ(transferFileName(one.value()), "transfer-1500000-to-2.ppop");

  auto batch = op::transfers(common, {{2, 5, 0}, {2, 6, 0}}, 1);
  ASSERT_TRUE(batch) << batch.error().message;
  EXPECT_EQ(transferFileName(batch.value()), "transfer.ppop") << "a batch names no one amount";

  op::Operation unreadable = one.value();
  unreadable.record.data = std::string("\x01\x02", 2);
  EXPECT_EQ(transferFileName(unreadable), "transfer.ppop");
}
