#include "online/TransferScreen.h"

#include "core/Amounts.h"
#include "core/Operations.h"
#include "core/TokenUnits.h"
#include "ledger/ledger/AccountIds.h"
#include "ledger/common/BinaryPack.hpp"
#include "ledger/common/Utilities.h"

#include <memory>

namespace apps::online {

namespace op = pp::ledger::operation;

namespace {

uint64_t held(const pp::ledger::Client::Wallet &wallet, uint64_t token) {
  const auto it = wallet.mBalances.find(token);
  return it == wallet.mBalances.end() || it->second < 0 ? 0 : static_cast<uint64_t>(it->second);
}

} // namespace

void TransferScreen::bind(ui::DataModelConstructor &model) {
  if (auto line = model.RegisterStruct<Line>()) {
    line.RegisterMember("label", &Line::label);
    line.RegisterMember("value", &Line::value);
  }
  model.RegisterArray<std::vector<Line>>();
  bindForm(model);
  model.Bind("lines", &lines_);
  model.Bind("has_pending", &hasPending_);
  model.Bind("from", &fromName_);
  model.Bind("balance", &balance_);
  model.Bind("signers", &signers_);
  model.Bind("to", &to_);
  model.Bind("amount", &amount_);
  model.Bind("fee", &fee_);
  model.BindEventCallback("transfer_make", &TransferScreen::makeTransfer, this);
  model.BindEventCallback("transfer_file", &TransferScreen::saveFile, this);
  model.BindEventCallback("transfer_cancel", &TransferScreen::cancel, this);
}

void TransferScreen::clearForm() {
  to_.clear();
  amount_.clear();
  clearPending();
}

void TransferScreen::present(const op::Operation &operation, net::TransferFacts facts) {
  clearPending();
  const auto vaultKeys = online_.session().vault.keys();
  const auto held = keysToSign(operation, vaultKeys ? vaultKeys.value() : std::vector<KeyInfo>{});
  // The wallet's own check: the confirmation rows, read from the operation's bytes and the accounts proven while it
  // was made, then the summary's other lines and the amounts in base units.
  auto lines = net::checkLines(
      operation, std::move(facts), [](uint64_t id, const std::string &domain) { return accountLabel(id, domain); },
      static_cast<uint32_t>(held.size()));
  if (!lines) { // what it does cannot be shown: nothing is pending, so nothing can be saved
    say(lines.error().message + ".");
    return;
  }
  for (auto &row : lines.value()) {
    lines_.push_back({std::move(row.label), std::move(row.value)});
  }
  pending_ = std::make_shared<op::Operation>(operation);
  suggested_ = transferFileName(operation); // from the file's own record, never from the form
  hasPending_ = true;
  refresh();
}

void TransferScreen::saveFile(ui::DataModelHandle, ui::Event &, const ui::VariantList &) {
  if (pending_ && !busy_) {
    save(pending_, suggested_);
  }
}

void TransferScreen::cancel(ui::DataModelHandle, ui::Event &, const ui::VariantList &) {
  clearPending();
  say("");
}

void TransferScreen::clearPending() {
  pending_.reset();
  suggested_.clear();
  hasPending_ = false;
  lines_.clear();
}

void TransferScreen::willShow() {
  clearPending();
  balance_ = "…";
  signers_ = "…";
  say("");
  auto balance = std::make_shared<std::string>();
  auto signers = std::make_shared<std::string>();
  auto fee = std::make_shared<std::string>();
  const uint64_t from = from_;
  online_.withChain(
      [from, balance, signers, fee, verifier = online_.verifier()](net::ChainLink &link) -> std::string {
        auto chain = provenChain(link, verifier);
        if (!chain) {
          return chain.error().message;
        }
        auto account = provenAccount(link, verifier, from);
        if (!account) {
          return account.error().message;
        }
        const auto &wallet = account.value().wallet;
        const auto native = wallet.mBalances.find(pp::ledger::AccountIds::ID_GENESIS);
        *balance = amountText(native == wallet.mBalances.end() || native->second < 0 ? 0
                                                                                 : static_cast<uint64_t>(native->second),
                              pp::ledger::AccountIds::ID_GENESIS);
        *signers = std::to_string(wallet.minSignatures) + " of " + std::to_string(wallet.publicKeys.size());
        // A plain transfer's least fee (no metadata): what the form starts from.
        pp::ledger::Ledger::TxDefault probe;
        probe.fromWalletId = from;
        pp::ledger::Ledger::Record record;
        record.type = pp::ledger::Ledger::T_DEFAULT;
        record.data = pp::ledger::utl::binaryPack(probe);
        if (auto least = net::minimumFee(chain.value(), record)) {
          *fee = unitsText(least.value(), pp::ledger::AccountIds::ID_GENESIS);
        }
        return "";
      },
      [this, balance, signers, fee](const std::string &error) {
        balance_ = error.empty() ? *balance : "unknown";
        signers_ = error.empty() ? *signers : "unknown";
        if (fee_.empty()) {
          fee_ = *fee;
        }
        say(error.empty() ? "" : error + ".");
      });
}

void TransferScreen::makeTransfer(ui::DataModelHandle, ui::Event &, const ui::VariantList &) {
  if (busy_ || hasPending_) {
    return; // one operation at a time: the one being made, or the one on its check, is saved or cancelled first
  }
  auto to = parseNumber(to_);
  auto amount = parseAmountOf(amount_, pp::ledger::AccountIds::ID_GENESIS);
  auto fee = parseAmountOf(fee_, pp::ledger::AccountIds::ID_GENESIS);
  if (!to) {
    say("Type the account it goes to (its number).");
    return;
  }
  if (to.value() == from_) {
    say("It cannot go to the account it comes from.");
    return;
  }
  if (!amount || amount.value() == 0) {
    say(amount ? "Type an amount above 0." : amount.error().message + ".");
    return;
  }
  if (!fee) {
    say("Type the fee: " + fee.error().message + ".");
    return;
  }
  const uint64_t from = from_;
  const uint64_t toId = to.value();
  const uint64_t amountValue = amount.value();
  const uint64_t feeValue = fee.value();
  auto facts = std::make_shared<net::TransferFacts>();
  make(
      [=](net::ChainLink &link, net::Verifier &verifier, const net::ChainInfo &chain, int64_t validFor,
          const std::string &notes) -> pp::Roe<op::Operation> {
        auto source = verifier.account(link, from);
        if (!source) {
          return source.error();
        }
        if (auto fresh = net::requireFresh(source.value().tip, nowSeconds()); !fresh) {
          return fresh.error();
        }
        if (!source.value().exists) {
          return pp::Error(accountTitle(from) + " does not exist (proven)");
        }
        auto target = verifier.account(link, toId);
        if (!target) {
          return pp::Error("The account it goes to could not be proven: " + target.error().message);
        }
        if (auto fresh = net::requireFresh(target.value().tip, nowSeconds()); !fresh) {
          return fresh.error();
        }
        if (!target.value().exists) {
          return pp::Error("Account " + plainNumber(toId) + " does not exist (proven): check the number");
        }
        constexpr uint64_t kNativeToken = pp::ledger::AccountIds::ID_GENESIS;
        facts->payerNative = held(source.value().wallet, kNativeToken);
        facts->payerToken = facts->payerNative;
        facts->payeeToken = held(target.value().wallet, kNativeToken);
        facts->payeeDomain = target.value().wallet.domain;
        if (auto issuer = verifier.account(link, kNativeToken);
            issuer && net::requireFresh(issuer.value().tip, nowSeconds())) {
          facts->symbol = issuer.value().wallet.domain;
        }
        const auto longest = static_cast<int64_t>(chain.meta.config.maxValidationTimespanSeconds);
        if (longest > 0 && validFor > longest) {
          return pp::Error("The chain lets an operation wait at most " + std::to_string(longest / 3600) + " hours");
        }
        op::Common common;
        common.networkId = chain.networkId;
        common.genesisHash = chain.genesisHash;
        common.signers = net::signersOf(source.value());
        common.window = op::windowFrom(nowSeconds(), validFor);
        common.notes = notes;
        common.createdAt = nowSeconds();
        auto transfer = op::transfer(common, toId, amountValue, feeValue);
        if (!transfer) {
          return transfer.error();
        }
        auto least = net::minimumFee(chain, transfer.value().record);
        if (least && feeValue < least.value()) {
          return pp::Error("The fee must be at least " + amountText(least.value(), pp::ledger::AccountIds::ID_GENESIS));
        }
        return transfer;
      },
      "transfer.ppop", [this, facts](const op::Operation &operation) { present(operation, *facts); });
}

} // namespace apps::online
