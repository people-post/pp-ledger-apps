#include "ui/ReviewScreen.h"

#include "ui/UiApp.h"

#include "core/OperationStore.h"
#include "core/SharedFiles.h"
#include "ledger/common/Utilities.h"

#include <algorithm>
#include <chrono>
#include <regex>
#include <filesystem>

namespace apps::ui_host {

namespace op = pp::ledger::operation;

namespace {

int64_t now() {
  return std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count();
}

int indexArg(const ui::VariantList &args) { return args.empty() ? -1 : args[0].Get<int>(-1); }

} // namespace

void ReviewScreen::bind(ui::DataModelConstructor &model) {
  if (auto line = model.RegisterStruct<Line>()) {
    line.RegisterMember("label", &Line::label);
    line.RegisterMember("value", &Line::value);
    line.RegisterMember("detail", &Line::detail);
  }
  if (auto signer = model.RegisterStruct<Signer>()) {
    signer.RegisterMember("name", &Signer::name);
    signer.RegisterMember("done", &Signer::done);
  }
  if (auto key = model.RegisterStruct<SignKey>()) {
    key.RegisterMember("id", &SignKey::id);
    key.RegisterMember("label", &SignKey::label);
  }
  model.RegisterArray<std::vector<Line>>();
  model.RegisterArray<std::vector<Signer>>();
  model.RegisterArray<std::vector<SignKey>>();
  model.Bind("loaded", &loaded_);
  model.Bind("file", &file_);
  model.Bind("title", &title_);
  model.Bind("headline", &headline_);
  model.Bind("lines", &lines_);
  model.Bind("detail_count", &detailCount_);
  model.Bind("deadline", &deadline_);
  model.Bind("expired", &expired_);
  model.Bind("signers", &signers_);
  model.Bind("progress", &progress_);
  model.Bind("complete", &complete_);
  model.Bind("notes", &notes_);
  model.Bind("signable", &signable_);
  model.Bind("can_submit", &canSubmit_);
  model.Bind("submitting", &submitting_);
  model.Bind("submit_status", &submitStatus_);
  model.Bind("submitted", &submitted_);
  model.Bind("against", &against_);
  model.Bind("against_title", &againstTitle_);
  model.Bind("comparing", &comparing_);
  model.Bind("error", &error_);
  model.Bind("notice", &notice_);
  model.BindEventCallback("review_open", &ReviewScreen::chooseFile, this);
  model.BindEventCallback("review_sign", &ReviewScreen::sign, this);
  model.BindEventCallback("review_close", &ReviewScreen::close, this);
  model.BindEventCallback("review_add_copies", &ReviewScreen::addCopies, this);
  model.BindEventCallback("review_export", &ReviewScreen::exportMerged, this);
  model.BindEventCallback("review_submit", &ReviewScreen::submit, this);
}

void ReviewScreen::willShow() {
  if (!pendingPath_.empty() && session_.vault.isUnlocked()) {
    const std::string path = std::move(pendingPath_);
    pendingPath_.clear();
    importFiles({path});
    return;
  }
  // Another screen may have changed or deleted the entry since.
  if (!entryId_.empty() && !submitting_) {
    load(entryId_);
  }
  show();
}

void ReviewScreen::say(const std::string &error, const std::string &notice) {
  error_ = error;
  notice_ = notice;
  refresh();
}

pp::Roe<ReviewScreen::Imported> ReviewScreen::importFile(OperationStore &store, const std::string &path) {
  auto review = openOperation(path);
  if (!review) {
    return review.error();
  }
  const auto &operation = review.value().operation;
  Imported imported;
  imported.id = OperationStore::idOf(operation);
  auto stored = store.list({.id = imported.id});
  if (!stored) {
    return stored.error();
  }
  imported.isNew = stored.value().empty();
  if (imported.isNew) {
    if (auto added = store.add(operation, "Imported file"); !added) {
      return added.error();
    }
    return imported;
  }
  auto gained = store.attachSignedCopy(imported.id, operation, "imported:" + std::filesystem::path(path).filename().string());
  if (!gained) {
    return gained.error();
  }
  imported.gained = gained.value();
  return imported;
}

void ReviewScreen::open(const std::string &path) {
  if (!session_.vault.isUnlocked()) {
    pendingPath_ = path; // imported once the vault is unlocked
    return;
  }
  importFiles({path});
}

void ReviewScreen::importFiles(const std::vector<std::string> &paths) {
  OperationStore store(session_.vault);
  std::string first;
  size_t added = 0;
  size_t gained = 0;
  for (const auto &path : paths) {
    auto imported = importFile(store, path);
    if (!imported) {
      if (!first.empty()) {
        openEntry(first);
      } else {
        review_.reset();
        entryId_.clear();
        show();
      }
      say(imported.error().message);
      return;
    }
    first = first.empty() ? imported.value().id : first;
    added += imported.value().isNew ? 1 : 0;
    gained += imported.value().gained;
  }
  openEntry(first);
  if (paths.size() > 1) {
    say("", "Imported " + std::to_string(paths.size()) + " files: " + std::to_string(added) + " new operation(s), " +
                std::to_string(gained) + " signature(s) added.");
  } else if (added > 0) {
    say("", "Added to your operations.");
  } else {
    say("", gained == 0 ? "No new signatures in that file." : "Added " + std::to_string(gained) + " signature(s).");
  }
}

bool ReviewScreen::load(const std::string &id) {
  OperationStore store(session_.vault);
  auto review = store.open(id);
  const auto listed = store.list({.id = id});
  if (!review || !listed || listed.value().empty()) {
    review_.reset();
    entryId_.clear();
    error_ = !review ? review.error().message : !listed ? listed.error().message : "No operation " + id + " in the vault";
    return false;
  }
  const auto meta = listed.value().front();
  if (id != entryId_) {
    submitStatus_.clear();
    submitted_ = false;
    against_.clear();
    againstTitle_.clear();
  }
  review_ = std::move(review.value());
  entryId_ = id;
  file_ = meta.origin;
  if (meta.status == OperationStatus::Submitted) {
    submitted_ = true;
    submitStatus_ = meta.block != 0 ? "Submitted, in block " + std::to_string(meta.block) + "."
                                            : "Submitted.";
  }
  return true;
}

void ReviewScreen::openEntry(const std::string &id) {
  error_.clear();
  notice_.clear();
  load(id);
  show();
}

void ReviewScreen::reloadAndSay(const std::string &notice) {
  if (load(entryId_)) {
    show();
    say("", notice);
  } else {
    show();
  }
}

void ReviewScreen::show() {
  loaded_ = review_.has_value();
  lines_.clear();
  headline_.clear();
  detailCount_ = 0;
  signers_.clear();
  signable_.clear();
  if (!review_) {
    refresh();
    return;
  }
  const auto &summary = review_->summary;
  const auto &operation = review_->operation;
  title_ = summary.title;
  const auto vaultKeys = session_.vault.keys();
  const std::vector<KeyInfo> keys = vaultKeys ? vaultKeys.value() : std::vector<KeyInfo>{};
  const auto book = AddressBook::load(session_.vault);
  const AddressBook names = book ? book.value() : AddressBook{};
  // Keys people know by name: "a1b2-…" becomes "Alice Chen (a1b2-…)".
  std::vector<std::pair<std::string, std::string>> known;
  for (const auto &card : names.cards()) {
    known.emplace_back(op::fingerprint(card.publicKey), card.name);
  }
  for (const auto &key : keys) {
    known.emplace_back(op::fingerprint(key.publicKey), key.label + ", your key");
  }
  auto namedIn = [&known](std::string text) {
    for (const auto &[fingerprint, name] : known) {
      if (const auto at = text.find(fingerprint); at != std::string::npos) {
        text.replace(at, fingerprint.size(), name + " (" + fingerprint + ")");
      }
    }
    return text;
  };
  headline_ = namedIn(summary.headline);
  // Each line keeps its own mark, so the genesis order below moves it with the line.
  const std::vector<bool> detail = detailLines(summary);
  for (size_t i = 0; i < summary.lines.size(); ++i) {
    const auto &[label, value] = summary.lines[i];
    lines_.push_back({label, namedIn(value), detail[i]});
    detailCount_ += detail[i] ? 1 : 0;
  }
  std::string starts;
  if (operation.kind == op::Kind::Genesis) {
    // Who holds the chain first (keys, accounts: "2 of 3: …"), then its settings.
    static const std::regex keySet(R"(\d+ of \d+:)");
    std::stable_partition(lines_.begin(), lines_.end(), [](const Line &line) {
      return line.label == "Network" || line.label == "Starts" || std::regex_search(line.value, keySet);
    });
    for (const auto &line : lines_) {
      if (line.label == "Starts") {
        starts = "Starts " + line.value;
      }
    }
  }
  expired_ = expired(summary, now());
  deadline_ = summary.validUntil != 0 ? "Sign by " + pp::ledger::utl::formatTimestampLocal(summary.validUntil)
              : !starts.empty()       ? starts
                                      : "No deadline";
  const auto check = op::check(operation);
  for (const auto &key : operation.signers.publicKeys) {
    const bool done = std::find(check.signedBy.begin(), check.signedBy.end(), key) != check.signedBy.end();
    signers_.push_back({signerName(key, names, keys), done});
  }
  progress_ = std::to_string(check.signedBy.size()) + " of " + std::to_string(check.needed);
  complete_ = check.complete();
  notes_ = operation.notes;
  for (const auto &key : keysToSign(operation, keys)) {
    signable_.push_back({key.id, key.label});
  }
  canSubmit_ = static_cast<bool>(session_.submit) && complete_ && !expired_ && operation.kind != op::Kind::Genesis;
  refresh();
  // What the app can check it against: the chain (config, certificates), its own records (the fee
  // app's rounds, for its payouts). A transfer elsewhere compares to nothing: the section stays hidden.
  const bool settings = operation.kind == op::Kind::ConfigUpdate || operation.kind == op::Kind::BeaconCertificate;
  if (session_.compare && !comparing_ &&
      (settings || operation.kind == op::Kind::Transfer || operation.kind == op::Kind::Batch)) {
    comparing_ = true;
    against_.clear();
    againstTitle_ = settings ? "What changes, against the chain now" : "Checked against your records";
    const std::string comparedId = entryId_;
    session_.compare(operation, [this, comparedId](std::vector<std::pair<std::string, std::string>> lines) {
      comparing_ = false;
      if (comparedId != entryId_) {
        return; // another operation was opened meanwhile
      }
      against_.clear();
      for (auto &[label, value] : lines) {
        against_.push_back({label, value});
      }
      refresh();
    });
  }
}

void ReviewScreen::chooseFile(ui::DataModelHandle, ui::Event &, const ui::VariantList &) {
  app_->chooseFileToOpen(kOperationFiles, [this](std::optional<std::string> path) {
    if (path) {
      importFiles({*path});
    }
  });
}

void ReviewScreen::close(ui::DataModelHandle, ui::Event &, const ui::VariantList &) {
  review_.reset();
  entryId_.clear();
  error_.clear();
  notice_.clear();
  show();
}

void ReviewScreen::sign(ui::DataModelHandle, ui::Event &, const ui::VariantList &args) {
  const int index = indexArg(args);
  if (!review_ || index < 0 || index >= static_cast<int>(signable_.size())) {
    return;
  }
  if (expired_) {
    say("This operation has expired: ask for a new one.");
    return;
  }
  op::Operation signedCopy = review_->operation;
  const std::string keyId = signable_[static_cast<size_t>(index)].id;
  if (auto signedIt = signWithVault(session_.vault, keyId, signedCopy); !signedIt) {
    say(signedIt.error().message);
    return;
  }
  OperationStore store(session_.vault);
  if (auto recorded = store.attachSignedCopy(entryId_, signedCopy, "vault:" + keyId); !recorded) {
    say(recorded.error().message);
    return;
  }
  reloadAndSay(op::check(signedCopy).complete() ? "Signed: it has enough signatures."
                                                : "Signed. Export it to send to the other signers.");
}

void ReviewScreen::addCopies(ui::DataModelHandle, ui::Event &, const ui::VariantList &) {
  if (!review_) {
    return;
  }
  app_->chooseFilesToOpen(kOperationFiles, [this](std::vector<std::string> paths) {
    if (!paths.empty()) {
      addCopyFiles(paths);
    }
  });
}

void ReviewScreen::addCopyFiles(const std::vector<std::string> &paths) {
  if (!review_) {
    return;
  }
  OperationStore store(session_.vault);
  size_t gained = 0;
  std::string problem;
  for (const auto &path : paths) {
    auto copy = openOperation(path);
    auto added = copy ? store.attachSignedCopy(entryId_, copy.value().operation,
                                               "imported:" + std::filesystem::path(path).filename().string())
                      : pp::Roe<size_t>(copy.error());
    if (!added) {
      problem = added.error().message + ".";
      break;
    }
    gained += added.value();
  }
  if (!problem.empty()) {
    if (load(entryId_)) {
      show();
    }
    say(problem);
    return;
  }
  reloadAndSay(gained == 0 ? "No new signatures in those copies."
                           : "Added " + std::to_string(gained) + " signature(s).");
}

std::string ReviewScreen::acceptDroppedFiles(const std::vector<std::string> &paths) {
  for (const auto &path : paths) {
    if (!matchesFilters(path, kOperationFiles)) {
      return "Drop operation files (.ppop, or the .json ones saved before).";
    }
  }
  importFiles(paths);
  return "";
}

void ReviewScreen::exportMerged(ui::DataModelHandle, ui::Event &, const ui::VariantList &) {
  if (!review_) {
    return;
  }
  const std::string id = entryId_;
  const std::string suggested = "operation-" + id.substr(0, 8) + "." + kOperationExtension;
  app_->chooseFileToSave(kNewOperationFiles, suggested, [this, id](std::optional<std::string> path) {
    if (!path) {
      return;
    }
    OperationStore store(session_.vault);
    if (auto saved = store.exportTo(id, *path); !saved) {
      say(saved.error().message);
      return;
    }
    say("", "Saved " + std::filesystem::path(*path).filename().string() + ".");
  });
}

void ReviewScreen::submit(ui::DataModelHandle, ui::Event &, const ui::VariantList &) {
  if (!review_ || !canSubmit_ || submitting_) {
    return;
  }
  submitting_ = true;
  submitted_ = false;
  submitStatus_ = "Sending…";
  say("", "");
  const std::string id = entryId_;
  session_.submit(review_->operation, [this, id](const Session::SubmitProgress &progress) {
    if (progress.done || progress.failed) {
      submitting_ = false;
    }
    std::string recordError;
    if (progress.done) {
      OperationStore store(session_.vault);
      if (auto marked = store.markSubmitted(id, progress.block); !marked) {
        recordError = "Submitted, but not recorded: " + marked.error().message;
      }
    }
    if (id != entryId_) {
      return; // another operation is open: this one's status shows when it is reopened
    }
    submitStatus_ = progress.status;
    submitted_ = progress.done;
    if (!recordError.empty()) {
      error_ = recordError;
    }
    refresh();
  });
}

} // namespace apps::ui_host
