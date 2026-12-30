#include "views/AccountView.h"

namespace apps::views {

void bindAccountView(ui::DataModelConstructor &model, AccountView &view, AccountActions &actions) {
  registerAccountParts(model);
  model.Bind("number", &view.number);
  model.Bind("name", &view.name);
  model.Bind("domain", &view.domain);
  model.Bind("balance", &view.balance);
  model.Bind("tokens", &view.tokens);
  model.BindFunc("badge", [&view](ui::Variant &out) { out = proofBadgeName(view.badge); });
  model.Bind("proof_line", &view.proofLine);
  model.Bind("how_proven", &view.howProven);
  model.Bind("keys_line", &view.keysLine);
  model.Bind("renewal_line", &view.renewalLine);
  model.Bind("recovery_line", &view.recoveryLine);
  model.Bind("alert", &view.alert);
  model.Bind("notes", &view.notes);
  model.Bind("watching", &view.watching);
  model.Bind("can_send", &view.canSend);
  model.Bind("can_receive", &view.canReceive);
  model.Bind("can_open_for", &view.canOpenFor);
  model.Bind("can_evacuate", &view.canEvacuate);
  model.Bind("can_recover", &view.canRecover);
  model.Bind("error", &view.error);
  model.Bind("notice", &view.notice);
  model.Bind("busy", &view.busy);
  // An action the view calls with no argument.
  const auto plain = [&actions](void (AccountActions::*action)()) {
    return [&actions, action](ui::DataModelHandle, ui::Event &, const ui::VariantList &) { (actions.*action)(); };
  };
  model.BindEventCallback("account_back", plain(&AccountActions::back));
  model.BindEventCallback("account_read_again", plain(&AccountActions::readAgain));
  model.BindEventCallback("account_send", plain(&AccountActions::send));
  model.BindEventCallback("account_receive", plain(&AccountActions::receive));
  model.BindEventCallback("account_open_for", plain(&AccountActions::openFor));
  model.BindEventCallback("account_evacuate", plain(&AccountActions::evacuate));
  model.BindEventCallback("account_recovery", plain(&AccountActions::recovery));
  model.BindEventCallback("account_remove", plain(&AccountActions::remove));
  model.BindEventCallback("account_copy", plain(&AccountActions::copyNumber));
}

} // namespace apps::views
