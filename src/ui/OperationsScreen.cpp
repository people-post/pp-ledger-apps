#include "ui/OperationsScreen.h"

#include "ui/ReviewScreen.h"
#include "ui/UiApp.h"

#include "core/OperationStore.h"
#include "core/SharedFiles.h"
#include "ledger/common/Utilities.h"

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <functional>

namespace apps::ui_host {

namespace {

int64_t now() {
  return std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count();
}

int indexArg(const ui::VariantList &args) { return args.empty() ? -1 : args[0].Get<int>(-1); }

std::string sourceLabel(const std::string &source) {
  if (source.starts_with("vault:")) {
    return "Signed here";
  }
  if (source.starts_with("imported:")) {
    return "Imported " + source.substr(9);
  }
  return source;
}

/** The copies under `parent`, each after its own: the order a tree reads in. */
void addCopyRows(const std::vector<CopyNode> &nodes, const std::vector<CopyMeta> &copies, const std::string &parent,
                 int depth, std::vector<OperationsScreen::CopyRow> &out) {
  for (const auto &node : nodes) {
    if (node.parentCopyId != parent) {
      continue;
    }
    const auto it = std::find_if(copies.begin(), copies.end(), [&](const CopyMeta &c) { return c.id == node.copy.id; });
    const size_t signers = it != copies.end() ? it->signedBy.size() : 0;
    out.push_back({sourceLabel(node.copy.source), std::to_string(signers) + " signed",
                   std::to_string(depth * 24) + "dp"});
    addCopyRows(nodes, copies, node.copy.id, depth + 1, out);
  }
}

} // namespace

void OperationsScreen::bind(ui::DataModelConstructor &model) {
  if (auto copy = model.RegisterStruct<CopyRow>()) {
    copy.RegisterMember("label", &CopyRow::label);
    copy.RegisterMember("signers", &CopyRow::signers);
    copy.RegisterMember("indent", &CopyRow::indent);
  }
  model.RegisterArray<std::vector<CopyRow>>();
  if (auto row = model.RegisterStruct<Row>()) {
    row.RegisterMember("id", &Row::id);
    row.RegisterMember("kind", &Row::kind);
    row.RegisterMember("title", &Row::title);
    row.RegisterMember("origin", &Row::origin);
    row.RegisterMember("created", &Row::created);
    row.RegisterMember("progress", &Row::progress);
    row.RegisterMember("status", &Row::status);
    row.RegisterMember("tone", &Row::tone);
    row.RegisterMember("expanded", &Row::expanded);
    row.RegisterMember("confirming", &Row::confirming);
    row.RegisterMember("copies", &Row::copies);
  }
  model.RegisterArray<std::vector<Row>>();
  model.Bind("rows", &rows_);
  model.Bind("error", &error_);
  model.Bind("notice", &notice_);
  model.BindEventCallback("operations_import", &OperationsScreen::chooseImport, this);
  model.BindEventCallback("operations_toggle", &OperationsScreen::toggle, this);
  model.BindEventCallback("operations_open", &OperationsScreen::open, this);
  model.BindEventCallback("operations_export", &OperationsScreen::exportOne, this);
  model.BindEventCallback("operations_delete", &OperationsScreen::askDelete, this);
  model.BindEventCallback("operations_delete_no", &OperationsScreen::cancelDelete, this);
  model.BindEventCallback("operations_delete_yes", &OperationsScreen::confirmDelete, this);
}

void OperationsScreen::willShow() {
  error_.clear();
  notice_.clear();
  reload();
}

void OperationsScreen::say(const std::string &error, const std::string &notice) {
  error_ = error;
  notice_ = notice;
  refresh();
}

void OperationsScreen::reload() {
  rows_.clear();
  OperationStore store(session_.vault);
  auto list = store.list();
  if (!list) {
    error_ = list.error().message;
    refresh();
    return;
  }
  for (const auto &meta : list.value()) {
    Row row;
    row.id = meta.id;
    row.kind = meta.kind;
    row.title = meta.title;
    row.origin = meta.origin;
    row.created = pp::ledger::utl::formatTimestampLocal(meta.createdAt);
    row.progress = std::to_string(meta.signedBy.size()) + " of " + std::to_string(meta.needed);
    const bool complete = meta.signedBy.size() >= meta.needed;
    bool expiredNow = false;
    if (meta.status != OperationStatus::Submitted) {
      if (auto review = store.open(meta.id)) {
        expiredNow = expired(review.value().summary, now());
      }
    }
    if (meta.status == OperationStatus::Submitted) {
      row.status = "submitted";
      row.tone = "checked";
    } else if (expiredNow) {
      row.status = "expired";
      row.tone = "alarm";
    } else if (complete) {
      row.status = "complete";
      row.tone = "checked";
    } else if (!meta.signedBy.empty()) {
      row.status = "partly signed";
      row.tone = "attention";
    } else {
      row.status = "unsigned";
      row.tone = "plain";
    }
    if (!meta.copies.empty()) {
      if (auto tree = store.tree(meta.id)) {
        row.copies.push_back({"Original", "", "0dp"});
        addCopyRows(tree.value(), meta.copies, "", 1, row.copies);
      }
    }
    rows_.push_back(std::move(row));
  }
  refresh();
}

OperationsScreen::Row *OperationsScreen::rowAt(const ui::VariantList &args) {
  const int index = indexArg(args);
  return index >= 0 && index < static_cast<int>(rows_.size()) ? &rows_[static_cast<size_t>(index)] : nullptr;
}

void OperationsScreen::chooseImport(ui::DataModelHandle, ui::Event &, const ui::VariantList &) {
  app_->chooseFilesToOpen(kOperationFiles, [this](std::vector<std::string> paths) {
    if (!paths.empty()) {
      importFiles(paths);
    }
  });
}

void OperationsScreen::importFiles(const std::vector<std::string> &paths) {
  OperationStore store(session_.vault);
  size_t added = 0;
  size_t gained = 0;
  for (const auto &path : paths) {
    auto imported = ReviewScreen::importFile(store, path);
    if (!imported) {
      reload();
      say(imported.error().message);
      return;
    }
    added += imported.value().isNew ? 1 : 0;
    gained += imported.value().gained;
  }
  reload();
  say("", std::to_string(added) + " new operation(s), " + std::to_string(gained) + " signature(s) added to those kept.");
}

std::string OperationsScreen::acceptDroppedFiles(const std::vector<std::string> &paths) {
  for (const auto &path : paths) {
    if (!matchesFilters(path, kOperationFiles)) {
      return "Drop operation files (.ppop, or the .json ones saved before).";
    }
  }
  importFiles(paths);
  return "";
}

void OperationsScreen::toggle(ui::DataModelHandle, ui::Event &, const ui::VariantList &args) {
  if (Row *row = rowAt(args)) {
    row->expanded = !row->expanded;
    refresh();
  }
}

void OperationsScreen::open(ui::DataModelHandle, ui::Event &, const ui::VariantList &args) {
  if (const Row *row = rowAt(args); row && onOpen) {
    onOpen(row->id);
  }
}

void OperationsScreen::exportOne(ui::DataModelHandle, ui::Event &, const ui::VariantList &args) {
  const Row *row = rowAt(args);
  if (!row) {
    return;
  }
  const std::string id = row->id;
  const std::string suggested = "operation-" + id.substr(0, 8) + "." + kOperationExtension;
  app_->chooseFileToSave(kNewOperationFiles, suggested, [this, id](std::optional<std::string> path) {
    if (!path) {
      return;
    }
    OperationStore store(session_.vault);
    if (auto saved = store.exportTo(id, *path, ExportWhich::Merged); !saved) {
      say(saved.error().message);
      return;
    }
    say("", "Saved " + std::filesystem::path(*path).filename().string() + ".");
  });
}

void OperationsScreen::askDelete(ui::DataModelHandle, ui::Event &, const ui::VariantList &args) {
  if (Row *row = rowAt(args)) {
    row->confirming = true;
    refresh();
  }
}

void OperationsScreen::cancelDelete(ui::DataModelHandle, ui::Event &, const ui::VariantList &args) {
  if (Row *row = rowAt(args)) {
    row->confirming = false;
    refresh();
  }
}

void OperationsScreen::confirmDelete(ui::DataModelHandle, ui::Event &, const ui::VariantList &args) {
  const Row *row = rowAt(args);
  if (!row) {
    return;
  }
  OperationStore store(session_.vault);
  if (auto removed = store.remove(row->id); !removed) {
    say(removed.error().message);
    return;
  }
  reload();
  say("", "Deleted.");
}

} // namespace apps::ui_host
