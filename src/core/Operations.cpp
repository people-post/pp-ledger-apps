#include "core/Operations.h"

#include "core/Localization.h"
#include "core/SharedFiles.h"
#include "core/TokenUnits.h"
#include "ledger/common/Utilities.h"

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <filesystem>

namespace apps {

namespace op = pp::ledger::operation;

namespace {

/**
 * `phrase` with each value in it (a phrase with no key: an amount, a number, a name, a program's words) between
 * spacedFor's marks, so the spacing touches only its templates' joins. False in `markable` when a value holds a mark
 * itself: then the summary is said unspaced.
 */
op::Phrase marked(const op::Phrase &phrase, bool &markable) {
  if (phrase.key.empty()) {
    if (phrase.text.find(i18n::kValueOpen) != std::string::npos ||
        phrase.text.find(i18n::kValueClose) != std::string::npos) {
      markable = false;
      return phrase;
    }
    return op::Phrase{"", {}, std::string(i18n::kValueOpen) + phrase.text + i18n::kValueClose};
  }
  op::Phrase out{phrase.key, {}, phrase.text};
  for (const auto &arg : phrase.args) {
    out.args.emplace_back(arg.name, marked(arg.value, markable));
  }
  return out;
}

} // namespace

SaidSummary saySummary(const op::Summary &summary) {
  // The phrases are the summary's only when their English is its text, every line's too: a summary made by hand has
  // none, and one changed after it was made is not said from phrases that no longer match it.
  bool keyed = summary.keyed.lines.size() == summary.lines.size() && summary.keyed.title.text == summary.title &&
               summary.keyed.headline.text == summary.headline;
  for (size_t i = 0; keyed && i < summary.lines.size(); ++i) {
    keyed = summary.keyed.lines[i].label.text == summary.lines[i].first &&
            summary.keyed.lines[i].value.text == summary.lines[i].second;
  }
  SaidSummary english{summary.title, summary.headline, {}, false};
  for (size_t i = 0; i < summary.lines.size(); ++i) {
    english.lines.push_back(
        {summary.lines[i].first, summary.lines[i].second, keyed ? summary.keyed.lines[i] : op::SummaryLine{}});
  }
  const i18n::Catalog &catalog = i18n::catalog();
  if (!keyed || catalog.language() == "en") {
    return english;
  }
  const op::TemplateOf templateOf = [&catalog](const std::string &key) { return catalog.own(key); };
  const auto say = [&templateOf, &catalog](const op::Phrase &phrase, std::string &into) {
    bool markable = true;
    const op::Phrase withMarks = marked(phrase, markable);
    auto text = op::render(markable ? withMarks : phrase, templateOf);
    if (text) {
      into = markable ? i18n::spacedFor(catalog.language(), text.value()) : std::move(text.value());
    }
    return text.has_value();
  };
  SaidSummary said = english;
  said.inLanguage = true;
  bool whole = say(summary.keyed.title, said.title) && say(summary.keyed.headline, said.headline);
  for (size_t i = 0; whole && i < said.lines.size(); ++i) {
    whole = say(said.lines[i].keyed.label, said.lines[i].label) && say(said.lines[i].keyed.value, said.lines[i].value);
  }
  if (!whole) {
    static std::atomic<bool> logged{false};
    if (!logged.exchange(true)) {
      std::fprintf(stderr, "i18n: a summary is not said in %s (a template missing or unlike the library's): English\n",
                   catalog.language().c_str());
    }
    return english;
  }
  return said;
}

bool genesisFirst(const SaidLine &line) {
  const op::SummaryLine &keyed = line.keyed;
  return keyed.label.key == "op.line.network" || keyed.label.key == "op.line.starts" ||
         says(keyed.value, "op.value.keys") || says(keyed.value, "op.value.no_keys");
}

bool says(const op::Phrase &phrase, const std::string &key) {
  if (phrase.key == key) {
    return true;
  }
  return std::any_of(phrase.args.begin(), phrase.args.end(),
                     [&key](const op::PhraseArg &arg) { return says(arg.value, key); });
}

pp::Roe<Summarized> summarizeOperation(const op::Operation &operation,
                                       const std::optional<op::ConfigBaseline> &against) {
  auto shown = op::summarize(operation, against, amountText);
  if (!shown) {
    return shown.error();
  }
  auto base = op::summarize(operation, against);
  if (!base) {
    return base.error();
  }
  return pairSummaries(std::move(shown.value()), base.value());
}

pp::Roe<Summarized> pairSummaries(op::Summary shown, const op::Summary &base) {
  // pp-ledger's amount text changes how an amount reads, never which lines a summary has nor their labels: line i
  // of one is line i of the other. Should that ever not hold, the pairing would be wrong, so the operation does not
  // open.
  const auto refused = [&](const std::string &why) {
    return pp::Error("This operation's amounts cannot be shown in " + baseUnits() + " beside its tokens' units (" +
                     why + "), so it is not opened");
  };
  if (shown.lines.size() != base.lines.size()) {
    return refused(std::to_string(shown.lines.size()) + " lines against " + std::to_string(base.lines.size()));
  }
  for (size_t i = 0; i < shown.lines.size(); ++i) {
    if (shown.lines[i].first != base.lines[i].first) {
      return refused("line " + std::to_string(i + 1) + " is \"" + shown.lines[i].first + "\" against \"" +
                     base.lines[i].first + "\"");
    }
  }
  Summarized out;
  out.summary = std::move(shown);
  const op::Summary &s = out.summary;
  // The same summary but for its amounts' text: what differs holds an amount.
  // Said as the summary is, in one language: the catalog's when both say whole, else the library's English.
  const SaidSummary said = saySummary(s);
  const SaidSummary saidBase = saySummary(base);
  const bool inLanguage = said.inLanguage && saidBase.inLanguage;
  if (base.headline != s.headline) {
    out.baseHeadline = inLanguage ? saidBase.headline : base.headline;
  }
  for (size_t i = 0; i < s.lines.size(); ++i) {
    if (base.lines[i].second != s.lines[i].second) {
      out.baseLines.emplace_back(
          inLanguage ? i18n::tr("summary.base_line", {{"label", said.lines[i].label}, {"units", baseUnits()}})
                     : s.lines[i].first + ", in " + baseUnitsInEnglish(),
          inLanguage ? saidBase.lines[i].value : base.lines[i].second);
    }
  }
  return out;
}

pp::Roe<Review> openOperation(const std::string &path) {
  auto text = readSharedFile(path);
  if (!text) {
    return text.error();
  }
  auto operation = op::fromJson(text.value());
  if (!operation) {
    return pp::Error(path + ": " + operation.error().message);
  }
  Review review;
  review.signatures = op::check(operation.value());
  if (review.signatures.invalid > 0) {
    return pp::Error(path + " carries " + std::to_string(review.signatures.invalid) +
                     " signature(s) by no signer: it was changed, or mixed with another operation. Ask for a fresh copy");
  }
  auto summary = summarizeOperation(operation.value());
  if (!summary) {
    return pp::Error(path + ": " + summary.error().message);
  }
  review.summary = std::move(summary.value().summary);
  review.baseHeadline = std::move(summary.value().baseHeadline);
  review.baseLines = std::move(summary.value().baseLines);
  review.operation = std::move(operation.value());
  return review;
}

pp::Roe<size_t> addCopies(Review &review, const std::vector<std::string> &paths) {
  std::vector<op::Operation> copies{review.operation};
  for (const auto &path : paths) {
    auto copy = openOperation(path);
    if (!copy) {
      return copy.error();
    }
    copies.push_back(std::move(copy.value().operation));
  }
  auto merged = op::merge(copies);
  if (!merged) {
    return pp::Error(merged.error().message + ". A copy was made from another operation file");
  }
  const size_t before = review.signatures.signedBy.size();
  review.operation = std::move(merged.value());
  review.signatures = op::check(review.operation);
  return review.signatures.signedBy.size() - before;
}

std::vector<KeyInfo> keysToSign(const op::Operation &operation, const std::vector<KeyInfo> &vaultKeys) {
  const auto signedBy = op::check(operation).signedBy;
  std::vector<KeyInfo> out;
  for (const auto &key : vaultKeys) {
    const auto &signers = operation.signers.publicKeys;
    if (std::find(signers.begin(), signers.end(), key.publicKey) != signers.end() &&
        std::find(signedBy.begin(), signedBy.end(), key.publicKey) == signedBy.end()) {
      out.push_back(key);
    }
  }
  return out;
}

pp::Roe<void> signWithVault(const Vault &vault, const std::string &id, op::Operation &operation) {
  return vault.withPrivateKey(id, [&](const std::string &privateKey) -> pp::Roe<void> {
    auto signedBy = op::sign(operation, privateKey);
    if (!signedBy) {
      return signedBy.error();
    }
    return {};
  });
}

std::string signerName(const std::string &publicKey, const AddressBook &book, const std::vector<KeyInfo> &vaultKeys) {
  const std::string fingerprint = op::fingerprint(publicKey);
  if (auto card = book.find(publicKey)) {
    return i18n::tr("names.card", {{"name", card->name}, {"role", roleWord(card->role)}, {"fingerprint", fingerprint}});
  }
  for (const auto &key : vaultKeys) {
    if (key.publicKey == publicKey) {
      return i18n::tr("names.your_key", {{"name", key.label}, {"fingerprint", fingerprint}});
    }
  }
  return fingerprint;
}

KeyNames keyNames(const AddressBook &book, const std::vector<KeyInfo> &vaultKeys) {
  KeyNames names;
  const auto add = [&names](std::string fingerprint, std::string name) {
    const bool known = std::any_of(names.begin(), names.end(),
                                   [&fingerprint](const auto &entry) { return entry.first == fingerprint; });
    if (!known && !fingerprint.empty()) {
      names.emplace_back(std::move(fingerprint), std::move(name));
    }
  };
  for (const auto &card : book.cards()) {
    add(op::fingerprint(card.publicKey), card.name);
  }
  for (const auto &key : vaultKeys) {
    add(op::fingerprint(key.publicKey), i18n::tr("names.yours", {{"name", key.label}}));
  }
  return names;
}

std::string namedIn(const std::string &text, const KeyNames &names) {
  std::string out;
  size_t from = 0;
  for (;;) {
    // The earliest mention of any key from here.
    size_t at = std::string::npos;
    const std::pair<std::string, std::string> *match = nullptr;
    for (const auto &entry : names) {
      if (const size_t found = text.find(entry.first, from); found < at) {
        at = found;
        match = &entry;
      }
    }
    if (!match) {
      break;
    }
    out.append(text, from, at - from);
    out += match->second + " (" + match->first + ")";
    from = at + match->first.size();
  }
  out.append(text, from, std::string::npos);
  return out;
}

std::vector<std::string> unsignedDifferences(const op::Operation &operation, const op::Operation &copy) {
  std::vector<std::string> fields;
  if (copy.program != operation.program) {
    fields.emplace_back("program");
  }
  if (copy.configBefore != operation.configBefore) {
    fields.emplace_back("configBefore");
  }
  if (fields.empty()) {
    return fields;
  }
  op::Operation aligned = copy;
  aligned.program = operation.program;
  aligned.configBefore = operation.configBefore;
  if (operationDigest(aligned) != operationDigest(operation)) {
    fields.clear(); // it differs in more: another operation
  }
  return fields;
}

std::vector<bool> detailLines(const op::Summary &summary) {
  std::vector<bool> detail(summary.lines.size(), false);
  for (size_t i : summary.detail) {
    if (i >= detail.size()) {
      return std::vector<bool>(summary.lines.size(), false);
    }
    detail[i] = true;
  }
  return detail;
}

bool expired(const op::Summary &summary, int64_t now) { return summary.validUntil != 0 && now > summary.validUntil; }

std::string operationDigest(const op::Operation &operation) {
  // Length-prefixed fields: no two different operations serialize alike.
  std::string bytes = "pp-ledger-apps/operation-digest/v1";
  auto field = [&bytes](const std::string &value) {
    const uint64_t size = value.size();
    for (int i = 0; i < 8; ++i) {
      bytes.push_back(static_cast<char>((size >> (8 * i)) & 0xff));
    }
    bytes += value;
  };
  auto record = [&](const pp::ledger::Ledger::Record &r) {
    field(std::to_string(r.type));
    field(r.data);
  };
  field(operation.networkId);
  field(operation.genesisHash);
  record(operation.record);
  field(std::to_string(operation.moreRecords.size()));
  for (const auto &more : operation.moreRecords) {
    record(more);
  }
  field(operation.signers.account ? "1" + std::to_string(*operation.signers.account) : "0");
  field(std::to_string(operation.signers.minSignatures));
  field(std::to_string(operation.signers.publicKeys.size()));
  for (const auto &key : operation.signers.publicKeys) {
    field(key);
  }
  field(operation.notes);
  field(std::to_string(operation.createdAt));
  field(std::to_string(operation.program));
  field(operation.configBefore);
  return pp::ledger::utl::hexEncode(pp::ledger::utl::sha256Raw(bytes));
}

std::string signedCopyPath(const std::string &path, const std::string &publicKey) {
  std::filesystem::path p(path);
  std::string fingerprint = op::fingerprint(publicKey);
  std::erase(fingerprint, '-');
  const std::string stem = p.stem().string();
  return (p.parent_path() / (stem + ".signed-" + fingerprint.substr(0, 8) + "." + kOperationExtension)).string();
}

} // namespace apps
