// The wallet's own rule for a person's account (WL015), and what an account made otherwise lets others do.
#include "net/AccountRule.h"

#include <gtest/gtest.h>

#include <string>
#include <vector>

using namespace apps::net;

namespace {

const std::string kMine = "mine";
const std::string kMine2 = "mine 2";
const std::string kOpener = "opener";
const std::string kOther = "other";

pp::ledger::Wallet account(std::vector<std::string> keys, uint8_t minSignatures, std::vector<std::string> recovery = {},
                           uint8_t recoveryMin = 0) {
  pp::ledger::Wallet w;
  w.publicKeys = std::move(keys);
  w.minSignatures = minSignatures;
  w.recovery.publicKeys = std::move(recovery);
  w.recovery.minSignatures = recoveryMin;
  w.recovery.delaySeconds = recoveryMin ? 86400 : 0;
  return w;
}

const std::vector<std::string> kHeld = {kMine, kMine2};

} // namespace

TEST(AccountRuleTest, TheAccountTheWalletOpensKeepsTheRule) {
  const auto opened = ruledAccount(kMine, 900);
  EXPECT_EQ(opened.wallet.publicKeys, std::vector<std::string>{kMine});
  EXPECT_EQ(opened.wallet.minSignatures, 1);
  EXPECT_FALSE(opened.wallet.recovery.hasSet());
  const auto check = checkAccountRule(opened.wallet, kHeld);
  EXPECT_TRUE(check.keepsRule());
  EXPECT_FALSE(check.watched());
  EXPECT_FALSE(check.othersCanSpend());
  EXPECT_FALSE(check.needsOthers());
  EXPECT_FALSE(check.othersCanRecover());
}

TEST(AccountRuleTest, AnotherKeyInsteadOfTheOwnersIsWatchedNotChecked) {
  const auto check = checkAccountRule(account({kOpener}, 1), kHeld);
  EXPECT_TRUE(check.watched());
  EXPECT_FALSE(check.keepsRule());
}

TEST(AccountRuleTest, TheOpenersKeyBesideTheOwnersCanSpendWithoutThem) {
  const auto check = checkAccountRule(account({kMine, kOpener}, 1), kHeld);
  EXPECT_FALSE(check.keepsRule());
  EXPECT_FALSE(check.watched());
  EXPECT_TRUE(check.othersCanSpend());
  EXPECT_FALSE(check.needsOthers());
  EXPECT_EQ(check.others(), 1u);
  // Two to sign: the opener's key alone is not enough, and neither is the owner's.
  const auto both = checkAccountRule(account({kMine, kOpener}, 2), kHeld);
  EXPECT_FALSE(both.othersCanSpend());
  EXPECT_TRUE(both.needsOthers());
}

TEST(AccountRuleTest, TheOpenersRecoverySetCanTakeItOver) {
  const auto check = checkAccountRule(account({kMine}, 1, {kOpener}, 1), kHeld);
  EXPECT_FALSE(check.keepsRule());
  EXPECT_FALSE(check.othersCanSpend());
  EXPECT_FALSE(check.needsOthers());
  EXPECT_TRUE(check.othersCanRecover());
  EXPECT_EQ(check.recoveryKeys, 1u);
  EXPECT_EQ(check.recoveryOthers(), 1u);
  // A set that needs one of this wallet's keys too: others can't announce without it.
  const auto shared = checkAccountRule(account({kMine}, 1, {kOpener, kOther, kMine2}, 3), kHeld);
  EXPECT_FALSE(shared.othersCanRecover());
  EXPECT_FALSE(shared.keepsRule());
  EXPECT_EQ(shared.recoveryMine, 1u);
  EXPECT_EQ(shared.recoveryOthers(), 2u);
  // Its own keys as the set: nobody else can.
  EXPECT_FALSE(checkAccountRule(account({kMine}, 1, {kMine2}, 1), kHeld).othersCanRecover());
}

