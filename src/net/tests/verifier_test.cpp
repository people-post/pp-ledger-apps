// The Verifier on pp-ledger's in-process test chain: real signed tips and proofs, and what it refuses.
#include "net/WalletChain.h"
#include "core/UnitNames.h"

#include "ledger/common/BinaryPack.hpp"
#include "ledger/ledger/AccountIds.h"
#include "ledger/operation/Operation.h"
#include "ledger/test_chain/TestChain.h"

#include <gtest/gtest.h>
#include <functional>
#include <limits>
#include <memory>

using namespace apps::net;
using pp::ledger::TestChain;

// The units' names, from the one place that holds them (UnitNames.h): a new name changes no test here.
const std::string kPPTokens = apps::unitNamed(apps::kNativeUnit, false);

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

/** Common fields for an operation the chain's first account signs, valid for `validFor` seconds from the chain's
    clock. */
op::Common commonOf(const TestChain &chain, int64_t validFor) {
  const auto &from = chain.accounts().at(0);
  op::Common common;
  common.networkId = chain.networkId();
  common.genesisHash = chain.genesisHash();
  common.signers.account = from.id;
  common.signers.publicKeys = {from.publicKey};
  common.window = op::windowFrom(chain.now(), validFor);
  common.createdAt = chain.now();
  return common;
}

op::Operation signedBy(const TestChain &chain, pp::Roe<op::Operation> built) {
  EXPECT_TRUE(built) << (built ? "" : built.error().message);
  op::Operation operation = built.value();
  EXPECT_TRUE(op::sign(operation, chain.accounts().at(0).privateKey));
  return operation;
}

