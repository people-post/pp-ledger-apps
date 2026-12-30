#include "core/AddressBook.h"

#include "ledger/common/Utilities.h"
#include "common/io/Json.h"

#include <algorithm>

namespace apps {

using pp::common::Object;
using pp::common::Value;

pp::Roe<AddressBook> AddressBook::load(const Vault &vault) {
  auto json = vault.readFile(kFileName);
  if (!json) {
    return json.error();
  }
  AddressBook book;
  if (json.value().empty()) {
    return book;
  }
  Object root;
  if (!pp::common::io::objectFromJsonString(root, json.value())) {
    return pp::Error("The address book is damaged");
  }
  if (const auto *cards = root.getArray("cards")) {
    for (const auto &value : cards->elements) {
      const Object *entry = pp::common::asObject(value);
      const auto role = entry ? roleFromName(entry->getString("role").value_or("")) : std::nullopt;
      KeyCard card;
      card.name = entry ? entry->getString("name").value_or("") : "";
      card.publicKey = entry ? pp::ledger::utl::hexDecode(entry->getString("publicKey").value_or("")) : "";
      if (!role || card.name.empty() || card.publicKey.size() != pp::ledger::utl::kMlDsaPublicKeyBytes) {
        return pp::Error("The address book is damaged");
      }
      card.role = *role;
      book.cards_.push_back(std::move(card));
    }
  }
  return book;
}

pp::Roe<void> AddressBook::save(Vault &vault) const {
  std::vector<Value> cards;
  for (const auto &card : cards_) {
    auto entry = std::make_shared<Object>();
    entry->set("name", card.name);
    entry->set("role", roleName(card.role));
    entry->set("publicKey", pp::ledger::utl::hexEncode(card.publicKey));
    cards.emplace_back(std::move(entry));
  }
  Object root;
  root.set("cards", Object::array(std::move(cards)));
  return vault.writeFile(kFileName, pp::common::io::objectToJsonString(root));
}

void AddressBook::put(const KeyCard &card) {
  auto it = std::find_if(cards_.begin(), cards_.end(),
                         [&](const KeyCard &c) { return c.publicKey == card.publicKey; });
  if (it != cards_.end()) {
    *it = card;
  } else {
    cards_.push_back(card);
  }
}

bool AddressBook::remove(const std::string &publicKey) {
  const auto before = cards_.size();
  std::erase_if(cards_, [&](const KeyCard &c) { return c.publicKey == publicKey; });
  return cards_.size() != before;
}

std::optional<KeyCard> AddressBook::find(const std::string &publicKey) const {
  for (const auto &card : cards_) {
    if (card.publicKey == publicKey) {
      return card;
    }
  }
  return std::nullopt;
}

KnownOwnerKeys knownOwnerKeys(const Vault &vault) {
  KnownOwnerKeys known;
  const auto offer = [&known](const std::string &name, const std::string &publicKey, bool yours) {
    const auto same = [&](const KnownOwnerKey &k) { return k.publicKey == publicKey; };
    if (std::none_of(known.keys.begin(), known.keys.end(), same)) {
      known.keys.push_back({name, publicKey, yours});
    }
  };
  if (auto keys = vault.keys()) {
    for (const auto &key : keys.value()) {
      if (key.role == Role::Owner) {
        offer(key.label, key.publicKey, true);
      }
    }
  } else {
    known.problem = "This vault's keys could not be read: " + keys.error().message + ".";
  }
  if (auto book = AddressBook::load(vault)) {
    for (const auto &card : book.value().cards()) {
      if (card.role == Role::Owner) {
        offer(card.name, card.publicKey, false);
      }
    }
  } else {
    known.problem += std::string(known.problem.empty() ? "" : " ") +
                     "The names under Keys and people could not be read: " + book.error().message + ".";
  }
  return known;
}

} // namespace apps
