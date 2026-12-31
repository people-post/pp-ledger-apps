#pragma once
// A screen: one RML view and the data model it binds. Shown by UiApp, one at a time.

#include <ui/data/DataModelHandle.h>
#include <ui/data/DataVariable.h>

#include <optional>
#include <string>
#include <vector>

namespace ui {
class Context;
class ElementDocument;
} // namespace ui

namespace apps::ui_host {

class UiApp;

class Screen {
public:
  virtual ~Screen() = default;

  /** Register the data model and load the view (hidden); false when either fails. */
  bool build(UiApp &app);
  /** Before the screen is shown: refresh what it shows. */
  virtual void willShow() {}

  /**
   * Files dropped on the window while this screen is shown: an empty string when taken, else why not, said on the
   * page (dropRefused). The extension alone is not proof of the content.
   */
  virtual std::string acceptDroppedFiles(const std::vector<std::string> &) { return "This page does not take files."; }
  /**
   * Say why a drop was refused in the page's own error line (its model's "error", its "notice" cleared), until the
   * next action clears it, and scroll the page to that line. A page whose lines follow the card last used (its
   * model's "where") says it at the top: "where" is cleared, as a drop belongs to no card.
   */
  void dropRefused(const std::string &reason);

  ui::ElementDocument *document() const { return document_; }

protected:
  /** The model name the view's data-model attribute uses. */
  virtual std::string modelName() const = 0;
  /** The view under assets/views. */
  virtual std::string viewName() const = 0;
  /** Bind the model's variables and events. */
  virtual void bind(ui::DataModelConstructor &model) = 0;
  /**
   * The "units_hint" line names this token's units (unitsHint); the native token's until a screen says. No token
   * known (a typed token that is not a number, no issuer set): the line is empty, as a unit is named only for a known
   * token.
   */
  void showUnitsOf(std::optional<uint64_t> tokenId);
  /** Mark the model's variables changed. */
  void refresh() { model_.DirtyAllVariables(); }

  UiApp *app_{nullptr};

private:
  ui::ElementDocument *document_{nullptr};
  ui::DataModelHandle model_;
  /** Bound in every screen's model (UnitNames.h): "native_units" ("PP tokens") and "units_hint" (unitsHint). */
  std::string nativeUnits_;
  std::string unitsHint_;
  /** The model's "error", the page's error line, its "notice" and its "where"; none when the model has none. */
  std::optional<ui::DataVariable> error_;
  std::optional<ui::DataVariable> notice_;
  std::optional<ui::DataVariable> where_;
};

} // namespace apps::ui_host
