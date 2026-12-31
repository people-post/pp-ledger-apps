// A token issuer's operations, built against a chain state and checked by pp-ledger's rules.
#include "net/TokenOperations.h"
#include "core/UnitNames.h"
#include "net/AccountRule.h"

#include "core/payment/codec/PayReference.h"

#include "ledger/ledger/AccountIds.h"
#include "ledger/common/BinaryPack.hpp"
#include "ledger/common/Utilities.h"

#include <gtest/gtest.h>

using namespace apps::net;
namespace op = pp::ledger::operation;

// The units' names, from the one place that holds them (UnitNames.h): a new name changes no test here.
const std::string kPPTokens = apps::unitNamed(apps::kNativeUnit, false);

namespace {

constexpr uint64_t kIssuer = pp::ledger::AccountIds::ID_FIRST_ISSUED + 50;
constexpr uint64_t kHolder = pp::ledger::AccountIds::ID_FIRST_USER + 7;

std::string key() { return pp::ledger::utl::mlDsaGenerate().value().publicKey; }

ChainInfo chain() {
  ChainInfo info;
  info.networkId = "test-net";
  info.genesisHash = std::string(32, '\x01');
  auto &c = info.meta.config;
  c.networkId = "test-net";
  c.maxCustomMetaSize = 4096;
  c.freeCustomMetaSize = 0;
  c.minFeeCoefficients = {1, 1, 0};
  c.maxValidationTimespanSeconds = 86400;
  return info;
}

/** The issuer: 2 of 3 keys, `native` to pay with, `issued` of its token out. */
pp::ledger::UserAccount issuer(int64_t native, int64_t issued = 0) {
  pp::ledger::UserAccount account;
  account.wallet.publicKeys = {key(), key(), key()};
  account.wallet.minSignatures = 2;
  account.wallet.keyType = 1;
  account.wallet.mBalances[pp::ledger::AccountIds::ID_GENESIS] = native;
  if (issued != 0) {
    account.wallet.mBalances[kIssuer] = -issued;
  }
  return account;
}

op::SignerSet signersOf(uint64_t id, const pp::ledger::UserAccount &account) {
  op::SignerSet signers;
  signers.account = id;
  signers.publicKeys = account.wallet.publicKeys;
  signers.minSignatures = account.wallet.minSignatures;
  return signers;
}

Making making() { return {1'800'000'000, 86400, "as agreed"}; }

pp::ledger::Ledger::Record recordOf(const pp::ledger::Ledger::TxDefault &tx) {
  pp::ledger::Ledger::Record record;
  record.type = pp::ledger::Ledger::T_DEFAULT;
  record.data = pp::ledger::utl::binaryPack(tx);
  return record;
}

} // namespace

TEST(TokenOperationsTest, TheOverviewReadsTheSupplyAndWatchesTheRenewal) {
  const ChainInfo info = chain();
  pp::ledger::UserAccount account = issuer(1'000'000, 2500);
  account.wallet.mBalances[kIssuer + 1] = 40; // another issuer's token, held
  pp::ledger::Ledger::TxDefault issued;
  issued.tokenId = kIssuer;
  issued.fromWalletId = kIssuer;
  issued.toWalletId = kHolder;
  issued.amount = 2'500'000; // base units: 2.5 of the token (6 decimals, AD011)
  issued.fee = 3'000;
  pp::ledger::Ledger::TxDefault funded;
  funded.fromWalletId = pp::ledger::AccountIds::ID_REGISTRAR;
  funded.toWalletId = kIssuer;
  funded.amount = 5'000'000;
  auto overview = tokenOverview(info, kIssuer, account, {recordOf(issued), recordOf(funded)});
  ASSERT_TRUE(overview) << overview.error().message;
  EXPECT_EQ(overview.value().supply, 2500u);
  EXPECT_EQ(overview.value().native, 1'000'000);
  EXPECT_GT(overview.value().renewalFee, 0u);
  EXPECT_FALSE(overview.value().low);
  EXPECT_EQ(overview.value().minSignatures, 2u);
  ASSERT_EQ(overview.value().otherTokens.size(), 1u);
  EXPECT_EQ(overview.value().otherTokens[0].first, kIssuer + 1);
  ASSERT_EQ(overview.value().recent.size(), 2u);
  EXPECT_EQ(overview.value().recent[0].what, "Issued 2.5 to account 1,073,741,831");
  EXPECT_EQ(overview.value().recent[0].fee, "0.003 " + kPPTokens);
  EXPECT_EQ(overview.value().recent[1].what, "Received 5 " + kPPTokens + " from the registrar");
  EXPECT_EQ(overview.value().recent[1].fee, "");

  // Fewer renewals left than kRenewalsToKeep: it warns.
  const uint64_t fee = overview.value().renewalFee;
  auto low = tokenOverview(info, kIssuer, issuer(static_cast<int64_t>(fee * 2), 2500), {});
  ASSERT_TRUE(low);
  EXPECT_TRUE(low.value().low);

  EXPECT_FALSE(tokenOverview(info, kHolder, account, {})); // a user account issues nothing
}

TEST(TokenOperationsTest, IssuingIsATransferOfTheIssuersOwnToken) {
  const ChainInfo info = chain();
  const pp::ledger::UserAccount account = issuer(1000);
  const auto signers = signersOf(kIssuer, account);
  auto issue = makeIssue(info, signers, account, kHolder, 700, 10, making());
  ASSERT_TRUE(issue) << issue.error().message;
  EXPECT_EQ(issue.value().kind, op::Kind::Transfer);
  auto tx = pp::ledger::utl::binaryUnpack<pp::ledger::Ledger::TxDefault>(issue.value().record.data);
  ASSERT_TRUE(tx);
  EXPECT_EQ(tx.value().tokenId, kIssuer);
  EXPECT_EQ(tx.value().fromWalletId, kIssuer);
  EXPECT_EQ(tx.value().toWalletId, kHolder);
  EXPECT_EQ(tx.value().amount, 700u);
  EXPECT_EQ(issue.value().signers.minSignatures, 2u);

  EXPECT_FALSE(makeIssue(info, signers, account, kIssuer, 700, 10, making())); // to itself
  EXPECT_FALSE(makeIssue(info, signers, account, kHolder, 0, 10, making()));
  EXPECT_FALSE(makeIssue(info, signers, account, kHolder, 700, 0, making()));     // below the least fee
  EXPECT_FALSE(makeIssue(info, signers, issuer(5), kHolder, 700, 10, making())); // cannot pay the fee
  EXPECT_FALSE(makeIssue(info, signersOf(kHolder, account), account, kIssuer, 700, 10, making())); // not an issuer
  Making late = making();
  late.validForSeconds = 2 * 86400;
  EXPECT_FALSE(makeIssue(info, signers, account, kHolder, 700, 10, late)); // past the chain's window
}

TEST(TokenOperationsTest, SendingStaysWithinWhatTheAccountHolds) {
  const ChainInfo info = chain();
  pp::ledger::UserAccount account = issuer(1000);
  account.wallet.mBalances[kIssuer + 1] = 40;
  const auto signers = signersOf(kIssuer, account);
  auto native = makeSend(info, signers, account, kHolder, 0, 900, 10, making());
  ASSERT_TRUE(native) << native.error().message;
  EXPECT_FALSE(makeSend(info, signers, account, kHolder, 0, 995, 10, making())); // amount and fee
  EXPECT_TRUE(makeSend(info, signers, account, kHolder, kIssuer + 1, 40, 10, making()));
  EXPECT_FALSE(makeSend(info, signers, account, kHolder, kIssuer + 1, 41, 10, making()));
  EXPECT_FALSE(makeSend(info, signers, account, kHolder, kIssuer + 2, 1, 10, making())); // not held
  // Its own token: issued, whatever it holds of it.
  auto own = makeSend(info, signers, account, kHolder, kIssuer, 5000, 10, making());
  ASSERT_TRUE(own) << own.error().message;
  EXPECT_EQ(pp::ledger::utl::binaryUnpack<pp::ledger::Ledger::TxDefault>(own.value().record.data).value().tokenId, kIssuer);
}

TEST(TokenOperationsTest, APaymentPaysTheRequestWithItsReferenceUntilItEnds) {
  const ChainInfo info = chain();
  const pp::ledger::UserAccount account = issuer(10'000);
  const auto signers = signersOf(kIssuer, account);
  const int64_t now = 1'800'000'000;
  pp::core::PayRequest request{"test-net", kHolder, 900, "pp-pay/1:a-reference", (now + 600) * 1000 + 999};
  auto paid = makePayment(info, signers, account, request, 500, now);
  ASSERT_TRUE(paid) << paid.error().message;
  auto tx = pp::ledger::utl::binaryUnpack<pp::ledger::Ledger::TxDefault>(paid.value().record.data);
  ASSERT_TRUE(tx);
  EXPECT_EQ(tx.value().tokenId, pp::ledger::AccountIds::ID_GENESIS);
  EXPECT_EQ(tx.value().fromWalletId, kIssuer);
  EXPECT_EQ(tx.value().toWalletId, kHolder);
  EXPECT_EQ(tx.value().amount, 900u);
  EXPECT_EQ(tx.value().fee, 500u);
  EXPECT_EQ(tx.value().meta, request.reference); // the whole meta
  EXPECT_EQ(tx.value().validationTsMin, now - 60);
  EXPECT_EQ(tx.value().validationTsMax, now + 600); // the request's end, in whole seconds

  // The chain's longest window ends first.
  request.expires_at = (now + 3 * 86400) * 1000;
  auto longer = makePayment(info, signers, account, request, 500, now);
  ASSERT_TRUE(longer) << longer.error().message;
  EXPECT_EQ(pp::ledger::utl::binaryUnpack<pp::ledger::Ledger::TxDefault>(longer.value().record.data).value().validationTsMax,
            now - 60 + 86400);

  pp::core::PayRequest ended = request;
  ended.expires_at = now * 1000;
  EXPECT_FALSE(makePayment(info, signers, account, ended, 500, now));
  pp::core::PayRequest elsewhere = request;
  elsewhere.network = "other-net";
  EXPECT_FALSE(makePayment(info, signers, account, elsewhere, 500, now));
  pp::core::PayRequest tooMuch = request;
  tooMuch.amount = 9'600; // and the fee on top
  EXPECT_FALSE(makePayment(info, signers, account, tooMuch, 500, now));
  EXPECT_FALSE(makePayment(info, signers, account, request, 0, now)) << "below the least fee";
}

TEST(TokenOperationsTest, APastedRequestIsReadWithinItsBoundOnTheWalletsNetworkOnly) {
  const int64_t now = 1'800'000'000;
  pp::core::PayReferenceBytes bytes{};
  bytes.fill(7);
  const pp::core::PayRequest request{"test-net", kHolder, 900, pp::core::PayReferenceText(bytes), (now + 600) * 1000};
  const std::string text = pp::core::PayRequestText(request);
  ASSERT_FALSE(text.empty());

  // As pasted: spaces and a line end around it.
  const PastedRequest read = readPastedRequest("  " + text + "\n", "test-net");
  ASSERT_TRUE(read.request) << read.why;
  EXPECT_EQ(read.request->pay_to, kHolder);
  EXPECT_EQ(read.request->amount, 900u);
  EXPECT_EQ(read.request->reference, request.reference);

  // Past the bound (pp-specs PAYMENT.md, "Its length"): refused for its length, before it is decoded, whatever follows
  // the prefix. The reason is the bound's, not a decoding failure's: a reader without the bound fails this.
  const std::string prefix(pp::core::kPayRequestPrefix);
  const std::string longer = "longer than a payment request may be";
  const std::string over = prefix + std::string(pp::core::kMaxPayRequestTextChars + 1, 'A');
  const PastedRequest tooLong = readPastedRequest(over, "test-net");
  EXPECT_FALSE(tooLong.request);
  EXPECT_NE(tooLong.why.find("Not a payment request"), std::string::npos) << tooLong.why;
  EXPECT_NE(tooLong.why.find(longer), std::string::npos) << tooLong.why;
  const PastedRequest huge = readPastedRequest(prefix + std::string(1 << 20, 'A'), "test-net");
  EXPECT_FALSE(huge.request) << "a megabyte pasted";
  EXPECT_NE(huge.why.find(longer), std::string::npos) << huge.why;
  // At the bound it is read as any other text: refused, but not for its length.
  const std::string at = prefix + std::string(pp::core::kMaxPayRequestTextChars, 'A');
  const PastedRequest atBound = readPastedRequest(at, "test-net");
  EXPECT_FALSE(atBound.request);
  EXPECT_EQ(atBound.why.find(longer), std::string::npos) << atBound.why;

  // Another network's request is not paid, and says so.
  const PastedRequest elsewhere = readPastedRequest(text, "other-net");
  EXPECT_FALSE(elsewhere.request);
  EXPECT_NE(elsewhere.why.find("network test-net"), std::string::npos) << elsewhere.why;

  EXPECT_FALSE(readPastedRequest("", "test-net").request);
  EXPECT_FALSE(readPastedRequest("pp-pay-v1:", "test-net").request);
}

TEST(TokenOperationsTest, AKeyReplacementIsSignedByTheKeysInForce) {
  const ChainInfo info = chain();
  const pp::ledger::UserAccount account = issuer(1000, 300);
  const auto signers = signersOf(kIssuer, account);
  const std::vector<std::string> next = {key(), key()};
  auto least = keyReplacementFee(info, signers, account, next, 2);
  ASSERT_TRUE(least) << least.error().message;
  EXPECT_GT(least.value(), 0u);
  auto replaced = makeKeyReplacement(info, signers, account, next, 2, least.value(), making());
  ASSERT_TRUE(replaced) << replaced.error().message;
  EXPECT_EQ(replaced.value().kind, op::Kind::AccountUpdate);
  EXPECT_EQ(replaced.value().signers.publicKeys, account.wallet.publicKeys); // the keys in force sign
  auto tx = pp::ledger::utl::binaryUnpack<pp::ledger::Ledger::TxUserUpdate>(replaced.value().record.data);
  ASSERT_TRUE(tx);
  pp::ledger::UserAccount after;
  ASSERT_TRUE(after.ltsFromString(tx.value().meta));
  EXPECT_EQ(after.wallet.publicKeys, next);
  EXPECT_EQ(after.wallet.minSignatures, 2u);
  EXPECT_EQ(after.wallet.mBalances.at(kIssuer), -300); // the rest as it is
  auto summary = op::summarize(replaced.value());
  ASSERT_TRUE(summary) << summary.error().message;

  EXPECT_FALSE(makeKeyReplacement(info, signers, account, next, 2, least.value() - 1, making()));
  EXPECT_FALSE(makeKeyReplacement(info, signers, account, next, 3, least.value(), making()));
  EXPECT_FALSE(makeKeyReplacement(info, signers, account, {}, 1, least.value(), making()));
  EXPECT_FALSE(makeKeyReplacement(info, signers, account, account.wallet.publicKeys, 2, least.value(), making()));
  EXPECT_FALSE(makeKeyReplacement(info, signers, issuer(0), next, 2, least.value(), making())); // cannot pay
}

TEST(TokenOperationsTest, TheAccountNamesItsFirstRecoverySetThenTheSetActsAndAnAnnouncementFreezes) {
  ChainInfo info = chain();
  info.meta.config.slotDuration = 5;
  info.meta.config.slotsPerEpoch = 720; // an hour: half an hour at least
  auto week = delaySecondsFor(info, 7);
  ASSERT_TRUE(week) << week.error().message;
  EXPECT_EQ(week.value(), 7u * 86400);
  EXPECT_FALSE(delaySecondsFor(info, 0));
  info.meta.config.slotsPerEpoch = 100'000; // epochs of almost six days: a day is too short
  EXPECT_FALSE(delaySecondsFor(info, 1));
  info.meta.config.slotsPerEpoch = 720;

  pp::ledger::UserAccount account = issuer(1000, 300);
  const auto signers = signersOf(kIssuer, account);
  const std::vector<std::string> guardians = {key(), key(), key()};
  auto set = makeRecoverySet(info, signers, account, guardians, 2, week.value(), making());
  ASSERT_TRUE(set) << set.error().message;
  EXPECT_EQ(set.value().kind, op::Kind::AccountUpdate);
  EXPECT_EQ(set.value().signers.publicKeys, account.wallet.publicKeys); // the keys in force name it
  pp::ledger::UserAccount after;
  ASSERT_TRUE(after.ltsFromString(
      pp::ledger::utl::binaryUnpack<pp::ledger::Ledger::TxUserUpdate>(set.value().record.data).value().meta));
  EXPECT_EQ(after.wallet.recovery.publicKeys, guardians);
  EXPECT_EQ(after.wallet.recovery.minSignatures, 2u);
  EXPECT_EQ(after.wallet.recovery.delaySeconds, 7u * 86400);
  EXPECT_EQ(after.wallet.publicKeys, account.wallet.publicKeys); // its keys stay
  EXPECT_FALSE(makeRecoverySet(info, signers, account, guardians, 4, week.value(), making()));
  EXPECT_FALSE(makeRecoverySet(info, signers, account, {account.wallet.publicKeys[0]}, 1, week.value(), making()));
  EXPECT_FALSE(makeRecoverySet(info, signers, issuer(0), guardians, 2, week.value(), making())); // cannot pay
  EXPECT_FALSE(makeRecoverySet(info, signersOf(pp::ledger::AccountIds::ID_RESERVE, account), account, guardians, 2,
                               week.value(), making())); // a system account

  // Named, it is the set's: the account's keys do not change it; the set does, signing itself.
  EXPECT_FALSE(makeRecoveryAnnouncement(info, kIssuer, account, {key()}, 1, making())); // no set yet
  account.wallet.recovery = after.wallet.recovery;
  EXPECT_FALSE(makeRecoverySet(info, signers, account, {key()}, 1, week.value(), making()));
  auto change = makeRecoveryChange(info, kIssuer, account, {key()}, 1, week.value(), making());
  ASSERT_TRUE(change) << change.error().message;
  EXPECT_EQ(change.value().kind, op::Kind::AccountRecovery);
  EXPECT_EQ(change.value().signers.publicKeys, guardians);
  EXPECT_EQ(change.value().signers.minSignatures, 2u);
  EXPECT_TRUE(makeRecoveryChange(info, kIssuer, account, {}, 0, 0, making())); // removed
  EXPECT_FALSE(makeRecoveryWithdrawal(info, kIssuer, account, making()));       // nothing announced

  const std::vector<std::string> next = {key()};
  auto announce = makeRecoveryAnnouncement(info, kIssuer, account, next, 1, making());
  ASSERT_TRUE(announce) << announce.error().message;
  EXPECT_EQ(announce.value().signers.publicKeys, guardians);
  EXPECT_EQ(announce.value().signers.account, kIssuer);
  EXPECT_FALSE(makeRecoveryAnnouncement(info, kIssuer, account, next, 2, making())); // 2 of 1

  // Announced: the account is frozen — nothing its keys sign is made; the set withdraws it.
  account.wallet.recovery.pending = true;
  account.wallet.recovery.nextPublicKeys = next;
  account.wallet.recovery.nextMinSignatures = 1;
  account.wallet.recovery.applyEpoch = 900;
  EXPECT_FALSE(checkNotFrozen(account));
  EXPECT_FALSE(makeSend(info, signers, account, kHolder, 0, 10, 10, making()));
  EXPECT_FALSE(makeIssue(info, signers, account, kHolder, 10, 10, making()));
  EXPECT_FALSE(makeKeyReplacement(info, signers, account, next, 1, 10, making()));
  EXPECT_FALSE(makeRecoveryAnnouncement(info, kIssuer, account, next, 1, making())); // one at a time
  EXPECT_FALSE(makeRecoveryChange(info, kIssuer, account, {key()}, 1, week.value(), making()));
  auto withdraw = makeRecoveryWithdrawal(info, kIssuer, account, making());
  ASSERT_TRUE(withdraw) << withdraw.error().message;
  EXPECT_EQ(withdraw.value().signers.publicKeys, guardians);
}

TEST(TokenOperationsTest, AnyAccountOpensAUserAccountForAnotherKeyAndFundsIt) {
  ChainInfo info = chain();
  info.meta.config.newAccountFee = 50;
  const pp::ledger::UserAccount payer = issuer(10'000);
  const auto signers = signersOf(kIssuer, payer);
  const std::string theirs = key();
  auto least = newAccountFee(info, {theirs}, 1);
  ASSERT_TRUE(least) << least.error().message;
  ASSERT_GT(least.value(), 50u);

  auto opened = makeUserAccount(info, signers, payer, kHolder, theirs, 900, least.value(), making());
  ASSERT_TRUE(opened) << opened.error().message;
  auto tx = pp::ledger::utl::binaryUnpack<pp::ledger::Ledger::TxNewUser>(opened.value().record.data);
  ASSERT_TRUE(tx);
  EXPECT_EQ(tx.value().fromWalletId, kIssuer);
  EXPECT_EQ(tx.value().toWalletId, kHolder);
  EXPECT_EQ(tx.value().amount, 900u);
  EXPECT_EQ(tx.value().fee, least.value());
  pp::ledger::UserAccount state;
  ASSERT_TRUE(state.ltsFromString(tx.value().meta));
  EXPECT_EQ(state.wallet.publicKeys, std::vector<std::string>{theirs}); // their key alone
  EXPECT_EQ(state.wallet.minSignatures, 1);
  EXPECT_EQ(state.wallet.mBalances[pp::ledger::AccountIds::ID_GENESIS], 900);
  EXPECT_TRUE(checkAccountRule(state.wallet, {theirs}).keepsRule()); // the wallet's own rule (WL015)
  EXPECT_EQ(opened.value().signers.account, kIssuer); // the payer's keys sign

  EXPECT_FALSE(makeUserAccount(info, signers, payer, kHolder, theirs, 900, least.value() - 1, making())); // fee
  EXPECT_FALSE(makeUserAccount(info, signers, payer, kIssuer + 1, theirs, 900, least.value(), making())); // issued
  EXPECT_FALSE(makeUserAccount(info, signers, payer, kHolder, "short", 900, least.value(), making()));    // no key
  EXPECT_FALSE(makeUserAccount(info, signers, payer, kHolder, theirs, 10'000, least.value(), making()));  // too much
  EXPECT_TRUE(isUserId(pp::ledger::AccountIds::ID_FIRST_USER));
  EXPECT_FALSE(isUserId(pp::ledger::AccountIds::ID_FIRST_USER - 1));
}
