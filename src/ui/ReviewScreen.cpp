#include "ui/ReviewScreen.h"

#include "ui/UiApp.h"

#include "core/SharedFiles.h"
#include "core/TransferFacts.h"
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
  model.Bind("unsaved", &unsaved_);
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
  model.BindEventCallback("review_save", &ReviewScreen::saveMerged, this);
  model.BindEventCallback("review_submit", &ReviewScreen::submit, this);
}

void ReviewScreen::willShow() { show(); }

void ReviewScreen::say(const std::string &error, const std::string &notice) {
  error_ = error;
  notice_ = notice;
  refresh();
}

void ReviewScreen::open(const std::string &path) {
  auto review = openOperation(path);
  if (!review) {
    review_.reset();
    show();
    say(review.error().message);
    return;
  }
  review_ = std::move(review.value());
  path_ = path;
  unsaved_ = false;
  submitStatus_.clear();
  submitted_ = false;
  error_.clear();
  notice_.clear();
  show();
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
  file_ = std::filesystem::path(path_).filename().string();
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
  // A transfer lists what the wallet's confirmation does, minus the balances: the Signer reads no chain. Its To, Amount
  // and Fee lines are restated by those rows.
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
    for (const auto &[label, value] : confirmationLines(facts)) {
      lines_.push_back({label, value, false});
    }
  }
  for (size_t i = 0; i < summary.lines.size(); ++i) {
    const auto &[label, value] = summary.lines[i];
    if (facts.money.known && (label == "To" || label == "Amount" || label == "Fee")) {
      continue;
    }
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
    const std::string comparedPath = path_;
    session_.compare(operation, [this, comparedPath](std::vector<std::pair<std::string, std::string>> lines) {
      comparing_ = false;
      if (comparedPath != path_) {
        return; // another file was opened meanwhile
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
      open(*path);
    }
  });
}

void ReviewScreen::close(ui::DataModelHandle, ui::Event &, const ui::VariantList &) {
  unsaved_ = false;
  review_.reset();
  path_.clear();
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
  auto key = session_.vault.key(keyId);
  const std::string suggested = signedCopyPath(path_, key ? key.value().publicKey : std::string());
  app_->chooseFileToSave(kNewOperationFiles, suggested, [this, signedCopy](std::optional<std::string> path) {
    if (!path) {
      return;
    }
    if (auto saved = op::save(signedCopy, *path); !saved) {
      say(saved.error().message);
      return;
    }
    review_->operation = signedCopy;
    review_->signatures = op::check(signedCopy);
    path_ = *path;
    unsaved_ = false;
    show();
    say("", "Signed. Send " + std::filesystem::path(*path).filename().string() +
                " back to whoever collects the signatures.");
  });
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
  auto added = apps::addCopies(*review_, paths);
  if (!added) {
    say(added.error().message + ".");
    return;
  }
  const size_t gained = added.value();
  unsaved_ = gained > 0;
  show();
  say("", gained == 0 ? "No new signatures in those copies."
                      : "Added " + std::to_string(gained) + " signature(s). Save the merged operation.");
}

std::string ReviewScreen::acceptDroppedFiles(const std::vector<std::string> &paths) {
  for (const auto &path : paths) {
    if (!matchesFilters(path, kOperationFiles)) {
      return "Drop operation files (.ppop, or the .json ones saved before).";
    }
  }
  if (review_) { // an operation is open: the files are copies of it, signed apart
    if (paths.size() == 1) {
      auto other = openOperation(paths.front());
      if (other && !op::merge({review_->operation, other.value().operation})) {
        return "That is another operation. Close this operation to open another.";
      }
    }
    addCopyFiles(paths);
  } else if (paths.size() == 1) {
    open(paths.front());
  } else {
    return "Drop one operation file to open it.";
  }
  return "";
}

void ReviewScreen::saveMerged(ui::DataModelHandle, ui::Event &, const ui::VariantList &) {
  if (!review_) {
    return;
  }
  std::filesystem::path suggested(path_);
  suggested.replace_filename(suggested.stem().string() + ".merged." + kOperationExtension);
  app_->chooseFileToSave(kNewOperationFiles, suggested.string(), [this](std::optional<std::string> path) {
    if (!path || !review_) {
      return;
    }
    if (auto saved = op::save(review_->operation, *path); !saved) {
      say(saved.error().message);
      return;
    }
    path_ = *path;
    unsaved_ = false;
    show();
    say("", review_->signatures.complete()
                ? "Saved " + std::filesystem::path(*path).filename().string() + ": complete, ready to submit."
                : "Saved " + std::filesystem::path(*path).filename().string() + ".");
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
  session_.submit(review_->operation, [this](const Session::SubmitProgress &progress) {
    submitStatus_ = progress.status;
    if (progress.done || progress.failed) {
      submitting_ = false;
      submitted_ = progress.done;
    }
    refresh();
  });
}

} // namespace apps::ui_host
