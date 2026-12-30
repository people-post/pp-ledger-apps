#include "net/TransferFacts.h"

#include "ledger/chain/AccountBuffer.h"
#include "ledger/ledger/AccountIds.h"

#include <set>

namespace apps::net {

namespace {

using pp::ledger::AccountIds;

} // namespace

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

} // namespace apps::net
