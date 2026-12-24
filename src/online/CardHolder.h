#pragma once
// Where an app keeps its network card: the anchor every read is checked from (net::Verifier). The wallet keeps it in
// its book, a role app with its node (Online).

#include "ledger/client/NetworkCard.h"
#include "common/Error.h"

#include <optional>

namespace apps::online {

class CardHolder {
public:
  virtual const std::optional<pp::ledger::NetworkCard> &networkCard() const = 0;
  /** Keep `card`: every read is checked from it from now on, and the node asked is its first. */
  virtual pp::Roe<void> pinCard(const pp::ledger::NetworkCard &card) = 0;

protected:
  ~CardHolder() = default;
};

} // namespace apps::online
