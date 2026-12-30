#include "ui/KeysScreen.h"

#include "ui/UiApp.h"

#include "core/AddressBook.h"
#include "core/AtomicFile.h"
#include "core/KeyBackups.h"
#include "core/KeyCard.h"
#include "ledger/common/Utilities.h"
#include "ledger/operation/Operation.h"

#include <sodium.h>

#include <algorithm>
#include <chrono>
#include <cctype>
#include <filesystem>
#include <memory>

namespace apps::ui_host {

namespace {

const std::vector<FileFilter> kKeyBackups = {{"Key backups", "ppkey"}};

const char *kKeyNameRule = "A key's name is 1 to 64 characters, with no line break: it is its key card's name.";
int64_t nowMs() {
  return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch())
      .count();
}

const std::vector<FileFilter> kKeyFiles = {{"Private keys (pp-client keygen)", "key"}};
const std::vector<FileFilter> kBackups = {{"Vault backups", "ppbackup"}};

std::string trimmed(std::string text) {
  text.erase(std::remove_if(text.begin(), text.end(), [](unsigned char c) { return std::isspace(c); }), text.end());
  return text;
}

int indexArg(const ui::VariantList &args) { return args.empty() ? -1 : args[0].Get<int>(-1); }

} // namespace

void KeysScreen::bind(ui::DataModelConstructor &model) {
  if (auto row = model.RegisterStruct<KeyRow>()) {
    row.RegisterMember("id", &KeyRow::id);
    row.RegisterMember("label", &KeyRow::label);
    row.RegisterMember("role", &KeyRow::role);
    row.RegisterMember("fingerprint", &KeyRow::fingerprint);
  }
  if (auto row = model.RegisterStruct<CardRow>()) {
    row.RegisterMember("name", &CardRow::name);
    row.RegisterMember("role", &CardRow::role);
    row.RegisterMember("fingerprint", &CardRow::fingerprint);
  }
  if (auto row = model.RegisterStruct<PreviewLine>()) {
    row.RegisterMember("what", &PreviewLine::what);
    row.RegisterMember("fingerprint", &PreviewLine::fingerprint);
    row.RegisterMember("usable", &PreviewLine::usable);
  }
  model.RegisterArray<std::vector<KeyRow>>();
  model.RegisterArray<std::vector<CardRow>>();
  model.RegisterArray<std::vector<PreviewLine>>();
  model.Bind("previewing", &previewing_);
  model.Bind("preview_can_add", &previewCanAdd_);
  model.Bind("preview_name", &previewName_);
  model.Bind("preview_problem", &previewProblem_);
  model.Bind("preview_lines", &previewLines_);
  model.Bind("keys", &keys_);
  model.Bind("cards", &cards_);
  model.Bind("new_label", &newLabel_);
  model.Bind("new_role", &newRole_);
  model.Bind("backup_passphrase", &backupPassphrase_);
  model.Bind("backup_problem", &backupProblem_);
  model.Bind("where", &where_);
  model.Bind("error", &error_);
  model.Bind("notice", &notice_);
  model.Bind("busy", &busy_);
  model.BindEventCallback("keys_generate", &KeysScreen::generate, this);
  model.BindEventCallback("keys_import", &KeysScreen::importKey, this);
  model.BindEventCallback("keys_export_card", &KeysScreen::exportCard, this);
  model.BindEventCallback("keys_add_card", &KeysScreen::addCard, this);
  model.BindEventCallback("keys_confirm_card", &KeysScreen::confirmCard, this);
  model.BindEventCallback("keys_cancel_card", &KeysScreen::cancelCard, this);
  model.BindEventCallback("keys_export_backup", &KeysScreen::exportKeyBackup, this);
  model.BindEventCallback("keys_import_backup", &KeysScreen::importKeyBackup, this);
  model.BindEventCallback("keys_remove_card", &KeysScreen::removeCard, this);
  model.BindEventCallback("keys_backup", &KeysScreen::backup, this);
  model.BindEventCallback("keys_restore", &KeysScreen::restore, this);
}

void KeysScreen::willShow() {
  error_.clear();
  notice_.clear();
  reload();
}

void KeysScreen::reload() {
  keys_.clear();
  cards_.clear();
  cardKeys_.clear();
  if (auto keys = session_.vault.keys()) {
    for (const auto &key : keys.value()) {
      keys_.push_back({key.id, key.label, roleTitle(key.role), pp::ledger::operation::fingerprint(key.publicKey)});
    }
  } else {
    where_ = "keys";
    error_ = keys.error().message;
  }
  if (auto book = AddressBook::load(session_.vault)) {
    for (const auto &card : book.value().cards()) {
      cards_.push_back({card.name, roleTitle(card.role), pp::ledger::operation::fingerprint(card.publicKey)});
      cardKeys_.push_back(card.publicKey);
    }
  } else {
    where_ = "people";
    error_ = book.error().message;
  }
  refresh();
}

