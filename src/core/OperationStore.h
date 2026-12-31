#pragma once
// The operations a vault keeps: each once, whatever app made it, with every signature that came back for it merged
// in. An entry is one vault file named by its id, so the vault's encryption and backup cover it, and a write lands
// whole or not at all.

#include "core/Operations.h"

#include <cstdint>
#include <string>
#include <vector>

namespace apps {

enum class OperationStatus { Open, Submitted };

/** A copy whose signatures were merged into an entry (only a copy that added a signer is recorded). */
struct CopyMeta {
  /** The caller's label: the file it came from, or the vault key that signed it here. */
  std::string source;
  int64_t addedAt{0};
  /** Fingerprints of the keys that signed this copy, sorted. */
  std::vector<std::string> signedBy;
};

/** An entry as a list shows it. */
struct EntryMeta {
  /** OperationStore::idOf the operation (64 hex digits; a screen shortens it to show). */
  std::string id;
  /** The app that kept it first (a label the caller picks). */
  std::string origin;
  int64_t storedAt{0};
  OperationStatus status{OperationStatus::Open};
  int64_t submittedAt{0};
  uint64_t block{0};
  /** Oldest first. */
  std::vector<CopyMeta> copies;

  // From the operation. In list() these come from what the entry wrote beside it, for the list only; open() reads
  // them from the operation itself.
  /** pp::ledger::operation::kindName of the operation. */
  std::string kind;
  std::string networkId;
  /** The operation's own creation time. */
  int64_t createdAt{0};
  /** Its deadline (the end of its validity window); 0: none. */
  int64_t validUntil{0};
  uint32_t needed{0};
  /** Fingerprints of the keys that signed so far, sorted. */
  std::vector<std::string> signedBy;
};

/** What keep() did. */
struct Kept {
  EntryMeta meta;
  /** A new entry; else the operation was kept already. */
  bool created{false};
  /** Signers the operation added to an entry kept already (0: it brought none, and nothing was written). */
  size_t added{0};
};

/** An entry list() could not read. */
struct UnreadEntry {
  std::string id;
  std::string problem;
  /** Written by a newer version of the app: readable there, so never offered for removal here. */
  bool newer{false};
};

/** An entry as list() reads it. */
struct ListedEntry {
  EntryMeta meta;
  /** What it does, in one line (the summary's headline, else its title), recomputed from the operation (AD011). */
  std::string headline;
};

struct KeptList {
  /** Newest stored first. */
  std::vector<ListedEntry> entries;
  std::vector<UnreadEntry> unread;
  /** Why nothing could be listed (a locked vault, say); empty when listing worked. */
  std::string problem;
};

struct OpenedEntry {
  EntryMeta meta;
  Review review;
};

/**
 * Stateless over a vault: every call reads what is stored now. A change takes a lock file in the vault's directory
 * across its read, merge and write only, so two apps on one vault never lose each other's signatures.
 */
class OperationStore {
public:
  /** Entries a vault keeps at most. */
  static constexpr size_t kMaxEntries = 1000;
  /** An entry's file at most: a full batch signed by the most keys a chain takes fits. */
  static constexpr size_t kMaxEntryBytes = 16 * 1024 * 1024;

  explicit OperationStore(Vault &vault) : vault_(vault) {}

  /** The id an operation is kept under: the same for every copy of it, whatever it carries in signatures. */
  static std::string idOf(const pp::ledger::operation::Operation &operation);

  /**
   * Keep `operation`: a new entry made by `origin`, or its signatures merged into the entry kept for it already
   * (`source` labels the copy then). Refused when it carries a signature by no signer.
   */
  pp::Roe<Kept> keep(const pp::ledger::operation::Operation &operation, const std::string &origin,
                     const std::string &source);
  /**
   * Every entry, each file read and decrypted whole and its operation summarized: the price of one file per entry.
   * A page lists when it opens and after a change, never per frame.
   */
  KeptList list() const;
  /** The entry with its operation, read and checked again. */
  pp::Roe<OpenedEntry> open(const std::string &id) const;
  /** Write the operation, with every signature kept, to a new file `path`. */
  pp::Roe<void> exportTo(const std::string &id, const std::string &path) const;
  pp::Roe<void> markSubmitted(const std::string &id, uint64_t block);
  /** Delete the entry: the signatures it holds are gone unless a file has them. */
  pp::Roe<void> remove(const std::string &id);

private:
  Vault &vault_;
};

} // namespace apps
