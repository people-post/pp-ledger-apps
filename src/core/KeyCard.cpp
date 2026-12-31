#include "core/KeyCard.h"

#include "core/AtomicFile.h"
#include "core/Localization.h"
#include "core/crypto/TypedBlob.h"
#include "core/people/card/Card.h"
#include "core/people/card/CardView.h"

#include <algorithm>
#include <chrono>
#include <iterator>
#include <variant>
#include <vector>

namespace apps {

namespace {

using pp::core::ByteVector;

int64_t nowMs() {
  return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch())
      .count();
}

ByteVector bytesOf(const std::string &s) { return ByteVector(s.begin(), s.end()); }

/** Why the reader dropped the card's keys, as " (entry 1 (ledger-key): …)"; empty when it dropped none. */
std::string droppedKeys(const std::vector<pp::core::CardDropped> &dropped) {
  std::vector<pp::core::CardDropped> keys;
  std::copy_if(dropped.begin(), dropped.end(), std::back_inserter(keys),
               [](const pp::core::CardDropped &d) { return d.type == pp::core::kCardEntryLedgerKey; });
  return keys.empty() ? std::string() : " (" + pp::core::DescribeCardDropped(keys) + ")";
}

/** The card's ledger keys for a role these apps use, as KeyCards. */
pp::Roe<std::vector<KeyCard>> ledgerKeys(const pp::core::Card &card) {
  std::vector<KeyCard> keys;
  for (const auto &entry : card.entries) {
    const auto *key = std::get_if<pp::core::CardLedgerKey>(&entry);
    if (key && !key->SignedByHolder()) {
      return pp::Error("A key card saved before .ppcard files, its key not signed by its holder: ask them for a new "
                       "one (Keys, Save key card…)");
    }
    const auto role = key ? roleFromName(key->role) : std::nullopt;
    if (!role) {
      continue;
    }
    const auto raw = pp::core::ReadTypedBlob(pp::crypto::BlobKind::kSignaturePublicKey, key->public_key, "ledger key");
    if (!raw.ok()) {
      return raw.ToError();
    }
    keys.push_back({card.name, *role, std::string(raw.raw.begin(), raw.raw.end())});
  }
  return keys;
}

} // namespace

bool isKeyCardName(const std::string &label) { return pp::core::IsCardName(label); }

pp::Roe<std::string> keyCardJson(const KeyCard &card, const KeyCardSignFn &sign, int64_t nowMs) {
  auto typed = pp::core::TypedSigningPublicKey(bytesOf(card.publicKey));
  if (!typed) {
    return typed.error();
  }
  pp::core::CardLedgerKey key;
  key.role = roleName(card.role);
  key.public_key = std::move(typed.value());
  key.issued_at = nowMs;
  const auto signBytes = [&](const ByteVector &bytes) -> pp::Roe<ByteVector> {
    auto signature = sign(std::string(bytes.begin(), bytes.end()));
    if (!signature) {
      return signature.error();
    }
    return bytesOf(signature.value());
  };
  auto signedKey = pp::core::SignCardLedgerKey(card.name, std::move(key), signBytes);
  if (!signedKey) {
    return signedKey.error();
  }
  pp::core::Card file;
  file.name = card.name;
  file.entries.emplace_back(std::move(signedKey.value()));
  return pp::core::CardFileJson(file);
}

pp::Roe<KeyCard> keyCardFromJson(const std::string &json, int64_t nowMs, std::optional<Role> role) {
  auto read = pp::core::ReadCardFile(json, nowMs);
  if (!read) {
    return read.error();
  }
  auto keys = ledgerKeys(read.value().card);
  if (!keys) {
    return keys.error();
  }
  if (role) {
    std::erase_if(keys.value(), [&](const KeyCard &key) { return key.role != *role; });
  }
  if (keys.value().empty()) {
    return pp::Error((role ? "The card holds no " + roleTitle(*role) + " key" : "The card holds no key these apps use") +
                     droppedKeys(read.value().dropped));
  }
  if (keys.value().size() > 1) {
    return pp::Error("The card holds more than one key" + (role ? " for " + roleTitle(*role) : std::string()));
  }
  return keys.value().front();
}

pp::Roe<KeyCard> loadKeyCard(const std::string &path, std::optional<Role> role) {
  auto json = readFile(path);
  if (!json) {
    return json.error();
  }
  auto card = keyCardFromJson(json.value(), nowMs(), role);
  if (!card) {
    return pp::Error(path + ": " + card.error().message);
  }
  return card;
}

pp::Roe<void> saveKeyCard(const KeyCard &card, const KeyCardSignFn &sign, const std::string &path) {
  auto json = keyCardJson(card, sign, nowMs());
  if (!json) {
    return json.error();
  }
  return writeNewFile(path, json.value());
}

namespace {

/** One entry, said for a key holder. */
std::string describe(const pp::core::CardEntryView &entry) {
  using pp::core::CardEntryStatus;
  if (entry.status == CardEntryStatus::Dropped) {
    return i18n::tr("card.entry.dropped", {{"type", entry.type}, {"why", entry.why}});
  }
  if (entry.type == pp::core::kCardEntryLedgerKey) {
    const auto role = roleFromName(entry.role);
    const std::string title = role ? i18n::tr("card.entry.title", {{"role", roleWord(*role)}})
                                   : i18n::tr("card.entry.title_other", {{"role", entry.role}});
    if (entry.status == CardEntryStatus::Unsigned) {
      return i18n::tr("card.entry.unsigned", {{"title", title}});
    }
    if (!role) {
      return i18n::tr("card.entry.unused_role", {{"title", title}});
    }
    return i18n::tr("card.entry.signed", {{"title", title}});
  }
  if (entry.type == pp::core::kCardEntryLedgerAccount) {
    return i18n::tr("card.entry.account", {{"id", std::to_string(entry.account)}, {"network", entry.network_id}});
  }
  if (entry.type == pp::core::kCardEntryMessaging) {
    return i18n::tr("card.entry.messaging");
  }
  if (entry.type == pp::core::kCardEntryRelayHost) {
    return i18n::tr("card.entry.relay_host");
  }
  return i18n::tr("card.entry.other", {{"type", entry.type}});
}

} // namespace

pp::Roe<KeyCardPreview> previewKeyCard(const std::string &json, int64_t nowMs) {
  auto read = pp::core::ReadCardFile(json, nowMs);
  if (!read) {
    return read.error();
  }
  const pp::core::CardView view = pp::core::ViewOfCard(read.value());
  KeyCardPreview preview;
  preview.name = view.name;
  for (const auto &entry : view.entries) {
    const bool usable = entry.type == pp::core::kCardEntryLedgerKey &&
                        entry.status == pp::core::CardEntryStatus::Verified && roleFromName(entry.role).has_value();
    preview.lines.push_back({describe(entry), entry.fingerprint, usable});
  }
  auto key = keyCardFromJson(json, nowMs);
  if (key) {
    preview.key = std::move(key.value());
  } else {
    preview.problem = key.error().message;
  }
  return preview;
}

} // namespace apps
