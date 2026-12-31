#pragma once
// Review (assets/views/review.rml): with no operation open, the operations kept in the vault; with one open, what it
// does, who signed it, the copies that came back, and what this vault can do with it. What the page asks the screen to
// do comes back as ReviewActions.

#include <ui/data/DataModelHandle.h>

#include <string>
#include <vector>

namespace apps::views {

/** The data model the page binds (its data-model attribute) and the view file. */
inline constexpr const char *kReviewModel = "review";
inline constexpr const char *kReviewViewFile = "review.rml";

/**
 * Where a kept operation stands: collecting signatures; signed by all it needs, not yet sent; past its deadline before
 * it was sent; or sent to the chain (which is not final). Unreadable: damaged, so this app can only remove it. Newer:
 * written by a newer version of the app, which can still read it, so this app neither opens nor removes it.
 */
enum class KeptStatus { Open, Ready, Expired, Submitted, Unreadable, Newer };

/** The class word a kept row's status takes: "open", "ready", "expired", "submitted", "unreadable", "newer". */
std::string keptStatusName(KeptStatus status);

/** An operation kept in the vault. Two can share a title (the same records with another program or config), so rows
 * are keyed by id, never by their place in the list. */
struct KeptRow {
  std::string id;
  std::string kind;     ///< "Transfer", "Config update"
  std::string title;    ///< what it does, in one line
  std::string network;  ///< the network's name
  std::string origin;   ///< where it came from: "made here", "from pay-auditors.ppop"
  std::string created;  ///< "today 14:02"
  std::string progress; ///< "2 of 3 signed"
  KeptStatus status{KeptStatus::Open};
  std::string statusText; ///< "Open", "Ready to submit", "Expired", "Submitted in block 48213" (plain digits),
                          ///< "Can't be read", "Newer version"
  std::string problem;    ///< why an unreadable or newer row is not shown, in the store's words; else ""
  /** Not const: the engine takes a getter that is not. */
  std::string statusName() { return keptStatusName(status); }
};

/** A signed copy that came back for the open operation, oldest first. */
struct CopyRow {
  std::string source;   ///< its file name
  std::string added;    ///< when it was added
  std::string signedBy; ///< whose signatures it brought ("Alice Chen, Bob Okafor")
};

/** A line of what the open operation does, or of the chain as it stands now. */
struct ReviewLine {
  std::string label;
  std::string value;
  /** Nothing a signer decides on is in it (the summary's own mark): the page folds it, one tap away. */
  bool detail{false};
};

/** A key the operation asks for and whether it has signed. */
struct ReviewSigner {
  std::string name;
  bool done{false};
};

/** A key of this vault the operation asks to sign with. */
struct ReviewKey {
  std::string id; ///< the key's id: the page's button for it is sign-<id>
  std::string label;
};

struct ReviewView {
  // No operation open: the kept list.
  std::vector<KeptRow> kept;
  /** A row's id when its Remove asks to confirm, in the row; "" when none does. */
  std::string pendingRemove;

  // An operation open.
  bool loaded{false};
  /** Submitted: shown as it was sent (View, not Open): no Sign and no Submit; Export stays, for a co-signer. */
  bool readOnly{false};
  /** Said on a submitted operation: "Submitted in block 1,234. Shown as it was sent." */
  std::string readOnlyLine;
  std::string file;
  std::string title;
  /** One sentence read first: what it does, with what decides it; "" falls back to the title. */
  std::string headline;
  std::vector<ReviewLine> lines;
  /** How many of `lines` are detail. */
  int detailCount{0};
  /** The detail fold's label: "3 more it sets", "In base units", or both. */
  std::string detailLabel;
  std::string deadline;
  bool expired{false};
  std::vector<ReviewSigner> signers;
  std::string progress; ///< "2 of 3"
  bool complete{false};
  /** The creator's own words; shown apart from what the operation does. */
  std::string notes;
  std::vector<ReviewKey> signable;
  std::vector<CopyRow> copies;
  /** The app can send operations (a role app), and this one may be sent. */
  bool canSubmit{false};
  bool submitting{false};
  std::string submitStatus;
  bool submitted{false};
  /** The chain now (role apps): label/value lines under `againstTitle`. */
  std::vector<ReviewLine> against;
  std::string againstTitle;
  bool comparing{false};

  std::string error;
  std::string notice;
};

/** What the page asks for. The screen answers; the view never sees ledger or vault types. */
class ReviewActions {
public:
  /** Choose an operation file: it is kept in the vault, then opened. */
  virtual void open() = 0;
  /** Open (or, when submitted, view) the kept operation `id`. */
  virtual void openKept(const std::string &id) = 0;
  /** Export the kept operation `id` to a file. */
  virtual void exportKept(const std::string &id) = 0;
  /** Remove asks first: the screen sets ReviewView::pendingRemove to `id`. */
  virtual void askRemove(const std::string &id) = 0;
  /** Remove the operation pendingRemove names from the vault. */
  virtual void confirmRemove() = 0;
  virtual void cancelRemove() = 0;
  /** Sign the open operation with this vault's key `keyId`, and keep the signed copy. */
  virtual void sign(const std::string &keyId) = 0;
  virtual void submit() = 0;
  /** Choose signed copies to add to the open operation. */
  virtual void addCopies() = 0;
  /** Export the open operation, with every signature it has, to a file. */
  virtual void exportOpen() = 0;
  /** Back to the kept list. */
  virtual void close() = 0;

protected:
  ~ReviewActions() = default;
};

/** Registers the page's types and binds `view` and `actions` to the "review" model. */
void bindReviewView(ui::DataModelConstructor &model, ReviewView &view, ReviewActions &actions);

} // namespace apps::views
