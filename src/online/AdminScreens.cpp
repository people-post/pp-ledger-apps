#include "online/AdminScreens.h"

#include "net/AdminOperations.h"
#include "core/AddressBook.h"
#include "core/Amounts.h"
#include "core/TokenUnits.h"
#include "core/Operations.h"
#include "ledger/common/BinaryPack.hpp"
#include "ledger/common/Utilities.h"
#include "ledger/ledger/AccountIds.h"

#include <algorithm>
#include <memory>
#include <sstream>
#include <cctype>

namespace apps::online {

namespace op = pp::ledger::operation;

namespace {

net::Making making(int64_t validFor, const std::string &notes) { return {nowSeconds(), validFor, notes}; }

/** Names for keys, from the address book and the vault. */
std::string nameOf(const std::string &publicKey, ui_host::Session &session) {
  const auto book = AddressBook::load(session.vault);
  const auto keys = session.vault.keys();
  return signerName(publicKey, book ? book.value() : AddressBook{}, keys ? keys.value() : std::vector<KeyInfo>{});
}

} // namespace

// ---- Mint ----

void MintScreen::bind(ui::DataModelConstructor &model) {
  bindForm(model);
  model.Bind("cap", &cap_);
  model.Bind("reserve", &reserve_);
  model.Bind("amount", &amount_);
  model.Bind("fee", &fee_);
  model.BindEventCallback("mint_make", &MintScreen::makeMint, this);
}

void MintScreen::willShow() {
  cap_ = "…";
  reserve_ = "…";
  say("");
  auto cap = std::make_shared<std::string>();
  auto reserve = std::make_shared<std::string>();
  auto fee = std::make_shared<std::string>();
  online_.withChain(
      [cap, reserve, fee, verifier = online_.verifier()](net::ChainLink &link) -> std::string {
        auto chain = provenChain(link, verifier);
        if (!chain) {
          return chain.error().message;
        }
        const uint64_t most = chain.value().meta.config.maxIssuancePerEpoch;
        *cap = most == 0 ? "nothing (the cap is 0: raise it under Config first)" : amountText(most, pp::ledger::AccountIds::ID_GENESIS);
        if (auto account = provenAccount(link, verifier, pp::ledger::AccountIds::ID_RESERVE)) {
          const auto &balances = account.value().wallet.mBalances;
          const auto native = balances.find(pp::ledger::AccountIds::ID_GENESIS);
          *reserve = amountText(native == balances.end() || native->second < 0 ? 0 : static_cast<uint64_t>(native->second),
                                pp::ledger::AccountIds::ID_GENESIS);
        }
        pp::ledger::Ledger::TxDefault probe;
        probe.fromWalletId = pp::ledger::AccountIds::ID_GENESIS;
        probe.toWalletId = pp::ledger::AccountIds::ID_RESERVE;
        pp::ledger::Ledger::Record record;
        record.type = pp::ledger::Ledger::T_DEFAULT;
        record.data = pp::ledger::utl::binaryPack(probe);
        if (auto least = net::minimumFee(chain.value(), record)) {
          *fee = unitsText(least.value(), pp::ledger::AccountIds::ID_GENESIS);
        }
        return "";
      },
      [this, cap, reserve, fee](const std::string &error) {
        cap_ = error.empty() ? *cap : "unknown";
        reserve_ = error.empty() ? *reserve : "unknown";
        if (fee_.empty()) {
          fee_ = *fee;
        }
        say(error.empty() ? "" : error + ".");
      });
}

void MintScreen::makeMint(ui::DataModelHandle, ui::Event &, const ui::VariantList &) {
  auto amount = parseAmountOf(amount_, pp::ledger::AccountIds::ID_GENESIS);
  auto fee = parseAmountOf(fee_, pp::ledger::AccountIds::ID_GENESIS);
  if (!amount || amount.value() == 0) {
    say(amount ? "Type an amount above 0." : amount.error().message + ".");
    return;
  }
  if (!fee) {
    say("Type the fee: " + fee.error().message + ".");
    return;
  }
  const uint64_t amountValue = amount.value();
  const uint64_t feeValue = fee.value();
  make(
      [=](net::ChainLink &, net::Verifier &, const net::ChainInfo &chain, int64_t validFor, const std::string &notes) {
        return net::makeMint(chain, amountValue, feeValue, making(validFor, notes));
      },
      "mint-" + std::to_string(amountValue) + ".ppop");
}

// ---- Config ----

void ConfigScreen::bind(ui::DataModelConstructor &model) {
  bindForm(model);
  if (auto row = model.RegisterStruct<Row>()) {
    row.RegisterMember("name", &Row::name);
    row.RegisterMember("title", &Row::title);
    row.RegisterMember("current", &Row::current);
    row.RegisterMember("next", &Row::next);
    row.RegisterMember("purpose", &Row::purpose);
    row.RegisterMember("unit", &Row::unit);
    row.RegisterMember("changed", &Row::changed);
  }
  model.RegisterArray<std::vector<Row>>();
  model.Bind("rows", &rows_);
  model.Bind("pending", &pending_);
  model.Bind("any_changed", &anyChanged_);
  model.BindEventCallback("config_make", &ConfigScreen::makeUpdate, this);
  model.BindEventCallback("config_edited", &ConfigScreen::edited, this);
}

void ConfigScreen::willShow() {
  heartbeatWarnedFor_.clear();
  busy_ = true;
  say("", "Reading the config in force…");
  auto rows = std::make_shared<std::vector<Row>>();
  auto pending = std::make_shared<std::string>();
  online_.withChain(
      [rows, pending, verifier = online_.verifier()](net::ChainLink &link) -> std::string {
        auto chain = provenChain(link, verifier);
        if (!chain) {
          return chain.error().message;
        }
        const auto &config = chain.value().meta.config;
        for (const auto &field : net::configFields()) {
          rows->push_back({field.name, field.title, net::configValueText(field, field.get(config)),
                           net::configFieldText(field, field.get(config)), field.purpose,
                           field.amount ? unitNamed(kNativeUnit, false) : "", field.get(config), false});
        }
        if (chain.value().meta.hasPending) {
          *pending = "An update is pending: it applies from epoch " +
                     plainNumber(chain.value().meta.pending.activationEpoch) +
                     ". Another can be made once it does.";
        }
        return "";
      },
      [this, rows, pending](const std::string &error) {
        busy_ = false;
        rows_ = *rows;
        pending_ = *pending;
        anyChanged_ = false;
        say(error.empty() ? "" : error + ".");
      });
}

namespace {

/** A setting's value as typed: in the native token's units when it is an amount (net::parseConfigValue). */
pp::Roe<uint64_t> parseSetting(const std::string &name, const std::string &text) {
  for (const auto &field : net::configFields()) {
    if (field.name == name) {
      return net::parseConfigValue(field, text);
    }
  }
  return parseNumber(text);
}

} // namespace

bool ConfigScreen::Row::differs() const {
  // A value that does not read as a number differs too: Make says what is wrong with it.
  auto typed = parseSetting(name, next);
  return !typed || typed.value() != value;
}

void ConfigScreen::edited(ui::DataModelHandle, ui::Event &, const ui::VariantList &) {
  anyChanged_ = false;
  for (auto &row : rows_) {
    row.changed = row.differs();
    anyChanged_ = anyChanged_ || row.changed;
  }
  refresh();
}

void ConfigScreen::makeUpdate(ui::DataModelHandle, ui::Event &, const ui::VariantList &) {
  // What the page shows, all of it (the warning reads the config as it would be), and what was edited: only an edited
  // setting goes onto the config in force, which the update reads again, proven, when it is made.
  std::vector<std::pair<std::string, uint64_t>> shown;
  std::vector<std::pair<std::string, uint64_t>> values;
  for (const auto &row : rows_) {
    auto value = parseSetting(row.name, row.next);
    if (!value) {
      say(row.title + ": " + value.error().message + ".");
      return;
    }
    shown.emplace_back(row.name, value.value());
    if (value.value() != row.value) {
      values.emplace_back(row.name, value.value());
    }
  }
  if (values.empty()) {
    say("Nothing is changed: type a new value for a setting first.");
    return;
  }
  pp::ledger::BlockChainConfig asTyped;
  asTyped.heartbeatSlots = 1;
  for (const auto &[name, value] : shown) {
    for (const auto &field : net::configFields()) {
      if (field.name == name) {
        field.set(asTyped, value);
      }
    }
  }
  std::string typed;
  for (const auto &[name, value] : values) {
    typed += name + "=" + std::to_string(value) + ";";
  }
  if (const std::string warning = net::heartbeatWarning(asTyped); !warning.empty() && heartbeatWarnedFor_ != typed) {
    heartbeatWarnedFor_ = typed;
    say(warning + ". Make the update again to make it anyway.");
    return;
  }
  heartbeatWarnedFor_.clear();
  make(
      [values](net::ChainLink &, net::Verifier &, const net::ChainInfo &chain, int64_t validFor, const std::string &notes) {
        pp::ledger::BlockChainConfig next = chain.meta.config;
        for (const auto &[name, value] : values) {
          for (const auto &field : net::configFields()) {
            if (field.name == name) {
              field.set(next, value);
            }
          }
        }
        return net::makeConfigUpdate(chain, next, std::nullopt, making(validFor, notes));
      },
      "config-update.ppop");
}

// ---- Admin keys ----

void AdminKeysScreen::bind(ui::DataModelConstructor &model) {
  bindForm(model);
  if (auto candidate = model.RegisterStruct<Candidate>()) {
    candidate.RegisterMember("name", &Candidate::name);
    candidate.RegisterMember("fingerprint", &Candidate::fingerprint);
    candidate.RegisterMember("chosen", &Candidate::chosen);
  }
  model.RegisterArray<std::vector<Candidate>>();
  model.Bind("current", &current_);
  model.Bind("candidates", &candidates_);
  model.Bind("threshold", &threshold_);
  model.BindEventCallback("admins_make", &AdminKeysScreen::makeRotation, this);
}

void AdminKeysScreen::willShow() {
  busy_ = true;
  say("", "Reading the admin set in force…");
  auto admins = std::make_shared<pp::ledger::Wallet>();
  online_.withChain(
      [admins, verifier = online_.verifier()](net::ChainLink &link) -> std::string {
        auto chain = provenChain(link, verifier);
        if (!chain) {
          return chain.error().message;
        }
        *admins = chain.value().meta.genesis.wallet;
        return "";
      },
      [this, admins](const std::string &error) {
        busy_ = false;
        candidates_.clear();
        candidateKeys_.clear();
        auto add = [this](const std::string &publicKey, bool chosen) {
          if (std::find(candidateKeys_.begin(), candidateKeys_.end(), publicKey) != candidateKeys_.end()) {
            return;
          }
          candidates_.push_back({nameOf(publicKey, session_), op::fingerprint(publicKey), chosen});
          candidateKeys_.push_back(publicKey);
        };
        // The set in force, chosen; then the admin keys people have handed their cards for.
        for (const auto &publicKey : admins->publicKeys) {
          add(publicKey, true);
        }
        if (auto book = AddressBook::load(session_.vault)) {
          for (const auto &card : book.value().cards()) {
            if (card.role == Role::Admin) {
              add(card.publicKey, false);
            }
          }
        }
        if (auto keys = session_.vault.keys()) {
          for (const auto &key : keys.value()) {
            if (key.role == Role::Admin) {
              add(key.publicKey, false);
            }
          }
        }
        current_ = error.empty() ? std::to_string(admins->minSignatures) + " of " +
                                       std::to_string(admins->publicKeys.size()) + " sign"
                                 : "unknown";
        threshold_ = std::to_string(admins->minSignatures == 0 ? 2 : admins->minSignatures);
        say(error.empty() ? "" : error + ".");
      });
}

void AdminKeysScreen::makeRotation(ui::DataModelHandle, ui::Event &, const ui::VariantList &) {
  pp::ledger::Wallet next;
  for (size_t i = 0; i < candidates_.size(); ++i) {
    if (candidates_[i].chosen) {
      next.publicKeys.push_back(candidateKeys_[i]);
    }
  }
  auto threshold = parseNumber(threshold_);
  if (!threshold || threshold.value() == 0 || threshold.value() > next.publicKeys.size() || threshold.value() > 255) {
    say("Choose how many must sign: between 1 and the keys chosen.");
    return;
  }
  next.minSignatures = static_cast<uint8_t>(threshold.value());
  make(
      [next](net::ChainLink &, net::Verifier &, const net::ChainInfo &chain, int64_t validFor, const std::string &notes) {
        return net::makeConfigUpdate(chain, chain.meta.config, next, making(validFor, notes));
      },
      "admin-keys.ppop");
}

// ---- Beacon ----

void BeaconScreen::bind(ui::DataModelConstructor &model) {
  bindForm(model);
  model.Bind("current", &current_);
  model.Bind("next", &next_);
  model.Bind("chosen", &chosen_);
  model.Bind("hints", &hints_);
  model.BindEventCallback("beacon_card", &BeaconScreen::chooseCard, this);
  model.BindEventCallback("beacon_make", &BeaconScreen::makeCertificate, this);
}

void BeaconScreen::clearForm() {
  chosen_.clear();
  chosenKey_.clear();
  hints_.clear();
}

void BeaconScreen::willShow() {
  say("");
  chain_.reset();
  auto read = std::make_shared<net::ChainInfo>();
  online_.withChain(
      [read, verifier = online_.verifier()](net::ChainLink &link) -> std::string {
        auto chain = provenChain(link, verifier);
        if (!chain) {
          return chain.error().message;
        }
        *read = std::move(chain.value());
        return "";
      },
      [this, read](const std::string &error) {
        if (!error.empty()) {
          current_ = "unknown";
          say(error + ".");
          return;
        }
        chain_ = *read;
        const auto *authority = &chain_->meta.authority;
        current_ = "generation " + std::to_string(authority->beacon.generation) + ", key " +
                   nameOf(authority->beacon.publicKey, session_);
        next_ = std::to_string(authority->beacon.generation + 1);
        refresh();
      });
}

void BeaconScreen::chooseCard(ui::DataModelHandle, ui::Event &, const ui::VariantList &) {
  app_->chooseFileToOpen(ui_host::keyCardFiles(), [this](std::optional<std::string> path) {
    if (path) {
      chooseCardFile(*path);
    }
  });
}

void BeaconScreen::chooseCardFile(const std::string &path) {
  auto card = loadKeyCard(path, Role::Beacon);
  if (!card) {
    say(card.error().message);
    return;
  }
  if (auto ok = chain_ ? net::checkBeaconKey(*chain_, card.value().publicKey) : pp::Roe<void>{}; !ok) {
    chosenKey_.clear();
    chosen_.clear();
    say(ok.error().message + ". Choose another card.");
    return;
  }
  chosenKey_ = card.value().publicKey;
  chosen_ = card.value().name + " (" + op::fingerprint(chosenKey_) + ")";
  say("", "Check the fingerprint with the beacon's operator.");
}

std::string BeaconScreen::acceptDroppedFiles(const std::vector<std::string> &paths) {
  if (busy_) {
    return "Wait for the certificate being made: the card can be changed after.";
  }
  if (paths.size() != 1) {
    return "Drop one key card.";
  }
  if (!ui_host::matchesFilters(paths.front(), ui_host::keyCardFiles())) {
    return "Drop the beacon's key card (.ppcard).";
  }
  chooseCardFile(paths.front());
  return "";
}

void BeaconScreen::makeCertificate(ui::DataModelHandle, ui::Event &, const ui::VariantList &) {
  if (chosenKey_.empty()) {
    say("Choose the new beacon key's card first.");
    return;
  }
  std::vector<std::string> hints;
  std::istringstream lines(hints_);
  for (std::string hint; std::getline(lines, hint, ',');) {
    hint.erase(std::remove_if(hint.begin(), hint.end(), [](unsigned char c) { return std::isspace(c); }), hint.end());
    if (!hint.empty()) {
      hints.push_back(hint);
    }
  }
  const std::string key = chosenKey_;
  make(
      [key, hints](net::ChainLink &, net::Verifier &, const net::ChainInfo &chain, int64_t validFor, const std::string &notes) {
        return net::makeBeaconCertificate(chain, key, hints, making(validFor, notes));
      },
      "beacon-certificate.ppop");
}

} // namespace apps::online
