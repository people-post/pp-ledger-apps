// The operation store: operations kept in the vault, each with every signature that came back for it.
#include "core/OperationStore.h"
#include "core/UnitNames.h"
#include "TempDir.h"
#include "core/TokenUnits.h"

#include "common/io/Json.h"
#include "ledger/chain/Types.h"
#include "ledger/ledger/AccountIds.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cstdio>
#include <fcntl.h>
#include <filesystem>
#include <fstream>
#include <functional>
#include <sys/file.h>
#include <thread>
#include <unistd.h>

using namespace apps;
namespace op = pp::ledger::operation;
using pp::common::Object;

// The units' names, from the one place that holds them (UnitNames.h): a new name changes no test here.
const std::string kPPToken = apps::unitNamed(apps::kNativeUnit, true);
const std::string kBaseUnits = apps::baseUnits();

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

  op::Common common(uint64_t account = pp::ledger::AccountIds::ID_RESERVE) {
    op::Common common;
    common.networkId = "test-net";
    common.signers.account = account;
    common.signers.minSignatures = 2;
    common.signers.publicKeys = {aliceKey.publicKey, bobKey.publicKey};
    common.window = op::windowFrom(1'800'000'000, 86400);
    common.createdAt = 1'800'000'000;
    // Fixed, so that the same call makes the same operation.
    common.idempotentId = 77;
    return common;
  }

  /** A reserve transfer of `amount`, 2 of Alice and Bob. */
  op::Operation transfer(uint64_t amount = 1'000'000) {
    auto made = op::transfer(common(), pp::ledger::AccountIds::ID_REGISTRAR, amount, 1);
    EXPECT_TRUE(made);
    return made.value();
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

  /** An entry's file is named by its id alone. */
  std::string entryName(const std::string &id) const { return id; }

  /** Rewrite entry `id`'s file through `edit`, as something with the vault key could. */
  void edit(const std::string &id, const std::function<void(Object &)> &edit) {
    Object root;
    ASSERT_TRUE(pp::common::io::objectFromJsonString(root, vault.readFile(entryName(id)).value()));
    edit(root);
    ASSERT_TRUE(vault.writeFile(entryName(id), pp::common::io::objectToJsonString(root)));
  }

  /** A file in the vault's files directory, written past the vault. */
  std::string rawEntryPath(const std::string &id) const { return dir / ("vault/files/" + id); }
};

/** Another app's change in progress: the store's lock file, held. */
struct HeldLock {
  int fd;
  explicit HeldLock(const std::string &path) : fd(::open(path.c_str(), O_RDWR | O_CREAT, 0600)) {
    EXPECT_GE(fd, 0);
    EXPECT_EQ(::flock(fd, LOCK_EX | LOCK_NB), 0);
  }
  ~HeldLock() {
    ::flock(fd, LOCK_UN);
    ::close(fd);
  }
};

std::string hexId(size_t n) {
  char text[65];
  std::snprintf(text, sizeof text, "%064zx", n);
  return text;
}

} // namespace

