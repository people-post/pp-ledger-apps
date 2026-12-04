#pragma once
// Key cards: a person's public key, named and with its role, exchanged as a
// file — how participants tell each other their keys (the genesis plan, an
// address book). DESIGN.md § The genesis ceremony. The file is pp-specs' card
// (contracts/sharing/CARD.md): a `.ppcard` with the key as a `ledger-key`
// entry, signed by the key itself.

#include "common/Error.h"
#include "core/Roles.h"

#include <cstdint>
#include <functional>
#include <optional>
#include <string>

namespace apps {

/** A key card's extension. Cards saved before it (`pp-ledger-apps-keycard`,
 * `.json`) still read. */
inline constexpr const char *kKeyCardExtension = "ppcard";

struct KeyCard {
  std::string name;
  Role role{Role::Admin};
  /** Raw ML-DSA-65 public key. */
  std::string publicKey;

  bool operator==(const KeyCard &other) const = default;
};

/** Signs `message` with the card's key: the raw ML-DSA-65 signature
 * (Vault::sign). */
using KeyCardSignFn =
    std::function<pp::Roe<std::string>(const std::string &message)>;

/** A `pp-card` named `card.name`, holding its key as one `ledger-key` entry
 * signed by that key at `nowMs`. */
pp::Roe<std::string> keyCardJson(const KeyCard &card, const KeyCardSignFn &sign,
                                 int64_t nowMs);
/**
 * The key a card file holds: its `ledger-key` entry for `role`, else its only
 * one for a role these apps use. Entries the card's checks drop (a signature
 * that fails, a key from the future) and other entry types are left out;
 * refused when no key, or more than one, is left. A key card saved before
 * `.ppcard` reads as its key, which its holder did not sign: like every key, it
 * is used once its fingerprint is compared with its holder.
 */
pp::Roe<KeyCard> keyCardFromJson(const std::string &json, int64_t nowMs,
                                 std::optional<Role> role = {});
pp::Roe<KeyCard> loadKeyCard(const std::string &path,
                             std::optional<Role> role = {});
/** Writes a new file (refuses an existing one). */
pp::Roe<void> saveKeyCard(const KeyCard &card, const KeyCardSignFn &sign,
                          const std::string &path);

} // namespace apps
