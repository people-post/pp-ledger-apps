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