TEST(OperationStoreTest, AnOperationIsKeptOnceWithEverySignatureThatCameBack) {
  Fixture f;
  const auto original = f.transfer();
  auto kept = f.store.keep(original, "admin", "transfer.ppop");
  ASSERT_TRUE(kept) << kept.error().message;
  EXPECT_TRUE(kept.value().created);
  const auto &meta = kept.value().meta;
  EXPECT_EQ(meta.id, OperationStore::idOf(original));
  EXPECT_EQ(meta.id.size(), 64u) << "the whole digest";
  EXPECT_EQ(meta.origin, "admin");
  EXPECT_EQ(meta.kind, op::kindName(op::Kind::Transfer));
  EXPECT_EQ(meta.networkId, "test-net");
  EXPECT_EQ(meta.createdAt, 1'800'000'000);
  EXPECT_EQ(meta.validUntil, op::summarize(original).value().validUntil);
  EXPECT_GT(meta.validUntil, meta.createdAt);
  EXPECT_EQ(meta.needed, 2u);
  EXPECT_TRUE(meta.signedBy.empty());
  EXPECT_TRUE(meta.copies.empty());
  EXPECT_EQ(meta.status, OperationStatus::Open);

  auto alice = f.store.keep(f.signedBy(original, true, false), "registrar", "alice.ppop");
  ASSERT_TRUE(alice) << alice.error().message;
  EXPECT_FALSE(alice.value().created);
  EXPECT_EQ(alice.value().added, 1u);
  EXPECT_EQ(alice.value().meta.origin, "admin") << "the app that kept it first";
  ASSERT_EQ(alice.value().meta.copies.size(), 1u);
  EXPECT_EQ(alice.value().meta.copies[0].source, "alice.ppop");
  EXPECT_EQ(alice.value().meta.copies[0].signedBy,
            std::vector<std::string>{op::fingerprint(f.aliceKey.publicKey)});

  auto again = f.store.keep(f.signedBy(original, true, false), "admin", "alice-again.ppop");
  ASSERT_TRUE(again);
  EXPECT_EQ(again.value().added, 0u);
  EXPECT_EQ(again.value().meta.copies.size(), 1u) << "a copy that adds no signer is not recorded";
  EXPECT_EQ(f.store.keep(original, "admin", "unsigned.ppop").value().added, 0u);

  auto bob = f.store.keep(f.signedBy(original, false, true), "admin", "Bob, signed here");
  ASSERT_TRUE(bob);
  EXPECT_EQ(bob.value().added, 1u);
  const auto listed = f.store.list();
  EXPECT_TRUE(listed.problem.empty()) << listed.problem;
  ASSERT_EQ(listed.entries.size(), 1u);
  EXPECT_EQ(listed.entries[0].meta.signedBy.size(), 2u);
  EXPECT_EQ(listed.entries[0].meta.copies.size(), 2u);
  EXPECT_EQ(listed.entries[0].headline, op::summarize(original, std::nullopt, amountText).value().headline)
      << "what it does, in one line, from the operation";
  EXPECT_EQ(listed.entries[0].headline.rfind("Send 1 " + kPPToken + " from ", 0), 0u) << "in the token's units: " << listed.entries[0].headline;
  const auto opened = f.store.open(meta.id);
  ASSERT_TRUE(opened) << opened.error().message;
  const auto &review = opened.value().review;
  EXPECT_TRUE(review.signatures.complete());
  EXPECT_EQ(review.summary.title, "Transfer");
  EXPECT_EQ(review.summary.headline, listed.entries[0].headline);
  EXPECT_EQ(review.baseHeadline.rfind("Send 1,000,000 from ", 0), 0u) << "and in base units: " << review.baseHeadline;
  const std::vector<std::pair<std::string, std::string>> base = {{"Amount, in " + kBaseUnits, "1,000,000"},
                                                                 {"Fee, in " + kBaseUnits, "1"}};
  EXPECT_EQ(review.baseLines, base);
  EXPECT_EQ(opened.value().meta.copies.size(), 2u);
}

TEST(OperationStoreTest, AnOperationKeptSignedKeepsItsSignatures) {
  Fixture f;
  const auto original = f.transfer();
  auto kept = f.store.keep(f.signedBy(original, true, false), "admin", "alice.ppop");
  ASSERT_TRUE(kept);
  EXPECT_EQ(kept.value().meta.signedBy.size(), 1u);
  EXPECT_EQ(f.store.open(kept.value().meta.id).value().review.signatures.signedBy.size(), 1u);
  EXPECT_EQ(f.store.keep(f.signedBy(original, true, true), "admin", "both.ppop").value().added, 1u);
}

TEST(OperationStoreTest, AnotherProgramOrConfigBeforeIsAnotherEntry) {
  Fixture f;
  auto call = op::programCall(f.common(), pp::ledger::AccountIds::ID_FIRST_USER + 7, 9, 1, "", 0, {}, 1);
  ASSERT_TRUE(call) << call.error().message;
  const auto original = call.value();
  auto withProgram = original;
  withProgram.program = 10;
  ASSERT_EQ(withProgram.record.data, original.record.data) << "the same signed record";
  ASSERT_TRUE(f.store.keep(original, "admin", "a.ppop"));
  auto other = f.store.keep(f.signedBy(withProgram, true, false), "admin", "b.ppop");
  ASSERT_TRUE(other) << other.error().message;
  EXPECT_TRUE(other.value().created) << "it would show otherwise: never merged into the first";
  EXPECT_NE(other.value().meta.id, OperationStore::idOf(original));
  const auto first = f.store.open(OperationStore::idOf(original));
  ASSERT_TRUE(first) << first.error().message;
  EXPECT_TRUE(first.value().review.signatures.signedBy.empty());
  EXPECT_EQ(first.value().review.operation.program, 9u);
  const auto second = f.store.open(other.value().meta.id);
  ASSERT_TRUE(second) << second.error().message;
  EXPECT_EQ(second.value().review.operation.program, 10u);

  pp::ledger::GenesisAccountMeta next;
  next.config.networkId = "test-net";
  next.config.heartbeatSlots = 43;
  pp::ledger::BlockChainConfig before = next.config;
  before.heartbeatSlots = 60;
  const auto common = f.common(pp::ledger::AccountIds::ID_GENESIS);
  const auto against60 = op::configUpdate(common, next, before);
  before.heartbeatSlots = 50;
  const auto against50 = op::configUpdate(common, next, before);
  ASSERT_TRUE(against60 && against50);
  ASSERT_EQ(against60.value().record.data, against50.value().record.data) << "the same signed record";
  for (const auto *update : {&against60.value(), &against50.value()}) {
    auto kept = f.store.keep(*update, "admin", "update.ppop");
    ASSERT_TRUE(kept) << kept.error().message;
    EXPECT_TRUE(kept.value().created);
  }
  EXPECT_EQ(f.store.list().entries.size(), 4u);
  const auto opened = f.store.open(OperationStore::idOf(against50.value()));
  ASSERT_TRUE(opened) << opened.error().message;
  EXPECT_EQ(opened.value().review.operation.configBefore, against50.value().configBefore);
}

TEST(OperationStoreTest, AnOperationThatIsNotAWellFormedFileIsNotKept) {
  Fixture f;
  const auto original = f.transfer();
  auto twice = f.signedBy(original, true, false);
  twice.signatures.push_back(twice.signatures.front());
  EXPECT_FALSE(f.store.keep(twice, "admin", "twice.ppop")) << "more signatures than signers";
  auto foreign = original;
  foreign.signatures = f.signedBy(f.transfer(2), true, false).signatures;
  EXPECT_FALSE(f.store.keep(foreign, "admin", "foreign.ppop"));
  auto transferNamingAProgram = original;
  transferNamingAProgram.program = 9;
  auto refused = f.store.keep(transferNamingAProgram, "admin", "program.ppop");
  ASSERT_FALSE(refused) << "kept only as an operation file reads back";
  EXPECT_NE(refused.error().message.find("only a program call names a program"), std::string::npos);
  EXPECT_TRUE(f.store.list().entries.empty());
}

TEST(OperationStoreTest, AFullBatchSignedByAllIsKept) {
  Fixture f;
  std::vector<op::Payment> payments(op::kMaxBatchTransfers, {pp::ledger::AccountIds::ID_REGISTRAR, 1, 0});
  auto batch = op::transfers(f.common(), payments, 1);
  ASSERT_TRUE(batch) << batch.error().message;
  ASSERT_EQ(batch.value().moreRecords.size(), op::kMaxBatchTransfers - 1);
  const auto id = OperationStore::idOf(batch.value());
  ASSERT_TRUE(f.store.keep(batch.value(), "admin", "batch.ppop"));
  ASSERT_EQ(f.store.keep(f.signedBy(batch.value(), true, true), "admin", "signed.ppop").value().added, 2u);
  const auto opened = f.store.open(id);
  ASSERT_TRUE(opened) << opened.error().message;
  EXPECT_TRUE(opened.value().review.signatures.complete());
  EXPECT_EQ(opened.value().review.operation.moreRecords.size(), op::kMaxBatchTransfers - 1);
}

TEST(OperationStoreTest, AnEntryEditedOnDiskIsRefusedAtOpen) {
  Fixture f;
  const auto first = f.store.keep(f.signedBy(f.transfer(1), true, false), "admin", "a.ppop").value().meta.id;
  const auto second = f.store.keep(f.transfer(2), "admin", "b.ppop").value().meta.id;

  // Its id is not its name: the first's file under the second's name.
  ASSERT_TRUE(f.vault.writeFile(f.entryName(second), f.vault.readFile(f.entryName(first)).value()));
  auto opened = f.store.open(second);
  ASSERT_FALSE(opened);
  EXPECT_NE(opened.error().message.find("another operation than its name says"), std::string::npos);
  EXPECT_FALSE(f.store.exportTo(second, f.dir / "second.ppop"));
  EXPECT_FALSE(f.store.markSubmitted(second, 1));
  EXPECT_FALSE(f.store.keep(f.transfer(2), "admin", "b.ppop")) << "nothing is merged into it";

  // A signature swapped for one of another operation.
  const auto foreign = f.signedBy(f.transfer(3), true, false).signatures;
  f.edit(first, [&](Object &root) {
    auto operation = op::fromJson(root.getString("operation").value()).value();
    operation.signatures = foreign;
    root.set("operation", op::toJson(operation));
  });
  opened = f.store.open(first);
  ASSERT_FALSE(opened);
  EXPECT_NE(opened.error().message.find("signature by no signer"), std::string::npos);

  // What the list shows is only the list's: open reads the operation. Its headline is never the entry's word.
  const auto third = f.store.keep(f.transfer(4), "admin", "c.ppop").value().meta.id;
  f.edit(third, [](Object &root) {
    root.set("title", "Something else");
    root.setJsonUInt("needed", 0);
  });
  const auto listed = f.store.list();
  const auto it = std::find_if(listed.entries.begin(), listed.entries.end(),
                               [&](const ListedEntry &e) { return e.meta.id == third; });
  ASSERT_NE(it, listed.entries.end());
  EXPECT_EQ(it->meta.needed, 0u) << "the list's copy";
  const auto reopened = f.store.open(third).value();
  ASSERT_FALSE(reopened.review.summary.headline.empty());
  EXPECT_EQ(it->headline, reopened.review.summary.headline) << "recomputed from the operation, not a field it wrote";
  EXPECT_EQ(f.store.open(third).value().meta.needed, 2u);

  // More copies than the operation has signers.
  f.edit(third, [](Object &root) {
    std::vector<pp::common::Value> copies;
    for (int i = 0; i < 3; ++i) {
      copies.emplace_back(std::make_shared<Object>());
    }
    root.set("copies", Object::array(std::move(copies)));
  });
  EXPECT_FALSE(f.store.open(third));
}

TEST(OperationStoreTest, AnEntryInANewerFormatIsNotShownAndNotCalledDamaged) {
  Fixture f;
  const auto original = f.transfer();
  const auto id = f.store.keep(f.signedBy(original, true, false), "admin", "a.ppop").value().meta.id;
  f.edit(id, [](Object &root) { root.setJsonUInt("version", 2); });
  auto opened = f.store.open(id);
  ASSERT_FALSE(opened);
  EXPECT_NE(opened.error().message.find("made by a newer version of this app"), std::string::npos);
  EXPECT_EQ(opened.error().message.find("damaged"), std::string::npos);
  const auto listed = f.store.list();
  EXPECT_TRUE(listed.entries.empty());
  ASSERT_EQ(listed.unread.size(), 1u);
  EXPECT_TRUE(listed.unread[0].newer) << "a page offers no removal for it";
  EXPECT_FALSE(f.store.keep(f.signedBy(original, false, true), "admin", "b.ppop")) << "nothing merged into it";
  EXPECT_FALSE(f.store.markSubmitted(id, 1));

  f.edit(id, [](Object &root) { root.setJsonUInt("version", 0); });
  EXPECT_FALSE(f.store.list().unread[0].newer) << "an older or missing version is damaged";
}

TEST(OperationStoreTest, AnEntryWhoseOperationCannotBeReadListsAsDamaged) {
  Fixture f;
  const auto unread = f.store.keep(f.transfer(1'000'000), "admin", "a.ppop").value().meta.id;
  const auto kept = f.store.keep(f.transfer(3'000'000), "admin", "c.ppop").value().meta.id;
  // Its headline is computed from its operation each time the list is read: one it cannot read has none.
  f.edit(unread, [](Object &root) { root.set("operation", "not an operation"); });
  const auto listed = f.store.list();
  ASSERT_EQ(listed.entries.size(), 1u) << "the readable one still lists";
  EXPECT_EQ(listed.entries[0].meta.id, kept);
  ASSERT_EQ(listed.unread.size(), 1u);
  EXPECT_EQ(listed.unread[0].id, unread);
  EXPECT_NE(listed.unread[0].problem.find("is damaged"), std::string::npos) << listed.unread[0].problem;
  EXPECT_FALSE(listed.unread[0].newer) << "a page offers its removal";
  EXPECT_FALSE(f.store.open(unread));
}

TEST(OperationStoreTest, ATimePastWhatASignedSecondHoldsNeverReadsNegative) {
  Fixture f;
  const auto id = f.store.keep(f.transfer(), "admin", "a.ppop").value().meta.id;
  std::string json = f.vault.readFile(f.entryName(id)).value();
  const auto at = json.find("\"storedAt\":");
  ASSERT_NE(at, std::string::npos);
  const auto end = json.find_first_of(",}", at);
  json.replace(at, end - at, "\"storedAt\":18446744073709551615");
  ASSERT_TRUE(f.vault.writeFile(f.entryName(id), json));
  // Past an int64 the JSON reader refuses the number: the entry reads as damaged, never as a negative time.
  const auto listed = f.store.list();
  EXPECT_TRUE(listed.entries.empty());
  ASSERT_EQ(listed.unread.size(), 1u);
  EXPECT_FALSE(listed.unread[0].newer);
  EXPECT_FALSE(f.store.open(id));
}

TEST(OperationStoreTest, AnIdIsFixedLengthHexBeforeAnyFileIsNamed) {
  Fixture f;
  ASSERT_TRUE(f.store.keep(f.transfer(), "admin", "a.ppop"));
  const std::string hex64(64, 'a');
  for (const std::string &id : {std::string(), std::string("../vault"), std::string(64, 'A'), hex64.substr(0, 32),
                               hex64.substr(0, 63), hex64 + "a", hex64.substr(0, 63) + "/"}) {
    EXPECT_FALSE(f.store.open(id)) << id;
    EXPECT_FALSE(f.store.exportTo(id, f.dir / "x.ppop")) << id;
    EXPECT_FALSE(f.store.markSubmitted(id, 1)) << id;
    EXPECT_FALSE(f.store.remove(id)) << id;
  }
  EXPECT_EQ(f.store.list().entries.size(), 1u);
}

TEST(OperationStoreTest, AChangeWaitsForAnotherAppsChangeAndElseWritesNothing) {
  Fixture f;
  const auto original = f.transfer();
  const auto id = f.store.keep(original, "admin", "a.ppop").value().meta.id;
  {
    HeldLock held(f.dir / "vault/operations.lock");
    auto kept = f.store.keep(f.signedBy(original, true, false), "admin", "alice.ppop");
    ASSERT_FALSE(kept);
    EXPECT_NE(kept.error().message.find("nothing was written"), std::string::npos);
    EXPECT_FALSE(f.store.remove(id));
    EXPECT_TRUE(f.store.open(id)) << "a read needs no lock: a write lands whole";
  }
  EXPECT_TRUE(f.store.open(id).value().review.signatures.signedBy.empty());
  EXPECT_EQ(f.store.keep(f.signedBy(original, true, false), "admin", "alice.ppop").value().added, 1u);
}

TEST(OperationStoreTest, TwoAppsKeepingCopiesAtOnceLoseNoSignature) {
  Fixture f;
  Vault other{f.dir / "vault", KdfLimits::minimum()};
  ASSERT_TRUE(other.unlock(kPassphrase));
  OperationStore otherStore{other};
  for (uint64_t amount = 1; amount <= 20; ++amount) {
    const auto original = f.transfer(amount);
    const auto id = f.store.keep(original, "admin", "a.ppop").value().meta.id;
    const auto aliceCopy = f.signedBy(original, true, false);
    const auto bobCopy = f.signedBy(original, false, true);
    pp::Roe<Kept> byAlice = pp::Error("not run"), byBob = pp::Error("not run");
    std::thread first([&] { byAlice = f.store.keep(aliceCopy, "admin", "alice.ppop"); });
    std::thread second([&] { byBob = otherStore.keep(bobCopy, "wallet", "bob.ppop"); });
    first.join();
    second.join();
    ASSERT_TRUE(byAlice) << byAlice.error().message;
    ASSERT_TRUE(byBob) << byBob.error().message;
    const auto opened = f.store.open(id);
    ASSERT_TRUE(opened);
    EXPECT_TRUE(opened.value().review.signatures.complete()) << "amount " << amount;
    EXPECT_EQ(opened.value().meta.copies.size(), 2u);
  }
}

TEST(OperationStoreTest, AVaultKeepsAThousandEntriesAtMost) {
  Fixture f;
  const auto original = f.transfer();
  ASSERT_TRUE(f.store.keep(original, "admin", "a.ppop"));
  for (size_t n = 1; n < OperationStore::kMaxEntries; ++n) {
    std::ofstream(f.rawEntryPath(hexId(n)));
  }
  auto refused = f.store.keep(f.transfer(2), "admin", "b.ppop");
  ASSERT_FALSE(refused);
  EXPECT_NE(refused.error().message.find("remove one"), std::string::npos);
  EXPECT_EQ(f.store.keep(f.signedBy(original, true, false), "admin", "alice.ppop").value().added, 1u)
      << "an entry kept already still takes its signatures";

  const auto listed = f.store.list();
  EXPECT_EQ(listed.entries.size(), 1u) << "the others are not entries";
  EXPECT_EQ(listed.unread.size(), OperationStore::kMaxEntries - 1);
  EXPECT_TRUE(listed.problem.empty());
  ASSERT_TRUE(f.store.remove(hexId(1)));
  EXPECT_TRUE(f.store.keep(f.transfer(2), "admin", "b.ppop"));
}

TEST(OperationStoreTest, AnEntryLongerThanTheLimitIsNotRead) {
  Fixture f;
  ASSERT_TRUE(f.store.keep(f.transfer(), "admin", "a.ppop"));
  const auto id = hexId(7);
  std::ofstream(f.rawEntryPath(id)) << "x";
  std::filesystem::resize_file(f.rawEntryPath(id), OperationStore::kMaxEntryBytes + 4096);
  auto opened = f.store.open(id);
  ASSERT_FALSE(opened);
  EXPECT_NE(opened.error().message.find("longer than"), std::string::npos);
  const auto listed = f.store.list();
  EXPECT_EQ(listed.entries.size(), 1u);
  ASSERT_EQ(listed.unread.size(), 1u);
  EXPECT_EQ(listed.unread[0].id, id);
  EXPECT_NE(listed.unread[0].problem.find("longer than"), std::string::npos);
  EXPECT_FALSE(listed.unread[0].newer);
  ASSERT_TRUE(f.store.remove(id)) << "a damaged entry can be cleared";
  EXPECT_TRUE(f.store.list().unread.empty());
}

TEST(OperationStoreTest, ExportWritesEverySignatureKeptToANewFile) {
  Fixture f;
  const auto original = f.transfer();
  const auto id = f.store.keep(original, "admin", "a.ppop").value().meta.id;
  ASSERT_TRUE(f.store.keep(f.signedBy(original, true, false), "admin", "alice.ppop"));
  ASSERT_TRUE(f.store.keep(f.signedBy(original, false, true), "admin", "bob.ppop"));
  ASSERT_TRUE(f.store.exportTo(id, f.dir / "merged.ppop"));
  EXPECT_TRUE(op::check(op::load(f.dir / "merged.ppop").value()).complete());
  EXPECT_FALSE(f.store.exportTo(id, f.dir / "merged.ppop")) << "an existing file is not replaced";
}

TEST(OperationStoreTest, ASubmittedEntryStaysAsHistory) {
  Fixture f;
  const auto original = f.transfer();
  const auto id = f.store.keep(f.signedBy(original, true, true), "admin", "a.ppop").value().meta.id;
  ASSERT_TRUE(f.store.markSubmitted(id, 42));
  const auto entry = f.store.open(id).value().meta;
  EXPECT_EQ(entry.status, OperationStatus::Submitted);
  EXPECT_EQ(entry.block, 42u);
  EXPECT_GT(entry.submittedAt, 0);
  EXPECT_TRUE(f.store.open(id).value().review.signatures.complete());
  EXPECT_FALSE(f.store.markSubmitted(hexId(1), 1)) << "no such entry";
}

TEST(OperationStoreTest, ALockedVaultKeepsAndOpensNothing) {
  Fixture f;
  const auto original = f.transfer();
  const auto id = f.store.keep(original, "admin", "a.ppop").value().meta.id;
  f.vault.lock();
  EXPECT_FALSE(f.store.keep(f.transfer(2), "admin", "b.ppop"));
  EXPECT_FALSE(f.store.list().problem.empty());
  EXPECT_FALSE(f.store.open(id));
  EXPECT_FALSE(f.store.markSubmitted(id, 1));
  EXPECT_FALSE(f.store.remove(id));
  ASSERT_TRUE(f.vault.unlock(kPassphrase));
  EXPECT_EQ(f.store.list().entries.size(), 1u);
}

TEST(OperationStoreTest, ABackupCarriesTheEntriesAndTheirSignatures) {
  Fixture f;
  const auto original = f.transfer();
  const auto id = f.store.keep(original, "admin", "a.ppop").value().meta.id;
  ASSERT_TRUE(f.store.keep(f.signedBy(original, true, false), "admin", "alice.ppop"));
  ASSERT_TRUE(f.vault.exportBackup(f.dir / "backup.bin", "the backup passphrase"));

  Vault restored{f.dir / "restored", KdfLimits::minimum()};
  ASSERT_TRUE(restored.create(kPassphrase));
  ASSERT_TRUE(restored.importBackup(f.dir / "backup.bin", "the backup passphrase"));
  OperationStore store{restored};
  const auto listed = store.list();
  ASSERT_EQ(listed.entries.size(), 1u);
  EXPECT_EQ(listed.entries[0].meta.id, id);
  EXPECT_EQ(listed.entries[0].meta.copies.size(), 1u);
  EXPECT_EQ(store.open(id).value().review.signatures.signedBy.size(), 1u);
}

TEST(OperationStoreTest, RemoveDeletesTheEntry) {
  Fixture f;
  const auto kept = f.store.keep(f.transfer(1), "admin", "a.ppop").value().meta.id;
  const auto gone = f.store.keep(f.transfer(2), "admin", "b.ppop").value().meta.id;
  ASSERT_TRUE(f.store.remove(gone));
  EXPECT_FALSE(f.store.open(gone));
  EXPECT_FALSE(f.store.remove(gone));
  EXPECT_EQ(f.vault.readFile(f.entryName(gone)).value(), "");
  EXPECT_TRUE(f.store.open(kept));
}

TEST(OperationStoreTest, AVaultWithoutOperationsListsNone) {
  Fixture f;
  EXPECT_FALSE(std::filesystem::exists(f.dir / "vault/files"));
  const auto listed = f.store.list();
  EXPECT_TRUE(listed.entries.empty());
  EXPECT_TRUE(listed.problem.empty());
}

TEST(OperationStoreTest, TheIdIgnoresSignaturesOnly) {
  Fixture f;
  const auto original = f.transfer();
  EXPECT_EQ(operationDigest(original), operationDigest(f.signedBy(original, true, true)));
  const auto differs = [&](const char *field, const std::function<void(op::Operation &)> &change) {
    auto changed = original;
    change(changed);
    EXPECT_NE(operationDigest(original), operationDigest(changed)) << field;
  };
  differs("networkId", [](op::Operation &o) { o.networkId = "other-net"; });
  differs("genesisHash", [](op::Operation &o) { o.genesisHash = std::string(32, '\x01'); });
  differs("record type", [](op::Operation &o) { o.record.type += 1; });
  differs("record data", [](op::Operation &o) { o.record.data.back() ^= 1; });
  differs("a record after it", [](op::Operation &o) { o.moreRecords.push_back(o.record); });
  differs("signers' account", [](op::Operation &o) { o.signers.account = 9; });
  differs("no signers' account", [](op::Operation &o) { o.signers.account.reset(); });
  differs("minSignatures", [](op::Operation &o) { o.signers.minSignatures = 1; });
  differs("a public key", [&](op::Operation &o) { o.signers.publicKeys[1] = f.aliceKey.publicKey; });
  differs("notes", [](op::Operation &o) { o.notes = "other"; });
  differs("createdAt", [](op::Operation &o) { o.createdAt += 1; });
  differs("program", [](op::Operation &o) { o.program = 9; });
  differs("configBefore", [](op::Operation &o) { o.configBefore = "x"; });
}