TEST(AccountRuleTest, MoreKeysAllTheWalletsBreakTheRuleWithoutHandingAnythingOn) {
  const auto check = checkAccountRule(account({kMine, kMine2}, 2), kHeld);
  EXPECT_FALSE(check.keepsRule());
  EXPECT_FALSE(check.othersCanSpend());
  EXPECT_FALSE(check.needsOthers());
  EXPECT_FALSE(check.othersCanRecover());
  EXPECT_EQ(check.mine, 2u);
  // One key, but two to sign (a state no opener can sign for): the rule is one of one.
  EXPECT_FALSE(checkAccountRule(account({kMine}, 2), kHeld).keepsRule());
  // No key outside the wallet hands nothing on, whatever the threshold says.
  EXPECT_FALSE(checkAccountRule(account({kMine}, 0), kHeld).othersCanSpend());
}

TEST(AccountRuleTest, AKeyNamedTwiceSignsTwiceAsTheChainCountsIt) {
  // The chain matches each signature against an unused key entry: the opener's key named twice is two signatures.
  const auto twice = checkAccountRule(account({kMine, kOpener, kOpener}, 2), kHeld);
  EXPECT_EQ(twice.others(), 2u);
  EXPECT_TRUE(twice.othersCanSpend());
  EXPECT_TRUE(twice.needsOthers()); // and the owner's one key is not enough
  // The owner's key named twice: the owner signs alone, and the opener can't.
  const auto mineTwice = checkAccountRule(account({kMine, kMine, kOpener}, 2), kHeld);
  EXPECT_EQ(mineTwice.mine, 2u);
  EXPECT_FALSE(mineTwice.othersCanSpend());
  EXPECT_FALSE(mineTwice.needsOthers());
}

TEST(AccountRuleTest, AnAccountNoRecordCanSignForIsNobodysToSpend) {
  // More signatures needed than keys: no record carries them.
  const auto short1 = checkAccountRule(account({kMine}, 2), kHeld);
  EXPECT_TRUE(short1.nobodyCanSign());
  EXPECT_FALSE(short1.othersCanSpend());
  EXPECT_FALSE(checkAccountRule(account({kMine, kOpener}, 3), kHeld).othersCanSpend());
  // More keys than a record is checked against, even with one signature needed and the opener's among them.
  std::vector<std::string> many(pp::ledger::chain_tx::kMaxSignatureCount, kOpener);
  many.push_back(kMine);
  const auto tooMany = checkAccountRule(account(many, 1), kHeld);
  EXPECT_TRUE(tooMany.nobodyCanSign());
  EXPECT_FALSE(tooMany.othersCanSpend());
  // At the cap, and with enough keys: it can sign.
  many.pop_back();
  EXPECT_FALSE(checkAccountRule(account(many, 1), kHeld).nobodyCanSign());
  EXPECT_FALSE(checkAccountRule(account({kMine, kOpener}, 2), kHeld).nobodyCanSign());
  EXPECT_FALSE(checkAccountRule(account({kMine}, 1), kHeld).nobodyCanSign());
}

TEST(AccountRuleTest, TheShapeIsTheKeysAndTheRecoverySetAndNothingElse) {
  const auto base = account({kMine, kOpener}, 1, {kOther, kMine2}, 2);
  const std::string shape = accountShape(base);
  EXPECT_EQ(shape.size(), 64u);
  EXPECT_EQ(accountShape(base), shape);
  auto changed = [&](auto change) {
    auto w = base;
    change(w);
    return accountShape(w);
  };
  // What the person saw: each part changes it.
  EXPECT_NE(changed([](pp::ledger::Wallet &w) { w.publicKeys = {kOpener, kMine}; }), shape); // order
  EXPECT_NE(changed([](pp::ledger::Wallet &w) { w.publicKeys.push_back(kOther); }), shape);
  EXPECT_NE(changed([](pp::ledger::Wallet &w) { w.minSignatures = 2; }), shape);
  EXPECT_NE(changed([](pp::ledger::Wallet &w) { w.recovery.publicKeys = {kOther}; }), shape);
  EXPECT_NE(changed([](pp::ledger::Wallet &w) { w.recovery.publicKeys = {kMine2, kOther}; }), shape);
  EXPECT_NE(changed([](pp::ledger::Wallet &w) { w.recovery.minSignatures = 1; }), shape);
  EXPECT_NE(changed([](pp::ledger::Wallet &w) { w.recovery.delaySeconds = 3600; }), shape);
  // Keys that run together differently are another shape.
  EXPECT_NE(accountShape(account({"ab", "c"}, 1)), accountShape(account({"a", "bc"}, 1)));
  EXPECT_NE(accountShape(account({kMine}, 1, {kOpener}, 1)), accountShape(account({kMine, kOpener}, 1)));
  // Not part of it: balances, the domain, an announced recovery (its own alert says that).
  EXPECT_EQ(changed([](pp::ledger::Wallet &w) { w.mBalances[0] = 900; }), shape);
  EXPECT_EQ(changed([](pp::ledger::Wallet &w) { w.domain = "ACME"; }), shape);
  EXPECT_EQ(changed([](pp::ledger::Wallet &w) {
              w.recovery.pending = true;
              w.recovery.nextPublicKeys = {kOther};
              w.recovery.nextMinSignatures = 1;
              w.recovery.applyEpoch = 9;
              w.recovery.announcedAt = 40;
            }),
            shape);
}

