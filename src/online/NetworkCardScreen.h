#pragma once
// The Network page every app shares (views/NetworkView): the network card every read is checked from — imported or
// typed, kept by the app (CardHolder) — its nodes asked and checked back to block 0, and the node the app asks.

#include "net/WalletChain.h"
#include "online/CardHolder.h"
#include "online/Online.h"
#include "ui/Screen.h"
#include "views/NetworkView.h"

#include <optional>
#include <string>

namespace apps::online {

class NetworkCardScreen : public ui_host::Screen, private views::NetworkActions {
public:
  NetworkCardScreen(Online &online, CardHolder &holder) : online_(online), holder_(holder) {}
  void willShow() override;
  std::string acceptDroppedFiles(const std::vector<std::string> &paths) override;

protected:
  std::string modelName() const override { return views::kNetworkModel; }
  std::string viewName() const override { return views::kNetworkViewFile; }
  void bind(ui::DataModelConstructor &model) override;

private:
  // views::NetworkActions
  void importCard() override;
  void pinTyped() override;
  void check() override;
  void use(const std::string &address) override;
  /** Copy the pinned card's network id, exactly. */
  void copyId() override;
  /** Add the typed node once it verifies back to the card's block 0 (CardHolder::addNode); offered when the holder
      takes nodes besides the card's. */
  void addNode() override;

  /** The card's nodes and those added besides them: every node this page asks and checks. */
  std::vector<std::string> nodesToAsk(const pp::ledger::NetworkCard &card) const;
  void pin(const pp::ledger::NetworkCard &card, bool typed); // typed: pinned as typed, not from a card file
  void importCardFile(const std::string &path);
  void say(const std::string &error, const std::string &notice = "");

  Online &online_;
  CardHolder &holder_;
  views::NetworkView view_;
};

/** "12 s ago", "5 min ago", … on this computer's clock. */
std::string ago(int64_t timestamp);
/** A verified tip for people: its block, the beacon generation, its age, and whether it is fresh. */
std::string tipText(const net::VerifiedTip &tip);

} // namespace apps::online
