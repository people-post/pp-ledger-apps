// The Verifier on pp-ledger's in-process test chain: real signed tips and proofs, and what it refuses.
#include "net/WalletChain.h"

#include "ledger/common/BinaryPack.hpp"
#include "ledger/ledger/AccountIds.h"
#include "ledger/operation/Operation.h"
#include "ledger/test_chain/TestChain.h"

#include <gtest/gtest.h>
#include <memory>

using namespace apps::net;
using pp::ledger::TestChain;

namespace {

class VerifierTest : public ::testing::Test {
protected:
  std::unique_ptr<TestChain> chain;
  ChainLink link; // after the chain: its transport goes first

  void SetUp() override {
    TestChain::Options options;
    options.programsOn = false; // no epoch moved: the chain's clock stays the wall clock's, so its tips are fresh
    auto made = TestChain::create(options);
    ASSERT_TRUE(made) << made.error().message;
    chain = std::move(made.value());
    link.connect(chain->transport(), "test chain");
  }

  pp::ledger::NetworkCard card() const {
    pp::ledger::NetworkCard c;
    c.networkId = chain->networkId();
    c.genesisHash = chain->genesisHash();
    return c;
  }
};

constexpr uint64_t kGenesis = pp::ledger::AccountIds::ID_GENESIS;

} // namespace

TEST_F(VerifierTest, TheChainIsReadFromTheCardsBlockZero) {
  Verifier verifier(card());
  auto read = verifier.chain(link);
  ASSERT_TRUE(read) << read.error().message;
  const ChainInfo &info = read.value();
  EXPECT_EQ(info.networkId, chain->networkId());
  EXPECT_EQ(info.genesisHash, chain->genesisHash());
  auto tip = verifier.tip(link);
  ASSERT_TRUE(tip) << tip.error().message;
  EXPECT_EQ(info.nextBlockId, tip.value().height + 1);
  EXPECT_EQ(info.meta.config.networkId, chain->networkId());
  EXPECT_FALSE(info.meta.hasPending);
  // An honest node's word and the proof agree.
  auto word = link.info();
  ASSERT_TRUE(word) << word.error().message;
  EXPECT_FALSE(info.meta.genesis.wallet.publicKeys.empty());
  EXPECT_EQ(info.meta.genesis.wallet.publicKeys, word.value().meta.genesis.wallet.publicKeys);
  EXPECT_EQ(info.meta.genesis.wallet.minSignatures, word.value().meta.genesis.wallet.minSignatures);
  EXPECT_EQ(info.meta.config.maxTransactionsPerBlock, word.value().meta.config.maxTransactionsPerBlock);
}

TEST_F(VerifierTest, AnAnswerThatDoesNotCheckSaysSoAndAFailedRequestDoesNot) {
  pp::ledger::NetworkCard otherChain = card();
  otherChain.genesisHash[0] = static_cast<char>(otherChain.genesisHash[0] ^ 1);
  auto read = Verifier(otherChain).chain(link);
  ASSERT_FALSE(read);
  EXPECT_EQ(read.error().code, kAnswerDoesNotCheck) << read.error().message;

  pp::ledger::NetworkCard otherNetwork = card();
  otherNetwork.networkId = "another-network";
  read = Verifier(otherNetwork).chain(link);
  ASSERT_FALSE(read);
  EXPECT_EQ(read.error().code, kAnswerDoesNotCheck) << read.error().message;

  ChainLink unlinked; // no answer at all: not an answer that does not check
  read = Verifier(card()).chain(unlinked);
  ASSERT_FALSE(read);
  EXPECT_NE(read.error().code, kAnswerDoesNotCheck) << read.error().message;
  auto signers = Verifier(card()).signers(unlinked, chain->accounts().at(0).id);
  ASSERT_FALSE(signers);
  EXPECT_NE(signers.error().code, kAnswerDoesNotCheck) << signers.error().message;
}

