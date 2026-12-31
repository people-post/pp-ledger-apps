// pp-ledger's summaries in the apps' languages: every phrase the library says has a template in each shipped
// language with the same placeholders, and a summary is said whole in one language or whole in the library's English.

#include "core/AtomicFile.h"
#include "core/Localization.h"
#include "core/Operations.h"
#include "core/TokenUnits.h"
#include "core/UnitNames.h"
#include "ledger/ledger/AccountIds.h"

#include <gtest/gtest.h>

#include <regex>
#include <set>

namespace {

namespace op = pp::ledger::operation;
using apps::i18n::Catalog;
using apps::i18n::Texts;

std::set<std::string> placeholders(const std::string &text) {
  static const std::regex placeholder(R"(\{([A-Za-z_][A-Za-z0-9_.]*)\})");
  std::set<std::string> names;
  for (auto it = std::sregex_iterator(text.begin(), text.end(), placeholder); it != std::sregex_iterator(); ++it) {
    names.insert((*it)[1].str());
  }
  return names;
}

Texts shipped(const std::string &tag) {
  const auto json = apps::readFile(std::string(APPS_LOCALES_DIR) + "/" + tag + ".json");
  EXPECT_TRUE(json) << tag << ": " << json.error().message;
  auto texts = apps::i18n::readCatalog(json ? json.value() : "", tag);
  EXPECT_TRUE(texts) << tag << ": " << texts.error().message;
  return texts ? texts.value() : Texts{};
}

/** The catalog every screen reads, for one test: English again after it. */
struct UsingCatalog {
  explicit UsingCatalog(Catalog catalog) { apps::i18n::useCatalog(std::move(catalog)); }
  ~UsingCatalog() { apps::i18n::useCatalog(Catalog("en", {}, apps::i18n::englishTexts())); }
};

op::Operation aTransfer() {
  op::Common common;
  common.networkId = "test-net";
  common.signers.account = pp::ledger::AccountIds::ID_RESERVE;
  common.signers.minSignatures = 1;
  common.signers.publicKeys = {std::string(32, 'a')};
  common.window = op::windowFrom(1'800'000'000, 86400);
  common.createdAt = 1'800'000'000;
  common.idempotentId = 77;
  auto made = op::transfer(common, pp::ledger::AccountIds::ID_REGISTRAR, 1'500'000, 1);
  EXPECT_TRUE(made) << made.error().message;
  return made.value();
}

} // namespace

TEST(SummaryWordsTest, EveryLanguageSaysEveryPhraseOfTheLibraryWithItsPlaceholders) {
  std::set<std::string> library;
  for (const auto &[key, english] : op::summaryKeys()) {
    library.insert(key);
  }
  ASSERT_FALSE(library.empty());
  for (const auto &tag : apps::i18n::shippedLanguages()) {
    if (tag == "en") {
      continue; // English is the library's own
    }
    const Texts texts = shipped(tag);
    for (const auto &[key, english] : op::summaryKeys()) {
      const auto it = texts.find(key);
      if (it == texts.end()) {
        ADD_FAILURE() << tag << " lacks " << key << " (\"" << english << "\")";
        continue;
      }
      EXPECT_EQ(placeholders(it->second), placeholders(english)) << tag << ": " << key;
    }
    for (const auto &[key, text] : texts) {
      if (key.rfind("op.", 0) == 0) {
        EXPECT_TRUE(library.count(key)) << tag << ": " << key << " is not a phrase the library says";
      }
    }
  }
}

TEST(SummaryWordsTest, ASummaryIsSaidWholeInTheLanguageOrWholeInEnglish) {
  const auto summary = op::summarize(aTransfer(), std::nullopt, apps::amountText);
  ASSERT_TRUE(summary) << summary.error().message;
  const auto &s = summary.value();

  const apps::SaidSummary english = apps::saySummary(s);
  EXPECT_FALSE(english.inLanguage) << "English is the library's";
  EXPECT_EQ(english.title, s.title);
  EXPECT_EQ(english.headline, s.headline);
  ASSERT_EQ(english.lines.size(), s.lines.size());
  for (size_t i = 0; i < s.lines.size(); ++i) {
    EXPECT_EQ(english.lines[i].label, s.lines[i].first);
    EXPECT_EQ(english.lines[i].value, s.lines[i].second);
    EXPECT_EQ(english.lines[i].keyed.label.text, s.lines[i].first) << "with its phrase";
  }

  Texts chinese = shipped("zh-Hans");
  {
    UsingCatalog using_(Catalog("zh-Hans", chinese, apps::i18n::englishTexts()));
    const apps::SaidSummary said = apps::saySummary(s);
    EXPECT_TRUE(said.inLanguage);
    EXPECT_EQ(said.title, chinese.at("op.transfer.title"));
    ASSERT_EQ(said.lines.size(), s.lines.size());
    bool fee = false;
    for (const auto &line : said.lines) {
      if (line.keyed.label.key == "op.line.fee") {
        fee = true;
        EXPECT_EQ(line.label, chinese.at("op.line.fee"));
      }
    }
    EXPECT_TRUE(fee) << "a transfer has its fee line";
    EXPECT_EQ(said.headline.rfind("从储备向注册方发送 ", 0), 0u)
        << "no space between Chinese words, one before the amount: " << said.headline;
  }
  chinese.erase("op.line.fee");
  {
    UsingCatalog using_(Catalog("zh-Hans", chinese, apps::i18n::englishTexts()));
    const apps::SaidSummary said = apps::saySummary(s);
    EXPECT_FALSE(said.inLanguage) << "one phrase missing: the whole summary in English, never a mix";
    EXPECT_EQ(said.title, s.title);
    EXPECT_EQ(said.headline, s.headline);
  }
}

TEST(SummaryWordsTest, AmountsInBaseUnitsAreSaidAsTheSummaryIs) {
  UsingCatalog using_(Catalog("zh-Hans", shipped("zh-Hans"), apps::i18n::englishTexts()));
  const auto paired = apps::summarizeOperation(aTransfer());
  ASSERT_TRUE(paired) << paired.error().message;
  ASSERT_FALSE(paired.value().baseLines.empty());
  for (const auto &[label, value] : paired.value().baseLines) {
    EXPECT_EQ(label.find(", in "), std::string::npos) << "the label in the language: " << label;
    EXPECT_NE(label.find(apps::baseUnits()), std::string::npos) << label;
  }
  EXPECT_EQ(paired.value().baseHeadline.find("Send"), std::string::npos) << paired.value().baseHeadline;
}

TEST(SummaryWordsTest, ASummaryChangedAfterItWasMadeIsSaidInEnglish) {
  const auto summary = op::summarize(aTransfer(), std::nullopt, apps::amountText);
  ASSERT_TRUE(summary) << summary.error().message;
  op::Summary changed = summary.value();
  ASSERT_FALSE(changed.lines.empty());
  changed.lines.back().second = "something else";
  UsingCatalog using_(Catalog("zh-Hans", shipped("zh-Hans"), apps::i18n::englishTexts()));
  EXPECT_TRUE(apps::saySummary(summary.value()).inLanguage) << "(the case this test needs)";
  const apps::SaidSummary said = apps::saySummary(changed);
  EXPECT_FALSE(said.inLanguage) << "its phrases no longer match its text";
  EXPECT_EQ(said.lines.back().value, "something else");
}

TEST(SummaryWordsTest, AGenesisShowsItsNetworkStartAndKeySetsFirstEmptyOrNot) {
  const auto line = [](const std::string &label, const op::Phrase &value) {
    return apps::SaidLine{"", "", op::SummaryLine{op::Phrase{label, {}, ""}, value}};
  };
  const op::Phrase keys{"op.value.keys", {}, "2 of 3: aa, bb, cc"};
  const op::Phrase none{"op.value.no_keys", {}, "1 of 0, no keys"};
  const op::Phrase data{"", {}, "60"};
  EXPECT_TRUE(apps::genesisFirst(line("op.line.network", data)));
  EXPECT_TRUE(apps::genesisFirst(line("op.line.starts", data)));
  EXPECT_TRUE(apps::genesisFirst(line("op.line.admin_keys", keys)));
  EXPECT_TRUE(apps::genesisFirst(line("op.line.admin_keys", none))) << "an empty key set too";
  EXPECT_TRUE(apps::genesisFirst(
      line("op.line.account", op::Phrase{"op.value.funded_keys", {{"amount", data}, {"keys", keys}}, ""})))
      << "a key set inside an account's line";
  EXPECT_FALSE(apps::genesisFirst(line("op.line.slot_seconds", data))) << "a setting";
}

TEST(SummaryWordsTest, AValueIsShownExactlyAsWrittenInsideASpacedSentence) {
  const auto data = [](const std::string &text) { return op::Phrase{"", {}, text}; };
  op::Summary s;
  s.title = "Transfer";
  s.headline = "Send 5 from 王 小明 to 储备 金";
  s.keyed.title = op::Phrase{"op.transfer.title", {}, s.title};
  s.keyed.headline = op::Phrase{
      "op.transfer.headline", {{"amount", data("5")}, {"from", data("王 小明")}, {"to", data("储备 金")}}, s.headline};
  UsingCatalog using_(Catalog("zh-Hans", shipped("zh-Hans"), apps::i18n::englishTexts()));
  const apps::SaidSummary said = apps::saySummary(s);
  ASSERT_TRUE(said.inLanguage);
  EXPECT_EQ(said.headline, "从王 小明向储备 金发送 5") << "two names that differ by a space never read the same";

  const std::string longer = "\xF0\x8E\x80\x81王 小明"; // a longer spelling of a mark's code point, then a name
  s.headline = "Send 5 from " + longer + " to 储备 金";
  s.keyed.headline = op::Phrase{
      "op.transfer.headline", {{"amount", data("5")}, {"from", data(longer)}, {"to", data("储备 金")}}, s.headline};
  const apps::SaidSummary held = apps::saySummary(s);
  ASSERT_TRUE(held.inLanguage);
  EXPECT_NE(held.headline.find(longer), std::string::npos) << "the value as written: " << held.headline;
}

TEST(SummaryWordsTest, APhraseIsFoundInsideAnother) {
  const op::Phrase keys{"op.value.keys", {}, "1 of 1: aa"};
  const op::Phrase set{"op.value.recovery_set", {{"keys", keys}, {"delay", op::Phrase{"", {}, "1 day"}}}, ""};
  EXPECT_TRUE(apps::says(set, "op.value.keys"));
  EXPECT_TRUE(apps::says(set, "op.value.recovery_set"));
  EXPECT_FALSE(apps::says(set, "op.value.no_keys"));
}
