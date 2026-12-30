#include "ui/Screen.h"

#include "ui/UiApp.h"

#include <ui/dom/Context.h>

namespace apps::ui_host {

bool Screen::build(UiApp &app) {
  app_ = &app;
  ui::DataModelConstructor constructor = app.context()->CreateDataModel(modelName());
  if (!constructor) {
    return false;
  }
  bind(constructor);
  model_ = constructor.GetModelHandle();
  document_ = app.loadView(viewName());
  return document_ != nullptr;
}

std::string Screen::acceptDroppedFiles(const std::vector<std::string> &) { return "This page does not take files."; }

} // namespace apps::ui_host
