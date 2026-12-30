// The wallet's records: the network card it pins, the accounts it follows, the pay requests it paid.
#include "net/WalletBook.h"
#include "core/tests/TempDir.h"

#include "ledger/common/Utilities.h"

#include <gtest/gtest.h>

using namespace apps;
using namespace apps::wallet;

namespace {

pp::ledger::NetworkCard card() {
  pp::ledger::NetworkCard c;
  c.networkId = "pp-main";
  c.genesisHash = std::string(32, '\x5a');
  c.nodes = {"/dns4/relay1.example/udp/8519/adp/2/p2p/QmA", "/ip4/10.0.0.2/udp/8519/adp/2/p2p/QmB"};
  c.notes = "published by the operators";
  return c;
}

} // namespace

TEST(WalletBookTest, ACardReadsThroughTheLibraryAndItsHashReadsInGroups) {
  // The card's format is pp-ledger's, tested there; the app keeps its message and the hash as people compare it.
  auto back = readNetworkCard(card().toJson());
  ASSERT_TRUE(back) << back.error().message;
  EXPECT_EQ(back.value(), card());
  auto refused = readNetworkCard("{\"format\": \"pp-ledger-operation\"}");
  ASSERT_FALSE(refused);
  EXPECT_FALSE(refused.error().message.empty());
  EXPECT_EQ(hashForPeople(std::string(4, '\x5a') + std::string(4, '\x01')), "5a5a5a5a 01010101");
}

TEST(WalletBookTest, TheVaultKeepsTheCardAndTheAccounts) {
  test::TempDir dir;
  Vault vault(dir / "vault", KdfLimits::minimum());
  ASSERT_TRUE(vault.create("a long enough passphrase"));
  ASSERT_TRUE(vault.unlock("a long enough passphrase"));
  auto empty = WalletBook::load(vault);
  ASSERT_TRUE(empty) << empty.error().message;
  EXPECT_FALSE(empty.value().card);
  WalletBook book;
  book.card = card();
  book.accounts = {{(1ULL << 30) + 7, "savings"}, {(1ULL << 30) + 9, "", std::string(64, 'a')}};
  ASSERT_TRUE(book.save(vault));
  auto back = WalletBook::load(vault);
  ASSERT_TRUE(back) << back.error().message;
  EXPECT_EQ(back.value().card, book.card);
  EXPECT_EQ(back.value().accounts, book.accounts);
  EXPECT_EQ(back.value().accounts[0].accepted, "");
  EXPECT_EQ(back.value().accounts[1].accepted, std::string(64, 'a'));
}

TEST(WalletBookTest, TheVaultKeepsEachNetworksAccountOrder) {
  test::TempDir dir;
  Vault vault(dir / "vault", KdfLimits::minimum());
  ASSERT_TRUE(vault.create("a long enough passphrase"));
  ASSERT_TRUE(vault.unlock("a long enough passphrase"));
  WalletBook book;
  book.accountSort = {{"net-a", "name-desc"}, {"net-b", "name-asc"}};
  ASSERT_TRUE(book.save(vault));
  auto back = WalletBook::load(vault);
  ASSERT_TRUE(back) << back.error().message;
  EXPECT_EQ(back.value().accountSort, book.accountSort);
}

TEST(WalletBookTest, AnAccountFromBeforeTheCheckHasAcceptedNothing) {
  // WL015: only "I chose this" stores a shape; a book written before the check has none, so its accounts are asked
  // about like any other.
  test::TempDir dir;
  Vault vault(dir / "vault", KdfLimits::minimum());
  ASSERT_TRUE(vault.create("a long enough passphrase"));
  ASSERT_TRUE(vault.unlock("a long enough passphrase"));
  ASSERT_TRUE(vault.writeFile(WalletBook::kFileName, R"({"accounts":[{"id":1073741831,"label":"before"}]})"));
  auto back = WalletBook::load(vault);
  ASSERT_TRUE(back) << back.error().message;
  ASSERT_EQ(back.value().accounts.size(), 1u);
  EXPECT_EQ(back.value().accounts[0].accepted, "");
}

