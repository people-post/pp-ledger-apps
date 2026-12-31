#pragma once
// The wallet's screens (projects/wallet-app/DESIGN.md § What it does): the network it pinned and what
// each node says; the person's accounts, each proven from the pinned genesis hash (WL003), each on its own page;
// receiving; and the actions made from an account.

#include "online/NetworkCardScreen.h"
#include "online/Online.h"
#include "online/RecoveryParts.h"
#include "net/WalletChain.h"
#include "net/TransferFacts.h"
#include "net/WalletBook.h"
#include "ui/Screen.h"
#include "views/AccountView.h"
#include "views/AccountsView.h"
#include "views/ReceiveView.h"

#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <vector>

namespace apps::online {

/** One account read through a node: proven (or why not), and what the wallet reads around it. */
struct AccountRead {
  uint64_t id{0};
  std::optional<net::VerifiedAccount> account;
  /** Why it is not proven; "" when it is. */
  std::string error;
  /** A node answered and the answer does not check (net::kAnswerDoesNotCheck): not merely no answer. */
  bool doesNotCheck{false};
  /** The renewal fee, as the node says it ("" when not known). */
  std::string renewal;
  uint64_t epochSeconds{0};
};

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
  /** The account the person chose (its page, or an action's picker). */
  std::optional<uint64_t> selected;
  /** What the last read of an account proved, for the screens that offer its tokens. */
  struct Proven {
    /** The read succeeded and the account exists; else `why` says what is missing. */
    bool read{false};
    std::string why;
    std::map<uint64_t, int64_t> balances;
    /** Token → its issuer's domain, for the tokens the read looked up. */
    std::map<uint64_t, std::string> symbols;
  };
  /** What was read from the pinned network. Replaced whole when another network is pinned: nothing read from one
   * network is shown for another. */
  struct Seen {
    /**
     * Accounts the last read proved the vault cannot act for: absent, someone else's, or nobody can sign for them.
     * A hint for which accounts an action offers to act from; each action proves its account again before it signs.
     */
    std::set<uint64_t> cannotAct;
    /**
     * The last read of each account, for a page to show at once before it reads again; and each token's symbol (the
     * domain of the account that issues it, proven). Shown, never acted on: every action proves its account afresh.
     */
    std::map<uint64_t, AccountRead> reads;
    std::map<uint64_t, std::string> symbols;
    /** What the last read of each account proved, for the screens that offer its tokens. */
    std::map<uint64_t, Proven> proven;
  };
  Seen seen;
  void remember(uint64_t id, Proven proven) { seen.proven[id] = std::move(proven); }
  /** None when the account has not been read on this network since the wallet started. */
  const Proven *proven(uint64_t id) const {
    const auto it = seen.proven.find(id);
    return it == seen.proven.end() ? nullptr : &it->second;
  }
  /** The wallet's name for account `id`, or "" when it has none or does not list it. */
  std::string nameOf(uint64_t id) const;
  /** The wallet's entry for account `id`, or null when it does not list it. */
  const wallet::FollowedAccount *followed(uint64_t id) const;
  /** Take account `id` off the wallet's list (the ledger is unchanged); "" or what is wrong. */
  std::string remove(uint64_t id);
  /** The account last taken off the list and where it stood, for Undo; none once undone or another is removed. */
  struct Removed {
    size_t index{0};
    wallet::FollowedAccount account;
  };
  std::optional<Removed> removed;
  /** Put the last removed account back with its name, where it stood; "" or what is wrong. */
  std::string restore();
  /** Give account `id` the wallet's own name `label` (kept in the vault; "" clears it); "" or what is wrong. */
  std::string rename(uint64_t id, const std::string &label);

private:
  /** Forget what was read (and the chosen account) when `next` is another network (another genesis hash). */
  void forgetReadsIfNetworkChanges(const std::optional<pp::ledger::NetworkCard> &previous,
                                   const std::optional<pp::ledger::NetworkCard> &next);

  Online &online_;
  ui_host::Session &session_;
  wallet::WalletBook book_;
};

/**
 * The wallet's home (views::AccountsView): the person's money across the accounts its keys act for, those accounts,
 * the ones it only watches, and adding one. An account opens on its own page (AccountScreen).
 */
class AccountsScreen : public ui_host::Screen, private views::AccountsActions {
public:
  AccountsScreen(Online &online, ui_host::Session &session, WalletDesk &desk)
      : online_(online), session_(session), desk_(desk) {}
  void willShow() override;

protected:
  std::string modelName() const override { return views::kAccountsModel; }
  std::string viewName() const override { return views::kAccountsViewFile; }
  void bind(ui::DataModelConstructor &model) override;

private:
  void select(const std::string &number) override;
  void send() override;
  void receive() override;
  void add() override;
  void readAgain() override { read(); }
  void undoRemove() override;
  void retry(const std::string &number) override;
  void sortBy(const std::string &order) override;
  /** The account asked about first: accepted as it is (I chose this), or removed from the wallet's list. */
  void keepChecked() override;
  void removeChecked() override;

