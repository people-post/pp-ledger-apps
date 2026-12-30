// The operation store: operations kept in the vault, with the signed copies that came back attached.
#include "core/OperationStore.h"
#include "TempDir.h"

#include "ledger/ledger/AccountIds.h"

#include <gtest/gtest.h>

#include <filesystem>

using namespace apps;
namespace op = pp::ledger::operation;

namespace {

constexpr const char *kPassphrase = "a passphrase here";

struct Fixture {
  test::TempDir dir;
  Vault vault{dir / "vault", KdfLimits::minimum()};
  Vault alice{dir / "alice", KdfLimits::minimum()};
  Vault bob{dir / "bob", KdfLimits::minimum()};
  OperationStore store{vault};
  KeyInfo aliceKey, bobKey;

  Fixture() {
    EXPECT_TRUE(vault.create(kPassphrase));
    EXPECT_TRUE(alice.create("alice's passphrase"));
    EXPECT_TRUE(bob.create("bob's passphrase"));
    aliceKey = alice.generateKey("Alice", Role::Reserve).value();
    bobKey = bob.generateKey("Bob", Role::Reserve).value();
  }

  /** A reserve transfer of `amount`, 2 of Alice and Bob. */
  op::Operation transfer(uint64_t amount = 1'000'000) {
    op::Common common;
    common.networkId = "test-net";
    common.signers.account = pp::ledger::AccountIds::ID_RESERVE;
    common.signers.minSignatures = 2;
    common.signers.publicKeys = {aliceKey.publicKey, bobKey.publicKey};
    common.window = op::windowFrom(1'800'000'000, 86400);
    common.createdAt = 1'800'000'000;
    auto made = op::transfer(common, pp::ledger::AccountIds::ID_REGISTRAR, amount, 1);
    EXPECT_TRUE(made);
    return made.value();
  }

  EntryMeta entry(const std::string &id) {
    auto listed = store.list({.id = id});
    EXPECT_TRUE(listed);
    EXPECT_EQ(listed.value().size(), 1u);
    return listed.value().at(0);
  }

  op::Operation signedBy(op::Operation operation, bool byAlice, bool byBob) {
    if (byAlice) {
      EXPECT_TRUE(signWithVault(alice, aliceKey.id, operation));
    }
    if (byBob) {
      EXPECT_TRUE(signWithVault(bob, bobKey.id, operation));
    }
    return operation;
  }
};

} // namespace

TEST(OperationStoreTest, AnOperationIsStoredOnceWhateverItsSignatures) {
  Fixture f;
  const auto original = f.transfer();
  auto entry = f.store.add(original, "admin");
  ASSERT_TRUE(entry) << entry.error().message;
  EXPECT_EQ(entry.value().id, OperationStore::idOf(original));
  EXPECT_EQ(entry.value().id.size(), 32u);
  EXPECT_EQ(entry.value().origin, "admin");
  EXPECT_EQ(entry.value().title, "Transfer");
  EXPECT_EQ(entry.value().kind, op::kindName(op::Kind::Transfer));
  EXPECT_EQ(entry.value().networkId, "test-net");
  EXPECT_EQ(entry.value().createdAt, 1'800'000'000);
  EXPECT_EQ(entry.value().needed, 2u);
  EXPECT_TRUE(entry.value().signedBy.empty());
  EXPECT_EQ(entry.value().status, OperationStatus::Open);

  auto again = f.store.add(f.signedBy(original, true, false), "registrar");
  ASSERT_TRUE(again);
  EXPECT_EQ(again.value().id, entry.value().id);
  EXPECT_EQ(again.value().origin, "admin") << "the entry already stored is returned";
  EXPECT_EQ(again.value().signedBy.size(), 1u) << "the signed copy's signatures are attached";
  EXPECT_EQ(again.value().copies.size(), 1u);
  EXPECT_EQ(f.store.list().value().size(), 1u);
  EXPECT_NE(OperationStore::idOf(f.transfer(2)), entry.value().id);
}

TEST(OperationStoreTest, ListFiltersByOriginKindStatusAndNetwork) {
  Fixture f;
  const auto first = f.store.add(f.transfer(1), "admin").value();
  const auto second = f.store.add(f.transfer(2), "wallet").value();
  EXPECT_EQ(f.store.list().value().size(), 2u);
  EXPECT_EQ(f.store.list({.origin = "wallet"}).value().size(), 1u);
  EXPECT_EQ(f.store.list({.origin = "wallet"}).value()[0].id, second.id);
  EXPECT_EQ(f.store.list({.kind = op::kindName(op::Kind::Transfer)}).value().size(), 2u);
  EXPECT_TRUE(f.store.list({.kind = op::kindName(op::Kind::Mint)}).value().empty());
  EXPECT_TRUE(f.store.list({.networkId = "other-net"}).value().empty());
  ASSERT_TRUE(f.store.markSubmitted(first.id, 7));
  EXPECT_EQ(f.store.list({.status = OperationStatus::Open}).value().size(), 1u);
  EXPECT_EQ(f.store.list({.status = OperationStatus::Submitted}).value()[0].id, first.id);
  EXPECT_EQ(f.store.list({.id = second.id}).value().size(), 1u);
  EXPECT_TRUE(f.store.list({.id = "0123456789abcdef0123456789abcdef"}).value().empty());
}

TEST(OperationStoreTest, SignedCopiesAttachAndMergeWhenOpened) {
  Fixture f;
  const auto original = f.transfer();
  const auto id = f.store.add(original, "admin").value().id;

  auto gained = f.store.attachSignedCopy(id, f.signedBy(original, true, false), "imported:alice.ppop");
  ASSERT_TRUE(gained) << gained.error().message;
  EXPECT_EQ(gained.value(), 1u);
  EXPECT_EQ(f.entry(id).value().signedBy.size(), 1u);
  EXPECT_FALSE(f.store.open(id).value().signatures.complete());

  gained = f.store.attachSignedCopy(id, f.signedBy(original, false, true), "vault:" + f.bobKey.id);
  ASSERT_TRUE(gained);
  EXPECT_EQ(gained.value(), 1u);
  const auto entry = f.entry(id).value();
  ASSERT_EQ(entry.copies.size(), 2u);
  EXPECT_EQ(entry.copies[0].source, "imported:alice.ppop");
  EXPECT_EQ(entry.copies[1].source, "vault:" + f.bobKey.id);
  EXPECT_EQ(entry.signedBy.size(), 2u);
  const auto review = f.store.open(id);
  ASSERT_TRUE(review);
  EXPECT_TRUE(review.value().signatures.complete());
  EXPECT_EQ(review.value().summary.title, "Transfer");
}

TEST(OperationStoreTest, AnotherOperationsCopyIsRefusedAndRepeatedSignaturesAddNothing) {
  Fixture f;
  const auto original = f.transfer();
  const auto id = f.store.add(original, "admin").value().id;
  EXPECT_FALSE(f.store.attachSignedCopy(id, f.signedBy(f.transfer(2), true, false), "imported:other.ppop"));
  EXPECT_FALSE(f.store.attachSignedCopy("0123456789abcdef0123456789abcdef", original, "imported:x.ppop")) << "no such entry";

  const auto aliceCopy = f.signedBy(original, true, false);
  ASSERT_EQ(f.store.attachSignedCopy(id, aliceCopy, "imported:alice.ppop").value(), 1u);
  auto repeated = f.store.attachSignedCopy(id, aliceCopy, "imported:alice-again.ppop");
  ASSERT_TRUE(repeated);
  EXPECT_EQ(repeated.value(), 0u);
  EXPECT_EQ(f.entry(id).value().copies.size(), 1u) << "a copy with signers seen already is not kept twice";
  EXPECT_EQ(f.store.attachSignedCopy(id, original, "imported:unsigned.ppop").value(), 0u);
}

TEST(OperationStoreTest, CopiesNestUnderTheLargestCopyWhoseSignersTheyExtend) {
  Fixture f;
  const auto original = f.transfer();
  const auto id = f.store.add(original, "admin").value().id;
  ASSERT_TRUE(f.store.attachSignedCopy(id, f.signedBy(original, true, false), "imported:a.ppop"));
  ASSERT_TRUE(f.store.attachSignedCopy(id, f.signedBy(original, false, true), "imported:b.ppop"));
  ASSERT_TRUE(f.store.attachSignedCopy(id, f.signedBy(original, true, true), "imported:ab.ppop"));
  const auto nodes = f.store.tree(id);
  ASSERT_TRUE(nodes);
  ASSERT_EQ(nodes.value().size(), 3u);
  EXPECT_TRUE(nodes.value()[0].parentCopyId.empty());
  EXPECT_TRUE(nodes.value()[1].parentCopyId.empty());
  EXPECT_EQ(nodes.value()[2].parentCopyId, nodes.value()[0].copy.id) << "both singles qualify: the earliest wins";
}

TEST(OperationStoreTest, ExportWritesTheMergedOperation) {
  Fixture f;
  const auto original = f.transfer();
  const auto id = f.store.add(original, "admin").value().id;
  ASSERT_TRUE(f.store.attachSignedCopy(id, f.signedBy(original, true, true), "imported:ab.ppop"));
  ASSERT_TRUE(f.store.exportTo(id, f.dir / "merged.ppop"));
  EXPECT_TRUE(op::check(op::load(f.dir / "merged.ppop").value()).complete());
  EXPECT_FALSE(f.store.exportTo(id, f.dir / "merged.ppop")) << "an existing file is not replaced";
}

TEST(OperationStoreTest, MarkSubmittedKeepsTheEntryAsHistory) {
  Fixture f;
  const auto id = f.store.add(f.transfer(), "admin").value().id;
  ASSERT_TRUE(f.store.markSubmitted(id, 42));
  const auto entry = f.entry(id).value();
  EXPECT_EQ(entry.status, OperationStatus::Submitted);
  EXPECT_EQ(entry.block, 42u);
  EXPECT_GT(entry.submittedAt, 0);
  EXPECT_FALSE(f.store.markSubmitted("0123456789abcdef0123456789abcdef", 1));
}

TEST(OperationStoreTest, ALockedVaultOpensNothing) {
  Fixture f;
  const auto original = f.transfer();
  const auto id = f.store.add(original, "admin").value().id;
  f.vault.lock();
  EXPECT_FALSE(f.store.add(f.transfer(2), "admin"));
  EXPECT_FALSE(f.store.list());
  EXPECT_FALSE(f.store.open(id));
  EXPECT_FALSE(f.store.attachSignedCopy(id, original, "imported:x.ppop"));
  EXPECT_FALSE(f.store.remove(id));
  ASSERT_TRUE(f.vault.unlock(kPassphrase));
  EXPECT_EQ(f.store.list().value().size(), 1u);
}

TEST(OperationStoreTest, ABackupCarriesTheEntriesAndTheirCopies) {
  Fixture f;
  const auto original = f.transfer();
  const auto id = f.store.add(original, "admin").value().id;
  ASSERT_TRUE(f.store.attachSignedCopy(id, f.signedBy(original, true, false), "imported:a.ppop"));
  ASSERT_TRUE(f.vault.exportBackup(f.dir / "backup.bin", "the backup passphrase"));

  Vault restored{f.dir / "restored", KdfLimits::minimum()};
  ASSERT_TRUE(restored.create(kPassphrase));
  ASSERT_TRUE(restored.importBackup(f.dir / "backup.bin", "the backup passphrase"));
  OperationStore store{restored};
  const auto entries = store.list();
  ASSERT_TRUE(entries);
  ASSERT_EQ(entries.value().size(), 1u);
  EXPECT_EQ(entries.value()[0].id, id);
  EXPECT_EQ(entries.value()[0].copies.size(), 1u);
  EXPECT_EQ(store.open(id).value().signatures.signedBy.size(), 1u);
}

TEST(OperationStoreTest, RemoveDeletesTheEntryAndItsBody) {
  Fixture f;
  const auto keep = f.store.add(f.transfer(1), "admin").value().id;
  const auto gone = f.store.add(f.transfer(2), "admin").value().id;
  ASSERT_TRUE(f.store.remove(gone));
  EXPECT_TRUE(f.store.list({.id = gone}).value().empty());
  EXPECT_FALSE(f.store.open(gone));
  EXPECT_FALSE(f.store.remove(gone));
  EXPECT_EQ(f.vault.readFile("op-" + gone + ".json").value(), "");
  EXPECT_TRUE(f.store.open(keep));
}

TEST(OperationStoreTest, AForeignOrBadSignatureIsRefused) {
  Fixture f;
  Vault carol{f.dir / "carol", KdfLimits::minimum()};
  ASSERT_TRUE(carol.create("carol's passphrase"));
  const auto carolKey = carol.generateKey("Carol", Role::Reserve).value();
  const auto original = f.transfer();
  const auto id = f.store.add(original, "admin").value().id;

  auto foreign = original;
  foreign.signatures.push_back(carol.sign(carolKey.id, op::signingMessage(foreign)).value());
  EXPECT_FALSE(f.store.add(foreign, "admin"));
  EXPECT_FALSE(f.store.attachSignedCopy(id, foreign, "imported:foreign.ppop"));

  auto bad = original;
  bad.signatures.push_back("not a signature");
  EXPECT_FALSE(f.store.add(bad, "admin"));
  EXPECT_FALSE(f.store.attachSignedCopy(id, bad, "imported:bad.ppop"));
  EXPECT_TRUE(f.entry(id).copies.empty());
}

TEST(OperationStoreTest, AddingAStoredOperationAgainRewritesALostBody) {
  Fixture f;
  const auto original = f.transfer();
  const auto id = f.store.add(original, "admin").value().id;
  ASSERT_TRUE(f.store.attachSignedCopy(id, f.signedBy(original, true, false), "imported:a.ppop"));
  ASSERT_TRUE(f.vault.removeFile("op-" + id + ".json"));
  EXPECT_FALSE(f.store.open(id)) << "the entry has lost its content";

  auto again = f.store.add(f.signedBy(original, false, true), "admin");
  ASSERT_TRUE(again) << again.error().message;
  EXPECT_EQ(again.value().signedBy.size(), 1u);
  EXPECT_TRUE(again.value().copies.empty());
  const auto review = f.store.open(id);
  ASSERT_TRUE(review);
  EXPECT_EQ(review.value().signatures.signedBy.size(), 1u);
}

TEST(OperationStoreTest, ACopyThatAddsNoSignerIsNotStored) {
  Fixture f;
  const auto original = f.transfer();
  const auto id = f.store.add(original, "admin").value().id;
  ASSERT_EQ(f.store.attachSignedCopy(id, f.signedBy(original, true, false), "imported:a.ppop").value(), 1u);
  ASSERT_EQ(f.store.attachSignedCopy(id, f.signedBy(original, false, true), "imported:b.ppop").value(), 1u);
  ASSERT_EQ(f.entry(id).copies.size(), 2u);

  // Both signers are known by now: a subset or an unsigned copy adds nothing, whatever the original held.
  EXPECT_EQ(f.store.attachSignedCopy(id, f.signedBy(original, true, true), "imported:ab.ppop").value(), 0u);
  EXPECT_EQ(f.store.attachSignedCopy(id, f.signedBy(original, true, false), "imported:a-again.ppop").value(), 0u);
  EXPECT_EQ(f.store.attachSignedCopy(id, original, "imported:unsigned.ppop").value(), 0u);
  EXPECT_EQ(f.entry(id).copies.size(), 2u);
  EXPECT_EQ(f.entry(id).signedBy.size(), 2u);
}

TEST(OperationStoreTest, AVaultWithoutOperationsListsNone) {
  Fixture f;
  EXPECT_FALSE(std::filesystem::exists(f.dir / "vault/files"));
  const auto entries = f.store.list();
  ASSERT_TRUE(entries);
  EXPECT_TRUE(entries.value().empty());
}

TEST(OperationStoreTest, TheDigestIgnoresSignaturesAndProgramButNotTheContent) {
  Fixture f;
  const auto original = f.transfer();
  auto withProgram = original;
  withProgram.program = 9;
  EXPECT_EQ(operationDigest(original), operationDigest(f.signedBy(original, true, true)));
  EXPECT_EQ(operationDigest(original), operationDigest(withProgram));
  auto noted = original;
  noted.notes = "other";
  EXPECT_NE(operationDigest(original), operationDigest(noted));
  auto later = original;
  later.createdAt += 1;
  EXPECT_NE(operationDigest(original), operationDigest(later));
  auto fewer = original;
  fewer.signers.minSignatures = 1;
  EXPECT_NE(operationDigest(original), operationDigest(fewer));
  auto network = original;
  network.networkId = "other-net";
  EXPECT_NE(operationDigest(original), operationDigest(network));
  auto genesis = original;
  genesis.genesisHash += "x";
  EXPECT_NE(operationDigest(original), operationDigest(genesis));
  auto data = original;
  data.record.data += "x";
  EXPECT_NE(operationDigest(original), operationDigest(data));
  auto more = original;
  more.moreRecords.push_back(original.record);
  EXPECT_NE(operationDigest(original), operationDigest(more));
  auto account = original;
  account.signers.account = pp::ledger::AccountIds::ID_REGISTRAR;
  EXPECT_NE(operationDigest(original), operationDigest(account));
  auto noAccount = original;
  noAccount.signers.account.reset();
  EXPECT_NE(operationDigest(original), operationDigest(noAccount));
  auto keys = original;
  keys.signers.publicKeys.pop_back();
  EXPECT_NE(operationDigest(original), operationDigest(keys));
}
