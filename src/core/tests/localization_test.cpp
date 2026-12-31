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

TEST(LocalizationTest, ChineseHasNoSpaceBetweenChineseWordsAndOneBesideLatinAndDigits) {
  EXPECT_EQ(apps::i18n::spacedFor("zh-Hans", "从 储备 向 注册方 发送 5 PP 代币"), "从储备向注册方发送 5 PP 代币");
  EXPECT_EQ(apps::i18n::spacedFor("zh-Hans", "从 issuer (7) 发送"), "从 issuer (7) 发送") << "beside Latin, kept";
  EXPECT_EQ(apps::i18n::spacedFor("zh-Hans", "账户 3 的恢复"), "账户 3 的恢复") << "beside digits, kept";
  EXPECT_EQ(apps::i18n::spacedFor("zh-Hans", "手续费 （由账户支付）"), "手续费（由账户支付）") << "full-width punctuation";
  EXPECT_EQ(apps::i18n::spacedFor("zh-Hans", "a  b → c  [已更改]"), "a  b → c  [已更改]") << "other spaces as written";
  EXPECT_EQ(apps::i18n::spacedFor("en", "Send 5 from Reserve"), "Send 5 from Reserve");
  const std::string name = std::string(apps::i18n::kValueOpen) + "王 小明" + apps::i18n::kValueClose;
  EXPECT_EQ(apps::i18n::spacedFor("zh-Hans", "从 " + name + " 发送"), "从王 小明发送")
      << "a value reads as written; the joins round it go by its first and last characters";
  EXPECT_EQ(apps::i18n::spacedFor("en", "from " + name), "from 王 小明") << "the marks go in any language";
  // A mark is its exact bytes: a longer spelling of the same code point inside a value is the value's own text.
  for (const std::string &longer : {std::string("\xF0\x8E\x80\x81"), std::string("\xF0\x8E\x80\x80")}) {
    const std::string value = longer + "王 小明";
    const std::string held = std::string(apps::i18n::kValueOpen) + value + apps::i18n::kValueClose;
    EXPECT_EQ(apps::i18n::spacedFor("zh-Hans", "从 " + held + " 发送"), "从 " + value + "发送")
        << "the value as written, its space too";
  }
  EXPECT_EQ(apps::i18n::spacedFor("zh-Hans", "从 \xE0\x80\xA0 发送"), "从 \xE0\x80\xA0 发送")
      << "a longer spelling is never read as a character it was not written as";
  EXPECT_EQ(apps::i18n::spacedFor("zh-Hans", std::string("\xE4 \xE4")), std::string("\xE4 \xE4")) << "a broken byte reads as itself";
}
