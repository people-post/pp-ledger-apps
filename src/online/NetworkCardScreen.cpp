#include "online/NetworkCardScreen.h"

#include "core/Amounts.h"
#include "core/AtomicFile.h"
#include "ledger/common/Utilities.h"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <memory>
#include <sstream>

namespace apps::online {

namespace {

const std::vector<ui_host::FileFilter> kCards = {{"Network cards", "json"}};

std::string trimmed(const std::string &text) {
  const auto first = text.find_first_not_of(" \t\r\n");
  return first == std::string::npos ? "" : text.substr(first, text.find_last_not_of(" \t\r\n") - first + 1);
}

int64_t now() {
  return std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count();
}

} // namespace

std::string ago(int64_t timestamp) {
  const int64_t seconds = std::max<int64_t>(0, now() - timestamp);
  if (seconds < 120) {
    return std::to_string(seconds) + " s ago";
  }
  if (seconds < 7200) {
    return std::to_string(seconds / 60) + " min ago";
  }
  if (seconds < 172800) {
    return std::to_string(seconds / 3600) + " h ago";
  }
  return std::to_string(seconds / 86400) + " days ago";
}
std::string tipText(const net::VerifiedTip &tip) {
  return "block " + formatAmount(tip.height) + ", signed by the beacon (generation " + std::to_string(tip.generation) +
         "), " + ago(tip.timestamp) +
         (!tip.fresh && net::clockBehind(tip.timestamp, now())
              ? " — AHEAD of this computer's clock: this computer's clock is behind the chain's; set the clock"
          : !tip.fresh ? " — OLDER than this chain allows: this node is behind, or this computer's clock is wrong; "
                         "choose another node"
          : tip.freshForSeconds == 0 ? " (this chain sets no heartbeat: the tip's age says nothing)"
                                     : "");
}

void NetworkCardScreen::bind(ui::DataModelConstructor &model) { views::bindNetworkView(model, view_, *this); }

void NetworkCardScreen::say(const std::string &error, const std::string &notice) {
  view_.error = error;
  view_.notice = notice;
  refresh();
}

void NetworkCardScreen::willShow() {
  const auto &card = holder_.networkCard();
  view_.pinned = card.has_value();
  view_.nodes.clear();
  if (!card) {
    view_.network.clear();
    view_.genesis.clear();
    say("", "Pin your network: import the network card its operators publish, or type it. Check block 0's hash "
            "against a second source you trust — everything shown and made here is checked back to it. Until "
            "a card is set, nothing is made: a node's answers cannot be checked.");
    return;
  }
  view_.network = card->networkId;
  view_.genesis = wallet::hashForPeople(card->genesisHash);
  for (const auto &node : card->nodes) {
    view_.nodes.push_back({node, "not asked yet", views::NodeTone::NotAsked, node == online_.address()});
  }
  say("");
}

void NetworkCardScreen::pin(const pp::ledger::NetworkCard &card, const std::string &how) {
  if (auto pinned = holder_.pinCard(card); !pinned) {
    say(pinned.error().message + ".");
    return;
  }
  willShow();
  say("", "Pinned " + how + ". Block 0's hash: " + wallet::hashForPeople(card.genesisHash) +
              " — check it against a second source. Now check the nodes.");
}

void NetworkCardScreen::importCard() {
  app_->chooseFileToOpen(kCards, [this](std::optional<std::string> path) {
    if (!path) {
      return;
    }
    auto text = readFile(*path);
    auto card = text ? wallet::readNetworkCard(text.value()) : pp::Roe<pp::ledger::NetworkCard>(text.error());
    if (!card) {
      say(card.error().message + ".");
      return;
    }
    pin(card.value(), "from the card");
  });
}

void NetworkCardScreen::pinTyped() {
  pp::ledger::NetworkCard card;
  card.networkId = trimmed(view_.typedNetwork);
  std::string hex = trimmed(view_.typedGenesis);
  hex.erase(std::remove_if(hex.begin(), hex.end(), [](unsigned char c) { return std::isspace(c); }), hex.end());
  if (hex.rfind("0x", 0) == 0) {
    hex = hex.substr(2);
  }
  card.genesisHash = pp::ledger::utl::hexDecode(hex);
  std::istringstream nodes(view_.typedNodes);
  for (std::string node; std::getline(nodes, node, ',');) {
    if (!trimmed(node).empty()) {
      card.nodes.push_back(trimmed(node));
    }
  }
  if (card.networkId.empty() || card.genesisHash.size() != 32 || card.nodes.empty()) {
    say("Type the network's id, block 0's hash (64 hex digits) and at least one node's address.");
    return;
  }
  // The card's own checks, as a file would meet them (a node address starts with /ip4/ or /dns4/).
  auto checked = pp::ledger::NetworkCard::fromObject(card.toObject());
  if (!checked) {
    say(checked.error().message + ".");
    return;
  }
  pin(checked.value(), "as typed");
}

void NetworkCardScreen::check() {
  const auto &card = holder_.networkCard();
  if (!card || view_.busy) {
    return;
  }
  view_.busy = true;
  say("", "Asking each node, and checking what it says back to block 0…");
  auto views = std::make_shared<std::vector<net::NodeView>>();
  const pp::ledger::NetworkCard pinned = *card;
  app_->runInBackground([views, pinned] { *views = net::checkNodes(pinned); },
                        [this, views] {
                          view_.busy = false;
                          view_.nodes.clear();
                          size_t good = 0;
                          for (const auto &v : *views) {
                            std::string state;
                            views::NodeTone tone = views::NodeTone::NoAnswer;
                            switch (v.state) {
                            case net::NodeState::Verified:
                              ++good;
                              state = "verified: " + tipText(*v.tip);
                              tone = views::NodeTone::Checked;
                              break;
                            case net::NodeState::Behind:
                              ++good;
                              state = "verified: " + tipText(*v.tip) +
                                      (v.behindBy > 0 ? " — BEHIND the others by " + formatAmount(v.behindBy) + " blocks"
                                                      : "");
                              tone = views::NodeTone::Behind;
                              break;
                            case net::NodeState::NoAnswer:
                              state = "no answer: " + v.error;
                              tone = views::NodeTone::NoAnswer;
                              break;
                            case net::NodeState::Failed:
                              state = "its answer does not check: " + v.error;
                              tone = views::NodeTone::Failed;
                              break;
                            }
                            view_.nodes.push_back({v.address, state, tone, v.address == online_.address()});
                          }
                          say(good == 0 ? "No node's answer could be verified." : "",
                              std::to_string(good) + " of " + std::to_string(views->size()) +
                                  " nodes verified back to block 0.");
                        });
}

void NetworkCardScreen::copyId() {
  const auto &card = holder_.networkCard();
  if (!card) {
    return;
  }
  // The card's id exactly: the one a payment request names and the wallet compares.
  if (!app_->copyText(card->networkId)) {
    say("The system did not take the copy. The network id is " + card->networkId + ".");
    return;
  }
  say("", "Copied network id " + card->networkId + ".");
}

void NetworkCardScreen::use(const std::string &address) {
  // By address, not by row: a check that finished since the click may have rebuilt the rows. An address the pinned
  // card no longer names is ignored.
  const auto &card = holder_.networkCard();
  if (!card || std::find(card->nodes.begin(), card->nodes.end(), address) == card->nodes.end()) {
    return;
  }
  if (auto saved = online_.saveAddress(address); !saved) {
    say(saved.error().message);
    return;
  }
  for (auto &node : view_.nodes) {
    node.current = node.address == address;
  }
  say("", "Asked from now on: this node.");
}

} // namespace apps::online