/** A transfer from the chain's first account to its second, signed. */
op::Operation transferOf(const TestChain &chain, uint64_t amount, int64_t validFor = 600) {
  return signedBy(chain, op::transfer(commonOf(chain, validFor), chain.accounts().at(1).id, amount, 10'000));
}

/** A block sealed with one small transfer in it (no empty block is made before a heartbeat is due). */
pp::ledger::Ledger::ChainNode sealOne(TestChain &chain, ChainLink &link, uint64_t amount) {
  EXPECT_TRUE(link.submit(transferOf(chain, amount)));
  auto sealed = chain.step();
  EXPECT_TRUE(sealed) << (sealed ? "" : sealed.error().message);
  return sealed.value();
}

/** Deepen `watch` page by page until it is below every window; the pages read. */
size_t walkDown(Verifier &verifier, ChainLink &link, InclusionWatch &watch, uint64_t pageBlocks) {
  size_t pages = 0;
  while (!watch.bottomReached()) {
    auto down = verifier.deepen(link, watch, pageBlocks);
    EXPECT_TRUE(down) << (down ? "" : down.error().message);
    if (!down) {
      break;
    }
    ++pages;
  }
  return pages;
}

} // namespace

TEST_F(VerifierTest, AnOperationIsFoundOnlyInBlocksCheckedAboveWhereTheWatchStood) {
  Verifier verifier(card());
  const op::Operation operation = transferOf(*chain, 500);
  ASSERT_TRUE(link.submit(operation)); // sent first; the watch starts after
  auto watch = verifier.watch(link, operation);
  ASSERT_TRUE(watch) << watch.error().message;
  walkDown(verifier, link, watch.value(), kInclusionPageBlocks);
  EXPECT_FALSE(watch.value().found());
  const uint64_t before = watch.value().checkedTo;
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
  EXPECT_EQ(watch.value().items.at(0).block, sealed.value().block.index);
}

TEST_F(VerifierTest, TheWalkDownGoesPageByPageToTheBlockBeforeTheWindowOpened) {
  Verifier verifier(card());
  sealOne(*chain, link, 1);
  const auto lastBefore = sealOne(*chain, link, 2);
  ASSERT_TRUE(chain->advance(120));
  const op::Operation never = transferOf(*chain, 600); // opens 60 s back: after lastBefore
  const op::Operation operation = transferOf(*chain, 700);
  ASSERT_TRUE(link.submit(operation));
  auto sealed = chain->step();
  ASSERT_TRUE(sealed) << sealed.error().message;
  for (uint64_t i = 3; i <= 6; ++i) {
    sealOne(*chain, link, i); // blocks above it: the walk reads down through them
  }

  auto resend = verifier.watch(link, operation);
  ASSERT_TRUE(resend) << resend.error().message;
  EXPECT_FALSE(resend.value().found()) << "the tip's block alone is read first";
  EXPECT_EQ(walkDown(verifier, link, resend.value(), 2), 2u) << "4 blocks above it, 2 a page";
  EXPECT_TRUE(resend.value().found()) << "a resend already in a block";
  EXPECT_EQ(resend.value().items.at(0).block, sealed.value().block.index);

  auto watch = verifier.watch(link, never);
  ASSERT_TRUE(watch) << watch.error().message;
  walkDown(verifier, link, watch.value(), 2);
  EXPECT_EQ(watch.value().bottom, lastBefore.block.index) << "down to the last block before it opened, not block 0";
  EXPECT_LT(watch.value().bottomSlot, watch.value().items.at(0).slotFrom);
  EXPECT_FALSE(watch.value().found());
}

TEST_F(VerifierTest, APageThatDoesNotLinkToTheOneAboveIsRefused) {
  Verifier verifier(card());
  for (uint64_t i = 1; i <= 3; ++i) {
    sealOne(*chain, link, i);
  }
  const op::Operation operation = transferOf(*chain, 800);
  auto watch = verifier.watch(link, operation);
  ASSERT_TRUE(watch) << watch.error().message;
  ASSERT_GT(watch.value().bottom, 0u);
  watch.value().bottomPrevHash[0] = static_cast<char>(watch.value().bottomPrevHash[0] ^ 1); // as if another chain's
  auto down = verifier.deepen(link, watch.value(), 1);
  ASSERT_FALSE(down);
  EXPECT_EQ(down.error().code, kAnswerDoesNotCheck) << down.error().message;
}

TEST_F(VerifierTest, NotFoundFromBeforeItsWindowToPastItsEndItDidNotLand) {
  Verifier verifier(card());
  const op::Operation never = transferOf(*chain, 900, 120); // made, never sent
  auto watch = verifier.watch(link, never);
  ASSERT_TRUE(watch) << watch.error().message;
  walkDown(verifier, link, watch.value(), kInclusionPageBlocks);
  EXPECT_FALSE(watch.value().complete()) << "its window is still open";
  ASSERT_TRUE(chain->advance(600));
  sealOne(*chain, link, 1); // a block after its window closed
  auto in = verifier.advance(link, watch.value());
  ASSERT_TRUE(in) << in.error().message;
  EXPECT_FALSE(in.value());
  EXPECT_TRUE(watch.value().complete());
  EXPECT_TRUE(watch.value().missed(watch.value().items.at(0)));
}

TEST_F(VerifierTest, ABatchPartlyInABlockSaysWhichLanded) {
  Verifier verifier(card());
  const op::Operation batch =
      signedBy(*chain, op::transfers(commonOf(*chain, 120),
                                     {{chain->accounts().at(1).id, 11, 0}, {chain->accounts().at(1).id, 22, 0}}, 10'000));
  ASSERT_EQ(batch.moreRecords.size(), 1u);
  op::Operation firstOnly = batch;
  firstOnly.moreRecords.clear(); // only its first transfer reaches the chain
  ASSERT_TRUE(link.submit(firstOnly));
  auto sealed = chain->step();
  ASSERT_TRUE(sealed) << sealed.error().message;
  auto watch = verifier.watch(link, batch);
  ASSERT_TRUE(watch) << watch.error().message;
  walkDown(verifier, link, watch.value(), kInclusionPageBlocks);
  ASSERT_TRUE(chain->advance(600));
  sealOne(*chain, link, 1);
  ASSERT_TRUE(verifier.advance(link, watch.value()));
  ASSERT_EQ(watch.value().items.size(), 2u);
  EXPECT_EQ(watch.value().landed(), 1u);
  EXPECT_EQ(watch.value().items.at(0).block, sealed.value().block.index);
  EXPECT_TRUE(watch.value().missed(watch.value().items.at(1)));
  EXPECT_TRUE(watch.value().complete());
  EXPECT_EQ(recordWhat(watch.value().items.at(1).record),
            "0.000022 " + kPPTokens + " to account " + std::to_string(chain->accounts().at(1).id));
}

TEST_F(VerifierTest, ABatchTheNodePartlyRefusesIsSentRecordByRecordAndTheRestWatched) {
  Verifier verifier(card());
  const uint64_t to = chain->accounts().at(1).id;
  const uint64_t tooMuch = TestChain::Options{}.balance * 4; // more than the account holds
  const op::Operation batch =
      signedBy(*chain, op::transfers(commonOf(*chain, 120), {{to, 33, 0}, {to, tooMuch, 0}}, 10'000));
  auto said = link.send(batch);
  ASSERT_TRUE(said) << said.error().message;
  ASSERT_EQ(said.value().size(), 2u);
  EXPECT_EQ(said.value()[0], "") << "taken";
  EXPECT_NE(said.value()[1], "") << "refused, with the node's reason";
  auto watch = verifier.watch(link, batch);
  ASSERT_TRUE(watch) << watch.error().message;
  watch.value().items[1].refused = said.value()[1];
  walkDown(verifier, link, watch.value(), kInclusionPageBlocks);
  auto sealed = chain->step();
  ASSERT_TRUE(sealed) << sealed.error().message;
  ASSERT_TRUE(verifier.advance(link, watch.value()));
  EXPECT_EQ(watch.value().items[0].block, sealed.value().block.index) << "the one it took is found";
  EXPECT_FALSE(watch.value().items[1].block);
  EXPECT_FALSE(watch.value().complete()) << "the refused one is not proven absent while its window is open";
}

TEST_F(VerifierTest, WhenTheChainUnderTheTipIsNotTheOneCheckedTheWatchStartsAgain) {
  Verifier verifier(card());
  const op::Operation operation = transferOf(*chain, 300);
  auto watch = verifier.watch(link, operation);
  ASSERT_TRUE(watch) << watch.error().message;
  walkDown(verifier, link, watch.value(), kInclusionPageBlocks);
  watch.value().checkedHash[0] = static_cast<char>(watch.value().checkedHash[0] ^ 1); // as if another chain's
  ASSERT_TRUE(link.submit(operation));
  auto sealed = chain->step();
  ASSERT_TRUE(sealed) << sealed.error().message;
  auto in = verifier.advance(link, watch.value());
  ASSERT_TRUE(in) << in.error().message;
  EXPECT_EQ(watch.value().checkedTo, sealed.value().block.index) << "from the tip again";
  EXPECT_EQ(watch.value().bottom, sealed.value().block.index) << "to be walked down again";
  EXPECT_TRUE(in.value()) << "found in the tip's block, read afresh";
}

TEST_F(VerifierTest, TheChainReadCarriesItsTipsSlot) {
  Verifier verifier(card());
  sealOne(*chain, link, 1);
  auto read = verifier.chain(link);
  ASSERT_TRUE(read) << read.error().message;
  auto tip = link.block(read.value().nextBlockId - 1);
  ASSERT_TRUE(tip) << tip.error().message;
  EXPECT_GT(read.value().tipSlot, 0u);
  EXPECT_EQ(read.value().tipSlot, tip.value().block.slot);
}

TEST(SlotAt, IsTheChainsOwnFormula) {
  pp::ledger::BlockChainConfig config;
  config.genesisTime = 1'000'000;
  config.slotDuration = 7;
  config.slotsPerEpoch = 100;
  EXPECT_EQ(slotAt(config, 999'999).value(), 0u) << "before genesis: slot 0";
  EXPECT_EQ(slotAt(config, 1'000'000).value(), 0u);
  EXPECT_EQ(slotAt(config, 1'000'006).value(), 0u);
  EXPECT_EQ(slotAt(config, 1'000'007).value(), 1u) << "a slot starts at its first second";
  EXPECT_EQ(slotAt(config, 1'000'000 + 7 * 41 - 1).value(), 40u);
  EXPECT_EQ(slotAt(config, 1'000'000 + 7 * 41).value(), 41u);
  config.slotDuration = 0;
  EXPECT_FALSE(slotAt(config, 1'000'000)) << "no slot timing";
}

TEST(InclusionWatchEdges, TheWindowsFirstAndLastSlotsCountAsInIt) {
  InclusionWatch watch;
  InclusionWatch::Item item;
  item.slotFrom = 10;
  item.slotUntil = 20;
  watch.items = {item};
  watch.bottom = 5;
  watch.checkedSlot = 21;
  watch.bottomSlot = 10;
  EXPECT_FALSE(watch.belowWindow(10)) << "a block in slotMin may hold it";
  EXPECT_FALSE(watch.bottomReached());
  EXPECT_FALSE(watch.missed(watch.items[0]));
  watch.bottomSlot = 9;
  EXPECT_TRUE(watch.bottomReached()) << "slotMin - 1 is before the window";
  EXPECT_TRUE(watch.missed(watch.items[0]));
  watch.checkedSlot = 20;
  EXPECT_FALSE(watch.missed(watch.items[0])) << "a block in slotMax may still hold it";
  EXPECT_FALSE(watch.complete());
  watch.checkedSlot = 21;
  EXPECT_TRUE(watch.complete()) << "slotMax + 1 is past the window";
  watch.bottomSlot = 15;
  watch.bottom = 0;
  EXPECT_TRUE(watch.bottomReached()) << "block 0: nothing under it";
  watch.items[0].block = 7;
  EXPECT_FALSE(watch.missed(watch.items[0]));
  EXPECT_TRUE(watch.found());
}

TEST(RecordWindow, IsTheWindowTheRecordSignsAndNoneWithoutAnIdempotentId) {
  pp::ledger::Ledger::TxDefault tx;
  tx.idempotentId = 0; // the chain checks no window then (validateIdempotencyRules)
  tx.validationTsMin = 100;
  tx.validationTsMax = 200;
  pp::ledger::Ledger::Record none;
  none.type = pp::ledger::Ledger::T_DEFAULT;
  none.data = pp::ledger::utl::binaryPack(tx);
  auto open = recordWindow(none);
  ASSERT_TRUE(open) << open.error().message;
  EXPECT_EQ(open.value(), (std::pair<int64_t, int64_t>{0, std::numeric_limits<int64_t>::max()}));
  InclusionWatch watch; // so a watch never finds it missing
  InclusionWatch::Item item;
  item.slotUntil = std::numeric_limits<uint64_t>::max();
  watch.items = {item};
  watch.checkedSlot = 1'000'000;
  EXPECT_FALSE(watch.missed(watch.items[0]));

  tx.idempotentId = 7;
  tx.validationTsMin = 100;
  tx.validationTsMax = 200;
  pp::ledger::Ledger::Record record;
  record.type = pp::ledger::Ledger::T_DEFAULT;
  record.data = pp::ledger::utl::binaryPack(tx);
  auto window = recordWindow(record);
  ASSERT_TRUE(window) << window.error().message;
  EXPECT_EQ(window.value(), (std::pair<int64_t, int64_t>{100, 200}));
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

namespace {

/** The rows of `read` at block `height`. */
std::vector<ActivityRow> rowsAt(const ActivityRead &read, uint64_t height) {
  std::vector<ActivityRow> out;
  for (const auto &row : read.rows) {
    if (row.height == height) {
      out.push_back(row);
    }
  }
  return out;
}

/** Walk `read` until nothing listed waits; the calls it took. */
size_t settle(Verifier &verifier, ChainLink &link, ActivityRead &read, uint64_t pageBlocks = kInclusionPageBlocks) {
  size_t calls = 0;
  for (;;) {
    auto walked = verifier.walk(link, read, pageBlocks);
    EXPECT_TRUE(walked) << (walked ? "" : walked.error().message);
    ++calls;
    if (!walked || walked.value()) {
      return calls;
    }
  }
}

/** The account's activity, read and checked. */
ActivityRead activityOf(Verifier &verifier, ChainLink &link, uint64_t id, uint64_t pageBlocks = kActivityPageBlocks) {
  auto read = verifier.activity(link, id, pageBlocks);
  EXPECT_TRUE(read) << (read ? "" : read.error().message);
  if (!read) {
    return {};
  }
  settle(verifier, link, read.value());
  return read.value();
}

/** A node built before TX_TO_ACCOUNT version 3: it refuses a request of that version, as such a node does. */
class RefusesVersion3 : public pp::ledger::ILedgerTransport {
public:
  explicit RefusesVersion3(std::unique_ptr<pp::ledger::ILedgerTransport> inner) : inner_(std::move(inner)) {}
  Roe<std::string> roundTrip(const std::string &body, std::chrono::milliseconds timeout) override {
    using pp::ledger::Client;
    auto request = pp::ledger::utl::binaryUnpack<Client::Request>(body);
    if (request && request.value().type == Client::T_REQ_TX_TO_ACCOUNT) {
      auto asked = pp::ledger::utl::binaryUnpack<Client::TransfersToRequest>(request.value().payload);
      if (asked && asked.value().version >= 3) {
        Client::Response refusal;
        refusal.errorCode = 100; // not a code the client names: it reaches the caller as E_SERVER_ERROR
        refusal.payload = "Transfers to an account: a request of version 3, update needed";
        return pp::ledger::utl::binaryPack(refusal);
      }
    }
    return inner_->roundTrip(body, timeout);
  }

private:
  std::unique_ptr<pp::ledger::ILedgerTransport> inner_;
};

/** A node whose TX_TO_ACCOUNT replies `rewrite` changes before they reach the wallet: what a node may send, tried. */
class RewritesListing : public pp::ledger::ILedgerTransport {
public:
  using Rewrite = std::function<void(const pp::ledger::Client::TransfersToRequest &,
                                     pp::ledger::Client::TransfersToResponse &)>;
  RewritesListing(std::unique_ptr<pp::ledger::ILedgerTransport> inner, Rewrite rewrite)
      : inner_(std::move(inner)), rewrite_(std::move(rewrite)) {}
  Roe<std::string> roundTrip(const std::string &body, std::chrono::milliseconds timeout) override {
    using pp::ledger::Client;
    auto answer = inner_->roundTrip(body, timeout);
    auto request = pp::ledger::utl::binaryUnpack<Client::Request>(body);
    if (!answer || !request || request.value().type != Client::T_REQ_TX_TO_ACCOUNT) {
      return answer;
    }
    auto asked = pp::ledger::utl::binaryUnpack<Client::TransfersToRequest>(request.value().payload);
    auto response = pp::ledger::utl::binaryUnpack<Client::Response>(answer.value());
    if (!asked || !response || response.value().errorCode != 0) {
      return answer;
    }
    auto listing = pp::ledger::utl::binaryUnpack<Client::TransfersToResponse>(response.value().payload);
    if (!listing) {
      return answer;
    }
    rewrite_(asked.value(), listing.value());
    response.value().payload = pp::ledger::utl::binaryPack(listing.value());
    return pp::ledger::utl::binaryPack(response.value());
  }

private:
  std::unique_ptr<pp::ledger::ILedgerTransport> inner_;
  Rewrite rewrite_;
};

} // namespace

TEST_F(VerifierTest, ActivityListsTransfersBothWaysEachCheckedInItsBlockNewestFirst) {
  Verifier verifier(card());
  const uint64_t payer = chain->accounts().at(0).id;
  const uint64_t payee = chain->accounts().at(1).id;
  const auto first = sealOne(*chain, link, 11);
  const auto second = sealOne(*chain, link, 12);

  auto listed = verifier.activity(link, payer);
  ASSERT_TRUE(listed) << listed.error().message;
  EXPECT_TRUE(listed.value().rows.empty()) << "listed, not checked yet";
  EXPECT_TRUE(listed.value().waiting());
  const ActivityRead paid = activityOf(verifier, link, payer);
  EXPECT_TRUE(paid.both);
  EXPECT_TRUE(paid.done()) << "a short chain is one stretch";
  EXPECT_FALSE(paid.waiting());
  auto out = rowsAt(paid, second.block.index);
  ASSERT_EQ(out.size(), 1u);
  EXPECT_FALSE(out[0].incoming);
  EXPECT_EQ(out[0].counterpart, payee);
  EXPECT_EQ(out[0].amount, 12u);
  EXPECT_EQ(out[0].fee, 10'000u);
  EXPECT_EQ(out[0].time, second.block.timestamp);
  EXPECT_FALSE(out[0].final) << "an hour's finality bound has not passed";
  ASSERT_EQ(rowsAt(paid, first.block.index).size(), 1u);
  EXPECT_TRUE(std::is_sorted(paid.rows.begin(), paid.rows.end(),
                             [](const auto &a, const auto &b) { return a.height > b.height; }))
      << "newest first";
  for (const auto &node : paid.blocks) {
    EXPECT_TRUE(node.block.committee.empty() && node.block.producerSignatures.empty()) << "unhashed parts dropped";
    if (rowsAt(paid, node.block.index).empty()) {
      EXPECT_TRUE(node.block.records.empty()) << "records kept only where rows are";
    } else {
      EXPECT_FALSE(node.block.records.empty());
    }
  }

  const ActivityRead received = activityOf(verifier, link, payee);
  auto in = rowsAt(received, first.block.index);
  ASSERT_EQ(in.size(), 1u);
  EXPECT_TRUE(in[0].incoming);
  EXPECT_EQ(in[0].counterpart, payer);
  EXPECT_EQ(in[0].amount, 11u);
  // The account was opened and funded by a transfer to it: the oldest row.
  ASSERT_FALSE(received.rows.empty());
  EXPECT_TRUE(received.rows.back().incoming);
  EXPECT_EQ(received.rows.back().type, pp::ledger::Ledger::T_NEW_USER);
}

TEST_F(VerifierTest, ActivityWalksItsBlocksAPageACallAndOtherReadsGoBetween) {
  Verifier verifier(card());
  const uint64_t payee = chain->accounts().at(1).id;
  for (uint64_t i = 1; i <= 4; ++i) {
    sealOne(*chain, link, i);
  }
  auto read = verifier.activity(link, payee);
  ASSERT_TRUE(read) << read.error().message;
  const uint64_t oldest = read.value().pendingTo.front().height; // the transfer that opened it, near block 0
  ASSERT_GT(read.value().tipHeight - oldest, 2u);
  auto step = verifier.walk(link, read.value(), 1);
  ASSERT_TRUE(step) << step.error().message;
  EXPECT_FALSE(step.value()) << "one block a call: not there yet";
  EXPECT_TRUE(read.value().rows.empty());
  EXPECT_TRUE(verifier.tip(link)) << "another read between pages";
  const size_t calls = settle(verifier, link, read.value(), 1);
  EXPECT_EQ(calls + 1, static_cast<size_t>(read.value().tipHeight - oldest)) << "a block a call, down to the oldest";
  EXPECT_EQ(read.value().rows.size(), activityOf(verifier, link, payee).rows.size());
  EXPECT_TRUE(verifier.older(link, read.value())) << "nothing older: no error";
}

TEST_F(VerifierTest, ActivityShowsOlderStretchByStretchUnderTheSameTip) {
  Verifier verifier(card());
  const uint64_t payer = chain->accounts().at(0).id;
  std::vector<uint64_t> heights;
  for (uint64_t i = 1; i <= 4; ++i) {
    heights.push_back(sealOne(*chain, link, i).block.index);
  }
  const ActivityRead whole = activityOf(verifier, link, payer);

  auto read = verifier.activity(link, payer, 1);
  ASSERT_TRUE(read) << read.error().message;
  settle(verifier, link, read.value());
  EXPECT_FALSE(read.value().done());
  ASSERT_EQ(read.value().rows.size(), 1u) << "the newest block's alone";
  EXPECT_EQ(read.value().rows[0].height, heights.back());
  const uint64_t tip = read.value().tipHeight;
  sealOne(*chain, link, 5); // above the tip read under: not taken by the walk down
  auto again = verifier.activity(link, payer, 1);
  ASSERT_TRUE(again) << again.error().message;
  EXPECT_FALSE(verifier.older(link, again.value())) << "older waits until what is listed is checked";
  while (!read.value().done()) {
    auto down = verifier.older(link, read.value());
    ASSERT_TRUE(down) << down.error().message;
    settle(verifier, link, read.value());
  }
  EXPECT_EQ(read.value().tipHeight, tip);
  ASSERT_EQ(read.value().rows.size(), whole.rows.size());
  for (size_t i = 0; i < read.value().rows.size(); ++i) {
    EXPECT_EQ(read.value().rows[i].height, whole.rows[i].height);
    EXPECT_EQ(read.value().rows[i].index, whole.rows[i].index);
    EXPECT_EQ(read.value().rows[i].amount, whole.rows[i].amount);
  }
  EXPECT_TRUE(verifier.older(link, read.value())) << "nothing older: no error";
}

TEST_F(VerifierTest, ActivityBlocksThatDoNotLinkToTheRunAreRefused) {
  Verifier verifier(card());
  const uint64_t payer = chain->accounts().at(0).id;
  sealOne(*chain, link, 1);
  sealOne(*chain, link, 2);
  auto read = verifier.activity(link, payer, 1);
  ASSERT_TRUE(read) << read.error().message;
  settle(verifier, link, read.value());
  ASSERT_FALSE(read.value().done());
  ASSERT_TRUE(verifier.older(link, read.value()));
  ASSERT_TRUE(read.value().waiting());
  auto &bottom = read.value().blocks.back().block.previousHash;
  bottom[0] = static_cast<char>(bottom[0] ^ 1); // as if another chain's
  auto down = verifier.walk(link, read.value());
  ASSERT_FALSE(down);
  EXPECT_EQ(down.error().code, kAnswerDoesNotCheck) << down.error().message;
}

TEST_F(VerifierTest, ActivityRowsInBlocksFinalUnderTheTipSaySo) {
  Verifier verifier(card());
  const uint64_t payer = chain->accounts().at(0).id;
  const auto early = sealOne(*chain, link, 1);
  ASSERT_TRUE(chain->advance(3700)); // past the hour's finality bound
  const auto late = sealOne(*chain, link, 2);
  const ActivityRead read = activityOf(verifier, link, payer);
  auto old = rowsAt(read, early.block.index);
  auto recent = rowsAt(read, late.block.index);
  ASSERT_EQ(old.size(), 1u);
  ASSERT_EQ(recent.size(), 1u);
  EXPECT_TRUE(old[0].final);
  EXPECT_FALSE(recent[0].final);
}

TEST_F(VerifierTest, ANodeThatRefusesVersion3IsReadForTransfersToTheAccountOnly) {
  Verifier verifier(card());
  const uint64_t payer = chain->accounts().at(0).id;
  const uint64_t payee = chain->accounts().at(1).id;
  const auto sealed = sealOne(*chain, link, 7);
  ChainLink older;
  older.connect(std::make_unique<RefusesVersion3>(chain->transport()), "an older node");

  const ActivityRead received = activityOf(verifier, older, payee);
  EXPECT_FALSE(received.both);
  auto in = rowsAt(received, sealed.block.index);
  ASSERT_EQ(in.size(), 1u);
  EXPECT_TRUE(in[0].incoming);

  const ActivityRead paid = activityOf(verifier, older, payer);
  EXPECT_FALSE(paid.both);
  EXPECT_TRUE(rowsAt(paid, sealed.block.index).empty()) << "what it paid is not listed by such a node";
}

TEST_F(VerifierTest, ActivityKeepsOnlyRowsInTheBlocksAReplySaysItRead) {
  Verifier verifier(card());
  const uint64_t payee = chain->accounts().at(1).id;
  for (uint64_t i = 1; i <= 3; ++i) {
    sealOne(*chain, link, i);
  }
  const ActivityRead honest = activityOf(verifier, link, payee);
  // One block a reply, each with a made-up row just past it: dropped, and its block is listed by the next reply.
  ChainLink slow;
  slow.connect(std::make_unique<RewritesListing>(
                   chain->transport(),
                   [](const auto &asked, auto &reply) {
                     reply.nextHeight = asked.fromHeight + 1;
                     pp::ledger::Client::TransferTo made;
                     made.height = asked.fromHeight + 1;
                     made.amount = 999'999;
                     made.finalAt = 1;
                     reply.transfers.push_back(made);
                   }),
               "a node a block at a time");
  const ActivityRead read = activityOf(verifier, slow, payee);
  ASSERT_EQ(read.rows.size(), honest.rows.size());
  for (size_t i = 0; i < read.rows.size(); ++i) {
    EXPECT_EQ(read.rows[i].height, honest.rows[i].height);
    EXPECT_EQ(read.rows[i].amount, honest.rows[i].amount);
  }
}

TEST_F(VerifierTest, ActivityTakesAReplyThatSaysItReadToTheEndAsTheStretchListed) {
  Verifier verifier(card());
  const uint64_t payee = chain->accounts().at(1).id;
  sealOne(*chain, link, 1);
  const ActivityRead honest = activityOf(verifier, link, payee);
  ChainLink far;
  far.connect(std::make_unique<RewritesListing>(chain->transport(),
                                                [](const auto &, auto &reply) {
                                                  reply.nextHeight = std::numeric_limits<uint64_t>::max();
                                                }),
              "a node that says it read every block");
  const ActivityRead read = activityOf(verifier, far, payee);
  EXPECT_TRUE(read.done());
  EXPECT_EQ(read.rows.size(), honest.rows.size()) << "what it listed is checked; what it left out is its choice";
}

TEST_F(VerifierTest, AListingFullerThanAStretchHoldsIsListedAgainSmallerAndItsFirstFalseRowEndsTheRead) {
  Verifier verifier(card());
  const uint64_t payee = chain->accounts().at(1).id;
  sealOne(*chain, link, 1);
  size_t asks = 0;
  ChainLink full;
  full.connect(std::make_unique<RewritesListing>(
                   chain->transport(),
                   [&asks](const auto &asked, auto &reply) {
                     ++asks;
                     pp::ledger::Client::TransferTo made;
                     made.height = asked.fromHeight;
                     made.finalAt = 1;
                     // More than a stretch holds, and more than a block of the default size could: each a place of
                     // its own in the block (a repeated one is taken once).
                     reply.transfers.clear();
                     for (uint64_t i = 0; i <= 10'240; ++i) {
                       made.index = i;
                       reply.transfers.push_back(made);
                     }
                   }),
               "a node that fills every reply");
  auto read = verifier.activity(full, payee);
  // One block is one reply, bounded by the wire: no count of the wallet's own there (a chain may set no record limit).
  ASSERT_TRUE(read) << read.error().message;
  EXPECT_EQ(read.value().stretchBlocks, 1u);
  EXPECT_GT(asks, 1u) << "listed again at half the size first";
  EXPECT_LE(asks, 12u) << "halved down to one block: about log2 of a stretch";
  EXPECT_EQ(read.value().pendingTo.size(), 10'241u);
  // Its rows are checked lowest first: the first that is not in the block ends the read, a step or two in.
  size_t calls = 0;
  pp::Roe<bool> walked = false;
  do {
    walked = verifier.walk(full, read.value());
    ++calls;
  } while (walked && !walked.value() && calls < 100);
  ASSERT_FALSE(walked);
  EXPECT_EQ(walked.error().code, kAnswerDoesNotCheck) << walked.error().message;
  EXPECT_LE(calls, 3u);
  EXPECT_TRUE(read.value().rows.empty() || read.value().rows.size() < kActivityChecksPerStep);
}

TEST_F(VerifierTest, ABlockWithMoreTransfersThanAStretchHoldsStillReadsAndTheStretchGrowsBack) {
  Verifier verifier(card());
  const uint64_t payee = chain->accounts().at(1).id;
  sealOne(*chain, link, 1);
  const size_t many = kActivityMaxRows + 1;
  for (size_t i = 0; i < many; ++i) {
    ASSERT_TRUE(link.submit(transferOf(*chain, 100 + i))) << i;
  }
  auto busy = chain->step();
  ASSERT_TRUE(busy) << busy.error().message;
  auto read = verifier.activity(link, payee);
  ASSERT_TRUE(read) << read.error().message;
  EXPECT_EQ(read.value().stretchBlocks, 1u) << "halved down to the busy block alone";
  const size_t calls = settle(verifier, link, read.value());
  EXPECT_GE(calls, (many + kActivityChecksPerStep - 1) / kActivityChecksPerStep) << "a bounded batch of checks a step";
  EXPECT_EQ(rowsAt(read.value(), busy.value().block.index).size(), many) << "a block lists as many as it holds";
  ASSERT_FALSE(read.value().done());
  ASSERT_TRUE(verifier.older(link, read.value()));
  EXPECT_GT(read.value().stretchBlocks, 1u) << "a quiet stretch after it: twice the size again";
}

TEST_F(VerifierTest, ATransferListedManyTimesIsTakenAndCheckedOnce) {
  Verifier verifier(card());
  const uint64_t payee = chain->accounts().at(1).id;
  sealOne(*chain, link, 1);
  const ActivityRead honest = activityOf(verifier, link, payee);
  ChainLink repeats;
  repeats.connect(std::make_unique<RewritesListing>(chain->transport(),
                                                    [](const auto &, auto &reply) {
                                                      if (!reply.transfers.empty()) {
                                                        // A copy: assign may free the storage the row is in.
                                                        const auto row = reply.transfers.front();
                                                        reply.transfers.assign(10'000, row);
                                                      }
                                                    }),
                  "a node that repeats a row");
  auto read = verifier.activity(repeats, payee);
  ASSERT_TRUE(read) << read.error().message;
  EXPECT_EQ(read.value().pendingTo.size(), 1u) << "taken once";
  EXPECT_EQ(read.value().stretchBlocks, kActivityPageBlocks) << "repeats count once: the stretch is not halved";
  EXPECT_EQ(settle(verifier, repeats, read.value()), 1u) << "one page, one check";
  ASSERT_EQ(read.value().rows.size(), 1u);
  EXPECT_EQ(read.value().rows[0].height, honest.rows.back().height) << "the oldest row, the one the node repeated";
}
