#pragma once
// The wallet's own rule for a person's account (projects/wallet-app WL015): one key, the owner's, one signature, no
// recovery set. The wallet opens accounts by it (makeUserAccount), and checks each account new to it against it,
// since the chain takes any keys, threshold and recovery set its opener names.

#include "ledger/ledger/Account.h"

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace apps::net {

/** The account the wallet opens: `key` alone, one signature, no recovery set, and `amount` of the native token. */
pp::ledger::UserAccount ruledAccount(const std::string &key, uint64_t amount);

/** An account's keys and recovery set, counted against the keys a wallet holds. */
struct RuleCheck {
  /** The account's keys, those of them the wallet holds, and how many must sign. */
  size_t keys{0};
  size_t mine{0};
  uint32_t minSignatures{0};
  /** Its recovery keys (0: no recovery set), those the wallet holds, and how many must sign. */
  size_t recoveryKeys{0};
  size_t recoveryMine{0};
  uint32_t recoveryMinSignatures{0};

  size_t others() const { return keys - mine; }
  size_t recoveryOthers() const { return recoveryKeys - recoveryMine; }
  /** The wallet holds none of its keys: someone else's account, which the wallet only watches. */
  bool watched() const { return mine == 0; }
  /** One key, the wallet's, one signature, no recovery set. */
  bool keepsRule() const { return keys == 1 && mine == 1 && minSignatures == 1 && recoveryKeys == 0; }
  /** Keys the wallet does not hold are enough to sign for it: to spend from it or give it new keys. */
  bool othersCanSpend() const { return others() > 0 && others() >= minSignatures; }
  /** The wallet's keys are not enough to sign for it. */
  bool needsOthers() const { return mine < minSignatures; }
  /** Recovery keys the wallet does not hold are enough to announce new keys for it, and so take it over. */
  bool othersCanRecover() const { return recoveryOthers() > 0 && recoveryOthers() >= recoveryMinSignatures; }
};

/** `wallet` (an account's state) counted against `walletKeys`, the public keys a wallet holds. */
RuleCheck checkAccountRule(const pp::ledger::Wallet &wallet, const std::vector<std::string> &walletKeys);

} // namespace apps::net
