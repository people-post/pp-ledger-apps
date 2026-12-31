// The operation workflow: open for review, sign with vault keys, merge — on pp-ledger's operation
// files (OPERATION_FILE.md).
#include "core/Operations.h"
#include "core/UnitNames.h"
#include "TempDir.h"

#include "ledger/ledger/AccountIds.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <filesystem>
#include <fstream>

using namespace apps;
namespace op = pp::ledger::operation;

// The units' names, from the one place that holds them (UnitNames.h): a new name changes no test here.
const std::string kBaseUnits = apps::baseUnits();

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

// A key both in the address book and in the vault takes one name; every mention is named, none inside a name.
TEST(OperationsTest, TextNamesEachMentionOfAKeyOnce) {
  Holders h;
  AddressBook book;
  book.put({"Bob B.", Role::Reserve, h.bobKey.publicKey});
  book.put({"Alice A.", Role::Reserve, h.aliceKey.publicKey});
  const auto names = keyNames(book, h.bob.keys().value());
  const std::string bob = op::fingerprint(h.bobKey.publicKey);
  const std::string alice = op::fingerprint(h.aliceKey.publicKey);
  const std::string carol = op::fingerprint(h.carolKey.publicKey);
  ASSERT_EQ(names.size(), 3u) << "Bob's key is a card and a vault key: one name";
  EXPECT_EQ(namedIn("From " + bob + " to " + alice + ", again " + bob, names),
            "From Bob B. (" + bob + ") to Alice A. (" + alice + "), again Bob B. (" + bob + ")");
  EXPECT_EQ(namedIn("Signed by " + carol, names), "Signed by Carol (not a signer), your key (" + carol + ")");
  EXPECT_EQ(namedIn("Nothing known here", names), "Nothing known here");
  EXPECT_EQ(namedIn("", names), "");
}

// A copy that differs from an operation only in what no signature covers says which field; any other is another.
TEST(OperationsTest, ACopyDifferingOnlyInUnsignedFieldsSaysWhich) {
  Holders h;
  const auto operation = op::load(h.transferFile("t.ppop")).value();
  EXPECT_TRUE(unsignedDifferences(operation, operation).empty()) << "one operation";
  auto copy = operation;
  copy.program = 7;
  EXPECT_EQ(unsignedDifferences(operation, copy), (std::vector<std::string>{"program"}));
  copy.configBefore = "{}";
  EXPECT_EQ(unsignedDifferences(operation, copy), (std::vector<std::string>{"program", "configBefore"}));
  copy.program = operation.program;
  EXPECT_EQ(unsignedDifferences(operation, copy), (std::vector<std::string>{"configBefore"}));
  copy.notes += " (edited)";
  EXPECT_TRUE(unsignedDifferences(operation, copy).empty()) << "it differs in more: another operation";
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

TEST(OperationsTest, AmountsInBaseUnitsPairLineByLineOrTheOperationDoesNotOpen) {
  op::Summary shown;
  shown.headline = "Send 1.5 from 1 to 2";
  shown.lines = {{"To", "2"}, {"Amount", "1.5"}, {"Fee", "0.000001"}};
  op::Summary base = shown;
  base.headline = "Send 1,500,000 from 1 to 2";
  base.lines[1].second = "1,500,000";
  base.lines[2].second = "1";
  auto paired = pairSummaries(shown, base);
  ASSERT_TRUE(paired) << paired.error().message;
  EXPECT_EQ(paired.value().summary.headline, shown.headline) << "what it does reads in units";
  EXPECT_EQ(paired.value().baseHeadline, base.headline);
  const std::vector<std::pair<std::string, std::string>> lines = {{"Amount, in " + kBaseUnits, "1,500,000"},
                                                                  {"Fee, in " + kBaseUnits, "1"}};
  EXPECT_EQ(paired.value().baseLines, lines) << "only the lines holding an amount";

  op::Summary relabelled = base;
  relabelled.lines[1].first = "Paid";
  auto other = pairSummaries(shown, relabelled);
  ASSERT_FALSE(other) << "as many lines, one labelled otherwise: no pairing";
  EXPECT_NE(other.error().message.find("line 2 is \"Amount\" against \"Paid\""), std::string::npos)
      << other.error().message;

  base.lines.pop_back();
  auto fewer = pairSummaries(shown, base);
  ASSERT_FALSE(fewer) << "a line short in base units: no pairing is shown, short or not";
  EXPECT_NE(fewer.error().message.find("not opened"), std::string::npos) << fewer.error().message;
  shown.lines.pop_back();
  shown.lines.pop_back();
  EXPECT_FALSE(pairSummaries(shown, base)) << "a line more in base units";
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