void KeysScreen::say(const std::string &error, const std::string &notice) {
  error_ = error;
  notice_ = notice;
  backupProblem_.clear();
  refresh();
}

void KeysScreen::generate(ui::DataModelHandle, ui::Event &, const ui::VariantList &) {
  where_ = "keys";
  const auto role = roleFromName(newRole_);
  if (newLabel_.empty() || !role) {
    say("Name the key (whose it is, what for) and choose its role.");
    return;
  }
  if (!isKeyCardName(newLabel_)) {
    say(kKeyNameRule);
    return;
  }
  auto key = session_.vault.generateKey(newLabel_, *role);
  if (!key) {
    say(key.error().message);
    return;
  }
  newLabel_.clear();
  reload();
  say("", "Made key " + pp::ledger::operation::fingerprint(key.value().publicKey) +
              ". Back up the vault now: a lost key cannot be made again.");
}

bool KeysScreen::keyImportReady(Role &role) {
  const auto chosen = roleFromName(newRole_);
  if (!chosen) {
    say("Choose the key's role first.");
    return false;
  }
  role = *chosen;
  return true;
}

void KeysScreen::importKey(ui::DataModelHandle, ui::Event &, const ui::VariantList &) {
  where_ = "keys";
  Role role = Role::Admin;
  if (!keyImportReady(role)) {
    return;
  }
  app_->chooseFileToOpen(kKeyFiles, [this, role](std::optional<std::string> path) {
    if (path) {
      importKeyFile(*path, role);
    }
  });
}

void KeysScreen::importKeyFile(const std::string &path, Role role) {
  where_ = "keys";
  // pp-client keygen -o <name> writes <name>.key and <name>.pub side by side.
  const std::filesystem::path keyPath(path);
  const std::filesystem::path pubPath = std::filesystem::path(keyPath).replace_extension(".pub");
  auto privateKey = pp::ledger::utl::readPrivateKey(keyPath.string(), "");
  auto pubText = readFile(pubPath.string());
  if (!privateKey || !pubText) {
    say("Cannot read " + keyPath.filename().string() + " and " + pubPath.filename().string() +
        " (pp-client keygen writes both).");
    return;
  }
  std::string secret = std::move(privateKey.value());
  const std::string label = newLabel_.empty() ? keyPath.stem().string() : newLabel_;
  if (!isKeyCardName(label)) {
    say(kKeyNameRule);
    return;
  }
  auto key = session_.vault.importKey(label, role, secret, pp::ledger::utl::hexDecode(trimmed(pubText.value())));
  sodium_memzero(secret.data(), secret.size());
  if (!key) {
    say(key.error().message);
    return;
  }
  newLabel_.clear();
  reload();
  say("", "Imported " + label + ". Delete " + keyPath.filename().string() +
              " from where it was: the vault keeps it encrypted.");
}

void KeysScreen::exportCard(ui::DataModelHandle, ui::Event &, const ui::VariantList &args) {
  where_ = "keys";
  const int index = indexArg(args);
  if (index < 0 || index >= static_cast<int>(keys_.size())) {
    return;
  }
  auto key = session_.vault.key(keys_[static_cast<size_t>(index)].id);
  if (!key) {
    say(key.error().message);
    return;
  }
  if (!isKeyCardName(key.value().label)) {
    say("This key's name is not one a key card can carry (1 to 64 characters, no line break): the card is not made.");
    return;
  }
  KeyCard card{key.value().label, key.value().role, key.value().publicKey};
  std::string suggested = key.value().label;
  std::replace_if(suggested.begin(), suggested.end(), [](unsigned char c) { return !std::isalnum(c); }, '-');
  const std::vector<FileFilter> cardFile = {{"Key cards", kKeyCardExtension}};
  const std::string id = key.value().id;
  suggested += std::string(".") + kKeyCardExtension;
  app_->chooseFileToSave(cardFile, suggested, [this, card, id](std::optional<std::string> path) {
    if (!path) {
      return;
    }
    const auto sign = [this, &id](const std::string &message) { return session_.vault.sign(id, message); };
    if (auto saved = saveKeyCard(card, sign, *path); !saved) {
      say(saved.error().message);
      return;
    }
    say("", "Key card saved: hand it to whoever builds the operations you sign.");
  });
}

void KeysScreen::addCard(ui::DataModelHandle, ui::Event &, const ui::VariantList &) {
  where_ = "people";
  app_->chooseFileToOpen(kKeyCardFiles, [this](std::optional<std::string> path) {
    if (path) {
      addCardFile(*path);
    }
  });
}

