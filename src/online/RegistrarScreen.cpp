#include "online/RegistrarScreen.h"

#include "net/AdminOperations.h"
#include "ledger/chain/Domains.h"
#include "core/AddressBook.h"
#include "core/AtomicFile.h"
#include "core/Amounts.h"
#include "core/TokenUnits.h"
#include "core/KeyCard.h"
#include "core/Roles.h"
#include "ledger/ledger/AccountIds.h"
#include "ledger/common/Utilities.h"

#include <sodium.h>

#include <algorithm>
#include <cctype>
#include <ctime>
#include <filesystem>
#include <memory>

namespace apps::online {

namespace op = pp::ledger::operation;

namespace {

const std::vector<ui_host::FileFilter> kPubFiles = {{"Public keys (pp-client keygen)", "pub"}};

int indexArg(const ui::VariantList &args) { return args.empty() ? -1 : args[0].Get<int>(-1); }

/** `typed` as a domain (stored as capitals), or none when empty; why not, if it cannot be one. */
pp::Roe<std::string> domainOf(const std::string &typed) {
  std::string text;
  for (char c : typed) {
    if (c != ' ') {
      text.push_back(c);
    }
  }
  if (text.empty()) {
    return std::string();
  }
  auto name = pp::ledger::chain_domain::normalize(text);
  if (!name || name->size() < 4) {
    return pp::Error("An issued account's domain is 4 to 7 letters A-Z");
  }
  return *name;
}

/** `domain` is nobody's, as the node says (the chain refuses one that is). */
/** The domain is nobody's, proven at a fresh tip. */
pp::Roe<void> checkFree(net::ChainLink &link, net::Verifier &verifier, const std::string &domain) {
  auto found = verifier.domain(link, domain);
  if (!found) {
    return found.error();
  }
  if (auto fresh = net::requireFresh(found.value().tip, std::time(nullptr)); !fresh) {
    return fresh.error();
  }
  if (found.value().accountId) {
    return pp::Error("Domain " + domain + " is account " + plainNumber(*found.value().accountId) + "'s (proven)");
  }
  return {};
}

} // namespace

void RegistrarScreen::bind(ui::DataModelConstructor &model) {
  bindForm(model);
  if (auto key = model.RegisterStruct<OwnerKey>()) {
    key.RegisterMember("name", &OwnerKey::name);
    key.RegisterMember("fingerprint", &OwnerKey::fingerprint);
  }
  model.RegisterArray<std::vector<OwnerKey>>();
  model.Bind("balance", &balance_);
  model.Bind("signers", &signers_);
  model.Bind("id", &id_);
  model.Bind("keys", &keys_);
  model.Bind("vault_keys", &vaultKeys_);
  model.Bind("choosing", &choosing_);
  model.Bind("min_signatures", &minSignatures_);
  model.Bind("amount", &amount_);
  model.Bind("fee", &fee_);
  model.Bind("domain", &domain_);
  model.Bind("assign_id", &assignId_);
  model.Bind("assign_domain", &assignDomain_);
  model.BindEventCallback("registrar_pick_id", &RegistrarScreen::pickId, this);
  model.BindEventCallback("registrar_add_card", &RegistrarScreen::addCard, this);
  model.BindEventCallback("registrar_add_pub", &RegistrarScreen::addPub, this);
  model.BindEventCallback("registrar_vault_keys", &RegistrarScreen::toggleVaultKeys, this);
  model.BindEventCallback("registrar_add_vault_key", &RegistrarScreen::addVaultKey, this);
  model.BindEventCallback("registrar_remove_key", &RegistrarScreen::removeKey, this);
  model.BindEventCallback("registrar_make", &RegistrarScreen::makeAccount, this);
  model.BindEventCallback("registrar_assign", &RegistrarScreen::makeAssignment, this);
}

void RegistrarScreen::clearForm() {
  id_.clear();
  keys_.clear();
  keyBytes_.clear();
  vaultKeys_.clear();
  knownKeys_.clear();
  choosing_ = false;
  minSignatures_ = "1";
  amount_.clear();
  fee_.clear();
  domain_.clear();
  assignId_.clear();
  assignDomain_.clear();
}

void RegistrarScreen::willShow() {
  // The picker is read again when opened: Keys and people may have changed meanwhile.
  choosing_ = false;
  vaultKeys_.clear();
  knownKeys_.clear();
  balance_ = "…";
  signers_ = "…";
  say("");
  auto balance = std::make_shared<std::string>();
  auto signers = std::make_shared<std::string>();
  online_.withChain(
      [balance, signers, verifier = online_.verifier()](net::ChainLink &link) -> std::string {
        auto account = provenAccount(link, verifier, pp::ledger::AccountIds::ID_REGISTRAR);
        if (!account) {
          return account.error().message;
        }
        const auto &wallet = account.value().wallet;
        const auto native = wallet.mBalances.find(pp::ledger::AccountIds::ID_GENESIS);
        *balance = amountText(native == wallet.mBalances.end() || native->second < 0 ? 0
                                                                                 : static_cast<uint64_t>(native->second),
                              pp::ledger::AccountIds::ID_GENESIS);
        *signers = std::to_string(wallet.minSignatures) + " of " + std::to_string(wallet.publicKeys.size());
        return "";
      },
      [this, balance, signers](const std::string &error) {
        balance_ = error.empty() ? *balance : "unknown";
        signers_ = error.empty() ? *signers : "unknown";
        say(error.empty() ? "" : error + ".");
      });
}

void RegistrarScreen::pickId(ui::DataModelHandle, ui::Event &, const ui::VariantList &) {
  auto picked = std::make_shared<uint64_t>(0);
  busy_ = true;
  say("", "Looking for a free number…");
  online_.withChain(
      [picked, verifier = online_.verifier()](net::ChainLink &link) -> std::string {
        constexpr uint64_t kSpan = pp::ledger::AccountIds::ID_FIRST_USER - pp::ledger::AccountIds::ID_FIRST_ISSUED;
        for (int attempt = 0; attempt < 8; ++attempt) {
          uint64_t r = 0;
          randombytes_buf(&r, sizeof(r));
          const uint64_t id = pp::ledger::AccountIds::ID_FIRST_ISSUED + r % kSpan;
          if (auto taken = provenExists(link, verifier, id); taken && !taken.value()) { // not on chain: free (proven)
            *picked = id;
            return "";
          }
        }
        return "No free number found: try again";
      },
      [this, picked](const std::string &error) {
        busy_ = false;
        if (error.empty()) {
          id_ = std::to_string(*picked);
        }
        say(error.empty() ? "" : error + ".");
      });
}

void RegistrarScreen::addKey(const std::string &publicKey, const std::string &name) {
  if (std::find(keyBytes_.begin(), keyBytes_.end(), publicKey) != keyBytes_.end()) {
    say("That key is listed already.");
    return;
  }
  keys_.push_back({name, op::fingerprint(publicKey)});
  keyBytes_.push_back(publicKey);
  say("", "Check the fingerprint with the account's owner.");
  updateFee();
}

void RegistrarScreen::addCard(ui::DataModelHandle, ui::Event &, const ui::VariantList &) {
  app_->chooseFileToOpen(ui_host::keyCardFiles(), [this](std::optional<std::string> path) {
    if (path) {
      addCardFile(*path);
    }
  });
}

void RegistrarScreen::addCardFile(const std::string &path) {
  auto card = loadKeyCard(path);
  if (!card) {
    say(card.error().message);
    return;
  }
  addKey(card.value().publicKey, card.value().name);
}

void RegistrarScreen::addPub(ui::DataModelHandle, ui::Event &, const ui::VariantList &) {
  app_->chooseFileToOpen(kPubFiles, [this](std::optional<std::string> path) {
    if (path) {
      addPubFile(*path);
    }
  });
}

void RegistrarScreen::addPubFile(const std::string &path) {
  auto text = readFile(path);
  std::string hex = text ? text.value() : "";
  hex.erase(std::remove_if(hex.begin(), hex.end(), [](unsigned char c) { return std::isspace(c); }), hex.end());
  const std::string key = pp::ledger::utl::hexDecode(hex);
  if (key.size() != pp::ledger::utl::kMlDsaPublicKeyBytes) {
    say(std::filesystem::path(path).filename().string() + " is not a public key file (pp-client keygen).");
    return;
  }
  addKey(key, std::filesystem::path(path).stem().string());
}

std::string RegistrarScreen::acceptDroppedFiles(const std::vector<std::string> &paths) {
  if (paths.size() != 1) {
    return "Drop one file at a time.";
  }
  if (busy_) {
    return "Wait until the operation is made.";
  }
  const std::string &path = paths.front();
  if (ui_host::matchesFilters(path, ui_host::keyCardFiles())) {
    addCardFile(path);
  } else if (ui_host::matchesFilters(path, kPubFiles)) {
    addPubFile(path);
  } else {
    return "Drop a key card (.ppcard) or a public key (.pub).";
  }
  return "";
}

void RegistrarScreen::toggleVaultKeys(ui::DataModelHandle, ui::Event &, const ui::VariantList &) {
  choosing_ = !choosing_;
  vaultKeys_.clear();
  knownKeys_.clear();
  if (!choosing_) {
    return;
  }
  // The owner keys this person knows, as the token's signer page offers them (knownOwnerKeys).
  const auto known = knownOwnerKeys(session_.vault);
  for (const auto &key : known.keys) {
    vaultKeys_.push_back({key.yours ? key.name + " (yours)" : key.name, op::fingerprint(key.publicKey)});
    knownKeys_.push_back({key.name, key.publicKey});
  }
  say(known.problem);
}

void RegistrarScreen::addVaultKey(ui::DataModelHandle, ui::Event &, const ui::VariantList &args) {
  const int index = indexArg(args);
  if (index < 0 || index >= static_cast<int>(vaultKeys_.size())) {
    return;
  }
  const KnownKey chosen = knownKeys_[index];
  choosing_ = false;
  vaultKeys_.clear();
  knownKeys_.clear();
  addKey(chosen.publicKey, chosen.name);
}

void RegistrarScreen::removeKey(ui::DataModelHandle, ui::Event &, const ui::VariantList &args) {
  const int index = indexArg(args);
  if (index < 0 || index >= static_cast<int>(keys_.size())) {
    return;
  }
  keys_.erase(keys_.begin() + index);
  keyBytes_.erase(keyBytes_.begin() + index);
  refresh();
  updateFee();
}

void RegistrarScreen::updateFee() {
  if (keyBytes_.empty()) {
    return;
  }
  auto fee = std::make_shared<uint64_t>(0);
  const auto keys = keyBytes_;
  const auto domain = domainOf(domain_);
  const std::string named = domain ? domain.value() : "";
  const auto minSignatures = parseNumber(minSignatures_);
  const uint32_t min = minSignatures && minSignatures.value() > 0 && minSignatures.value() <= keys.size()
                           ? static_cast<uint32_t>(minSignatures.value())
                           : 1;
  online_.withChain(
      [fee, keys, min, named, verifier = online_.verifier()](net::ChainLink &link) -> std::string {
        auto chain = provenChain(link, verifier);
        if (!chain) {
          return chain.error().message;
        }
        auto least = net::newAccountFee(chain.value(), keys, min, named);
        if (!least) {
          return least.error().message;
        }
        *fee = least.value();
        return "";
      },
      [this, fee](const std::string &error) {
        if (error.empty()) {
          fee_ = unitsText(*fee, pp::ledger::AccountIds::ID_GENESIS);
          refresh();
        }
      });
}

void RegistrarScreen::makeAccount(ui::DataModelHandle, ui::Event &, const ui::VariantList &) {
  auto id = parseNumber(id_);
  auto minSignatures = parseNumber(minSignatures_);
  auto amount = parseAmountOf(amount_, pp::ledger::AccountIds::ID_GENESIS);
  auto fee = parseAmountOf(fee_, pp::ledger::AccountIds::ID_GENESIS);
  if (!id || !net::isIssuedId(id.value())) {
    say("Type the account's number (from " + plainNumber(pp::ledger::AccountIds::ID_FIRST_ISSUED) + " to " +
        plainNumber(pp::ledger::AccountIds::ID_FIRST_USER - 1) + "), or pick a free one.");
    return;
  }
  if (keyBytes_.empty()) {
    say("Add the owner's key: their key card, or the .pub file pp-client keygen made.");
    return;
  }
  if (!minSignatures || minSignatures.value() == 0 || minSignatures.value() > keyBytes_.size()) {
    say("Signatures needed: between 1 and the keys listed.");
    return;
  }
  if (!amount) {
    say("What the account starts with: " + amount.error().message + ". 0 is allowed.");
    return;
  }
  if (!fee) {
    say("Type the fee: " + fee.error().message + ".");
    return;
  }
  auto domain = domainOf(domain_);
  if (!domain) {
    say(domain.error().message + " (its token's symbol), or none.");
    return;
  }
  const std::string named = domain.value();
  const uint64_t idValue = id.value();
  const auto keys = keyBytes_;
  const auto min = static_cast<uint32_t>(minSignatures.value());
  const uint64_t amountValue = amount.value();
  const uint64_t feeValue = fee.value();
  make(
      [=](net::ChainLink &link, net::Verifier &verifier, const net::ChainInfo &chain, int64_t validFor,
          const std::string &notes) -> pp::Roe<op::Operation> {
        auto taken = verifier.exists(link, idValue);
        if (!taken) {
          return taken.error();
        }
        if (taken.value()) {
          return pp::Error("Account " + plainNumber(idValue) + " exists already (proven)");
        }
        if (!named.empty()) {
          if (auto free = checkFree(link, verifier, named); !free) {
            return free.error();
          }
        }
        auto registrar = verifier.signers(link, pp::ledger::AccountIds::ID_REGISTRAR);
        if (!registrar) {
          return registrar.error();
        }
        return net::makeIssuedAccount(chain, registrar.value(), idValue, keys, min, amountValue, feeValue,
                                      {nowSeconds(), validFor, notes}, named);
      },
      "new-account-" + std::to_string(idValue) + ".ppop");
}

void RegistrarScreen::makeAssignment(ui::DataModelHandle, ui::Event &, const ui::VariantList &) {
  auto id = parseNumber(assignId_);
  if (!id || !net::isIssuedId(id.value())) {
    say("Type the issued account's number.");
    return;
  }
  auto domain = domainOf(assignDomain_);
  if (!domain || domain.value().empty()) {
    say("Type its domain: 4 to 7 letters A-Z (its token's symbol, never changed).");
    return;
  }
  const uint64_t idValue = id.value();
  const std::string named = domain.value();
  make(
      [=](net::ChainLink &link, net::Verifier &verifier, const net::ChainInfo &chain, int64_t validFor,
          const std::string &notes) -> pp::Roe<op::Operation> {
        auto account = verifier.state(link, idValue);
        if (!account) {
          return pp::Error("Account " + plainNumber(idValue) + ": " + account.error().message);
        }
        if (auto free = checkFree(link, verifier, named); !free) {
          return free.error();
        }
        auto registrar = verifier.signers(link, pp::ledger::AccountIds::ID_REGISTRAR);
        if (!registrar) {
          return registrar.error();
        }
        return net::makeDomainAssignment(chain, registrar.value(), idValue, account.value(), named,
                                         {nowSeconds(), validFor, notes});
      },
      "domain-" + named + ".ppop");
}

} // namespace apps::online
