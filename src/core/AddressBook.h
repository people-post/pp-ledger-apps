#pragma once
// The people whose keys this person deals with, by name: from key cards, kept in the vault (names
// and keys are nobody else's business). Apps show names, not key hex (DESIGN.md § The genesis
// ceremony).

#include "core/KeyCard.h"
#include "core/Vault.h"

#include <optional>
#include <string>
#include <vector>

namespace apps {

class AddressBook {
public:
  /** The vault file it is kept in. */
  static constexpr const char *kFileName = "address-book.json";

  /** The book in `vault` (empty when none yet). */
  static pp::Roe<AddressBook> load(const Vault &vault);
  pp::Roe<void> save(Vault &vault) const;

  const std::vector<KeyCard> &cards() const { return cards_; }
  /** Add `card`, or rename and re-role the card of the same key. */
  void put(const KeyCard &card);
  /** Forget the card of `publicKey`; whether there was one. */
  bool remove(const std::string &publicKey);
  std::optional<KeyCard> find(const std::string &publicKey) const;

private:
  std::vector<KeyCard> cards_;
};

/** An account owner's key this person knows: one of the vault's own, or a person's card under Keys and people. */
struct KnownOwnerKey {
  std::string name;
  /** Raw ML-DSA-65 public key. */
  std::string publicKey;
  /** One of this vault's keys (else a person's card). */
  bool yours{false};
};

/** The owner keys a vault knows, and what of them could not be read. */
struct KnownOwnerKeys {
  std::vector<KnownOwnerKey> keys;
  /** "" when all was read; else what was not (the vault's keys, or the names under Keys and people), as a sentence. */
  std::string problem;
};

/**
 * The owner keys `vault` knows, as a picker offers them: its own owner keys, then the owner cards of its address
 * book, each key once (the vault's name wins). What can be read is offered; what cannot is said, never taken for none.
 */
KnownOwnerKeys knownOwnerKeys(const Vault &vault);

} // namespace apps
