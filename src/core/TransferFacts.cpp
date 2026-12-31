#include "core/TransferFacts.h"

#include "core/Amounts.h"
#include "core/Localization.h"
#include "core/Roles.h"
#include "core/TokenUnits.h"
#include "ledger/common/BinaryPack.hpp"
#include "ledger/ledger/AccountIds.h"
#include "ledger/ledger/Ledger.h"

#include <limits>

namespace apps {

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

std::string tooMuch() { return i18n::tr("facts.too_much"); }

/** A system account's role, none for any other account. */
std::optional<Role> systemRole(uint64_t id) {
  switch (id) {
  case AccountIds::ID_RESERVE:
    return Role::Reserve;
  case AccountIds::ID_REGISTRAR:
    return Role::Registrar;
  case AccountIds::ID_FEE:
    return Role::Fee;
  case AccountIds::ID_RECYCLE:
    return Role::Recycle;
  default:
    return std::nullopt;
  }
}

bool isSystem(uint64_t id) { return id == AccountIds::ID_GENESIS || systemRole(id).has_value(); }

} // namespace

std::string accountTitle(uint64_t id) {
  if (id == AccountIds::ID_GENESIS) {
    return i18n::tr("facts.account.genesis");
  }
  if (const auto role = systemRole(id)) {
    return roleWord(*role);
  }
  return i18n::tr("facts.account.n", {{"id", plainNumber(id)}});
}

std::string accountLabel(uint64_t id, const std::string &domain) {
  if (isSystem(id)) {
    return i18n::tr("facts.account.named", {{"name", accountTitle(id)}, {"id", plainNumber(id)}});
  }
  return domain.empty() ? plainNumber(id)
                        : i18n::tr("facts.account.domain", {{"id", plainNumber(id)}, {"domain", domain}});
}

