#pragma once
// One of the wallet's accounts (assets/views/account.rml): what it holds and how that is proven, what the vault can
// do with it, and the folds for its keys, recovery and proof. What it asks the screen to do comes back as
// AccountActions.

#include "views/AccountParts.h"

#include <string>
#include <vector>

namespace apps::views {

/** The data model the page binds (its data-model attribute) and the view file. */
inline constexpr const char *kAccountModel = "account";
inline constexpr const char *kAccountViewFile = "account.rml";

/** A transfer to or from the account, proven in its block. */
struct ActivityRow {
  std::string key;  ///< "<height>-<index in its block>": the row's id, stable as older rows are added
  std::string when; ///< "block 1,234 · 3 min ago"
  bool incoming{false}; ///< came in (drawn "+"); else went out (drawn "−")
  std::string counterpart; ///< "from 1048626", "to REG": a number as plain digits, or a domain or name when known
  Amount amount;
  std::string note;      ///< the payer's words when they read as text, or "fee 1" on a row that went out; "" for none
  std::string blockLine; ///< "in block 1,234, proven": shown when the row is not final
  bool isFinal{false};   ///< final by the ledger's rule (FN009/FN010) only: the one place the page says "final"
};

struct AccountView {
  std::string number; ///< plain digits
  std::string name;
  std::string domain; ///< an issuer's symbol; "" when none
  Amount balance;     ///< the native unit
  std::vector<Amount> tokens; ///< one per token held; an issuer's own token shows negative, with its note
  ProofBadge badge{ProofBadge::NoAnswer};
  std::string proofLine;    ///< "proven at block 18,204, 4 s ago"
  std::vector<std::string> howProven; ///< the fold's lines
  std::string keysLine;     ///< the Keys fold's title line ("1 of 1, this wallet holds it")
  std::string renewalLine;  ///< "" when none
  std::string recoveryLine; ///< "" when no recovery set: the fold says none is named
  std::string alert;        ///< a warning that stays in view (a recovery announced); "" when none
  std::vector<Note> notes;  ///< what the vault can and cannot sign for (WL016), and whose the account is
  std::vector<ActivityRow> activity; ///< newest first
  std::string activityLine; ///< what the list covers ("Transfers in the newest 1,000 blocks. …")
  std::string activityNote; ///< "" or what is missing from it ("This node lists only what came in.", "No transfers …")
  bool canShowOlder{false};
  bool activityBusy{false}; ///< reading older blocks; Show older waits
  bool watching{false};     ///< the vault holds none of its keys
  bool renaming{false};     ///< the name's edit box is open
  std::string newName;      ///< the edit box's text (written back by the view)
  // What the vault's keys can sign for (WL016); an action it cannot is off, and the notes say why.
  bool canSend{false};
  bool canReceive{false};
  bool canOpenFor{false};
  bool canEvacuate{false};
  bool canRecover{false};
  std::string error;
  std::string notice;
  bool busy{false};

  /** The badge as the view's class suffix; non-const for the data model's getter. */
  std::string badgeName() { return proofBadgeName(badge); }
};

/** What the page asks for. The screen answers; the view never sees ledger or network types. */
class AccountActions {
public:
  /** Back to the home page. */
  virtual void back() = 0;
  /** Read the account again ("Read again"; not named refresh, which a Screen uses to redraw). */
  virtual void readAgain() = 0;
  virtual void send() = 0;
  virtual void receive() = 0;
  /** Open an account for someone, paid from this one. */
  virtual void openFor() = 0;
  virtual void evacuate() = 0;
  virtual void recovery() = 0;
  /** Take the account off this wallet's list at once (nothing changes on the ledger); Accounts offers Undo. */
  virtual void remove() = 0;
  /** Open the name's edit box, then keep AccountView::newName as the wallet's name for the account. */
  virtual void rename() = 0;
  virtual void saveName() = 0;
  virtual void cancelRename() = 0;
  virtual void copyNumber() = 0;
  /** Read the transfers before the oldest in AccountView::activity. */
  virtual void showOlder() = 0;

protected:
  ~AccountActions() = default;
};

/** Binds `view` and `actions` to the page's model; both must outlive it. */
void bindAccountView(ui::DataModelConstructor &model, AccountView &view, AccountActions &actions);

} // namespace apps::views
