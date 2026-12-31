// The vault: a passphrase unlocks it, keys stay in it, a backup restores them elsewhere.
#include "core/Vault.h"
#include "TempDir.h"

#include "ledger/common/Utilities.h"

#include <gtest/gtest.h>

#include <filesystem>
#include <fstream>
#include <sys/stat.h>

using namespace apps;

namespace {

constexpr const char *kPassphrase = "correct horse battery";

std::string fileBytes(const std::string &path) {
  std::ifstream in(path, std::ios::binary);
  return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
}

} // namespace

TEST(VaultTest, APassphraseUnlocksItAndNoOtherDoes) {
  test::TempDir dir;
  {
    Vault vault(dir / "vault", KdfLimits::minimum());
    EXPECT_FALSE(vault.exists());
    EXPECT_FALSE(vault.create("short"));
    ASSERT_TRUE(vault.create(kPassphrase));
    EXPECT_TRUE(vault.isUnlocked());
    EXPECT_FALSE(vault.create(kPassphrase)); // one vault per directory
  }
  Vault vault(dir / "vault", KdfLimits::minimum());
  EXPECT_TRUE(vault.exists());
  EXPECT_FALSE(vault.isUnlocked());
  EXPECT_FALSE(vault.keys());
  EXPECT_FALSE(vault.unlock("not the passphrase"));
  EXPECT_FALSE(vault.isUnlocked());
  ASSERT_TRUE(vault.unlock(kPassphrase));
  EXPECT_TRUE(vault.isUnlocked());
  vault.lock();
  EXPECT_FALSE(vault.isUnlocked());
}

TEST(VaultTest, KeysStayInTheVaultEncryptedAndSign) {
  test::TempDir dir;
  Vault vault(dir / "vault", KdfLimits::minimum());
  ASSERT_TRUE(vault.create(kPassphrase));
  auto key = vault.generateKey("Alice reserve", Role::Reserve);
  ASSERT_TRUE(key) << key.error().message;
  EXPECT_EQ(key.value().id.size(), 16u);
  EXPECT_EQ(key.value().publicKey.size(), pp::ledger::utl::kMlDsaPublicKeyBytes);

  auto signature = vault.sign(key.value().id, "message");
  ASSERT_TRUE(signature);
  EXPECT_TRUE(pp::ledger::utl::mlDsaVerify(key.value().publicKey, "message", signature.value()));

  // On disk: owner-only, and neither the label nor the private key in clear.
  const std::string path = dir / ("vault/keys/" + key.value().id + ".key");
  struct stat st {};
  ASSERT_EQ(::stat(path.c_str(), &st), 0);
  EXPECT_EQ(st.st_mode & 0777, 0600);
  const std::string bytes = fileBytes(path);
  EXPECT_EQ(bytes.find("Alice"), std::string::npos);
  EXPECT_EQ(bytes.find("privateKey"), std::string::npos);

  // Another session lists it after unlocking.
  Vault again(dir / "vault", KdfLimits::minimum());
  ASSERT_TRUE(again.unlock(kPassphrase));
  auto keys = again.keys();
  ASSERT_TRUE(keys);
  ASSERT_EQ(keys.value().size(), 1u);
  EXPECT_EQ(keys.value()[0].label, "Alice reserve");
  EXPECT_EQ(keys.value()[0].role, Role::Reserve);
  EXPECT_EQ(keys.value()[0].publicKey, key.value().publicKey);
}

TEST(VaultTest, AKeyFileMovedToAnotherNameDoesNotOpen) {
  test::TempDir dir;
  Vault vault(dir / "vault", KdfLimits::minimum());
  ASSERT_TRUE(vault.create(kPassphrase));
  auto a = vault.generateKey("a", Role::Admin).value();
  auto b = vault.generateKey("b", Role::Admin).value();
  std::filesystem::copy_file(dir / ("vault/keys/" + a.id + ".key"), dir / ("vault/keys/" + b.id + ".key"),
                             std::filesystem::copy_options::overwrite_existing);
  EXPECT_TRUE(vault.key(a.id));
  EXPECT_FALSE(vault.key(b.id));
  EXPECT_FALSE(vault.sign(b.id, "m"));
}

TEST(VaultTest, ImportTakesOnlyAKeyPair) {
  test::TempDir dir;
  Vault vault(dir / "vault", KdfLimits::minimum());
  ASSERT_TRUE(vault.create(kPassphrase));
  auto pair = pp::ledger::utl::mlDsaGenerate().value();
  auto other = pp::ledger::utl::mlDsaGenerate().value();
  EXPECT_FALSE(vault.importKey("mismatch", Role::Admin, pair.privateKey, other.publicKey));
  auto imported = vault.importKey("keygen", Role::Admin, pair.privateKey, pair.publicKey);
  ASSERT_TRUE(imported) << imported.error().message;
  EXPECT_FALSE(vault.importKey("again", Role::Admin, pair.privateKey, pair.publicKey));
  auto signature = vault.sign(imported.value().id, "m");
  ASSERT_TRUE(signature);
  EXPECT_TRUE(pp::ledger::utl::mlDsaVerify(pair.publicKey, "m", signature.value()));
}

