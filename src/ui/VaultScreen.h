#pragma once
// Create the vault, or unlock it: the first screen of every app (DESIGN.md § Vault).

#include "ui/Screen.h"
#include "ui/Session.h"

namespace apps::ui_host {

class VaultScreen : public Screen {
public:
  explicit VaultScreen(Session &session) : session_(session) {}
  void willShow() override;

protected:
  std::string modelName() const override { return "vault"; }
  std::string viewName() const override { return "vault.rml"; }
  void bind(ui::DataModelConstructor &model) override;

private:
  /** Enter in a passphrase field (single-line `change` with `linebreak`) hits Unlock / Create. */
  void submit(ui::DataModelHandle, ui::Event &, const ui::VariantList &);
  void unlock(ui::DataModelHandle, ui::Event &, const ui::VariantList &);
  void create(ui::DataModelHandle, ui::Event &, const ui::VariantList &);
  void finish(const std::string &error);
  /**
   * The Language choice: kept for every app at once, read at the next start (UiApp::start). Only once the person
   * has put the focus on it: the select also reports the values the view itself gives it as it loads.
   */
  void chooseLanguage(ui::DataModelHandle, ui::Event &, const ui::VariantList &);
  void focusLanguage(ui::DataModelHandle, ui::Event &, const ui::VariantList &) { languageFocused_ = true; }

  Session &session_;
  bool exists_{false};
  std::string passphrase_;
  std::string confirm_;
  std::string hint_;
  std::string error_;
  std::string notice_;
  /** "system", "en" or "zh-Hans", as kept; and whether it differs from the language running now. */
  std::string languagePick_ = "system";
  bool languageChanged_ = false;
  bool languageFocused_ = false;
  bool busy_{false};
  std::string dir_;
};

} // namespace apps::ui_host
