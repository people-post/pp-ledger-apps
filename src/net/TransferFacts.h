#pragma once
// What the wallet states before "Sign and send": the money an operation moves, from the operation itself, and the
// balances around it, from accounts the wallet has proven.

#include "common/Error.h"
#include "ledger/operation/Operation.h"

#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace apps::net {

/** A token the paying account can send: `value` is its number (what the Send form carries), `label` what is shown. */
struct TokenOption {
  std::string value;
  std::string label;
};

/**
 * The account issues the token, by the ledger's own rule (AccountBuffer::issuesToken): it sends it without holding it,
 * so its balance goes negative.
 */
bool issuesToken(uint64_t account, uint64_t token);

/**
 * The native token first, then each other token with a positive balance, by number, and the token `account` issues
 * (offered though its balance is not positive). `symbols` maps a token to its issuer's domain; a token with none is
 * named by its number.
 */
std::vector<TokenOption> tokenOptions(const std::map<uint64_t, int64_t> &balances,
                                      const std::map<uint64_t, std::string> &symbols,
                                      std::optional<uint64_t> account = std::nullopt);

/** A token as people read it: its symbol, else "token N" ("native" for the native token). Never a unit beside an
 * amount: the native token's amounts are named by their unit (amountText). */
std::string tokenName(uint64_t token, const std::string &symbol);

/** What an operation moves, as its record says. */
struct Money {
  /** The account that pays, as the record names it. */
  std::optional<uint64_t> from;
  /** The account that receives: none for an operation that sends nowhere (a key replacement). */
  std::optional<uint64_t> to;
  /** The receiving account is created by this operation. */
  bool newAccount{false};
  uint64_t token{0};
  /** None when nothing is sent, or for a batch (what a batch moves is its builder's word: TransferFacts::everything). */
  std::optional<uint64_t> amount;
  /** Several transfers, every one from `from` to `to`; a batch with another shape is not `known`. */
  bool batch{false};
  /** The chain's fee, all records together. */
  uint64_t fee{0};
  /** The operation is one of the shapes above; false for any other kind. */
  bool known{false};
};

Money moneyOf(const pp::ledger::operation::Operation &operation);

/** The confirmation page's facts: `moneyOf`, plus what the caller proved around it. */
struct TransferFacts {
  Money money;
  /** The accounts as the wallet shows them. */
  std::string payer;
  std::string payee;
  /** The receiving account's domain, proven; "" when none. */
  std::string payeeDomain;
  /** The token's symbol, "" when it has none. */
  std::string symbol;
  /** Balances before the operation: none when not known. */
  std::optional<uint64_t> payerToken;
  std::optional<uint64_t> payerNative;
  std::optional<uint64_t> payeeToken;
  /**
   * The paying account issues the token it sends: it holds none of it, and its balance of it is not read. The
   * genesis account, which issues the native token, is never a payer here (it mints in the Admin app), so a native
   * send never counts as issued.
   */
  bool issues{false};
  /** The builder moves everything the account holds (a batch it made for that); not read from the operation. */
  bool everything{false};
  uint32_t needed{0};
  uint32_t keys{0};
  uint32_t held{0};
  /** When the signers' window ends, as shown. */
  std::string deadline;
};

/** The labelled rows of the confirmation page. */
std::vector<std::pair<std::string, std::string>> confirmationLines(const TransferFacts &facts);

/** How the wallet names an account on its check: (number, its proven domain) → words. */
using AccountText = std::function<std::string(uint64_t, const std::string &)>;

/** A row of the wallet's check. `key`: the library's key for a summary line's label ("op.line.network"), else "". */
struct CheckRow {
  std::string label;
  std::string value;
  std::string key;
};

/**
 * The wallet's check of `operation`, every row of it: what it is, the confirmation rows when `facts` are given (its
 * money read from the operation, `held` of its keys in this wallet), the summary's own lines (said as saySummary
 * says them), then its amounts in base units. Refused when its summary cannot be made, the pairing with base units
 * included: then nothing is shown as checked, and nothing may be sent.
 */
pp::Roe<std::vector<CheckRow>> checkLines(const pp::ledger::operation::Operation &operation,
                                          std::optional<TransferFacts> facts, const AccountText &accountText,
                                          uint32_t held);

} // namespace apps::net
