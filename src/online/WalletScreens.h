#pragma once
// The wallet's screens (projects/wallet-app/DESIGN.md § What it does): the network it pinned and what
// each node says; the person's accounts, each proven from the pinned genesis hash (WL003).

#include "online/NetworkCardScreen.h"
#include "online/Online.h"
#include "online/RecoveryParts.h"
#include "net/WalletChain.h"
#include "net/TransferFacts.h"
#include "net/WalletBook.h"
#include "ui/Screen.h"

#include <map>
#include <memory>
#include <optional>
#include <set>
#include <vector>

namespace apps::online {

/** The wallet's records, shared by its screens; its card is handed to Online (useCard), whose verifier checks
    every read. */
class WalletDesk : public CardHolder {
public:
  WalletDesk(Online &online, ui_host::Session &session) : online_(online), session_(session) {}

  /** Read the records (after the vault unlocks); "" or what is wrong. */
  std::string load();
  pp::Roe<void> save();
  wallet::WalletBook &book() { return book_; }
  const std::optional<pp::ledger::NetworkCard> &networkCard() const override { return book_.card; }
  /** Pin `card`: the verifier starts from it, the node it talks to is its first. */
  pp::Roe<void> pinCard(const pp::ledger::NetworkCard &card) override;
  /** The verifier for the pinned card; none until one is pinned. Use it inside Online::withChain only. */
  std::shared_ptr<net::Verifier> verifier() const { return online_.verifier(); }
  /** The account the person chose to send from or evacuate (Accounts). */
  std::optional<uint64_t> selected;
  /**
   * Accounts the last read of Accounts proved the vault cannot act for: absent, someone else's, or nobody can sign
   * for them. A hint for which accounts an action offers to act from; each action proves its account again before
   * it signs.
   */
  std::set<uint64_t> cannotAct;

  /** What the last read of an account proved, for the screens that offer its tokens. */
  struct Proven {
    /** The read succeeded and the account exists; else `why` says what is missing. */
    bool read{false};
    std::string why;
    std::map<uint64_t, int64_t> balances;
    /** Token → its issuer's domain, for the tokens the read looked up. */
    std::map<uint64_t, std::string> symbols;
  };
  void remember(uint64_t id, Proven proven) { proven_[id] = std::move(proven); }
  /** None when the account has not been read since the wallet started. */
  const Proven *proven(uint64_t id) const {
    const auto it = proven_.find(id);
    return it == proven_.end() ? nullptr : &it->second;
  }

private:
  Online &online_;
  ui_host::Session &session_;
  wallet::WalletBook book_;
  std::map<uint64_t, Proven> proven_;
};

class AccountsScreen : public ui_host::Screen {
public:
  AccountsScreen(Online &online, ui_host::Session &session, WalletDesk &desk)
      : online_(online), session_(session), desk_(desk) {}
  void willShow() override;

  struct Row {
    std::string label;
    std::string account;
    std::string balance;
    std::string tokens;
    std::string keys;
    std::string renewal;
    std::string state;
    /** Its recovery set, or "" (none). */
    std::string recovery;
    /** A recovery announced: what and when, for the owner to cancel if not theirs. */
    std::string alert;
    /** Its domain (its token's symbol), proven; "" when none. */
    std::string domain;
    bool proven{false};
    /** Proven absent: no account has the number (yet). */
    bool absent{false};
    /** It exists, and this wallet holds none of its keys: someone else's. */
    bool notMine{false};
    /**
     * What the vault can do for it, from its proven keys against the vault's (WL016): act for it (send, open one,
     * evacuate), and act on its recovery (its keys, or its recovery set's). Both false until it is proven.
     */
    bool canAct{false};
    bool canRecover{false};
    /** Said when the vault holds some of its keys but not enough to sign alone, or nobody can sign; "" when not. */
    std::string signing;
    /** Said when the vault holds none of its keys but keys of its recovery set; "" when not. */
    std::string recoveryHeld;
  };

