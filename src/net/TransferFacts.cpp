#include "net/TransferFacts.h"

#include "core/Amounts.h"
#include "core/Operations.h"
#include "core/TokenUnits.h"
#include "ledger/chain/AccountBuffer.h"
#include "ledger/common/BinaryPack.hpp"
#include "ledger/common/Utilities.h"
#include "ledger/ledger/AccountIds.h"
#include "ledger/ledger/Ledger.h"

#include <limits>
#include <set>

namespace apps::net {

namespace {

using pp::ledger::AccountIds;
using pp::ledger::Ledger;

/** `amount` base units of `token` in its units, then its unit: the native one's name (never its symbol), else the
 * token's name `unit`. */
std::string money(uint64_t amount, uint64_t token, const std::string &unit) {
  return token == AccountIds::ID_GENESIS ? amountText(amount, token)
                                         : formatUnits(amount, tokenDecimals(token)) + " " + unit;
}

/** The most a balance can be on the chain (balances are signed 64-bit). */
constexpr uint64_t kMostBalance = static_cast<uint64_t>(std::numeric_limits<int64_t>::max());

/** a + b, or none past what any balance can hold (the chain refuses such a transfer). */
std::optional<uint64_t> plus(uint64_t a, uint64_t b) {
  if (a > kMostBalance || b > kMostBalance - a) {
    return std::nullopt;
  }
  return a + b;
}

constexpr const char *kTooMuch = "more than any account can hold: the chain would refuse it";

} // namespace

std::string tokenName(uint64_t token, const std::string &symbol) {
  if (!symbol.empty()) {
    return symbol;
  }
  return token == AccountIds::ID_GENESIS ? "native" : "token " + formatNumber(token);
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
    // A batch is several transfers from one account, to any payees, of any amounts. It is summed here only when every
    // transfer goes from the same account to the same one; what it amounts to is its builder's word.
    auto first = pp::ledger::utl::binaryUnpack<Ledger::TxDefault>(operation.record.data);
    if (first) {
      m.known = true;
      m.batch = true;
      m.from = first.value().fromWalletId;
      m.to = first.value().toWalletId;
      m.fee = first.value().fee;
      for (const auto &extra : operation.moreRecords) {
        auto tx = pp::ledger::utl::binaryUnpack<Ledger::TxDefault>(extra.data);
        auto fee = tx ? plus(m.fee, tx.value().fee) : std::nullopt;
        if (!tx || tx.value().fromWalletId != *m.from || tx.value().toWalletId != *m.to || !fee) {
          m.known = false;
          break;
        }
        m.fee = *fee;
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
  const bool sends = m.amount.has_value();
  Lines rows;
  rows.emplace_back("Paying account", f.payer);
  rows.emplace_back("Receiving account", m.newAccount ? f.payee + " (new account)"
                                         : f.payee.empty() ? "none: nothing goes to another account" : f.payee);
  const bool everything = f.everything;
  if (sends || everything) {
    rows.emplace_back("Token", everything ? "every token the account holds" : unit);
    rows.emplace_back("Amount", everything ? "everything the account holds" : money(*m.amount, m.token, unit));
  }
  rows.emplace_back("Fee (the chain's minimum, not selectable)", amountText(m.fee, AccountIds::ID_GENESIS));
  if (everything) {
    rows.emplace_back("Total taken from the paying account", "everything the account holds, the fees included");
  } else if (sends && native) {
    const auto total = plus(*m.amount, m.fee);
    rows.emplace_back("Total taken from the paying account", total ? money(*total, m.token, unit) : kTooMuch);
  } else if (sends) {
    rows.emplace_back("Total taken from the paying account", money(*m.amount, m.token, unit) + "; " + amountText(m.fee, AccountIds::ID_GENESIS));
  } else {
    rows.emplace_back("Total taken from the paying account", amountText(m.fee, AccountIds::ID_GENESIS));
  }

  // The paying account: the token it sends (when not the native one), then the native balance the fee comes from.
  const bool tokenSeparate = sends && !native;
  auto payerSide = [&](bool after) -> std::string {
    if (after && everything) {
      return "nothing left";
    }
    // An issuer's own token is not drawn from a balance: only the native balance (the fee) can fall short.
    const bool drawsToken = tokenSeparate && !f.issues;
    if (!f.payerNative || (drawsToken && !f.payerToken)) {
      return "unknown";
    }
    const auto spent = after ? plus(native && sends ? *m.amount : 0, m.fee) : std::optional<uint64_t>(0);
    const uint64_t spentToken = after && tokenSeparate ? *m.amount : 0;
    if (!spent || *spent > *f.payerNative || (drawsToken && spentToken > *f.payerToken)) {
      return "not enough: the chain would refuse it";
    }
    std::string text;
    if (drawsToken) {
      text = money(*f.payerToken - spentToken, m.token, unit) + "; ";
    } else if (tokenSeparate) {
      text = unit + ": issued by this account; ";
    }
    return text + amountText(*f.payerNative - *spent, AccountIds::ID_GENESIS);
  };
  rows.emplace_back("Paying account balance before", payerSide(false));
  rows.emplace_back("Paying account balance after", payerSide(true));

  if (m.to) {
    std::string before = "unknown";
    std::string after = "unknown";
    if (m.newAccount) {
      before = "none: the account does not exist yet";
      after = amountText(*m.amount, AccountIds::ID_GENESIS);
    } else if (f.payeeToken) {
      before = money(*f.payeeToken, m.token, unit);
      if (sends) {
        const auto sum = plus(*f.payeeToken, *m.amount);
        after = sum ? money(*sum, m.token, unit) : kTooMuch;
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

pp::Roe<std::vector<std::pair<std::string, std::string>>> checkLines(const pp::ledger::operation::Operation &operation,
                                                                     std::optional<TransferFacts> facts,
                                                                     const AccountText &accountText, uint32_t held) {
  auto summarized = summarizeOperation(operation);
  if (!summarized) {
    return summarized.error();
  }
  const auto &summary = summarized.value().summary;
  std::vector<std::pair<std::string, std::string>> lines;
  lines.emplace_back("What", summary.title);
  if (facts) {
    facts->money = moneyOf(operation);
    // A batch's rows are restated only for the one its builder says moves everything; any other keeps the
    // library's own lines.
    if (facts->money.batch && !facts->everything) {
      facts->money.known = false;
    }
  }
  if (facts && facts->money.known) {
    facts->payer = facts->money.from ? accountText(*facts->money.from, "") : "";
    facts->payee = facts->money.to ? accountText(*facts->money.to, facts->payeeDomain) : "";
    facts->needed = operation.signers.minSignatures;
    facts->keys = static_cast<uint32_t>(operation.signers.publicKeys.size());
    facts->held = held;
    facts->deadline = summary.validUntil > 0 ? pp::ledger::utl::formatTimestampLocal(summary.validUntil) : "";
    for (auto &line : confirmationLines(*facts)) {
      lines.push_back(std::move(line));
    }
  }
  // The summary's own To, Amount and Fee lines are dropped by label: if the library renames them they show twice,
  // which is safe; do not tighten this into a silent drop.
  // The record's own From, Account and Funded by lines stay, so a payer or receiver that differs would show; a
  // batch's lines list every transfer.
  const bool restated = facts && facts->money.known && !facts->everything;
  for (const auto &[label, value] : summary.lines) {
    const bool same = label == "To" || label == "Amount" || label == "Fee";
    if (!(restated && same)) {
      lines.emplace_back(label, value);
    }
  }
  // The amounts as the chain holds them (AD011), last.
  for (const auto &line : summarized.value().baseLines) {
    lines.push_back(line);
  }
  return lines;
}

} // namespace apps::net
