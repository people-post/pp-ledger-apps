#include "net/AccountRule.h"

#include "net/AdminOperations.h"

#include "ledger/common/Utilities.h"

#include <algorithm>

namespace apps::net {

namespace {

/** How many of `keys` are among `held`. */
size_t countHeld(const std::vector<std::string> &keys, const std::vector<std::string> &held) {
  return static_cast<size_t>(std::count_if(keys.begin(), keys.end(), [&](const std::string &key) {
    return std::find(held.begin(), held.end(), key) != held.end();
  }));
}

/** `n` as eight bytes, high first. */
void putNumber(std::string &out, uint64_t n) {
  for (int shift = 56; shift >= 0; shift -= 8) {
    out.push_back(static_cast<char>((n >> shift) & 0xff));
  }
}

/** A count of keys, then each key as its length and bytes. */
void putKeys(std::string &out, const std::vector<std::string> &keys) {
  putNumber(out, keys.size());
  for (const auto &key : keys) {
    putNumber(out, key.size());
    out += key;
  }
}

} // namespace

pp::ledger::UserAccount ruledAccount(const std::string &key, uint64_t amount) { return ownerAccount({key}, 1, amount); }

RuleCheck checkAccountRule(const pp::ledger::Wallet &wallet, const std::vector<std::string> &walletKeys) {
  RuleCheck check;
  check.keys = wallet.publicKeys.size();
  check.mine = countHeld(wallet.publicKeys, walletKeys);
  check.minSignatures = wallet.minSignatures;
  check.recoveryKeys = wallet.recovery.publicKeys.size();
  check.recoveryMine = countHeld(wallet.recovery.publicKeys, walletKeys);
  check.recoveryMinSignatures = wallet.recovery.minSignatures;
  return check;
}

std::string accountShape(const pp::ledger::Wallet &wallet) {
  std::string encoded = "pp-wallet-account-shape/1";
  putKeys(encoded, wallet.publicKeys);
  putNumber(encoded, wallet.minSignatures);
  putKeys(encoded, wallet.recovery.publicKeys);
  putNumber(encoded, wallet.recovery.minSignatures);
  putNumber(encoded, wallet.recovery.delaySeconds);
  return pp::ledger::utl::hexEncode(pp::ledger::utl::sha256Raw(encoded));
}

bool waitsForAnswer(const RuleCheck &check, const pp::ledger::Wallet &wallet, const std::string *accepted) {
  return !check.watched() && !check.keepsRule() && (!accepted || accountShape(wallet) != *accepted);
}

AccountOffers offersFor(const RuleCheck &check, bool waits) {
  AccountOffers offers;
  if (waits) {
    return offers;
  }
  offers.act = !check.watched() && !check.nobodyCanSign();
  offers.recover = offers.act || check.recoveryMine > 0;
  offers.receive = offers.act;
  return offers;
}

} // namespace apps::net
