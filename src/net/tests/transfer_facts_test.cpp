// The confirmation page's rows and the Send form's token options.
#include "net/TransferFacts.h"
#include "core/Operations.h"
#include "core/UnitNames.h"

#include "ledger/common/BinaryPack.hpp"
#include "ledger/ledger/AccountIds.h"
#include "ledger/ledger/Ledger.h"

#include <limits>

#include <gtest/gtest.h>

using namespace apps::net;

// The units' names, from the one place that holds them (UnitNames.h): a new name changes no test here.
const std::string kPPTokens = apps::unitNamed(apps::kNativeUnit, false);
const std::string kPPToken = apps::unitNamed(apps::kNativeUnit, true);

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
  // In base units: every token has 6 decimals (AD011), so 100'000'000 reads as 100.
  f.money.amount = 100'000'000;
  f.money.fee = 3'500;
  f.payer = "Savings (1,073,741,900)";
  f.payee = "2,000,000,000";
  f.payerNative = 1'000'000'000;
  f.payerToken = 1'000'000'000;
  f.payeeToken = 50'000'000;
  f.needed = 2;
  f.keys = 3;
  f.held = 1;
  f.deadline = "soon";
  f.feeIsMinimum = true; // the wallet computes its fee from the chain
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
  EXPECT_EQ(options[2].label, "token 1048900");
}

TEST(TransferFactsTest, TokenOptionsOfNothingOfferTheNativeToken) {
  const auto options = tokenOptions({}, {{0, "PP"}});
  ASSERT_EQ(options.size(), 1u);
  EXPECT_EQ(options[0].label, "PP");
}

TEST(TransferFactsTest, AnIssuerIsOfferedItsOwnTokenThoughItHoldsNone) {
  const uint64_t issuer = 1'048'600;
  const auto options = tokenOptions({{0, 10}, {issuer, -40}, {1'048'900, 9}}, {{issuer, "ABCD"}}, issuer);
  ASSERT_EQ(options.size(), 3u);
  EXPECT_EQ(options[1].value, "1048600");
  EXPECT_EQ(options[1].label, "ABCD");
  EXPECT_EQ(options[2].value, "1048900");
  // A user account issues nothing: its negative or zero balances stay out.
  const uint64_t user = 1ULL << 30;
  EXPECT_EQ(tokenOptions({{user, -1}}, {}, user).size(), 1u);
}

TEST(TransferFactsTest, AnIssuersOwnTokenSendNeedsOnlyTheFee) {
  TransferFacts f = nativeSend();
  f.money.token = 1'048'600;
  f.symbol = "ABCD";
  f.issues = true;
  f.payerToken = 0;
  EXPECT_EQ(rowOf(f, "Paying account balance before"), "ABCD: issued by this account; 1,000 " + kPPTokens);
  EXPECT_EQ(rowOf(f, "Paying account balance after"), "ABCD: issued by this account; 999.9965 " + kPPTokens);
  f.payerNative = 2;
  EXPECT_EQ(rowOf(f, "Paying account balance after"), "not enough: the chain would refuse it");
}

TEST(TransferFactsTest, NativeSendTakesAmountAndFeeFromOneBalance) {
  const TransferFacts f = nativeSend();
  EXPECT_EQ(rowOf(f, "Total taken from the paying account"), "100.0035 " + kPPTokens);
  EXPECT_EQ(rowOf(f, "Paying account balance before"), "1,000 " + kPPTokens);
  EXPECT_EQ(rowOf(f, "Paying account balance after"), "899.9965 " + kPPTokens);
  EXPECT_EQ(rowOf(f, "Receiving account balance before"), "50 " + kPPTokens);
  EXPECT_EQ(rowOf(f, "Receiving account balance after"), "150 " + kPPTokens);
  EXPECT_EQ(rowOf(f, "Signatures needed"), "2 of 3 keys");
  EXPECT_EQ(rowOf(f, "Held by this wallet"), "1");
}

TEST(TransferFactsTest, TokenSendKeepsTheFeeSeparate) {
  TransferFacts f = nativeSend();
  f.money.token = 1'048'600;
  f.symbol = "ABCD";
  f.payerToken = 500'000'000;
  f.payeeToken = 7'000'000;
  EXPECT_EQ(rowOf(f, "Token"), "ABCD (1048600)") << "another token is named by its symbol and its number";
  EXPECT_EQ(rowOf(f, "Amount"), "100 ABCD") << "in the token's own units";
  EXPECT_EQ(rowOf(f, "Fee (the chain's minimum, not selectable)"), "0.0035 " + kPPTokens);
  EXPECT_EQ(rowOf(f, "Total taken from the paying account"), "100 ABCD; 0.0035 " + kPPTokens);
  EXPECT_EQ(rowOf(f, "Paying account balance after"), "400 ABCD; 999.9965 " + kPPTokens);
  EXPECT_EQ(rowOf(f, "Receiving account balance after"), "107 ABCD");
}

