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

std::vector<FileFilter> keyBackupFiles() { return {{i18n::tr("files.key_backups"), "ppkey"}}; }

int64_t nowMs() {
  return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch())
      .count();
}

std::vector<FileFilter> privateKeyFiles() { return {{i18n::tr("files.private_keys"), "key"}}; }
std::vector<FileFilter> vaultBackupFiles() { return {{i18n::tr("files.vault_backups"), "ppbackup"}}; }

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
      keys_.push_back({key.id, key.label, roleWord(key.role), pp::ledger::operation::fingerprint(key.publicKey)});
    }
  } else {
    where_ = "keys";
    error_ = keys.error().message;
  }
  if (auto book = AddressBook::load(session_.vault)) {
    for (const auto &card : book.value().cards()) {
      cards_.push_back({card.name, roleWord(card.role), pp::ledger::operation::fingerprint(card.publicKey)});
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
    say(i18n::tr("keys.name_and_role"));
    return;
  }
  if (!isKeyCardName(newLabel_)) {
    say(i18n::tr("keys.name_rule"));
    return;
  }
  auto key = session_.vault.generateKey(newLabel_, *role);
  if (!key) {
    say(key.error().message);
    return;
  }
  newLabel_.clear();
  reload();
  say("", i18n::tr("keys.made", {{"fingerprint", pp::ledger::operation::fingerprint(key.value().publicKey)}}));
}

bool KeysScreen::keyImportReady(Role &role) {
  const auto chosen = roleFromName(newRole_);
  if (!chosen) {
    say(i18n::tr("keys.role_first"));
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
  app_->chooseFileToOpen(privateKeyFiles(), [this, role](std::optional<std::string> path) {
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
    say(i18n::tr("keys.import_unreadable",
                 {{"key", keyPath.filename().string()}, {"pub", pubPath.filename().string()}}));
    return;
  }
  std::string secret = std::move(privateKey.value());
  const std::string label = newLabel_.empty() ? keyPath.stem().string() : newLabel_;
  if (!isKeyCardName(label)) {
    say(i18n::tr("keys.name_rule"));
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
  say("", i18n::tr("keys.imported_file", {{"label", label}, {"file", keyPath.filename().string()}}));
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
    say(i18n::tr("keys.card_name_bad"));
    return;
  }
  KeyCard card{key.value().label, key.value().role, key.value().publicKey};
  std::string suggested = key.value().label;
  std::replace_if(suggested.begin(), suggested.end(), [](unsigned char c) { return !std::isalnum(c); }, '-');
  const std::vector<FileFilter> cardFile = {{i18n::tr("files.key_cards"), kKeyCardExtension}};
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
    say("", i18n::tr("keys.card_saved"));
  });
}

void KeysScreen::addCard(ui::DataModelHandle, ui::Event &, const ui::VariantList &) {
  where_ = "people";
  app_->chooseFileToOpen(keyCardFiles(), [this](std::optional<std::string> path) {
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
    say(i18n::tr("keys.card_unread", {{"path", path}, {"error", preview.error().message}}));
    return;
  }
  // Shown first: nothing is added until the person compares the fingerprint and confirms.
  previewing_ = true;
  previewName_ = preview.value().name.empty() ? i18n::tr("keys.this_card") : preview.value().name;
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
  say("", i18n::tr("keys.card_added", {{"name", card.name}, {"fingerprint", pp::ledger::operation::fingerprint(card.publicKey)}}));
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
    backupProblem_ = i18n::tr("common.sentence", {{"text", problem}});
    refresh();
    return;
  }
  app_->chooseFileToSave(vaultBackupFiles(), "pp-ledger-apps.ppbackup", [this](std::optional<std::string> path) {
    if (!path) {
      return;
    }
    busy_ = true;
    say("", i18n::tr("keys.writing_backup"));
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
          say(*result, result->empty() ? i18n::tr("keys.backup_written") : "");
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
    backupProblem_ = i18n::tr("keys.key_backup_passphrase_first", {{"problem", problem}});
    refresh();
    return;
  }
  const KeyRow row = keys_[static_cast<size_t>(index)];
  std::string suggested = row.label;
  std::replace_if(suggested.begin(), suggested.end(), [](unsigned char c) { return !std::isalnum(c); }, '-');
  app_->chooseFileToSave(keyBackupFiles(), suggested + ".ppkey", [this, row](std::optional<std::string> path) {
    if (!path) {
      return;
    }
    busy_ = true;
    say("", i18n::tr("keys.sealing"));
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
          say(*result, result->empty() ? i18n::tr("keys.key_backup_written", {{"label", label}}) : "");
        });
  });
}

bool KeysScreen::keyBackupImportReady(Role &role) {
  const auto chosen = roleFromName(newRole_);
  if (backupPassphrase_.empty() || !chosen) {
    say(i18n::tr("keys.backup_import_ready"));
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
  app_->chooseFileToOpen(keyBackupFiles(), [this, role](std::optional<std::string> path) {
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
  say("", i18n::tr("keys.opening_backup"));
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
        say(*result, result->empty() ? i18n::tr("keys.key_imported") : "");
      });
}

bool KeysScreen::restoreReady() {
  if (backupPassphrase_.empty()) {
    say(i18n::tr("keys.passphrase_first"));
    return false;
  }
  return true;
}

void KeysScreen::restore(ui::DataModelHandle, ui::Event &, const ui::VariantList &) {
  where_ = "backup";
  if (!restoreReady()) {
    return;
  }
  app_->chooseFileToOpen(vaultBackupFiles(), [this](std::optional<std::string> path) {
    if (path) {
      restoreFile(*path);
    }
  });
}

void KeysScreen::restoreFile(const std::string &path) {
  where_ = "backup";
  busy_ = true;
  say("", i18n::tr("keys.reading_backup"));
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
        say(*result, result->empty() ? i18n::counted("keys.restored", *added) : "");
      });
}

std::string KeysScreen::acceptDroppedFiles(const std::vector<std::string> &paths) {
  where_.clear(); // a drop belongs to no card: what it says goes in the page's own lines, at the top
  if (paths.size() != 1) {
    return i18n::tr("keys.drop.one_file");
  }
  if (busy_) {
    return i18n::tr("keys.drop.wait");
  }
  const std::string &path = paths.front();
  const std::string extension = fileExtension(path);
  Role role = Role::Admin;
  if (extension == "pub") {
    return i18n::tr("keys.drop.key_not_pub");
  }
  if (extension == "key") {
    if (keyImportReady(role)) {
      importKeyFile(path, role);
    }
  } else if (matchesFilters(path, keyBackupFiles())) {
    if (keyBackupImportReady(role)) {
      importKeyBackupFile(path, role);
    }
  } else if (matchesFilters(path, vaultBackupFiles())) {
    if (restoreReady()) {
      restoreFile(path);
    }
  } else if (matchesFilters(path, keyCardFiles())) {
    if (previewing_) {
      return i18n::tr("keys.drop.card_shown");
    }
    addCardFile(path);
  } else {
    return i18n::tr("keys.drop.what");
  }
  return "";
}

} // namespace apps::ui_host
