#include "core/Localization.h"

#include "core/AtomicFile.h"

#include "common/io/Json.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <filesystem>
#include <mutex>
#include <set>

namespace apps::i18n {

extern const char *const kEnglishCatalogJson; // EnglishCatalog.cpp, generated

const Texts &englishTexts() {
  static const Texts texts = [] {
    auto read = readCatalog(kEnglishCatalogJson, "en");
    if (!read) { // the build reads the same file the locale check passes
      std::fprintf(stderr, "i18n: the built-in English catalog does not read: %s\n", read.error().message.c_str());
      return Texts{};
    }
    return read.value();
  }();
  return texts;
}

namespace {

Catalog &current() {
  static Catalog catalog("en", {}, englishTexts());
  return catalog;
}

/** `text`, each & < > " written as its entity: plain text that sits the same in an element and an attribute. */
std::string escaped(const std::string &text) {
  std::string out;
  out.reserve(text.size());
  for (const char c : text) {
    switch (c) {
    case '&':
      out += "&amp;";
      break;
    case '<':
      out += "&lt;";
      break;
    case '>':
      out += "&gt;";
      break;
    case '"':
      out += "&quot;";
      break;
    default:
      out += c;
    }
  }
  return out;
}

bool placeholderChar(char c, bool first) {
  return std::isalpha(static_cast<unsigned char>(c)) || c == '_' ||
         (!first && (std::isdigit(static_cast<unsigned char>(c)) || c == '.'));
}

/**
 * Each `{name}` in `text`, in order: `with(name)` gives what stands for it; anything else in braces stays as
 * written.
 */
template <typename With> std::string replacePlaceholders(const std::string &text, With with) {
  std::string out;
  size_t at = 0;
  while (at < text.size()) {
    const size_t open = text.find('{', at);
    if (open == std::string::npos) {
      break;
    }
    size_t end = open + 1;
    while (end < text.size() && placeholderChar(text[end], end == open + 1)) {
      ++end;
    }
    out.append(text, at, open - at);
    if (end > open + 1 && end < text.size() && text[end] == '}') {
      out += with(text.substr(open + 1, end - open - 1), text.substr(open, end - open + 1));
      at = end + 1;
    } else {
      out += '{';
      at = open + 1;
    }
  }
  out.append(text, at, std::string::npos);
  return out;
}

std::string lowered(std::string text) {
  std::transform(text.begin(), text.end(), text.begin(), [](unsigned char c) { return std::tolower(c); });
  std::replace(text.begin(), text.end(), '_', '-');
  return text;
}

/** The shipped language a system locale names, or "" (zh-Hant and its regions are not shipped). */
std::string shippedFor(const std::string &locale) {
  const std::string tag = lowered(locale);
  const auto starts = [&](const std::string &prefix) {
    return tag == prefix || tag.rfind(prefix + "-", 0) == 0;
  };
  if (starts("en")) {
    return "en";
  }
  if (starts("zh-hant") || starts("zh-tw") || starts("zh-hk") || starts("zh-mo")) {
    return "";
  }
  if (starts("zh")) {
    return "zh-Hans";
  }
  return "";
}

} // namespace

const std::vector<std::string> &shippedLanguages() {
  static const std::vector<std::string> languages = {"en", "zh-Hans"};
  return languages;
}

pp::Roe<Texts> readCatalog(const std::string &json, const std::string &tag) {
  pp::common::Object root;
  if (!pp::common::io::objectFromJsonString(root, json)) {
    return pp::Error("The " + tag + " catalog is not JSON");
  }
  if (root.getNonNegInt("schema_version").value_or(0) != 1) {
    return pp::Error("The " + tag + " catalog is not schema 1");
  }
  if (root.getString("locale").value_or("") != tag) {
    return pp::Error("The " + tag + " catalog names another locale");
  }
  const pp::common::Object *strings = root.getObject("strings");
  if (!strings) {
    return pp::Error("The " + tag + " catalog has no strings");
  }
  Texts texts;
  for (const auto &[key, value] : strings->fields()) {
    const auto *text = std::get_if<std::string>(&value);
    if (key.empty() || !text || text->empty()) {
      return pp::Error("The " + tag + " catalog's \"" + key + "\" is not a text");
    }
    if (text->find("{{") != std::string::npos) {
      return pp::Error("The " + tag + " catalog's \"" + key + "\" holds \"{{\": a catalog holds plain text");
    }
    texts[key] = *text;
  }
  return texts;
}

Catalog::Catalog(std::string language, Texts chosen, Texts english)
    : language_(std::move(language)), chosen_(std::move(chosen)), english_(std::move(english)) {}

std::string Catalog::text(const std::string &key) const {
  if (const auto it = chosen_.find(key); it != chosen_.end()) {
    return it->second;
  }
  if (const auto it = english_.find(key); it != english_.end()) {
    return it->second;
  }
  // Texts are said from background work too (catalog()), so the set of keys already logged is locked.
  static std::mutex mutex;
  static std::set<std::string> logged;
  std::lock_guard lock(mutex);
  if (logged.insert(key).second) {
    std::fprintf(stderr, "i18n: no text for %s in any catalog\n", key.c_str());
  }
  return key;
}

const std::string *Catalog::own(const std::string &key) const {
  const auto it = chosen_.find(key);
  return it == chosen_.end() ? nullptr : &it->second;
}

std::string Catalog::text(const std::string &key, const std::map<std::string, std::string> &args) const {
  return replacePlaceholders(text(key), [&](const std::string &name, const std::string &written) {
    const auto it = args.find(name);
    return it == args.end() ? written : it->second;
  });
}

const Catalog &catalog() { return current(); }

std::string counted(const std::string &key, uint64_t n, std::map<std::string, std::string> args) {
  args["count"] = std::to_string(n);
  return current().text(key + (n == 1 ? ".one" : ".other"), args);
}

void useCatalog(Catalog catalog) { current() = std::move(catalog); }

std::string localizeView(const std::string &rml, const Catalog &catalog) {
  static const std::string kOpen = "{{i18n:";
  std::string out;
  size_t at = 0;
  while (true) {
    const size_t open = rml.find(kOpen, at);
    const size_t close = open == std::string::npos ? std::string::npos : rml.find("}}", open + kOpen.size());
    if (close == std::string::npos) {
      out.append(rml, at, std::string::npos);
      return out;
    }
    out.append(rml, at, open - at);
    const std::string key = rml.substr(open + kOpen.size(), close - open - kOpen.size());
    out += replacePlaceholders(escaped(catalog.text(key)),
                               [](const std::string &name, const std::string &) { return "{{" + name + "}}"; });
    at = close + 2;
  }
}

std::string resolveLanguage(const std::string &preference, const std::vector<std::string> &systemLocales) {
  const auto &shipped = shippedLanguages();
  if (std::find(shipped.begin(), shipped.end(), preference) != shipped.end()) {
    return preference;
  }
  for (const auto &locale : systemLocales) {
    if (const std::string tag = shippedFor(locale); !tag.empty()) {
      return tag;
    }
  }
  return "en";
}

std::string keptLanguage(const std::string &path) {
  auto json = apps::readFile(path);
  pp::common::Object root;
  if (!json || !pp::common::io::objectFromJsonString(root, json.value())) {
    return "system";
  }
  // Only what the reader knows: a value no app ships (a later version's, or a hand edit) reads as "system".
  const std::string kept = root.getString("language").value_or("system");
  const auto &shipped = shippedLanguages();
  return std::find(shipped.begin(), shipped.end(), kept) == shipped.end() ? "system" : kept;
}

pp::Roe<void> keepLanguage(const std::string &path, const std::string &preference) {
  // Only what the reader knows: "system" or a language the apps ship.
  const auto &shipped = shippedLanguages();
  if (preference != "system" && std::find(shipped.begin(), shipped.end(), preference) == shipped.end()) {
    return pp::Error("Not a language the apps ship: " + preference);
  }
  // Its other settings stay: a file that is there but does not read is never written over.
  pp::common::Object root;
  if (auto json = apps::readFile(path); json ? !pp::common::io::objectFromJsonString(root, json.value())
                                             : std::filesystem::symlink_status(path).type() !=
                                                   std::filesystem::file_type::not_found) {
    return pp::Error("The settings file does not read: " + path);
  }
  root.set("language", preference);
  std::error_code error;
  std::filesystem::create_directories(std::filesystem::path(path).parent_path(), error);
  return apps::writeFileAtomic(path, pp::common::io::objectToJsonString(root));
}

} // namespace apps::i18n
