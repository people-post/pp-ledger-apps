#include "online/OperationForm.h"

#include "core/Amounts.h"

#include <chrono>
#include <filesystem>
#include <memory>

namespace apps::online {

namespace op = pp::ledger::operation;

namespace {
} // namespace

int64_t nowSeconds() {
  return std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count();
}

void OperationForm::bindForm(ui::DataModelConstructor &model) {
  model.Bind("valid_hours", &validHours_);
  model.Bind("notes", &notes_);
  model.Bind("hours_warning", &hoursWarning_);
  model.BindEventCallback("hours_edited", &OperationForm::hoursEdited, this);
  model.Bind("error", &error_);
  model.Bind("notice", &notice_);
  model.Bind("busy", &busy_);
}

void OperationForm::hoursEdited(ui::DataModelHandle, ui::Event &, const ui::VariantList &) {
  hoursWarning_ = hoursOverLimit(validHours_, longestSeconds_);
  refresh();
}

void OperationForm::say(const std::string &error, const std::string &notice) {
  error_ = error;
  notice_ = notice;
  refresh();
}

void OperationForm::make(std::function<pp::Roe<op::Operation>(net::ChainLink &, net::Verifier &,
                                                             const net::ChainInfo &, int64_t, const std::string &)>
                             build,
                         std::string suggested, std::function<void(const op::Operation &)> confirm) {
  if (busy_) {
    return;
  }
  auto verifier = online_.verifier();
  if (!verifier) {
    say("No network card is set, so a node's answers cannot be checked and nothing is built. Open the network's "
        "card under Network.");
    return;
  }
  auto hours = parseNumber(validHours_);
  if (!hours || hours.value() == 0) {
    say("Type how many hours the signers have (24 is a day).");
    return;
  }
  busy_ = true;
  say("", "Making the operation…");
  auto made = std::make_shared<op::Operation>();
  const int64_t validFor = static_cast<int64_t>(hours.value()) * 3600;
  const std::string notes = notes_;
  auto longest = std::make_shared<uint64_t>(0);
  online_.withChain(
      [build = std::move(build), verifier, made, longest, validFor, notes](net::ChainLink &link) -> std::string {
        auto chain = verifier->chain(link);
        if (!chain) {
          return chain.error().message;
        }
        *longest = chain.value().meta.config.maxValidationTimespanSeconds;
        auto operation = build(link, *verifier, chain.value(), validFor, notes);
        if (!operation) {
          return operation.error().message;
        }
        *made = std::move(operation.value());
        return "";
      },
      [this, made, longest, suggested = std::move(suggested), confirm = std::move(confirm)](const std::string &error) {
        busy_ = false;
        if (*longest != 0) {
          longestSeconds_ = *longest;
          hoursWarning_ = hoursOverLimit(validHours_, longestSeconds_);
        }
        if (!error.empty()) {
          say(error + ".");
          return;
        }
        if (confirm) {
          say("");
          confirm(*made);
          return;
        }
        save(made, suggested);
      });
}

void OperationForm::save(std::shared_ptr<op::Operation> operation, std::string suggested) {
  app_->chooseFileToSave(ui_host::newOperationFiles(), suggested, [this, operation](std::optional<std::string> path) {
    if (!path) {
      say("", "Not saved.");
      return;
    }
    if (auto saved = op::save(*operation, *path); !saved) {
      say(saved.error().message);
      return;
    }
    notes_.clear();
    clearForm();
    say("", "Saved " + std::filesystem::path(*path).filename().string() + ": hand a copy to each signer.");
    made_(*path);
  });
}

} // namespace apps::online
