#include "ui/Screen.h"

#include "ui/UiApp.h"

#include "core/TokenUnits.h"
#include "core/UnitNames.h"

#include <ui/dom/Context.h>
#include <ui/dom/ElementDocument.h>

namespace apps::ui_host {

void Screen::showUnitsOf(std::optional<uint64_t> tokenId) {
  unitsHint_ = tokenId ? unitsHint(*tokenId) : "";
  refresh();
}

bool Screen::build(UiApp &app) {
  app_ = &app;
  ui::DataModelConstructor constructor = app.context()->CreateDataModel(modelName());
  if (!constructor) {
    return false;
  }
  bind(constructor);
  // Views name units only through these, never in their own text (scripts/check_unit_names.py).
  nativeUnits_ = unitNamed(kNativeUnit, false);
  unitsHint_ = unitsHint(0);
  constructor.Bind("native_units", &nativeUnits_);
  constructor.Bind("units_hint", &unitsHint_);
  const auto &variables = ui::Detail::DataModelConstructorAccessor::GetAllVariables(constructor);
  if (const auto it = variables.find("error"); it != variables.end()) {
    error_ = it->second;
  }
  if (const auto it = variables.find("notice"); it != variables.end()) {
    notice_ = it->second;
  }
  if (const auto it = variables.find("where"); it != variables.end()) {
    where_ = it->second;
  }
  model_ = constructor.GetModelHandle();
  document_ = app.loadView(viewName());
  return document_ != nullptr;
}

void Screen::dropRefused(const std::string &reason) {
  if (!error_ || !document_) {
    return;
  }
  error_->Set(ui::Variant(reason));
  if (notice_) {
    notice_->Set(ui::Variant(std::string())); // as a page's own say() does: an older notice goes with it
  }
  if (where_) {
    where_->Set(ui::Variant(std::string())); // the page's top lines, not those under the card last used
  }
  refresh();
  model_.Update();
  document_->UpdateDocument();
  // The page's error line: by its id where it has one, else the first p.error shown.
  ui::Element *line = document_->GetElementById(modelName() + "-error");
  if (!line || !line->IsVisible(true)) {
    line = nullptr;
    ui::ElementList errors;
    document_->QuerySelectorAll(errors, "p.error");
    for (ui::Element *e : errors) {
      if (e->IsVisible(true)) {
        line = e;
        break;
      }
    }
  }
  if (line) {
    line->ScrollIntoView(false);
  }
}

} // namespace apps::ui_host