  void read();
  /**
   * Read account `id` alone and call `done` with the read, or with null when another network was pinned meanwhile
   * (the read is of the old one). Independent of read(): neither waits for the other.
   */
  void readOne(uint64_t id, std::function<void(AccountRead *, uint64_t stamp)> done);
  /** A read of one account done (readOne): kept, asked about (WL015), and the page shown again. */
  void tookOne(AccountRead read, uint64_t stamp);
  /**
   * Keep a read in the desk: what it proved, and which accounts the vault cannot act for. False, and nothing kept,
   * when a read started later (a higher `stamp`) is kept already.
   */
  bool keep(AccountRead read, const std::vector<std::string> &held, uint64_t stamp);
  /** WL015 for a read: queue the account for the person's answer when it breaks the wallet's rule unaccepted. */
  void queueCheck(const AccountRead &read, const std::vector<std::string> &held);
  /** WL015 for every account read, in the wallet's list order. */
  void queueChecks(const std::vector<std::string> &held);
  /** The order of the lists on the pinned network: "added" (the default), "name-asc" or "name-desc". */
  std::string order() const;
  /** The page from the desk's last reads. */
  void show();
  void say(const std::string &error, const std::string &notice = "");
  /** An error of the add form, shown under its button. */
  void sayAdd(const std::string &error);
  /** The page's `reading` follows adding_ and reading_: call it after either changes (the next refresh shows it). */
  void readingChanged();
  /** The first account waiting for the person's answer, on the page that stands in for the lists. */
  void showCheck();

  Online &online_;
  ui_host::Session &session_;
  WalletDesk &desk_;
  views::AccountsView view_;
  /** The tip the last read checked, as shown; no block before any. */
  views::TipFacts tip_;
  /** Why the last read has no tip to show; "" when it has one. */
  std::string tipLine_;
  /** Accounts that break the wallet's rule in a shape the person has not accepted, each until they answer. */
  struct Waiting {
    uint64_t id{0};
    std::string name;
    /** net::accountShape of what the page shows: what "I chose this" accepts. */
    std::string shape;
    std::vector<views::CheckLine> lines;
  };
  std::vector<Waiting> waiting_;
  /** Accounts being read alone (a row's Retry, or an add), so one is not read twice at once. */
  std::set<uint64_t> reading_;
  /** A domain is being looked up for an add. */
  bool adding_{false};
  /** Which read of each account is kept: the one started last. */
  net::ReadStamps stamps_;
};

/**
 * One of the wallet's accounts (views::AccountView): what it holds and how that is proven, what the vault's keys can
 * do with it (WL016), and the way to each action. Shown from the desk's last read, then read again.
 */
class AccountScreen : public ui_host::Screen, private views::AccountActions {
public:
  AccountScreen(Online &online, ui_host::Session &session, WalletDesk &desk)
      : online_(online), session_(session), desk_(desk) {}
  void willShow() override;

protected:
  std::string modelName() const override { return views::kAccountModel; }
  std::string viewName() const override { return views::kAccountViewFile; }
  void bind(ui::DataModelConstructor &model) override;

private:
  void back() override;
  void readAgain() override;
  void send() override { go("send", view_.canSend); }
  void receive() override { go("receive", view_.canReceive); }
  void openFor() override { go("open", view_.canOpenFor); }
  void evacuate() override { go("evacuate", view_.canEvacuate); }
  void recovery() override { go("recovery", view_.canRecover); }
  void remove() override;
  void rename() override;
  void saveName() override;
  void cancelRename() override;
  void copyNumber() override;
  void showOlder() override;

  /** To `screen`, for this account, when the vault's keys allow it; a click that reaches here otherwise does nothing. */
  void go(const std::string &screen, bool allowed);
  void read();
  /** The page from the desk's last read of the account. */
  void show();
  /** The account's transfers in the newest blocks, each proven in its block (Verifier::activity), from a new tip. */
  void readActivity();
  /** The next page of blocks toward what is listed (Verifier::walk), while this page is shown and `round` current. */
  void walkActivity(uint64_t round);
  /** What a step ended with: shown, and `activity_` taken in as what the page shows. */
  void takeActivity(const std::string &error);
  /** The activity shown last, if it is this account's. */
  void showActivity();

  Online &online_;
  ui_host::Session &session_;
  WalletDesk &desk_;
  views::AccountView view_;
  uint64_t id_{0};
  /** The read in progress: a step in the background works on it, so it is read here only between steps. */
  std::shared_ptr<net::ActivityRead> activity_;
  /** What the page shows, taken from activity_ between steps. */
  struct ShownActivity {
    uint64_t accountId{0};
    std::vector<net::ActivityRow> rows;
    bool both{true};
    uint64_t listedFrom{0};
    uint64_t tipHeight{0};
    bool more{false};
  };
  std::optional<ShownActivity> shownActivity_;
  /** The verifier (the network) the activity read and shown is of. */
  std::shared_ptr<net::Verifier> activityVerifier_;
  /** Bumped by each new read and by a change of account: a step of an older one is dropped when it ends. */
  uint64_t activityRound_{0};
  std::string activityError_;
};

