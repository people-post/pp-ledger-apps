#pragma once
// The wallet's records (projects/wallet-app/DESIGN.md): the network card it pinned — the anchor every
// verified read starts from (WL003), the accounts the person follows, and the pay requests it paid. Kept in the vault. The card is
// pp-ledger's (its docs/contracts/NETWORK_CARD.md, pp::ledger::NetworkCard in pp_client): here, with the chain
// link, because the Signer links no client code (AD005).

#include "core/Vault.h"
#include "common/Error.h"
#include "ledger/client/NetworkCard.h"

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace apps::wallet {

/** A network card read from its file; its errors as the app's. */
pp::Roe<pp::ledger::NetworkCard> readNetworkCard(const std::string &json);

/**
 * The nodes added besides `pinned`'s own, with `address` among them: refused unless `checkedAgainst` (the card a check
 * of the node ran against) is still `pinned` (its network and block 0), so a node checked against one card is never
 * kept for another. Unchanged when the card or `added` names it already.
 */
pp::Roe<std::vector<std::string>> withAddedNode(const pp::ledger::NetworkCard &pinned, std::vector<std::string> added,
                                                const std::string &address,
                                                const pp::ledger::NetworkCard &checkedAgainst);

/** Block 0's hash as people compare it: hex, in groups of eight. */
std::string hashForPeople(const std::string &hash);

/** An account the person follows: its number, and a name of theirs for it. */
struct FollowedAccount {
  uint64_t id{0};
  std::string label;

  bool operator==(const FollowedAccount &) const = default;
};

/**
 * A pay request this wallet sent a payment for: kept so that pasting the same request again is caught before a second
 * payment (a transfer can't be taken back). Matched by its network, the account it pays and its reference.
 */
struct PaidRequest {
  std::string network;
  uint64_t payTo{0};
  std::string reference;
  /** The account that paid, the amount and the fee. */
  uint64_t from{0};
  uint64_t amount{0};
  uint64_t fee{0};
  /** Unix seconds, when the wallet sent it. */
  int64_t sentAt{0};
  /** The transfer's idempotent id: the chain takes one transfer with it once. */
  uint64_t idempotentId{0};
  /** Seen in a block after sending (false: sent, not seen in one yet). */
  bool inBlock{false};
  bool operator==(const PaidRequest &) const = default;
};

/**
 * What the wallet says when `earlier`'s request is pasted again: only what it knows. Seen in a block, it was paid; not
 * seen in one yet, it may not have been, and the person checks the account before paying again.
 */
std::string paidBeforeNote(const PaidRequest &earlier);

struct WalletBook {
  static constexpr const char *kFileName = "wallet.json";

  /** The network pinned: none until the person pins one. */
  std::optional<pp::ledger::NetworkCard> card;
  std::vector<FollowedAccount> accounts;
  /** The pay requests paid from this wallet, oldest first. */
  std::vector<PaidRequest> paid;

  /** The latest payment sent for the request (network, pay_to, reference): none when this wallet never paid it. */
  std::optional<PaidRequest> paidFor(const std::string &network, uint64_t payTo, const std::string &reference) const;
  /** Mark the payment with `idempotentId` as seen in a block; false when none has it. */
  bool markInBlock(uint64_t idempotentId);
  /** Drop the note of the payment with `idempotentId`: it did not go (refused, or not in a block by its deadline). */
  bool forget(uint64_t idempotentId);

  static pp::Roe<WalletBook> load(const Vault &vault);
  pp::Roe<void> save(Vault &vault) const;
};

} // namespace apps::wallet