// WL015 then WL016: an account asked about and not answered offers nothing; kept as it is, what the vault can sign for
// decides.
TEST(AccountRuleTest, AnAccountAskedAboutOffersNothingUntilItIsKept) {
  const auto opened = account({kMine, kOpener}, 1);
  const auto check = checkAccountRule(opened, kHeld);
  const std::string none;
  EXPECT_TRUE(waitsForAnswer(check, opened, &none));
  EXPECT_TRUE(waitsForAnswer(check, opened, nullptr)) << "not listed: not kept";
  const auto asked = offersFor(check, true);
  EXPECT_FALSE(asked.act);
  EXPECT_FALSE(asked.recover);
  EXPECT_FALSE(asked.receive);
  const std::string kept = accountShape(opened);
  EXPECT_FALSE(waitsForAnswer(check, opened, &kept));
  const auto offers = offersFor(check, false);
  EXPECT_TRUE(offers.act);
  EXPECT_TRUE(offers.recover);
  EXPECT_TRUE(offers.receive);
  const std::string other = accountShape(account({kMine, kOther}, 1));
  EXPECT_TRUE(waitsForAnswer(check, opened, &other)) << "kept with other keys: asked again";
}

TEST(AccountRuleTest, TheRuleKeptAndSomeoneElsesAreNeverAskedAbout) {
  const auto ruled = ruledAccount(kMine, 0).wallet;
  EXPECT_FALSE(waitsForAnswer(checkAccountRule(ruled, kHeld), ruled, nullptr));
  const auto theirs = account({kOther}, 1);
  EXPECT_FALSE(waitsForAnswer(checkAccountRule(theirs, kHeld), theirs, nullptr));
}

// The one way out of an account nobody can sign for: its recovery set, when the vault holds it. Nothing is received
// into it, and nothing is sent from it.
TEST(AccountRuleTest, AKeptAccountNobodyCanSignForIsRecoveredByTheSetTheVaultHolds) {
  const auto stuck = account({kMine}, 2, {kMine2}, 1);
  const auto check = checkAccountRule(stuck, kHeld);
  ASSERT_TRUE(check.nobodyCanSign());
  const std::string kept = accountShape(stuck);
  ASSERT_FALSE(waitsForAnswer(check, stuck, &kept));
  const auto offers = offersFor(check, false);
  EXPECT_FALSE(offers.act);
  EXPECT_TRUE(offers.recover);
  EXPECT_FALSE(offers.receive);
}

// Someone else's account whose recovery set the vault holds: watched, and Recovery acts as that set.
TEST(AccountRuleTest, SomeoneElsesAccountIsRecoveredByTheSetTheVaultHolds) {
  const auto theirs = account({kOther}, 1, {kMine}, 1);
  const auto offers = offersFor(checkAccountRule(theirs, kHeld), false);
  EXPECT_FALSE(offers.act);
  EXPECT_TRUE(offers.recover);
  EXPECT_FALSE(offers.receive);
}
