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
  bool watching{false};     ///< the vault holds none of its keys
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
  /** Take the account off this wallet (nothing changes on the ledger). */
  virtual void remove() = 0;
  virtual void copyNumber() = 0;

protected:
  ~AccountActions() = default;
};

/** Binds `view` and `actions` to the page's model; both must outlive it. */
void bindAccountView(ui::DataModelConstructor &model, AccountView &view, AccountActions &actions);

} // namespace apps::views
