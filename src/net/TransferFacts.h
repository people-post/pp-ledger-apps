#pragma once
// What the wallet states before "Sign and send" (core/TransferFacts.h), and the tokens its Send form offers.

#include "core/TransferFacts.h"

#include <cstdint>
#include <map>
#include <optional>
#include <string>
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

using ::apps::Money;
using ::apps::TransferFacts;
using ::apps::confirmationLines;
using ::apps::moneyOf;
using ::apps::tokenName;

} // namespace apps::net