TEST(WalletBookTest, ANodeIsAddedOnlyForTheCardItWasCheckedAgainst) {
  const pp::ledger::NetworkCard pinned = card();
  const std::string mine = "/ip4/10.0.0.9/udp/8519/adp/2/p2p/QmMine";
  auto added = withAddedNode(pinned, {}, mine, pinned);
  ASSERT_TRUE(added) << added.error().message;
  EXPECT_EQ(added.value(), std::vector<std::string>{mine});
  // Named already, by the card or as added: unchanged.
  EXPECT_EQ(withAddedNode(pinned, added.value(), mine, pinned).value(), added.value());
  EXPECT_TRUE(withAddedNode(pinned, {}, pinned.nodes.front(), pinned).value().empty());

  // Checked against another card (another chain, or another network): not kept for this one.
  pp::ledger::NetworkCard otherChain = pinned;
  otherChain.genesisHash[0] = static_cast<char>(otherChain.genesisHash[0] ^ 1);
  EXPECT_FALSE(withAddedNode(pinned, {}, mine, otherChain));
  pp::ledger::NetworkCard otherNetwork = pinned;
  otherNetwork.networkId = "pp-test";
  EXPECT_FALSE(withAddedNode(pinned, {}, mine, otherNetwork));
  // The same network and block 0 with other nodes or notes is the same card for this.
  pp::ledger::NetworkCard renoted = pinned;
  renoted.notes = "a newer copy";
  renoted.nodes.pop_back();
  EXPECT_TRUE(withAddedNode(pinned, {}, mine, renoted));
}

namespace {

using Status = PaidRequest::Status;

/** An attempt as built: sent at `sentAt`, its window ending an hour later. */
PaidRequest attempt(uint64_t payTo, const std::string &reference, uint64_t idempotentId, int64_t sentAt) {
  PaidRequest p;
  p.network = "pp-main";
  p.payTo = payTo;
  p.reference = reference;
  p.from = (1ULL << 30) + 7;
  p.amount = 7;
  p.fee = 1;
  p.sentAt = sentAt;
  p.idempotentId = idempotentId;
  p.validUntil = sentAt + 3600;
  return p;
}

} // namespace

TEST(WalletBookTest, APaidRequestIsKeptAndFoundByItsNetworkPayeeAndReference) {
  test::TempDir dir;
  Vault vault(dir / "vault", KdfLimits::minimum());
  ASSERT_TRUE(vault.create("a long enough passphrase"));
  ASSERT_TRUE(vault.unlock("a long enough passphrase"));
  WalletBook book;
  book.card = card();
  PaidRequest first = attempt(2, "pp-pay/1:abc", 41, 1798000000);
  first.status = Status::InBlock;
  first.block = 120;
  PaidRequest refused = attempt(3, "pp-pay/1:other", 43, 1798000100);
  refused.status = Status::Refused;
  PaidRequest gone = attempt(4, "pp-pay/1:gone", 44, 1798000200);
  gone.status = Status::NeverLanded;
  const PaidRequest again = attempt(2, "pp-pay/1:abc", 42, 1798000600);
  book.paid = {first, refused, gone, again};
  ASSERT_TRUE(book.save(vault));
  auto back = WalletBook::load(vault);
  ASSERT_TRUE(back) << back.error().message;
  EXPECT_EQ(back.value().paid, book.paid) << "kept in the vault, in order, each with its status";

  const auto found = back.value().paidFor("pp-main", 2, "pp-pay/1:abc");
  ASSERT_TRUE(found);
  EXPECT_EQ(*found, again) << "the latest payment for the request";
  EXPECT_FALSE(back.value().paidFor("pp-test", 2, "pp-pay/1:abc")) << "another network's request is another";
  EXPECT_FALSE(back.value().paidFor("pp-main", 5, "pp-pay/1:abc")) << "another payee's request is another";
  EXPECT_FALSE(back.value().paidFor("pp-main", 2, "pp-pay/1:abd")) << "another reference is another request";

  WalletBook marked = back.value();
  EXPECT_TRUE(marked.inBlock(42, 130));
  EXPECT_EQ(marked.paidFor("pp-main", 2, "pp-pay/1:abc")->status, Status::InBlock);
  EXPECT_EQ(marked.paidFor("pp-main", 2, "pp-pay/1:abc")->block, 130u);
  EXPECT_FALSE(marked.inBlock(99, 130)) << "no payment has that id";
}

