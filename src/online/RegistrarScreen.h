#pragma once
// A new issued account (DESIGN.md § Who uses them: the Registrar app): its number, its owner's keys
// (from their key card or a pp-client .pub file), what it starts with, its domain (pp-ledger
// projects/domains: its token's symbol) — made into an operation the registrar's holders sign; and a
// domain for an issued account created without one.

#include "online/OperationForm.h"

#include <vector>

namespace apps::online {

class RegistrarScreen : public OperationForm {
public:
  RegistrarScreen(Online &online, ui_host::Session &session, std::function<void(const std::string &)> made)
      : OperationForm(online, std::move(made)), session_(session) {}
  void willShow() override;
  std::string acceptDroppedFiles(const std::vector<std::string> &paths) override;

  struct OwnerKey {
    std::string name;
    std::string fingerprint;
  };

protected:
  std::string modelName() const override { return "registrar"; }
  std::string viewName() const override { return "registrar.rml"; }
  void bind(ui::DataModelConstructor &model) override;
  void clearForm() override;

private:
  void pickId(ui::DataModelHandle, ui::Event &, const ui::VariantList &);
  void addCard(ui::DataModelHandle, ui::Event &, const ui::VariantList &);
  void addPub(ui::DataModelHandle, ui::Event &, const ui::VariantList &);
  void toggleVaultKeys(ui::DataModelHandle, ui::Event &, const ui::VariantList &);
  void addVaultKey(ui::DataModelHandle, ui::Event &, const ui::VariantList &args);
  void removeKey(ui::DataModelHandle, ui::Event &, const ui::VariantList &args);
  void makeAccount(ui::DataModelHandle, ui::Event &, const ui::VariantList &);
  void makeAssignment(ui::DataModelHandle, ui::Event &, const ui::VariantList &);
  void addKey(const std::string &publicKey, const std::string &name);
  void addCardFile(const std::string &path);
  void addPubFile(const std::string &path);
  /** The least fee for the keys listed, from the chain. */
  void updateFee();

  ui_host::Session &session_;
  std::string balance_;
  std::string signers_;
  std::string id_;
  std::vector<OwnerKey> keys_;
  std::vector<std::string> keyBytes_;
  /** The owner keys on offer (public halves only): this vault's, then people's cards; shown while `choosing_`. */
  std::vector<OwnerKey> vaultKeys_;
  /** Each key on offer: its name as known (no "(yours)") and its public key. */
  struct KnownKey {
    std::string name;
    std::string publicKey;
  };
  std::vector<KnownKey> knownKeys_;
  bool choosing_{false};
  std::string minSignatures_{"1"};
  std::string amount_;
  std::string fee_;
  /** Its domain, optional: 4–7 letters. */
  std::string domain_;
  /** A domain for an existing issued account: which, and what. */
  std::string assignId_;
  std::string assignDomain_;
};

} // namespace apps::online
