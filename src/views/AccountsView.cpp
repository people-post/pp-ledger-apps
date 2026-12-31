#include "views/AccountsView.h"

namespace apps::views {

void bindAccountsView(ui::DataModelConstructor &model, AccountsView &view, AccountsActions &actions) {
  registerAccountParts(model);
  if (auto row = model.RegisterStruct<AccountRow>()) {
    row.RegisterMember("number", &AccountRow::number);
    row.RegisterMember("name", &AccountRow::name);
    row.RegisterMember("initial", &AccountRow::initial);
    row.RegisterMember("domain", &AccountRow::domain);
    row.RegisterMember("keys_line", &AccountRow::keysLine);
    row.RegisterMember("balance", &AccountRow::balance);
    row.RegisterMember("extra", &AccountRow::extra);
    row.RegisterMember("badge", &AccountRow::badgeName);
    row.RegisterMember("badge_text", &AccountRow::badgeText);
    row.RegisterMember("alert", &AccountRow::alert);
    row.RegisterMember("retry_line", &AccountRow::retryLine);
  }
  model.RegisterArray<std::vector<AccountRow>>();
  if (auto check = model.RegisterStruct<AccountCheck>()) {
    check.RegisterMember("name", &AccountCheck::name);
    check.RegisterMember("lines", &AccountCheck::lines);
  }
  if (auto tip = model.RegisterStruct<TipFacts>()) {
    tip.RegisterMember("block", &TipFacts::block);
    tip.RegisterMember("age", &TipFacts::age);
    tip.RegisterMember("proof", &TipFacts::proof);
    tip.RegisterMember("note", &TipFacts::note);
    tip.RegisterMember("proven", &TipFacts::proven);
    tip.RegisterMember("stale", &TipFacts::stale);
  }
  model.Bind("total", &view.total);
  model.Bind("total_line", &view.totalLine);
  model.Bind("tip", &view.tip);
  model.Bind("tip_line", &view.tipLine);
  model.Bind("can_send", &view.canSend);
  model.Bind("can_receive", &view.canReceive);
  model.Bind("yours", &view.yours);
  model.Bind("watching", &view.watching);
  model.Bind("undo_line", &view.undoLine);
  model.Bind("sort", &view.sort);
  model.Bind("check", &view.check);
  model.Bind("new_number", &view.newNumber);
  model.Bind("new_name", &view.newName);
  model.Bind("add_error", &view.addError);
  model.Bind("error", &view.error);
  model.Bind("notice", &view.notice);
  model.Bind("busy", &view.busy);
  model.Bind("reading", &view.reading);
  // An action the view calls with no argument.
  const auto plain = [&actions](void (AccountsActions::*action)()) {
    return [&actions, action](ui::DataModelHandle, ui::Event &, const ui::VariantList &) { (actions.*action)(); };
  };
  model.BindEventCallback("accounts_send", plain(&AccountsActions::send));
  model.BindEventCallback("accounts_receive", plain(&AccountsActions::receive));
  model.BindEventCallback("accounts_add", plain(&AccountsActions::add));
  model.BindEventCallback("accounts_read_again", plain(&AccountsActions::readAgain));
  model.BindEventCallback("accounts_keep_checked", plain(&AccountsActions::keepChecked));
  model.BindEventCallback("accounts_remove_checked", plain(&AccountsActions::removeChecked));
  model.BindEventCallback("accounts_undo", plain(&AccountsActions::undoRemove));
  model.BindEventCallback("accounts_retry",
                          withString([&actions](const std::string &number) { actions.retry(number); }));
  model.BindEventCallback("accounts_sort",
                          withString([&actions](const std::string &order) { actions.sortBy(order); }));
  model.BindEventCallback("accounts_select",
                          withString([&actions](const std::string &number) { actions.select(number); }));
}

} // namespace apps::views
