#include "views/NetworkView.h"

#include <ui/base/Variant.h>

namespace apps::views {

std::string NodeRow::toneName() {
  switch (tone) {
  case NodeTone::NotAsked:
    return "not-asked";
  case NodeTone::Checked:
    return "checked";
  case NodeTone::Behind:
    return "behind";
  case NodeTone::NoAnswer:
    return "no-answer";
  case NodeTone::Failed:
    return "failed";
  }
  return "not-asked";
}

void bindNetworkView(ui::DataModelConstructor &model, NetworkView &view, NetworkActions &actions) {
  if (auto row = model.RegisterStruct<NodeRow>()) {
    row.RegisterMember("address", &NodeRow::address);
    row.RegisterMember("state", &NodeRow::state);
    row.RegisterMember("latency", &NodeRow::latency);
    row.RegisterMember("tone", &NodeRow::toneName);
    row.RegisterMember("current", &NodeRow::current);
    row.RegisterMember("added", &NodeRow::added);
  }
  model.RegisterArray<std::vector<NodeRow>>();
  model.Bind("pinned", &view.pinned);
  model.Bind("network", &view.network);
  model.Bind("genesis", &view.genesis);
  model.Bind("nodes", &view.nodes);
  model.Bind("slot_duration", &view.slotDuration);
  model.Bind("slots_per_epoch", &view.slotsPerEpoch);
  model.Bind("epoch_length", &view.epochLength);
  model.Bind("typed_network", &view.typedNetwork);
  model.Bind("typed_genesis", &view.typedGenesis);
  model.Bind("typed_nodes", &view.typedNodes);
  model.Bind("adds_nodes", &view.addsNodes);
  model.Bind("typed_address", &view.typedAddress);
  model.Bind("error", &view.error);
  model.Bind("notice", &view.notice);
  model.Bind("busy", &view.busy);
  // An action the view calls with no argument.
  const auto plain = [&actions](void (NetworkActions::*action)()) {
    return [&actions, action](ui::DataModelHandle, ui::Event &, const ui::VariantList &) { (actions.*action)(); };
  };
  model.BindEventCallback("wnet_import", plain(&NetworkActions::importCard));
  model.BindEventCallback("wnet_pin", plain(&NetworkActions::pinTyped));
  model.BindEventCallback("wnet_check", plain(&NetworkActions::check));
  model.BindEventCallback("wnet_copy", plain(&NetworkActions::copyId));
  model.BindEventCallback("wnet_add_node", plain(&NetworkActions::addNode));
  model.BindEventCallback("wnet_use", [&actions](ui::DataModelHandle, ui::Event &, const ui::VariantList &args) {
    if (!args.empty()) {
      actions.use(args[0].Get<ui::String>());
    }
  });
}

} // namespace apps::views
