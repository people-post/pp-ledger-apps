#pragma once
// A form that makes an operation from the chain (a transfer, a mint, a config update, …): what every
// such form shares — how long the signers have, notes for them, building against the chain off the
// UI thread, saving the file, opening it for review.

#include "net/ChainLink.h"
#include "online/Online.h"
#include "ui/Screen.h"

#include <functional>
#include <memory>
#include <string>

namespace apps::online {

class OperationForm : public ui_host::Screen {
public:
  OperationForm(Online &online, std::function<void(const std::string &)> made)
      : online_(online), made_(std::move(made)) {}

protected:
  /** Bind the shared fields: valid_hours, notes, hours_warning, error, notice, busy. */
  void bindForm(ui::DataModelConstructor &model);
  void say(const std::string &error, const std::string &notice = "");

  /**
   * Build an operation against the chain (`build`, off the UI thread) with the form's hours and
   * notes, then ask where to save it (`suggested` name) and hand it on for review. The chain is the
   * Verifier's (net::Verifier::chain): proven from the network card at a fresh tip, never the node's
   * word; with no card, nothing is built. With `confirm`, the operation is handed to it instead (a screen that shows
   * what it does first) and saved later through `save`.
   */
  void make(std::function<pp::Roe<pp::ledger::operation::Operation>(net::ChainLink &, net::Verifier &,
                                                                    const net::ChainInfo &, int64_t validFor,
                                                                    const std::string &notes)>
                build,
            std::string suggested, std::function<void(const pp::ledger::operation::Operation &)> confirm = nullptr);
  /** Ask where to save `operation` (`suggested` name), write it and hand it on for review. */
  void save(std::shared_ptr<pp::ledger::operation::Operation> operation, std::string suggested);
  /** After the file is saved: clear the form's own fields. */
  virtual void clearForm() {}

  Online &online_;
  std::string error_;
  std::string notice_;
  bool busy_{false};

private:
  /** The deadline field was edited: warn at once when it passes the longest window the chain allows (once known). */
  void hoursEdited(ui::DataModelHandle, ui::Event &, const ui::VariantList &);
  std::function<void(const std::string &)> made_;
  std::string validHours_{"24"};
  std::string notes_;
  std::string hoursWarning_;
  /** The chain's longest validity window, learned from the first chain read a make does; 0 until then. */
  uint64_t longestSeconds_{0};
};

int64_t nowSeconds();

} // namespace apps::online
