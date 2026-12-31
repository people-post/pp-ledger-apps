#include "ui/VaultScreen.h"

#include "core/Localization.h"

#include "ui/UiApp.h"

#include <ui/dom/Element.h>
#include <ui/dom/ElementDocument.h>
#include <ui/dom/Event.h>

#include <sodium.h>

#include <memory>

namespace apps::ui_host {

namespace {

void wipe(std::string &secret) {
  if (!secret.empty()) {
    sodium_memzero(secret.data(), secret.size());
    secret.clear();
  }
}

} // namespace

void VaultScreen::bind(ui::DataModelConstructor &model) {
  model.Bind("exists", &exists_);
  model.Bind("passphrase", &passphrase_);
  model.Bind("confirm", &confirm_);
  model.Bind("hint", &hint_);
  model.Bind("error", &error_);
  model.Bind("notice", &notice_);
  model.Bind("busy", &busy_);
  model.Bind("dir", &dir_);
  model.BindEventCallback("vault_submit", &VaultScreen::submit, this);
  model.BindEventCallback("vault_unlock", &VaultScreen::unlock, this);
  model.BindEventCallback("vault_create", &VaultScreen::create, this);
  model.Bind("language_pick", &languagePick_);
  model.Bind("language_changed", &languageChanged_);
  model.BindEventCallback("language_choose", &VaultScreen::chooseLanguage, this);
  model.BindEventCallback("language_focus", &VaultScreen::focusLanguage, this);
}

void VaultScreen::chooseLanguage(ui::DataModelHandle, ui::Event &event, const ui::VariantList &) {
  // The select's own value: the bound `language_pick` may be written after this listener runs.
  const std::string pick = event.GetParameter<std::string>("value", languagePick_);
  if (!languageFocused_) {
    return;
  }
  if (auto kept = i18n::keepLanguage(UiApp::settingsPath(), pick); !kept) {
    error_ = kept.error().message;
    refresh();
    return;
  }
  languagePick_ = pick;
  languageChanged_ = i18n::resolveLanguage(pick, app_->systemLocales()) != app_->language();
  refresh();
}

void VaultScreen::submit(ui::DataModelHandle model, ui::Event &event, const ui::VariantList &args) {
  // Typing also fires change: the hint follows it; only Enter on a single-line field sets linebreak (pp-cpp-ui).
  if (!exists_) {
    hint_ = passphrase_.empty() ? "" : Vault::passphraseProblem(passphrase_);
    refresh();
  }
  if (!event.GetParameter("linebreak", false)) {
    return;
  }
  if (exists_) {
    unlock(model, event, args);
    return;
  }
  // Creating: Enter in the first field moves to confirm when that is still empty.
  ui::Element *target = event.GetTargetElement();
  if (confirm_.empty() && target && target->GetId() == "create-passphrase") {
    if (ui::ElementDocument *doc = document()) {
      if (ui::Element *confirm = doc->GetElementById("create-confirm")) {
        confirm->Focus();
        return;
      }
    }
  }
  create(model, event, args);
}

void VaultScreen::willShow() {
  exists_ = session_.vault.exists();
  dir_ = session_.vault.dir();
  wipe(passphrase_);
  wipe(confirm_);
  hint_.clear();
  error_.clear();
  notice_ = session_.lockedBecause;
  session_.lockedBecause.clear();
  busy_ = false;
  languagePick_ = i18n::keptLanguage(UiApp::settingsPath());
  languageFocused_ = false;
  languageChanged_ = i18n::resolveLanguage(languagePick_, app_->systemLocales()) != app_->language();
  refresh();
}

void VaultScreen::finish(const std::string &error) {
  busy_ = false;
  wipe(passphrase_);
  wipe(confirm_);
  hint_.clear();
  error_ = error;
  refresh();
  if (error.empty()) {
    session_.navigate(""); // the app's first screen
  }
}

void VaultScreen::unlock(ui::DataModelHandle, ui::Event &, const ui::VariantList &) {
  if (busy_) {
    return;
  }
  if (passphrase_.empty()) {
    error_ = i18n::tr("vault.type_passphrase");
    refresh();
    return;
  }
  busy_ = true;
  error_.clear();
  refresh();
  // Argon2id at sensitive limits takes seconds: off the UI thread.
  auto passphrase = std::make_shared<std::string>(passphrase_);
  auto result = std::make_shared<std::string>();
  app_->runInBackground(
      [this, passphrase, result] {
        if (auto unlocked = session_.vault.unlock(*passphrase); !unlocked) {
          *result = unlocked.error().message + ".";
        }
        wipe(*passphrase);
      },
      [this, result] { finish(*result); });
}

void VaultScreen::create(ui::DataModelHandle, ui::Event &, const ui::VariantList &) {
  if (busy_) {
    return;
  }
  if (auto problem = Vault::passphraseProblem(passphrase_); !problem.empty()) {
    error_ = problem + ".";
    refresh();
    return;
  }
  if (passphrase_ != confirm_) {
    error_ = i18n::tr("vault.passphrases_differ");
    refresh();
    return;
  }
  busy_ = true;
  error_.clear();
  refresh();
  auto passphrase = std::make_shared<std::string>(passphrase_);
  auto result = std::make_shared<std::string>();
  app_->runInBackground(
      [this, passphrase, result] {
        if (auto created = session_.vault.create(*passphrase); !created) {
          *result = created.error().message + ".";
        }
        wipe(*passphrase);
      },
      [this, result] { finish(*result); });
}

} // namespace apps::ui_host