void KeysScreen::addCardFile(const std::string &path) {
  where_ = "people";
  auto text = readFile(path);
  auto preview = text ? previewKeyCard(text.value(), nowMs()) : pp::Roe<KeyCardPreview>(text.error());
  if (!preview) {
    say(path + ": " + preview.error().message);
    return;
  }
  // Shown first: nothing is added until the person compares the fingerprint and confirms.
  previewing_ = true;
  previewName_ = preview.value().name.empty() ? "This card" : preview.value().name;
  previewLines_.clear();
  for (const auto &line : preview.value().lines) {
    previewLines_.push_back({line.what, line.fingerprint, line.usable});
  }
  previewKey_ = preview.value().key;
  previewCanAdd_ = previewKey_.has_value();
  previewProblem_ = preview.value().problem;
  say("", "");
}

void KeysScreen::confirmCard(ui::DataModelHandle, ui::Event &, const ui::VariantList &) {
  where_ = "people";
  if (!previewKey_) {
    return;
  }
  const KeyCard card = *previewKey_;
  auto book = AddressBook::load(session_.vault);
  if (!book) {
    say(book.error().message);
    return;
  }
  book.value().put(card);
  if (auto saved = book.value().save(session_.vault); !saved) {
    say(saved.error().message);
    return;
  }
  clearPreview();
  reload();
  say("", "Added " + card.name + " (" + pp::ledger::operation::fingerprint(card.publicKey) + ").");
}

void KeysScreen::cancelCard(ui::DataModelHandle, ui::Event &, const ui::VariantList &) {
  where_ = "people";
  clearPreview();
  refresh();
}

void KeysScreen::clearPreview() {
  previewing_ = false;
  previewCanAdd_ = false;
  previewName_.clear();
  previewProblem_.clear();
  previewLines_.clear();
  previewKey_.reset();
}

void KeysScreen::removeCard(ui::DataModelHandle, ui::Event &, const ui::VariantList &args) {
  where_ = "people";
  const int index = indexArg(args);
  if (index < 0 || index >= static_cast<int>(cardKeys_.size())) {
    return;
  }
  auto book = AddressBook::load(session_.vault);
  if (!book) {
    say(book.error().message);
    return;
  }
  book.value().remove(cardKeys_[static_cast<size_t>(index)]);
  if (auto saved = book.value().save(session_.vault); !saved) {
    say(saved.error().message);
    return;
  }
  reload();
}

void KeysScreen::backup(ui::DataModelHandle, ui::Event &, const ui::VariantList &) {
  where_ = "backup";
  if (auto problem = Vault::passphraseProblem(backupPassphrase_); !problem.empty()) {
    say("");
    backupProblem_ = problem + ".";
    refresh();
    return;
  }
  app_->chooseFileToSave(kBackups, "pp-ledger-apps.ppbackup", [this](std::optional<std::string> path) {
    if (!path) {
      return;
    }
    busy_ = true;
    say("", "Writing the backup…");
    auto passphrase = std::make_shared<std::string>(backupPassphrase_);
    auto result = std::make_shared<std::string>();
    app_->runInBackground(
        [this, passphrase, result, path = *path] {
          if (auto written = session_.vault.exportBackup(path, *passphrase); !written) {
            *result = written.error().message;
          }
          sodium_memzero(passphrase->data(), passphrase->size());
        },
        [this, result] {
          busy_ = false;
          sodium_memzero(backupPassphrase_.data(), backupPassphrase_.size());
          backupPassphrase_.clear();
          say(*result, result->empty() ? "Backup written. Keep it on a stick, away from this machine." : "");
        });
  });
}

void KeysScreen::exportKeyBackup(ui::DataModelHandle, ui::Event &, const ui::VariantList &args) {
  where_ = "keys";
  const int index = indexArg(args);
  if (index < 0 || index >= static_cast<int>(keys_.size())) {
    return;
  }
  if (auto problem = Vault::passphraseProblem(backupPassphrase_); !problem.empty()) {
    say("");
    backupProblem_ = problem + ". Set the key backup's passphrase under Backup first.";
    refresh();
    return;
  }
  const KeyRow row = keys_[static_cast<size_t>(index)];
  std::string suggested = row.label;
  std::replace_if(suggested.begin(), suggested.end(), [](unsigned char c) { return !std::isalnum(c); }, '-');
  app_->chooseFileToSave(kKeyBackups, suggested + ".ppkey", [this, row](std::optional<std::string> path) {
    if (!path) {
      return;
    }
    busy_ = true;
    say("", "Sealing the key…");
    auto passphrase = std::make_shared<std::string>(backupPassphrase_);
    auto result = std::make_shared<std::string>();
    app_->runInBackground(
        [this, passphrase, result, id = row.id, path = *path] {
          auto json = apps::exportKeyBackup(session_.vault, id, *passphrase);
          sodium_memzero(passphrase->data(), passphrase->size());
          if (!json) {
            *result = json.error().message;
            return;
          }
          if (auto written = writeFileAtomic(path, json.value()); !written) {
            *result = written.error().message;
          }
        },
        [this, result, label = row.label] {
          busy_ = false;
          say(*result, result->empty() ? "Key backup of " + label +
                                             " written: any wallet that reads key backups takes it, with its passphrase."
                                       : "");
        });
  });
}

