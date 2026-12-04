// Key cards and the address book: names for keys, exchanged as files, kept in the vault.
#include "core/AddressBook.h"
#include "core/KeyCard.h"
#include "TempDir.h"

#include "ledger/common/Utilities.h"

#include <gtest/gtest.h>

using namespace apps;

namespace {

constexpr int64_t kNowMs = 1796342400000;

struct Holder {
  pp::ledger::utl::MlDsaKeyPair pair = pp::ledger::utl::mlDsaGenerate().value();
  KeyCardSignFn sign() const {
    return [this](const std::string &message) { return pp::ledger::utl::mlDsaSign(pair.privateKey, message); };
  }
};

} // namespace

TEST(KeyCardTest, ACardSignedByItsKeyReadsBackAsThatKey) {
  test::TempDir dir;
  Holder alice;
  KeyCard card{"Alice", Role::Recovery, alice.pair.publicKey};
  const std::string path = dir / "alice.ppcard";
  ASSERT_TRUE(saveKeyCard(card, alice.sign(), path));
  EXPECT_FALSE(saveKeyCard(card, alice.sign(), path));
  auto back = loadKeyCard(path);
  ASSERT_TRUE(back) << back.error().message;
  EXPECT_EQ(back.value(), card);

  auto json = keyCardJson(card, alice.sign(), kNowMs);
  ASSERT_TRUE(json) << json.error().message;
  EXPECT_NE(json.value().find("\"format\": \"pp-card\""), std::string::npos);
  EXPECT_TRUE(keyCardFromJson(json.value(), kNowMs, Role::Recovery));
  EXPECT_FALSE(keyCardFromJson(json.value(), kNowMs, Role::Admin));
  EXPECT_FALSE(keyCardFromJson("{\"format\": \"something else\"}", kNowMs));
}

TEST(KeyCardTest, ACardRenamedOrSignedByAnotherKeyHoldsNoKey) {
  Holder alice;
  Holder mallory;
  KeyCard card{"Alice", Role::Admin, alice.pair.publicKey};

  auto renamed = keyCardJson(card, alice.sign(), kNowMs);
  ASSERT_TRUE(renamed);
  renamed.value().replace(renamed.value().find("\"Alice\""), 7, "\"Alica\"");
  EXPECT_FALSE(keyCardFromJson(renamed.value(), kNowMs));

  EXPECT_FALSE(keyCardJson(card, mallory.sign(), kNowMs));
}

TEST(KeyCardTest, AKeyCardSavedBeforeThePpcardIsRefused) {
  Holder bob;
  const std::string json = "{\"format\": \"pp-ledger-apps-keycard\", \"version\": 1, \"name\": \"Bob\", "
                           "\"role\": \"beacon\", \"publicKey\": \"" +
                           pp::ledger::utl::hexEncode(bob.pair.publicKey) +
                           "\", \"fingerprint\": \"0000-0000-0000-0000\"}";
  auto back = keyCardFromJson(json, kNowMs, Role::Beacon);
  ASSERT_FALSE(back);
  EXPECT_NE(back.error().message.find("not signed by its holder"), std::string::npos);
}

TEST(KeyCardTest, ACardWhoseKeyIsDroppedSaysWhy) {
  Holder alice;
  auto json = keyCardJson({"Alice", Role::Owner, alice.pair.publicKey}, alice.sign(), kNowMs);
  ASSERT_TRUE(json);
  // Renamed after signing, beside an entry that still holds: the key is dropped, and the reason given.
  std::string renamed = json.value();
  renamed.replace(renamed.find("\"Alice\""), 7, "\"Alica\"");
  const std::string account = R"({"type": "ledger-account", "network_id": "pp-testnet-1", "account": "7"},)";
  renamed.insert(renamed.find('{', renamed.find("\"entries\"")), account);
  auto read = keyCardFromJson(renamed, kNowMs);
  ASSERT_FALSE(read);
  EXPECT_EQ(read.error().message,
            "The card holds no key these apps use (entry 2 (ledger-key): the signature does not verify)");

  // Its only entry dropped, the card itself is refused, with the same why (pp-cpp-core's reader).
  std::string alone = json.value();
  alone.replace(alone.find("\"Alice\""), 7, "\"Alica\"");
  auto refused = keyCardFromJson(alone, kNowMs);
  ASSERT_FALSE(refused);
  EXPECT_NE(refused.error().message.find("entry 1 (ledger-key): the signature does not verify"), std::string::npos)
      << refused.error().message;
}

TEST(KeyCardTest, AKeysNameIsOneACardCanCarry) {
  EXPECT_TRUE(isKeyCardName("Alice — reserve"));
  EXPECT_FALSE(isKeyCardName(""));
  EXPECT_FALSE(isKeyCardName(std::string(65, 'a')));
  EXPECT_FALSE(isKeyCardName("Alice\nreserve"));
}

TEST(KeyCardTest, TheAddressBookKeepsNamesInTheVault) {
  test::TempDir dir;
  Vault vault(dir / "vault", KdfLimits::minimum());
  ASSERT_TRUE(vault.create("correct horse battery"));
  const std::string alice = pp::ledger::utl::mlDsaGenerate().value().publicKey;
  const std::string bob = pp::ledger::utl::mlDsaGenerate().value().publicKey;
  auto book = AddressBook::load(vault);
  ASSERT_TRUE(book);
  EXPECT_TRUE(book.value().cards().empty());
  book.value().put({"Alice", Role::Admin, alice});
  book.value().put({"Bob", Role::Reserve, bob});
  book.value().put({"Alice B.", Role::Admin, alice}); // same key: renamed
  ASSERT_TRUE(book.value().save(vault));

  auto again = AddressBook::load(vault);
  ASSERT_TRUE(again);
  ASSERT_EQ(again.value().cards().size(), 2u);
  EXPECT_EQ(again.value().find(alice)->name, "Alice B.");
  EXPECT_EQ(again.value().find(bob)->role, Role::Reserve);
  EXPECT_TRUE(again.value().remove(bob));
  EXPECT_FALSE(again.value().find(bob));
}
