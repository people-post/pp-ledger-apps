#include "online/Online.h"

#include "net/AdminOperations.h"
#include "net/WalletBook.h"
#include "common/io/Json.h"
#include "ledger/common/BinaryPack.hpp"

#include <algorithm>
#include <chrono>
#include <memory>
#include <thread>

namespace apps::online {

namespace op = pp::ledger::operation;

namespace {

int64_t nowSeconds() {
  return std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count();
}

} // namespace

Online::Online(ui_host::UiApp &app, ui_host::Session &session) : app_(app), session_(session) {
  session_.compare = [this](const op::Operation &operation,
                            std::function<void(std::vector<std::pair<std::string, std::string>>)> done) {
    compare(operation, std::move(done));
  };
  session_.submit = [this](const op::Operation &operation,
                           std::function<void(const ui_host::Session::SubmitProgress &)> report) {
    submit(operation, std::move(report));
  };
}

void Online::compare(const op::Operation &operation,
                     std::function<void(std::vector<std::pair<std::string, std::string>>)> done) {
  auto lines = std::make_shared<std::vector<std::pair<std::string, std::string>>>();
  withChain(
      [operation, lines, verifier = verifier_](net::ChainLink &link) -> std::string {
        // Proven from the network card when one is set; with none (Review needs none), the node's answer, said so.
        auto chain = verifier ? verifier->chain(link) : link.info();
        if (!chain) {
          return chain.error().message;
        }
        if (!verifier) {
          lines->emplace_back("Compared against", "a node's answer, not checked: no network card is set");
        }
        const auto &now = chain.value().meta;
        if (operation.kind == op::Kind::ConfigUpdate) {
          auto tx = pp::ledger::utl::binaryUnpack<pp::ledger::Ledger::TxConfig>(operation.record.data);
          pp::ledger::GenesisAccountMeta next;
          if (!tx || !next.ltsFromString(tx.value().meta)) {
            return "The update does not decode";
          }
          for (const auto &change : net::configChanges(now.config, next.config)) {
            lines->emplace_back(change.title, "from " + change.before + " to " + change.after);
          }
          const auto &a = now.genesis.wallet;
          const auto &b = next.genesis.wallet;
          if (a.publicKeys != b.publicKeys || a.minSignatures != b.minSignatures) {
            lines->emplace_back("Admin set", "from " + std::to_string(a.minSignatures) + " of " +
                                                 std::to_string(a.publicKeys.size()) + " to " +
                                                 std::to_string(b.minSignatures) + " of " +
                                                 std::to_string(b.publicKeys.size()) + " (keys below)");
          }
          if (lines->size() == (verifier ? 0u : 1u)) {
            lines->emplace_back("Changes", "none: the chain is already so");
          }
          if (now.hasPending) {
            lines->emplace_back("Refused while", "another update is pending (from epoch " +
                                                     op::groupDigits(now.pending.activationEpoch) + ")");
          }
        } else if (operation.kind == op::Kind::BeaconCertificate) {
          auto tx = pp::ledger::utl::binaryUnpack<pp::ledger::Ledger::TxBeaconCert>(operation.record.data);
          pp::ledger::BeaconCertificate cert;
          if (!tx || !cert.ltsFromString(tx.value().meta)) {
            return "The certificate does not decode";
          }
          lines->emplace_back("Generation", "from " + std::to_string(now.authority.beacon.generation) + " (in force) to " +
                                                std::to_string(cert.generation) +
                                                (cert.generation == now.authority.beacon.generation + 1
                                                     ? " (the next one)"
                                                     : " (not the next one: the chain refuses it)"));
        }
        return "";
      },
      [lines, done = std::move(done)](const std::string &error) {
        if (!error.empty()) {
          done({{"Cannot compare", error}});
          return;
        }
        done(*lines);
      });
}

void Online::load() {
  address_.clear();
  card_.reset();
  added_.clear();
  ownsCard_ = true;
  if (auto json = session_.vault.readFile(kSettingsFile); json && !json.value().empty()) {
    pp::common::Object root;
    if (pp::common::io::objectFromJsonString(root, json.value())) {
      address_ = root.getString("node").value_or("");
      if (const pp::common::Object *card = root.getObject("card")) {
        if (auto read = pp::ledger::NetworkCard::fromObject(*card)) {
          card_ = std::move(read.value());
        }
      }
      if (const pp::common::Array *added = card_ ? root.getArray("added") : nullptr) {
        for (const auto &node : added->elements) {
          if (const auto *address = std::get_if<std::string>(&node)) {
            added_.push_back(*address);
          }
        }
      }
    }
  }
  verifier_ = card_ ? std::make_shared<net::Verifier>(*card_) : nullptr;
  if (onStatus) {
    onStatus(!card_ ? "No network card: nothing is checked" : address_.empty() ? "No node set" : "");
  }
}

pp::Roe<void> Online::saveSettings(const std::optional<pp::ledger::NetworkCard> &card,
                                   const std::vector<std::string> &added, const std::string &address) {
  pp::common::Object root;
  if (card && ownsCard_) {
    root.set("card", card->toObject());
    std::vector<pp::common::Value> nodes(added.begin(), added.end());
    root.set("added", pp::common::Object::array(std::move(nodes)));
  }
  root.set("node", address);
  return session_.vault.writeFile(kSettingsFile, pp::common::io::objectToJsonString(root));
}

pp::Roe<void> Online::saveAddress(const std::string &address) {
  if (auto saved = saveSettings(card_, added_, address); !saved) {
    return saved;
  }
  address_ = address;
  if (onStatus) {
    onStatus(!card_ ? "No network card: nothing is checked" : ""); // a node is set now
  }
  return {};
}

pp::Roe<void> Online::pinCard(const pp::ledger::NetworkCard &card) {
  if (card.nodes.empty()) {
    return pp::Error("The card names no node to ask");
  }
  if (auto saved = saveSettings(card, {}, card.nodes.front()); !saved) {
    return saved;
  }
  card_ = card;
  ownsCard_ = true;
  added_.clear(); // another network's nodes, or the same card's again: added afresh
  verifier_ = std::make_shared<net::Verifier>(card);
  address_ = card.nodes.front();
  if (onStatus) {
    onStatus("");
  }
  return {};
}

void Online::useCard(const std::optional<pp::ledger::NetworkCard> &card) {
  card_ = card;
  ownsCard_ = false;
  added_.clear();
  verifier_ = card ? std::make_shared<net::Verifier>(*card) : nullptr;
  if (onStatus) {
    onStatus(!card_ ? "No network card: nothing is checked" : address_.empty() ? "No node set" : "");
  }
}

pp::Roe<void> Online::addNode(const std::string &address, const pp::ledger::NetworkCard &checkedAgainst) {
  if (!card_) {
    return pp::Error("Pin the network's card first: an added node is checked against its block 0");
  }
  auto added = wallet::withAddedNode(*card_, added_, address, checkedAgainst);
  if (!added) {
    return added.error();
  }
  if (added.value() == added_) {
    return {};
  }
  if (auto saved = saveSettings(card_, added.value(), address_); !saved) {
    return saved;
  }
  added_ = std::move(added.value());
  return {};
}

std::string Online::linkLocked() {
  if (address_.empty()) {
    return "No node set: add one under Network";
  }
  if (link_.connected() && link_.address() == address_) {
    return "";
  }
  auto linked = link_.connect(address_);
  return linked ? "" : linked.error().message;
}

void Online::withChain(std::function<std::string(net::ChainLink &)> work,
                       std::function<void(const std::string &)> done) {
  auto error = std::make_shared<std::string>();
  app_.runInBackground(
      [this, work = std::move(work), error] {
        std::lock_guard lock(mutex_);
        *error = linkLocked();
        if (error->empty()) {
          *error = work(link_);
        }
      },
      [error, done = std::move(done)] { done(*error); });
}

void Online::submit(const op::Operation &operation,
                    std::function<void(const ui_host::Session::SubmitProgress &)> report) {
  auto progress = [this, report](std::string status, bool done, bool failed) {
    app_.post([report, status = std::move(status), done, failed] { report({status, done, failed}); });
  };
  app_.runInBackground(
      [this, operation, progress, verifier = verifier_] {
        // Seen in a block: in blocks checked back to the card's block 0, or (no card; Review needs none) by the node's
        // word, said so. A recovery is seen on the proven chain itself: its admin set pending or applied.
        const bool recovery = operation.kind == op::Kind::Recovery;
        const std::string done = verifier ? "In a block, checked back to block 0: done."
                                          : "In a block, by the node's word (no network card is set, so it is not "
                                            "checked): done.";
        std::optional<net::InclusionWatch> watch;
        bool provenAbsent = false; // the last check proved it not (yet) there
        int64_t provenAt = 0;      // when that check was made
        auto landed = [&]() -> pp::Roe<bool> {
          if (!verifier) {
            return link_.included(operation);
          }
          if (recovery) {
            auto chain = verifier->chain(link_);
            if (!chain) {
              return chain.error();
            }
            return net::recoveryOnChain(chain.value(), operation);
          }
          if (!watch) {
            return pp::Error("Not looked for: the chain could not be read before sending");
          }
          return verifier->advance(link_, *watch);
        };
        std::string sentStatus = "Sent. Waiting for it to be in a block…";
        {
          std::lock_guard lock(mutex_);
          std::string error = linkLocked();
          if (error.empty() && verifier && !recovery) {
            // Before sending: the checked blocks its records are looked for from, back to before its window opened.
            auto started = verifier->watch(link_, operation);
            if (!started) {
              progress("Not sent: " + started.error().message, false, true);
              return;
            }
            watch = std::move(started.value());
            if (watch->found()) { // sent before, and in a block already
              progress(done, true, false);
              return;
            }
          }
          if (error.empty()) {
            auto sent = link_.submit(operation);
            error = sent ? "" : sent.error().message;
          }
          if (!error.empty() && linkLocked().empty()) {
            // Sent again (the same record: the same idempotent id): refused as a duplicate once the chain has it, or
            // in a block already (pp-specs PAYMENT.md: a resend is the same payment).
            if (auto in = landed(); in && in.value()) {
              progress(done, true, false);
              return;
            }
            if (error.find("Duplicate idempotent id") != std::string::npos) {
              error.clear();
              sentStatus = "Sent before. Waiting for it to be in a block…";
            }
          }
          if (!error.empty()) {
            progress(error, false, true);
            return;
          }
        }
        progress(sentStatus, false, false);
        auto summary = op::summarize(operation);
        const int64_t until = summary && summary.value().validUntil != 0 ? summary.value().validUntil
                                                                         : nowSeconds() + 3600;
        std::string unchecked; // why the last check could not be made
        while (app_.running() && nowSeconds() <= until + 60) {
          for (int i = 0; i < 50 && app_.running(); ++i) { // ~5 s, leaving promptly on exit
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
          }
          std::lock_guard lock(mutex_);
          if (std::string down = linkLocked(); !down.empty()) {
            unchecked = down; // the node may be back next time
            continue;
          }
          auto in = landed();
          if (!in) {
            unchecked = in.error().message;
            continue;
          }
          unchecked.clear();
          if (in.value()) {
            progress(done, true, false);
            return;
          }
          provenAbsent = true;
          provenAt = nowSeconds();
          if (watch && watch->missed()) {
            break; // checked past the end of its window
          }
        }
        if (!app_.running()) {
          return;
        }
        const bool didNotLand = watch ? watch->missed() : provenAbsent && unchecked.empty() && provenAt > until;
        if (!verifier) {
          progress("Not in a block before its deadline, by the node's word: it did not go through. Make it again.",
                   false, true);
        } else if (didNotLand) {
          progress("Not in any block up to the end of its window, checked back to block 0: it did not land. Make it "
                   "again.",
                   false, true);
        } else {
          progress("Not seen in a block before its deadline, and the chain past it could not be checked" +
                       (unchecked.empty() ? std::string() : " (" + unchecked + ")") +
                       ": whether it landed is not known. Check on another node (Network) before making it again.",
                   false, true);
        }
      },
      [] {});
}

pp::Roe<net::ChainInfo> provenChain(net::ChainLink &link, const std::shared_ptr<net::Verifier> &verifier) {
  if (!verifier) {
    return pp::Error(kNoCard);
  }
  return verifier->chain(link);
}

pp::Roe<pp::ledger::UserAccount> provenAccount(net::ChainLink &link, const std::shared_ptr<net::Verifier> &verifier,
                                               uint64_t id) {
  if (!verifier) {
    return pp::Error(kNoCard);
  }
  return verifier->state(link, id);
}

pp::Roe<bool> provenExists(net::ChainLink &link, const std::shared_ptr<net::Verifier> &verifier, uint64_t id) {
  if (!verifier) {
    return pp::Error(kNoCard);
  }
  return verifier->exists(link, id);
}

} // namespace apps::online
