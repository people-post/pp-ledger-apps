#pragma once
// The wallet's records (projects/wallet-app/DESIGN.md): the network card it pinned — the anchor every
// verified read starts from (WL003), the accounts the person follows, and the pay requests it paid. Kept in the vault. The card is
// pp-ledger's (its docs/contracts/NETWORK_CARD.md, pp::ledger::NetworkCard in pp_client): here, with the chain
// link, because the Signer links no client code (AD005).

#include "core/Vault.h"
#include "common/Error.h"
#include "ledger/client/NetworkCard.h"

#include <cstdint>
#include <map>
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
  /**
   * The account's shape (net::accountShape) the person accepted with "I chose this", though it differs from the
   * wallet's own rule (WL015); "" for none. An account that breaks the rule is asked about again whenever its shape
   * differs from this.
   */
  std::string accepted;

  bool operator==(const FollowedAccount &) const = default;
};

/**
 * An attempt to pay a pay request from this wallet: kept so that pasting the same request again is caught before a
 * second payment (a transfer can't be taken back). Matched by its network, the account it pays and its reference; one
 * entry per transfer, by its idempotent id.
 */
struct PaidRequest {
  /** What the wallet knows of the transfer. */
  enum class Status {
    Sent,       ///< built and handed to a node, or about to be: not seen in a block yet
    Refused,    ///< a node refused it: that node's word, it can still land until its window ends
    InBlock,    ///< seen in a checked block
    NeverLanded ///< its window passed with it in no block, checked: it was not paid
  };

  std::string network;
  uint64_t payTo{0};
  std::string reference;
  /** The account that paid, the amount and the fee. */
  uint64_t from{0};
  uint64_t amount{0};
  uint64_t fee{0};
  /** Unix seconds, when the wallet last sent it. */
  int64_t sentAt{0};
  /** The transfer's idempotent id: the chain takes one transfer with it once. */
  uint64_t idempotentId{0};
  /** Unix seconds, its window's end: it can land until then. */
  int64_t validUntil{0};
  Status status{Status::Sent};
  /** With InBlock: the checked block that holds it. */
  uint64_t block{0};

  /** It may have paid the request: every status but NeverLanded. */
  bool counts() const { return status != Status::NeverLanded; }
  bool operator==(const PaidRequest &) const = default;
};

/**
 * What the wallet says when `earlier`'s request is pasted again, at `now` (Unix seconds): only what it knows. Seen in a
 * block, it was paid; sent or refused by a node, it may not have been, and the person checks the account before paying
 * again (said with its window's end once that has passed); its window passed with it in no block, it was not paid.
 */
std::string paidBeforeNote(const PaidRequest &earlier, int64_t now);

struct WalletBook {
  static constexpr const char *kFileName = "wallet.json";

  /** The network pinned: none until the person pins one. */
  std::optional<pp::ledger::NetworkCard> card;
  std::vector<FollowedAccount> accounts;
  /** How the account lists are ordered, by network id: "name-asc" or "name-desc"; absent: order added. */
  std::map<std::string, std::string> accountSort;
  /** The attempts to pay requests from this wallet, oldest first. */
  std::vector<PaidRequest> paid;

  /**
   * The attempt to show for the request (network, pay_to, reference): the latest that counts, else the latest; none
   * when this wallet never sent one.
   */
  std::optional<PaidRequest> paidFor(const std::string &network, uint64_t payTo, const std::string &reference) const;
  /**
   * Keep `attempt` before the send call, as Sent: a wallet stopped between the two reads it as maybe sent. A retry (the
   * same idempotent id) updates its entry; one seen in a block stays so. Returns the entry as it stood before.
   */
  std::optional<PaidRequest> sending(const PaidRequest &attempt);
  /** The send call sent nothing: the entry stands as `before` (sending's return), or goes when there was none. */
  void neverLeft(uint64_t idempotentId, const std::optional<PaidRequest> &before);
  /** A node refused it. False when no entry has the id. An entry in a block stays so (here and in neverLanded). */
  bool refused(uint64_t idempotentId);
  /** Seen in checked block `block` (0: not known which). False when no entry has the id. */
  bool inBlock(uint64_t idempotentId, uint64_t block);
  /** Its window passed with it in no checked block. False when no entry has the id. */
  bool neverLanded(uint64_t idempotentId);

  static pp::Roe<WalletBook> load(const Vault &vault);
  pp::Roe<void> save(Vault &vault) const;

private:
  PaidRequest *find(uint64_t idempotentId);
  bool setStatus(uint64_t idempotentId, PaidRequest::Status status, uint64_t block);
};

} // namespace apps::wallet
