#include "net/TransferFacts.h"

#include "core/Amounts.h"
#include "ledger/common/BinaryPack.hpp"
#include "ledger/chain/AccountBuffer.h"
#include "ledger/ledger/AccountIds.h"
#include "ledger/ledger/Ledger.h"

#include <set>

namespace apps::net {

namespace {

using pp::ledger::AccountIds;
using pp::ledger::Ledger;

constexpr const char *kNative = "native";

std::string money(uint64_t amount, const std::string &unit) { return formatAmount(amount) + " " + unit; }

} // namespace

std::string tokenName(uint64_t token, const std::string &symbol) {
  if (!symbol.empty()) {
    return symbol;
  }
  return token == AccountIds::ID_GENESIS ? kNative : "token " + formatAmount(token);
}

bool issuesToken(uint64_t account, uint64_t token) { return pp::ledger::AccountBuffer::issuesToken(account, token); }

std::vector<TokenOption> tokenOptions(const std::map<uint64_t, int64_t> &balances,
                                      const std::map<uint64_t, std::string> &symbols,
                                      std::optional<uint64_t> account) {
  auto symbolOf = [&](uint64_t token) {
    const auto it = symbols.find(token);
    return it == symbols.end() ? std::string() : it->second;
  };
  std::vector<TokenOption> options = {
      {std::to_string(AccountIds::ID_GENESIS), tokenName(AccountIds::ID_GENESIS, symbolOf(AccountIds::ID_GENESIS))}};
  std::set<uint64_t> tokens; // ordered by number
  for (const auto &[token, amount] : balances) {
    if (amount > 0) {
      tokens.insert(token);
    }
  }
  if (account && issuesToken(*account, *account)) {
    tokens.insert(*account);
  }
  tokens.erase(AccountIds::ID_GENESIS);
  for (const uint64_t token : tokens) {
    options.push_back({std::to_string(token), tokenName(token, symbolOf(token))});
  }
  return options;
}

Money moneyOf(const pp::ledger::operation::Operation &operation) {
  namespace op = pp::ledger::operation;
  Money m;
  switch (op::kindOf(operation)) {
  case op::Kind::Transfer: {
    auto tx = pp::ledger::utl::binaryUnpack<Ledger::TxDefault>(operation.record.data);
    if (tx) {
      m.known = true;
      m.from = tx.value().fromWalletId;
      m.to = tx.value().toWalletId;
      m.token = tx.value().tokenId;
      m.amount = tx.value().amount;
      m.fee = tx.value().fee;
    }
    break;
  }
  case op::Kind::NewAccount: {
    auto tx = pp::ledger::utl::binaryUnpack<Ledger::TxNewUser>(operation.record.data);
    if (tx) {
      m.known = true;
      m.from = tx.value().fromWalletId;
      m.to = tx.value().toWalletId;
      m.newAccount = true;
      m.amount = tx.value().amount;
      m.fee = tx.value().fee;
    }
    break;
  }
  case op::Kind::AccountUpdate: {
    auto tx = pp::ledger::utl::binaryUnpack<Ledger::TxUserUpdate>(operation.record.data);
    if (tx) {
      m.known = true;
      m.from = tx.value().walletId;
      m.fee = tx.value().fee;
    }
    break;
  }
  case op::Kind::Batch: {
    auto first = pp::ledger::utl::binaryUnpack<Ledger::TxDefault>(operation.record.data);
    if (first) {
      m.known = true;
      m.everything = true;
      m.from = first.value().fromWalletId;
      m.to = first.value().toWalletId;
      m.fee = first.value().fee;
      for (const auto &extra : operation.moreRecords) {
        auto tx = pp::ledger::utl::binaryUnpack<Ledger::TxDefault>(extra.data);
        if (!tx) {
          m.known = false;
          break;
        }
        m.fee += tx.value().fee;
      }
    }
    break;
  }
  default:
    break;
  }
  return m;
}

std::vector<std::pair<std::string, std::string>> confirmationLines(const TransferFacts &f) {
  using Lines = std::vector<std::pair<std::string, std::string>>;
  const Money &m = f.money;
  const bool native = m.token == AccountIds::ID_GENESIS;
  const std::string unit = tokenName(m.token, f.symbol);
  const std::string nativeUnit = native ? unit : kNative;
  const bool sends = m.amount.has_value();
  Lines rows;
  rows.emplace_back("Paying account", f.payer);
  rows.emplace_back("Receiving account", m.newAccount ? f.payee + " (new account)"
                                         : f.payee.empty() ? "none: nothing goes to another account" : f.payee);
  if (sends || m.everything) {
    rows.emplace_back("Token", m.everything ? "every token the account holds" : unit);
    rows.emplace_back("Amount", m.everything ? "everything the account holds" : money(*m.amount, unit));
  }
  rows.emplace_back("Fee (the chain's minimum, not selectable)", money(m.fee, nativeUnit));
  if (m.everything) {
    rows.emplace_back("Total taken from the paying account", "everything the account holds, the fees included");
  } else if (sends && native) {
    rows.emplace_back("Total taken from the paying account", money(*m.amount + m.fee, unit));
  } else if (sends) {
    rows.emplace_back("Total taken from the paying account", money(*m.amount, unit) + "; " + money(m.fee, nativeUnit));
  } else {
    rows.emplace_back("Total taken from the paying account", money(m.fee, nativeUnit));
  }

  // The paying account: the token it sends (when not the native one), then the native balance the fee comes from.
  const bool tokenSeparate = sends && !native;
  auto payerSide = [&](bool after) -> std::string {
    if (after && m.everything) {
      return "nothing left";
    }
    // An issuer's own token is not drawn from a balance: only the native balance (the fee) can fall short.
    const bool drawsToken = tokenSeparate && !f.issues;
    if (!f.payerNative || (drawsToken && !f.payerToken)) {
      return "unknown";
    }
    const uint64_t spentNative = after ? (native && sends ? *m.amount : 0) + m.fee : 0;
    const uint64_t spentToken = after && tokenSeparate ? *m.amount : 0;
    if (spentNative > *f.payerNative || (drawsToken && spentToken > *f.payerToken)) {
      return "not enough: the chain would refuse it";
    }
    std::string text;
    if (drawsToken) {
      text = money(*f.payerToken - spentToken, unit) + "; ";
    } else if (tokenSeparate) {
      text = unit + ": issued by this account; ";
    }
    return text + money(*f.payerNative - spentNative, nativeUnit);
  };
  rows.emplace_back("Paying account balance before", payerSide(false));
  rows.emplace_back("Paying account balance after", payerSide(true));

  if (m.to) {
    std::string before = "unknown";
    std::string after = "unknown";
    if (m.newAccount) {
      before = "none: the account does not exist yet";
      after = money(*m.amount, nativeUnit);
    } else if (f.payeeToken) {
      before = money(*f.payeeToken, unit);
      if (sends) {
        after = money(*f.payeeToken + *m.amount, unit);
      }
    }
    rows.emplace_back("Receiving account balance before", before);
    rows.emplace_back("Receiving account balance after", after);
  }

  rows.emplace_back("Signatures needed", std::to_string(f.needed) + " of " + std::to_string(f.keys) + " keys");
  rows.emplace_back("Held by this wallet", std::to_string(f.held));
  rows.emplace_back("Sign before", f.deadline.empty() ? "no deadline" : f.deadline);
  return rows;
}

} // namespace apps::net
