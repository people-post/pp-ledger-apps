#pragma once
// The wallet's home page (assets/views/accounts.rml): what the person has, their accounts, the ones they watch, and
// adding one. What it asks the screen to do comes back as AccountsActions.

#include "views/AccountParts.h"

#include <string>
#include <vector>

namespace apps::views {

/** The data model the page binds (its data-model attribute) and the view file. */
inline constexpr const char *kAccountsModel = "accounts";
inline constexpr const char *kAccountsViewFile = "accounts.rml";

/** An account on the home page; the person opens it by its number. */
struct AccountRow {
  std::string number; ///< the account's number, plain digits; the row's key
  std::string name;   ///< the person's name for it, or the screen's stand-in
  std::string initial;
  std::string domain;   ///< an issuer's symbol; "" when none
  std::string keysLine; ///< "2 of 2 keys, both here"; "" when it says nothing worth a line
  Amount balance;
  std::string extra; ///< what else it holds, in one line ("+ 1,000 ACME"); "" when nothing
  ProofBadge badge{ProofBadge::NoAnswer};
  std::string badgeText; ///< the badge's words ("proven", "no answer")
  std::string alert;     ///< a warning that stays in view (a recovery announced); "" when none
  std::string retryLine; ///< why the account was not read (no answer, or the node backing off); "" when it was: Retry reads it alone

  /** The badge as the view's class suffix; non-const for the data model's getter. */
  std::string badgeName() { return proofBadgeName(badge); }
};

/** The check the wallet asks for an account unlike the ones it makes (WL015); shown instead of the lists. */
struct AccountCheck {
  std::string name; ///< "" when there is nothing to check
  std::vector<CheckLine> lines;
};

/** The tip the last read was proven at, as separate figures (the page shows block, age and proof apart). */
struct TipFacts {
  std::string block; ///< "18,204"; "" when no tip was proven
  std::string age;   ///< "4 s ago"
  std::string proof; ///< "proven"; or why it is not fully
  std::string note;  ///< what is wrong with the tip (clock, too old); "" when nothing
  bool proven{false}; ///< fresh and checked back to block 0: green
  bool stale{false};  ///< older than one epoch (or than the chain allows): amber
};

struct AccountsView {
  /** The native unit over the accounts the vault can act for and proved; `amount` "" when it cannot be known. */
  Amount total;
  std::string totalLine; ///< "in 2 accounts, and 1,000 ACME · proven at block 18,204", or why there is no total
  TipFacts tip;
  std::string tipLine; ///< why there is no tip to show ("No network pinned.", "Tip not verified: ..."); "" otherwise
  bool canSend{false};
  bool canReceive{false};
  std::vector<AccountRow> yours;
  std::vector<AccountRow> watching; ///< accounts the vault holds no key of; never in the total
  std::string undoLine; ///< "" or what was just taken off the list; Undo puts it back
  std::string sort; ///< the order of both lists: "added", "name-asc" or "name-desc"
  AccountCheck check;
  // The add form (written back by the view).
  std::string newNumber; ///< a number, or an issuer's domain
  std::string newName;
  std::string addError; ///< why Add did not add; shown under that button
  std::string error;
  std::string notice;
  bool busy{false};
  /** An account read alone, or a domain looked up for an add: the spinner shows, a full read is not held back. */
  bool reading{false};
};

/** What the page asks for. The screen answers; the view never sees ledger or network types. */
class AccountsActions {
public:
  /** Show the account with this number (AccountRow::number, as the person saw it). */
  virtual void select(const std::string &number) = 0;
  virtual void send() = 0;
  virtual void receive() = 0;
  /** Add AccountsView::newNumber under AccountsView::newName. */
  virtual void add() = 0;
  /** Put back the account just removed from the list, with its name and place. */
  virtual void undoRemove() = 0;
  /** Read the account with this number again, on its own (a row's Retry). */
  virtual void retry(const std::string &number) = 0;
  /** Order both lists as `order` (AccountsView::sort), kept for the pinned network. */
  virtual void sortBy(const std::string &order) = 0;
  /** Read every account again ("Read again"; not named refresh, which a Screen uses to redraw). */
  virtual void readAgain() = 0;
  /** The person keeps the account under check (AccountsView::check). */
  virtual void keepChecked() = 0;
  /** The person removes the account under check from the wallet. */
  virtual void removeChecked() = 0;

protected:
  ~AccountsActions() = default;
};

/** Binds `view` and `actions` to the page's model; both must outlive it. */
void bindAccountsView(ui::DataModelConstructor &model, AccountsView &view, AccountsActions &actions);

} // namespace apps::views