/**
 * Receiving into one of the wallet's accounts (views::ReceiveView): its number to give the payer, and watching it:
 * read again every few seconds, proven, until a balance grows; what arrived is said with the block that proves it.
 */
class ReceiveScreen : public ui_host::Screen, private views::ReceiveActions {
public:
  ReceiveScreen(Online &online, ui_host::Session &session, WalletDesk &desk)
      : online_(online), session_(session), desk_(desk) {}
  void willShow() override;

protected:
  std::string modelName() const override { return views::kReceiveModel; }
  std::string viewName() const override { return views::kReceiveViewFile; }
  void bind(ui::DataModelConstructor &model) override;

private:
  void back() override;
  void pick(const std::string &number) override;
  void copyNumber() override;
  void watch() override;
  void stopWatching() override;

  /** Prove the account picked: the first proven read is where watching starts, a later one is compared with it. */
  void read();
  /** The next read after a pause, while watching and this page is shown. */
  void again();

  Online &online_;
  ui_host::Session &session_;
  WalletDesk &desk_;
  views::ReceiveView view_;
  uint64_t id_{0};
  /** The balances watching started from, proven; none until a first read proves them. */
  std::optional<std::map<uint64_t, int64_t>> from_;
  /** The block the baseline state was proven in: a later read counts only when proven in a higher block. */
  uint64_t fromHeight_{0};
  bool busy_{false};
  /** Bumped when watching starts or stops, or another account is picked: a read in flight for an older one is dropped. */
  uint64_t round_{0};
  /** When watching began (this computer's clock), to stop after a while. */
  int64_t since_{0};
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
    std::string key; ///< the library's key for a summary line's label (net::CheckRow), else ""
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
  /** Shows `operation`'s check; false when it is refused (its reason said, nothing pending): the caller stops. */
  [[nodiscard]] bool present(pp::ledger::operation::Operation operation,
                             std::optional<net::TransferFacts> facts = std::nullopt);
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
  /** Whose keys sign, as the signing line names them. */
  enum class Signers {
    Account,       ///< "the account's"
    PayingAccount, ///< "the paying account's": where another account is said on the same page (Open an account)
    Recovery,      ///< "its recovery set's"
  };
  Signers signersOf_{Signers::Account};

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
  /** The units line follows the chosen token. */
  void tokenChosen(ui::DataModelHandle, ui::Event &, const ui::VariantList &);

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
  std::string acceptDroppedFiles(const std::vector<std::string> &paths) override;

protected:
  std::string modelName() const override { return "wopen"; }
  std::string viewName() const override { return "wallet_open.rml"; }
  void bind(ui::DataModelConstructor &model) override;
  void afterSent() override;

private:
  void chooseCard(ui::DataModelHandle, ui::Event &, const ui::VariantList &);
  /** Opens or closes the list of owner keys the vault and Keys and people know. */
  void toggleKnownKeys(ui::DataModelHandle, ui::Event &, const ui::VariantList &);
  void pickKnownKey(ui::DataModelHandle, ui::Event &, const ui::VariantList &args);
  void chooseCardFile(const std::string &path);
  void pickNumber(ui::DataModelHandle, ui::Event &, const ui::VariantList &);
  void prepare(ui::DataModelHandle, ui::Event &, const ui::VariantList &);
  void copyNumber(ui::DataModelHandle, ui::Event &, const ui::VariantList &);
  /** The account opened for a key of this vault's, added to the wallet's accounts. */
  void addOpened(ui::DataModelHandle, ui::Event &, const ui::VariantList &);
  /** The owner's key, from a card or from the list: `name` empty when it has none. */
  void setOwner(const std::string &publicKey, const std::string &name);
  void closeKnownKeys();

  /** Their key, from their card; its name and fingerprint as shown. */
  std::string key_;
  /** The card's key is one this vault holds: the account opened is the person's own. */
  bool ownKey_{false};
  /** The account opened is the person's own and not among the wallet's accounts yet. */
  bool canAdd_{false};
  /** The owner keys on offer (public halves only; label = name, value = fingerprint); shown while `choosing_`. */
  std::vector<Line> knownRows_;
  std::vector<std::string> knownKeys_;
  std::vector<std::string> knownNames_;
  bool choosing_{false};
  std::string owner_;     // shown: the card's name, or words for a card without one
  std::string ownerName_; // the card's own name, empty when it has none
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
  std::string acceptDroppedFiles(const std::vector<std::string> &paths) override;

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

  /** The section the last action belongs to ("set", "new", "change"; "" for the page): its error shows under its buttons. */
  std::string where_;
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
