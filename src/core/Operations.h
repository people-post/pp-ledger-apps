#pragma once
// Operations as the apps handle them (DESIGN.md § How an operation travels): opened for review —
// what it does recomputed from its bytes, who has signed — signed with a vault key, merged.
// The file format and its rules are pp-ledger's (docs/contracts/OPERATION_FILE.md).

#include "core/AddressBook.h"
#include "core/Vault.h"
#include "ledger/operation/Operation.h"

#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace apps {

/** A summary line as a person reads it, beside the library's phrases it was said from: code compares their keys. */
struct SaidLine {
  std::string label;
  std::string value;
  pp::ledger::operation::SummaryLine keyed;
};

/**
 * A summary in the catalog's language: its title, headline and lines said from the library's phrases with the
 * catalog's templates (op.*). All or nothing (pp-ledger's rule): when any phrase does not say in the language, the
 * whole summary is the library's English, never a mix within it. Its text is bound as it is: it never goes through a
 * view's pass for its own words.
 */
struct SaidSummary {
  std::string title;
  std::string headline;
  /** One per summary line, in its order: the summary's `detail` indexes these too. */
  std::vector<SaidLine> lines;
  /** Said in the catalog's language; false: the library's English. */
  bool inLanguage{false};
};

/** `summary` as the catalog's language says it (SaidSummary). Any thread, as catalog(). */
SaidSummary saySummary(const pp::ledger::operation::Summary &summary);

/** Whether `phrase`, or a phrase inside it, says `key`. */
bool says(const pp::ledger::operation::Phrase &phrase, const std::string &key);

/**
 * Whether a genesis shows `line` first: who holds the chain (its network, when it starts, a key set, empty or not:
 * "2 of 3: …", "1 of 0, no keys"), before its settings. By the library's keys, never by the words.
 */
bool genesisFirst(const SaidLine &line);

/** What an operation does, for people, with its amounts as the chain holds them beside. */
struct Summarized {
  /** pp-ledger's summary, every amount in its token's units (AD011); saySummary says it. */
  pp::ledger::operation::Summary summary;
  /** The headline with its amounts in base units, said as saySummary says it; empty when it holds none. */
  std::string baseHeadline;
  /** Each line holding an amount, its amounts in base units, said so too: ("Amount, in base units", "1,500,000"). */
  std::vector<std::pair<std::string, std::string>> baseLines;
};

/** What `operation` does (pp-ledger's summarize, against `against`), in units and in base units. */
pp::Roe<Summarized> summarizeOperation(const pp::ledger::operation::Operation &operation,
                                       const std::optional<pp::ledger::operation::ConfigBaseline> &against = std::nullopt);

/**
 * `shown` (amounts in their tokens' units) paired with `base` (the same operation's summary in base units), line by
 * line. A different number of lines, or a line whose label differs, is refused: the two cannot be paired.
 */
pp::Roe<Summarized> pairSummaries(pp::ledger::operation::Summary shown, const pp::ledger::operation::Summary &base);

/** An operation as a reviewer sees it. */
struct Review {
  pp::ledger::operation::Operation operation;
  /** Recomputed from the record (AD007), its amounts in their tokens' units (AD011). */
  pp::ledger::operation::Summary summary;
  /** The same amounts in base units (Summarized). */
  std::string baseHeadline;
  std::vector<std::pair<std::string, std::string>> baseLines;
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

/** Names for keys in text, one per fingerprint: (fingerprint, name). */
using KeyNames = std::vector<std::pair<std::string, std::string>>;

/**
 * The names `namedIn` puts in, ordered as `signerName` chooses: the address book's name for a key, else the vault's
 * label ("Savings, your key"). One name per key, even when a card and a vault key are the same key.
 */
KeyNames keyNames(const AddressBook &book, const std::vector<KeyInfo> &vaultKeys);

/**
 * `text` with every mention of a key in `names` named: "a1b2-…" becomes "Alice Chen (a1b2-…)". Mentions are found
 * in `text` as given, never inside a name put in.
 */
std::string namedIn(const std::string &text, const KeyNames &names);

/**
 * The unsigned fields ("program", "configBefore") `copy` differs from `operation` in, when nothing else differs: what a
 * tool that does not save them leaves out. None when the two are one operation, or differ in more than these.
 */
std::vector<std::string> unsignedDifferences(const pp::ledger::operation::Operation &operation,
                                             const pp::ledger::operation::Operation &copy);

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