TEST_F(VerifierTest, AnAdminSetChangeIsReadFromTheBlockThatCommitsIt) {
  Verifier verifier(card());
  auto before = verifier.chain(link);
  ASSERT_TRUE(before) << before.error().message;
  auto changed = chain->changeAdminSet();
  ASSERT_TRUE(changed) << changed.error().message;
  auto after = verifier.chain(link);
  ASSERT_TRUE(after) << after.error().message;
  const auto &was = before.value().meta.genesis.wallet;
  const auto &now = after.value().meta.genesis.wallet;
  EXPECT_NE(now.publicKeys, was.publicKeys);
  EXPECT_EQ(now.publicKeys.size(), was.publicKeys.size());
  EXPECT_EQ(now.minSignatures, was.minSignatures);
  EXPECT_EQ(after.value().nextBlockId, changed.value().block.index + 1);
}

TEST_F(VerifierTest, AConfigUpdateNotYetInForceIsReadAsPending) {
  Verifier verifier(card());
  auto before = verifier.chain(link);
  ASSERT_TRUE(before) << before.error().message;
  const uint64_t was = before.value().meta.config.maxTransactionsPerBlock;
  auto sent = chain->sendConfigUpdate(
      [](pp::ledger::GenesisAccountMeta &meta) { meta.config.maxTransactionsPerBlock += 1; });
  ASSERT_TRUE(sent) << sent.error().message;
  auto sealed = chain->step();
  ASSERT_TRUE(sealed) << sealed.error().message;
  auto after = verifier.chain(link);
  ASSERT_TRUE(after) << after.error().message;
  EXPECT_EQ(after.value().meta.config.maxTransactionsPerBlock, was) << "it applies at the next epoch";
  ASSERT_TRUE(after.value().meta.hasPending);
  EXPECT_EQ(after.value().meta.pending.config.maxTransactionsPerBlock, was + 1);
}

TEST_F(VerifierTest, StateExistenceAndSignersAreProven) {
  Verifier verifier(card());
  const auto &holder = chain->accounts().at(0);
  auto state = verifier.state(link, holder.id);
  ASSERT_TRUE(state) << state.error().message;
  EXPECT_EQ(state.value().wallet.mBalances.at(kGenesis), static_cast<int64_t>(TestChain::Options{}.balance));
  auto exists = verifier.exists(link, holder.id);
  ASSERT_TRUE(exists) << exists.error().message;
  EXPECT_TRUE(exists.value());
  auto signers = verifier.signers(link, holder.id);
  ASSERT_TRUE(signers) << signers.error().message;
  ASSERT_TRUE(signers.value().account.has_value());
  EXPECT_EQ(*signers.value().account, holder.id);
  EXPECT_EQ(signers.value().publicKeys, std::vector<std::string>{holder.publicKey});
  EXPECT_EQ(signers.value().minSignatures, 1u);

  const uint64_t nobody = chain->accounts().back().id + 1000;
  auto none = verifier.exists(link, nobody);
  ASSERT_TRUE(none) << none.error().message;
  EXPECT_FALSE(none.value());
  auto noSigners = verifier.signers(link, nobody);
  ASSERT_FALSE(noSigners);
  EXPECT_NE(noSigners.error().code, kAnswerDoesNotCheck) << "proven absent, not a wrong answer";
  EXPECT_FALSE(verifier.state(link, nobody));
}

