#pragma once
// The wallet's Network page (assets/views/wallet_network.rml): what it shows, and what it asks the screen to do.

#include <ui/data/DataModelHandle.h>

#include <string>
#include <vector>

namespace apps::views {

/** The data model the page binds (its data-model attribute) and the view file. */
inline constexpr const char *kNetworkModel = "wnet";
inline constexpr const char *kNetworkViewFile = "wallet_network.rml";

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
  bool current{false}; ///< the node the wallet asks

  /** The tone as the view's class suffix (tone-<name>); non-const for the data model's getter. */
  std::string toneName();
};

struct NetworkView {
  bool pinned{false};
  std::string network;
  std::string genesis; ///< block 0's hash, written for people
  std::vector<NodeRow> nodes;
  // What the person types to pin a network by hand (written back by the view).
  std::string typedNetwork;
  std::string typedGenesis;
  std::string typedNodes;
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

protected:
  ~NetworkActions() = default;
};

/** Binds `view` and `actions` to the page's model; both must outlive it. */
void bindNetworkView(ui::DataModelConstructor &model, NetworkView &view, NetworkActions &actions);

} // namespace apps::views
