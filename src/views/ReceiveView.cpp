#include "views/ReceiveView.h"

namespace apps::views {

void bindReceiveView(ui::DataModelConstructor &model, ReceiveView &view, ReceiveActions &actions) {
  if (auto choice = model.RegisterStruct<ReceiveChoice>()) {
    choice.RegisterMember("number", &ReceiveChoice::number);
    choice.RegisterMember("name", &ReceiveChoice::name);
  }
  model.RegisterArray<std::vector<ReceiveChoice>>();
  model.Bind("number", &view.number);
  model.Bind("name", &view.name);
  model.Bind("domain", &view.domain);
  model.Bind("proof_line", &view.proofLine);
  model.Bind("choices", &view.choices);
  model.Bind("watching", &view.watching);
  model.Bind("arrived", &view.arrived);
  model.Bind("error", &view.error);
  // An action the view calls with no argument.
  const auto plain = [&actions](void (ReceiveActions::*action)()) {
    return [&actions, action](ui::DataModelHandle, ui::Event &, const ui::VariantList &) { (actions.*action)(); };
  };
  model.BindEventCallback("receive_back", plain(&ReceiveActions::back));
  model.BindEventCallback("receive_copy", plain(&ReceiveActions::copyNumber));
  model.BindEventCallback("receive_watch", plain(&ReceiveActions::watch));
  model.BindEventCallback("receive_stop", plain(&ReceiveActions::stopWatching));
  model.BindEventCallback("receive_pick",
                          withString([&actions](const std::string &number) { actions.pick(number); }));
}

} // namespace apps::views