TEST(WalletBookTest, ADamagedPaidListIsRefusedNotDroppedAndAnUnknownStatusReadsAsSent) {
  test::TempDir dir;
  Vault vault(dir / "vault", KdfLimits::minimum());
  ASSERT_TRUE(vault.create("a long enough passphrase"));
  ASSERT_TRUE(vault.unlock("a long enough passphrase"));
  ASSERT_TRUE(vault.writeFile(WalletBook::kFileName, R"({"accounts":[],"paid":[{"payTo":2,"network":"pp-main"}]})"));
  auto back = WalletBook::load(vault);
  ASSERT_FALSE(back) << "an entry without its reference";
  EXPECT_NE(back.error().message.find("paid requests"), std::string::npos) << back.error().message;

  ASSERT_TRUE(vault.writeFile(WalletBook::kFileName,
                              R"({"accounts":[],"paid":[{"payTo":2,"network":"pp-main","reference":"r",)"
                              R"("status":"maybe"}]})"));
  auto unknown = WalletBook::load(vault);
  ASSERT_TRUE(unknown) << "a status this wallet does not know (a newer wallet's) keeps the book: "
                       << unknown.error().message;
  ASSERT_EQ(unknown.value().paid.size(), 1u);
  EXPECT_EQ(unknown.value().paid[0].status, Status::Sent) << "read as sent: it may have paid, so it still warns";
}

TEST(WalletBookTest, AnAttemptIsKeptBeforeItIsSentSoAWalletStoppedBetweenReadsItAsMaybeSent) {
  test::TempDir dir;
  Vault vault(dir / "vault", KdfLimits::minimum());
  ASSERT_TRUE(vault.create("a long enough passphrase"));
  ASSERT_TRUE(vault.unlock("a long enough passphrase"));
  WalletBook book;
  EXPECT_FALSE(book.sending(attempt(2, "pp-pay/1:abc", 41, 1798000000))) << "none before it";
  ASSERT_TRUE(book.save(vault));
  // The wallet stops here, between keeping the attempt and the send call: read back, it may have been sent.
  auto back = WalletBook::load(vault);
  ASSERT_TRUE(back) << back.error().message;
  const auto kept = back.value().paidFor("pp-main", 2, "pp-pay/1:abc");
  ASSERT_TRUE(kept);
  EXPECT_EQ(kept->status, Status::Sent);
  EXPECT_TRUE(kept->counts()) << "it may have been sent: a new paste is warned";
  const std::string note = paidBeforeNote(*kept, kept->sentAt);
  EXPECT_NE(note.find("may not have been paid"), std::string::npos) << note;
}

