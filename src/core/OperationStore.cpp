#include "core/OperationStore.h"

#include "common/io/Json.h"
#include "ledger/common/Utilities.h"

#include <algorithm>
#include <cctype>
#include <cerrno>
#include <chrono>
#include <filesystem>

#include <fcntl.h>
#include <sys/file.h>
#include <unistd.h>

namespace apps {

namespace op = pp::ledger::operation;
using pp::common::Object;
using pp::common::Value;

namespace {

constexpr size_t kIdLength = 32;
constexpr const char *kMetaPrefix = "opm-";
constexpr const char *kBodyPrefix = "op-";
constexpr const char *kSuffix = ".json";
// In the vault directory, not its files directory: a leading '.' is no vault file name, so it is never listed or backed up.
constexpr const char *kLockName = ".operations.lock";

/** Exclusive advisory lock for a read-modify-write; released on destruction (closing the descriptor). */
class StoreLock {
public:
  explicit StoreLock(const std::string &vaultDir) {
    fd_ = ::open((std::filesystem::path(vaultDir) / kLockName).c_str(), O_RDWR | O_CREAT | O_CLOEXEC, 0600);
    while (fd_ >= 0 && ::flock(fd_, LOCK_EX) != 0) {
      if (errno != EINTR) {
        ::close(fd_);
        fd_ = -1;
      }
    }
  }
  ~StoreLock() {
    if (fd_ >= 0) {
      ::close(fd_);
    }
  }
  StoreLock(const StoreLock &) = delete;
  StoreLock &operator=(const StoreLock &) = delete;
  bool held() const { return fd_ >= 0; }

private:
  int fd_{-1};
};

pp::Error lockError() { return pp::Error("Cannot lock the vault's operations"); }

int64_t now() {
  return std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count();
}

bool validId(const std::string &id) {
  return id.size() == kIdLength &&
         std::all_of(id.begin(), id.end(), [](unsigned char c) { return std::isdigit(c) || (c >= 'a' && c <= 'f'); });
}

std::string metaName(const std::string &id) { return kMetaPrefix + id + kSuffix; }
std::string bodyName(const std::string &id) { return kBodyPrefix + id + kSuffix; }

/** The id in "<prefix><id>.json"; empty for any other name (an atomic write's temp file included). */
std::string idInName(const std::string &name, const std::string &prefix) {
  const std::string suffix = kSuffix;
  if (name.size() != prefix.size() + kIdLength + suffix.size() || !name.ends_with(suffix)) {
    return {};
  }
  std::string id = name.substr(prefix.size(), kIdLength);
  return validId(id) ? id : std::string();
}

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

std::string metaToJson(const EntryMeta &meta) {
  Object root;
  root.set("id", meta.id);
  root.set("digest", meta.digest);
  root.set("origin", meta.origin);
  root.set("kind", meta.kind);
  root.set("title", meta.title);
  root.set("networkId", meta.networkId);
  root.setJsonUInt("createdAt", static_cast<uint64_t>(std::max<int64_t>(meta.createdAt, 0)));
  root.setJsonUInt("storedAt", static_cast<uint64_t>(std::max<int64_t>(meta.storedAt, 0)));
  root.setJsonUInt("needed", meta.needed);
  root.set("signedBy", stringArray(meta.signedBy));
  root.set("status", meta.status == OperationStatus::Submitted ? "submitted" : "open");
  root.setJsonUInt("submittedAt", static_cast<uint64_t>(std::max<int64_t>(meta.submittedAt, 0)));
  root.setJsonUInt("block", meta.block);
  std::vector<Value> copies;
  for (const auto &copy : meta.copies) {
    auto entry = std::make_shared<Object>();
    entry->set("id", copy.id);
    entry->set("source", copy.source);
    entry->setJsonUInt("addedAt", static_cast<uint64_t>(std::max<int64_t>(copy.addedAt, 0)));
    entry->set("signedBy", stringArray(copy.signedBy));
    copies.emplace_back(std::move(entry));
  }
  root.set("copies", Object::array(std::move(copies)));
  return pp::common::io::objectToJsonString(root);
}

pp::Roe<EntryMeta> metaFromJson(const std::string &json) {
  Object root;
  if (!pp::common::io::objectFromJsonString(root, json)) {
    return pp::Error("A stored operation is damaged");
  }
  EntryMeta meta;
  meta.id = root.getString("id").value_or("");
  meta.digest = root.getString("digest").value_or("");
  meta.origin = root.getString("origin").value_or("");
  meta.kind = root.getString("kind").value_or("");
  meta.title = root.getString("title").value_or("");
  meta.networkId = root.getString("networkId").value_or("");
  meta.createdAt = static_cast<int64_t>(root.getNonNegInt("createdAt").value_or(0));
  meta.storedAt = static_cast<int64_t>(root.getNonNegInt("storedAt").value_or(0));
  meta.needed = static_cast<uint32_t>(root.getNonNegInt("needed").value_or(0));
  meta.signedBy = readStrings(root, "signedBy");
  const auto status = root.getString("status").value_or("");
  meta.submittedAt = static_cast<int64_t>(root.getNonNegInt("submittedAt").value_or(0));
  meta.block = root.getNonNegInt("block").value_or(0);
  if (!validId(meta.id) || meta.digest.empty() || (status != "open" && status != "submitted")) {
    return pp::Error("A stored operation is damaged");
  }
  meta.status = status == "submitted" ? OperationStatus::Submitted : OperationStatus::Open;
  if (const auto *copies = root.getArray("copies")) {
    for (const auto &value : copies->elements) {
      const Object *entry = pp::common::asObject(value);
      if (!entry) {
        return pp::Error("A stored operation is damaged");
      }
      CopyMeta copy;
      copy.id = entry->getString("id").value_or("");
      copy.source = entry->getString("source").value_or("");
      copy.addedAt = static_cast<int64_t>(entry->getNonNegInt("addedAt").value_or(0));
      copy.signedBy = readStrings(*entry, "signedBy");
      meta.copies.push_back(std::move(copy));
    }
  }
  return meta;
}

/** The original and the copies, as the operation files they were. */
struct Body {
  op::Operation original;
  std::vector<std::pair<std::string, op::Operation>> copies;
};

std::string bodyToJson(const Body &body) {
  Object root;
  root.set("original", op::toJson(body.original));
  std::vector<Value> copies;
  for (const auto &[id, copy] : body.copies) {
    auto entry = std::make_shared<Object>();
    entry->set("id", id);
    entry->set("operation", op::toJson(copy));
    copies.emplace_back(std::move(entry));
  }
  root.set("copies", Object::array(std::move(copies)));
  return pp::common::io::objectToJsonString(root);
}

pp::Roe<Body> bodyFromJson(const std::string &json) {
  Object root;
  if (!pp::common::io::objectFromJsonString(root, json)) {
    return pp::Error("A stored operation is damaged");
  }
  Body body;
  auto original = op::fromJson(root.getString("original").value_or(""));
  if (!original) {
    return pp::Error("A stored operation is damaged: " + original.error().message);
  }
  body.original = std::move(original.value());
  if (const auto *copies = root.getArray("copies")) {
    for (const auto &value : copies->elements) {
      const Object *entry = pp::common::asObject(value);
      if (!entry) {
        return pp::Error("A stored operation is damaged");
      }
      auto copy = op::fromJson(entry->getString("operation").value_or(""));
      if (!copy) {
        return pp::Error("A stored operation is damaged: " + copy.error().message);
      }
      body.copies.emplace_back(entry->getString("id").value_or(""), std::move(copy.value()));
    }
  }
  return body;
}

pp::Roe<Body> readBody(const Vault &vault, const std::string &id) {
  auto json = vault.readFile(bodyName(id));
  if (!json) {
    return json.error();
  }
  if (json.value().empty()) {
    return pp::Error("The stored operation " + id + " has no content");
  }
  return bodyFromJson(json.value());
}

pp::Roe<EntryMeta> readMeta(const Vault &vault, const std::string &id) {
  if (!validId(id)) {
    return pp::Error("No operation " + id + " in the vault");
  }
  auto json = vault.readFile(metaName(id));
  if (!json) {
    return json.error();
  }
  if (json.value().empty()) {
    return pp::Error("No operation " + id + " in the vault");
  }
  return metaFromJson(json.value());
}

/** The original merged with every copy. */
pp::Roe<op::Operation> mergedOf(const Body &body) {
  std::vector<op::Operation> all{body.original};
  for (const auto &entry : body.copies) {
    all.push_back(entry.second);
  }
  return op::merge(all);
}

/** Attach `signedCopy` to a stored entry, the lock held: only if it adds a signer; the signers it adds. */
pp::Roe<size_t> attachLocked(Vault &vault, EntryMeta &meta, Body &body, const op::Operation &signedCopy,
                             const std::string &source) {
  const auto before = mergedOf(body);
  if (!before) {
    return before.error();
  }
  const auto signedBefore = fingerprints(op::check(before.value()).signedBy);
  const auto signers = fingerprints(op::check(signedCopy).signedBy);
  // Judged against everything signed so far, not against the original alone.
  if (std::includes(signedBefore.begin(), signedBefore.end(), signers.begin(), signers.end())) {
    return size_t{0};
  }
  CopyMeta copy;
  copy.id = pp::ledger::utl::hexEncode(pp::ledger::utl::sha256Raw(op::toJson(signedCopy))).substr(0, 16);
  copy.source = source;
  copy.addedAt = now();
  copy.signedBy = signers;
  body.copies.emplace_back(copy.id, signedCopy);
  auto after = mergedOf(body);
  if (!after) {
    return after.error();
  }
  meta.copies.push_back(std::move(copy));
  meta.signedBy = fingerprints(op::check(after.value()).signedBy);
  if (auto written = vault.writeFile(bodyName(meta.id), bodyToJson(body)); !written) {
    return written.error();
  }
  if (auto written = vault.writeFile(metaName(meta.id), metaToJson(meta)); !written) {
    return written.error();
  }
  return meta.signedBy.size() - signedBefore.size();
}

} // namespace

std::string OperationStore::idOf(const op::Operation &operation) {
  return operationDigest(operation).substr(0, kIdLength);
}

pp::Roe<EntryMeta> OperationStore::add(const op::Operation &operation, const std::string &origin) {
  auto check = op::check(operation);
  if (check.invalid > 0) {
    return pp::Error("The operation carries " + std::to_string(check.invalid) + " signature(s) by no signer");
  }
  auto summary = op::summarize(operation);
  if (!summary) {
    return summary.error();
  }
  EntryMeta meta;
  meta.digest = operationDigest(operation);
  meta.id = meta.digest.substr(0, kIdLength);
  StoreLock lock(vault_.dir());
  if (!lock.held()) {
    return lockError();
  }
  auto stored = vault_.readFile(metaName(meta.id));
  if (!stored) {
    return stored.error();
  }
  Body body;
  if (!stored.value().empty()) {
    auto existing = metaFromJson(stored.value());
    if (!existing) {
      return existing.error();
    }
    meta = std::move(existing.value());
    if (meta.digest != operationDigest(operation)) {
      return pp::Error("Another operation is stored under the same id");
    }
    auto raw = vault_.readFile(bodyName(meta.id));
    if (!raw) {
      return raw.error();
    }
    if (!raw.value().empty()) {
      auto parsed = bodyFromJson(raw.value());
      if (!parsed) {
        return parsed.error();
      }
      body = std::move(parsed.value());
      if (auto attached = attachLocked(vault_, meta, body, operation, "added:" + origin); !attached) {
        return attached.error();
      }
      return meta;
    }
    // The body was lost: the copies it held went with it.
    meta.copies.clear();
  } else {
    meta.origin = origin;
    meta.kind = op::kindName(op::kindOf(operation));
    meta.title = summary.value().title;
    meta.networkId = operation.networkId;
    meta.createdAt = operation.createdAt;
    meta.storedAt = now();
    meta.needed = check.needed;
  }
  meta.signedBy = fingerprints(check.signedBy);
  // Body first: an entry exists only once its meta does.
  body.original = operation;
  if (auto written = vault_.writeFile(bodyName(meta.id), bodyToJson(body)); !written) {
    return written.error();
  }
  if (auto written = vault_.writeFile(metaName(meta.id), metaToJson(meta)); !written) {
    return written.error();
  }
  return meta;
}

pp::Roe<std::vector<EntryMeta>> OperationStore::list(const EntryFilter &filter) const {
  std::vector<std::string> ids;
  if (!filter.id.empty()) {
    ids.push_back(filter.id);
  } else {
    auto names = vault_.listFiles(kMetaPrefix);
    if (!names) {
      return names.error();
    }
    for (const auto &name : names.value()) {
      if (const std::string id = idInName(name, kMetaPrefix); !id.empty()) {
        ids.push_back(id);
      }
    }
  }
  std::vector<EntryMeta> out;
  for (const auto &id : ids) {
    auto json = validId(id) ? vault_.readFile(metaName(id)) : pp::Roe<std::string>(std::string());
    if (!json) {
      return json.error();
    }
    if (json.value().empty()) {
      continue; // not stored (or removed since the listing)
    }
    auto meta = metaFromJson(json.value());
    if (!meta) {
      return meta.error();
    }
    const auto &m = meta.value();
    if ((!filter.origin.empty() && m.origin != filter.origin) || (!filter.kind.empty() && m.kind != filter.kind) ||
        (!filter.networkId.empty() && m.networkId != filter.networkId) ||
        (filter.status && m.status != *filter.status)) {
      continue;
    }
    out.push_back(std::move(meta.value()));
  }
  std::sort(out.begin(), out.end(), [](const EntryMeta &a, const EntryMeta &b) {
    return a.storedAt != b.storedAt ? a.storedAt > b.storedAt : a.id < b.id;
  });
  return out;
}

pp::Roe<Review> OperationStore::open(const std::string &id) const {
  if (auto meta = readMeta(vault_, id); !meta) {
    return meta.error();
  }
  auto body = readBody(vault_, id);
  if (!body) {
    return body.error();
  }
  auto merged = mergedOf(body.value());
  if (!merged) {
    return merged.error();
  }
  auto summary = op::summarize(merged.value());
  if (!summary) {
    return summary.error();
  }
  Review review;
  review.signatures = op::check(merged.value());
  review.summary = std::move(summary.value());
  review.operation = std::move(merged.value());
  return review;
}

pp::Roe<size_t> OperationStore::attachSignedCopy(const std::string &id, const op::Operation &signedCopy,
                                                 const std::string &source) {
  StoreLock lock(vault_.dir());
  if (!lock.held()) {
    return lockError();
  }
  auto meta = readMeta(vault_, id);
  if (!meta) {
    return meta.error();
  }
  if (operationDigest(signedCopy) != meta.value().digest) {
    return pp::Error("This is another operation: only signatures may differ from the stored one");
  }
  const auto copyCheck = op::check(signedCopy);
  if (copyCheck.invalid > 0) {
    return pp::Error("The copy carries " + std::to_string(copyCheck.invalid) +
                     " signature(s) by no signer: it was changed, or mixed with another operation");
  }
  auto body = readBody(vault_, id);
  if (!body) {
    return body.error();
  }
  return attachLocked(vault_, meta.value(), body.value(), signedCopy, source);
}

pp::Roe<void> OperationStore::exportTo(const std::string &id, const std::string &path) {
  auto review = open(id);
  if (!review) {
    return review.error();
  }
  return op::save(review.value().operation, path);
}

pp::Roe<std::vector<CopyNode>> OperationStore::tree(const std::string &id) const {
  auto meta = readMeta(vault_, id);
  if (!meta) {
    return meta.error();
  }
  const auto &copies = meta.value().copies;
  std::vector<CopyNode> nodes;
  for (const auto &copy : copies) {
    const CopyMeta *parent = nullptr;
    for (const auto &other : copies) {
      const bool subset = other.signedBy.size() < copy.signedBy.size() &&
                          std::includes(copy.signedBy.begin(), copy.signedBy.end(), other.signedBy.begin(),
                                        other.signedBy.end());
      // Ties go to the earliest added: copies come oldest first.
      if (subset && (!parent || other.signedBy.size() > parent->signedBy.size())) {
        parent = &other;
      }
    }
    nodes.push_back({copy, parent ? parent->id : std::string()});
  }
  return nodes;
}

pp::Roe<void> OperationStore::markSubmitted(const std::string &id, uint64_t block) {
  StoreLock lock(vault_.dir());
  if (!lock.held()) {
    return lockError();
  }
  auto meta = readMeta(vault_, id);
  if (!meta) {
    return meta.error();
  }
  meta.value().status = OperationStatus::Submitted;
  meta.value().submittedAt = now();
  meta.value().block = block;
  return vault_.writeFile(metaName(id), metaToJson(meta.value()));
}

pp::Roe<void> OperationStore::remove(const std::string &id) {
  StoreLock lock(vault_.dir());
  if (!lock.held()) {
    return lockError();
  }
  if (auto meta = readMeta(vault_, id); !meta) {
    return meta.error();
  }
  // Meta first: the entry is gone at once, and a body left behind is overwritten when the operation is added again.
  if (auto removed = vault_.removeFile(metaName(id)); !removed) {
    return removed;
  }
  return vault_.removeFile(bodyName(id));
}

} // namespace apps