namespace {

namespace op = pp::ledger::operation;

/** A transfer from the chain's first account to its second, signed, valid for `validFor` seconds from the chain's
    clock. */
op::Operation transferOf(const TestChain &chain, uint64_t amount, int64_t validFor = 600) {
  const auto &from = chain.accounts().at(0);
  op::Common common;
  common.networkId = chain.networkId();
  common.genesisHash = chain.genesisHash();
  common.signers.account = from.id;
  common.signers.publicKeys = {from.publicKey};
  common.window = op::windowFrom(chain.now(), validFor);
  common.createdAt = chain.now();
  auto built = op::transfer(common, chain.accounts().at(1).id, amount, 10'000);
  EXPECT_TRUE(built) << (built ? "" : built.error().message);
  op::Operation operation = built.value();
  EXPECT_TRUE(op::sign(operation, from.privateKey));
  return operation;
}

} // namespace

TEST_F(VerifierTest, AnOperationIsFoundOnlyInBlocksCheckedAboveWhereTheWatchStood) {
  Verifier verifier(card());
  const op::Operation operation = transferOf(*chain, 500);
  auto watch = verifier.watch(link, operation);
  ASSERT_TRUE(watch) << watch.error().message;
  EXPECT_FALSE(watch.value().found());
  const uint64_t before = watch.value().checkedTo;
  ASSERT_TRUE(link.submit(operation));
  auto pooled = verifier.advance(link, watch.value());
  ASSERT_TRUE(pooled) << pooled.error().message;
  EXPECT_FALSE(pooled.value()) << "pooled, not in a block";
  auto sealed = chain->step();
  ASSERT_TRUE(sealed) << sealed.error().message;
  auto in = verifier.advance(link, watch.value());
  ASSERT_TRUE(in) << in.error().message;
  EXPECT_TRUE(in.value());
  EXPECT_EQ(watch.value().checkedTo, sealed.value().block.index);
  EXPECT_GT(watch.value().checkedTo, before);
}

TEST_F(VerifierTest, AResendAlreadyInABlockIsFoundWhenTheWatchStarts) {
  Verifier verifier(card());
  const op::Operation operation = transferOf(*chain, 700);
  ASSERT_TRUE(link.submit(operation));
  ASSERT_TRUE(chain->step());
  auto watch = verifier.watch(link, operation);
  ASSERT_TRUE(watch) << watch.error().message;
  EXPECT_TRUE(watch.value().found()) << "its block is above the last one before its window opened";
}

TEST_F(VerifierTest, NotFoundInBlocksPastItsWindowItDidNotLand) {
  Verifier verifier(card());
  const op::Operation never = transferOf(*chain, 900, 120); // made, never sent
  auto watch = verifier.watch(link, never);
  ASSERT_TRUE(watch) << watch.error().message;
  ASSERT_TRUE(chain->advance(600));
  ASSERT_TRUE(link.submit(transferOf(*chain, 1)));
  ASSERT_TRUE(chain->step()); // a block after its window closed
  auto in = verifier.advance(link, watch.value());
  ASSERT_TRUE(in) << in.error().message;
  EXPECT_FALSE(in.value());
  EXPECT_TRUE(watch.value().missed());
}

TEST_F(VerifierTest, NewBlocksMustLinkToTheOneCheckedLast) {
  Verifier verifier(card());
  const op::Operation operation = transferOf(*chain, 300);
  auto watch = verifier.watch(link, operation);
  ASSERT_TRUE(watch) << watch.error().message;
  watch.value().checkedHash[0] = static_cast<char>(watch.value().checkedHash[0] ^ 1); // as if another chain's
  ASSERT_TRUE(link.submit(operation));
  ASSERT_TRUE(chain->step());
  auto in = verifier.advance(link, watch.value());
  ASSERT_FALSE(in);
  EXPECT_EQ(in.error().code, kAnswerDoesNotCheck) << in.error().message;
  EXPECT_FALSE(watch.value().found()) << "nothing taken from blocks that do not link";
}

TEST(RecoveryOnChain, PendingOrAppliedIsOnChainAndAnotherSetIsNot) {
  pp::ledger::RecoveryAnnouncement announced;
  announced.networkId = "pp-test";
  announced.adminPublicKeys = {"key-a", "key-b"};
  announced.adminMinSignatures = 2;
  pp::ledger::Ledger::TxRecovery tx;
  tx.meta = announced.ltsToString();
  pp::ledger::operation::Operation operation;
  operation.kind = pp::ledger::operation::Kind::Recovery;
  operation.record.data = pp::ledger::utl::binaryPack(tx);

  ChainInfo chain;
  EXPECT_FALSE(recoveryOnChain(chain, operation).value());
  chain.meta.authority.hasPendingRecovery = true;
  chain.meta.authority.pendingRecovery.announcement = announced;
  EXPECT_TRUE(recoveryOnChain(chain, operation).value()) << "pending";
  chain.meta.authority.hasPendingRecovery = false;
  chain.meta.genesis.wallet.publicKeys = announced.adminPublicKeys;
  chain.meta.genesis.wallet.minSignatures = 2;
  EXPECT_TRUE(recoveryOnChain(chain, operation).value()) << "applied";
  chain.meta.genesis.wallet.minSignatures = 1;
  EXPECT_FALSE(recoveryOnChain(chain, operation).value()) << "another threshold is another set";
  operation.kind = pp::ledger::operation::Kind::Other;
  EXPECT_FALSE(recoveryOnChain(chain, operation));
}