std::string tokenName(uint64_t token, const std::string &symbol) {
  if (!symbol.empty()) {
    return symbol;
  }
  return token == AccountIds::ID_GENESIS ? i18n::tr("facts.native")
                                         : i18n::tr("facts.token_n", {{"id", plainNumber(token)}});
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

std::string transferFileName(const pp::ledger::operation::Operation &operation) {
  const Money m = moneyOf(operation);
  if (!m.known || m.batch || m.newAccount || !m.amount || !m.to ||
      pp::ledger::operation::kindOf(operation) != pp::ledger::operation::Kind::Transfer) {
    return "transfer.ppop";
  }
  return "transfer-" + std::to_string(*m.amount) + "-to-" + std::to_string(*m.to) + ".ppop";
}

bool restatedByCheck(const std::string &key) {
  return key == "op.line.from" || key == "op.line.funded_by" || key == "op.line.to" || key == "op.line.amount" ||
         key == "op.line.fee";
}

std::vector<std::pair<std::string, std::string>> confirmationLines(const TransferFacts &f) {
  using Lines = std::vector<std::pair<std::string, std::string>>;
  const Money &m = f.money;
  const bool native = m.token == AccountIds::ID_GENESIS;
  const std::string unit = tokenName(m.token, f.symbol);
  const bool sends = m.amount.has_value();
  Lines rows;
  rows.emplace_back(i18n::tr("facts.paying"), f.payer);
  rows.emplace_back(i18n::tr("facts.receiving"), m.newAccount       ? i18n::tr("facts.new_account", {{"account", f.payee}})
                                                 : f.payee.empty() ? i18n::tr("facts.no_receiver")
                                                                   : f.payee);
  const bool everything = f.everything;
  if (sends || everything) {
    // The native token needs no row: the amount names its unit. Another token is named by its symbol and number.
    if (everything) {
      rows.emplace_back(i18n::tr("facts.token"), i18n::tr("facts.every_token"));
    } else if (!native) {
      rows.emplace_back(i18n::tr("facts.token"),
                        f.symbol.empty() ? unit
                                         : i18n::tr("facts.token_named",
                                                    {{"symbol", f.symbol}, {"id", plainNumber(m.token)}}));
    }
    rows.emplace_back(i18n::tr("facts.amount"),
                      everything ? i18n::tr("facts.everything") : money(*m.amount, m.token, unit));
  }
  // "The chain's minimum" only where the caller computed the fee from the chain; else as the operation sets it.
  rows.emplace_back(f.feeIsMinimum ? i18n::tr("facts.fee") : i18n::tr("facts.fee_as_set"),
                    amountText(m.fee, AccountIds::ID_GENESIS));
  const std::string total = i18n::tr("facts.total");
  if (everything) {
    rows.emplace_back(total, i18n::tr("facts.total_everything"));
  } else if (sends && native) {
    const auto sum = plus(*m.amount, m.fee);
    rows.emplace_back(total, sum ? money(*sum, m.token, unit) : tooMuch());
  } else if (sends) {
    rows.emplace_back(total, i18n::tr("facts.two_amounts", {{"first", money(*m.amount, m.token, unit)},
                                                           {"second", amountText(m.fee, AccountIds::ID_GENESIS)}}));
  } else {
    rows.emplace_back(total, amountText(m.fee, AccountIds::ID_GENESIS));
  }

  // The paying account: the token it sends (when not the native one), then the native balance the fee comes from.
  const bool tokenSeparate = sends && !native;
  auto payerSide = [&](bool after) -> std::string {
    if (after && everything) {
      return i18n::tr("facts.nothing_left");
    }
    // An issuer's own token is not drawn from a balance: only the native balance (the fee) can fall short.
    const bool drawsToken = tokenSeparate && !f.issues;
    if (!f.payerNative || (drawsToken && !f.payerToken)) {
      return i18n::tr("facts.unknown");
    }
    const auto spent = after ? plus(native && sends ? *m.amount : 0, m.fee) : std::optional<uint64_t>(0);
    const uint64_t spentToken = after && tokenSeparate ? *m.amount : 0;
    if (!spent || *spent > *f.payerNative || (drawsToken && spentToken > *f.payerToken)) {
      return i18n::tr("facts.not_enough");
    }
    const std::string nativeLeft = amountText(*f.payerNative - *spent, AccountIds::ID_GENESIS);
    const std::string token = drawsToken      ? money(*f.payerToken - spentToken, m.token, unit)
                              : tokenSeparate ? i18n::tr("facts.issued_here", {{"unit", unit}})
                                              : "";
    return token.empty() ? nativeLeft : i18n::tr("facts.two_amounts", {{"first", token}, {"second", nativeLeft}});
  };
  if (f.balances) {
    rows.emplace_back(i18n::tr("facts.payer_before"), payerSide(false));
    rows.emplace_back(i18n::tr("facts.payer_after"), payerSide(true));
  }

  if (m.to && f.balances) {
    std::string before = i18n::tr("facts.unknown");
    std::string after = i18n::tr("facts.unknown");
    if (m.newAccount) {
      before = i18n::tr("facts.no_account_yet");
      after = amountText(*m.amount, AccountIds::ID_GENESIS);
    } else if (f.payeeToken) {
      before = money(*f.payeeToken, m.token, unit);
      if (sends) {
        const auto sum = plus(*f.payeeToken, *m.amount);
        after = sum ? money(*sum, m.token, unit) : tooMuch();
      }
    }
    rows.emplace_back(i18n::tr("facts.payee_before"), before);
    rows.emplace_back(i18n::tr("facts.payee_after"), after);
  }

  if (f.signatures) {
    rows.emplace_back(i18n::tr("facts.signatures"),
                      i18n::tr("facts.signatures_value",
                               {{"needed", std::to_string(f.needed)}, {"keys", std::to_string(f.keys)}}));
    rows.emplace_back(i18n::tr("facts.held"), std::to_string(f.held));
    rows.emplace_back(i18n::tr("facts.sign_before"), f.deadline.empty() ? i18n::tr("facts.no_deadline") : f.deadline);
  }
  return rows;
}

} // namespace apps
