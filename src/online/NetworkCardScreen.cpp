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

/** A node's row as its check came out. */
views::NodeRow rowOf(const net::NodeView &v, bool current, bool added) {
  views::NodeRow row{v.address, "", views::NodeTone::NoAnswer, current, added};
  switch (v.state) {
  case net::NodeState::Verified:
    row.state = "verified: " + tipText(*v.tip);
    row.tone = views::NodeTone::Checked;
    break;
  case net::NodeState::Behind:
    row.state = "verified: " + tipText(*v.tip) +
                (v.behindBy > 0 ? " — BEHIND the others by " + formatAmount(v.behindBy) + " blocks" : "");
    row.tone = views::NodeTone::Behind;
    break;
  case net::NodeState::NoAnswer:
    row.state = "no answer: " + v.error;
    row.tone = views::NodeTone::NoAnswer;
    break;
  case net::NodeState::Failed:
    row.state = "its answer does not check: " + v.error;
    row.tone = views::NodeTone::Failed;
    break;
  }
  return row;
}

} // namespace

std::string ago(int64_t timestamp) { return net::spanText(now() - timestamp) + " ago"; }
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

std::vector<std::string> NetworkCardScreen::nodesToAsk(const pp::ledger::NetworkCard &card) const {
  std::vector<std::string> nodes = card.nodes;
  for (const auto &node : holder_.addedNodes()) {
    if (std::find(nodes.begin(), nodes.end(), node) == nodes.end()) {
      nodes.push_back(node);
    }
  }
  return nodes;
}

void NetworkCardScreen::willShow() {
  const auto &card = holder_.networkCard();
  view_.pinned = card.has_value();
  view_.addsNodes = holder_.addsNodes();
  view_.nodes.clear();
  view_.slotDuration.clear();
  view_.slotsPerEpoch.clear();
  view_.epochLength.clear();
  if (!card) {
    view_.network.clear();
    view_.genesis.clear();
    say(""); // the page itself says what to do, and that nothing is made until a card is pinned
    return;
  }
  view_.network = card->networkId;
  view_.genesis = wallet::hashForPeople(card->genesisHash);
  for (const auto &node : nodesToAsk(*card)) {
    const bool added = std::find(card->nodes.begin(), card->nodes.end(), node) == card->nodes.end();
    view_.nodes.push_back({node, "not asked yet", views::NodeTone::NotAsked, node == online_.address(), added});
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
    if (path) {
      importCardFile(*path);
    }
  });
}

void NetworkCardScreen::importCardFile(const std::string &path) {
  if (view_.busy) {
    say("Wait for the check of the nodes to finish.");
    return;
  }
  auto text = readFile(path);
  auto card = text ? wallet::readNetworkCard(text.value()) : pp::Roe<pp::ledger::NetworkCard>(text.error());
  if (!card) {
    say(card.error().message + ".");
    return;
  }
  pin(card.value(), "from the card");
}

std::string NetworkCardScreen::acceptDroppedFiles(const std::vector<std::string> &paths) {
  if (paths.size() != 1) {
    return "Drop one network card.";
  }
  if (!ui_host::matchesFilters(paths.front(), kCards)) {
    return "Drop a network card (.json).";
  }
  importCardFile(paths.front());
  return "";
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
  pp::ledger::NetworkCard pinned = *card;
  pinned.nodes = nodesToAsk(*card);
  app_->runInBackground([views, pinned] { *views = net::checkNodes(pinned); },
                        [this, views, onCard = card->nodes, genesis = card->genesisHash] {
                          view_.busy = false;
                          if (const auto &now = holder_.networkCard(); !now || now->genesisHash != genesis) {
                            return; // another card was pinned meanwhile: these rows are of the old network
                          }
                          view_.nodes.clear();
                          size_t good = 0;
                          for (const auto &v : *views) {
                            if (v.tip && v.tip->slotDuration != 0 && v.tip->slotsPerEpoch != 0) {
                              view_.slotDuration = std::to_string(v.tip->slotDuration) + " s";
                              view_.slotsPerEpoch = formatAmount(v.tip->slotsPerEpoch);
                              view_.epochLength = net::epochLengthText(v.tip->slotDuration, v.tip->slotsPerEpoch);
                            }
                            good += v.state == net::NodeState::Verified || v.state == net::NodeState::Behind ? 1 : 0;
                            const bool added =
                                std::find(onCard.begin(), onCard.end(), v.address) == onCard.end();
                            view_.nodes.push_back(rowOf(v, v.address == online_.address(), added));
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
  // By address, not by row: a check that finished since the click may have rebuilt the rows. An address neither the
  // pinned card nor the nodes added besides it name is ignored.
  const auto &card = holder_.networkCard();
  if (!card) {
    return;
  }
  const auto nodes = nodesToAsk(*card);
  if (std::find(nodes.begin(), nodes.end(), address) == nodes.end()) {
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

void NetworkCardScreen::addNode() {
  const auto &card = holder_.networkCard();
  if (!card || view_.busy || !holder_.addsNodes()) {
    return;
  }
  const std::string address = trimmed(view_.typedAddress);
  if (address.empty()) {
    say("Type the node's address: it starts with /ip4/ or /dns4/ and ends with /p2p/ and a long id.");
    return;
  }
  // The node alone, with the card's network and block 0: the card's own checks of an address, then its answers.
  pp::ledger::NetworkCard alone = *card;
  alone.nodes = {address};
  if (auto checked = pp::ledger::NetworkCard::fromObject(alone.toObject()); !checked) {
    say(checked.error().message + ".");
    return;
  }
  view_.busy = true;
  say("", "Asking " + address + ", and checking what it says back to block 0…");
  auto views = std::make_shared<std::vector<net::NodeView>>();
  app_->runInBackground([views, alone] { *views = net::checkNodes(alone); },
                        [this, views, address, alone] {
                          view_.busy = false;
                          if (views->empty()) {
                            say("The node was not asked. It is not added.");
                            return;
                          }
                          const net::NodeView &v = views->front();
                          if (v.state == net::NodeState::NoAnswer) {
                            say("No answer from it: " + v.error + ". It is not added.");
                            return;
                          }
                          if (v.state == net::NodeState::Failed) {
                            say("Its answer does not check against this card's block 0: " + v.error +
                                ". It is not added.");
                            return;
                          }
                          if (auto kept = holder_.addNode(address, alone); !kept) {
                            say(kept.error().message + ".");
                            return;
                          }
                          view_.typedAddress.clear();
                          // The rows as they are (the card's nodes keep their last check), and this one's.
                          auto row = std::find_if(view_.nodes.begin(), view_.nodes.end(),
                                                  [&](const views::NodeRow &r) { return r.address == address; });
                          if (row != view_.nodes.end()) {
                            *row = rowOf(v, row->current, row->added);
                          } else {
                            view_.nodes.push_back(rowOf(v, address == online_.address(), true));
                          }
                          say("", "Added: it verifies back to block 0. Choose Ask this one to read through it.");
                        });
}

} // namespace apps::online
