#pragma once
// The wallet's records (projects/wallet-app/DESIGN.md): the network card it pinned — the anchor every
// verified read starts from (WL003) — and the accounts the person follows. Kept in the vault. The card is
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
/** Block 0's hash as people compare it: hex, in groups of eight. */
std::string hashForPeople(const std::string &hash);

/** An account the person follows: its number, and a name of theirs for it. */
struct FollowedAccount {
  uint64_t id{0};
  std::string label;

  bool operator==(const FollowedAccount &) const = default;
};

struct WalletBook {
  static constexpr const char *kFileName = "wallet.json";

  /** The network pinned: none until the person pins one. */
  std::optional<pp::ledger::NetworkCard> card;
  std::vector<FollowedAccount> accounts;

  static pp::Roe<WalletBook> load(const Vault &vault);
  pp::Roe<void> save(Vault &vault) const;
};

} // namespace apps::wallet