TEST(VaultTest, ChangingThePassphraseKeepsTheKeys) {
  test::TempDir dir;
  Vault vault(dir / "vault", KdfLimits::minimum());
  ASSERT_TRUE(vault.create(kPassphrase));
  auto key = vault.generateKey("k", Role::Registrar).value();
  EXPECT_FALSE(vault.changePassphrase("wrong passphrase", "a new passphrase"));
  ASSERT_TRUE(vault.changePassphrase(kPassphrase, "a new passphrase"));
  Vault again(dir / "vault", KdfLimits::minimum());
  EXPECT_FALSE(again.unlock(kPassphrase));
  ASSERT_TRUE(again.unlock("a new passphrase"));
  EXPECT_TRUE(again.key(key.id));
}

TEST(VaultTest, ANewPassphraseIsPrintableAsciiOfEnoughLength) {
  EXPECT_TRUE(Vault::passphraseProblem("correct horse battery").empty());
  EXPECT_TRUE(Vault::passphraseProblem("ten  spaces!").empty());
  EXPECT_TRUE(Vault::passphraseProblem("~~~~~~~~~~").empty());
  EXPECT_FALSE(Vault::passphraseProblem("short").empty());
  EXPECT_FALSE(Vault::passphraseProblem("\xe4\xbd\xa0\xe5\xa5\xbd\xe4\xb8\x96\xe7\x95\x8c\xe5\xaf\x86\xe7\xa0\x81").empty()); // Chinese
  EXPECT_FALSE(Vault::passphraseProblem("correct horse batt\xc3\xa9ry").empty());
  EXPECT_FALSE(Vault::passphraseProblem("correct horse\tbattery").empty());
  EXPECT_FALSE(Vault::passphraseProblem("correct horse\nbattery").empty());
  EXPECT_FALSE(Vault::passphraseProblem(std::string("correct horse\0battery", 21)).empty());
  EXPECT_FALSE(Vault::passphraseProblem("correct horse\x7f battery").empty());
}

TEST(VaultTest, ANonAsciiPassphraseIsRefusedWhereOneIsSet) {
  const std::string chinese = "\xe4\xbd\xa0\xe5\xa5\xbd\xe4\xb8\x96\xe7\x95\x8c\xe5\xaf\x86\xe7\xa0\x81\xe5\xa4\xa7\xe5\xae\xb6";
  test::TempDir dir;
  Vault vault(dir / "vault", KdfLimits::minimum());
  auto created = vault.create(chinese);
  ASSERT_FALSE(created);
  EXPECT_NE(created.error().message.find("printable ASCII"), std::string::npos);
  EXPECT_EQ(created.error().message.find(chinese), std::string::npos); // never echoed
  EXPECT_FALSE(vault.exists());
  ASSERT_TRUE(vault.create(kPassphrase));
  EXPECT_FALSE(vault.changePassphrase(kPassphrase, chinese));
  EXPECT_FALSE(vault.exportBackup(dir / "backup.bin", chinese));
  EXPECT_FALSE(std::filesystem::exists(dir / "backup.bin"));
  Vault again(dir / "vault", KdfLimits::minimum());
  ASSERT_TRUE(again.unlock(kPassphrase)); // the refused change left the vault as it was
}

TEST(VaultTest, UnlockingAndOpeningABackupDoNotCheckThePassphraseRules) {
  // A vault or backup sealed under a non-ASCII passphrase cannot be built through the checked setters; a
  // non-ASCII attempt must still reach the key check and fail as a wrong passphrase, not as a rule violation.
  const std::string chinese = "\xe4\xbd\xa0\xe5\xa5\xbd\xe4\xb8\x96\xe7\x95\x8c\xe5\xaf\x86\xe7\xa0\x81\xe5\xa4\xa7\xe5\xae\xb6";
  test::TempDir dir;
  Vault vault(dir / "vault", KdfLimits::minimum());
  ASSERT_TRUE(vault.create(kPassphrase));
  ASSERT_TRUE(vault.exportBackup(dir / "backup.bin", "the backup passphrase"));
  vault.lock();
  auto unlocked = vault.unlock(chinese);
  ASSERT_FALSE(unlocked);
  EXPECT_EQ(unlocked.error().message.find("ASCII"), std::string::npos);
  EXPECT_NE(unlocked.error().message.find("Wrong passphrase"), std::string::npos);
  ASSERT_TRUE(vault.unlock(kPassphrase));
  auto opened = vault.importBackup(dir / "backup.bin", chinese);
  ASSERT_FALSE(opened);
  EXPECT_EQ(opened.error().message.find("ASCII"), std::string::npos);
  EXPECT_NE(opened.error().message.find("Wrong passphrase"), std::string::npos);
}

