#pragma once
// What a role app adds to the shared screens: the node it talks to (its address kept in the vault),
// chain work off the UI thread one call at a time, and sending operations then following them into
// a block (Session::submit).

#include "net/ChainLink.h"
#include "net/WalletChain.h"
#include "online/CardHolder.h"
#include "ui/Session.h"
#include "ui/UiApp.h"

#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <string>

namespace apps::online {

class Online : public CardHolder {
public:
  Online(ui_host::UiApp &app, ui_host::Session &session);

  /** The vault file the node address is kept in. */
  static constexpr const char *kSettingsFile = "network.json";

  /** Read the network card and the node address from the vault (after it unlocks). */
  void load();
  const std::string &address() const { return address_; }
  pp::Roe<void> saveAddress(const std::string &address);
  /**
   * The network card every read is checked from: the wallet's (net::readNetworkCard), kept in the vault with the
   * address. None until set: a node's answers are then unchecked, and no operation is built.
   */
  const std::optional<pp::ledger::NetworkCard> &networkCard() const override { return card_; }
  /** Keep `card` with the node, and ask its first node from now on. */
  pp::Roe<void> pinCard(const pp::ledger::NetworkCard &card) override;
  /**
   * Check every read from `card`, kept elsewhere (the wallet's book): the status, Review's comparison and what is
   * submitted use it as a pinned card's, and network.json keeps the node only. None: unchecked again.
   */
  void useCard(const std::optional<pp::ledger::NetworkCard> &card);
  /** A role app takes nodes besides its card's: kept with the card, dropped when another card is pinned. */
  bool addsNodes() const override { return true; }
  std::vector<std::string> addedNodes() const override { return added_; }
  pp::Roe<void> addNode(const std::string &address, const pp::ledger::NetworkCard &checkedAgainst) override;
  ui_host::Session &session() const { return session_; }
  /** Checked reads from the card's block 0; null while no card is set. */
  std::shared_ptr<net::Verifier> verifier() const { return verifier_; }

  /**
   * Run `work` with the link to the node (linked first when needed) off the UI thread; `done` gets
   * its error ("" when none) on the UI thread.
   */
  void withChain(std::function<std::string(net::ChainLink &)> work, std::function<void(const std::string &)> done);

  /**
   * Session::submit: send, then look for it in blocks checked back to the card's block 0 (Verifier::watch, deepen,
   * advance) until every record is found or its window is past; a batch's last line says which landed.
   */
  void submit(const pp::ledger::operation::Operation &operation,
              std::function<void(const ui_host::Session::SubmitProgress &)> report);

  /** Session::compare: a config update or certificate against the chain now. */
  void compare(const pp::ledger::operation::Operation &operation,
               std::function<void(std::vector<std::pair<std::string, std::string>>)> done);

  /** Called on the UI thread with a short status for the bar ("pp-mainnet", "No node set", …). */
  std::function<void(const std::string &)> onStatus;

private:
  /** Link to the address set, if not linked to it yet; "" or the error. Holds `mutex_`. */
  std::string linkLocked();
  /** network.json: the card, the nodes added besides its own, and the node asked. */
  pp::Roe<void> saveSettings(const std::optional<pp::ledger::NetworkCard> &card, const std::vector<std::string> &added,
                             const std::string &address);

  ui_host::UiApp &app_;
  ui_host::Session &session_;
  std::mutex mutex_;
  net::ChainLink link_;
  std::string address_;
  std::optional<pp::ledger::NetworkCard> card_;
  std::vector<std::string> added_;
  /** Whether card_ is this app's own (kept in network.json), not one handed over by useCard. */
  bool ownsCard_{true};
  std::shared_ptr<net::Verifier> verifier_;
};

/** The refusal every role-app read gives while no network card is set. */
inline constexpr const char *kNoCard =
    "No network card is set, so a node's answers cannot be checked: pin the network's card under Network";
/** What a screen reads of the chain, proven from the card (net::Verifier::chain); none without a card. */
pp::Roe<net::ChainInfo> provenChain(net::ChainLink &link, const std::shared_ptr<net::Verifier> &verifier);
/** Account `id`'s state, proven (net::Verifier::state); none without a card. */
pp::Roe<pp::ledger::UserAccount> provenAccount(net::ChainLink &link, const std::shared_ptr<net::Verifier> &verifier,
                                               uint64_t id);
/** Whether account `id` exists, proven (net::Verifier::exists); none without a card. */
pp::Roe<bool> provenExists(net::ChainLink &link, const std::shared_ptr<net::Verifier> &verifier, uint64_t id);

} // namespace apps::online
