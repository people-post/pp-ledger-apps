#include "ui/ReviewScreen.h"

#include "ui/UiApp.h"

#include "core/SharedFiles.h"
#include "core/TransferFacts.h"
#include "core/UnitNames.h"
#include "ledger/common/Utilities.h"

#include <algorithm>
#include <chrono>
#include <ctime>
#include <filesystem>
#include <numeric>

namespace apps::ui_host {

namespace op = pp::ledger::operation;

namespace {

int64_t now() {
  return std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count();
}

// How the store's labels are written: where an entry came from, and what brought a copy.
constexpr const char *kMade = "made";
constexpr const char *kFilePrefix = "file:";
constexpr const char *kKeyPrefix = "key:";

std::string fileName(const std::string &path) { return std::filesystem::path(path).filename().string(); }

/** "config-update" → "Config update", in the app's language; a kind this app does not know, as the file names it. */
std::string kindLabel(std::string kind) {
  if (const std::string key = "review.kind." + kind; i18n::englishTexts().count(key)) {
    return i18n::tr(key);
  }
  std::replace(kind.begin(), kind.end(), '-', ' ');
  if (!kind.empty()) {
    kind.front() = static_cast<char>(std::toupper(static_cast<unsigned char>(kind.front())));
  }
  return kind;
}

/** "Dec 29, 09:58", local time. */
std::string shortTime(int64_t seconds) {
  if (seconds <= 0) {
    return "";
  }
  const std::time_t t = static_cast<std::time_t>(seconds);
  std::tm local{};
  localtime_r(&t, &local);
  char month[8];
  char clock[8];
  std::strftime(month, sizeof month, "%b", &local);
  std::strftime(clock, sizeof clock, "%H:%M", &local);
  return std::string(month) + " " + std::to_string(local.tm_mday) + ", " + clock;
}

/** Where an entry came from, as the page says it. */
std::string originText(const std::string &origin, bool first = false) {
  if (origin.starts_with(kFilePrefix)) {
    return i18n::tr(first ? "review.file.from" : "review.origin.from",
                    {{"file", origin.substr(std::string(kFilePrefix).size())}});
  }
  return i18n::tr(first ? "review.file.made_here" : "review.origin.made_here");
}

bool isExpired(const EntryMeta &meta, int64_t at) { return meta.validUntil != 0 && at > meta.validUntil; }

/**
 * Why `copy` (read from `name`) is not a copy of `open`: when only the fields a signature does not cover differ, which,
 * whether the copy left them out or carries its own, and what to do; else that it is another operation.
 */
std::string otherOperationWords(const op::Operation &open, const op::Operation &copy, const std::string &name) {
  const auto fields = unsignedDifferences(open, copy);
  if (fields.empty()) {
    return i18n::tr("review.other_operation", {{"name", name}});
  }
  const bool program = std::find(fields.begin(), fields.end(), "program") != fields.end();
  const bool config = std::find(fields.begin(), fields.end(), "configBefore") != fields.end();
  const std::string what = i18n::tr(program && config ? "review.differs.program_config"
                                    : program         ? "review.differs.program"
                                                      : "review.differs.config");
  // Left out: the copy has none where the original has one, as a tool that does not save the field writes it.
  const bool leftOut = (!program || copy.program == 0) && (!config || copy.configBefore.empty());
  if (leftOut) {
    return i18n::tr(program && config ? "review.differs.left_out_both" : "review.differs.left_out_one",
                    {{"name", name}, {"what", what}});
  }
  return i18n::tr("review.differs.own", {{"name", name}, {"what", what}});
}

} // namespace

void ReviewScreen::bind(ui::DataModelConstructor &model) { views::bindReviewView(model, view_, *this); }

void ReviewScreen::willShow() {
  if (waiting_ && session_.vault.isUnlocked()) {
    const auto [path, made] = *waiting_;
    waiting_.reset();
    keepFile(path, made);
    return;
  }
  if (open_ && !show(open_->meta.id)) {
    return;
  }
  if (!open_) {
    showList();
  }
}

void ReviewScreen::say(const std::string &error, const std::string &notice) {
  view_.error = error;
  view_.notice = notice;
  refresh();
}

void ReviewScreen::keepFile(const std::string &path, bool made) {
  if (!session_.vault.isUnlocked()) {
    waiting_ = std::make_pair(path, made);
    return;
  }
  auto read = openOperation(path);
  if (!read) {
    open_.reset();
    showList();
    say(read.error().message);
    return;
  }
  const std::string label = made ? kMade : kFilePrefix + fileName(path);
  auto kept = store_.keep(read.value().operation, label, label);
  if (!kept) {
    open_.reset();
    showList();
    say(kept.error().message);
    return;
  }
  view_.submitStatus.clear();
  view_.submitted = false;
  if (!show(kept.value().meta.id)) {
    return;
  }
  if (kept.value().created) {
    say("");
  } else if (kept.value().added > 0) {
    say("", i18n::counted("review.kept_added", kept.value().added, {{"file", fileName(path)}}));
  } else {
    say("", i18n::tr("review.kept_nothing_new", {{"file", fileName(path)}}));
  }
}

bool ReviewScreen::show(const std::string &id) {
  auto opened = store_.open(id);
  if (!opened) {
    open_.reset();
    showList();
    say(opened.error().message);
    return false;
  }
  const bool other = !open_ || open_->meta.id != id;
  open_ = std::move(opened.value());
  if (other) {
    view_.against.clear();
    view_.comparing = false;
    view_.submitStatus.clear();
    view_.submitted = false;
    view_.pendingRemove.clear();
  }
  showOpen();
  return true;
}

void ReviewScreen::showList() {
  view_.loaded = false;
  view_.kept.clear();
  const auto listed = store_.list();
  const int64_t at = now();
  const auto vaultKeys = session_.vault.keys();
  const auto book = AddressBook::load(session_.vault);
  const auto known = keyNames(book ? book.value() : AddressBook{},
                                vaultKeys ? vaultKeys.value() : std::vector<KeyInfo>{});
  for (const auto &entry : listed.entries) {
    const EntryMeta &meta = entry.meta;
    views::KeptRow row;
    row.id = meta.id;
    row.kind = kindLabel(meta.kind);
    row.title = namedIn(entry.headline, known);
    row.network = meta.networkId;
    row.origin = originText(meta.origin);
    row.created = shortTime(meta.createdAt);
    // Past what it needs, the count says it is met; the signatures fold still names every signer.
    row.progress = i18n::tr("review.row_progress",
                            {{"signed", std::to_string(std::min<size_t>(meta.signedBy.size(), meta.needed))},
                             {"needed", std::to_string(meta.needed)}});
    if (meta.status == OperationStatus::Submitted) {
      row.status = views::KeptStatus::Submitted;
      row.statusText = meta.block != 0 ? i18n::tr("review.status.submitted_in", {{"block", std::to_string(meta.block)}})
                                       : i18n::tr("review.status.submitted");
    } else if (isExpired(meta, at)) {
      row.status = views::KeptStatus::Expired;
      row.statusText = i18n::tr("review.status.expired");
    } else if (meta.signedBy.size() >= meta.needed) {
      row.status = views::KeptStatus::Ready;
      row.statusText = i18n::tr("review.status.ready");
    } else {
      row.status = views::KeptStatus::Open;
      row.statusText = i18n::tr("review.status.open");
    }
    view_.kept.push_back(std::move(row));
  }
  // An entry this app cannot read gets a row that says why: a damaged one can be removed; one a newer app wrote stays
  // for that app.
  for (const auto &entry : listed.unread) {
    views::KeptRow row;
    row.id = entry.id;
    const std::string shortId = entry.id.substr(0, 8);
    if (entry.newer) {
      row.title = i18n::tr("review.newer.title", {{"id", shortId}});
      row.problem = i18n::tr("review.newer.problem");
    } else {
      row.title = i18n::tr("review.unreadable.title", {{"id", shortId}});
      row.problem = entry.problem;
      if (const auto at = row.problem.find(entry.id); at != std::string::npos) {
        row.problem.replace(at, entry.id.size(), shortId);
      }
    }
    row.status = entry.newer ? views::KeptStatus::Newer : views::KeptStatus::Unreadable;
    row.statusText = i18n::tr(entry.newer ? "review.status.newer" : "review.status.unreadable");
    view_.kept.push_back(std::move(row));
  }
  if (!listed.problem.empty()) {
    view_.error = listed.problem;
  }
  refresh();
}

void ReviewScreen::showOpen() {
  const auto &meta = open_->meta;
  const auto &summary = open_->review.summary;
  const auto &operation = open_->review.operation;
  view_.loaded = true;
  view_.lines.clear();
  view_.headline.clear();
  view_.detailCount = 0;
  view_.detailLabel.clear();
  view_.signers.clear();
  view_.signable.clear();
  view_.copies.clear();
  view_.file = originText(meta.origin, true);
  const SaidSummary said = saySummary(summary);
  view_.title = said.title;
  view_.readOnly = meta.status == OperationStatus::Submitted;
  view_.readOnlyLine = !view_.readOnly ? ""
                       : meta.block != 0 ? i18n::tr("review.read_only_in", {{"block", std::to_string(meta.block)}})
                                         : i18n::tr("review.read_only");
  const auto vaultKeys = session_.vault.keys();
  const std::vector<KeyInfo> keys = vaultKeys ? vaultKeys.value() : std::vector<KeyInfo>{};
  const auto book = AddressBook::load(session_.vault);
  const AddressBook names = book ? book.value() : AddressBook{};
  const auto known = keyNames(names, keys);
  view_.headline = namedIn(said.headline, known);
  // A genesis shows who holds the chain first (genesisFirst), then its settings; each line keeps its own mark as it
  // moves.
  std::vector<size_t> order(said.lines.size());
  std::iota(order.begin(), order.end(), size_t{0});
  std::string starts;
  if (operation.kind == op::Kind::Genesis) {
    std::stable_partition(order.begin(), order.end(), [&said](size_t i) { return genesisFirst(said.lines[i]); });
    for (const auto &line : said.lines) {
      if (line.keyed.label.key == "op.line.starts") {
        starts = i18n::tr("review.starts", {{"time", line.value}});
      }
    }
  }
  const std::vector<bool> detail = detailLines(summary);
  // A transfer or a new account lists the rows a wallet confirms it with, the balances left out: the Signer reads no
  // chain (AD005). Its own To, Amount and Fee lines are restated by those rows, so they are dropped by their keys;
  // should the library give them others they show twice, which is safe.
  TransferFacts facts;
  facts.balances = false;
  if (operation.kind == op::Kind::Transfer || operation.kind == op::Kind::NewAccount) {
    facts.money = moneyOf(operation);
  }
  if (facts.money.known) {
    facts.payer = facts.money.from ? accountLabel(*facts.money.from) : "";
    facts.payee = facts.money.to ? accountLabel(*facts.money.to) : "";
    facts.needed = operation.signers.minSignatures;
    facts.keys = static_cast<uint32_t>(operation.signers.publicKeys.size());
    facts.held = static_cast<uint32_t>(keysToSign(operation, keys).size());
    facts.deadline = summary.validUntil > 0 ? pp::ledger::utl::formatTimestampLocal(summary.validUntil) : "";
    for (auto &[label, value] : confirmationLines(facts)) {
      view_.lines.push_back({std::move(label), std::move(value), false});
    }
  }
  for (const size_t i : order) {
    const std::string &key = said.lines[i].keyed.label.key;
    if (facts.money.known && (key == "op.line.to" || key == "op.line.amount" || key == "op.line.fee")) {
      continue;
    }
    view_.lines.push_back({said.lines[i].label, namedIn(said.lines[i].value, known), detail[i]});
    view_.detailCount += detail[i] ? 1 : 0;
  }
  // What it sets beyond the deciding lines, then its amounts as the chain holds them (AD011): one fold.
  const int sets = view_.detailCount;
  const size_t before = view_.lines.size();
  const auto &review = open_->review;
  if (!review.baseHeadline.empty()) {
    view_.lines.push_back(
        {i18n::tr("review.base.what", {{"units", baseUnits()}}), namedIn(review.baseHeadline, known), true});
  }
  for (const auto &[label, value] : review.baseLines) {
    view_.lines.push_back({label, namedIn(value, known), true});
  }
  const bool base = view_.lines.size() > before;
  view_.detailCount = sets + static_cast<int>(view_.lines.size() - before);
  view_.detailLabel = sets == 0 ? i18n::tr("review.base.in", {{"units", baseUnits()}})
                      : base    ? i18n::counted("review.more_sets_and", static_cast<uint64_t>(sets), {{"units", baseUnits()}})
                                : i18n::counted("review.more_sets", static_cast<uint64_t>(sets));
  view_.expired = expired(summary, now());
  view_.deadline = summary.validUntil != 0
                       ? i18n::tr("review.sign_by", {{"time", pp::ledger::utl::formatTimestampLocal(summary.validUntil)}})
                   : !starts.empty() ? starts
                                     : i18n::tr("review.no_deadline");
  const auto &check = open_->review.signatures;
  for (const auto &key : operation.signers.publicKeys) {
    const bool done = std::find(check.signedBy.begin(), check.signedBy.end(), key) != check.signedBy.end();
    view_.signers.push_back({signerName(key, names, keys), done});
  }
  view_.progress = i18n::tr("review.progress_count",
                            {{"signed", std::to_string(std::min<size_t>(check.signedBy.size(), check.needed))},
                             {"needed", std::to_string(check.needed)}});
  view_.complete = check.complete();
  view_.notes = operation.notes;
  if (!view_.readOnly) {
    for (const auto &key : keysToSign(operation, keys)) {
      view_.signable.push_back({key.id, key.label});
    }
  }
  for (const auto &copy : meta.copies) {
    views::CopyRow row;
    if (copy.source.starts_with(kKeyPrefix)) {
      const std::string keyId = copy.source.substr(std::string(kKeyPrefix).size());
      const auto key = session_.vault.key(keyId);
      row.source = i18n::tr("review.signed_here", {{"key", key ? key.value().label : keyId}});
    } else if (copy.source.starts_with(kFilePrefix)) {
      row.source = copy.source.substr(std::string(kFilePrefix).size());
    } else {
      row.source = copy.source;
    }
    row.added = shortTime(copy.addedAt);
    for (const auto &fingerprint : copy.signedBy) {
      const auto name = std::find_if(known.begin(), known.end(), [&](const auto &k) { return k.first == fingerprint; });
      const std::string who = name != known.end() ? name->second : fingerprint;
      row.signedBy = row.signedBy.empty() ? who : i18n::tr("online.list_join", {{"list", row.signedBy}, {"item", who}});
    }
    view_.copies.push_back(std::move(row));
  }
  view_.canSubmit = static_cast<bool>(session_.submit) && !view_.readOnly && view_.complete && !view_.expired &&
                    operation.kind != op::Kind::Genesis;
  refresh();
  // What the app can check it against: the chain (config, certificates), its own records (the fee
  // app's rounds, for its payouts). A transfer elsewhere compares to nothing: the section stays hidden.
  const bool settings = operation.kind == op::Kind::ConfigUpdate || operation.kind == op::Kind::BeaconCertificate;
  if (session_.compare && !view_.comparing && view_.against.empty() &&
      (settings || operation.kind == op::Kind::Transfer || operation.kind == op::Kind::Batch)) {
    view_.comparing = true;
    view_.againstTitle = i18n::tr(settings ? "review.against.chain" : "review.against.records");
    const std::string comparedId = meta.id;
    session_.compare(operation, [this, comparedId](std::vector<std::pair<std::string, std::string>> lines) {
      view_.comparing = false;
      if (!open_ || open_->meta.id != comparedId) {
        return; // another operation was opened meanwhile
      }
      view_.against.clear();
      for (auto &[label, value] : lines) {
        view_.against.push_back({label, value, false});
      }
      refresh();
    });
  }
}

void ReviewScreen::open() {
  app_->chooseFileToOpen(operationFiles(), [this](std::optional<std::string> path) {
    if (path) {
      keepFile(*path, false);
    }
  });
}

void ReviewScreen::openKept(const std::string &id) {
  view_.error.clear();
  view_.notice.clear();
  show(id);
}

void ReviewScreen::close() {
  open_.reset();
  view_.error.clear();
  view_.notice.clear();
  view_.against.clear();
  view_.comparing = false;
  showList();
}

void ReviewScreen::askRemove(const std::string &id) {
  const auto row = std::find_if(view_.kept.begin(), view_.kept.end(),
                                [&id](const views::KeptRow &kept) { return kept.id == id; });
  if (row == view_.kept.end() || row->status == views::KeptStatus::Newer) {
    return; // a newer app's entry is that app's to remove
  }
  view_.pendingRemove = id;
  say("");
}

void ReviewScreen::cancelRemove() {
  view_.pendingRemove.clear();
  say("");
}

void ReviewScreen::confirmRemove() {
  const std::string id = view_.pendingRemove;
  view_.pendingRemove.clear();
  if (id.empty()) {
    return;
  }
  if (auto removed = store_.remove(id); !removed) {
    showList();
    say(removed.error().message);
    return;
  }
  showList();
  say("", i18n::tr("review.removed"));
}

void ReviewScreen::sign(const std::string &keyId) {
  if (!open_ || view_.readOnly) {
    return;
  }
  const bool asked = std::any_of(view_.signable.begin(), view_.signable.end(),
                                 [&keyId](const views::ReviewKey &key) { return key.id == keyId; });
  if (!asked) {
    return;
  }
  // At the click, not as shown: the page may have stood open past the operation's deadline.
  if (expired(open_->review.summary, now())) {
    view_.expired = true;
    refresh();
    say(i18n::tr("review.expired_now"));
    return;
  }
  op::Operation signedCopy = open_->review.operation;
  if (auto signedIt = signWithVault(session_.vault, keyId, signedCopy); !signedIt) {
    say(signedIt.error().message);
    return;
  }
  auto kept = store_.keep(signedCopy, kMade, kKeyPrefix + keyId);
  if (!kept) {
    say(kept.error().message);
    return;
  }
  if (!show(open_->meta.id)) {
    return;
  }
  const auto key = session_.vault.key(keyId);
  say("", i18n::tr("review.signed_with", {{"key", key ? key.value().label : keyId}}));
}

void ReviewScreen::addCopies() {
  if (!open_ || view_.readOnly) {
    return;
  }
  app_->chooseFilesToOpen(operationFiles(), [this](std::vector<std::string> paths) {
    if (!paths.empty()) {
      addCopyFiles(paths);
    }
  });
}

void ReviewScreen::addCopyFiles(const std::vector<std::string> &paths) {
  if (!open_) {
    return;
  }
  const std::string id = open_->meta.id;
  // Every file is read first: one that is another operation, or damaged, adds nothing from any of them.
  std::vector<std::pair<std::string, op::Operation>> copies;
  for (const auto &path : paths) {
    auto read = openOperation(path);
    if (!read) {
      say(read.error().message + ".");
      return;
    }
    if (OperationStore::idOf(read.value().operation) != id) {
      say(otherOperationWords(open_->review.operation, read.value().operation, fileName(path)));
      return;
    }
    copies.emplace_back(path, std::move(read.value().operation));
  }
  size_t gained = 0;
  for (const auto &[path, copy] : copies) {
    auto kept = store_.keep(copy, kFilePrefix + fileName(path), kFilePrefix + fileName(path));
    if (!kept) {
      show(id);
      say(kept.error().message);
      return;
    }
    gained += kept.value().added;
  }
  if (!show(id)) {
    return;
  }
  say("", gained == 0 ? i18n::tr("review.copies_none") : i18n::counted("review.copies_added", gained));
}

std::string ReviewScreen::acceptDroppedFiles(const std::vector<std::string> &paths) {
  for (const auto &path : paths) {
    if (!matchesFilters(path, operationFiles())) {
      return i18n::tr("review.drop.operation_files");
    }
  }
  if (open_) { // an operation is open: the files are copies of it, signed apart
    if (view_.readOnly) {
      return i18n::tr("review.drop.submitted");
    }
    if (paths.size() == 1) {
      auto other = openOperation(paths.front());
      if (other && OperationStore::idOf(other.value().operation) != open_->meta.id) {
        return otherOperationWords(open_->review.operation, other.value().operation, i18n::tr("review.that_file"));
      }
    }
    addCopyFiles(paths);
  } else if (paths.size() == 1) {
    keepFile(paths.front(), false);
  } else {
    return i18n::tr("review.drop.one");
  }
  return "";
}

void ReviewScreen::exportOpen() {
  if (open_) {
    exportEntry(open_->meta.id, open_->meta.origin);
  }
}

void ReviewScreen::exportKept(const std::string &id) {
  auto opened = store_.open(id);
  if (!opened) {
    say(opened.error().message);
    return;
  }
  exportEntry(id, opened.value().meta.origin);
}

void ReviewScreen::exportEntry(const std::string &id, const std::string &origin) {
  // The file it came from, as "<name>.signed": else the operation's id, short.
  std::string suggested = "operation-" + id.substr(0, 8) + "." + kOperationExtension;
  if (origin.starts_with(kFilePrefix)) {
    const std::filesystem::path from(origin.substr(std::string(kFilePrefix).size()));
    std::string stem = from.stem().string();
    if (!stem.ends_with(".signed")) {
      stem += ".signed";
    }
    suggested = stem + "." + kOperationExtension;
  }
  app_->chooseFileToSave(newOperationFiles(), suggested, [this, id](std::optional<std::string> path) {
    if (!path) {
      return;
    }
    if (auto written = store_.exportTo(id, *path); !written) {
      say(written.error().message);
      return;
    }
    say("", i18n::tr("review.exported", {{"file", fileName(*path)}}));
  });
}

void ReviewScreen::submit() {
  if (!open_ || !view_.canSubmit || view_.submitting) {
    return;
  }
  view_.submitting = true;
  view_.submitted = false;
  view_.submitStatus = i18n::tr("review.sending");
  say("", "");
  const std::string id = open_->meta.id;
  session_.submit(open_->review.operation, [this, id](const Session::SubmitProgress &progress) {
    view_.submitStatus = progress.status;
    if (progress.done || progress.failed) {
      view_.submitting = false;
      view_.submitted = progress.done;
    }
    if (progress.done) {
      if (auto marked = store_.markSubmitted(id, progress.block); !marked) {
        view_.error = marked.error().message;
      }
      // Sent: the page shows it as it was sent from here on, as it does when opened again from the list.
      if (open_ && open_->meta.id == id) {
        open_->meta.status = OperationStatus::Submitted;
        open_->meta.block = progress.block;
        view_.readOnly = true;
        view_.readOnlyLine = progress.block != 0
                                 ? i18n::tr("review.read_only_in", {{"block", std::to_string(progress.block)}})
                                 : i18n::tr("review.read_only");
        view_.signable.clear();
      }
    }
    refresh();
  });
}

} // namespace apps::ui_host