  /** What an account has that the wallet's own rule would not give it (WL015), and what that means. */
  struct CheckLine {
    std::string title;
    std::string text;
    /** Someone else can spend from it or take it over. */
    bool danger{false};
  };

protected:
  std::string modelName() const override { return "accounts"; }
  std::string viewName() const override { return "accounts.rml"; }
  void bind(ui::DataModelConstructor &model) override;

private:
  void add(ui::DataModelHandle, ui::Event &, const ui::VariantList &);
  void remove(ui::DataModelHandle, ui::Event &, const ui::VariantList &args);
  void refreshAll(ui::DataModelHandle, ui::Event &, const ui::VariantList &);
  void sendFrom(ui::DataModelHandle, ui::Event &, const ui::VariantList &args);
  void evacuate(ui::DataModelHandle, ui::Event &, const ui::VariantList &args);
  void recovery(ui::DataModelHandle, ui::Event &, const ui::VariantList &args);
  /** Open an account for someone, paid from this one. */
  void openFor(ui::DataModelHandle, ui::Event &, const ui::VariantList &args);
  /** Copy the account's number, plain digits. */
  void copyNumber(ui::DataModelHandle, ui::Event &, const ui::VariantList &args);
  void choose(const ui::VariantList &args, const std::string &screen);
  void read();
  void say(const std::string &error, const std::string &notice = "");
  /** The account asked about first: accepted as it is (I chose this), or removed from the wallet's list. */
  void keepChecked(ui::DataModelHandle, ui::Event &, const ui::VariantList &);
  void removeChecked(ui::DataModelHandle, ui::Event &, const ui::VariantList &);
  /** The first account waiting for the person's answer, on the page that stands in for the list. */
  void showCheck();

  Online &online_;
  ui_host::Session &session_;
  WalletDesk &desk_;
  std::string tip_;
  std::vector<Row> rows_;
  /** Accounts that break the wallet's rule in a shape the person has not accepted, each until they answer. */
  struct Waiting {
    uint64_t id{0};
    std::string name;
    /** net::accountShape of what the page shows: what "I chose this" accepts. */
    std::string shape;
    std::vector<CheckLine> lines;
  };
  std::vector<Waiting> waiting_;
  bool checking_{false};
  std::string checkName_;
  std::vector<CheckLine> checkLines_;
  std::string newAccount_;
  std::string newLabel_;
  std::string error_;
  std::string notice_;
  bool busy_{false};
};

/**
 * What Send and Evacuate share: an operation built from the proven account, shown as what it does, then
 * signed with the vault's keys and sent — when the vault holds enough of them — or saved as an
 * operation file for the account's other holders.
 */
class WalletAction : public ui_host::Screen {
public:
  WalletAction(Online &online, ui_host::Session &session, WalletDesk &desk,
               std::function<void(const std::string &)> made)
      : online_(online), session_(session), desk_(desk), made_(std::move(made)) {}

  struct Line {
    std::string label;
    std::string value;
  };
  /** An account the action can be made from, in the picker: its number (plain digits) and its name as shown. */
  struct Choice {
    std::string id;
    std::string label;
  };

protected:
  /**
   * Bind what every action shows: from, lines, signers, can_send, has_pending, error, notice, busy; and the picker of
   * the account it is made from (choices, pick, from_pick).
   */
  void bindAction(ui::DataModelConstructor &model);
  /**
   * Show `operation` for the person to send or save. With `facts` (the balances proven around it), the page is the
   * full confirmation: the operation's own amounts, fee and deadline, and the balances before and after.
   */
  void present(pp::ledger::operation::Operation operation, std::optional<net::TransferFacts> facts = std::nullopt);
  /** An account as the wallet shows it: its label and number when it is in the wallet's list, else number and domain. */
  std::string accountText(uint64_t id, const std::string &domain);
  void clearPending();
  /** What a preparation captures when it starts: this screen's showing and the account chosen. */
  struct Ticket {
    uint64_t generation{0};
    std::optional<uint64_t> account;
  };
  Ticket ticket() const { return {generation_, desk_.selected}; }
  /** The screen was not shown again and the account not changed since `t`: its result may replace the page. */
  bool current(const Ticket &t) const { return t.generation == generation_ && t.account == desk_.selected; }
  void say(const std::string &error, const std::string &notice = "");
  /** After it is in a block: read the account again, proven. */
  virtual void afterSent() {}
  /** Signed, about to go to the chain. */
  virtual void willSend(const pp::ledger::operation::Operation & /*operation*/) {}
  /** In a block (`progress.block`: which, when checked); before afterSent. */
  virtual void landed(const ui_host::Session::SubmitProgress & /*progress*/) {}
  /** Not in a block: `progress.failure` says what is known of where it went. */
  virtual void sendFailed(const ui_host::Session::SubmitProgress & /*progress*/) {}
  /**
   * The account chosen (Accounts, or the picker), or say so; none when none. The picker offers the wallet's accounts
   * but those last proven it cannot act for; when it offers one alone and none is chosen, that one is.
   */
  std::optional<uint64_t> fromAccount();
  /** Whose keys sign, in what the action says of them ("the account's", "its recovery set's"). */
  std::string signersAre_{"the account's"};

