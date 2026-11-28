#pragma once
// The signing log (projects/operator-app OP005): every certificate body this vault's keys signed, by service, kind and
// sequence. Readers keep the first certificate at a sequence and refuse a second (pp-browser SIGNED_FORMATS § 3.2), so
// signing two bodies at one sequence is a conflict that cannot be undone: signing refuses it. The log is a vault file,
// encrypted and backed up with the keys, and moves with them.

#include "core/Vault.h"

#include "common/Error.h"

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace apps {

/** One body signed. */
struct SignedBody {
  std::string service;
  std::string kind;
  uint64_t sequence{0};
  /** The body's SHA-256, hex. */
  std::string digest;
  /** The vault key that signed (its id). */
  std::string keyId;
  /** Unix seconds. */
  int64_t signedAt{0};
};

class SigningLog {
public:
  /** The vault's log (empty when it has none); the vault must be unlocked. */
  static pp::Roe<SigningLog> load(const Vault &vault);
  pp::Roe<void> save(Vault &vault) const;

  /** Another body signed at this service, kind and sequence: the one that was (nullopt when none, or the same). */
  std::optional<SignedBody> conflict(const std::string &service, const std::string &kind, uint64_t sequence,
                                     const std::string &digest) const;
  /** Add `entry`; refused when it conflicts. Signing the same body again is kept once per key. */
  pp::Roe<void> record(const SignedBody &entry);
  const std::vector<SignedBody> &entries() const { return entries_; }

  /** The vault file it is kept in. */
  static constexpr char kFileName[] = "signing-log.json";

private:
  std::vector<SignedBody> entries_;
};

} // namespace apps
