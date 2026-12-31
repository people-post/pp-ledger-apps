#pragma once
// What the wallet states before "Sign and send": the confirmation rows (core/TransferFacts.h) with the operation's
// summary, and the tokens its Send form offers.

#include "common/Error.h"
#include "core/TransferFacts.h"
#include "ledger/operation/Operation.h"

#include <cstdint>
#include <functional>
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