TEST(TransferFactsTest, TheNativeTokensSymbolNamesTheTokenNeverTheUnitOfAnAmount) {
  TransferFacts f = nativeSend();
  f.symbol = "MARK"; // the chain's symbol for the native token: which token, not which unit
  EXPECT_EQ(rowOf(f, "Token"), "<missing>") << "the amount names the native token's unit: no row names it again";
  for (const auto &[label, value] : confirmationLines(f)) {
    EXPECT_EQ(value.find("MARK"), std::string::npos) << label << ": " << value;
  }
  EXPECT_EQ(rowOf(f, "Amount"), "100 " + kPPTokens);
  f.money.amount = 1'000'000;
  EXPECT_EQ(rowOf(f, "Amount"), "1 " + kPPToken) << "one of it";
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
  EXPECT_EQ(rowOf(f, "Receiving account balance after"), "100 " + kPPTokens);
}

TEST(TransferFactsTest, AKeyReplacementOnlyPaysTheFee) {
  TransferFacts f;
  f.money.known = true;
  f.money.fee = 4;
  f.payer = "Savings (1)";
  f.payerNative = 10;
  EXPECT_EQ(rowOf(f, "Receiving account"), "none: nothing goes to another account");
  EXPECT_EQ(rowOf(f, "Total taken from the paying account"), "0.000004 " + kPPTokens);
  EXPECT_EQ(rowOf(f, "Paying account balance after"), "0.000006 " + kPPTokens);
  EXPECT_EQ(rowOf(f, "Receiving account balance before"), "<missing>");
}

TEST(TransferFactsTest, MovingEverythingLeavesNothing) {
  TransferFacts f = nativeSend();
  f.everything = true;
  f.money.batch = true;
  f.money.amount.reset();
  EXPECT_EQ(rowOf(f, "Amount"), "everything the account holds");
  EXPECT_EQ(rowOf(f, "Paying account balance after"), "nothing left");
  EXPECT_EQ(rowOf(f, "Receiving account balance after"), "unknown");
}

namespace {

namespace op = pp::ledger::operation;
using pp::ledger::Ledger;

op::Operation operationOf(uint16_t type, const std::string &data) {
  op::Operation o;
  o.record.type = type;
  o.record.data = data;
  o.kind = op::kindOf(o);
  return o;
}

} // namespace

TEST(TransferFactsTest, MoneyNamesThePayerTheRecordNames) {
  Ledger::TxDefault transfer;
  transfer.fromWalletId = 11;
  transfer.toWalletId = 22;
  transfer.amount = 5;
  transfer.fee = 7; // unlike every other field, so each is read from its own
  const auto sent = moneyOf(operationOf(Ledger::T_DEFAULT, pp::ledger::utl::binaryPack(transfer)));
  EXPECT_EQ(sent.from, std::optional<uint64_t>(11));
  EXPECT_EQ(sent.to, std::optional<uint64_t>(22));
  EXPECT_EQ(sent.amount, std::optional<uint64_t>(5));
  EXPECT_EQ(sent.fee, 7u);

  Ledger::TxNewUser created;
  created.fromWalletId = 33;
  created.toWalletId = 44;
  const auto opened = moneyOf(operationOf(Ledger::T_NEW_USER, pp::ledger::utl::binaryPack(created)));
  EXPECT_EQ(opened.from, std::optional<uint64_t>(33));
  EXPECT_TRUE(opened.newAccount);

  Ledger::TxUserUpdate update;
  update.walletId = 55;
  const auto replaced = moneyOf(operationOf(Ledger::T_USER_UPDATE, pp::ledger::utl::binaryPack(update)));
  EXPECT_EQ(replaced.from, std::optional<uint64_t>(55));
  EXPECT_FALSE(replaced.to.has_value());

  Ledger::TxDefault second = transfer;
  second.toWalletId = 23;
  op::Operation batch = operationOf(Ledger::T_DEFAULT, pp::ledger::utl::binaryPack(transfer));
  Ledger::Record extra;
  extra.type = Ledger::T_DEFAULT;
  extra.data = pp::ledger::utl::binaryPack(second);
  batch.moreRecords.push_back(extra);
  batch.kind = op::kindOf(batch);
  // A batch is any transfers from one account: one whose transfers go to two payees is not summed as one move.
  EXPECT_FALSE(moneyOf(batch).known) << "a second payee";

  Ledger::TxDefault sameWay = transfer;
  sameWay.tokenId = 1'048'600;
  op::Operation moveAll = operationOf(Ledger::T_DEFAULT, pp::ledger::utl::binaryPack(transfer));
  extra.data = pp::ledger::utl::binaryPack(sameWay);
  moveAll.moreRecords.push_back(extra);
  moveAll.kind = op::kindOf(moveAll);
  const auto all = moneyOf(moveAll);
  EXPECT_TRUE(all.known);
  EXPECT_TRUE(all.batch);
  EXPECT_EQ(all.from, std::optional<uint64_t>(11));
  EXPECT_FALSE(all.amount.has_value()) << "what a batch moves is its builder's word, not the record's";
  EXPECT_EQ(all.fee, transfer.fee + sameWay.fee);

  // Fees that add past any balance are not summed.
  Ledger::TxDefault huge = transfer;
  huge.fee = std::numeric_limits<uint64_t>::max();
  op::Operation overflowing = moveAll;
  overflowing.moreRecords[0].data = pp::ledger::utl::binaryPack(huge);
  EXPECT_FALSE(moneyOf(overflowing).known) << "the fees wrap";
}

