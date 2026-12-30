#pragma once
// The Network page of an app that reads a network card (assets/views/network_card.rml): what it shows, and what it
// asks the screen to do. An app makes nothing until a card is pinned.

#include <ui/data/DataModelHandle.h>

#include <string>
#include <vector>

namespace apps::views {

/** The data model the page binds (its data-model attribute) and the view file. */
inline constexpr const char *kNetworkModel = "wnet";
inline constexpr const char *kNetworkViewFile = "network_card.rml";

/** How a node's last check came out; the row's colour follows it, its words say it. */
enum class NodeTone {
  NotAsked, ///< not checked since the page was filled
  Checked,  ///< its answer checks back to block 0: authentic, which is not "final"
  Behind,   ///< its answer checks, but its tip is well under the others'
  NoAnswer, ///< nothing to check: it could not be reached, or the request failed
  Failed,   ///< it answered, and the answer does not check
};

struct NodeRow {
  std::string address;
  std::string state; ///< the words under the address
  NodeTone tone{NodeTone::NotAsked};
  bool current{false}; ///< the node the app asks
  bool added{false};   ///< typed by the person (NetworkActions::addNode), not on the card
  std::string latency; ///< round trip to the node, as read; empty when not measured

  /** The tone as the view's class suffix (tone-<name>); non-const for the data model's getter. */
  std::string toneName();
};

struct NetworkView {
  bool pinned{false};
  std::string network;
  std::string genesis; ///< block 0's hash, written for people
  std::vector<NodeRow> nodes;
  /** The network's slot parameters from the config its nodes' tips were checked against; empty until a node checks. */
  std::string slotDuration;
  std::string slotsPerEpoch;
  std::string epochLength; ///< "5 s x 720 = 3600 s"
  // What the person types to pin a network by hand (written back by the view).
  std::string typedNetwork;
  std::string typedGenesis;
  std::string typedNodes;
  /** The page offers a node besides the card's (NetworkActions::addNode). */
  bool addsNodes{false};
  /** A node the person types besides the card's (written back by the view). */
  std::string typedAddress;
  std::string error;
  std::string notice;
  bool busy{false};
};

/** What the page asks for. The screen answers; the view never sees ledger or network types. */
class NetworkActions {
public:
  /** Choose a network card file and pin it. */
  virtual void importCard() = 0;
  /** Pin the typed network (NetworkView's typed fields). */
  virtual void pinTyped() = 0;
  /** Ask each node and check its answer. */
  virtual void check() = 0;
  /** Ask this node from now on: an address from NetworkView::nodes, as the person saw it. */
  virtual void use(const std::string &address) = 0;
  /** Copy the network's id. */
  virtual void copyId() = 0;
  /** Add NetworkView::typedAddress as a node, checked against the card's block 0 like the card's own; it then
      shows in NetworkView::nodes. Asked only when NetworkView::addsNodes. Its error goes to NetworkView::error, as
      use()'s does. */
  virtual void addNode() = 0;

protected:
  ~NetworkActions() = default;
};

/** Binds `view` and `actions` to the page's model; both must outlive it. */
void bindNetworkView(ui::DataModelConstructor &model, NetworkView &view, NetworkActions &actions);

} // namespace apps::views
