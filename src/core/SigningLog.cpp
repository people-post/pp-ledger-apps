#include "core/SigningLog.h"

#include "common/io/Json.h"

#include <algorithm>

namespace apps {

using pp::common::Object;
using pp::common::Value;

pp::Roe<SigningLog> SigningLog::load(const Vault &vault) {
  auto json = vault.readFile(kFileName);
  if (!json) {
    return json.error();
  }
  SigningLog log;
  if (json.value().empty()) {
    return log;
  }
  Object root;
  if (!pp::common::io::objectFromJsonString(root, json.value())) {
    return pp::Error("The signing log is damaged");
  }
  if (const auto *entries = root.getArray("signed")) {
    for (const auto &value : entries->elements) {
      const Object *entry = pp::common::asObject(value);
      if (!entry) {
        return pp::Error("The signing log is damaged");
      }
      SignedBody body;
      body.service = entry->getString("service").value_or("");
      body.kind = entry->getString("kind").value_or("");
      body.sequence = entry->getNonNegInt("sequence").value_or(0);
      body.digest = entry->getString("digest").value_or("");
      body.keyId = entry->getString("key").value_or("");
      body.signedAt = static_cast<int64_t>(entry->getNonNegInt("signedAt").value_or(0));
      if (body.service.empty() || body.kind.empty() || body.digest.empty() || body.keyId.empty()) {
        return pp::Error("The signing log is damaged");
      }
      log.entries_.push_back(std::move(body));
    }
  }
  return log;
}

pp::Roe<void> SigningLog::save(Vault &vault) const {
  std::vector<Value> entries;
  for (const auto &body : entries_) {
    auto entry = std::make_shared<Object>();
    entry->set("service", body.service);
    entry->set("kind", body.kind);
    entry->setJsonUInt("sequence", body.sequence);
    entry->set("digest", body.digest);
    entry->set("key", body.keyId);
    entry->setJsonUInt("signedAt", static_cast<uint64_t>(std::max<int64_t>(body.signedAt, 0)));
    entries.emplace_back(std::move(entry));
  }
  Object root;
  root.set("signed", Object::array(std::move(entries)));
  return vault.writeFile(kFileName, pp::common::io::objectToJsonString(root));
}

std::optional<SignedBody> SigningLog::conflict(const std::string &service, const std::string &kind, uint64_t sequence,
                                               const std::string &digest) const {
  for (const auto &body : entries_) {
    if (body.service == service && body.kind == kind && body.sequence == sequence && body.digest != digest) {
      return body;
    }
  }
  return std::nullopt;
}

pp::Roe<void> SigningLog::record(const SignedBody &entry) {
  if (auto other = conflict(entry.service, entry.kind, entry.sequence, entry.digest)) {
    return pp::Error("This vault signed another body at sequence " + std::to_string(entry.sequence) +
                     " for this service (digest " + other->digest.substr(0, 16) +
                     "…): readers keep the first, so a second would never be accepted. Make the next certificate at "
                     "sequence " +
                     std::to_string(entry.sequence + 1));
  }
  const bool again = std::any_of(entries_.begin(), entries_.end(), [&](const SignedBody &body) {
    return body.service == entry.service && body.kind == entry.kind && body.sequence == entry.sequence &&
           body.keyId == entry.keyId;
  });
  if (!again) {
    entries_.push_back(entry);
  }
  return {};
}

} // namespace apps