TEST(TransferFactsTest, SumsPastAnyBalanceSayTheChainWouldRefuse) {
  TransferFacts f = nativeSend();
  f.money.amount = std::numeric_limits<uint64_t>::max();
  f.money.fee = std::numeric_limits<uint64_t>::max();
  f.payerNative = std::numeric_limits<uint64_t>::max();
  EXPECT_EQ(rowOf(f, "Total taken from the paying account"), "more than any account can hold: the chain would refuse it");
  EXPECT_EQ(rowOf(f, "Paying account balance after"), "not enough: the chain would refuse it");
  EXPECT_EQ(rowOf(f, "Receiving account balance after"), "more than any account can hold: the chain would refuse it");

  f.money.amount = static_cast<uint64_t>(std::numeric_limits<int64_t>::max());
  f.money.fee = 1;
  EXPECT_EQ(rowOf(f, "Total taken from the paying account"), "more than any account can hold: the chain would refuse it")
      << "one past the most a balance can be";
}

namespace {

/** A native transfer of 1.5 PP tokens from the reserve, 2 of 2 keys, as a wallet's send would make it. */
pp::ledger::operation::Operation aTransfer() {
  namespace op = pp::ledger::operation;
  op::Common common;
  common.networkId = "test-net";
  common.signers.account = pp::ledger::AccountIds::ID_RESERVE;
  common.signers.minSignatures = 2;
  common.signers.publicKeys = {std::string(32, 'a'), std::string(32, 'b')};
  common.window = op::windowFrom(1'800'000'000, 86400);
  common.createdAt = 1'800'000'000;
  common.idempotentId = 77;
  auto made = op::transfer(common, pp::ledger::AccountIds::ID_REGISTRAR, 1'500'000, 1);
  EXPECT_TRUE(made) << made.error().message;
  return made.value();
}

std::string named(uint64_t id, const std::string &) { return "account " + std::to_string(id); }

} // namespace

TEST(TransferFactsTest, TheWalletsCheckListsItsRowsThenItsAmountsInBaseUnits) {
  const auto lines = checkLines(aTransfer(), nativeSend(), named, 1);
  ASSERT_TRUE(lines) << lines.error().message;
  ASSERT_FALSE(lines.value().empty());
  EXPECT_EQ(lines.value().front().label, "What");
  EXPECT_EQ(lines.value().back().label, "Fee, in " + apps::baseUnits());
  EXPECT_EQ(lines.value().back().value, "1");
  for (const auto &row : lines.value()) {
    EXPECT_TRUE(row.key != "op.line.to" && row.key != "op.line.amount" && row.key != "op.line.fee")
        << "the summary's own " << row.label << " line is restated by the check's rows, so it is dropped by its key";
  }
}

TEST(TransferFactsTest, ACheckWhoseSummaryCannotBeMadeIsRefusedNotShownEmpty) {
  auto operation = aTransfer();
  operation.record.data = std::string("\x01\x02", 2); // no transaction: its summary cannot be made
  ASSERT_FALSE(apps::summarizeOperation(operation)) << "(the case this test needs)";
  const auto lines = checkLines(operation, nativeSend(), named, 1);
  ASSERT_FALSE(lines) << "nothing is shown as checked, so nothing can be sent";
  EXPECT_FALSE(lines.error().message.empty());
  EXPECT_FALSE(checkLines(operation, std::nullopt, named, 1)) << "without facts too";
}