bool KeysScreen::keyBackupImportReady(Role &role) {
  const auto chosen = roleFromName(newRole_);
  if (backupPassphrase_.empty() || !chosen) {
    say("Choose the key's role (Add a key), and type the key backup's passphrase (Backup) first.");
    return false;
  }
  role = *chosen;
  return true;
}

void KeysScreen::importKeyBackup(ui::DataModelHandle, ui::Event &, const ui::VariantList &) {
  where_ = "keys";
  Role role = Role::Admin;
  if (!keyBackupImportReady(role)) {
    return;
  }
  app_->chooseFileToOpen(kKeyBackups, [this, role](std::optional<std::string> path) {
    if (path) {
      importKeyBackupFile(*path, role);
    }
  });
}

void KeysScreen::importKeyBackupFile(const std::string &path, Role role) {
  where_ = "keys";
  auto text = readFile(path);
  if (!text) {
    say(text.error().message);
    return;
  }
  busy_ = true;
  say("", "Opening the key backup…");
  auto passphrase = std::make_shared<std::string>(backupPassphrase_);
  auto result = std::make_shared<std::string>();
  auto json = std::make_shared<std::string>(text.value());
  app_->runInBackground(
      [this, passphrase, result, json, role] {
        auto key = apps::importKeyBackup(session_.vault, *json, *passphrase, role);
        sodium_memzero(passphrase->data(), passphrase->size());
        *result = key ? "" : key.error().message;
      },
      [this, result] {
        busy_ = false;
        reload();
        say(*result, result->empty() ? "Key imported. Back the vault up." : "");
      });
}

bool KeysScreen::restoreReady() {
  if (backupPassphrase_.empty()) {
    say("Type the backup's passphrase first.");
    return false;
  }
  return true;
}

void KeysScreen::restore(ui::DataModelHandle, ui::Event &, const ui::VariantList &) {
  where_ = "backup";
  if (!restoreReady()) {
    return;
  }
  app_->chooseFileToOpen(kBackups, [this](std::optional<std::string> path) {
    if (path) {
      restoreFile(*path);
    }
  });
}

void KeysScreen::restoreFile(const std::string &path) {
  where_ = "backup";
  busy_ = true;
  say("", "Reading the backup…");
  auto passphrase = std::make_shared<std::string>(backupPassphrase_);
  auto result = std::make_shared<std::string>();
  auto added = std::make_shared<size_t>(0);
  app_->runInBackground(
      [this, passphrase, result, added, path] {
        if (auto restored = session_.vault.importBackup(path, *passphrase)) {
          *added = restored.value().size();
        } else {
          *result = restored.error().message;
        }
        sodium_memzero(passphrase->data(), passphrase->size());
      },
      [this, result, added] {
        busy_ = false;
        sodium_memzero(backupPassphrase_.data(), backupPassphrase_.size());
        backupPassphrase_.clear();
        reload();
        say(*result, result->empty() ? "Restored " + std::to_string(*added) + " key(s)." : "");
      });
}

std::string KeysScreen::acceptDroppedFiles(const std::vector<std::string> &paths) {
  if (paths.size() != 1) {
    return "Drop one file at a time.";
  }
  if (busy_) {
    return "Wait for the current step to finish.";
  }
  const std::string &path = paths.front();
  const std::string extension = fileExtension(path);
  Role role = Role::Admin;
  if (extension == "pub") {
    return "Drop the .key file: its .pub beside it is read with it.";
  }
  if (extension == "key") {
    if (keyImportReady(role)) {
      importKeyFile(path, role);
    }
  } else if (matchesFilters(path, kKeyBackups)) {
    if (keyBackupImportReady(role)) {
      importKeyBackupFile(path, role);
    }
  } else if (matchesFilters(path, kBackups)) {
    if (restoreReady()) {
      restoreFile(path);
    }
  } else if (matchesFilters(path, kKeyCardFiles)) {
    if (previewing_) {
      return "Add the key card shown to people, or cancel it, first.";
    }
    addCardFile(path);
  } else {
    return "Drop a key (.key), a key backup (.ppkey), a vault backup (.ppbackup) or a key card (.ppcard).";
  }
  return "";
}

} // namespace apps::ui_host
