#include "net/AccountRule.h"

#include "net/AdminOperations.h"

#include <algorithm>

namespace apps::net {

namespace {

/** How many of `keys` are among `held`. */
size_t countHeld(const std::vector<std::string> &keys, const std::vector<std::string> &held) {
  return static_cast<size_t>(std::count_if(keys.begin(), keys.end(), [&](const std::string &key) {
    return std::find(held.begin(), held.end(), key) != held.end();
  }));
}

} // namespace

pp::ledger::UserAccount ruledAccount(const std::string &key, uint64_t amount) { return ownerAccount({key}, 1, amount); }

RuleCheck checkAccountRule(const pp::ledger::Wallet &wallet, const std::vector<std::string> &walletKeys) {
  RuleCheck check;
  check.keys = wallet.publicKeys.size();
  check.mine = countHeld(wallet.publicKeys, walletKeys);
  check.minSignatures = wallet.minSignatures;
  check.recoveryKeys = wallet.recovery.publicKeys.size();
  check.recoveryMine = countHeld(wallet.recovery.publicKeys, walletKeys);
  check.recoveryMinSignatures = wallet.recovery.minSignatures;
  return check;
}

} // namespace apps::net
