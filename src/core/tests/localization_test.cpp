#include "core/Localization.h"

#include "core/AtomicFile.h"

#include <gtest/gtest.h>

#include <filesystem>

#include <unistd.h>

using namespace apps::i18n;

namespace {

std::string catalogJson(const std::string &locale, const std::string &strings) {
  return R"({"schema_version": 1, "locale": ")" + locale + R"(", "strings": {)" + strings + "}}";
}

Catalog twoLanguages() {
  return Catalog("zh-Hans", {{"vault.unlock", "解锁"}, {"send.holds", "持有 {balance}（已验证）。"}},
                 {{"vault.unlock", "Unlock"},
                  {"send.holds", "It holds {balance} (proven)."},
                  {"vault.only_english", "Only in English"},
                  {"markup", "Fish & chips <b> \"quoted\""}});
}

} // namespace

TEST(LocalizationTest, ACatalogIsReadAndAnyOtherShapeIsRefused) {
  auto texts = readCatalog(catalogJson("zh-Hans", R"("common.ok": "好")"), "zh-Hans");
  ASSERT_TRUE(texts) << texts.error().message;
  EXPECT_EQ(texts.value().at("common.ok"), "好");

  EXPECT_FALSE(readCatalog("not json", "en"));
  EXPECT_FALSE(readCatalog(R"({"schema_version": 2, "locale": "en", "strings": {}})", "en")) << "another schema";
  EXPECT_FALSE(readCatalog(catalogJson("en", R"("common.ok": "OK")"), "zh-Hans")) << "another locale's file";
  EXPECT_FALSE(readCatalog(R"({"schema_version": 1, "locale": "en"})", "en")) << "no strings";
  EXPECT_FALSE(readCatalog(catalogJson("en", R"("common.ok": "")"), "en")) << "an empty text";
  EXPECT_FALSE(readCatalog(catalogJson("en", R"("common.ok": 1)"), "en")) << "not a text";
}

TEST(LocalizationTest, ACatalogHoldingABindingIsRefused) {
  // A catalog is plain text: "{{" would let a translation bind a model's value of its own.
  EXPECT_FALSE(readCatalog(catalogJson("en", R"("send.holds": "It holds {{balance}}.")"), "en"));
}

TEST(LocalizationTest, AKeyMissingInTheLanguageShowsEnglishNeverTheKeyOrNothing) {
  const Catalog catalog = twoLanguages();
  EXPECT_EQ(catalog.text("vault.unlock"), "解锁");
  EXPECT_EQ(catalog.text("vault.only_english"), "Only in English");
  EXPECT_EQ(catalog.text("nowhere.at_all"), "nowhere.at_all") << "only a key no catalog has, which the check refuses";
}

TEST(LocalizationTest, PlaceholdersTakeTheirValues) {
  const Catalog catalog = twoLanguages();
  EXPECT_EQ(catalog.text("send.holds", {{"balance", "1.5 PP 代币"}}), "持有 1.5 PP 代币（已验证）。");
  EXPECT_EQ(catalog.text("send.holds", {}), "持有 {balance}（已验证）。") << "no value: as written";
  EXPECT_EQ(catalog.text("send.holds", {{"balance", "{other}"}}), "持有 {other}（已验证）。") << "a value: as typed";
}

TEST(LocalizationTest, AViewTakesItsTextEscapedAndItsPlaceholdersAsBindings) {
  const Catalog catalog = twoLanguages();
  EXPECT_EQ(localizeView("<button>{{i18n:vault.unlock}}</button>", catalog), "<button>解锁</button>");
  EXPECT_EQ(localizeView("<p>{{i18n:send.holds}}</p>", catalog), "<p>持有 {{balance}}（已验证）。</p>");
  EXPECT_EQ(localizeView("<p>{{i18n:markup}}</p>", catalog), "<p>Fish &amp; chips &lt;b&gt; &quot;quoted&quot;</p>");
  EXPECT_EQ(localizeView(R"(<input placeholder="{{i18n:markup}}"/>)", catalog),
            R"(<input placeholder="Fish &amp; chips &lt;b&gt; &quot;quoted&quot;"/>)")
      << "an attribute: its quote escaped too";
  EXPECT_EQ(localizeView("<p>{{i18n:vault.only_english}}</p>", catalog), "<p>Only in English</p>");
}

