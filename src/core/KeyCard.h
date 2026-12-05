#pragma once
// Key cards: a person's public key, named and with its role, exchanged as a file — how participants
// tell each other their keys (the genesis plan, an address book). DESIGN.md § The genesis ceremony.
// The file is pp-specs' card (contracts/sharing/CARD.md): a `.ppcard` with the key as a `ledger-key`
// entry, signed by the key itself.

#include "core/Roles.h"
#include "common/Error.h"

#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace apps {

/** A key card's extension. */
inline constexpr const char *kKeyCardExtension = "ppcard";

struct KeyCard {
  std::string name;
  Role role{Role::Admin};
  /** Raw ML-DSA-65 public key. */
  std::string publicKey;

  bool operator==(const KeyCard &other) const = default;
};

/** Signs `message` with the card's key: the raw ML-DSA-65 signature (Vault::sign). */
using KeyCardSignFn = std::function<pp::Roe<std::string>(const std::string &message)>;

/** A `pp-card` named `card.name`, holding its key as one `ledger-key` entry signed by that key at `nowMs`. */
pp::Roe<std::string> keyCardJson(const KeyCard &card, const KeyCardSignFn &sign, int64_t nowMs);
/**
 * A key's label can be its key card's name: 1 to 64 characters, no line break or other control character (pp-specs
 * contracts/sharing/CARD.md). Checked where people name a key; a vault restored from a backup keeps what it holds.
 */
bool isKeyCardName(const std::string &label);

/**
 * The key a card file holds: its `ledger-key` entry for `role`, else its only one for a role these apps use. Entries
 * the card's checks drop (a signature that fails, a card renamed after signing, a key from the future) and other entry
 * types are left out; refused, saying why each key was dropped, when no key, or more than one, is left. A key card
 * saved before `.ppcard` (`pp-ledger-apps-keycard`, its key not signed by its holder) is refused: its holder saves a
 * new one (these apps had not shipped, so nobody holds one that matters; CARD.md § Earlier formats).
 */
pp::Roe<KeyCard> keyCardFromJson(const std::string &json, int64_t nowMs, std::optional<Role> role = {});
pp::Roe<KeyCard> loadKeyCard(const std::string &path, std::optional<Role> role = {});

/**
 * What the Keys screen shows of a card before it is added (pp-cpp-core's CardView): its name, a line for each entry as
 * written (what it is, its fingerprint, whether these apps can use it), and the key they would add, or why there is
 * none. Nothing is added until the person has compared the fingerprint with the card's holder.
 */
struct KeyCardPreview {
  struct Line {
    std::string what;
    std::string fingerprint;
    bool usable{false};
  };
  std::string name;
  std::vector<Line> lines;
  std::optional<KeyCard> key;
  std::string problem;
};
/** The preview of a card file's text; refused when it is not a card these apps can read at all. */
pp::Roe<KeyCardPreview> previewKeyCard(const std::string &json, int64_t nowMs);
/** Writes a new file (refuses an existing one). */
pp::Roe<void> saveKeyCard(const KeyCard &card, const KeyCardSignFn &sign, const std::string &path);

} // namespace apps