  Online &online_;
  ui_host::Session &session_;
  WalletDesk &desk_;
  std::string from_;
  uint64_t generation_{0};
  std::vector<Line> lines_;
  std::string signers_;
  bool canSend_{false};
  bool hasPending_{false};
  std::string error_;
  std::string notice_;
  bool busy_{false};

private:
  void sendIt(ui::DataModelHandle, ui::Event &, const ui::VariantList &);
  void saveFile(ui::DataModelHandle, ui::Event &, const ui::VariantList &);
  void cancel(ui::DataModelHandle, ui::Event &, const ui::VariantList &);
  /** Another account picked: the action starts again from it. */
  void pickFrom(ui::DataModelHandle, ui::Event &, const ui::VariantList &);

  std::vector<Choice> choices_;
  std::string pick_;
  std::function<void(const std::string &)> made_;
  std::optional<pp::ledger::operation::Operation> pending_;
};

class WalletSendScreen : public WalletAction {
public:
  using WalletAction::WalletAction;
  void willShow() override;

protected:
  std::string modelName() const override { return "wsend"; }
  std::string viewName() const override { return "wallet_send.rml"; }
  void bind(ui::DataModelConstructor &model) override;
  void afterSent() override;

private:
  void prepare(ui::DataModelHandle, ui::Event &, const ui::VariantList &);
  /**
   * A payment request pasted (pp-specs contracts/relay/PAYMENT.md, `pp-pay-v1:…`): read on the pinned network only,
   * the account it pays proven, then the transfer shown with the request's fields and the fee on top.
   */
  void payRequest(ui::DataModelHandle, ui::Event &, const ui::VariantList &);
  /**
   * A request's payment about to go: kept in the wallet's book before the send call, so a second paste is caught even
   * when the wallet stops between the two. A retry of the same payment updates its entry.
   */
  void willSend(const pp::ledger::operation::Operation &operation) override;
  /** Its entry marked in its block. */
  void landed(const ui_host::Session::SubmitProgress &progress) override;
  /**
   * Its entry as the failure says: refused by a node (it can still land), window passed (it was not paid), or nothing
   * sent (as it stood before this attempt: gone when there was none). Otherwise it stays sent, not seen.
   */
  void sendFailed(const ui_host::Session::SubmitProgress &progress) override;
  /** Write the book to the vault; `what` says what the wallet could not keep when it fails. */
  void keepBook(const std::string &what);
  /** The token options and their note, from what the last read of the paying account proved. */
  void offerTokens();

  std::string balance_;
  std::string request_;
  /** The payment the pending operation makes for a pasted request, kept while it is pending: none for a plain send. */
  std::optional<wallet::PaidRequest> paying_;
  /** A request's payment being sent: its idempotent id, and its entry as it stood before this attempt. */
  struct Sending {
    uint64_t idempotentId{0};
    std::optional<wallet::PaidRequest> before;
  };
  std::optional<Sending> sending_;
  /** Said above the summary when the pasted request was sent from this wallet before; empty when not. */
  std::string paidBefore_;
  /** That earlier payment may have paid it: "Pay it again" instead of "Sign and send". */
  bool payAgain_{false};
  std::string to_;
  std::string amount_;
  /** The chosen token's number; "0" is the native token. */
  std::string token_{"0"};
  std::vector<net::TokenOption> tokenOptions_;
  /** Why only the native token is offered; empty when the account's tokens are. */
  std::string tokenNote_;
};

class EvacuateScreen : public WalletAction {
public:
  using WalletAction::WalletAction;
  void willShow() override;

protected:
  std::string modelName() const override { return "wevac"; }
  std::string viewName() const override { return "wallet_evacuate.rml"; }
  void bind(ui::DataModelConstructor &model) override;
  void afterSent() override;

private:
  void replaceKeys(ui::DataModelHandle, ui::Event &, const ui::VariantList &);
  void moveAll(ui::DataModelHandle, ui::Event &, const ui::VariantList &);

  std::string holds_;
  std::string moveTo_;
};

/**
 * Open an account for someone (FL007: no shell): a user account for the key on their card, alone, opened and funded
 * from the chosen account (T_NEW_USER). The amount and the fee leave the chosen account for good; once it is in a
 * block, the new account is proven and its number shown, to copy and hand over.
 */
class OpenAccountScreen : public WalletAction {
public:
  using WalletAction::WalletAction;
  void willShow() override;

protected:
  std::string modelName() const override { return "wopen"; }
  std::string viewName() const override { return "wallet_open.rml"; }
  void bind(ui::DataModelConstructor &model) override;
  void afterSent() override;

private:
  void chooseCard(ui::DataModelHandle, ui::Event &, const ui::VariantList &);
  void pickNumber(ui::DataModelHandle, ui::Event &, const ui::VariantList &);
  void prepare(ui::DataModelHandle, ui::Event &, const ui::VariantList &);
  void copyNumber(ui::DataModelHandle, ui::Event &, const ui::VariantList &);
  /** The account opened for a key of this vault's, added to the wallet's accounts. */
  void addOpened(ui::DataModelHandle, ui::Event &, const ui::VariantList &);

