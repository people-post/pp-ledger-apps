#pragma once
// The operations a vault keeps: each stored once, whatever app made it, with the signed copies that came back
// attached to it. Every entry is two vault files, so the vault's encryption and backup cover it.

#include "core/Operations.h"

#include <cstdint>
#include <string>
#include <vector>

namespace apps {

enum class OperationStatus { Open, Submitted };

/** A signed copy attached to an entry. */
struct CopyMeta {
  std::string id;
  /** "vault:<keyId>" for a signature made here, "imported:<file name>" for one that came back. */
  std::string source;
  int64_t addedAt{0};
  /** Fingerprints of the keys that signed this copy, sorted. */
  std::vector<std::string> signedBy;
};

/** What a list shows; the operation itself is read with open(). */
struct EntryMeta {
  /** First 32 hex digits of `digest`. */
  std::string id;
  std::string digest;
  /** The app that made it (a label the caller picks). */
  std::string origin;
  /** pp::ledger::operation::kindName of the operation. */
  std::string kind;
  std::string title;
  std::string networkId;
  /** The operation's own creation time. */
  int64_t createdAt{0};
  int64_t storedAt{0};
  uint32_t needed{0};
  /** Fingerprints of the keys that signed so far (original and copies together), sorted. */
  std::vector<std::string> signedBy;
  OperationStatus status{OperationStatus::Open};
  int64_t submittedAt{0};
  uint64_t block{0};
  /** Oldest first. */
  std::vector<CopyMeta> copies;
};

/** Empty fields match anything. */
struct EntryFilter {
  std::string origin;
  std::string kind;
  std::string networkId;
  bool onlyOpen{false};
  bool onlySubmitted{false};
};

enum class ExportWhich { Merged, Original };

/** A copy under its parent: the largest copy whose signers are a strict subset of its own, else the original. */
struct CopyNode {
  CopyMeta copy;
  /** Empty: the original. */
  std::string parentCopyId;
};

/**
 * Stateless over a vault: every call reads what is stored now. Copies are only ever added, so a write that
 * races another process's keeps both sets of copies.
 */
class OperationStore {
public:
  explicit OperationStore(Vault &vault) : vault_(vault) {}

  /** The id an operation is stored under (the same for every copy of it). */
  static std::string idOf(const pp::ledger::operation::Operation &operation);

  /** Store `operation`; the entry already stored for the same operation when there is one. */
  pp::Roe<EntryMeta> add(const pp::ledger::operation::Operation &operation, const std::string &origin);
  /** Newest stored first. */
  pp::Roe<std::vector<EntryMeta>> list(const EntryFilter &filter = {}) const;
  pp::Roe<EntryMeta> meta(const std::string &id) const;
  /** The original merged with its copies, reviewed as a file would be. */
  pp::Roe<Review> open(const std::string &id) const;
  /** Attach a copy signed apart; the number of signers it adds (0: nothing new). Another operation is refused. */
  pp::Roe<size_t> attachSignedCopy(const std::string &id, const pp::ledger::operation::Operation &signedCopy,
                                   const std::string &source);
  /** Attach a copy signed here with vault key `keyId`. */
  pp::Roe<size_t> recordLocalSignature(const std::string &id, const pp::ledger::operation::Operation &signedCopy,
                                       const std::string &keyId);
  /** Write the operation to `path` as a file (refuses an existing one). */
  pp::Roe<void> exportTo(const std::string &id, const std::string &path, ExportWhich which);
  pp::Roe<std::vector<CopyNode>> tree(const std::string &id) const;
  pp::Roe<void> markSubmitted(const std::string &id, uint64_t block);
  pp::Roe<void> remove(const std::string &id);
  /** Delete bodies left without an entry (a write that stopped between its two files); how many. */
  pp::Roe<size_t> compact();

private:
  Vault &vault_;
};

} // namespace apps
