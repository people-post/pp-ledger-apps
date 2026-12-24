#include "net/WalletBook.h"

#include "ledger/common/Utilities.h"
#include "common/io/Json.h"

#include <algorithm>
#include <memory>
#include <utility>

namespace apps::wallet {

using pp::common::Object;
using pp::common::Value;

pp::Roe<pp::ledger::NetworkCard> readNetworkCard(const std::string &json) {
  auto card = pp::ledger::NetworkCard::fromJson(json);
  if (!card) {
    return pp::Error(card.error().message);
  }
  return card.value();
}

std::string hashForPeople(const std::string &hash) {
  const std::string hex = pp::ledger::utl::hexEncode(hash);
  std::string out;
  for (size_t i = 0; i < hex.size(); i += 8) {
    out += (i ? " " : "") + hex.substr(i, 8);
  }
  return out;
}

pp::Roe<WalletBook> WalletBook::load(const Vault &vault) {
  auto json = vault.readFile(kFileName);
  if (!json) {
    return json.error();
  }
  WalletBook book;
  if (json.value().empty()) {
    return book;
  }
  Object root;
  if (!pp::common::io::objectFromJsonString(root, json.value())) {
    return pp::Error("The wallet's records are damaged");
  }
  if (const Object *card = root.getObject("card")) {
    auto read = pp::ledger::NetworkCard::fromObject(*card);
    if (!read) {
      return pp::Error("The pinned network card: " + read.error().message);
    }
    book.card = std::move(read.value());
  }
  if (const auto *accounts = root.getArray("accounts")) {
    for (const auto &value : accounts->elements) {
      const Object *e = pp::common::asObject(value);
      const auto id = e ? e->getNonNegInt("id") : std::nullopt;
      if (!id) {
        return pp::Error("The wallet's account list is damaged");
      }
      book.accounts.push_back({*id, e->getString("label").value_or("")});
    }
  }
  return book;
}

pp::Roe<void> WalletBook::save(Vault &vault) const {
  Object root;
  if (card) {
    root.set("card", card->toObject());
  }
  std::vector<Value> list;
  for (const auto &a : accounts) {
    auto e = std::make_shared<Object>();
    e->setJsonUInt("id", a.id);
    e->set("label", a.label);
    list.emplace_back(std::move(e));
  }
  root.set("accounts", Object::array(std::move(list)));
  return vault.writeFile(kFileName, pp::common::io::objectToJsonString(root));
}

pp::Roe<std::vector<std::string>> withAddedNode(const pp::ledger::NetworkCard &pinned, std::vector<std::string> added,
                                                const std::string &address,
                                                const pp::ledger::NetworkCard &checkedAgainst) {
  if (pinned.networkId != checkedAgainst.networkId || pinned.genesisHash != checkedAgainst.genesisHash) {
    return pp::Error("Another card was pinned while the node was checked: it is not added. Add it again to check it "
                     "against this card");
  }
  const bool known = std::find(pinned.nodes.begin(), pinned.nodes.end(), address) != pinned.nodes.end() ||
                     std::find(added.begin(), added.end(), address) != added.end();
  if (!known) {
    added.push_back(address);
  }
  return added;
}

} // namespace apps::wallet
