#include "online/NetworkCardScreen.h"

#include "core/Amounts.h"
#include "core/AtomicFile.h"
#include "core/Localization.h"
#include "ledger/common/Utilities.h"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <memory>
#include <sstream>

namespace apps::online {

namespace {

std::vector<ui_host::FileFilter> networkCardFiles() { return {{i18n::tr("files.network_cards"), "json"}}; }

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
    row.state = i18n::tr("network.node.verified", {{"tip", tipText(*v.tip)}});
    row.tone = views::NodeTone::Checked;
    break;
  case net::NodeState::Behind:
    row.state = v.behindBy > 0 ? i18n::tr("network.node.behind",
                                          {{"tip", tipText(*v.tip)}, {"blocks", formatNumber(v.behindBy)}})
                               : i18n::tr("network.node.verified", {{"tip", tipText(*v.tip)}});
    row.tone = views::NodeTone::Behind;
    break;
  case net::NodeState::NoAnswer:
    row.state = i18n::tr("network.node.no_answer", {{"error", v.error}});
    row.tone = views::NodeTone::NoAnswer;
    break;
  case net::NodeState::Failed:
    row.state = i18n::tr("network.node.failed", {{"error", v.error}});
    row.tone = views::NodeTone::Failed;
    break;
  }
  return row;
}

} // namespace

std::string ago(int64_t timestamp) { return i18n::tr("common.ago", {{"span", net::spanText(now() - timestamp)}}); }
std::string tipText(const net::VerifiedTip &tip) {
  const std::string text = i18n::tr("network.tip", {{"height", plainNumber(tip.height)},
                                                    {"generation", std::to_string(tip.generation)},
                                                    {"ago", ago(tip.timestamp)}});
  const char *more = !tip.fresh && net::clockBehind(tip.timestamp, now()) ? "network.tip.ahead"
                     : !tip.fresh                                         ? "network.tip.older"
                     : tip.freshForSeconds == 0                           ? "network.tip.no_heartbeat"
                                                                          : nullptr;
  return more ? i18n::tr(more, {{"tip", text}}) : text;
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
    view_.nodes.push_back(
        {node, i18n::tr("network.node.not_asked"), views::NodeTone::NotAsked, node == online_.address(), added});
  }
  say("");
}

void NetworkCardScreen::pin(const pp::ledger::NetworkCard &card, bool typed) {
  if (auto pinned = holder_.pinCard(card); !pinned) {
    say(i18n::tr("common.sentence", {{"text", pinned.error().message}}));
    return;
  }
  willShow();
  say("", i18n::tr(typed ? "network.pinned_typed" : "network.pinned_card",
                   {{"hash", wallet::hashForPeople(card.genesisHash)}}));
}

void NetworkCardScreen::importCard() {
  app_->chooseFileToOpen(networkCardFiles(), [this](std::optional<std::string> path) {
    if (path) {
      importCardFile(*path);
    }
  });
}

void NetworkCardScreen::importCardFile(const std::string &path) {
  if (view_.busy) {
    say(i18n::tr("network.wait_check"));
    return;
  }
  auto text = readFile(path);
  auto card = text ? wallet::readNetworkCard(text.value()) : pp::Roe<pp::ledger::NetworkCard>(text.error());
  if (!card) {
    say(i18n::tr("common.sentence", {{"text", card.error().message}}));
    return;
  }
  pin(card.value(), false);
}

std::string NetworkCardScreen::acceptDroppedFiles(const std::vector<std::string> &paths) {
  if (paths.size() != 1) {
    return i18n::tr("network.drop_one");
  }
  if (!ui_host::matchesFilters(paths.front(), networkCardFiles())) {
    return i18n::tr("network.drop_card");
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
    say(i18n::tr("network.type_all"));
    return;
  }
  // The card's own checks, as a file would meet them (a node address starts with /ip4/ or /dns4/).
  auto checked = pp::ledger::NetworkCard::fromObject(card.toObject());
  if (!checked) {
    say(i18n::tr("common.sentence", {{"text", checked.error().message}}));
    return;
  }
  pin(checked.value(), true);
}

void NetworkCardScreen::check() {
  const auto &card = holder_.networkCard();
  if (!card || view_.busy) {
    return;
  }
  view_.busy = true;
  say("", i18n::tr("network.asking_all"));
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
                              view_.slotDuration = i18n::tr("common.span.s", {{"n", std::to_string(v.tip->slotDuration)}});
                              view_.slotsPerEpoch = formatNumber(v.tip->slotsPerEpoch);
                              view_.epochLength = net::epochLengthText(v.tip->slotDuration, v.tip->slotsPerEpoch);
                            }
                            good += v.state == net::NodeState::Verified || v.state == net::NodeState::Behind ? 1 : 0;
                            const bool added =
                                std::find(onCard.begin(), onCard.end(), v.address) == onCard.end();
                            view_.nodes.push_back(rowOf(v, v.address == online_.address(), added));
                          }
                          say(good == 0 ? i18n::tr("network.none_verified") : "",
                              i18n::tr("network.verified_count",
                                       {{"good", std::to_string(good)}, {"count", std::to_string(views->size())}}));
                        });
}

void NetworkCardScreen::copyId() {
  const auto &card = holder_.networkCard();
  if (!card) {
    return;
  }
  // The card's id exactly: the one a payment request names and the wallet compares.
  if (!app_->copyText(card->networkId)) {
    say(i18n::tr("network.copy_failed", {{"id", card->networkId}}));
    return;
  }
  say("", i18n::tr("network.copied", {{"id", card->networkId}}));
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
  say("", i18n::tr("network.asked_now"));
}

void NetworkCardScreen::addNode() {
  const auto &card = holder_.networkCard();
  if (!card || view_.busy || !holder_.addsNodes()) {
    return;
  }
  const std::string address = trimmed(view_.typedAddress);
  if (address.empty()) {
    say(i18n::tr("network.type_address"));
    return;
  }
  // The node alone, with the card's network and block 0: the card's own checks of an address, then its answers.
  pp::ledger::NetworkCard alone = *card;
  alone.nodes = {address};
  if (auto checked = pp::ledger::NetworkCard::fromObject(alone.toObject()); !checked) {
    say(i18n::tr("common.sentence", {{"text", checked.error().message}}));
    return;
  }
  view_.busy = true;
  say("", i18n::tr("network.asking_one", {{"address", address}}));
  auto views = std::make_shared<std::vector<net::NodeView>>();
  app_->runInBackground([views, alone] { *views = net::checkNodes(alone); },
                        [this, views, address, alone] {
                          view_.busy = false;
                          if (views->empty()) {
                            say(i18n::tr("network.add.not_asked"));
                            return;
                          }
                          const net::NodeView &v = views->front();
                          if (v.state == net::NodeState::NoAnswer) {
                            say(i18n::tr("network.add.no_answer", {{"error", v.error}}));
                            return;
                          }
                          if (v.state == net::NodeState::Failed) {
                            say(i18n::tr("network.add.failed", {{"error", v.error}}));
                            return;
                          }
                          if (auto kept = holder_.addNode(address, alone); !kept) {
                            say(i18n::tr("common.sentence", {{"text", kept.error().message}}));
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
                          say("", i18n::tr("network.add.added"));
                        });
}

} // namespace apps::online
