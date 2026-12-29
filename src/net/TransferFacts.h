#pragma once
// What the wallet states before "Sign and send": the money an operation moves, from the operation itself, and the
// balances around it, from accounts the wallet has proven.

#include "ledger/operation/Operation.h"

#include <cstdint>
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
 * The native token first, then each other token with a non-zero positive balance, by number. `symbols` maps a token
 * to its issuer's domain; a token with none is named by its number.
 */
std::vector<TokenOption> tokenOptions(const std::map<uint64_t, int64_t> &balances,
                                      const std::map<uint64_t, std::string> &symbols);

/** A token as people read it: its symbol, else "token N" ("native" for the native token). */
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
  /** None when everything the account holds goes (a batch) or nothing is sent. */
  std::optional<uint64_t> amount;
  bool everything{false};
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
  uint32_t needed{0};
  uint32_t keys{0};
  uint32_t held{0};
  /** When the signers' window ends, as shown. */
  std::string deadline;
};

/** The labelled rows of the confirmation page. */
std::vector<std::pair<std::string, std::string>> confirmationLines(const TransferFacts &facts);

} // namespace apps::net