TEST(LocalizationTest, AViewsOwnBindingsAndBracesAreLeftAsWritten) {
  const Catalog catalog = twoLanguages();
  const std::string rml = "<p>{{balance}} {not a placeholder} {{i18n:unclosed</p>";
  EXPECT_EQ(localizeView(rml, catalog), rml);
}

TEST(LocalizationTest, TheLanguageIsTheChosenOneElseTheSystemsElseEnglish) {
  EXPECT_EQ(resolveLanguage("zh-Hans", {"en-US"}), "zh-Hans");
  EXPECT_EQ(resolveLanguage("en", {"zh-CN"}), "en");
  EXPECT_EQ(resolveLanguage("system", {"zh_CN"}), "zh-Hans");
  EXPECT_EQ(resolveLanguage("system", {"zh"}), "zh-Hans");
  EXPECT_EQ(resolveLanguage("system", {"zh-Hans-SG"}), "zh-Hans");
  EXPECT_EQ(resolveLanguage("system", {"zh-TW", "en-GB"}), "en") << "Traditional Chinese is not shipped";
  EXPECT_EQ(resolveLanguage("system", {"fr-FR", "zh-CN"}), "zh-Hans") << "the first shipped one";
  EXPECT_EQ(resolveLanguage("system", {"fr-FR"}), "en");
  EXPECT_EQ(resolveLanguage("klingon", {}), "en");
}

TEST(LocalizationTest, TheChosenLanguageIsKeptBesideTheOtherSettings) {
  const auto dir = std::filesystem::temp_directory_path() / ("pp-apps-i18n-" + std::to_string(::getpid()));
  std::filesystem::remove_all(dir);
  const std::string path = (dir / "settings.json").string();
  EXPECT_EQ(keptLanguage(path), "system") << "no file yet";
  ASSERT_TRUE(keepLanguage(path, "zh-Hans"));
  EXPECT_EQ(keptLanguage(path), "zh-Hans");
  ASSERT_TRUE(keepLanguage(path, "en"));
  EXPECT_EQ(keptLanguage(path), "en");
  EXPECT_FALSE(keepLanguage(path, "fr")) << "only what the reader knows";
  EXPECT_FALSE(keepLanguage(path, ""));
  EXPECT_EQ(keptLanguage(path), "en") << "a refused choice leaves the kept one";
  ASSERT_TRUE(keepLanguage(path, "system"));
  EXPECT_EQ(keptLanguage(path), "system");

  // A language no app ships, kept by a later version or a hand edit, reads as "system".
  ASSERT_TRUE(apps::writeFileAtomic(path, R"({"language":"fr","other":"kept"})"));
  EXPECT_EQ(keptLanguage(path), "system");
  ASSERT_TRUE(keepLanguage(path, "en"));
  EXPECT_EQ(keptLanguage(path), "en");
  EXPECT_NE(apps::readFile(path).value().find("\"other\":\"kept\""), std::string::npos) << "its other settings stay";

  // A settings file that is there but does not read is never written over.
  std::filesystem::remove_all(dir);
  std::filesystem::create_directories(std::filesystem::path(path) / "inside");
  EXPECT_EQ(keptLanguage(path), "system");
  EXPECT_FALSE(keepLanguage(path, "zh-Hans"));
  EXPECT_TRUE(std::filesystem::is_directory(std::filesystem::path(path) / "inside"));
  std::filesystem::remove_all(dir);

  // A link to a file not there now (a drive not mounted yet): not read, so not written over either.
  std::filesystem::create_directories(dir);
  std::error_code linkError;
  std::filesystem::create_symlink(dir / "elsewhere" / "settings.json", path, linkError);
  if (!linkError) { // some systems let only an administrator make one
    EXPECT_FALSE(keepLanguage(path, "zh-Hans"));
    EXPECT_TRUE(std::filesystem::is_symlink(path));
  }
  std::filesystem::remove_all(dir);
}

// English is built in: a screen or a test reads it with no catalog loaded and no asset at hand.
TEST(LocalizationTest, EnglishIsBuiltIn) {
  EXPECT_EQ(englishTexts().at("common.cancel"), "Cancel");
  EXPECT_EQ(catalog().text("common.cancel"), "Cancel");
}
