#pragma once
// The wallet's own rule for a person's account (projects/wallet-app WL015): one key, the owner's, one signature, no
// recovery set. The wallet opens accounts by it (makeUserAccount), and checks every account it proves against it,
// since the chain takes any keys, threshold and recovery set an opener names.

#include "ledger/chain/TxSignatures.h"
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
  /**
   * No record can carry enough signatures for it, so nobody can spend from it: more signatures needed than it has
   * keys, or more keys than a record is checked against (the chain refuses neither when it opens the account).
   */
  bool nobodyCanSign() const {
    return minSignatures > keys || keys > pp::ledger::chain_tx::kMaxSignatureCount;
  }
  /**
   * Keys the wallet does not hold are enough to sign for it: to spend from it or give it new keys. Each key entry
   * counts, as the chain counts them: a key named twice signs twice.
   */
  bool othersCanSpend() const { return !nobodyCanSign() && others() > 0 && others() >= minSignatures; }
  /** The wallet's keys are not enough to sign for it. */
  bool needsOthers() const { return mine < minSignatures; }
  /** Recovery keys the wallet does not hold are enough to announce new keys for it, and so take it over. */
  bool othersCanRecover() const { return recoveryOthers() > 0 && recoveryOthers() >= recoveryMinSignatures; }
};

/** `wallet` (an account's state) counted against `walletKeys`, the public keys a wallet holds. */
RuleCheck checkAccountRule(const pp::ledger::Wallet &wallet, const std::vector<std::string> &walletKeys);

/**
 * What the person accepts with "I chose this": the account's keys in order and the signatures they need, and its
 * recovery keys in order, the signatures those need and the recovery delay. A SHA-256 (hex) of one fixed encoding of
 * them; balances, domain and an announced recovery are not part of it.
 */
std::string accountShape(const pp::ledger::Wallet &wallet);

/**
 * WL015: an account proven with a key of the wallet's that breaks the wallet's rule, and not kept as it is: its shape
 * differs from `accepted`, the one the person kept ("" for none), or the wallet does not list it (`accepted` null).
 * It is asked about; until it is answered no page acts for it.
 */
bool waitsForAnswer(const RuleCheck &check, const pp::ledger::Wallet &wallet, const std::string *accepted);

/** What the wallet's pages offer for an account that exists (WL016), once WL015 is answered. */
struct AccountOffers {
  /** Send, open an account for someone, evacuate: the vault can sign for it, alone or with its other signers. */
  bool act{false};
  /**
   * Recovery: as its owner, or as a holder of its recovery keys. The one way out of an account nobody can sign for
   * whose recovery set the vault holds.
   */
  bool recover{false};
  /** Receive: the vault's, and someone can spend from it. */
  bool receive{false};
};
AccountOffers offersFor(const RuleCheck &check, bool waits);

} // namespace apps::net
