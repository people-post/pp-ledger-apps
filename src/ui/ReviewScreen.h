#pragma once
// The operations kept in the vault, and one as its signers review it (DESIGN.md § The operation file): what it does —
// recomputed from its bytes —, its deadline, who signed, the creator's notes, the copies that came back. An operation
// file opened here is kept in the vault; signing keeps the signed copy there, and Export… writes a file to send.

#include "ui/Screen.h"
#include "ui/Session.h"

#include "core/OperationStore.h"
#include "views/ReviewView.h"

#include <optional>
#include <string>
#include <vector>

namespace apps::ui_host {

class ReviewScreen : public Screen, private views::ReviewActions {
public:
  explicit ReviewScreen(Session &session) : session_(session), store_(session.vault) {}
  void willShow() override;
  /** Keep the operation file `path` (one sent to this person) and open it; with the vault locked, once unlocked. */
  void open(const std::string &path) { keepFile(path, false); }
  /** Keep and open an operation this app has just made and saved to `path`. */
  void openMade(const std::string &path) { keepFile(path, true); }
  std::string acceptDroppedFiles(const std::vector<std::string> &paths) override;

protected:
  std::string modelName() const override { return views::kReviewModel; }
  std::string viewName() const override { return views::kReviewViewFile; }
  void bind(ui::DataModelConstructor &model) override;

private:
  // views::ReviewActions
  void open() override;
  void openKept(const std::string &id) override;
  void exportKept(const std::string &id) override;
  void askRemove(const std::string &id) override;
  void confirmRemove() override;
  void cancelRemove() override;
  void sign(const std::string &keyId) override;
  void submit() override;
  void addCopies() override;
  void exportOpen() override;
  void close() override;

  void keepFile(const std::string &path, bool made);
  void addCopyFiles(const std::vector<std::string> &paths);
  /** Write kept operation `id` to a file the person chooses. */
  void exportEntry(const std::string &id, const std::string &suggested);
  /** Read entry `id` again and show it; false (and said) when it cannot be read. */
  bool show(const std::string &id);
  void showList();
  void showOpen();
  void say(const std::string &error, const std::string &notice = "");

  Session &session_;
  OperationStore store_;
  views::ReviewView view_;
  /** The entry open, as read from the store. */
  std::optional<OpenedEntry> open_;
  /** A file given while the vault was locked: kept once it is unlocked. */
  std::optional<std::pair<std::string, bool>> waiting_;
};

} // namespace apps::ui_host
