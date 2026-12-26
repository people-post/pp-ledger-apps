// The wallet's records: the network card it pins, the accounts it follows, the pay requests it paid.
#include "net/WalletBook.h"
#include "core/tests/TempDir.h"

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
  book.accounts = {{(1ULL << 30) + 7, "savings"}, {(1ULL << 30) + 9, ""}};
  ASSERT_TRUE(book.save(vault));
  auto back = WalletBook::load(vault);
  ASSERT_TRUE(back) << back.error().message;
  EXPECT_EQ(back.value().card, book.card);
  EXPECT_EQ(back.value().accounts, book.accounts);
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

TEST(WalletBookTest, APaidRequestIsKeptAndFoundByItsNetworkPayeeAndReference) {
  test::TempDir dir;
  Vault vault(dir / "vault", KdfLimits::minimum());
  ASSERT_TRUE(vault.create("a long enough passphrase"));
  ASSERT_TRUE(vault.unlock("a long enough passphrase"));
  WalletBook book;
  book.card = card();
  const PaidRequest first{"pp-main", 2, "pp-pay/1:abc", (1ULL << 30) + 7, 7, 1, 1798000000, 41, true};
  const PaidRequest again{"pp-main", 2, "pp-pay/1:abc", (1ULL << 30) + 7, 7, 1, 1798000600, 42, false};
  book.paid = {first, {"pp-main", 3, "pp-pay/1:other", (1ULL << 30) + 7, 9, 1, 1798000100, 43, false}, again};
  ASSERT_TRUE(book.save(vault));
  auto back = WalletBook::load(vault);
  ASSERT_TRUE(back) << back.error().message;
  EXPECT_EQ(back.value().paid, book.paid) << "kept in the vault, in order";

  const auto found = back.value().paidFor("pp-main", 2, "pp-pay/1:abc");
  ASSERT_TRUE(found);
  EXPECT_EQ(*found, again) << "the latest payment for the request";
  EXPECT_FALSE(back.value().paidFor("pp-test", 2, "pp-pay/1:abc")) << "another network's request is another";
  EXPECT_FALSE(back.value().paidFor("pp-main", 4, "pp-pay/1:abc")) << "another payee's request is another";
  EXPECT_FALSE(back.value().paidFor("pp-main", 2, "pp-pay/1:abd")) << "another reference is another request";

  WalletBook marked = back.value();
  EXPECT_TRUE(marked.markInBlock(42));
  EXPECT_TRUE(marked.paidFor("pp-main", 2, "pp-pay/1:abc")->inBlock);
  EXPECT_FALSE(marked.markInBlock(99)) << "no payment has that id";
}

TEST(WalletBookTest, ADamagedPaidListIsRefusedNotDropped) {
  test::TempDir dir;
  Vault vault(dir / "vault", KdfLimits::minimum());
  ASSERT_TRUE(vault.create("a long enough passphrase"));
  ASSERT_TRUE(vault.unlock("a long enough passphrase"));
  ASSERT_TRUE(vault.writeFile(WalletBook::kFileName, R"({"accounts":[],"paid":[{"payTo":2,"network":"pp-main"}]})"));
  auto back = WalletBook::load(vault);
  ASSERT_FALSE(back) << "an entry without its reference";
  EXPECT_NE(back.error().message.find("paid requests"), std::string::npos) << back.error().message;
}

TEST(WalletBookTest, TheNoteSaysPaidOnlyOnceTheTransferIsInABlockAndAFailedSendLeavesNone) {
  WalletBook book;
  book.paid = {{"pp-main", 2, "pp-pay/1:abc", (1ULL << 30) + 7, 7, 1, 1798000000, 41, false}};
  const auto sent = book.paidFor("pp-main", 2, "pp-pay/1:abc");
  ASSERT_TRUE(sent);
  const std::string notSeen = paidBeforeNote(*sent);
  EXPECT_EQ(notSeen.find("You paid"), std::string::npos) << notSeen;
  EXPECT_NE(notSeen.find("may not have been paid"), std::string::npos) << notSeen;
  EXPECT_NE(notSeen.find("check the account"), std::string::npos) << notSeen;

  ASSERT_TRUE(book.markInBlock(41));
  const std::string seen = paidBeforeNote(*book.paidFor("pp-main", 2, "pp-pay/1:abc"));
  EXPECT_EQ(seen.find("You paid this request on "), 0u) << seen;
  EXPECT_NE(seen.find("in a block"), std::string::npos) << seen;

  // A send that did not go (refused, or not in a block by its deadline) leaves no note.
  book.paid.push_back({"pp-main", 3, "pp-pay/1:refused", (1ULL << 30) + 7, 9, 1, 1798000100, 42, false});
  EXPECT_TRUE(book.forget(42));
  EXPECT_FALSE(book.paidFor("pp-main", 3, "pp-pay/1:refused")) << "pasted again, it is paid as the first time";
  EXPECT_TRUE(book.paidFor("pp-main", 2, "pp-pay/1:abc")) << "the other note stays";
  EXPECT_FALSE(book.forget(42)) << "gone already";
}
