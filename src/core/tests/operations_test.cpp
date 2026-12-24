// The operation workflow: open for review, sign with vault keys, merge — on pp-ledger's operation
// files (OPERATION_FILE.md).
#include "core/Operations.h"
#include "TempDir.h"

#include "ledger/ledger/AccountIds.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <filesystem>
#include <fstream>

using namespace apps;
namespace op = pp::ledger::operation;

namespace {

struct Holders {
  test::TempDir dir;
  Vault alice{dir / "alice", KdfLimits::minimum()};
  Vault bob{dir / "bob", KdfLimits::minimum()};
  KeyInfo aliceKey, bobKey, carolKey;

  Holders() {
    EXPECT_TRUE(alice.create("alice's passphrase"));
    EXPECT_TRUE(bob.create("bob's passphrase"));
    aliceKey = alice.generateKey("Alice", Role::Reserve).value();
    bobKey = bob.generateKey("Bob", Role::Reserve).value();
    carolKey = bob.generateKey("Carol (not a signer)", Role::Reserve).value();
  }

  /** A reserve transfer, 2 of Alice and Bob, written to `name`. */
  std::string transferFile(const std::string &name) {
    op::Common common;
    common.networkId = "test-net";
    common.signers.account = pp::ledger::AccountIds::ID_RESERVE;
    common.signers.minSignatures = 2;
    common.signers.publicKeys = {aliceKey.publicKey, bobKey.publicKey};
    common.window = op::windowFrom(1'800'000'000, 86400);
    auto transfer = op::transfer(common, pp::ledger::AccountIds::ID_REGISTRAR, 1'000'000, 1);
    EXPECT_TRUE(transfer);
    EXPECT_TRUE(op::save(transfer.value(), dir / name));
    return dir / name;
  }
};

} // namespace

TEST(OperationsTest, SignersSignTheirCopiesWithVaultKeysAndTheCopiesMerge) {
  Holders h;
  const std::string file = h.transferFile("transfer.json");

  auto forAlice = openOperation(file);
  ASSERT_TRUE(forAlice) << forAlice.error().message;
  EXPECT_EQ(forAlice.value().summary.title, "Transfer");
  ASSERT_EQ(keysToSign(forAlice.value().operation, h.alice.keys().value()).size(), 1u);
  ASSERT_TRUE(signWithVault(h.alice, h.aliceKey.id, forAlice.value().operation));
  EXPECT_TRUE(keysToSign(forAlice.value().operation, h.alice.keys().value()).empty());
  const std::string aliceCopy = signedCopyPath(file, h.aliceKey.publicKey);
  EXPECT_EQ(std::filesystem::path(aliceCopy).extension(), ".ppop") << "a copy of a .json file is saved as .ppop";
  ASSERT_TRUE(op::save(forAlice.value().operation, aliceCopy));

  auto forBob = openOperation(file);
  ASSERT_TRUE(forBob);
  // Bob's vault holds two keys; only his signer key may sign.
  auto bobKeys = keysToSign(forBob.value().operation, h.bob.keys().value());
  ASSERT_EQ(bobKeys.size(), 1u);
  EXPECT_EQ(bobKeys[0].id, h.bobKey.id);
  EXPECT_FALSE(signWithVault(h.bob, h.carolKey.id, forBob.value().operation));
  ASSERT_TRUE(signWithVault(h.bob, h.bobKey.id, forBob.value().operation));

  auto merged = op::merge({openOperation(aliceCopy).value().operation, forBob.value().operation});
  ASSERT_TRUE(merged) << merged.error().message;
  EXPECT_TRUE(op::check(merged.value()).complete());
}

TEST(OperationsTest, CopiesAddTheirSignaturesAndOtherOperationsAreRefused) {
  Holders h;
  const std::string file = h.transferFile("transfer.json");
  auto bobs = openOperation(file).value();
  ASSERT_TRUE(signWithVault(h.bob, h.bobKey.id, bobs.operation));
  ASSERT_TRUE(op::save(bobs.operation, h.dir / "bob.json"));

  auto review = openOperation(file).value();
  ASSERT_TRUE(signWithVault(h.alice, h.aliceKey.id, review.operation));
  review.signatures = op::check(review.operation);
  auto gained = addCopies(review, {h.dir / "bob.json"});
  ASSERT_TRUE(gained) << gained.error().message;
  EXPECT_EQ(gained.value(), 1u);
  EXPECT_TRUE(review.signatures.complete());
  EXPECT_EQ(addCopies(review, {h.dir / "bob.json"}).value(), 0u); // nothing new

  const std::string other = h.transferFile("other.json"); // same signers, another transaction
  EXPECT_FALSE(addCopies(review, {other}));
}

TEST(OperationsTest, AFileWithAStrangersSignatureIsRefused) {
  Holders h;
  const std::string file = h.transferFile("transfer.json");
  auto operation = op::load(file).value();
  operation.signatures.push_back(h.bob.sign(h.carolKey.id, op::signingMessage(operation)).value());
  ASSERT_TRUE(op::save(operation, h.dir / "tampered.json"));
  auto opened = openOperation(h.dir / "tampered.json");
  ASSERT_FALSE(opened);
  EXPECT_NE(opened.error().message.find("by no signer"), std::string::npos);
}

// pp-specs FILES.md § Never a secret: a shared file holding a secret's field is refused, whatever else it holds.
TEST(OperationsTest, AFileHoldingASecretIsRefused) {
  Holders h;
  std::string json = op::toJson(op::load(h.transferFile("transfer.ppop")).value());
  json.insert(json.find('{') + 1, "\"notes_extra\": {\"seed_hex\": \"00\"},");
  const std::string path = h.dir / "secret.ppop";
  std::ofstream(path) << json;
  auto opened = openOperation(path);
  ASSERT_FALSE(opened);
  EXPECT_NE(opened.error().message.find("secret"), std::string::npos) << opened.error().message;
}

TEST(OperationsTest, SignersAreNamedFromTheAddressBookThenTheVault) {
  Holders h;
  AddressBook book;
  book.put({"Alice A.", Role::Reserve, h.aliceKey.publicKey});
  const auto bobKeys = h.bob.keys().value();
  EXPECT_EQ(signerName(h.aliceKey.publicKey, book, bobKeys).rfind("Alice A. (Reserve, ", 0), 0u);
  EXPECT_EQ(signerName(h.bobKey.publicKey, book, bobKeys).rfind("Bob (your key, ", 0), 0u);
  const std::string stranger = pp::ledger::utl::mlDsaGenerate().value().publicKey;
  EXPECT_EQ(signerName(stranger, book, bobKeys), op::fingerprint(stranger));
}

// A screen folds only what the summary marks, and nothing when a mark points past its lines.
TEST(OperationsTest, OnlyTheLinesTheSummaryMarksMayFold) {
  op::Summary summary;
  summary.lines = {{"Account", "a"}, {"Signed by", "b"}, {"Fee", "1"}};
  EXPECT_EQ(detailLines(summary), (std::vector<bool>{false, false, false})) << "no marks: every line decides";
  summary.detail = {1};
  EXPECT_EQ(detailLines(summary), (std::vector<bool>{false, true, false}));
  summary.detail = {1, 3};
  EXPECT_EQ(detailLines(summary), (std::vector<bool>{false, false, false})) << "a mark it has no line for";

  // A real one: a transfer's every line decides, and its headline says what it does.
  Holders h;
  auto opened = openOperation(h.transferFile("send.json"));
  ASSERT_TRUE(opened) << opened.error().message;
  const op::Summary &shown = opened.value().summary;
  EXPECT_FALSE(shown.headline.empty());
  const auto marks = detailLines(shown);
  EXPECT_EQ(marks.size(), shown.lines.size());
  EXPECT_EQ(std::count(marks.begin(), marks.end(), true), 0);
}

TEST(OperationsTest, AnOperationPastItsWindowHasExpired) {
  op::Summary summary;
  summary.validFrom = 100;
  summary.validUntil = 200;
  EXPECT_FALSE(expired(summary, 150));
  EXPECT_TRUE(expired(summary, 201));
  summary.validUntil = 0; // no window (a genesis)
  EXPECT_FALSE(expired(summary, 1'000'000));
}
