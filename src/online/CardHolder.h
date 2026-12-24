#pragma once
// Where an app keeps its network card: the anchor every read is checked from (net::Verifier). The wallet keeps it in
// its book, a role app with its node (Online).

#include "ledger/client/NetworkCard.h"
#include "common/Error.h"

#include <optional>
#include <string>
#include <vector>

namespace apps::online {

class CardHolder {
public:
  virtual const std::optional<pp::ledger::NetworkCard> &networkCard() const = 0;
  /** Keep `card`: every read is checked from it from now on, and the node asked is its first. */
  virtual pp::Roe<void> pinCard(const pp::ledger::NetworkCard &card) = 0;
  /** Whether the person may add a node besides the card's (addNode). */
  virtual bool addsNodes() const { return false; }
  /** The nodes added besides the card's, for the card pinned: asked and checked as its own are. */
  virtual std::vector<std::string> addedNodes() const { return {}; }
  /**
   * Keep `address` besides the card's nodes. `checkedAgainst` is the card the caller checked it against (its network
   * and block 0): refused unless that is still the card pinned.
   */
  virtual pp::Roe<void> addNode(const std::string &address, const pp::ledger::NetworkCard &checkedAgainst) {
    (void)checkedAgainst;
    return pp::Error("This app asks only its card's nodes: " + address + " is not added");
  }

protected:
  ~CardHolder() = default;
};

} // namespace apps::online
