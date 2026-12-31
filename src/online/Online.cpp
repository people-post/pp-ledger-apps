#include "online/Online.h"

#include "core/Localization.h"
#include "net/AdminOperations.h"
#include "core/Amounts.h"
#include "core/TokenUnits.h"
#include "net/WalletBook.h"
#include "common/io/Json.h"
#include "ledger/common/BinaryPack.hpp"

#include <algorithm>
#include <chrono>
#include <functional>
#include <limits>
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
                                                     plainNumber(now.pending.activationEpoch) + ")");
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
    onStatus(!card_ ? i18n::tr("online.no_card") : address_.empty() ? i18n::tr("online.no_node") : "");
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
    onStatus(!card_ ? i18n::tr("online.no_card") : ""); // a node is set now
  }
  return {};
}

pp::Roe<void> Online::pinCard(const pp::ledger::NetworkCard &card) {
  if (card.nodes.empty()) {
    return pp::Error(i18n::tr("online.card_no_node"));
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
    onStatus(!card_ ? i18n::tr("online.no_card") : address_.empty() ? i18n::tr("online.no_node") : "");
  }
}

pp::Roe<void> Online::addNode(const std::string &address, const pp::ledger::NetworkCard &checkedAgainst) {
  if (!card_) {
    return pp::Error(i18n::tr("online.pin_first"));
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
    return i18n::tr("online.add_node");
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

namespace {

/** Seconds past the latest window's end a submit keeps checking while the chain past it is not checked yet. */
constexpr int64_t kSubmitPatienceSeconds = 1800;

/** Waits ~`seconds`, leaving promptly once `running` says the app is closing. */
void pause(const std::function<bool()> &running, int seconds) {
  for (int i = 0; i < seconds * 10 && running(); ++i) {
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
  }
}

/** The latest end of `operation`'s windows (Unix seconds); none: an hour from `now`. */
int64_t latestEnd(const op::Operation &operation, int64_t now) {
  int64_t until = 0;
  std::vector<pp::ledger::Ledger::Record> records{operation.record};
  records.insert(records.end(), operation.moreRecords.begin(), operation.moreRecords.end());
  for (const auto &record : records) {
    auto window = net::recordWindow(record);
    if (window && window.value().second != std::numeric_limits<int64_t>::max()) {
      until = std::max(until, window.value().second);
    }
  }
  return until != 0 ? until : now + 3600;
}

/** "500 to account 7 (block 12), 20 to account 9 (block 12)": the items `pick` takes, with their blocks if found. */
std::string listItems(const net::InclusionWatch &watch, const std::function<bool(const net::InclusionWatch::Item &)> &pick) {
  std::string out;
  for (const auto &item : watch.items) {
    if (pick(item)) {
      const std::string what =
          item.block ? i18n::tr("online.item_in_block",
                                {{"what", net::recordWhat(item.record)}, {"block", std::to_string(*item.block)}})
                     : net::recordWhat(item.record);
      out = out.empty() ? what : i18n::tr("online.list_join", {{"list", out}, {"item", what}});
    }
  }
  return out;
}

/** `text`, with why a check could not be made after it in brackets when there is a why. */
std::string withWhy(const std::string &text, const std::string &unchecked) {
  return unchecked.empty() ? text : i18n::tr("online.because", {{"text", text}, {"why", unchecked}});
}

/** Two sentences, one after the other. */
std::string then(const std::string &first, const std::string &second) {
  return first.empty() ? second : i18n::tr("common.sentences", {{"first", first}, {"second", second}});
}

/** The last line of a checked submit that did not find every record (`unchecked`: why the last check failed). */
std::string notAllLanded(const net::InclusionWatch *watch, const std::string &unchecked) {
  if (!watch) {
    return i18n::tr("online.not_looked", {{"checked", withWhy(i18n::tr("online.chain_unchecked"), unchecked)}});
  }
  const auto missed = [watch](const auto &i) { return watch->missed(i); };
  const auto refused = [watch](const auto &i) { return !i.block && !watch->missed(i) && !i.refused.empty(); };
  const auto unknown = [watch](const auto &i) { return !i.block && !watch->missed(i) && i.refused.empty(); };
  const auto any = [watch](const auto &pick) { return std::any_of(watch->items.begin(), watch->items.end(), pick); };
  if (std::all_of(watch->items.begin(), watch->items.end(), missed)) {
    return i18n::tr("online.did_not_land");
  }
  if (watch->items.size() == 1) {
    return i18n::tr("online.one_unknown", {{"checked", withWhy(i18n::tr("online.window_unchecked"), unchecked)}});
  }
  const std::map<std::string, std::string> counts = {{"landed", std::to_string(watch->landed())},
                                                      {"count", std::to_string(watch->items.size())}};
  std::string out = watch->landed() > 0
                        ? i18n::tr("online.some_landed_list",
                                   {{"landed", counts.at("landed")},
                                    {"count", counts.at("count")},
                                    {"list", listItems(*watch, [](const auto &i) { return i.block.has_value(); })}})
                        : i18n::tr("online.some_landed", counts);
  if (any(missed)) {
    out = then(out, i18n::tr("online.missed_list", {{"list", listItems(*watch, missed)}}));
  }
  if (any(refused)) {
    std::string whys;
    for (const auto &item : watch->items) {
      if (refused(item) && whys.find(item.refused) == std::string::npos) {
        whys += (whys.empty() ? "" : "; ") + item.refused;
      }
    }
    out = then(out, i18n::tr("online.refused_list", {{"why", whys}, {"list", listItems(*watch, refused)}}));
    if (withBaseUnitsNote(whys) != whys) { // the node's words: any amount in them is in base units
      out = then(out, baseUnitsNote());
    }
  }
  if (any(unknown)) {
    out = then(out, i18n::tr("online.unknown_list", {{"known", withWhy(i18n::tr("online.not_known"), unchecked)},
                                                     {"list", listItems(*watch, unknown)}}));
  }
  if (any(missed)) {
    out = then(out, i18n::tr("online.make_missed_again"));
  }
  if (any(refused) || any(unknown)) {
    out = then(out, i18n::tr("online.check_others"));
  }
  return out;
}

/** What notAllLanded says, for the app: did not land when no record did; refused when its one record was refused. */
ui_host::Session::SubmitProgress::Failure notAllLandedFailure(const net::InclusionWatch &watch) {
  using Failure = ui_host::Session::SubmitProgress::Failure;
  if (!watch.items.empty() &&
      std::all_of(watch.items.begin(), watch.items.end(), [&watch](const auto &i) { return watch.missed(i); })) {
    return Failure::DidNotLand;
  }
  if (watch.items.size() == 1 && !watch.items[0].block && !watch.items[0].refused.empty()) {
    return Failure::Refused;
  }
  return Failure::Unknown;
}

} // namespace

void Online::submit(const op::Operation &operation,
                    std::function<void(const ui_host::Session::SubmitProgress &)> report) {
  using Failure = ui_host::Session::SubmitProgress::Failure;
  auto progress = [this, report](std::string status, bool done, bool failed, Failure failure = Failure::Unknown,
                                 uint64_t block = 0) {
    app_.post([report, status = std::move(status), done, failed, failure, block] {
      report({status, done, failed, failure, block});
    });
  };
  app_.runInBackground(
      [this, operation, progress, verifier = verifier_] {
        const auto running = [this] { return app_.running(); };
        // Sent first, every time: a resend is the same record (the same idempotent id), refused as a duplicate once
        // the chain has it (pp-specs PAYMENT.md: a resend is the same payment), and it is then looked for like any.
        std::string sentStatus = i18n::tr("online.sent");
        std::vector<std::string> refusals; // per record, as the node said at sending; "" taken
        {
          std::lock_guard lock(mutex_);
          if (std::string down = linkLocked(); !down.empty()) {
            progress(down, false, true, Failure::NothingSent);
            return;
          }
          auto said = link_.send(operation);
          if (!said) { // nothing sent
            progress(said.error().message, false, true, Failure::NothingSent);
            return;
          }
          size_t before = 0;
          for (auto &why : said.value()) {
            if (why.find("Duplicate idempotent id") != std::string::npos) {
              why.clear(); // the chain has it already, or holds it pooled: looked for like any
              ++before;
            }
          }
          refusals = std::move(said.value());
          const size_t refused = static_cast<size_t>(
              std::count_if(refusals.begin(), refusals.end(), [](const std::string &w) { return !w.empty(); }));
          if (refused == refusals.size()) {
            std::string whys;
            for (const auto &why : refusals) {
              if (whys.find(why) == std::string::npos) {
                whys += (whys.empty() ? "" : "; ") + why;
              }
            }
            // The node's words: any amount in them is in base units.
            const std::string said = withBaseUnitsNote(whys);
            const std::string refusal =
                i18n::tr(refusals.size() == 1 ? "online.refused_one" : "online.refused_all", {{"why", said}});
            progress(then(said.ends_with('.') ? refusal : i18n::tr("common.sentence", {{"text", refusal}}),
                          i18n::tr("online.refused_word")),
                     false, true, Failure::Refused);
            return;
          }
          if (refused > 0) {
            sentStatus = i18n::tr("online.sent_some", {{"sent", std::to_string(refusals.size() - refused)},
                                                       {"count", std::to_string(refusals.size())}});
          } else if (before == refusals.size()) {
            sentStatus = i18n::tr("online.sent_before");
          }
        }
        const int64_t until = latestEnd(operation, nowSeconds());
        if (!verifier) {
          // No card (Review needs none): the node's word, said so. Its word of a batch partly refused ends here.
          if (std::any_of(refusals.begin(), refusals.end(), [](const std::string &w) { return !w.empty(); })) {
            progress(then(sentStatus, i18n::tr("online.no_card_partly")),
                     false, true);
            return;
          }
          progress(then(sentStatus, i18n::tr("online.waiting_block")), false, false);
          while (running() && nowSeconds() <= until + 60) {
            pause(running, 5);
            std::lock_guard lock(mutex_);
            if (!linkLocked().empty()) {
              continue;
            }
            if (auto in = link_.included(operation); in && in.value()) {
              progress(i18n::tr("online.in_block_unchecked"), true, false);
              return;
            }
          }
          if (running()) {
            progress(i18n::tr("online.deadline_passed"), false, true);
          }
          return;
        }
        std::string unchecked; // why the last check could not be made
        if (operation.kind == op::Kind::Recovery) {
          // Found on the proven chain itself: its admin set pending or applied. Not there once the proven tip's own
          // slot is past the window's end: it did not land.
          progress(then(sentStatus, i18n::tr("online.waiting_chain")), false, false);
          while (running() && nowSeconds() <= until + kSubmitPatienceSeconds) {
            pause(running, 5);
            std::lock_guard lock(mutex_);
            if (std::string down = linkLocked(); !down.empty()) {
              unchecked = down;
              continue;
            }
            auto chain = verifier->chain(link_);
            auto on = chain ? net::recoveryOnChain(chain.value(), operation) : pp::Roe<bool>(chain.error());
            if (!on) {
              unchecked = on.error().message;
              continue;
            }
            unchecked.clear();
            if (on.value()) {
              progress(i18n::tr("online.on_chain"), true, false);
              return;
            }
            if (auto window = net::recordWindow(operation.record)) {
              auto end = net::slotAt(chain.value().meta.config, window.value().second);
              if (end && chain.value().tipSlot > end.value()) {
                progress(i18n::tr("online.not_on_chain"), false, true, Failure::DidNotLand);
                return;
              }
            }
          }
          if (running()) {
            progress(notAllLanded(nullptr, unchecked), false, true);
          }
          return;
        }
        // Looked for in blocks checked back to the card's block 0: down from the signed tip, page by page, to before
        // its window opened, then up as the chain goes on, until every record is found or its window is past.
        std::optional<net::InclusionWatch> watch;
        progress(then(sentStatus, i18n::tr("online.looking")), false, false);
        bool walking = false; // pages down are read one after another, with no wait between
        size_t seen = 0;
        while (running() && nowSeconds() <= until + kSubmitPatienceSeconds) {
          if (!walking) {
            pause(running, 5);
          }
          walking = false;
          std::lock_guard lock(mutex_);
          if (std::string down = linkLocked(); !down.empty()) {
            unchecked = down; // the node may be back next time
            continue;
          }
          if (!watch) {
            auto started = verifier->watch(link_, operation);
            if (!started) {
              unchecked = started.error().message;
              continue;
            }
            watch = std::move(started.value());
            for (size_t i = 0; i < watch->items.size() && i < refusals.size(); ++i) {
              watch->items[i].refused = refusals[i];
            }
          }
          if (!watch->bottomReached()) {
            auto down = verifier->deepen(link_, *watch);
            if (!down) {
              unchecked = down.error().message;
              continue;
            }
            walking = !down.value();
            if (walking) {
              progress(then(sentStatus, i18n::tr("online.walking", {{"block", std::to_string(watch->bottom)}})), false,
                       false);
            }
          } else {
            auto up = verifier->advance(link_, *watch);
            if (!up) {
              unchecked = up.error().message;
              continue;
            }
            walking = !watch->bottomReached(); // the chain under the tip changed: walk down again
          }
          unchecked.clear();
          const bool tookAllFound = std::all_of(watch->items.begin(), watch->items.end(),
                                                [](const auto &i) { return i.block || !i.refused.empty(); });
          if (tookAllFound && !watch->found()) {
            break; // the ones the node took are in; the refused ones are reported as its word
          }
          if (watch->found()) {
            progress(i18n::tr("online.in_block_done"), true, false, Failure::Unknown, watch->items.front().block.value_or(0));
            return;
          }
          if (watch->complete()) {
            break;
          }
          if (!walking && watch->landed() != seen) {
            seen = watch->landed();
            progress(i18n::tr("online.so_far", {{"landed", std::to_string(seen)},
                                                {"count", std::to_string(watch->items.size())}}),
                     false, false);
          }
        }
        if (running()) {
          progress(notAllLanded(watch ? &*watch : nullptr, unchecked), false, true,
                   watch ? notAllLandedFailure(*watch) : Failure::Unknown);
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
