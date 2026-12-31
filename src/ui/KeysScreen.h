#pragma once
// The keys in the vault and the people in the address book: make or import a key, hand out its key
// card, add others' cards, back the vault up or restore it (DESIGN.md § Vault, § The genesis
// ceremony).

#include "ui/Screen.h"
#include "ui/Session.h"

#include "core/KeyCard.h"

#include <optional>

#include <vector>

namespace apps::ui_host {

class KeysScreen : public Screen {
public:
  /** `role`: the role new keys start with ("admin", "owner", …: Roles.h). */
  explicit KeysScreen(Session &session, std::string role = "admin") : session_(session), newRole_(std::move(role)) {}
  void willShow() override;
  std::string acceptDroppedFiles(const std::vector<std::string> &paths) override;

  struct KeyRow {
    std::string id;
    std::string label;
    std::string role;
    std::string fingerprint;
  };
  struct CardRow {
    std::string name;
    std::string role;
    std::string fingerprint;
  };
  /** A line of the card being added: what an entry is, its fingerprint, whether these apps can use it. */
  struct PreviewLine {
    std::string what;
    std::string fingerprint;
    bool usable{false};
  };

protected:
  std::string modelName() const override { return "keys"; }
  std::string viewName() const override { return "keys.rml"; }
  void bind(ui::DataModelConstructor &model) override;

private:
  void generate(ui::DataModelHandle, ui::Event &, const ui::VariantList &);
  void importKey(ui::DataModelHandle, ui::Event &, const ui::VariantList &);
  void exportCard(ui::DataModelHandle, ui::Event &, const ui::VariantList &args);
  void addCard(ui::DataModelHandle, ui::Event &, const ui::VariantList &);
  void confirmCard(ui::DataModelHandle, ui::Event &, const ui::VariantList &);
  void cancelCard(ui::DataModelHandle, ui::Event &, const ui::VariantList &);
  void removeCard(ui::DataModelHandle, ui::Event &, const ui::VariantList &args);
  void backup(ui::DataModelHandle, ui::Event &, const ui::VariantList &);
  void exportKeyBackup(ui::DataModelHandle, ui::Event &, const ui::VariantList &args);
  void importKeyBackup(ui::DataModelHandle, ui::Event &, const ui::VariantList &);
  void restore(ui::DataModelHandle, ui::Event &, const ui::VariantList &);
  /** The file steps of the buttons above, once a file is chosen or dropped. */
  void importKeyFile(const std::string &path, Role role);
  void addCardFile(const std::string &path);
  void importKeyBackupFile(const std::string &path, Role role);
  void restoreFile(const std::string &path);
  /** The checks before a file import; false (said) when it cannot start. */
  bool keyImportReady(Role &role);
  bool keyBackupImportReady(Role &role);
  bool restoreReady();
  void reload();
  /** Forgets the card being added (cancelled, or added). */
  void clearPreview();
  void say(const std::string &error, const std::string &notice = "");

  Session &session_;
  std::vector<KeyRow> keys_;
  std::vector<CardRow> cards_;
  std::vector<std::string> cardKeys_;
  // The card being added: shown first, added only once confirmed (its fingerprint compared with its holder).
  bool previewing_{false};
  bool previewCanAdd_{false};
  std::string previewName_;
  std::string previewProblem_;
  std::vector<PreviewLine> previewLines_;
  std::optional<KeyCard> previewKey_;
  std::string newLabel_;
  std::string newRole_;
  std::string backupPassphrase_;
  std::string backupProblem_;
  /** The card the last action belongs to ("keys", "people", "backup"): its error and notice show under its buttons. */
  std::string where_;
  std::string error_;
  std::string notice_;
  bool busy_{false};
};

} // namespace apps::ui_host
