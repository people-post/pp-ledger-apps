#pragma once
// The apps' words in more than one language (projects/admin-apps/DESIGN.md, "Languages"): one catalog per language
// under assets/locales (en.json, zh-Hans.json), English the fallback for every key, and the one pass that puts a
// catalog's text into a view's file before the view is parsed.

#include "common/Error.h"

#include <map>
#include <string>
#include <vector>

namespace apps::i18n {

/** A catalog's texts by key ("wallet_send.amount_label"), plain text with `{name}` placeholders. */
using Texts = std::map<std::string, std::string>;

/** The languages the apps ship, by BCP-47 tag: "en" first, the fallback. */
const std::vector<std::string> &shippedLanguages();

/**
 * A catalog file's texts: {"schema_version": 1, "locale": <tag>, "strings": {key: text}}. Refused: any other shape,
 * a locale other than `tag`, an empty key or text, and a text holding "{{" (a catalog is plain text, never a binding
 * of its own).
 */
pp::Roe<Texts> readCatalog(const std::string &json, const std::string &tag);

/** The language a person reads: a shipped one, and its texts with English beside them. */
class Catalog {
public:
  Catalog() = default;
  Catalog(std::string language, Texts chosen, Texts english);

  const std::string &language() const { return language_; }
  /**
   * The text for `key` in the language, else in English; the key itself only when English lacks it too, which the
   * catalogs' check (scripts/check_locales.py) refuses before a build.
   */
  std::string text(const std::string &key) const;
  /** text(key) with each `{name}` replaced by args[name]; a placeholder with no value stays as written. */
  std::string text(const std::string &key, const std::map<std::string, std::string> &args) const;
  /**
   * The language's own text for `key`, with no English fallback: null when it has none (always, in English). For
   * words whose English is another's (pp-ledger's summary templates, op.*), which say English their own way.
   */
  const std::string *own(const std::string &key) const;

private:
  std::string language_ = "en";
  Texts chosen_;
  Texts english_;
};

/**
 * A text that counts: `key` + ".one" when `n` is 1, else `key` + ".other", with `{count}` the number and `args`
 * besides ("1 key", "3 keys"). Two forms cover English and Chinese; a language with more needs more (NS021 item 5).
 */
std::string counted(const std::string &key, uint64_t n, std::map<std::string, std::string> args = {});

/**
 * The marks round a value inside a text for spacedFor (U+E000, U+E001, private use): what is between them is shown
 * exactly as written, and the marks go. A value holding either mark is not marked (its text is then not spaced).
 */
inline constexpr const char *kValueOpen = "\xEE\x80\x80";
inline constexpr const char *kValueClose = "\xEE\x80\x81";

/**
 * `text` spaced as `language` writes it, at its template's joins only. Chinese puts no space between two Chinese
 * characters (or one and full-width punctuation), and keeps one beside Latin letters and digits: a space a template
 * puts round a value that turns out Chinese ("从 {from} 发送" with 储备) goes, decided by the value's first or last
 * character. Inside a marked value (kValueOpen … kValueClose) nothing changes: a name or a note reads as written. The
 * marks are removed. Any other language: `text` with the marks removed.
 */
std::string spacedFor(const std::string &language, const std::string &text);

/** The English catalog, built in from assets/locales/en.json: the source of every key, and the fallback. */
const Texts &englishTexts();

/**
 * The catalog every screen reads: English alone until the app loads its own (useCatalog). The app sets it once, at
 * start, before the UI engine and before any work runs in the background; a language chosen later takes effect at the
 * next start. Read only after that, it is safe from any thread (work on the chain says its texts too).
 */
const Catalog &catalog();
void useCatalog(Catalog catalog);

/** A screen's text: `catalog().text(key, args)`. Any thread (see catalog). */
inline std::string tr(const std::string &key, const std::map<std::string, std::string> &args = {}) {
  return catalog().text(key, args);
}

/**
 * A view file's text with each `{{i18n:key}}` replaced by the key's text: escaped for markup (& < > " each as an
 * entity, so a text sits as text in an element and in an attribute alike), and each of its `{name}` placeholders
 * turned into the view's `{{name}}` binding. It runs on a view's file before the view is parsed, and on nothing
 * else: what a model binds later (a person's name, a note, a file name) never passes through it.
 */
std::string localizeView(const std::string &rml, const Catalog &catalog);

/**
 * The shipped language for a preference: "en" or "zh-Hans" as chosen; "system" (or anything unknown) the first of
 * the system's preferred locales the apps ship, matched by tag, then by language ("zh", "zh-CN" read as "zh-Hans";
 * "zh-TW", "zh-HK", "zh-Hant" are not), else "en".
 */
std::string resolveLanguage(const std::string &preference, const std::vector<std::string> &systemLocales);

/**
 * The language a person chose ("system", "en", "zh-Hans"), as the apps' settings file at `path` keeps it (one file
 * for every app on the computer, beside the vault): "system" when the file keeps none, keeps a language no app ships,
 * or does not read.
 */
std::string keptLanguage(const std::string &path);
/**
 * Keep `preference` in the settings file at `path`, its other settings as they were. Refused when `path` is there but
 * does not read: it is never written over.
 */
pp::Roe<void> keepLanguage(const std::string &path, const std::string &preference);

} // namespace apps::i18n
