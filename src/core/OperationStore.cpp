#include "core/OperationStore.h"

#include "common/io/Json.h"

#include <algorithm>
#include <cctype>
#include <cerrno>
#include <chrono>
#include <cstring>
#include <fcntl.h>
#include <filesystem>
#include <sys/file.h>
#include <thread>
#include <unistd.h>

namespace apps {

namespace op = pp::ledger::operation;
using pp::common::Object;
using pp::common::Value;

namespace {

constexpr size_t kIdLength = 32;
constexpr const char *kPrefix = "op-";
constexpr const char *kSuffix = ".json";
constexpr const char *kFormat = "pp-ledger-apps/kept-operation";
constexpr uint64_t kFormatVersion = 1;
constexpr const char *kLockFile = "operations.lock";
/** How long a change waits for another app's change to finish. */
constexpr auto kLockWait = std::chrono::seconds(2);

int64_t now() {
  return std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count();
}

bool validId(const std::string &id) {
  return id.size() == kIdLength &&
         std::all_of(id.begin(), id.end(), [](unsigned char c) { return std::isdigit(c) || (c >= 'a' && c <= 'f'); });
}

/** Only for an id validId has passed. */
std::string fileName(const std::string &id) { return kPrefix + id + kSuffix; }

/** The id in "op-<id>.json"; empty for any other name. */
std::string idInName(const std::string &name) {
  const std::string prefix = kPrefix;
  const std::string suffix = kSuffix;
  if (name.size() != prefix.size() + kIdLength + suffix.size() || !name.starts_with(prefix) ||
      !name.ends_with(suffix)) {
    return {};
  }
  std::string id = name.substr(prefix.size(), kIdLength);
  return validId(id) ? id : std::string();
}

pp::Error noEntry(const std::string &id) { return pp::Error("No operation " + id + " is kept in the vault"); }
pp::Error damaged(const std::string &id, const std::string &why) {
  return pp::Error("The kept operation " + id + " is damaged: " + why);
}

/** Held across one change's read, merge and write; released when it goes. */
class StoreLock {
public:
  StoreLock() = default;
  StoreLock(const StoreLock &) = delete;
  StoreLock &operator=(const StoreLock &) = delete;
  ~StoreLock() {
    if (fd_ >= 0) {
      ::flock(fd_, LOCK_UN);
      ::close(fd_);
    }
  }