TEST(VaultTest, ABackupRestoresKeysAndFilesOnAnotherMachine) {
  test::TempDir dir;
  Vault vault(dir / "vault", KdfLimits::minimum());
  ASSERT_TRUE(vault.create(kPassphrase));
  auto key = vault.generateKey("Admin 1", Role::Admin).value();
  ASSERT_TRUE(vault.writeFile("address-book.json", "{\"cards\": []}"));
  EXPECT_FALSE(vault.exportBackup(dir / "backup.bin", "short"));
  ASSERT_TRUE(vault.exportBackup(dir / "backup.bin", "the backup passphrase"));
  EXPECT_FALSE(vault.exportBackup(dir / "backup.bin", "the backup passphrase")); // never overwritten
  EXPECT_EQ(fileBytes(dir / "backup.bin").find("Admin 1"), std::string::npos);

  Vault restored(dir / "elsewhere", KdfLimits::minimum());
  ASSERT_TRUE(restored.create("another passphrase"));
  EXPECT_FALSE(restored.importBackup(dir / "backup.bin", "not the backup passphrase"));
  auto added = restored.importBackup(dir / "backup.bin", "the backup passphrase");
  ASSERT_TRUE(added) << added.error().message;
  ASSERT_EQ(added.value().size(), 1u);
  EXPECT_EQ(added.value()[0].label, "Admin 1");
  auto signature = restored.sign(key.id, "m");
  ASSERT_TRUE(signature);
  EXPECT_TRUE(pp::ledger::utl::mlDsaVerify(key.publicKey, "m", signature.value()));
  EXPECT_EQ(restored.readFile("address-book.json").value(), "{\"cards\": []}");
  // Again: nothing new.
  EXPECT_TRUE(restored.importBackup(dir / "backup.bin", "the backup passphrase").value().empty());
}

TEST(VaultTest, VaultFilesAreEncryptedAndNamedSafely) {
  test::TempDir dir;
  Vault vault(dir / "vault", KdfLimits::minimum());
  ASSERT_TRUE(vault.create(kPassphrase));
  EXPECT_EQ(vault.readFile("settings.json").value(), "");
  ASSERT_TRUE(vault.writeFile("settings.json", "secret settings"));
  EXPECT_EQ(vault.readFile("settings.json").value(), "secret settings");
  EXPECT_EQ(fileBytes(dir / "vault/files/settings.json").find("secret"), std::string::npos);
  EXPECT_FALSE(vault.writeFile("../escape", "x"));
  EXPECT_FALSE(vault.readFile(".hidden"));
}

TEST(VaultTest, FilesAreListedByPrefixAndRemoved) {
  test::TempDir dir;
  Vault vault(dir / "vault", KdfLimits::minimum());
  ASSERT_TRUE(vault.create(kPassphrase));
  EXPECT_TRUE(vault.listFiles("a-").value().empty()) << "no files directory yet";
  ASSERT_TRUE(vault.writeFile("b-2.json", "two"));
  ASSERT_TRUE(vault.writeFile("a-1.json", "one"));
  ASSERT_TRUE(vault.writeFile("a-0.json", "zero"));
  EXPECT_EQ(vault.listFiles("a-").value(), (std::vector<std::string>{"a-0.json", "a-1.json"}));
  EXPECT_EQ(vault.listFiles("").value().size(), 3u);

  ASSERT_TRUE(vault.removeFile("a-0.json"));
  EXPECT_EQ(vault.readFile("a-0.json").value(), "");
  EXPECT_TRUE(vault.removeFile("a-0.json")) << "none by that name is fine";
  EXPECT_FALSE(vault.removeFile("../vault.bin"));

  vault.lock();
  EXPECT_FALSE(vault.listFiles("a-"));
  EXPECT_FALSE(vault.removeFile("a-1.json"));
}

TEST(VaultTest, AFileLongerThanItsLimitIsNotRead) {
  test::TempDir dir;
  Vault vault(dir / "vault", KdfLimits::minimum());
  ASSERT_TRUE(vault.create(kPassphrase));
  ASSERT_TRUE(vault.writeFile("a-1.json", std::string(100, 'x')));
  EXPECT_EQ(vault.readFile("a-1.json", 100).value(), std::string(100, 'x'));
  auto refused = vault.readFile("a-1.json", 99);
  ASSERT_FALSE(refused);
  EXPECT_NE(refused.error().message.find("longer than 99 bytes"), std::string::npos);
  EXPECT_FALSE(vault.readFile("a-1.json", 0));
  EXPECT_EQ(vault.readFile("absent.json", 0).value(), "") << "an absent file is still none";
}
