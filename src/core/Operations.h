#pragma once
// Operations as the apps handle them (DESIGN.md § How an operation travels): opened for review —
// what it does recomputed from its bytes, who has signed — signed with a vault key, merged.
// The file format and its rules are pp-ledger's (docs/contracts/OPERATION_FILE.md).

#include "core/AddressBook.h"
#include "core/Vault.h"
#include "ledger/operation/Operation.h"

#include <string>
#include <vector>

namespace apps {

/** An operation as a reviewer sees it. */
struct Review {
  pp::ledger::operation::Operation operation;
  /** Recomputed from the record (AD007). */
  pp::ledger::operation::Summary summary;
  pp::ledger::operation::SignatureCheck signatures;
};

/**
 * Read an operation file for review. A file carrying a signature that is no signer's is refused:
 * it was tampered with, or mixed up with another operation.
 */
pp::Roe<Review> openOperation(const std::string &path);

/**
 * Add the signatures of copies signed apart (`paths`, each opened like any file for review) to
 * `review` (AD002): only signatures may differ. The number of signers gained.
 */
pp::Roe<size_t> addCopies(Review &review, const std::vector<std::string> &paths);

/** The vault keys that may sign `operation` now: among its signers, not signed yet. */
std::vector<KeyInfo> keysToSign(const pp::ledger::operation::Operation &operation, const std::vector<KeyInfo> &vaultKeys);

/** Sign `operation` with vault key `id`. */
pp::Roe<void> signWithVault(const Vault &vault, const std::string &id, pp::ledger::operation::Operation &operation);

/**
 * A signer as people read it: the address book's name for the key, else the vault's label, else
 * its fingerprint; with the fingerprint, which is what people compare.
 */
std::string signerName(const std::string &publicKey, const AddressBook &book, const std::vector<KeyInfo> &vaultKeys);

/**
 * Which of `summary.lines` a screen may fold, one flag per line: those the summary marks as detail (nothing a signer
 * decides on is in them). None when the summary marks a line it does not have: every line then shows.
 */
std::vector<bool> detailLines(const pp::ledger::operation::Summary &summary);

/** Past its validity window at `now` (Unix seconds): it can only be made again. */
bool expired(const pp::ledger::operation::Summary &summary, int64_t now);

/**
 * What identifies an operation across its signed copies: a hex SHA-256 over every field but the signatures. The
 * unsigned `program` and `configBefore` count too: two copies that would show differently are two operations.
 */
std::string operationDigest(const pp::ledger::operation::Operation &operation);

/** Where a signed copy goes by default: next to `path`, named for the key ("x.json" → "x.signed-abcd….ppop"). */
std::string signedCopyPath(const std::string &path, const std::string &publicKey);

} // namespace apps
