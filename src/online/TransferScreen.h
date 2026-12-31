#pragma once
// A transfer from the account the app operates (the reserve, …): a form made into an operation
// file for its holders to sign (DESIGN.md § How an operation travels), after the page lists what it does.

#include "net/TransferFacts.h"
#include "online/OperationForm.h"

#include <memory>
#include <vector>

namespace apps::online {

class TransferScreen : public OperationForm {
public:
  /** Transfers from account `from` ("reserve"); `made` is told of each operation file written. */
  TransferScreen(Online &online, uint64_t from, std::string fromName, std::function<void(const std::string &)> made)
      : OperationForm(online, std::move(made)), from_(from), fromName_(std::move(fromName)) {}
  void willShow() override;

  struct Line {
    std::string label;
    std::string value;
  };

protected:
  std::string modelName() const override { return "transfer"; }
  std::string viewName() const override { return "transfer.rml"; }
  void bind(ui::DataModelConstructor &model) override;
  void clearForm() override;

private:
  void makeTransfer(ui::DataModelHandle, ui::Event &, const ui::VariantList &);
  /** List what the made operation does, from its own bytes and the accounts proven while it was made. */
  void present(const pp::ledger::operation::Operation &operation, net::TransferFacts facts);
  void saveFile(ui::DataModelHandle, ui::Event &, const ui::VariantList &);
  void cancel(ui::DataModelHandle, ui::Event &, const ui::VariantList &);
  void clearPending();

  uint64_t from_;
  std::string fromName_;
  std::string balance_;
  std::string signers_;
  std::string to_;
  std::string amount_;
  std::string fee_;
  std::shared_ptr<pp::ledger::operation::Operation> pending_;
  /** The pending operation file's suggested name (transferFileName). */
  std::string suggested_;
  bool hasPending_{false};
  std::vector<Line> lines_;
};

} // namespace apps::online
