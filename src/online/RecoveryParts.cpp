#include "online/RecoveryParts.h"

#include "core/Amounts.h"
#include "core/Localization.h"
#include "ledger/operation/Operation.h"

#include <algorithm>

namespace apps::online {

std::string ChosenKeys::add(const std::string &name, const std::string &publicKey) {
  if (std::find(keys.begin(), keys.end(), publicKey) != keys.end()) {
    return i18n::tr("recovery.key_chosen");
  }
  rows.push_back({name, pp::ledger::operation::fingerprint(publicKey)});
  keys.push_back(publicKey);
  return "";
}

void ChosenKeys::drop(int index) {
  if (index < 0 || index >= static_cast<int>(keys.size())) {
    return;
  }
  rows.erase(rows.begin() + index);
  keys.erase(keys.begin() + index);
}

void ChosenKeys::clear() {
  rows.clear();
  keys.clear();
}

std::string aboutTime(uint64_t seconds) {
  if (seconds < 3600) {
    return i18n::tr("common.about.within_hour");
  }
  if (seconds < 2 * 86400) {
    return i18n::tr("common.about.hours", {{"n", std::to_string((seconds + 1800) / 3600)}});
  }
  return i18n::tr("common.about.days", {{"n", std::to_string((seconds + 43200) / 86400)}});
}

std::string fingerprintsText(const std::vector<std::string> &keys) {
  std::string fingerprints;
  for (const auto &key : keys) {
    const std::string fingerprint = pp::ledger::operation::fingerprint(key);
    fingerprints = fingerprints.empty() ? fingerprint
                                        : i18n::tr("online.list_join", {{"list", fingerprints}, {"item", fingerprint}});
  }
  return fingerprints;
}

std::string keysText(const std::vector<std::string> &keys, uint32_t minSignatures) {
  return i18n::tr("recovery.keys", {{"needed", std::to_string(minSignatures)},
                                    {"keys", std::to_string(keys.size())},
                                    {"fingerprints", fingerprintsText(keys)}});
}

std::string recoveryText(const pp::ledger::AccountRecovery &r) {
  if (!r.hasSet()) {
    return "";
  }
  return i18n::tr("recovery.set", {{"needed", std::to_string(r.minSignatures)},
                                   {"keys", std::to_string(r.publicKeys.size())},
                                   {"time", aboutTime(r.delaySeconds)}});
}

std::string announcedText(const pp::ledger::AccountRecovery &r, uint64_t tipEpoch, uint64_t epochSeconds,
                          const std::string &advice) {
  if (!r.pending) {
    return "";
  }
  const uint64_t left = r.applyEpoch > tipEpoch ? r.applyEpoch - tipEpoch : 0;
  const std::string announced =
      i18n::tr(epochSeconds ? "recovery.announced_when" : "recovery.announced",
               {{"keys", keysText(r.nextPublicKeys, r.nextMinSignatures)},
                {"block", plainNumber(r.announcedAt)},
                {"epoch", plainNumber(r.applyEpoch)},
                {"time", epochSeconds ? aboutTime(left * epochSeconds) : ""}});
  return advice.empty() ? announced : i18n::tr("common.sentences", {{"first", announced}, {"second", advice}});
}

} // namespace apps::online
