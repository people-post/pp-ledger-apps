#include "net/WalletBook.h"

#include "core/Amounts.h"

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
  if (const auto *paid = root.getArray("paid")) {
    for (const auto &value : paid->elements) {
      const Object *e = pp::common::asObject(value);
      const auto payTo = e ? e->getNonNegInt("payTo") : std::nullopt;
      const auto reference = e ? e->getString("reference") : std::nullopt;
      const auto network = e ? e->getString("network") : std::nullopt;
      if (!payTo || !reference || !network) {
        return pp::Error("The wallet's list of paid requests is damaged");
      }
      PaidRequest p;
      p.network = *network;
      p.payTo = *payTo;
      p.reference = *reference;
      p.from = e->getNonNegInt("from").value_or(0);
      p.amount = e->getNonNegInt("amount").value_or(0);
      p.fee = e->getNonNegInt("fee").value_or(0);
      p.sentAt = static_cast<int64_t>(e->getNonNegInt("sentAt").value_or(0));
      p.idempotentId = e->getNonNegInt("idempotentId").value_or(0);
      p.inBlock = e->getIf<bool>("inBlock").value_or(false);
      book.paid.push_back(std::move(p));
    }
  }
  return book;
}

std::optional<PaidRequest> WalletBook::paidFor(const std::string &network, uint64_t payTo,
                                               const std::string &reference) const {
  for (auto it = paid.rbegin(); it != paid.rend(); ++it) {
    if (it->network == network && it->payTo == payTo && it->reference == reference) {
      return *it;
    }
  }
  return std::nullopt;
}

bool WalletBook::markInBlock(uint64_t idempotentId) {
  for (auto &p : paid) {
    if (p.idempotentId == idempotentId) {
      p.inBlock = true;
      return true;
    }
  }
  return false;
}

bool WalletBook::forget(uint64_t idempotentId) {
  const auto before = paid.size();
  std::erase_if(paid, [idempotentId](const PaidRequest &p) { return p.idempotentId == idempotentId; });
  return paid.size() != before;
}

std::string paidBeforeNote(const PaidRequest &earlier) {
  const std::string when = pp::ledger::utl::formatTimestampLocal(earlier.sentAt);
  const std::string what = formatAmount(earlier.amount) + " from account " + formatAmount(earlier.from);
  if (earlier.inBlock) {
    return "You paid this request on " + when + ": " + what +
           ", in a block. A payment can't be taken back: pay it again only if you mean to pay twice.";
  }
  return "You sent a payment for this request on " + when + " (" + what +
         "). It was not seen in a block, so it may not have been paid: check the account before you pay again.";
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
  std::vector<Value> paidList;
  for (const auto &p : paid) {
    auto e = std::make_shared<Object>();
    e->set("network", p.network);
    e->setUIntForJson("payTo", p.payTo);
    e->set("reference", p.reference);
    e->setUIntForJson("from", p.from);
    e->setUIntForJson("amount", p.amount);
    e->setUIntForJson("fee", p.fee);
    e->setUIntForJson("sentAt", static_cast<uint64_t>(std::max<int64_t>(p.sentAt, 0)));
    e->setUIntForJson("idempotentId", p.idempotentId);
    e->set("inBlock", p.inBlock);
    paidList.emplace_back(std::move(e));
  }
  root.set("paid", Object::array(std::move(paidList)));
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
