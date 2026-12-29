// A vault key to a key backup and into another vault: what lets a person move their key between wallets.
#include "core/KeyBackups.h"
#include "TempDir.h"

#include "ledger/common/Utilities.h"

#include <gtest/gtest.h>

using namespace apps;

TEST(KeyBackupsTest, ANewBackupPassphraseIsAsciiButAnOldOneStillOpens) {
  const std::string chinese = "\xe4\xbd\xa0\xe5\xa5\xbd\xe4\xb8\x96\xe7\x95\x8c\xe5\xaf\x86\xe7\xa0\x81\xe5\xa4\xa7\xe5\xae\xb6";
  test::TempDir dir;
  Vault from(dir / "from", KdfLimits::minimum());
  Vault to(dir / "to", KdfLimits::minimum());
  ASSERT_TRUE(from.create("first vault passphrase"));
  ASSERT_TRUE(to.create("second vault passphrase"));
  auto key = from.generateKey("savings", Role::Owner).value();
  const auto limits = pp::ledger::operation::KeyBackupLimits::minimum();
  EXPECT_FALSE(exportKeyBackup(from, key.id, chinese, limits));

  // A file made elsewhere under a non-ASCII passphrase.
  auto made = from.withPrivateKey(key.id, [&](const std::string &privateKey) -> pp::Roe<void> {
    auto json = pp::ledger::operation::keyBackupToJson({key.label, key.publicKey, privateKey}, chinese, limits);
    if (!json) {
      return json.error();
    }
    auto imported = importKeyBackup(to, json.value(), chinese, Role::Owner);
    if (!imported) {
      return imported.error();
    }
    return {};
  });
  EXPECT_TRUE(made) << made.error().message;
}

TEST(KeyBackupsTest, AKeyMovesBetweenVaultsThroughABackup) {
  test::TempDir dir;
  Vault from(dir / "from", KdfLimits::minimum());
  Vault to(dir / "to", KdfLimits::minimum());
  ASSERT_TRUE(from.create("first vault passphrase"));
  ASSERT_TRUE(to.create("second vault passphrase"));
  auto key = from.generateKey("savings", Role::Owner);
  ASSERT_TRUE(key);

  EXPECT_FALSE(exportKeyBackup(from, key.value().id, "short", pp::ledger::operation::KeyBackupLimits::minimum()));
  auto json = exportKeyBackup(from, key.value().id, "a backup passphrase", pp::ledger::operation::KeyBackupLimits::minimum());
  ASSERT_TRUE(json) << json.error().message;
  EXPECT_EQ(pp::ledger::operation::keyBackupPublicKey(json.value()).value(), key.value().publicKey);

  EXPECT_FALSE(importKeyBackup(to, json.value(), "not the passphrase", Role::Owner));
  auto imported = importKeyBackup(to, json.value(), "a backup passphrase", Role::Owner);
  ASSERT_TRUE(imported) << imported.error().message;
  EXPECT_EQ(imported.value().publicKey, key.value().publicKey);
  EXPECT_EQ(imported.value().label, "savings");
  // The same key: what one vault signs, the other's key verifies — and the other signs too.
  auto signature = to.sign(imported.value().id, "message");
  ASSERT_TRUE(signature);
  EXPECT_TRUE(pp::ledger::utl::mlDsaVerify(key.value().publicKey, "message", signature.value()));
}
