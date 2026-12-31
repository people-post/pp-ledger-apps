#pragma once
// The Admin app's forms (DESIGN.md § Who uses them): mint to the reserve, change the config, rotate
// the admin set, certify the next beacon key. Each builds against the chain (net/AdminOperations).

#include "online/OperationForm.h"

#include "core/KeyCard.h"

#include <optional>
#include <vector>

namespace apps::online {

class MintScreen : public OperationForm {
public:
  using OperationForm::OperationForm;
  void willShow() override;

protected:
  std::string modelName() const override { return "mint"; }
  std::string viewName() const override { return "mint.rml"; }
  void bind(ui::DataModelConstructor &model) override;
  void clearForm() override { amount_.clear(); }

private:
  void makeMint(ui::DataModelHandle, ui::Event &, const ui::VariantList &);
  std::string cap_;
  std::string reserve_;
  std::string amount_;
  std::string fee_;
};

class ConfigScreen : public OperationForm {
public:
  using OperationForm::OperationForm;
  void willShow() override;

  struct Row {
    std::string name;
    std::string title;
    std::string current;
    std::string next;
    std::string purpose;
    /** The unit its New field takes ("PP tokens" for an amount); "" for a plain number. */
    std::string unit;
    uint64_t value{0}; ///< the setting in force, as a number
    bool changed{false}; ///< the New value differs from it (shown highlighted)
    bool differs() const;
  };

protected:
  std::string modelName() const override { return "config"; }
  std::string viewName() const override { return "config.rml"; }
  void bind(ui::DataModelConstructor &model) override;

private:
  void makeUpdate(ui::DataModelHandle, ui::Event &, const ui::VariantList &);
  /** Typing in a New field: Make the update follows whether any value differs from the current one. */
  void edited(ui::DataModelHandle, ui::Event &, const ui::VariantList &);
  std::vector<Row> rows_;
  std::string pending_;
  bool anyChanged_{false};
  /** The values the heartbeat warning was shown for: Make with the same values again makes it anyway. Cleared on
   * show. */
  std::string heartbeatWarnedFor_;
};

class AdminKeysScreen : public OperationForm {
public:
  AdminKeysScreen(Online &online, ui_host::Session &session, std::function<void(const std::string &)> made)
      : OperationForm(online, std::move(made)), session_(session) {}
  void willShow() override;

  struct Candidate {
    std::string name;
    std::string fingerprint;
    bool chosen{false};
  };

protected:
  std::string modelName() const override { return "admins"; }
  std::string viewName() const override { return "admins.rml"; }
  void bind(ui::DataModelConstructor &model) override;

private:
  void makeRotation(ui::DataModelHandle, ui::Event &, const ui::VariantList &);
  ui_host::Session &session_;
  std::string current_;
  std::vector<Candidate> candidates_;
  std::vector<std::string> candidateKeys_;
  std::string threshold_{"2"};
};

class BeaconScreen : public OperationForm {
public:
  BeaconScreen(Online &online, ui_host::Session &session, std::function<void(const std::string &)> made)
      : OperationForm(online, std::move(made)), session_(session) {}
  void willShow() override;
  std::string acceptDroppedFiles(const std::vector<std::string> &paths) override;

protected:
  std::string modelName() const override { return "beacon"; }
  std::string viewName() const override { return "beacon.rml"; }
  void bind(ui::DataModelConstructor &model) override;
  void clearForm() override;

private:
  void chooseCard(ui::DataModelHandle, ui::Event &, const ui::VariantList &);
  void chooseCardFile(const std::string &path);
  void makeCertificate(ui::DataModelHandle, ui::Event &, const ui::VariantList &);
  ui_host::Session &session_;
  std::string current_;
  std::string next_;
  std::string chosen_;
  std::string chosenKey_;
  std::string hints_;
  /** The proven chain from willShow; none until then, and a chosen card is checked against it once it is read (the
   * certificate is checked again when it is made). */
  std::optional<net::ChainInfo> chain_;
};

} // namespace apps::online
