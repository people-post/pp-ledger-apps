#pragma once
// An operation as its signers review it (DESIGN.md § The operation file): what it does — recomputed
// from its bytes —, its deadline, who signed, the creator's notes; signed with a vault key into a
// copy for the role app to merge.

#include "ui/Screen.h"
#include "ui/Session.h"

#include "core/Operations.h"

#include <optional>
#include <vector>

namespace apps::ui_host {

class ReviewScreen : public Screen {
public:
  explicit ReviewScreen(Session &session) : session_(session) {}
  void willShow() override;
  /** Open `path` for review (a file given on the command line). */
  void open(const std::string &path);
  std::string acceptDroppedFiles(const std::vector<std::string> &paths) override;
  void dropRefused(const std::string &reason) override { say(reason); }

  struct Line {
    std::string label;
    std::string value;
    /** Nothing a signer decides on is in it (the summary's own mark): a screen may fold it, one tap away. */
    bool detail{false};
  };
  struct Signer {
    std::string name;
    bool done{false};
  };
  struct SignKey {
    std::string id;
    std::string label;
  };

protected:
  std::string modelName() const override { return "review"; }
  std::string viewName() const override { return "review.rml"; }
  void bind(ui::DataModelConstructor &model) override;

private:
  void chooseFile(ui::DataModelHandle, ui::Event &, const ui::VariantList &);
  void sign(ui::DataModelHandle, ui::Event &, const ui::VariantList &args);
  void close(ui::DataModelHandle, ui::Event &, const ui::VariantList &);
  void addCopies(ui::DataModelHandle, ui::Event &, const ui::VariantList &);
  void addCopyFiles(const std::vector<std::string> &paths);
  void saveMerged(ui::DataModelHandle, ui::Event &, const ui::VariantList &);
  void submit(ui::DataModelHandle, ui::Event &, const ui::VariantList &);
  void show();
  void say(const std::string &error, const std::string &notice = "");

  Session &session_;
  std::optional<Review> review_;
  std::string path_;

  bool loaded_{false};
  std::string file_;
  std::string title_;
  /** One sentence read first: what it does, with what decides it (keys named as in the lines). */
  std::string headline_;
  std::vector<Line> lines_;
  /** How many of lines_ are detail: 0 when the summary marks none, or marks one it does not have. */
  int detailCount_{0};
  std::string deadline_;
  bool expired_{false};
  std::vector<Signer> signers_;
  std::string progress_;
  bool complete_{false};
  std::string notes_;
  std::vector<SignKey> signable_;
  /** Copies were merged in, not saved yet. */
  bool unsaved_{false};
  /** The app can send operations (a role app), and this one may be sent. */
  bool canSubmit_{false};
  bool submitting_{false};
  std::string submitStatus_;
  bool submitted_{false};
  /** Against the chain now (role apps): label/value lines. */
  std::vector<Line> against_;
  bool comparing_{false};
  std::string againstTitle_;
  std::string error_;
  std::string notice_;
};

} // namespace apps::ui_host
