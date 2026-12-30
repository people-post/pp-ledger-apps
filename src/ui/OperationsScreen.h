#pragma once
// The operations the vault keeps (core/OperationStore.h): where each stands, its signed copies, and
// import, export and delete. Opening one is the app's (onOpen), which shows it in Review.

#include "ui/Screen.h"
#include "ui/Session.h"

#include <functional>
#include <string>
#include <vector>

namespace apps::ui_host {

class OperationsScreen : public Screen {
public:
  explicit OperationsScreen(Session &session) : session_(session) {}
  void willShow() override;
  std::string acceptDroppedFiles(const std::vector<std::string> &paths) override;

  /** Called with the entry's id when the person opens an operation. */
  std::function<void(const std::string &)> onOpen;

  struct CopyRow {
    std::string label;
    std::string signers;
    /** The margin that shows its place in the tree. */
    std::string indent;
  };
  struct Row {
    std::string id;
    std::string kind;
    std::string title;
    std::string origin;
    std::string created;
    std::string progress;
    std::string status;
    /** checked, attention, alarm or plain: the status badge's colour. */
    std::string tone;
    bool expanded{false};
    bool confirming{false};
    std::vector<CopyRow> copies;
  };

protected:
  std::string modelName() const override { return "operations"; }
  std::string viewName() const override { return "operations.rml"; }
  void bind(ui::DataModelConstructor &model) override;

private:
  void chooseImport(ui::DataModelHandle, ui::Event &, const ui::VariantList &);
  void toggle(ui::DataModelHandle, ui::Event &, const ui::VariantList &args);
  void open(ui::DataModelHandle, ui::Event &, const ui::VariantList &args);
  void exportOne(ui::DataModelHandle, ui::Event &, const ui::VariantList &args);
  void askDelete(ui::DataModelHandle, ui::Event &, const ui::VariantList &args);
  void cancelDelete(ui::DataModelHandle, ui::Event &, const ui::VariantList &args);
  void confirmDelete(ui::DataModelHandle, ui::Event &, const ui::VariantList &args);
  void importFiles(const std::vector<std::string> &paths);
  void reload();
  void say(const std::string &error, const std::string &notice = "");
  Row *rowAt(const ui::VariantList &args);

  Session &session_;
  std::vector<Row> rows_;
  std::string error_;
  std::string notice_;
};

} // namespace apps::ui_host