  /** Their key, from their card; its name and fingerprint as shown. */
  std::string key_;
  /** The card's key is one this vault holds: the account opened is the person's own. */
  bool ownKey_{false};
  /** The account opened is the person's own and not among the wallet's accounts yet. */
  bool canAdd_{false};
  std::string owner_;
  std::string ownerFingerprint_;
  std::string number_;
  std::string amount_;
  /** What leaves the chosen account: the amount and the fee, as shown before signing. */
  std::string total_;
  /** The account opened, once proven: its number (plain digits) and as shown. */
  std::string openedId_;
  std::string opened_;
  /** The number being opened, while it is sent. */
  uint64_t sending_{0};
};

/**
 * An account's way back (pp-ledger projects/account-recovery): its recovery set stands above its keys.
 * For the chosen account: its recovery, proven — frozen while an announcement waits — and naming its
 * first set (its keys sign). For whoever holds an account's recovery keys: announcing its new keys,
 * withdrawing that, changing or removing the set (the set signs).
 */
class AccountRecoveryScreen : public WalletAction {
public:
  using WalletAction::WalletAction;
  void willShow() override;

protected:
  std::string modelName() const override { return "wrecov"; }
  std::string viewName() const override { return "wallet_recovery.rml"; }
  void bind(ui::DataModelConstructor &model) override;
  void afterSent() override;

private:
  // The chosen account's first set.
  void addSetCard(ui::DataModelHandle, ui::Event &, const ui::VariantList &);
  void dropSetKey(ui::DataModelHandle, ui::Event &, const ui::VariantList &args);
  void setIt(ui::DataModelHandle, ui::Event &, const ui::VariantList &);
  // The recovery set's acts on account `target_`.
  void addNewCard(ui::DataModelHandle, ui::Event &, const ui::VariantList &);
  void makeNewKey(ui::DataModelHandle, ui::Event &, const ui::VariantList &);
  void dropNewKey(ui::DataModelHandle, ui::Event &, const ui::VariantList &args);
  void announce(ui::DataModelHandle, ui::Event &, const ui::VariantList &);
  void withdraw(ui::DataModelHandle, ui::Event &, const ui::VariantList &);
  void addChangeCard(ui::DataModelHandle, ui::Event &, const ui::VariantList &);
  void dropChangeKey(ui::DataModelHandle, ui::Event &, const ui::VariantList &args);
  void change(ui::DataModelHandle, ui::Event &, const ui::VariantList &);
  void remove(ui::DataModelHandle, ui::Event &, const ui::VariantList &);
  /**
   * Prove account `id` and read its whole state and the chain, then `then` (on the UI thread) with them;
   * or say why not.
   */
  void withProven(uint64_t id, std::function<void(const net::VerifiedAccount &, const pp::ledger::UserAccount &,
                                                  const net::ChainInfo &)> then);
  /**
   * The recovery set's act on account `target_`: `build` from its proven state, shown for the set's
   * holders to sign.
   */
  void bySet(const std::string &making,
             std::function<pp::Roe<pp::ledger::operation::Operation>(uint64_t, const pp::ledger::UserAccount &, const net::ChainInfo &)>
                 build,
             std::function<std::string(const net::VerifiedAccount &, const net::ChainInfo &)> notice);
  /** A key card's key into `into`. */
  void addCard(ChosenKeys &into);
  void read();

  /** The account chosen under Accounts (none: only acting as a recovery set is offered). */
  bool hasChosen_{false};
  std::string chosen_;
  /** The chosen account's recovery now, proven; "" until read. */
  std::string now_;
  std::string announced_;
  bool hasSet_{false};
  bool isAnnounced_{false};
  ChosenKeys setKeys_;
  std::string setNeeded_{"1"};
  std::string days_{"7"};
  /** Acting as an account's recovery set: the account, its new keys, a new set. */
  std::string target_;
  ChosenKeys newKeys_;
  std::string newNeeded_{"1"};
  ChosenKeys changeKeys_;
  std::string changeNeeded_{"1"};
  std::string changeDays_{"7"};
  /** The operation shown is the set's, on this account (not the chosen account's own). */
  std::optional<uint64_t> actedOn_;
};

} // namespace apps::online
