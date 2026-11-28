// The signing log (projects/operator-app OP005): what a vault's keys signed, kept in the vault.
#include "core/SigningLog.h"
#include "TempDir.h"

#include <gtest/gtest.h>

using namespace apps;

namespace {

SignedBody body(uint64_t sequence, const std::string &digest, const std::string &key = "key-1") {
  return {.service = "relay-id", .kind = "relay-certificate", .sequence = sequence, .digest = digest, .keyId = key,
          .signedAt = 1700000000};
}

TEST(SigningLogTest, ItIsKeptInTheVaultAndComesBackTheSame) {
  test::TempDir dir;
  Vault vault{dir / "vault", KdfLimits::minimum()};
  ASSERT_TRUE(vault.create("a passphrase here"));
  auto log = SigningLog::load(vault);
  ASSERT_TRUE(log);
  EXPECT_TRUE(log->entries().empty());
  ASSERT_TRUE(log->record(body(1, "aa")));
  ASSERT_TRUE(log->record(body(2, "bb")));
  ASSERT_TRUE(log->save(vault));

  vault.lock();
  EXPECT_FALSE(SigningLog::load(vault)) << "a locked vault is not read";
  ASSERT_TRUE(vault.unlock("a passphrase here"));
  auto back = SigningLog::load(vault);
  ASSERT_TRUE(back);
  ASSERT_EQ(back->entries().size(), 2u);
  EXPECT_EQ(back->entries()[1].sequence, 2u);
  EXPECT_EQ(back->entries()[1].digest, "bb");
  EXPECT_EQ(back->entries()[1].keyId, "key-1");
}

TEST(SigningLogTest, AnotherBodyAtASequenceSignedConflicts) {
  SigningLog log;
  ASSERT_TRUE(log.record(body(1, "aa")));
  const auto conflict = log.conflict("relay-id", "relay-certificate", 1, "bb");
  ASSERT_TRUE(conflict);
  EXPECT_EQ(conflict->digest, "aa");
  EXPECT_FALSE(log.record(body(1, "bb", "key-2"))) << "any key of the vault: the body at the sequence is the vault's";
  EXPECT_FALSE(log.conflict("relay-id", "relay-certificate", 1, "aa")) << "the same body";
  EXPECT_FALSE(log.conflict("another-relay", "relay-certificate", 1, "bb")) << "another service";
  EXPECT_FALSE(log.conflict("relay-id", "relay-certificate", 2, "bb")) << "another sequence";
  ASSERT_TRUE(log.record(body(1, "aa")));
  EXPECT_EQ(log.entries().size(), 1u) << "the same body by the same key once";
  ASSERT_TRUE(log.record(body(1, "aa", "key-2")));
  EXPECT_EQ(log.entries().size(), 2u) << "the same body by another key of the vault";
}

} // namespace
