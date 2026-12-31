// The wallet's operations from a proven account: who signs, moving everything out.
#include "net/WalletChain.h"

#include "ledger/ledger/AccountIds.h"
#include "ledger/common/BinaryPack.hpp"
#include "ledger/common/Utilities.h"

#include <gtest/gtest.h>
#include <ctime>
#include <map>

using namespace apps;
using namespace apps::net;
namespace op = pp::ledger::operation;

namespace {

constexpr uint64_t kMine = pp::ledger::AccountIds::ID_FIRST_USER + 7;
constexpr uint64_t kSafe = pp::ledger::AccountIds::ID_FIRST_USER + 8;
constexpr uint64_t kToken = pp::ledger::AccountIds::ID_FIRST_ISSUED + 3;

ChainInfo chain() {
  ChainInfo info;
  info.networkId = "test-net";
  info.genesisHash = std::string(32, '\x04');
  info.meta.config.networkId = "test-net";
  info.meta.config.maxCustomMetaSize = 4096;
  info.meta.config.minFeeCoefficients = {1, 1, 0};
  info.meta.config.maxValidationTimespanSeconds = 86400;
  return info;
}

VerifiedAccount proven(std::map<uint64_t, int64_t> balances) {
  VerifiedAccount a;
  a.id = kMine;
  a.exists = true;
  a.wallet.publicKeys = {pp::ledger::utl::mlDsaGenerate().value().publicKey, pp::ledger::utl::mlDsaGenerate().value().publicKey};
  a.wallet.minSignatures = 2;
  a.wallet.mBalances = std::move(balances);
  return a;
}

pp::ledger::UserAccount stateOf(const VerifiedAccount &a) {
  pp::ledger::UserAccount state;
  state.wallet = a.wallet;
  return state;
}

Making making() { return {1'800'000'000, 3600, "evacuation"}; }

} // namespace

TEST(WalletChainTest, TheProofSaysWhoSigns) {
  const auto account = proven({{0, 100}});
  const auto signers = signersOf(account);
  EXPECT_EQ(signers.account, kMine);
  EXPECT_EQ(signers.publicKeys, account.wallet.publicKeys);
  EXPECT_EQ(signers.minSignatures, 2u);
}

TEST(WalletChainTest, MovingEverythingTakesEachTokenAndTheNativeLessFees) {
  // Native only: one transfer of all but its fee.
  auto native = proven({{0, 1000}});
  auto single = makeMoveAll(chain(), signersOf(native), stateOf(native), kSafe, making());
  ASSERT_TRUE(single) << single.error().message;
  EXPECT_EQ(single.value().kind, op::Kind::Transfer);
  auto tx = pp::ledger::utl::binaryUnpack<pp::ledger::Ledger::TxDefault>(single.value().record.data).value();
  EXPECT_EQ(tx.amount + tx.fee, 1000u);
  EXPECT_EQ(tx.toWalletId, kSafe);

  // A token held, and a token it issues (negative: not moved): a batch, the native last.
  auto mixed = proven({{0, 1000}, {kToken, 40}, {kMine, -500}});
  auto batch = makeMoveAll(chain(), signersOf(mixed), stateOf(mixed), kSafe, making());
  ASSERT_TRUE(batch) << batch.error().message;
  EXPECT_EQ(batch.value().kind, op::Kind::Batch);
  ASSERT_EQ(batch.value().moreRecords.size(), 1u);
  auto first = pp::ledger::utl::binaryUnpack<pp::ledger::Ledger::TxDefault>(batch.value().record.data).value();
  auto last = pp::ledger::utl::binaryUnpack<pp::ledger::Ledger::TxDefault>(batch.value().moreRecords[0].data).value();
  EXPECT_EQ(first.tokenId, kToken);
  EXPECT_EQ(first.amount, 40u);
  EXPECT_EQ(last.tokenId, 0u);
  EXPECT_EQ(last.amount + first.fee + last.fee, 1000u);
  EXPECT_EQ(batch.value().signers.minSignatures, 2u);

  // Not enough to pay the fees; not to itself.
  auto poor = proven({{0, 1}, {kToken, 40}});
  EXPECT_FALSE(makeMoveAll(chain(), signersOf(poor), stateOf(poor), kSafe, making()));
  EXPECT_FALSE(makeMoveAll(chain(), signersOf(native), stateOf(native), kMine, making()));
}

namespace {

NodeView verifiedAt(uint64_t height) {
  NodeView v;
  v.state = NodeState::Verified;
  v.tip = VerifiedTip{};
  v.tip->height = height;
  return v;
}

} // namespace

TEST(NodeCheck, MarksBehindOnlyBeyondTheMarginUnderTheHighestVerifiedTip) {
  NodeView down;
  down.state = NodeState::NoAnswer;
  NodeView forged;
  forged.state = NodeState::Failed;
  std::vector<NodeView> views{verifiedAt(100), verifiedAt(100 - kBehindBlocks), verifiedAt(100 - kBehindBlocks - 1),
                              down, forged};
  markBehind(views);
  EXPECT_EQ(views[0].state, NodeState::Verified);
  EXPECT_EQ(views[1].state, NodeState::Verified);
  EXPECT_EQ(views[2].state, NodeState::Behind);
  EXPECT_EQ(views[2].behindBy, kBehindBlocks + 1);
  // A node with no checked tip is neither the highest nor behind: it keeps its own state.
  EXPECT_EQ(views[3].state, NodeState::NoAnswer);
  EXPECT_EQ(views[4].state, NodeState::Failed);
}

TEST(NodeCheck, NoVerifiedTipMarksNothing) {
  std::vector<NodeView> views{NodeView{}};
  markBehind(views);
  EXPECT_EQ(views[0].state, NodeState::NoAnswer);
  EXPECT_EQ(views[0].behindBy, 0u);
}

// A proof is taken at the verified tip, or a block or two under it while the node's state catches up; one from
// further down is refused, so a node cannot choose an older block, and with it an older balance.
TEST(WalletChainTest, AProofFromUnderTheTipIsTakenOnlyWithinTheLag) {
  EXPECT_TRUE(checkProofDepth(100, 100)) << "at the tip";
  EXPECT_TRUE(checkProofDepth(100, 100 - kProofLagBlocks)) << "within the lag";
  auto lagging = checkProofDepth(100, 100 - kProofLagBlocks - 1);
  ASSERT_FALSE(lagging) << "beyond the lag";
  EXPECT_NE(lagging.error().message.find("only a proof at the tip is taken"), std::string::npos);
  EXPECT_NE(lagging.error().code, kAnswerDoesNotCheck) << "an old state is no failed check: ask again";
  EXPECT_FALSE(checkProofDepth(100, 40)) << "the old bound of 64 blocks is gone";
  EXPECT_FALSE(checkProofDepth(100, 101)) << "a state ahead of the signature: ask again";
  EXPECT_FALSE(checkProofDepth(100, 0)) << "block 0's state, under a tip far above";
  EXPECT_TRUE(checkProofDepth(0, 0)) << "a chain of one block";
}

TEST(WalletChainTest, ALinkInBackoffIsToldApartFromANodeThatDidNotAnswer) {
  EXPECT_TRUE(inBackoff("Cannot read the proof of account 1073742823 (amp link: dial in backoff)"));
  EXPECT_FALSE(inBackoff("Cannot read the proof of account 1073742823 (timed out)"));
  EXPECT_FALSE(inBackoff("")) << "no error, no backoff";
}

TEST(WalletChainTest, AnAccountKeepsTheAnswerOfTheReadStartedLast) {
  ReadStamps stamps;
  const uint64_t all = stamps.start(); // the whole list is read
  const uint64_t retry = stamps.start(); // a row's Retry, while it runs
  EXPECT_LT(all, retry);
  EXPECT_TRUE(stamps.take(7, retry)) << "the Retry ends first";
  EXPECT_FALSE(stamps.take(7, all)) << "the list's older answer for 7 does not replace it";
  EXPECT_TRUE(stamps.take(8, all)) << "other accounts take the list's answer";
  EXPECT_TRUE(stamps.take(7, stamps.start())) << "a read started later is taken";
  EXPECT_TRUE(stamps.take(9, all));
  EXPECT_TRUE(stamps.take(9, all)) << "the same read again is no older than itself";
}

TEST(WalletChainTest, WhereAProofStandsIsSaid) {
  VerifiedTip tip;
  tip.height = 1'052;
  EXPECT_EQ(provenWhere(true, 1'052, tip), "proven at block 1052, the tip");
  EXPECT_EQ(provenWhere(true, 1'051, tip), "proven at block 1051, 1 block under the tip 1052");
  EXPECT_EQ(provenWhere(false, 1'050, tip), "proven absent at block 1050, 2 blocks under the tip 1052");
}

// A tip is the chain's now only while its signed time is within two of the chain's heartbeats (from the config the
// trail checked) of this computer's clock, plus room for clock skew.
TEST(WalletChainTest, ATipIsFreshWithinTwoHeartbeatsAndTheSkew) {
  pp::ledger::BlockChainConfig config;
  config.slotDuration = 5;
  config.heartbeatSlots = 12; // a block at least every minute
  EXPECT_EQ(freshBoundSeconds(config), 2 * 60 + kClockSkewSeconds);
  const int64_t now = 1'800'000'000;
  EXPECT_TRUE(tipFresh(now - 240, now, freshBoundSeconds(config)));
  EXPECT_FALSE(tipFresh(now - 241, now, freshBoundSeconds(config)));
  EXPECT_TRUE(tipFresh(now + kClockSkewSeconds, now, freshBoundSeconds(config))) << "within the skew: nothing";
  EXPECT_FALSE(tipFresh(now + kClockSkewSeconds + 1, now, freshBoundSeconds(config)))
      << "further ahead: this computer's clock is behind, and no age can be judged";
  EXPECT_FALSE(tipFresh(now + 3'600, now, 0)) << "with no heartbeat too: a validity window would be wrong";
  config.heartbeatSlots = 0; // no heartbeat: an idle chain makes no block, so age says nothing
  EXPECT_EQ(freshBoundSeconds(config), 0);
  EXPECT_TRUE(tipFresh(now - 86'400, now, 0));
}

// Every operation built from a balance passes provenState, and under an old tip it refuses before it reads anything,
// naming both causes and the way out.
TEST(WalletChainTest, NothingIsBuiltFromABalanceUnderAnOldTip) {
  const int64_t now = std::time(nullptr); // provenState reads this computer's clock
  VerifiedAccount account = proven({{pp::ledger::AccountIds::ID_GENESIS, 1'000}});
  account.tip.freshForSeconds = 240;
  account.tip.timestamp = now - 600;
  account.tip.fresh = false;
  auto refused = requireFresh(account.tip, now);
  ASSERT_FALSE(refused);
  EXPECT_NE(refused.error().message.find("this node is behind, or this computer's clock is wrong"), std::string::npos);
  EXPECT_NE(refused.error().message.find("choose another node"), std::string::npos);
  EXPECT_NE(refused.error().message.find("10 min old"), std::string::npos) << refused.error().message;

  ChainLink unlinked; // never asked: the refusal comes first
  auto state = provenState(unlinked, account);
  ASSERT_FALSE(state);
  EXPECT_NE(state.error().message.find("this node is behind"), std::string::npos) << state.error().message;

  // Fresh when checked, but old now (the screen stood open): refused too.
  account.tip.fresh = true;
  EXPECT_FALSE(requireFresh(account.tip, now));
  account.tip.timestamp = now - 60;
  EXPECT_TRUE(requireFresh(account.tip, now));

  // A tip ahead of this computer's clock beyond the skew: the clock is behind, refused with the clock's words.
  account.tip.timestamp = now + 600;
  auto ahead = requireFresh(account.tip, now);
  ASSERT_FALSE(ahead);
  EXPECT_NE(ahead.error().message.find("this computer's clock is behind the chain's"), std::string::npos)
      << ahead.error().message;
  EXPECT_NE(ahead.error().message.find("Set the clock"), std::string::npos);
}

// Only tipAndBlocks says a tip is fresh: one nobody checked is not, and one that was not fresh when read asks for a
// new read once it would be (the clock set since), not for another node.
TEST(WalletChainTest, OnlyACheckedTipIsFresh) {
  const int64_t now = 1'800'000'000;
  EXPECT_FALSE(VerifiedTip{}.fresh);
  EXPECT_FALSE(requireFresh(VerifiedTip{}, now));

  VerifiedTip tip;
  tip.freshForSeconds = 240;
  tip.timestamp = now - 60;
  auto again = requireFresh(tip, now);
  ASSERT_FALSE(again);
  EXPECT_NE(again.error().message.find("read it again"), std::string::npos) << again.error().message;
  EXPECT_EQ(again.error().message.find("this node is behind"), std::string::npos) << again.error().message;
  tip.fresh = true;
  EXPECT_TRUE(requireFresh(tip, now));
}

// A domain resolved under an old tip names no account to build for, and its absence is not said either; the source
// account being fresh does not make the domain's answer so.
TEST(WalletChainTest, ADomainUnderAnOldTipNamesNoAccount) {
  const int64_t now = 1'800'000'000;
  VerifiedTip freshTip;
  freshTip.freshForSeconds = 240;
  freshTip.timestamp = now - 30;
  freshTip.fresh = true;
  VerifiedAccount source = proven({{pp::ledger::AccountIds::ID_GENESIS, 1'000}});
  source.tip = freshTip;
  ASSERT_TRUE(requireFresh(source.tip, now));

  VerifiedDomain found;
  found.domain = "acme";
  found.accountId = 1'048'626;
  found.tip = freshTip;
  auto id = accountOfDomain(found, now);
  ASSERT_TRUE(id) << id.error().message;
  EXPECT_EQ(id.value(), 1'048'626u);

  found.tip.timestamp = now - 3'600; // the node answered the domain at an older signed tip
  found.tip.fresh = false;
  auto old = accountOfDomain(found, now);
  ASSERT_FALSE(old);
  EXPECT_NE(old.error().message.find("this node is behind"), std::string::npos) << old.error().message;

  found.accountId.reset();
  auto none = accountOfDomain(found, now);
  ASSERT_FALSE(none);
  EXPECT_EQ(none.error().message.find("No account has the domain"), std::string::npos) << none.error().message;
  found.tip = freshTip;
  auto absent = accountOfDomain(found, now);
  ASSERT_FALSE(absent);
  EXPECT_NE(absent.error().message.find("No account has the domain acme"), std::string::npos);
}

namespace {

pp::ledger::Ledger::ChainNode blockAt(uint64_t index, uint64_t epoch, std::vector<uint16_t> recordTypes = {}) {
  pp::ledger::Ledger::ChainNode node;
  node.block.index = index;
  node.block.epoch = epoch;
  for (uint16_t type : recordTypes) {
    pp::ledger::Ledger::Record record;
    record.type = type;
    node.block.records.push_back(record);
  }
  return node;
}

} // namespace

// The genesis account proven a block or two under the tip and the admin set the trail holds at the tip are one state,
// unless the blocks between change the authority: only an authority record or a recovery's apply block (an epoch's
// first) can. Then asking again finds one state; keys that differ with neither do not check.
TEST(WalletChainTest, TheAdminSetIsReadFromOneState) {
  pp::ledger::Client::Wallet admin;
  admin.publicKeys = {"a", "b", "c"};
  admin.minSignatures = 2;
  pp::ledger::Client::Wallet replaced = admin;
  replaced.publicKeys = {"d", "e", "f"};

  // At the tip itself (no block above the proof's): the same keys agree; others do not check.
  EXPECT_TRUE(checkAdminSnapshot({blockAt(40, 3)}, admin, admin));
  auto atTip = checkAdminSnapshot({blockAt(40, 3)}, admin, replaced);
  ASSERT_FALSE(atTip);
  EXPECT_EQ(atTip.error().code, kAnswerDoesNotCheck);

  // Two blocks under, nothing between that moves the authority: one state, and a difference does not check.
  const std::vector<pp::ledger::Ledger::ChainNode> quiet = {blockAt(42, 3), blockAt(41, 3), blockAt(40, 3)};
  EXPECT_TRUE(checkAdminSnapshot(quiet, admin, admin));
  auto forged = checkAdminSnapshot(quiet, admin, replaced);
  ASSERT_FALSE(forged);
  EXPECT_EQ(forged.error().code, kAnswerDoesNotCheck);

  // A config update between, its keys changed or not (the config and attachment may have): ask again.
  for (const auto &keys : {admin, replaced}) {
    auto moved = checkAdminSnapshot({blockAt(42, 3), blockAt(41, 3, {pp::ledger::Ledger::T_CONFIG}), blockAt(40, 3)},
                                    admin, keys);
    ASSERT_FALSE(moved);
    EXPECT_NE(moved.error().code, kAnswerDoesNotCheck);
    EXPECT_NE(moved.error().message.find("ask again"), std::string::npos) << moved.error().message;
  }
  // A recovery's apply block between: the keys replaced at an epoch's first block. Ask again.
  auto recovered = checkAdminSnapshot({blockAt(42, 4), blockAt(41, 4), blockAt(40, 3)}, admin, replaced);
  ASSERT_FALSE(recovered);
  EXPECT_NE(recovered.error().code, kAnswerDoesNotCheck);
  // An epoch began with the keys the same: nothing was applied, one state.
  EXPECT_TRUE(checkAdminSnapshot({blockAt(42, 4), blockAt(41, 4), blockAt(40, 3)}, admin, admin));
  // The proof's own block is the state proven: a config update in it is in both.
  EXPECT_TRUE(checkAdminSnapshot({blockAt(42, 3), blockAt(41, 3, {pp::ledger::Ledger::T_CONFIG})}, admin, admin));
}

// A watch for arrivals takes a baseline or a comparison only from a fresh tip, and a comparison only from a block
// above the baseline's: a node behind, or the baseline's own block again, says nothing arrived or left.
TEST(WalletChainTest, AWatchTakesOnlyFreshReadsAboveItsBaseline) {
  const int64_t now = 1'800'000'000;
  VerifiedTip tip;
  tip.freshForSeconds = 240;
  tip.timestamp = now - 60;
  tip.fresh = true;
  EXPECT_EQ(watchTake(tip, 10, std::nullopt, now).kind, WatchTake::Kind::Baseline);
  EXPECT_EQ(watchTake(tip, 11, 10, now).kind, WatchTake::Kind::Compare);
  EXPECT_EQ(watchTake(tip, 10, 10, now).kind, WatchTake::Kind::NotNewer) << "the baseline's own block";
  EXPECT_EQ(watchTake(tip, 9, 10, now).kind, WatchTake::Kind::NotNewer) << "a node behind the baseline";

  VerifiedTip old = tip;
  old.timestamp = now - 241;
  for (const auto baseline : {std::optional<uint64_t>{}, std::optional<uint64_t>{10}}) {
    const auto take = watchTake(old, 11, baseline, now);
    EXPECT_EQ(take.kind, WatchTake::Kind::NotFresh);
    EXPECT_NE(take.why.find("this node is behind"), std::string::npos) << take.why;
  }

  VerifiedTip ahead = tip;
  ahead.timestamp = now + kClockSkewSeconds + 60;
  EXPECT_EQ(watchTake(ahead, 11, 10, now).kind, WatchTake::Kind::NotFresh) << "this computer's clock is behind";

  VerifiedTip notWhenRead = tip;
  notWhenRead.fresh = false; // not fresh when read, and it would be now: the clock was set since
  const auto take = watchTake(notWhenRead, 11, 10, now);
  EXPECT_EQ(take.kind, WatchTake::Kind::NotFresh);
  EXPECT_EQ(take.why.find("(Accounts)"), std::string::npos) << "the watch reads again itself: " << take.why;
}

// What was read from one network is never shown for another: one network is one genesis hash.
TEST(WalletChainTest, OneNetworkIsOneGenesisHash) {
  pp::ledger::NetworkCard a;
  a.genesisHash = "aa";
  pp::ledger::NetworkCard aOtherNodes = a;
  aOtherNodes.nodes = {"another node"};
  pp::ledger::NetworkCard b;
  b.genesisHash = "bb";
  EXPECT_TRUE(sameNetwork(a, aOtherNodes)) << "other nodes of the same chain";
  EXPECT_FALSE(sameNetwork(a, b));
  EXPECT_FALSE(sameNetwork(std::nullopt, a)) << "a card pinned where none was";
  EXPECT_FALSE(sameNetwork(a, std::nullopt));
  EXPECT_TRUE(sameNetwork(std::nullopt, std::nullopt));
}

TEST(WalletChainTest, SpansReadAsPeopleReadThem) {
  EXPECT_EQ(spanText(-5), "0 s");
  EXPECT_EQ(spanText(119), "119 s");
  EXPECT_EQ(spanText(120), "2 min");
  EXPECT_EQ(spanText(7'199), "119 min");
  EXPECT_EQ(spanText(7'200), "2 h");
  EXPECT_EQ(spanText(172'800), "2 days");
}

TEST(WalletChainTest, SlotsLastAsLongAsFitsInASpan) {
  EXPECT_EQ(slotsSeconds(720, 5), 3'600);
  EXPECT_EQ(slotsSeconds(0, 5), 0);
  EXPECT_EQ(slotsSeconds(5, 0), 0);
  EXPECT_EQ(slotsSeconds(static_cast<uint64_t>(INT64_MAX), 1), INT64_MAX);
  EXPECT_FALSE(slotsSeconds(static_cast<uint64_t>(INT64_MAX) + 1, 1)) << "past any span: none, never wrapped";
  EXPECT_FALSE(slotsSeconds(UINT64_MAX, UINT64_MAX));
  EXPECT_FALSE(slotsSeconds(UINT64_MAX / 2, 3));
}

TEST(WalletChainTest, EpochLengthIsSlotTimesSlots) {
  EXPECT_EQ(epochLengthText(5, 720), "3600 s (60 min)");
  EXPECT_EQ(epochLengthText(5, 1'000), "5000 s (about 83 min)");
  EXPECT_EQ(epochLengthText(3, 30), "90 s");
  EXPECT_EQ(epochLengthText(UINT64_MAX / 2, 3), "") << "a product past any span shows nothing";
  EXPECT_EQ(epochLengthText(UINT64_MAX, UINT64_MAX), "");
  EXPECT_EQ(epochLengthText(1, static_cast<uint64_t>(INT64_MAX) + 1), "");
  EXPECT_EQ(epochLengthText(1, INT64_MAX), std::to_string(INT64_MAX) + " s (about " +
                                               std::to_string(INT64_MAX / 86400) + " days)");
  EXPECT_EQ(epochLengthText(0, 720), "") << "an unknown parameter shows nothing";
  EXPECT_EQ(epochLengthText(5, 0), "");
}