  pp::Roe<void> take(const Vault &vault) {
    const auto path = std::filesystem::path(vault.dir()) / kLockFile;
    fd_ = ::open(path.c_str(), O_RDWR | O_CREAT | O_CLOEXEC, 0600);
    if (fd_ < 0) {
      return pp::Error("Cannot change the kept operations: " + std::string(std::strerror(errno)));
    }
    const auto until = std::chrono::steady_clock::now() + kLockWait;
    while (::flock(fd_, LOCK_EX | LOCK_NB) != 0) {
      if (errno != EWOULDBLOCK && errno != EINTR) {
        return pp::Error("Cannot change the kept operations: " + std::string(std::strerror(errno)));
      }
      if (std::chrono::steady_clock::now() >= until) {
        return pp::Error("Another app is changing the kept operations: nothing was written. Try again.");
      }
      std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    return {};
  }

private:
  int fd_{-1};
};

std::vector<std::string> fingerprints(const std::vector<std::string> &publicKeys) {
  std::vector<std::string> out;
  for (const auto &key : publicKeys) {
    out.push_back(op::fingerprint(key));
  }
  std::sort(out.begin(), out.end());
  return out;
}

Value stringArray(const std::vector<std::string> &values) {
  std::vector<Value> elements;
  for (const auto &value : values) {
    elements.emplace_back(value);
  }
  return Object::array(std::move(elements));
}

std::vector<std::string> readStrings(const Object &object, const std::string &key) {
  std::vector<std::string> out;
  if (const auto *array = object.getArray(key)) {
    for (const auto &value : array->elements) {
      if (const auto text = pp::common::asString(value)) {
        out.push_back(*text);
      }
    }
  }
  return out;
}

uint64_t nonNegative(int64_t value) { return static_cast<uint64_t>(std::max<int64_t>(value, 0)); }

/** The fields read from the operation itself. */
pp::Roe<void> describe(EntryMeta &meta, const op::Operation &operation, const op::SignatureCheck &check) {
  auto summary = op::summarize(operation);
  if (!summary) {
    return summary.error();
  }
  meta.kind = op::kindName(op::kindOf(operation));
  meta.title = summary.value().title;
  meta.networkId = operation.networkId;
  meta.createdAt = operation.createdAt;
  meta.needed = check.needed;
  meta.signedBy = fingerprints(check.signedBy);
  return {};
}

/** An entry's file: what the list shows, beside the operation with every signature kept. */
std::string entryJson(const EntryMeta &meta, const op::Operation &operation) {
  Object root;
  root.set("format", kFormat);
  root.setJsonUInt("version", kFormatVersion);
  root.set("origin", meta.origin);
  root.setJsonUInt("storedAt", nonNegative(meta.storedAt));
  root.set("status", meta.status == OperationStatus::Submitted ? "submitted" : "open");
  root.setJsonUInt("submittedAt", nonNegative(meta.submittedAt));
  root.setJsonUInt("block", meta.block);
  std::vector<Value> copies;
  for (const auto &copy : meta.copies) {
    auto entry = std::make_shared<Object>();
    entry->set("source", copy.source);
    entry->setJsonUInt("addedAt", nonNegative(copy.addedAt));
    entry->set("signedBy", stringArray(copy.signedBy));
    copies.emplace_back(std::move(entry));
  }
  root.set("copies", Object::array(std::move(copies)));
  // For the list only: open() reads these from the operation.
  root.set("kind", meta.kind);
  root.set("title", meta.title);
  root.set("networkId", meta.networkId);
  root.setJsonUInt("createdAt", nonNegative(meta.createdAt));
  root.setJsonUInt("needed", meta.needed);
  root.set("signedBy", stringArray(meta.signedBy));
  root.set("operation", op::toJson(operation));
  return pp::common::io::objectToJsonString(root);
}

struct Stored {
  EntryMeta meta;
  /** The operation's JSON, unread. */
  std::string operationJson;
};

/** An entry as written, unchecked beyond its form: the list's view of it. */
pp::Roe<Stored> readStored(const Vault &vault, const std::string &id) {
  if (!validId(id)) {
    return noEntry(id);
  }
  auto json = vault.readFile(fileName(id), OperationStore::kMaxEntryBytes);
  if (!json) {
    return json.error();
  }
  if (json.value().empty()) {
    return noEntry(id);
  }
  Object root;
  if (!pp::common::io::objectFromJsonString(root, json.value())) {
    return damaged(id, "it is not JSON");
  }
  if (root.getString("format").value_or("") != kFormat || root.getNonNegInt("version").value_or(0) != kFormatVersion) {
    return damaged(id, "its format is not known");
  }
  Stored stored;
  EntryMeta &meta = stored.meta;
  meta.id = id;
  meta.origin = root.getString("origin").value_or("");
  meta.storedAt = static_cast<int64_t>(root.getNonNegInt("storedAt").value_or(0));
  const auto status = root.getString("status").value_or("");
  if (status != "open" && status != "submitted") {
    return damaged(id, "its status is not known");
  }
  meta.status = status == "submitted" ? OperationStatus::Submitted : OperationStatus::Open;
  meta.submittedAt = static_cast<int64_t>(root.getNonNegInt("submittedAt").value_or(0));
  meta.block = root.getNonNegInt("block").value_or(0);
  if (const auto *copies = root.getArray("copies")) {
    for (const auto &value : copies->elements) {
      const Object *entry = pp::common::asObject(value);
      if (!entry) {
        return damaged(id, "a copy is not an object");
      }
      CopyMeta copy;
      copy.source = entry->getString("source").value_or("");
      copy.addedAt = static_cast<int64_t>(entry->getNonNegInt("addedAt").value_or(0));
      copy.signedBy = readStrings(*entry, "signedBy");
      meta.copies.push_back(std::move(copy));
    }
  }
  meta.kind = root.getString("kind").value_or("");
  meta.title = root.getString("title").value_or("");
  meta.networkId = root.getString("networkId").value_or("");
  meta.createdAt = static_cast<int64_t>(root.getNonNegInt("createdAt").value_or(0));
  meta.needed = static_cast<uint32_t>(std::min<uint64_t>(root.getNonNegInt("needed").value_or(0), UINT32_MAX));
  meta.signedBy = readStrings(root, "signedBy");
  stored.operationJson = root.getString("operation").value_or("");
  return stored;
}

struct Entry {
  EntryMeta meta;
  op::Operation operation;
  op::SignatureCheck check;
};

/** An entry read and checked again: its operation is the one its name says, with no signature by no signer. */
pp::Roe<Entry> readEntry(const Vault &vault, const std::string &id) {
  auto stored = readStored(vault, id);
  if (!stored) {
    return stored.error();
  }
  auto operation = op::fromJson(stored.value().operationJson);
  if (!operation) {
    return damaged(id, operation.error().message);
  }
  if (OperationStore::idOf(operation.value()) != id) {
    return damaged(id, "it holds another operation than its name says");
  }
  Entry entry;
  entry.check = op::check(operation.value());
  if (entry.check.invalid > 0) {
    return damaged(id, "it carries a signature by no signer");
  }
  if (stored.value().meta.copies.size() > operation.value().signers.publicKeys.size()) {
    return damaged(id, "it lists more copies than the operation has signers");
  }
  entry.meta = std::move(stored.value().meta);
  if (auto described = describe(entry.meta, operation.value(), entry.check); !described) {
    return damaged(id, described.error().message);
  }
  entry.operation = std::move(operation.value());
  return entry;
}

pp::Roe<void> writeEntry(Vault &vault, const EntryMeta &meta, const op::Operation &operation) {
  const std::string json = entryJson(meta, operation);
  if (json.size() > OperationStore::kMaxEntryBytes) {
    return pp::Error("This operation is too large to keep in the vault");
  }
  return vault.writeFile(fileName(meta.id), json);
}

} // namespace

std::string OperationStore::idOf(const op::Operation &operation) {
  return operationDigest(operation).substr(0, kIdLength);
}

pp::Roe<Kept> OperationStore::keep(const op::Operation &given, const std::string &origin,
                                   const std::string &source) {
  // Kept as it reads back from its file, so that open() reads what was kept.
  auto read = op::fromJson(op::toJson(given));
  if (!read) {
    return read.error();
  }
  const op::Operation &operation = read.value();
  const auto incoming = op::check(operation);
  if (incoming.invalid > 0) {
    return pp::Error("The operation carries " + std::to_string(incoming.invalid) +
                     " signature(s) by no signer: it was changed, or mixed with another operation");
  }
  const std::string id = idOf(operation);
  StoreLock lock;
  if (auto taken = lock.take(vault_); !taken) {
    return taken.error();
  }
  auto stored = vault_.readFile(fileName(id), kMaxEntryBytes);
  if (!stored) {
    return stored.error();
  }
  Kept kept;
  if (stored.value().empty()) {
    auto names = vault_.listFiles(kPrefix);
    if (!names) {
      return names.error();
    }
    const auto count = std::count_if(names.value().begin(), names.value().end(),
                                     [](const std::string &name) { return !idInName(name).empty(); });
    if (static_cast<size_t>(count) >= kMaxEntries) {
      return pp::Error("The vault keeps " + std::to_string(kMaxEntries) +
                       " operations at most: remove one to keep this one");
    }
    kept.meta.id = id;
    kept.meta.origin = origin;
    kept.meta.storedAt = now();
    if (auto described = describe(kept.meta, operation, incoming); !described) {
      return described.error();
    }
    if (auto written = writeEntry(vault_, kept.meta, operation); !written) {
      return written.error();
    }
    kept.created = true;
    return kept;
  }
  auto entry = readEntry(vault_, id);
  if (!entry) {
    return entry.error();
  }
  auto merged = op::merge({entry.value().operation, operation});
  if (!merged) {
    return merged.error();
  }
  const auto after = op::check(merged.value());
  kept.meta = std::move(entry.value().meta);
  kept.added = after.signedBy.size() - entry.value().check.signedBy.size();
  if (kept.added == 0) {
    return kept;
  }
  kept.meta.copies.push_back({source, now(), fingerprints(incoming.signedBy)});
  if (auto described = describe(kept.meta, merged.value(), after); !described) {
    return described.error();
  }
  if (auto written = writeEntry(vault_, kept.meta, merged.value()); !written) {
    return written.error();
  }
  return kept;
}

KeptList OperationStore::list() const {
  KeptList out;
  auto names = vault_.listFiles(kPrefix);
  if (!names) {
    out.problem = names.error().message;
    return out;
  }
  size_t unread = 0;
  std::string firstProblem;
  for (const auto &name : names.value()) {
    const std::string id = idInName(name);
    if (id.empty()) {
      continue;
    }
    auto stored = readStored(vault_, id);
    if (!stored) {
      if (unread++ == 0) {
        firstProblem = stored.error().message;
      }
      continue;
    }
    out.entries.push_back(std::move(stored.value().meta));
  }
  std::sort(out.entries.begin(), out.entries.end(), [](const EntryMeta &a, const EntryMeta &b) {
    return a.storedAt != b.storedAt ? a.storedAt > b.storedAt : a.id < b.id;
  });
  if (unread == 1) {
    out.problem = firstProblem;
  } else if (unread > 1) {
    out.problem = std::to_string(unread) + " kept operations could not be read. " + firstProblem;
  }
  return out;
}

pp::Roe<OpenedEntry> OperationStore::open(const std::string &id) const {
  auto entry = readEntry(vault_, id);
  if (!entry) {
    return entry.error();
  }
  auto summary = op::summarize(entry.value().operation);
  if (!summary) {
    return summary.error();
  }
  OpenedEntry opened;
  opened.meta = std::move(entry.value().meta);
  opened.review.signatures = entry.value().check;
  opened.review.summary = std::move(summary.value());
  opened.review.operation = std::move(entry.value().operation);
  return opened;
}

pp::Roe<void> OperationStore::exportTo(const std::string &id, const std::string &path) const {
  auto entry = readEntry(vault_, id);
  if (!entry) {
    return entry.error();
  }
  return op::save(entry.value().operation, path);
}

pp::Roe<void> OperationStore::markSubmitted(const std::string &id, uint64_t block) {
  if (!validId(id)) {
    return noEntry(id);
  }
  StoreLock lock;
  if (auto taken = lock.take(vault_); !taken) {
    return taken;
  }
  auto entry = readEntry(vault_, id);
  if (!entry) {
    return entry.error();
  }
  entry.value().meta.status = OperationStatus::Submitted;
  entry.value().meta.submittedAt = now();
  entry.value().meta.block = block;
  return writeEntry(vault_, entry.value().meta, entry.value().operation);
}

pp::Roe<void> OperationStore::remove(const std::string &id) {
  if (!validId(id)) {
    return noEntry(id);
  }
  StoreLock lock;
  if (auto taken = lock.take(vault_); !taken) {
    return taken;
  }
  auto stored = vault_.readFile(fileName(id), kMaxEntryBytes);
  if (stored && stored.value().empty()) {
    return noEntry(id);
  }
  // A damaged or too long entry can be removed too: that is how the page clears it.
  return vault_.removeFile(fileName(id));
}

} // namespace apps