TEST(WalletBookTest, ARetryUpdatesItsAttemptAndOnlyANeverLeftOrNeverLandedOneStopsCounting) {
  WalletBook book;
  // A node refuses it: its word only, the entry stays and counts.
  EXPECT_FALSE(book.sending(attempt(2, "pp-pay/1:abc", 41, 1798000000)));
  EXPECT_TRUE(book.refused(41));
  ASSERT_EQ(book.paid.size(), 1u);
  EXPECT_EQ(book.paid[0].status, Status::Refused);
  EXPECT_TRUE(book.paid[0].counts());

  // Sent again (the same idempotent id): the same entry, sent again; then the send call sent nothing, and the entry
  // stands as it did before this attempt.
  const auto before = book.sending(attempt(2, "pp-pay/1:abc", 41, 1798000300));
  ASSERT_TRUE(before);
  EXPECT_EQ(before->status, Status::Refused);
  ASSERT_EQ(book.paid.size(), 1u) << "a retry is the same entry";
  EXPECT_EQ(book.paid[0].status, Status::Sent);
  EXPECT_EQ(book.paid[0].sentAt, 1798000300);
  book.neverLeft(41, before);
  ASSERT_EQ(book.paid.size(), 1u);
  EXPECT_EQ(book.paid[0], *before) << "the refused attempt may still land";

  // A first attempt whose send call sent nothing is gone: it never left the wallet.
  const auto none = book.sending(attempt(3, "pp-pay/1:other", 42, 1798000400));
  book.neverLeft(42, none);
  EXPECT_FALSE(book.paidFor("pp-main", 3, "pp-pay/1:other")) << "pasted again, it is paid as the first time";

  // Its window passed with it in no block: shown, but no longer paid.
  EXPECT_TRUE(book.neverLanded(41));
  const auto gone = book.paidFor("pp-main", 2, "pp-pay/1:abc");
  ASSERT_TRUE(gone);
  EXPECT_EQ(gone->status, Status::NeverLanded);
  EXPECT_FALSE(gone->counts());

  // A later attempt in a block counts, and is the one found, even under a later one that never landed.
  EXPECT_FALSE(book.sending(attempt(2, "pp-pay/1:abc", 43, 1798000500)));
  EXPECT_TRUE(book.inBlock(43, 140));
  EXPECT_FALSE(book.sending(attempt(2, "pp-pay/1:abc", 44, 1798000600)));
  EXPECT_TRUE(book.neverLanded(44));
  const auto paid = book.paidFor("pp-main", 2, "pp-pay/1:abc");
  ASSERT_TRUE(paid);
  EXPECT_EQ(paid->idempotentId, 43u) << "the latest that counts, before the latest";
  EXPECT_TRUE(book.refused(43));
  EXPECT_TRUE(book.neverLanded(43));
  EXPECT_EQ(book.paidFor("pp-main", 2, "pp-pay/1:abc")->status, Status::InBlock) << "a checked block outranks a later word";
  EXPECT_EQ(book.paidFor("pp-main", 2, "pp-pay/1:abc")->block, 140u);
  EXPECT_FALSE(book.refused(99)) << "no payment has that id";
  EXPECT_FALSE(book.neverLanded(99)) << "no payment has that id";
}

TEST(WalletBookTest, TheNoteSaysOnlyWhatTheWalletKnowsOfTheAttempt) {
  PaidRequest p = attempt(2, "pp-pay/1:abc", 41, 1798000000);
  const int64_t during = p.validUntil - 60;
  const int64_t after = p.validUntil + 60;
  const std::string end = pp::ledger::utl::formatTimestampLocal(p.validUntil);
  const std::string sent = paidBeforeNote(p, during);
  EXPECT_EQ(sent.find("You paid"), std::string::npos) << sent;
  EXPECT_NE(sent.find("not seen in a block"), std::string::npos) << sent;
  EXPECT_NE(sent.find("may not have been paid"), std::string::npos) << sent;
  EXPECT_NE(sent.find("check the account"), std::string::npos) << sent;
  const std::string sentEnded = paidBeforeNote(p, after);
  EXPECT_NE(sentEnded.find("its window ended on " + end), std::string::npos) << sentEnded;
  EXPECT_NE(sentEnded.find("Check the account"), std::string::npos) << sentEnded;

  p.status = Status::Refused;
  const std::string refused = paidBeforeNote(p, during);
  EXPECT_EQ(refused.find("You paid"), std::string::npos) << refused;
  EXPECT_NE(refused.find("A node refused it"), std::string::npos) << refused;
  EXPECT_NE(refused.find("can still land until " + end), std::string::npos) << refused;
  const std::string refusedEnded = paidBeforeNote(p, after);
  EXPECT_EQ(refusedEnded.find("can still land"), std::string::npos) << refusedEnded;
  EXPECT_NE(refusedEnded.find("its window ended on " + end), std::string::npos) << refusedEnded;

  p.status = Status::InBlock;
  p.block = 120;
  const std::string seen = paidBeforeNote(p, after);
  EXPECT_EQ(seen.find("You paid this request on "), 0u) << seen;
  EXPECT_NE(seen.find("in block 120"), std::string::npos) << seen;
  p.block = 0;
  const std::string seenSomewhere = paidBeforeNote(p, after);
  EXPECT_NE(seenSomewhere.find("in a block"), std::string::npos) << seenSomewhere;
  EXPECT_EQ(seenSomewhere.find("block 0"), std::string::npos) << seenSomewhere;

  p.status = Status::NeverLanded;
  const std::string gone = paidBeforeNote(p, after);
  EXPECT_EQ(gone.find("You paid"), std::string::npos) << gone;
  EXPECT_NE(gone.find("never landed"), std::string::npos) << gone;
  EXPECT_NE(gone.find("it was not paid"), std::string::npos) << gone;
}
