#include "online/WalletScreens.h"

#include "net/AccountRule.h"
#include "net/TokenOperations.h"
#include "core/Operations.h"
#include "core/Roles.h"
#include "ledger/common/BinaryPack.hpp"
#include "core/AtomicFile.h"
#include "core/KeyCard.h"
#include "core/Amounts.h"
#include "core/NoteText.h"
#include "ledger/ledger/AccountIds.h"
#include "ledger/common/Utilities.h"
#include "core/payment/codec/PayRequest.h"

#include <ui/dom/Event.h>

#include <sodium.h>

#include <algorithm>
#include <set>
#include <map>
#include <chrono>
#include <sstream>
#include <cctype>
#include <limits>
#include <thread>

namespace apps::online {

namespace {

const std::vector<ui_host::FileFilter> kCards = {{"Network cards", "json"}};

int indexArg(const ui::VariantList &args) { return args.empty() ? -1 : args[0].Get<int>(-1); }

std::string trimmed(const std::string &text) {
  const auto first = text.find_first_not_of(" \t\r\n");
  return first == std::string::npos ? "" : text.substr(first, text.find_last_not_of(" \t\r\n") - first + 1);
}

int64_t now() {
  return std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count();
}



/** Where an account's proof stands, and, under a tip that is not fresh, that its balance may be old. */
std::string provenText(const std::string &what, const net::VerifiedAccount &account) {
  return what + " " + net::provenWhere(account.provenAtBlock, account.tip) +
         (account.tip.fresh                                    ? ""
          : net::clockBehind(account.tip.timestamp, now()) ? "; this computer's clock is behind the chain's: set it"
                                                               : "; OLD: the tip is from " + ago(account.tip.timestamp) +
                                                                     ", so this may be old");
}

uint64_t held(const pp::ledger::Client::Wallet &wallet, uint64_t token) {
  const auto it = wallet.mBalances.find(token);
  return it == wallet.mBalances.end() || it->second < 0 ? 0 : static_cast<uint64_t>(it->second);
}

uint64_t native(const pp::ledger::Client::Wallet &wallet) { return held(wallet, pp::ledger::AccountIds::ID_GENESIS); }

/** "1 key", "2 keys". */
std::string counted(size_t n, const std::string &one, const std::string &many) {
  return std::to_string(n) + " " + (n == 1 ? one : many);
}

/** How an account differs from the wallet's own rule (WL015), and what each difference means. */
std::vector<views::CheckLine> checkLines(const net::RuleCheck &c) {
  std::vector<views::CheckLine> lines;
  if (c.nobodyCanSign()) {
    const std::string why =
        c.minSignatures > c.keys
            ? counted(c.minSignatures, "signature is", "signatures are") + " needed, and it has " +
                  counted(c.keys, "key", "keys")
            : "It has " + std::to_string(c.keys) + " keys, more than a signed record is checked against (" +
                  std::to_string(pp::ledger::chain_tx::kMaxSignatureCount) + ")";
    const std::string stays = c.recoveryKeys > 0 ? " unless its recovery set gives it new keys" : "";
    lines.push_back({"Nobody can spend from it",
                     why + ": no transfer from it can be signed. What is paid into it stays there" + stays + ".",
                     true});
  } else if (c.othersCanSpend()) {
    lines.push_back({"Someone else can spend from it",
                     counted(c.others(), "of its keys is", "of its keys are") + " not in this wallet, and " +
                         counted(c.minSignatures, "signature is", "signatures are") + " enough: whoever holds " +
                         (c.others() == 1 ? "it" : "them") + " can send from it, or give it new keys, without you.",
                     true});
  }
  if (c.nobodyCanSign()) {
    // said above
  } else if (c.needsOthers()) {
    lines.push_back({"You can't spend from it alone",
                     std::to_string(c.minSignatures) + " of its keys must sign, and this wallet holds " +
                         std::to_string(c.mine) + ".",
                     false});
  } else if (c.keys > 1 && !c.othersCanSpend()) {
    lines.push_back({"It has more than one key",
                     "This wallet holds " + std::to_string(c.mine) + " of its " + std::to_string(c.keys) +
                         " keys, and " + std::to_string(c.minSignatures) + " must sign" +
                         (c.others() > 0 ? ": its other keys can't sign without this wallet's." : "."),
                     false});
  }
  if (c.othersCanRecover()) {
    lines.push_back({"Someone else can take it over",
                     counted(c.recoveryOthers(), "of its recovery keys is", "of its recovery keys are") +
                         " not in this wallet, and " + std::to_string(c.recoveryMinSignatures) +
                         (c.recoveryMinSignatures == 1 ? " is" : " are") +
                         " enough to announce new keys for it. The account is then frozen, and after the wait the "
                         "new keys replace yours. Its own keys can't remove the recovery set.",
                     true});
  } else if (c.recoveryKeys > 0) {
    lines.push_back({"It has a recovery set",
                     "This wallet holds " + std::to_string(c.recoveryMine) + " of its " +
                         counted(c.recoveryKeys, "recovery key", "recovery keys") + ", and " +
                         std::to_string(c.recoveryMinSignatures) + " must sign" +
                         (c.recoveryOthers() > 0 ? ": the others can't announce new keys without this wallet's."
                                                 : "."),
                     false});
  }
  return lines;
}

} // namespace

// ---- WalletDesk ----

void WalletDesk::forgetReadsIfNetworkChanges(const std::optional<pp::ledger::NetworkCard> &previous,
                                             const std::optional<pp::ledger::NetworkCard> &next) {
  if (net::sameNetwork(previous, next)) {
    return;
  }
  seen = {};
  selected.reset();
}

std::string WalletDesk::load() {
  auto book = wallet::WalletBook::load(session_.vault);
  wallet::WalletBook loaded = book ? std::move(book.value()) : wallet::WalletBook{};
  forgetReadsIfNetworkChanges(book_.card, loaded.card);
  book_ = std::move(loaded);
  online_.useCard(book_.card);
  return book ? "" : book.error().message;
}

pp::Roe<void> WalletDesk::save() { return book_.save(session_.vault); }

pp::Roe<void> WalletDesk::pinCard(const pp::ledger::NetworkCard &card) {
  if (card.nodes.empty()) {
    return pp::Error("The card names no node to ask");
  }
  const auto previous = book_.card;
  book_.card = card;
  if (auto saved = save(); !saved) {
    book_.card = previous;
    return saved;
  }
  forgetReadsIfNetworkChanges(previous, card);
  online_.useCard(card);
  return online_.saveAddress(card.nodes.front());
}

// ---- What the account pages share ----

namespace {

/** Account `id` read through `link`, proven, with its renewal fee (the node's word). Blocking: inside withChain. */
AccountRead readAccount(net::Verifier &verifier, net::ChainLink &link, uint64_t id) {
  AccountRead r;
  r.id = id;
  auto account = verifier.account(link, id);
  if (!account) {
    r.error = account.error().message;
    r.doesNotCheck = account.error().code == net::kAnswerDoesNotCheck;
    return r;
  }
  r.account = account.value();
  // The renewal fee depends on the config and the account's attachment: the node's word.
  auto chain = link.info();
  auto state = link.account(id);
  if (chain) {
    r.epochSeconds = net::epochSeconds(chain.value());
  }
  if (account.value().exists) {
    // Said either way: an empty line reads as "free" when it only means the fee could not be worked out.
    std::string why;
    if (!chain) {
      why = chain.error().message;
    } else if (!state) {
      why = state.error().message;
    } else if (auto fee = net::renewalFee(chain.value(), id, state.value())) {
      r.renewal = "About " + formatAmount(fee.value()) + " a renewal (the node's word).";
    } else {
      why = fee.error().message;
    }
    if (r.renewal.empty()) {
      r.renewal = "No renewal fee is shown: it could not be worked out from the node's answer (" + why + ").";
    }
  }
  return r;
}

/** Each token the proven accounts of `reads` hold, and the native one, to its issuer's domain, proven. */
void readSymbols(net::Verifier &verifier, net::ChainLink &link, const std::vector<AccountRead> &reads,
                 std::map<uint64_t, std::string> &symbols) {
  std::set<uint64_t> tokens = {pp::ledger::AccountIds::ID_GENESIS};
  for (const auto &r : reads) {
    if (r.account && r.account->exists) {
      for (const auto &[token, amount] : r.account->wallet.mBalances) {
        if (amount != 0) {
          tokens.insert(token);
        }
      }
    }
  }
  for (uint64_t token : tokens) {
    if (auto issuer = verifier.account(link, token); issuer && issuer.value().exists) {
      symbols[token] = issuer.value().wallet.domain;
    }
  }
}

std::vector<std::string> heldKeys(ui_host::Session &session) {
  std::vector<std::string> held;
  if (auto keys = session.vault.keys()) {
    for (const auto &k : keys.value()) {
      held.push_back(k.publicKey);
    }
  }
  return held;
}

/** A token's unit as people read it: its symbol, else "token N" (plain digits: a number, not an amount). */
std::string unitOf(uint64_t token, const std::map<uint64_t, std::string> &symbols) {
  const auto it = symbols.find(token);
  if (it != symbols.end() && !it->second.empty()) {
    return it->second;
  }
  return token == pp::ledger::AccountIds::ID_GENESIS ? "" : "token " + std::to_string(token);
}

/** a + b, stopped at the type's most or least instead of wrapping; `capped` set when it stops. */
uint64_t addCapped(uint64_t a, uint64_t b, bool &capped) {
  if (b > std::numeric_limits<uint64_t>::max() - a) {
    capped = true;
    return std::numeric_limits<uint64_t>::max();
  }
  return a + b;
}

int64_t addCapped(int64_t a, int64_t b, bool &capped) {
  if (b > 0 && a > std::numeric_limits<int64_t>::max() - b) {
    capped = true;
    return std::numeric_limits<int64_t>::max();
  }
  if (b < 0 && a < std::numeric_limits<int64_t>::min() - b) {
    capped = true;
    return std::numeric_limits<int64_t>::min();
  }
  return a + b;
}

/** |amount|, also for the lowest int64. */
uint64_t magnitude(int64_t amount) {
  return amount < 0 ? static_cast<uint64_t>(-(amount + 1)) + 1 : static_cast<uint64_t>(amount);
}

/** A balance, grouped, with its sign (an issuer's own token is negative). */
std::string signedAmount(int64_t amount) { return (amount < 0 ? "-" : "") + formatAmount(magnitude(amount)); }

/** A node refusing new dials for now: the read says nothing about the account, and a retry later can work. */
bool inBackoff(const std::string &error) { return error.find("backoff") != std::string::npos; }

constexpr const char *kBackoffText = "Connection backing off, try again shortly.";

/** a's name as the lists show it, folded for ordering. */
std::string sortKey(const wallet::FollowedAccount &a) {
  std::string key = a.label.empty() ? "Account" : a.label;
  std::transform(key.begin(), key.end(), key.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
  return key;
}

/** `accounts` as `order` says; ties keep the order added. */
void orderAccounts(std::vector<wallet::FollowedAccount> &accounts, const std::string &order) {
  if (order == "name-asc") {
    std::stable_sort(accounts.begin(), accounts.end(),
                     [](const auto &a, const auto &b) { return sortKey(a) < sortKey(b); });
  } else if (order == "name-desc") {
    std::stable_sort(accounts.begin(), accounts.end(),
                     [](const auto &a, const auto &b) { return sortKey(b) < sortKey(a); });
  }
}

/** What one read says of an account, for both of its pages. */
struct AccountFacts {
  /** Not read for lack of an answer (or the node backing off): said in plain words, and the row offers Retry. */
  std::string retryLine;
  views::ProofBadge badge{views::ProofBadge::NoAnswer};
  std::string badgeText;
  std::string proofLine;
  std::vector<std::string> howProven;
  /** Proven, absent or present. */
  bool proven{false};
  bool exists{false};
  /** It exists and the vault holds none of its keys. */
  bool watched{false};
  /** Nobody can sign for it. */
  bool stuck{false};
  /** WL015: asked about on Accounts and not answered (waitsForAnswer). */
  bool waits{false};
  bool canAct{false};
  bool canRecover{false};
  /** Worth giving its number to a payer: it exists, is the vault's, is not asked about, and someone can spend from it. */
  bool canReceive{false};
  uint64_t native{0};
  views::Amount balance;
  /** Each other token it holds (non-zero), by number. */
  std::vector<std::pair<uint64_t, int64_t>> others;
  std::vector<views::Amount> tokens;
  std::string extra;
  std::string domain;
  std::string keysLine;
  /** keysLine for the home row: "" for the plain case (one key, this wallet's). */
  std::string keysRow;
  std::string renewal;
  std::string recovery;
  std::string alert;
  std::vector<views::Note> notes;
};

/** WL015 for a listed account: asked about on Accounts and not answered (net::waitsForAnswer). */
bool waitsForAnswer(const net::RuleCheck &check, const pp::ledger::Wallet &wallet,
                    const wallet::FollowedAccount *followed) {
  return net::waitsForAnswer(check, wallet, followed ? &followed->accepted : nullptr);
}

AccountFacts factsOf(const AccountRead &r, const std::vector<std::string> &held,
                     const std::map<uint64_t, std::string> &symbols, const wallet::FollowedAccount *followed) {
  AccountFacts f;
  const std::string nativeUnit = unitOf(pp::ledger::AccountIds::ID_GENESIS, symbols);
  f.howProven = {"Each read starts from block 0's hash, pinned with the network: the beacon's signed tip, the "
                 "blocks under it, then the account in the tip block's state, by its Merkle path.",
                 "A node can refuse to answer, or answer with an older tip; it cannot make the wallet show what "
                 "the chain does not hold."};
  if (!r.account) {
    const bool backoff = !r.doesNotCheck && inBackoff(r.error);
    if (!r.doesNotCheck) {
      f.retryLine = backoff ? kBackoffText : "The node didn't answer.";
    }
    f.badge = r.doesNotCheck ? views::ProofBadge::DoesNotCheck : views::ProofBadge::NoAnswer;
    f.badgeText = r.doesNotCheck ? "does not check" : backoff ? "backing off" : "no answer";
    f.proofLine = r.doesNotCheck ? "Not proven: " + r.error
                  : backoff      ? std::string(kBackoffText)
                                 : "The node didn't answer (" + r.error + ").";
    f.howProven.push_back(r.doesNotCheck ? "The node's answer did not check: try another node (Network)."
                                         : "No node answered: nothing is said against the account. Read again.");
    return f;
  }
  const auto &a = *r.account;
  f.proven = true;
  f.proofLine = provenText(a.exists ? "proven" : "proven absent", a);
  f.howProven.push_back("This read: " + f.proofLine + ".");
  if (!a.exists) {
    f.badge = views::ProofBadge::Absent;
    f.badgeText = "no account yet";
    f.notes.push_back({"No account has this number yet. If someone is opening it for you, read again once they say "
                       "it is open; if it stays absent, check the number with them.",
                       false});
    return f;
  }
  f.exists = true;
  f.badge = a.tip.fresh ? views::ProofBadge::Proven : views::ProofBadge::Stale;
  f.badgeText = a.tip.fresh ? "proven" : "proven, old tip";
  const auto &w = a.wallet;
  const auto check = net::checkAccountRule(w, held);
  f.native = native(w);
  f.balance = {formatAmount(f.native), nativeUnit, ""};
  f.domain = w.domain;
  for (const auto &[token, amount] : w.mBalances) {
    if (token == pp::ledger::AccountIds::ID_GENESIS || amount == 0) {
      continue;
    }
    f.others.emplace_back(token, amount);
    // An issuer's own token: its balance is minus what it has issued (WIRE_SCHEMA § Custom tokens), shown as issued.
    const bool issues = token == r.id && amount < 0;
    f.tokens.push_back({issues ? formatAmount(magnitude(amount)) : signedAmount(amount), unitOf(token, symbols),
                        issues ? "issued by this account" : ""});
  }
  for (size_t i = 0; i < f.tokens.size() && i < 2; ++i) {
    const auto &t = f.tokens[i];
    f.extra += (i == 0 ? "" : ", ") + t.amount + " " + t.unit + (t.note.empty() ? "" : " issued");
  }
  if (f.tokens.size() > 2) {
    f.extra += ", and " + std::to_string(f.tokens.size() - 2) + " more";
  }
  const std::string holds = check.mine == 0                 ? "this wallet holds none"
                            : check.mine == check.keys      ? (check.keys == 1 ? "this wallet holds it" : "this wallet holds them all")
                                                            : "this wallet holds " + std::to_string(check.mine);
  f.keysLine = std::to_string(w.minSignatures) + " of " + std::to_string(w.publicKeys.size()) + ", " + holds;
  f.keysRow = (check.keys == 1 && check.mine == 1 && w.minSignatures == 1) ? "" : f.keysLine;
  f.renewal = r.renewal;
  f.recovery = w.recovery.hasSet() ? recoveryText(w.recovery) : "";
  f.alert = announcedText(w.recovery, a.tip.epoch, r.epochSeconds,
                          "If you did not ask for it, ask its recovery keys' holders to withdraw it.");
  f.watched = check.watched();
  f.stuck = check.nobodyCanSign();
  f.waits = waitsForAnswer(check, w, followed);
  // WL016: what the vault can sign for decides what the pages offer; the chain still decides what lands. WL015: not
  // for an account asked about and not answered yet.
  const net::AccountOffers offers = net::offersFor(check, f.waits);
  f.canAct = offers.act;
  f.canRecover = offers.recover;
  f.canReceive = offers.receive;
  if (f.waits) {
    f.notes.push_back({"Asked about on Accounts: this account is not as this wallet makes accounts, and keys this "
                       "wallet does not hold may act for it. Keep it or remove it there; until then nothing is "
                       "made for it here.",
                       true});
  }
  if (check.watched()) {
    f.notes.push_back({"Someone else's: it belongs to other keys, and this wallet holds none of them. You can watch "
                       "it, not send from it. If it was opened for you, check the number, and that the card you "
                       "gave was this wallet's key.",
                       false});
  }
  if (check.nobodyCanSign()) {
    f.notes.push_back({"Nobody can sign for it: it needs " + std::to_string(check.minSignatures) + " signatures from " +
                           counted(check.keys, "key", "keys") + ".",
                       true});
  } else if (f.canAct && check.needsOthers()) {
    f.notes.push_back({"This wallet holds " + std::to_string(check.mine) + " of the " +
                           std::to_string(check.minSignatures) +
                           " signatures it needs: what you prepare for it is saved as an operation file for its "
                           "other signers.",
                       false});
  }
  if (check.watched() && check.recoveryMine > 0) {
    f.notes.push_back({"This wallet holds keys of its recovery set: Recovery… acts as that set.", false});
  }
  return f;
}

std::string initialOf(const std::string &name) {
  for (char c : name) {
    if (std::isalnum(static_cast<unsigned char>(c))) {
      return std::string(1, static_cast<char>(std::toupper(static_cast<unsigned char>(c))));
    }
  }
  return "#";
}

std::optional<uint64_t> numberOf(const std::string &typed) {
  if (typed.empty() || !std::all_of(typed.begin(), typed.end(), [](unsigned char c) { return std::isdigit(c); })) {
    return std::nullopt;
  }
  try {
    return std::stoull(typed);
  } catch (...) {
    return std::nullopt;
  }
}

} // namespace

const wallet::FollowedAccount *WalletDesk::followed(uint64_t id) const {
  const auto &accounts = book_.accounts;
  const auto it =
      std::find_if(accounts.begin(), accounts.end(), [&](const wallet::FollowedAccount &a) { return a.id == id; });
  return it == accounts.end() ? nullptr : &*it;
}

std::string WalletDesk::nameOf(uint64_t id) const {
  for (const auto &a : book_.accounts) {
    if (a.id == id) {
      return a.label;
    }
  }
  return "";
}

std::string WalletDesk::rename(uint64_t id, const std::string &label) {
  for (auto &a : book_.accounts) {
    if (a.id == id) {
      const std::string before = a.label;
      a.label = label;
      if (auto saved = save(); !saved) {
        a.label = before;
        return saved.error().message;
      }
      return "";
    }
  }
  return "This wallet does not list that account.";
}

std::string WalletDesk::restore() {
  if (!removed) {
    return "";
  }
  auto &accounts = book_.accounts;
  if (followed(removed->account.id)) {
    removed.reset();
    return "";
  }
  const auto before = accounts;
  accounts.insert(accounts.begin() + std::min(removed->index, accounts.size()), removed->account);
  if (auto saved = save(); !saved) {
    accounts = before;
    return saved.error().message;
  }
  removed.reset();
  return "";
}

std::string WalletDesk::remove(uint64_t id) {
  auto &accounts = book_.accounts;
  const auto before = accounts;
  const auto at = std::find_if(accounts.begin(), accounts.end(), [&](const wallet::FollowedAccount &a) { return a.id == id; });
  const std::optional<Removed> gone =
      at == accounts.end() ? std::nullopt : std::optional<Removed>(Removed{static_cast<size_t>(at - accounts.begin()), *at});
  accounts.erase(std::remove_if(accounts.begin(), accounts.end(),
                                [&](const wallet::FollowedAccount &a) { return a.id == id; }),
                 accounts.end());
  if (auto saved = save(); !saved) {
    accounts = before;
    return saved.error().message;
  }
  if (gone) {
    removed = gone;
  }
  seen.reads.erase(id);
  seen.cannotAct.erase(id);
  seen.proven.erase(id);
  if (selected == id) {
    selected.reset();
  }
  return "";
}

// ---- Accounts: the home ----

void AccountsScreen::bind(ui::DataModelConstructor &model) { views::bindAccountsView(model, view_, *this); }

void AccountsScreen::say(const std::string &error, const std::string &notice) {
  view_.error = error;
  view_.notice = notice;
  refresh();
}

void AccountsScreen::willShow() {
  show();
  if (!desk_.verifier()) {
    view_.tipLine = "No network pinned.";
    say("Pin your network first (Network): the wallet shows nothing it cannot check.");
    return;
  }
  read();
}

void AccountsScreen::show() {
  const auto held = heldKeys(session_);
  view_.yours.clear();
  view_.watching.clear();
  view_.canSend = false;
  view_.canReceive = false;
  view_.tipLine = tip_;
  uint64_t total = 0;
  // Sums of numbers a network gives stop at their type's most instead of wrapping, and the page says "at least".
  bool totalCapped = false;
  std::set<uint64_t> tokensCapped;
  size_t proven = 0;
  size_t unknown = 0;
  std::map<uint64_t, int64_t> tokens;
  view_.sort = order();
  view_.undoLine = desk_.removed ? "Removed account " + std::to_string(desk_.removed->account.id) +
                                       ". It only leaves this wallet's list: the account is unchanged on the chain."
                                 : "";
  auto accounts = desk_.book().accounts;
  orderAccounts(accounts, view_.sort);
  for (const auto &a : accounts) {
    views::AccountRow row;
    row.number = std::to_string(a.id);
    row.name = a.label.empty() ? "Account" : a.label;
    row.initial = initialOf(row.name);
    const auto it = desk_.seen.reads.find(a.id);
    if (it == desk_.seen.reads.end()) {
      row.badgeText = "reading";
      ++unknown;
      view_.yours.push_back(std::move(row));
      continue;
    }
    const AccountFacts f = factsOf(it->second, held, desk_.seen.symbols, &a);
    row.domain = f.domain;
    row.keysLine = f.keysRow;
    row.balance = f.exists ? f.balance : views::Amount{};
    row.extra = f.extra;
    row.badge = f.badge;
    row.badgeText = f.badgeText;
    row.alert = f.alert;
    row.retryLine = f.retryLine;
    if (f.watched) {
      view_.watching.push_back(std::move(row));
      continue;
    }
    if (!f.proven) {
      ++unknown;
    } else if (f.exists && !f.stuck) { // what nobody can sign for is not money anyone can move; its page says so
      total = addCapped(total, f.native, totalCapped);
      ++proven;
      for (const auto &[token, amount] : f.others) {
        if (token != a.id || amount >= 0) { // an issuer's own token: what it has issued, not what it holds
          bool capped = false;
          tokens[token] = addCapped(tokens[token], amount, capped);
          if (capped) {
            tokensCapped.insert(token);
          }
        }
      }
    }
    if (f.canReceive) {
      view_.canReceive = true;
    }
    view_.canSend = view_.canSend || f.canAct;
    view_.yours.push_back(std::move(row));
  }
  const std::string unit = unitOf(pp::ledger::AccountIds::ID_GENESIS, desk_.seen.symbols);
  if (unknown > 0) {
    view_.total = {};
    view_.totalLine = std::string(unknown == 1 ? "An account is" : std::to_string(unknown) + " accounts are") +
                            " not proven yet, so the total is not shown.";
  } else if (proven == 0) {
    view_.total = {};
    view_.totalLine = desk_.book().accounts.empty() ? "Add your account below to see what it holds." : "";
  } else {
    view_.total = {formatAmount(total), unit, ""};
    std::string line = (totalCapped ? "At least this, in " : "in ") + counted(proven, "account", "accounts");
    size_t shown = 0;
    for (const auto &[token, amount] : tokens) {
      if (amount <= 0) {
        continue;
      }
      if (++shown == 1) {
        line += std::string(", and ") + (tokensCapped.count(token) ? "at least " : "") + signedAmount(amount) + " " +
                unitOf(token, desk_.seen.symbols);
      }
    }
    if (shown > 1) {
      line += " and " + std::to_string(shown - 1) + " more " + (shown == 2 ? "token" : "tokens");
    }
    view_.totalLine = line;
  }
  refresh();
}

std::string AccountsScreen::order() const {
  const auto &book = desk_.book();
  const auto it = book.card ? book.accountSort.find(book.card->networkId) : book.accountSort.end();
  return it == book.accountSort.end() ? "added" : it->second;
}

void AccountsScreen::sortBy(const std::string &order) {
  auto &book = desk_.book();
  if (!book.card || (order != "added" && order != "name-asc" && order != "name-desc")) {
    return;
  }
  const auto before = book.accountSort;
  if (order == "added") {
    book.accountSort.erase(book.card->networkId);
  } else {
    book.accountSort[book.card->networkId] = order;
  }
  if (auto saved = desk_.save(); !saved) {
    book.accountSort = before;
    say(saved.error().message);
    return;
  }
  show();
}

void AccountsScreen::keep(AccountRead r, const std::vector<std::string> &held) {
  const uint64_t id = r.id;
  const AccountFacts f = factsOf(r, held, desk_.seen.symbols, desk_.followed(id));
  WalletDesk::Proven kept;
  if (r.account && r.account->exists) {
    kept = {true, "", r.account->wallet.mBalances, desk_.seen.symbols};
  } else {
    kept.why = !r.account ? r.error : "the account does not exist (proven)";
  }
  desk_.remember(id, std::move(kept));
  if (f.proven && !f.canAct) {
    desk_.seen.cannotAct.insert(id);
  } else {
    desk_.seen.cannotAct.erase(id);
  }
  desk_.seen.reads[id] = std::move(r);
}

void AccountsScreen::queueCheck(const AccountRead &r, const std::vector<std::string> &held) {
  const auto *listed = desk_.followed(r.id);
  if (!listed || !r.account || !r.account->exists) {
    return;
  }
  const auto check = net::checkAccountRule(r.account->wallet, held);
  if (!waitsForAnswer(check, r.account->wallet, listed)) {
    return; // someone else's (its page says so), as the wallet opens accounts, or kept as it is
  }
  const std::string shape = net::accountShape(r.account->wallet);
  const std::string named = listed->label.empty() ? "" : " (" + listed->label + ")";
  waiting_.push_back({r.id, "Account " + std::to_string(r.id) + named, shape, checkLines(check)});
}

void AccountsScreen::readOne(uint64_t id, std::function<void(AccountRead *)> done) {
  auto verifier = desk_.verifier();
  if (!verifier) {
    done(nullptr);
    return;
  }
  auto r = std::make_shared<AccountRead>();
  auto symbols = std::make_shared<std::map<uint64_t, std::string>>();
  online_.withChain(
      [verifier, r, symbols, id](net::ChainLink &link) -> std::string {
        *r = readAccount(*verifier, link, id);
        readSymbols(*verifier, link, {*r}, *symbols);
        return "";
      },
      [this, verifier, r, symbols, id, done](const std::string &error) {
        if (verifier != desk_.verifier()) {
          done(nullptr);
          return;
        }
        if (!error.empty() && r->error.empty() && !r->account) {
          r->error = error;
        }
        for (const auto &[token, symbol] : *symbols) {
          desk_.seen.symbols[token] = symbol;
        }
        done(r.get());
      });
}

void AccountsScreen::undoRemove() {
  const std::optional<uint64_t> id = desk_.removed ? std::optional<uint64_t>(desk_.removed->account.id) : std::nullopt;
  if (const std::string error = desk_.restore(); !error.empty()) {
    say(error);
    return;
  }
  show();
  if (id) {
    retry(std::to_string(*id));
  }
}

void AccountsScreen::retry(const std::string &number) {
  const auto id = numberOf(number);
  if (!id || !desk_.followed(*id) || !desk_.verifier() || !reading_.insert(*id).second) {
    return;
  }
  const uint64_t account = *id;
  say("", "Reading account " + number + "…");
  readOne(account, [this, account](AccountRead *r) {
    reading_.erase(account);
    if (!r) {
      // Another network was pinned meanwhile: this read is of the old one.
      if (app_->shown() == this) {
        read();
      }
      return;
    }
    if (desk_.followed(account)) { // not removed while it read
      const auto held = heldKeys(session_);
      waiting_.erase(std::remove_if(waiting_.begin(), waiting_.end(), [&](const Waiting &w) { return w.id == account; }),
                     waiting_.end());
      queueCheck(*r, held);
      keep(std::move(*r), held);
    }
    showCheck();
    show();
    say("", "");
  });
}

void AccountsScreen::read() {
  auto verifier = desk_.verifier();
  if (!verifier || view_.busy) {
    return;
  }
  view_.busy = true;
  say("", desk_.book().accounts.empty() ? "" : "Proving each account from block 0…");
  auto reads = std::make_shared<std::vector<AccountRead>>();
  auto tip = std::make_shared<std::optional<net::VerifiedTip>>();
  auto tipError = std::make_shared<std::string>();
  auto symbols = std::make_shared<std::map<uint64_t, std::string>>();
  std::vector<uint64_t> ids;
  for (const auto &a : desk_.book().accounts) {
    ids.push_back(a.id);
  }
  online_.withChain(
      [verifier, ids, reads, tip, tipError, symbols](net::ChainLink &link) -> std::string {
        auto verifiedTip = verifier->tip(link);
        if (verifiedTip) {
          *tip = verifiedTip.value();
        } else {
          *tipError = verifiedTip.error().message;
        }
        for (uint64_t id : ids) {
          reads->push_back(readAccount(*verifier, link, id));
        }
        readSymbols(*verifier, link, *reads, *symbols);
        return "";
      },
      [this, verifier, ids, reads, tip, tipError, symbols](const std::string &error) {
        view_.busy = false;
        if (verifier != desk_.verifier()) {
          // Another network was pinned meanwhile: this read is of the old one. A show while it ran found the page
          // busy and read nothing, so the new network is read now.
          if (app_->shown() == this) {
            read();
          }
          return;
        }
        const std::string tipWhy = tipError->empty() ? error : *tipError;
        tip_ = *tip ? "Tip: " + tipText(**tip) + "."
                    : inBackoff(tipWhy) ? std::string(kBackoffText) : "Tip not verified: " + tipWhy + ".";
        const auto held = heldKeys(session_);
        for (const auto &[token, symbol] : *symbols) {
          desk_.seen.symbols[token] = symbol;
        }
        // Per account, not cleared whole: an account added while this read ran keeps its own entry.
        for (size_t i = 0; i < ids.size(); ++i) {
          keep(i < reads->size() ? (*reads)[i] : AccountRead{ids[i], std::nullopt, error, false, "", 0}, held);
        }
        // WL015: every account proven with a key of the wallet's, against its own rule; one that breaks it is asked
        // about unless the person accepted it as it is.
        waiting_.clear();
        for (const auto &entry : desk_.seen.reads) {
          queueCheck(entry.second, held);
        }
        showCheck();
        show();
        say(error.empty() ? "" : error + ".");
      });
}

void AccountsScreen::showCheck() {
  view_.check = waiting_.empty() ? views::AccountCheck{}
                                 : views::AccountCheck{waiting_.front().name, waiting_.front().lines};
}

void AccountsScreen::keepChecked() {
  if (waiting_.empty()) {
    return;
  }
  const uint64_t id = waiting_.front().id;
  auto &accounts = desk_.book().accounts;
  const auto before = accounts;
  for (auto &a : accounts) {
    if (a.id == id) {
      a.accepted = waiting_.front().shape; // the shape the page showed
    }
  }
  if (auto saved = desk_.save(); !saved) {
    accounts = before;
    say(saved.error().message);
    return;
  }
  waiting_.erase(waiting_.begin());
  if (const auto it = desk_.seen.reads.find(id); it != desk_.seen.reads.end()) {
    // Kept: what the vault can sign for decides again what the pages offer (WL016).
    const AccountFacts f = factsOf(it->second, heldKeys(session_), desk_.seen.symbols, desk_.followed(id));
    if (f.canAct) {
      desk_.seen.cannotAct.erase(id);
    }
  }
  showCheck();
  show();
  say("", "Kept account " + std::to_string(id) +
              " as it is. This wallet asks again only if its keys or recovery set change.");
}

void AccountsScreen::removeChecked() {
  if (waiting_.empty()) {
    return;
  }
  const uint64_t id = waiting_.front().id;
  if (const std::string error = desk_.remove(id); !error.empty()) {
    say(error);
    return;
  }
  waiting_.erase(waiting_.begin());
  showCheck();
  show();
  say("", "Removed account " + std::to_string(id) + " from this wallet. The account itself is unchanged on the chain.");
}

void AccountsScreen::add() {
  const std::string typed = trimmed(view_.newNumber);
  if (typed.empty()) {
    say("Type the account's number, or its domain (an issuer's symbol).");
    return;
  }
  // The account joins the list whether or not it exists yet (a number about to be opened can be watched); only it is read.
  auto follow = [this, name = trimmed(view_.newName)](uint64_t id) {
    const std::string number = std::to_string(id);
    if (desk_.followed(id)) {
      say("That account is listed already.");
      return;
    }
    auto &accounts = desk_.book().accounts;
    accounts.push_back({id, name});
    if (auto saved = desk_.save(); !saved) {
      accounts.pop_back();
      say(saved.error().message);
      return;
    }
    desk_.removed.reset();
    view_.newNumber.clear();
    view_.newName.clear();
    show();
    if (!desk_.verifier()) {
      say("Pin your network first (Network): the wallet shows nothing it cannot check.");
      return;
    }
    say("", "Reading account " + number + "…");
    if (!reading_.insert(id).second) {
      return;
    }
    readOne(id, [this, id](AccountRead *r) {
      reading_.erase(id);
      if (!r) {
        say("Another network was pinned meanwhile: read again.");
        return;
      }
      if (desk_.followed(id)) { // not removed while it read
        const auto held = heldKeys(session_);
        queueCheck(*r, held);
        keep(std::move(*r), held);
      }
      showCheck();
      show();
      say("", "");
    });
  };
  if (auto id = parseAmount(typed)) {
    follow(id.value());
    return;
  }
  // A domain: the account it names, proven.
  auto verifier = desk_.verifier();
  if (!verifier || adding_) {
    return;
  }
  adding_ = true;
  say("", "Proving which account " + typed + " is…");
  auto found = std::make_shared<uint64_t>(0);
  online_.withChain(
      [verifier, typed, found](net::ChainLink &link) -> std::string {
        auto id = verifier->accountOf(link, typed);
        if (!id) {
          return id.error().message;
        }
        *found = id.value();
        return "";
      },
      [this, verifier, found, follow](const std::string &error) {
        adding_ = false;
        if (verifier != desk_.verifier()) {
          say("Another network was pinned meanwhile: type the domain again.");
          return; // the id is the old network's
        }
        if (!error.empty()) {
          say(error + ".");
          return;
        }
        follow(*found);
      });
}

void AccountsScreen::select(const std::string &number) {
  const auto id = numberOf(number);
  const auto &accounts = desk_.book().accounts;
  if (!id ||
      std::none_of(accounts.begin(), accounts.end(), [&](const wallet::FollowedAccount &a) { return a.id == *id; })) {
    return;
  }
  desk_.selected = *id;
  desk_.removed.reset();
  session_.navigate("account");
}

void AccountsScreen::send() {
  if (!view_.canSend) {
    return;
  }
  desk_.selected.reset(); // Send's picker offers the accounts the vault can send from, the only one taken
  session_.navigate("send");
}

void AccountsScreen::receive() {
  if (!view_.canReceive) {
    return;
  }
  desk_.selected.reset();
  session_.navigate("receive");
}

// ---- One account ----

void AccountScreen::bind(ui::DataModelConstructor &model) { views::bindAccountView(model, view_, *this); }

void AccountScreen::willShow() {
  if (!desk_.selected) {
    session_.navigate("accounts");
    return;
  }
  if (id_ != *desk_.selected || activityVerifier_ != desk_.verifier()) {
    // Another account, or another network pinned since: the steps of the old one end with their round.
    activityVerifier_ = desk_.verifier();
    ++activityRound_;
    activity_.reset();
    shownActivity_.reset();
    activityError_.clear();
  }
  id_ = *desk_.selected;
  view_.renaming = false;
  view_.error.clear();
  view_.notice.clear();
  show();
  showActivity();
  read();
  readActivity();
}

void AccountScreen::readAgain() {
  read();
  readActivity();
}

void AccountScreen::show() {
  const std::string name = desk_.nameOf(id_);
  view_.number = std::to_string(id_);
  view_.name = name.empty() ? "Account" : name;
  const auto it = desk_.seen.reads.find(id_);
  const AccountFacts f = it == desk_.seen.reads.end() ? AccountFacts{} : factsOf(it->second, heldKeys(session_), desk_.seen.symbols, desk_.followed(id_));
  view_.domain = f.domain;
  view_.balance = f.exists ? f.balance : views::Amount{};
  view_.tokens = f.tokens;
  view_.badge = f.badge;
  view_.proofLine = it == desk_.seen.reads.end() ? "Reading…" : f.proofLine;
  view_.howProven = f.howProven;
  view_.keysLine = f.keysLine;
  view_.renewalLine = f.renewal;
  view_.recoveryLine = f.recovery;
  view_.alert = f.alert;
  view_.notes = f.notes;
  view_.watching = f.watched;
  view_.canSend = f.canAct;
  view_.canOpenFor = f.canAct;
  view_.canEvacuate = f.canAct;
  view_.canRecover = f.canRecover;
  view_.canReceive = f.canReceive;
  refresh();
}

void AccountScreen::read() {
  auto verifier = desk_.verifier();
  if (!verifier || view_.busy) {
    return;
  }
  view_.busy = true;
  refresh();
  auto r = std::make_shared<AccountRead>();
  auto symbols = std::make_shared<std::map<uint64_t, std::string>>();
  const uint64_t id = id_;
  online_.withChain(
      [verifier, r, symbols, id](net::ChainLink &link) -> std::string {
        *r = readAccount(*verifier, link, id);
        readSymbols(*verifier, link, {*r}, *symbols);
        return "";
      },
      [this, verifier, r, symbols, id](const std::string &error) {
        view_.busy = false;
        if (verifier != desk_.verifier()) {
          // Another network was pinned meanwhile: this read is of the old one, and a show while it ran read nothing.
          if (app_->shown() == this) {
            read();
          }
          return;
        }
        if (!error.empty() && r->error.empty() && !r->account) {
          r->error = error;
        }
        for (const auto &[token, symbol] : *symbols) {
          desk_.seen.symbols[token] = symbol;
        }
        const AccountFacts f = factsOf(*r, heldKeys(session_), desk_.seen.symbols, desk_.followed(id));
        if (f.proven && !f.canAct) {
          desk_.seen.cannotAct.insert(id);
        } else if (f.proven) {
          desk_.seen.cannotAct.erase(id);
        }
        desk_.seen.reads[id] = std::move(*r);
        if (id == id_) {
          show();
        }
      });
}

void AccountScreen::back() { session_.navigate("accounts"); }

void AccountScreen::go(const std::string &screen, bool allowed) {
  if (!allowed) {
    return;
  }
  desk_.selected = id_;
  session_.navigate(screen);
}

void AccountScreen::remove() {
  if (const std::string error = desk_.remove(id_); !error.empty()) {
    view_.error = error;
    refresh();
    return;
  }
  session_.navigate("accounts");
}

void AccountScreen::rename() {
  view_.renaming = true;
  view_.newName = desk_.nameOf(id_);
  refresh();
}

void AccountScreen::cancelRename() {
  view_.renaming = false;
  refresh();
}

void AccountScreen::saveName() {
  if (const std::string error = desk_.rename(id_, trimmed(view_.newName)); !error.empty()) {
    view_.error = error;
    refresh();
    return;
  }
  view_.renaming = false;
  view_.error.clear();
  show();
}

void AccountScreen::copyNumber() {
  // Plain digits, no grouping: what a payer or another app reads back.
  const std::string number = std::to_string(id_);
  view_.error.clear();
  view_.notice.clear();
  if (!app_->copyText(number)) {
    view_.error = "The system did not take the copy. The number is " + number + ".";
  } else {
    view_.notice = "Copied account number " + number + ".";
  }
  refresh();
}

void AccountScreen::readActivity() {
  auto verifier = desk_.verifier();
  if (!verifier) {
    return;
  }
  const uint64_t round = ++activityRound_; // a read in progress is dropped when its step ends
  activity_.reset();                       // a step of it may still run: it keeps its own
  view_.activityBusy = true;
  activityError_.clear();
  showActivity();
  auto read = std::make_shared<net::ActivityRead>();
  const uint64_t id = id_;
  online_.withChain(
      [verifier, read, id](net::ChainLink &link) -> std::string {
        auto got = verifier->activity(link, id);
        if (!got) {
          return got.error().message;
        }
        *read = std::move(got.value());
        return "";
      },
      [this, read, round](const std::string &error) {
        if (round != activityRound_) {
          return;
        }
        if (!error.empty()) {
          takeActivity(error);
          return;
        }
        activity_ = read;
        walkActivity(round);
      });
}

void AccountScreen::walkActivity(uint64_t round) {
  auto verifier = desk_.verifier();
  if (round != activityRound_ || !activity_) {
    return;
  }
  if (!verifier || !activity_->waiting() || app_->shown() != this) {
    // Done, or the person left the page: the walk stops with it, and opening the page reads again.
    takeActivity("");
    return;
  }
  // One page of blocks a step: the other reads (the account, Send, Receive's watch) go between steps.
  auto read = activity_;
  online_.withChain(
      [verifier, read](net::ChainLink &link) -> std::string {
        auto walked = verifier->walk(link, *read);
        return walked ? "" : walked.error().message;
      },
      [this, round](const std::string &error) {
        if (round != activityRound_) {
          return;
        }
        if (!error.empty()) {
          takeActivity(error);
          return;
        }
        walkActivity(round);
      });
}

void AccountScreen::takeActivity(const std::string &error) {
  view_.activityBusy = false;
  activityError_ = error;
  if (activity_ && activity_->accountId == id_ && !activity_->waiting()) {
    shownActivity_ = ShownActivity{activity_->accountId, activity_->rows,        activity_->both,
                                   activity_->listedFrom, activity_->tipHeight, !activity_->done()};
  }
  showActivity();
}

void AccountScreen::showOlder() {
  auto verifier = desk_.verifier();
  if (!verifier || !view_.canShowOlder || view_.activityBusy || !activity_ || activity_->accountId != id_ ||
      activity_->waiting() || activity_->done()) {
    return;
  }
  const uint64_t round = activityRound_;
  view_.activityBusy = true;
  activityError_.clear();
  showActivity();
  auto read = activity_;
  online_.withChain(
      [verifier, read](net::ChainLink &link) -> std::string {
        auto down = verifier->older(link, *read);
        return down ? "" : down.error().message;
      },
      [this, round](const std::string &error) {
        if (round != activityRound_) {
          return;
        }
        if (!error.empty()) {
          takeActivity(error);
          return;
        }
        walkActivity(round);
      });
}

void AccountScreen::showActivity() {
  view_.activity.clear();
  view_.activityLine.clear();
  view_.activityNote.clear();
  view_.canShowOlder = false;
  const ShownActivity *r = shownActivity_ && shownActivity_->accountId == id_ ? &*shownActivity_ : nullptr;
  std::vector<std::string> notes;
  if (r) {
    auto named = [this, r](uint64_t id) {
      if (id == r->accountId) {
        return std::string("this account");
      }
      const std::string name = desk_.nameOf(id);
      return name.empty() ? std::to_string(id) : name + " (" + std::to_string(id) + ")";
    };
    const std::string nativeUnit = unitOf(pp::ledger::AccountIds::ID_GENESIS, desk_.seen.symbols);
    for (const auto &row : r->rows) {
      views::ActivityRow v;
      v.key = std::to_string(row.height) + "-" + std::to_string(row.index);
      v.when = ago(row.time);
      v.incoming = row.incoming;
      const bool opened = row.type == pp::ledger::Ledger::T_NEW_USER;
      v.counterpart = row.incoming ? (opened ? "opened by " : "from ") + named(row.counterpart)
                                   : (opened ? "opened " : "to ") + named(row.counterpart);
      v.amount = {formatAmount(row.amount), unitOf(row.tokenId, desk_.seen.symbols), ""};
      const std::string words = transferNote(row.meta);
      if (row.incoming) {
        v.note = words;
      } else {
        const std::string fee = "fee " + formatAmount(row.fee) + (nativeUnit.empty() ? "" : " " + nativeUnit);
        v.note = words.empty() ? fee : words + " \xC2\xB7 " + fee;
      }
      v.blockLine = "in block " + formatAmount(row.height) + ", proven";
      v.isFinal = row.final;
      view_.activity.push_back(std::move(v));
    }
    // What each row's proof does not say (a node can leave a transfer out) is the card's caveat, under this line.
    view_.activityLine = std::string(r->both ? "Transfers" : "Transfers to this account") + " in blocks " +
                         formatAmount(r->listedFrom) + " to " + formatAmount(r->tipHeight) +
                         ", as the node listed them. Payments to or from programs are not listed.";
    if (!r->both) {
      notes.push_back("This node lists only what came in: payments from this account are not shown.");
    }
    if (r->rows.empty()) {
      notes.push_back("No transfers in these blocks.");
    }
    // Older blocks are listed from the same read, and only between steps (a step in the background works on it). One
    // stopped part way (the page left, a failed step) is read again from the tip.
    view_.canShowOlder =
        r->more && !view_.activityBusy && activity_ && activity_->accountId == id_ && !activity_->waiting();
  }
  if (!activityError_.empty()) {
    notes.push_back("Could not read the activity: " + activityError_ + ".");
  }
  for (const auto &n : notes) {
    view_.activityNote += (view_.activityNote.empty() ? "" : " ") + n;
  }
  refresh();
}

// ---- Receive ----

namespace {

/** Seconds between reads while watching, and how long watching lasts before it stops by itself. */
constexpr int kWatchEverySeconds = 5;
constexpr int64_t kWatchForSeconds = 15 * 60;

} // namespace

void ReceiveScreen::bind(ui::DataModelConstructor &model) { views::bindReceiveView(model, view_, *this); }

void ReceiveScreen::willShow() {
  ++round_;
  view_.watching = false;
  view_.arrived.clear();
  view_.error.clear();
  view_.choices.clear();
  // The accounts a payer may be given: listed, and whose last read proved them worth receiving into (canReceive).
  // A payment cannot be taken back, so a number not proven yet waits for a proof.
  const auto held = heldKeys(session_);
  size_t unproven = 0;
  for (const auto &a : desk_.book().accounts) {
    const auto it = desk_.seen.reads.find(a.id);
    if (it == desk_.seen.reads.end() || !it->second.account) {
      ++unproven;
      continue;
    }
    if (!factsOf(it->second, held, desk_.seen.symbols, &a).canReceive) {
      continue;
    }
    view_.choices.push_back({std::to_string(a.id), a.label.empty() ? std::to_string(a.id) : a.label});
  }
  std::string chosen;
  if (desk_.selected && std::any_of(view_.choices.begin(), view_.choices.end(), [&](const views::ReceiveChoice &c) {
        return c.number == std::to_string(*desk_.selected);
      })) {
    chosen = std::to_string(*desk_.selected);
  } else if (view_.choices.size() == 1) {
    chosen = view_.choices.front().number;
  }
  view_.number.clear();
  view_.proofLine.clear();
  if (view_.choices.empty()) {
    view_.error = unproven > 0                        ? "No account proven to receive into yet: read again under Accounts."
                  : desk_.book().accounts.empty() ? "No account to receive into yet: add yours under Accounts."
                                                  : "None of these accounts can receive here: see each one's page "
                                                    "under Accounts.";
  }
  if (!chosen.empty()) {
    pick(chosen);
    return;
  }
  refresh();
}

void ReceiveScreen::back() {
  stopWatching();
  session_.navigate(desk_.selected ? "account" : "accounts");
}

void ReceiveScreen::pick(const std::string &number) {
  const auto id = numberOf(number);
  if (!id || std::none_of(view_.choices.begin(), view_.choices.end(),
                          [&](const views::ReceiveChoice &c) { return c.number == number; })) {
    return;
  }
  ++round_;
  id_ = *id;
  view_.number = number;
  const std::string name = desk_.nameOf(id_);
  view_.name = name.empty() ? number : name;
  view_.domain.clear();
  view_.watching = false;
  view_.arrived.clear();
  view_.error.clear();
  view_.proofLine.clear();
  if (const auto it = desk_.seen.reads.find(id_); it != desk_.seen.reads.end() && it->second.account) {
    view_.domain = it->second.account->wallet.domain;
  }
  refresh();
}

void ReceiveScreen::copyNumber() {
  if (view_.number.empty()) {
    return;
  }
  view_.error = app_->copyText(view_.number) ? "" : "The system did not take the copy. The number is " + view_.number + ".";
  refresh();
}

void ReceiveScreen::watch() {
  if (view_.number.empty() || view_.watching) {
    return;
  }
  ++round_;
  view_.watching = true;
  view_.arrived.clear();
  view_.error.clear();
  since_ = now();
  from_.reset();
  fromHeight_ = 0;
  refresh();
  read();
}

void ReceiveScreen::stopWatching() {
  ++round_;
  view_.watching = false;
  refresh();
}

void ReceiveScreen::again() {
  const uint64_t round = round_;
  app_->runInBackground([] { std::this_thread::sleep_for(std::chrono::seconds(kWatchEverySeconds)); },
                        [this, round] {
                          if (round != round_ || !view_.watching) {
                            return;
                          }
                          if (app_->shown() != this) {
                            view_.watching = false; // the person left the page: watching ends with it
                            return;
                          }
                          if (now() - since_ > kWatchForSeconds) {
                            view_.watching = false;
                            view_.proofLine += " Watching stopped after 15 minutes: watch again to go on.";
                            refresh();
                            return;
                          }
                          read();
                        });
}

void ReceiveScreen::read() {
  auto verifier = desk_.verifier();
  if (!verifier) {
    view_.watching = false;
    view_.error = "Pin your network first (Network).";
    refresh();
    return;
  }
  if (busy_) {
    again();
    return;
  }
  busy_ = true;
  const uint64_t round = round_;
  const uint64_t id = id_;
  auto r = std::make_shared<AccountRead>();
  auto symbols = std::make_shared<std::map<uint64_t, std::string>>();
  online_.withChain(
      [verifier, r, symbols, id](net::ChainLink &link) -> std::string {
        *r = readAccount(*verifier, link, id);
        readSymbols(*verifier, link, {*r}, *symbols);
        return "";
      },
      [this, verifier, r, symbols, round, id](const std::string &error) {
        busy_ = false;
        if (round != round_ || !view_.watching || verifier != desk_.verifier()) {
          return;
        }
        for (const auto &[token, symbol] : *symbols) {
          desk_.seen.symbols[token] = symbol;
        }
        if (!r->account || !r->account->exists) {
          // Not proven this time: say so, and try again; nothing is said to have arrived.
          view_.proofLine = "Not proven this time: " +
                            (r->account ? std::string("no account has this number (proven)") : r->error.empty() ? error : r->error) +
                            ". Trying again.";
          refresh();
          again();
          return;
        }
        const auto &a = *r->account;
        // A baseline or a comparison is taken only from a fresh tip, a comparison only from a block above the
        // baseline's (net::watchTake).
        const auto take = net::watchTake(a.tip, a.provenAtBlock,
                                         from_ ? std::optional<uint64_t>(fromHeight_) : std::nullopt, now());
        if (take.kind == net::WatchTake::Kind::NotFresh) {
          view_.proofLine = "Not taken this time. " + take.why + ". Trying again.";
          refresh();
          again();
          return;
        }
        if (take.kind == net::WatchTake::Kind::NotNewer) {
          again();
          return;
        }
        if (const AccountFacts f = factsOf(*r, heldKeys(session_), desk_.seen.symbols, desk_.followed(id)); !f.canReceive) {
          view_.watching = false;
          view_.proofLine.clear();
          view_.error = f.waits ? "This account is asked about on Accounts: answer there before receiving into it."
                                : "Not an account to receive into now: its page says why.";
          desk_.seen.reads[id] = *r;
          refresh();
          return;
        }
        const auto &balances = a.wallet.mBalances;
        if (!from_) { // the first proven read: what arrives is counted from here
          from_ = balances;
          fromHeight_ = a.provenAtBlock;
          view_.proofLine = "Watching from " + formatAmount(native(a.wallet)) + " " +
                            unitOf(pp::ledger::AccountIds::ID_GENESIS, desk_.seen.symbols) + ", " +
                            provenText("proven", a) + ".";
        } else {
          std::vector<std::string> grew;
          for (const auto &[token, amount] : balances) {
            const auto was = from_->find(token);
            const int64_t before = was == from_->end() ? 0 : was->second;
            if (amount > before) {
              const std::string unit = unitOf(token, desk_.seen.symbols);
              // amount > before, so the difference fits a uint64 even where amount - before would not fit an int64.
              const uint64_t more = static_cast<uint64_t>(amount) - static_cast<uint64_t>(before);
              grew.push_back("+" + formatAmount(more) + (unit.empty() ? "" : " " + unit));
            }
          }
          if (!grew.empty()) {
            std::string list;
            for (size_t i = 0; i < grew.size(); ++i) {
              list += (i == 0 ? "" : ", ") + grew[i];
            }
            view_.arrived = list + " arrived since you began watching, " + provenText("proven", a) + ".";
            view_.watching = false; // done: something came
          }
        }
        desk_.seen.reads[id] = *r;
        refresh();
        if (view_.watching) {
          again();
        }
      });
}

// ---- What Send and Evacuate share ----

void WalletAction::bindAction(ui::DataModelConstructor &model) {
  if (auto line = model.RegisterStruct<Line>()) {
    line.RegisterMember("label", &Line::label);
    line.RegisterMember("value", &Line::value);
  }
  model.RegisterArray<std::vector<Line>>();
  model.Bind("from", &from_);
  model.Bind("lines", &lines_);
  model.Bind("signers", &signers_);
  model.Bind("can_send", &canSend_);
  model.Bind("has_pending", &hasPending_);
  model.Bind("error", &error_);
  model.Bind("notice", &notice_);
  model.Bind("busy", &busy_);
  model.BindEventCallback("action_send", &WalletAction::sendIt, this);
  model.BindEventCallback("action_file", &WalletAction::saveFile, this);
  model.BindEventCallback("action_cancel", &WalletAction::cancel, this);
  if (auto choice = model.RegisterStruct<Choice>()) {
    choice.RegisterMember("id", &Choice::id);
    choice.RegisterMember("label", &Choice::label);
  }
  model.RegisterArray<std::vector<Choice>>();
  model.Bind("choices", &choices_);
  model.Bind("pick", &pick_);
  model.BindEventCallback("from_pick", &WalletAction::pickFrom, this);
}

void WalletAction::say(const std::string &error, const std::string &notice) {
  error_ = error;
  notice_ = notice;
  refresh();
}

std::optional<uint64_t> WalletAction::fromAccount() {
  choices_.clear();
  for (const auto &a : desk_.book().accounts) {
    if (!desk_.seen.cannotAct.count(a.id)) {
      choices_.push_back({std::to_string(a.id), a.label.empty() ? formatAmount(a.id)
                                                                : a.label + " (" + formatAmount(a.id) + ")"});
    }
  }
  if (!desk_.selected && choices_.size() == 1) {
    desk_.selected = std::stoull(choices_.front().id);
  }
  if (!desk_.selected) {
    from_ = "none chosen";
    pick_.clear();
    say(choices_.empty() ? "Add your account under Accounts first." : "Choose the account it is made from.");
    return std::nullopt;
  }
  pick_ = std::to_string(*desk_.selected);
  from_ = formatAmount(*desk_.selected);
  for (const auto &a : desk_.book().accounts) {
    if (a.id == *desk_.selected && !a.label.empty()) {
      from_ = a.label + " (" + from_ + ")";
    }
  }
  return desk_.selected;
}

void WalletAction::pickFrom(ui::DataModelHandle, ui::Event &event, const ui::VariantList &) {
  // The select's own value: the bound `pick` may be written after this listener runs.
  pick_ = event.GetParameter<std::string>("value", pick_);
  const auto picked = std::find_if(choices_.begin(), choices_.end(), [&](const Choice &c) { return c.id == pick_; });
  if (busy_ || picked == choices_.end() || (desk_.selected && std::to_string(*desk_.selected) == pick_)) {
    return;
  }
  desk_.selected = std::stoull(picked->id);
  willShow();
}

void WalletAction::clearPending() {
  ++generation_; // a preparation still running belongs to the page that was cleared
  pending_.reset();
  hasPending_ = false;
  canSend_ = false;
  lines_.clear();
  signers_.clear();
}

std::string WalletAction::accountText(uint64_t id, const std::string &domain) {
  for (const auto &a : desk_.book().accounts) {
    if (a.id == id && !a.label.empty()) {
      return a.label + " (" + formatAmount(id) + ")";
    }
  }
  return formatAmount(id) + (domain.empty() ? "" : ", " + domain);
}

void WalletAction::present(pp::ledger::operation::Operation operation, std::optional<net::TransferFacts> facts) {
  lines_.clear();
  const auto keys = session_.vault.keys();
  const auto mine = apps::keysToSign(operation, keys ? keys.value() : std::vector<KeyInfo>{});
  const uint32_t needed = operation.signers.minSignatures;
  if (auto summary = pp::ledger::operation::summarize(operation)) {
    lines_.push_back({"What", summary.value().title});
    if (facts) {
      facts->money = net::moneyOf(operation);
      // A batch's rows are restated only for the one its builder says moves everything; any other keeps the
      // library's own lines.
      if (facts->money.batch && !facts->everything) {
        facts->money.known = false;
      }
    }
    if (facts && facts->money.known) {
      facts->payer = facts->money.from ? accountText(*facts->money.from, "") : "";
      facts->payee = facts->money.to ? accountText(*facts->money.to, facts->payeeDomain) : "";
      facts->needed = needed;
      facts->keys = static_cast<uint32_t>(operation.signers.publicKeys.size());
      facts->held = static_cast<uint32_t>(mine.size());
      facts->deadline = summary.value().validUntil > 0
                            ? pp::ledger::utl::formatTimestampLocal(summary.value().validUntil)
                            : "";
      for (const auto &[label, value] : net::confirmationLines(*facts)) {
        lines_.push_back({label, value});
      }
    }
    // The summary's own To, Amount and Fee lines are dropped by label: if the library renames them they show twice,
    // which is safe; do not tighten this into a silent drop.
    // The record's own From, Account and Funded by lines stay, so a payer or receiver that differs would show; a
    // batch's lines list every transfer.
    const bool restated = facts && facts->money.known && !facts->everything;
    for (const auto &[label, value] : summary.value().lines) {
      const bool same = label == "To" || label == "Amount" || label == "Fee";
      if (!(restated && same)) {
        lines_.push_back({label, value});
      }
    }
  }
  canSend_ = mine.size() >= needed;
  signers_ = "It needs " + std::to_string(needed) + " of " + signersAre_ + " " +
             std::to_string(operation.signers.publicKeys.size()) + " keys; this wallet holds " +
             std::to_string(mine.size()) + "." +
             (canSend_ ? "" : " Save it as an operation file for the account's other holders to sign.");
  pending_ = std::move(operation);
  hasPending_ = true;
  refresh();
}

void WalletAction::sendIt(ui::DataModelHandle, ui::Event &, const ui::VariantList &) {
  if (!pending_ || !canSend_ || busy_) {
    return;
  }
  pp::ledger::operation::Operation operation = *pending_;
  const auto keys = session_.vault.keys();
  const auto mine = apps::keysToSign(operation, keys ? keys.value() : std::vector<KeyInfo>{});
  for (size_t i = 0; i < mine.size() && i < operation.signers.minSignatures; ++i) {
    if (auto signedIt = apps::signWithVault(session_.vault, mine[i].id, operation); !signedIt) {
      say(signedIt.error().message);
      return;
    }
  }
  busy_ = true;
  say("", "Sending…");
  willSend(operation);
  session_.submit(operation, [this](const ui_host::Session::SubmitProgress &progress) {
    if (progress.failed) {
      busy_ = false;
      sendFailed(progress);
      say(progress.status);
      return;
    }
    if (!progress.done) {
      say("", progress.status);
      return;
    }
    busy_ = false;
    clearPending();
    say("", "In a block. Proving the account again…");
    landed(progress);
    afterSent();
  });
}

void WalletAction::saveFile(ui::DataModelHandle, ui::Event &, const ui::VariantList &) {
  if (!pending_) {
    return;
  }
  const pp::ledger::operation::Operation operation = *pending_;
  app_->chooseFileToSave(ui_host::kNewOperationFiles, "operation.ppop",
                         [this, operation](std::optional<std::string> path) {
    if (!path) {
      return;
    }
    if (auto saved = pp::ledger::operation::save(operation, *path); !saved) {
      say(saved.error().message);
      return;
    }
    clearPending();
    say("", "Saved: sign it, and hand a copy to each of the account's other holders.");
    made_(*path);
  });
}

void WalletAction::cancel(ui::DataModelHandle, ui::Event &, const ui::VariantList &) {
  clearPending();
  say("", "Nothing sent.");
}

// ---- Send ----

void WalletSendScreen::bind(ui::DataModelConstructor &model) {
  bindAction(model);
  model.Bind("balance", &balance_);
  model.Bind("to", &to_);
  model.Bind("amount", &amount_);
  if (auto option = model.RegisterStruct<net::TokenOption>()) {
    option.RegisterMember("value", &net::TokenOption::value);
    option.RegisterMember("label", &net::TokenOption::label);
  }
  model.RegisterArray<std::vector<net::TokenOption>>();
  model.Bind("token", &token_);
  model.Bind("token_options", &tokenOptions_);
  model.Bind("token_note", &tokenNote_);
  model.Bind("request", &request_);
  model.Bind("paid_before", &paidBefore_);
  model.Bind("pay_again", &payAgain_);
  model.BindEventCallback("send_prepare", &WalletSendScreen::prepare, this);
  model.BindEventCallback("pay_read", &WalletSendScreen::payRequest, this);
}

void WalletSendScreen::willShow() {
  clearPending();
  paying_.reset();
  paidBefore_.clear();
  payAgain_ = false;
  balance_.clear();
  token_ = "0";
  const bool chosen = fromAccount().has_value(); // may pick the wallet's only account, which the options need
  offerTokens();
  if (chosen) {
    say("", "Who it goes to, and how much: the wallet checks both against the chain, proven, before you send.");
  }
}

void WalletSendScreen::offerTokens() {
  const auto from = desk_.selected;
  const WalletDesk::Proven *proven = from ? desk_.proven(*from) : nullptr;
  if (proven && proven->read) {
    tokenOptions_ = net::tokenOptions(proven->balances, proven->symbols, from);
    tokenNote_.clear();
  } else {
    tokenOptions_ = net::tokenOptions({}, {});
    tokenNote_ = !from ? "Choose the account it is sent from, above." : !proven
                         ? "Only the native token is offered: the account's balances have not been read yet (open Accounts)."
                         : "Only the native token is offered: the account's balances could not be read (" + proven->why +
                               ").";
  }
  if (std::none_of(tokenOptions_.begin(), tokenOptions_.end(),
                   [&](const net::TokenOption &o) { return o.value == token_; })) {
    token_ = tokenOptions_.front().value;
  }
}

void WalletSendScreen::prepare(ui::DataModelHandle, ui::Event &, const ui::VariantList &) {
  paying_.reset(); // a plain send pays no request
  paidBefore_.clear();
  payAgain_ = false;
  const auto from = fromAccount();
  auto verifier = desk_.verifier();
  if (!from || !verifier || busy_) {
    return;
  }
  const std::string toTyped = trimmed(to_);
  // "0" is the dropdown's native token; a number or symbol typed elsewhere is resolved below.
  const std::string tokenTyped = trimmed(token_) == "0" ? "" : trimmed(token_);
  auto amount = parseAmount(amount_);
  if (toTyped.empty() || !amount || amount.value() == 0) {
    say("Type the account it goes to (its number or its domain) and an amount above 0.");
    return;
  }
  busy_ = true;
  say("", "Proving both accounts, and making the transfer…");
  auto made = std::make_shared<pp::ledger::operation::Operation>();
  auto balance = std::make_shared<std::string>();
  auto facts = std::make_shared<net::TransferFacts>();
  const Ticket ticket = this->ticket();
  const uint64_t fromId = *from;
  const uint64_t value = amount.value();
  online_.withChain(
      [verifier, made, balance, facts, fromId, toTyped, tokenTyped, value](net::ChainLink &link) -> std::string {
        auto toId = verifier->accountOf(link, toTyped);
        if (!toId) {
          return "The account it goes to: " + toId.error().message;
        }
        // A token is its issuer's account: its number, or its symbol (the native token's is the genesis
        // account's domain).
        uint64_t token = pp::ledger::AccountIds::ID_GENESIS;
        if (!tokenTyped.empty()) {
          auto tokenId = verifier->accountOf(link, tokenTyped);
          if (!tokenId) {
            return "The token: " + tokenId.error().message;
          }
          token = tokenId.value();
        }
        auto source = verifier->account(link, fromId);
        if (!source) {
          return "Your account could not be proven: " + source.error().message;
        }
        if (!source.value().exists) {
          return "Your account does not exist (proven)";
        }
        *balance = formatAmount(native(source.value().wallet));
        facts->payerNative = native(source.value().wallet);
        facts->payerToken = held(source.value().wallet, token);
        facts->issues = token != pp::ledger::AccountIds::ID_GENESIS && net::issuesToken(fromId, token);
        auto target = verifier->account(link, toId.value());
        if (!target) {
          return "The account it goes to could not be proven: " + target.error().message;
        }
        if (auto fresh = net::requireFresh(target.value().tip, std::time(nullptr)); !fresh) {
          return fresh.error().message;
        }
        if (!target.value().exists) {
          return "Account " + formatAmount(toId.value()) + " does not exist (proven): check the number";
        }
        facts->payeeDomain = target.value().wallet.domain;
        facts->payeeToken = held(target.value().wallet, token);
        if (auto issuer = verifier->account(link, token);
            issuer && net::requireFresh(issuer.value().tip, std::time(nullptr))) {
          facts->symbol = issuer.value().wallet.domain;
        }
        auto state = net::provenState(link, source.value());
        auto chain = verifier->chain(link);
        if (!state || !chain) {
          return state ? chain.error().message : state.error().message;
        }
        pp::ledger::Ledger::TxDefault probe;
        probe.fromWalletId = fromId;
        pp::ledger::Ledger::Record record;
        record.type = pp::ledger::Ledger::T_DEFAULT;
        record.data = pp::ledger::utl::binaryPack(probe);
        auto fee = net::minimumFee(chain.value(), record);
        if (!fee) {
          return fee.error().message;
        }
        auto op = net::makeSend(chain.value(), net::signersOf(source.value()), state.value(), toId.value(), token,
                                value, fee.value(), {now(), 3600, ""});
        if (!op) {
          return op.error().message;
        }
        *made = std::move(op.value());
        return "";
      },
      [this, made, balance, facts, ticket](const std::string &error) {
        busy_ = false;
        if (!current(ticket)) {
          return; // the screen was shown again or another account chosen meanwhile
        }
        balance_ = *balance;
        if (!error.empty()) {
          say(error + ".");
          return;
        }
        present(*made, *facts);
        say("", "Check it. It is valid for an hour.");
      });
}

void WalletSendScreen::payRequest(ui::DataModelHandle, ui::Event &, const ui::VariantList &) {
  const auto from = fromAccount();
  auto verifier = desk_.verifier();
  if (!from || !verifier || busy_) {
    return;
  }
  const std::string network = verifier->card().networkId;
  const net::PastedRequest read = net::readPastedRequest(request_, network);
  if (!read.request) {
    say(read.why);
    return;
  }
  const pp::core::PayRequest request = *read.request;
  paying_.reset();
  paidBefore_.clear();
  payAgain_ = false;
  if (request.expires_at / 1000 <= now()) {
    say("This request ended at " + pp::ledger::utl::formatTimestampLocal(request.expires_at / 1000) +
        ": ask for a new one.");
    return;
  }
  busy_ = true;
  say("", "Proving your account and the one it pays, and making the payment…");
  auto made = std::make_shared<pp::ledger::operation::Operation>();
  auto balance = std::make_shared<std::string>();
  auto facts = std::make_shared<net::TransferFacts>();
  auto fee = std::make_shared<uint64_t>(0);
  const Ticket ticket = this->ticket();
  const uint64_t fromId = *from;
  online_.withChain(
      [verifier, made, balance, facts, fee, fromId, request](net::ChainLink &link) -> std::string {
        auto source = verifier->account(link, fromId);
        if (!source) {
          return "Your account could not be proven: " + source.error().message;
        }
        if (!source.value().exists) {
          return "Your account does not exist (proven)";
        }
        *balance = formatAmount(native(source.value().wallet));
        facts->payerNative = facts->payerToken = native(source.value().wallet);
        auto target = verifier->account(link, request.pay_to);
        if (!target) {
          return "The account it pays could not be proven: " + target.error().message;
        }
        if (auto fresh = net::requireFresh(target.value().tip, std::time(nullptr)); !fresh) {
          return fresh.error().message;
        }
        if (!target.value().exists) {
          return "Account " + formatAmount(request.pay_to) + ", which the request pays, does not exist (proven)";
        }
        facts->payeeDomain = target.value().wallet.domain;
        facts->payeeToken = native(target.value().wallet);
        auto state = net::provenState(link, source.value());
        auto chain = verifier->chain(link);
        if (!state || !chain) {
          return state ? chain.error().message : state.error().message;
        }
        // The fee of this transfer, its reference included.
        pp::ledger::Ledger::TxDefault probe;
        probe.fromWalletId = fromId;
        probe.toWalletId = request.pay_to;
        probe.amount = request.amount;
        probe.meta = request.reference;
        pp::ledger::Ledger::Record record;
        record.type = pp::ledger::Ledger::T_DEFAULT;
        record.data = pp::ledger::utl::binaryPack(probe);
        auto least = net::minimumFee(chain.value(), record);
        if (!least) {
          return least.error().message;
        }
        *fee = least.value();
        auto op = net::makePayment(chain.value(), net::signersOf(source.value()), state.value(), request, *fee, now());
        if (!op) {
          return op.error().message;
        }
        *made = std::move(op.value());
        return "";
      },
      [this, made, balance, facts, fee, request, fromId, network, ticket](const std::string &error) {
        busy_ = false;
        if (!current(ticket)) {
          return;
        }
        balance_ = *balance;
        if (!error.empty()) {
          say(error + ".");
          return;
        }
        auto tx = pp::ledger::utl::binaryUnpack<pp::ledger::Ledger::TxDefault>(made->record.data);
        wallet::PaidRequest paying;
        paying.network = network;
        paying.payTo = request.pay_to;
        paying.reference = request.reference;
        paying.from = fromId;
        paying.amount = request.amount;
        paying.fee = *fee;
        paying.idempotentId = tx ? tx.value().idempotentId : 0;
        if (auto window = net::recordWindow(made->record);
            window && window.value().second != std::numeric_limits<int64_t>::max()) {
          paying.validUntil = window.value().second;
        }
        paying_ = std::move(paying);
        // Sent from this wallet before (what a request asks is its sender's word): said before anything is sent.
        if (const auto earlier = desk_.book().paidFor(network, request.pay_to, request.reference)) {
          paidBefore_ = wallet::paidBeforeNote(*earlier, now());
          payAgain_ = earlier->counts();
        }
        present(*made, *facts);
        // The request as it reads (PAYMENT.md: the five fields, the fee on top), after the transfer's network (the summary's
        // line, which makePayment checked is the request's).
        const std::vector<Line> asked = {
            {"Amount asked", formatAmount(request.amount)},
            {"Reference", request.reference},
            {"Request ends", pp::ledger::utl::formatTimestampLocal(request.expires_at / 1000)},
        };
        auto network = std::find_if(lines_.begin(), lines_.end(), [](const Line &l) { return l.label == "Network"; });
        lines_.insert(network != lines_.end() ? network + 1 : lines_.begin() + (lines_.empty() ? 0 : 1), asked.begin(),
                      asked.end());
        say("", payAgain_ ? "Sent from this wallet before: read the note above before you pay it again."
                          : "Check it against what you were asked to pay. Sent again, it is the same payment: it is "
                            "paid once.");
      });
}

void WalletSendScreen::willSend(const pp::ledger::operation::Operation &operation) {
  auto tx = pp::ledger::utl::binaryUnpack<pp::ledger::Ledger::TxDefault>(operation.record.data);
  if (!paying_ || !tx || tx.value().idempotentId != paying_->idempotentId) {
    sending_.reset();
    return; // a plain send, or not the payment the request was read for
  }
  wallet::PaidRequest attempt = *paying_;
  attempt.sentAt = now();
  sending_ = Sending{attempt.idempotentId, desk_.book().sending(attempt)};
  keepBook("The payment is going, but the wallet could not keep a note of it");
  // The person chose to send it: sent again, it is this same payment, paid once.
  paidBefore_.clear();
  payAgain_ = false;
}

void WalletSendScreen::landed(const ui_host::Session::SubmitProgress &progress) {
  if (sending_ && desk_.book().inBlock(sending_->idempotentId, progress.block)) {
    keepBook("The payment is in a block, but the wallet could not note that");
  }
  sending_.reset();
  paying_.reset();
}

void WalletSendScreen::sendFailed(const ui_host::Session::SubmitProgress &progress) {
  if (!sending_) {
    return;
  }
  using Failure = ui_host::Session::SubmitProgress::Failure;
  auto &book = desk_.book();
  switch (progress.failure) {
  case Failure::NothingSent:
    book.neverLeft(sending_->idempotentId, sending_->before);
    break;
  case Failure::Refused:
    book.refused(sending_->idempotentId);
    break;
  case Failure::DidNotLand:
    book.neverLanded(sending_->idempotentId);
    break;
  case Failure::Unknown:
    break; // kept as sent, not seen in a block: it may yet land
  }
  if (progress.failure != Failure::Unknown) {
    keepBook("The wallet could not note what came of the payment");
  }
  sending_.reset(); // paying_ stays with the pending payment: sent again, it is kept again
}

void WalletSendScreen::keepBook(const std::string &what) {
  if (auto saved = desk_.save(); !saved) {
    say(what + ": " + saved.error().message + ". Pasting this request again may not warn you.");
  }
}

void WalletSendScreen::afterSent() {
  const auto from = fromAccount();
  auto verifier = desk_.verifier();
  if (!from || !verifier) {
    return;
  }
  auto proven = std::make_shared<std::optional<net::VerifiedAccount>>();
  const uint64_t id = *from;
  online_.withChain(
      [verifier, proven, id](net::ChainLink &link) -> std::string {
        auto account = verifier->account(link, id);
        if (!account) {
          return account.error().message;
        }
        *proven = account.value();
        return "";
      },
      [this, verifier, proven, id](const std::string &error) {
        if (!error.empty() || !*proven) {
          say("", "Sent and in a block. Reading it back, proven, failed for now: " + error + ".");
          return;
        }
        if (verifier != desk_.verifier()) {
          say("", "Sent and in a block, on the network pinned before this one.");
          return; // its balances are of the old network: nothing is kept from them
        }
        balance_ = formatAmount(native((*proven)->wallet));
        if (const auto *earlier = desk_.proven(id)) {
          WalletDesk::Proven kept = *earlier;
          kept.read = (*proven)->exists;
          kept.balances = (*proven)->wallet.mBalances;
          desk_.remember(id, std::move(kept));
          offerTokens();
        }
        to_.clear();
        amount_.clear();
        say("", "Sent. Proven at block " + formatAmount((*proven)->provenAtBlock) + ": the account holds " + balance_ +
                    ".");
      });
}

// ---- Evacuate ----

void EvacuateScreen::bind(ui::DataModelConstructor &model) {
  bindAction(model);
  model.Bind("holds", &holds_);
  model.Bind("move_to", &moveTo_);
  model.BindEventCallback("evac_keys", &EvacuateScreen::replaceKeys, this);
  model.BindEventCallback("evac_move", &EvacuateScreen::moveAll, this);
}

void EvacuateScreen::willShow() {
  clearPending();
  holds_.clear();
  if (fromAccount()) {
    say("", "If a key of this account may have leaked — through a plugin, a lost device — act before anyone else "
            "does: replace its keys, or move everything it holds to another account of yours.");
  }
}

void EvacuateScreen::replaceKeys(ui::DataModelHandle, ui::Event &, const ui::VariantList &) {
  const auto from = fromAccount();
  auto verifier = desk_.verifier();
  if (!from || !verifier || busy_) {
    return;
  }
  // The new key, made here: whoever has the old ones never sees it.
  auto key = session_.vault.generateKey("account " + std::to_string(*from) + ", new key (evacuation)", Role::Owner);
  if (!key) {
    say(key.error().message);
    return;
  }
  busy_ = true;
  say("", "Proving the account, and making the key replacement…");
  auto made = std::make_shared<pp::ledger::operation::Operation>();
  auto facts = std::make_shared<net::TransferFacts>();
  const Ticket ticket = this->ticket();
  const uint64_t id = *from;
  const std::string newKey = key.value().publicKey;
  online_.withChain(
      [verifier, made, facts, id, newKey](net::ChainLink &link) -> std::string {
        auto account = verifier->account(link, id);
        if (!account || !account.value().exists) {
          return account ? "The account does not exist (proven)" : account.error().message;
        }
        auto state = net::provenState(link, account.value());
        auto chain = verifier->chain(link);
        if (!state || !chain) {
          return state ? chain.error().message : state.error().message;
        }
        facts->payerNative = native(account.value().wallet);
        const auto signers = net::signersOf(account.value());
        auto fee = net::keyReplacementFee(chain.value(), signers, state.value(), {newKey}, 1);
        if (!fee) {
          return fee.error().message;
        }
        auto op = net::makeKeyReplacement(chain.value(), signers, state.value(), {newKey}, 1, fee.value(),
                                          {now(), 3600, "evacuation: a new key"});
        if (!op) {
          return op.error().message;
        }
        *made = std::move(op.value());
        return "";
      },
      [this, made, facts, newKey, ticket](const std::string &error) {
        busy_ = false;
        if (!current(ticket)) {
          return;
        }
        if (!error.empty()) {
          say(error + ". The new key stays in the vault, unused.");
          return;
        }
        present(*made, *facts);
        say("", "From now on only the new key (" + pp::ledger::operation::fingerprint(newKey) +
                    ", in this wallet) signs for the account. Back the vault up once it is done.");
      });
}

void EvacuateScreen::moveAll(ui::DataModelHandle, ui::Event &, const ui::VariantList &) {
  const auto from = fromAccount();
  auto verifier = desk_.verifier();
  if (!from || !verifier || busy_) {
    return;
  }
  const std::string toTyped = trimmed(moveTo_);
  if (toTyped.empty()) {
    say("Type the number (or domain) of another account of yours, whose keys never were where the leak was.");
    return;
  }
  busy_ = true;
  say("", "Proving both accounts, and making the transfers…");
  auto made = std::make_shared<pp::ledger::operation::Operation>();
  auto facts = std::make_shared<net::TransferFacts>();
  const Ticket ticket = this->ticket();
  const uint64_t id = *from;
  online_.withChain(
      [verifier, made, facts, id, toTyped](net::ChainLink &link) -> std::string {
        auto resolved = verifier->accountOf(link, toTyped);
        if (!resolved) {
          return "The account it goes to: " + resolved.error().message;
        }
        const uint64_t toId = resolved.value();
        if (toId == id) {
          return "Move it to another account of yours";
        }
        auto account = verifier->account(link, id);
        if (!account || !account.value().exists) {
          return account ? "The account does not exist (proven)" : account.error().message;
        }
        auto target = verifier->account(link, toId);
        if (!target) {
          return target.error().message;
        }
        if (auto fresh = net::requireFresh(target.value().tip, std::time(nullptr)); !fresh) {
          return fresh.error().message;
        }
        if (!target.value().exists) {
          return "Account " + formatAmount(toId) + " does not exist (proven)";
        }
        facts->everything = true; // makeMoveAll below: one transfer per token, all to toId
        facts->payerNative = facts->payerToken = native(account.value().wallet);
        facts->payeeDomain = target.value().wallet.domain;
        facts->payeeToken = native(target.value().wallet);
        auto state = net::provenState(link, account.value());
        auto chain = verifier->chain(link);
        if (!state || !chain) {
          return state ? chain.error().message : state.error().message;
        }
        auto op = net::makeMoveAll(chain.value(), net::signersOf(account.value()), state.value(), toId,
                                   {now(), 3600, "evacuation: everything moved"});
        if (!op) {
          return op.error().message;
        }
        *made = std::move(op.value());
        return "";
      },
      [this, made, facts, ticket](const std::string &error) {
        busy_ = false;
        if (!current(ticket)) {
          return;
        }
        if (!error.empty()) {
          say(error + ".");
          return;
        }
        present(*made, *facts);
        say("", "Everything it holds goes, the native token last less the fees. With nothing left for its "
                "renewal, the account ends at its next one.");
      });
}

void EvacuateScreen::afterSent() {
  const auto from = fromAccount();
  auto verifier = desk_.verifier();
  if (!from || !verifier) {
    return;
  }
  auto proven = std::make_shared<std::optional<net::VerifiedAccount>>();
  const uint64_t id = *from;
  online_.withChain(
      [verifier, proven, id](net::ChainLink &link) -> std::string {
        auto account = verifier->account(link, id);
        if (!account) {
          return account.error().message;
        }
        *proven = account.value();
        return "";
      },
      [this, proven](const std::string &error) {
        if (!error.empty() || !*proven) {
          say("", "Done and in a block. Reading it back, proven, failed for now: " + error + ".");
          return;
        }
        const auto &w = (*proven)->wallet;
        holds_ = formatAmount(native(w)) + " native; " + std::to_string(w.minSignatures) + " of " +
                 std::to_string(w.publicKeys.size()) + " keys";
        moveTo_.clear();
        say("", "Done. Proven at block " + formatAmount((*proven)->provenAtBlock) + ": the account holds " + holds_ +
                    ". Back the vault up now.");
      });
}

// ---- Open an account for someone ----

void OpenAccountScreen::bind(ui::DataModelConstructor &model) {
  bindAction(model);
  model.Bind("owner", &owner_);
  model.Bind("owner_fingerprint", &ownerFingerprint_);
  model.Bind("number", &number_);
  model.Bind("amount", &amount_);
  model.Bind("total", &total_);
  model.Bind("opened", &opened_);
  model.BindEventCallback("open_card", &OpenAccountScreen::chooseCard, this);
  model.BindEventCallback("open_pick", &OpenAccountScreen::pickNumber, this);
  model.BindEventCallback("open_prepare", &OpenAccountScreen::prepare, this);
  model.BindEventCallback("open_copy", &OpenAccountScreen::copyNumber, this);
  model.Bind("own_key", &ownKey_);
  model.Bind("can_add", &canAdd_);
  model.BindEventCallback("open_add", &OpenAccountScreen::addOpened, this);
}

void OpenAccountScreen::willShow() {
  clearPending();
  total_.clear();
  if (fromAccount()) {
    say("", "Their key card, a number for the account and what it starts with: the account is theirs, opened and "
            "funded from yours.");
  }
}

void OpenAccountScreen::chooseCard(ui::DataModelHandle, ui::Event &, const ui::VariantList &) {
  app_->chooseFileToOpen(ui_host::kKeyCardFiles, [this](std::optional<std::string> path) {
    if (!path) {
      return;
    }
    auto card = loadKeyCard(*path);
    if (!card) {
      say(card.error().message);
      return;
    }
    key_ = card.value().publicKey;
    owner_ = card.value().name.empty() ? "their key" : card.value().name;
    ownerFingerprint_ = pp::ledger::operation::fingerprint(key_);
    const auto keys = session_.vault.keys();
    ownKey_ = keys && std::any_of(keys.value().begin(), keys.value().end(),
                                  [&](const KeyInfo &k) { return k.publicKey == key_; });
    canAdd_ = false;
    if (ownKey_) {
      say("", "That key is in this wallet: the account will be yours, for that key alone.");
      return;
    }
    say("", "Check the fingerprint with " + owner_ + " (by phone or in person): the account will be that key's alone.");
  });
}

void OpenAccountScreen::pickNumber(ui::DataModelHandle, ui::Event &, const ui::VariantList &) {
  if (busy_) {
    return;
  }
  busy_ = true;
  say("", "Looking for a free number…");
  auto picked = std::make_shared<uint64_t>(0);
  online_.withChain(
      [picked](net::ChainLink &link) -> std::string {
        // Ten digits, from 2^30: short enough to read out, wide enough to find one free.
        constexpr uint64_t kSpan = pp::ledger::AccountIds::ID_FIRST_USER;
        for (int attempt = 0; attempt < 8; ++attempt) {
          uint64_t r = 0;
          randombytes_buf(&r, sizeof(r));
          const uint64_t id = pp::ledger::AccountIds::ID_FIRST_USER + r % kSpan;
          if (!link.account(id)) { // not on chain: free
            *picked = id;
            return "";
          }
        }
        return "No free number found: try again";
      },
      [this, picked](const std::string &error) {
        busy_ = false;
        if (error.empty()) {
          number_ = std::to_string(*picked);
        }
        say(error.empty() ? "" : error + ".");
      });
}

void OpenAccountScreen::prepare(ui::DataModelHandle, ui::Event &, const ui::VariantList &) {
  const auto from = fromAccount();
  auto verifier = desk_.verifier();
  if (!from || !verifier || busy_) {
    return;
  }
  opened_.clear();
  openedId_.clear();
  if (key_.empty()) {
    say("Choose their key card first: the account will be that key's alone.");
    return;
  }
  auto id = parseAmount(number_);
  if (!id || !net::isUserId(id.value())) {
    say("Type the new account's number (from " + formatAmount(pp::ledger::AccountIds::ID_FIRST_USER) +
        " up), or pick a free one.");
    return;
  }
  auto amount = parseAmount(amount_);
  if (!amount) {
    say("Type what the account starts with (0 is allowed: then it holds nothing to pay its renewals).");
    return;
  }
  busy_ = true;
  say("", "Proving your account, checking the number is free, and making the account…");
  auto made = std::make_shared<pp::ledger::operation::Operation>();
  auto fee = std::make_shared<uint64_t>(0);
  auto facts = std::make_shared<net::TransferFacts>();
  const Ticket ticket = this->ticket();
  const uint64_t fromId = *from;
  const uint64_t idValue = id.value();
  const uint64_t value = amount.value();
  const std::string key = key_;
  online_.withChain(
      [verifier, made, fee, facts, fromId, idValue, value, key](net::ChainLink &link) -> std::string {
        auto source = verifier->account(link, fromId);
        if (!source) {
          return "Your account could not be proven: " + source.error().message;
        }
        if (!source.value().exists) {
          return "Your account does not exist (proven)";
        }
        facts->payerNative = facts->payerToken = native(source.value().wallet);
        auto target = verifier->account(link, idValue);
        if (!target) {
          return "Whether account " + formatAmount(idValue) + " is free could not be proven: " + target.error().message;
        }
        if (auto fresh = net::requireFresh(target.value().tip, std::time(nullptr)); !fresh) {
          return fresh.error().message;
        }
        if (target.value().exists) {
          return "Account " + formatAmount(idValue) + " exists already (proven): pick another number";
        }
        auto state = net::provenState(link, source.value());
        auto chain = verifier->chain(link);
        if (!state || !chain) {
          return state ? chain.error().message : state.error().message;
        }
        auto least = net::newAccountFee(chain.value(), {key}, 1);
        if (!least) {
          return least.error().message;
        }
        auto op = net::makeUserAccount(chain.value(), net::signersOf(source.value()), state.value(), idValue, key,
                                       value, least.value(), {now(), 3600, ""});
        if (!op) {
          return op.error().message;
        }
        *fee = least.value();
        *made = std::move(op.value());
        return "";
      },
      [this, made, fee, facts, idValue, value, ticket](const std::string &error) {
        busy_ = false;
        if (!current(ticket)) {
          return;
        }
        if (!error.empty()) {
          say(error + ".");
          return;
        }
        sending_ = idValue;
        total_ = formatAmount(value + *fee);
        present(*made, *facts);
        lines_.push_back({"It belongs to", (ownKey_ ? "your key " + owner_ + ", in this wallet," : owner_ + "'s key") +
                                               " alone (" + ownerFingerprint_ + ")"});
        say("", "");
      });
}

void OpenAccountScreen::afterSent() {
  auto verifier = desk_.verifier();
  const uint64_t id = sending_;
  if (!verifier || id == 0) {
    return;
  }
  auto proven = std::make_shared<std::optional<net::VerifiedAccount>>();
  online_.withChain(
      [verifier, proven, id](net::ChainLink &link) -> std::string {
        auto account = verifier->account(link, id);
        if (!account) {
          return account.error().message;
        }
        *proven = account.value();
        return "";
      },
      [this, proven, id](const std::string &error) {
        if (!error.empty() || !*proven || !(*proven)->exists) {
          say("", "Sent and in a block. Proving account " + formatAmount(id) + " failed for now" +
                      (error.empty() ? "" : ": " + error) + ".");
          return;
        }
        openedId_ = std::to_string(id);
        opened_ = formatAmount(id);
        number_.clear();
        amount_.clear();
        total_.clear();
        const auto &accounts = desk_.book().accounts;
        canAdd_ = ownKey_ && std::none_of(accounts.begin(), accounts.end(),
                                          [&](const wallet::FollowedAccount &a) { return a.id == id; });
        say("", "Opened. Account " + opened_ + " is proven at block " + formatAmount((*proven)->provenAtBlock) +
                    ", holding " + formatAmount(native((*proven)->wallet)) + "." +
                    (ownKey_ ? " Its key is in this wallet: add it to your accounts here."
                             : " Give " + owner_ + " its number: they add it under Accounts."));
      });
}

void OpenAccountScreen::copyNumber(ui::DataModelHandle, ui::Event &, const ui::VariantList &) {
  if (openedId_.empty()) {
    return;
  }
  if (!app_->copyText(openedId_)) {
    say("The system did not take the copy. The number is " + openedId_ + ".");
    return;
  }
  say("", "Copied account number " + openedId_ + ".");
}

void OpenAccountScreen::addOpened(ui::DataModelHandle, ui::Event &, const ui::VariantList &) {
  auto id = parseAmount(openedId_);
  if (!canAdd_ || !id) {
    return;
  }
  auto &accounts = desk_.book().accounts;
  // Opened by this wallet for one of its keys, alone (WL015's rule): nothing to ask about when it is read.
  accounts.push_back({id.value(), owner_ == "their key" ? "" : owner_});
  if (auto saved = desk_.save(); !saved) {
    accounts.pop_back();
    say(saved.error().message);
    return;
  }
  canAdd_ = false;
  say("", "Added account " + opened_ + " to this wallet: it is under Accounts.");
}

// ---- Recovery ----

void AccountRecoveryScreen::bind(ui::DataModelConstructor &model) {
  bindAction(model);
  if (auto row = model.RegisterStruct<ChosenKeys::Row>()) {
    row.RegisterMember("name", &ChosenKeys::Row::name);
    row.RegisterMember("fingerprint", &ChosenKeys::Row::fingerprint);
  }
  model.RegisterArray<std::vector<ChosenKeys::Row>>();
  model.Bind("has_chosen", &hasChosen_);
  model.Bind("chosen", &chosen_);
  model.Bind("now", &now_);
  model.Bind("announced", &announced_);
  model.Bind("has_set", &hasSet_);
  model.Bind("is_announced", &isAnnounced_);
  model.Bind("set_keys", &setKeys_.rows);
  model.Bind("set_needed", &setNeeded_);
  model.Bind("days", &days_);
  model.Bind("target", &target_);
  model.Bind("new_keys", &newKeys_.rows);
  model.Bind("new_needed", &newNeeded_);
  model.Bind("change_keys", &changeKeys_.rows);
  model.Bind("change_needed", &changeNeeded_);
  model.Bind("change_days", &changeDays_);
  model.BindEventCallback("recov_set_card", &AccountRecoveryScreen::addSetCard, this);
  model.BindEventCallback("recov_set_drop", &AccountRecoveryScreen::dropSetKey, this);
  model.BindEventCallback("recov_set", &AccountRecoveryScreen::setIt, this);
  model.BindEventCallback("recov_new_card", &AccountRecoveryScreen::addNewCard, this);
  model.BindEventCallback("recov_new_key", &AccountRecoveryScreen::makeNewKey, this);
  model.BindEventCallback("recov_new_drop", &AccountRecoveryScreen::dropNewKey, this);
  model.BindEventCallback("recov_announce", &AccountRecoveryScreen::announce, this);
  model.BindEventCallback("recov_withdraw", &AccountRecoveryScreen::withdraw, this);
  model.BindEventCallback("recov_change_card", &AccountRecoveryScreen::addChangeCard, this);
  model.BindEventCallback("recov_change_drop", &AccountRecoveryScreen::dropChangeKey, this);
  model.BindEventCallback("recov_change", &AccountRecoveryScreen::change, this);
  model.BindEventCallback("recov_remove", &AccountRecoveryScreen::remove, this);
}

void AccountRecoveryScreen::willShow() {
  clearPending();
  actedOn_.reset();
  now_.clear();
  announced_.clear();
  hasSet_ = false;
  isAnnounced_ = false;
  hasChosen_ = desk_.selected.has_value();
  if (desk_.selected) {
    fromAccount();
    chosen_ = from_;
    say("", "Proving the account…");
    read();
  } else {
    say("", "To give your account a recovery set, open it under Accounts, then More, Recovery. Here you act as an "
            "account's recovery set.");
  }
}

void AccountRecoveryScreen::withProven(
    uint64_t id,
    std::function<void(const net::VerifiedAccount &, const pp::ledger::UserAccount &, const net::ChainInfo &)> then) {
  auto verifier = desk_.verifier();
  if (!verifier || busy_) {
    return;
  }
  busy_ = true;
  struct Read {
    net::VerifiedAccount account;
    pp::ledger::UserAccount state;
    net::ChainInfo chain;
  };
  auto read = std::make_shared<Read>();
  online_.withChain(
      [verifier, read, id](net::ChainLink &link) -> std::string {
        auto account = verifier->account(link, id);
        if (!account) {
          return "Account " + formatAmount(id) + " could not be proven: " + account.error().message;
        }
        if (!account.value().exists) {
          return "Account " + formatAmount(id) + " does not exist (proven)";
        }
        auto state = net::provenState(link, account.value());
        auto chain = verifier->chain(link);
        if (!state || !chain) {
          return state ? chain.error().message : state.error().message;
        }
        read->account = account.value();
        read->state = state.value();
        read->chain = chain.value();
        return "";
      },
      [this, read, then = std::move(then)](const std::string &error) {
        busy_ = false;
        if (!error.empty()) {
          say(error + ".");
          return;
        }
        then(read->account, read->state, read->chain);
      });
}

void AccountRecoveryScreen::read() {
  if (!desk_.selected) {
    return;
  }
  withProven(*desk_.selected, [this](const net::VerifiedAccount &account, const pp::ledger::UserAccount &,
                                     const net::ChainInfo &chain) {
    const auto &r = account.wallet.recovery;
    const uint64_t epoch = net::epochSeconds(chain);
    hasSet_ = r.hasSet();
    isAnnounced_ = r.pending;
    now_ = hasSet_ ? "Recovery: " + recoveryText(r) + ". Its recovery keys: " + fingerprintsText(r.publicKeys) +
                         ". Only they change it now."
                   : "No recovery: if every key of this account is lost or stolen, so is the account.";
    announced_ = announcedText(r, account.tip.epoch, epoch,
                               "If you did not ask for it, ask its recovery keys' holders to withdraw it.");
    if (target_.empty()) {
      target_ = std::to_string(*desk_.selected);
    }
    say("", "Proven at block " + formatAmount(account.provenAtBlock) + ".");
  });
}

void AccountRecoveryScreen::addCard(ChosenKeys &into) {
  app_->chooseFileToOpen(ui_host::kKeyCardFiles, [this, &into](std::optional<std::string> path) {
    if (!path) {
      return;
    }
    auto card = loadKeyCard(*path);
    if (!card) {
      say(card.error().message);
      return;
    }
    say(into.add(card.value().name, card.value().publicKey));
  });
}

void AccountRecoveryScreen::addSetCard(ui::DataModelHandle, ui::Event &, const ui::VariantList &) { addCard(setKeys_); }

void AccountRecoveryScreen::dropSetKey(ui::DataModelHandle, ui::Event &, const ui::VariantList &args) {
  setKeys_.drop(indexArg(args));
  refresh();
}

void AccountRecoveryScreen::setIt(ui::DataModelHandle, ui::Event &, const ui::VariantList &) {
  const auto from = fromAccount();
  auto needed = parseAmount(setNeeded_);
  auto days = parseAmount(days_);
  if (!from) {
    return;
  }
  if (setKeys_.keys.empty()) {
    say("Add the recovery keys' cards: people you trust, or a backup key you keep apart from this wallet.");
    return;
  }
  if (!needed || needed.value() == 0 || needed.value() > setKeys_.keys.size()) {
    say("How many recovery keys must sign: between 1 and the keys chosen.");
    return;
  }
  if (!days) {
    say("Type the delay in days.");
    return;
  }
  const auto keys = setKeys_.keys;
  const uint32_t n = static_cast<uint32_t>(needed.value());
  const uint64_t d = days.value();
  say("", "Proving the account, and making the change…");
  withProven(*from, [this, keys, n, d](const net::VerifiedAccount &account, const pp::ledger::UserAccount &state,
                                       const net::ChainInfo &chain) {
    auto delay = net::delaySecondsFor(chain, d);
    if (!delay) {
      say(delay.error().message + ".");
      return;
    }
    auto op = net::makeRecoverySet(chain, net::signersOf(account), state, keys, n, delay.value(),
                                   {now(), 3600, "recovery set"});
    if (!op) {
      say(op.error().message + ".");
      return;
    }
    actedOn_.reset();
    signersAre_ = "the account's";
    present(op.value());
    say("", std::to_string(n) + " of these recovery keys will stand above the account's own: they can give it new "
            "keys — freezing it until then, at least " + std::to_string(d) + (d == 1 ? " day" : " days") +
            " — and only they change the set. Choose people, or places, you trust.");
  });
}

void AccountRecoveryScreen::bySet(
    const std::string &making,
    std::function<pp::Roe<pp::ledger::operation::Operation>(uint64_t, const pp::ledger::UserAccount &, const net::ChainInfo &)> build,
    std::function<std::string(const net::VerifiedAccount &, const net::ChainInfo &)> notice) {
  auto id = parseAmount(target_);
  if (!id) {
    say("Type the number of the account whose recovery keys you hold.");
    return;
  }
  const uint64_t target = id.value();
  say("", making);
  withProven(target, [this, target, build = std::move(build), notice = std::move(notice)](
                         const net::VerifiedAccount &account, const pp::ledger::UserAccount &state,
                         const net::ChainInfo &chain) {
    auto op = build(target, state, chain);
    if (!op) {
      say(op.error().message + ".");
      return;
    }
    from_ = "account " + formatAmount(target) + ", as its recovery set";
    signersAre_ = "its recovery set's";
    actedOn_ = target;
    present(op.value());
    say("", notice(account, chain));
  });
}

void AccountRecoveryScreen::addNewCard(ui::DataModelHandle, ui::Event &, const ui::VariantList &) { addCard(newKeys_); }

void AccountRecoveryScreen::makeNewKey(ui::DataModelHandle, ui::Event &, const ui::VariantList &) {
  auto id = parseAmount(target_);
  if (!id) {
    say("Type the number of the account to recover first.");
    return;
  }
  auto key = session_.vault.generateKey("account " + std::to_string(id.value()) + ", recovered key", Role::Owner);
  if (!key) {
    say(key.error().message);
    return;
  }
  say(newKeys_.add(key.value().label, key.value().publicKey), "A new key, in this wallet: back the vault up.");
}

void AccountRecoveryScreen::dropNewKey(ui::DataModelHandle, ui::Event &, const ui::VariantList &args) {
  newKeys_.drop(indexArg(args));
  refresh();
}

void AccountRecoveryScreen::announce(ui::DataModelHandle, ui::Event &, const ui::VariantList &) {
  auto needed = parseAmount(newNeeded_);
  if (newKeys_.keys.empty()) {
    say("Add its new keys: the owner's key card, or a new key made here.");
    return;
  }
  if (!needed || needed.value() == 0 || needed.value() > newKeys_.keys.size()) {
    say("How many of the new keys must sign: between 1 and the keys chosen.");
    return;
  }
  const auto keys = newKeys_.keys;
  const uint32_t n = static_cast<uint32_t>(needed.value());
  bySet(
      "Proving the account, and making the recovery…",
      [keys, n](uint64_t target, const pp::ledger::UserAccount &state, const net::ChainInfo &chain) {
        return net::makeRecoveryAnnouncement(chain, target, state, keys, n, {now(), 3600, "recovery"});
      },
      [](const net::VerifiedAccount &account, const net::ChainInfo &chain) {
        const uint64_t epoch = net::epochSeconds(chain);
        const uint64_t delay = account.wallet.recovery.delaySeconds;
        return "Once it is in a block the account is frozen, and its new keys take over at the first epoch start " +
               std::string(epoch ? aboutTime(delay) : std::to_string(delay) + " s") +
               " later at least. Tell its owner it is coming.";
      });
}

void AccountRecoveryScreen::withdraw(ui::DataModelHandle, ui::Event &, const ui::VariantList &) {
  bySet(
      "Proving the account, and making the withdrawal…",
      [](uint64_t target, const pp::ledger::UserAccount &state, const net::ChainInfo &chain) {
        return net::makeRecoveryWithdrawal(chain, target, state, {now(), 3600, "recovery withdrawn"});
      },
      [](const net::VerifiedAccount &, const net::ChainInfo &) {
        return std::string("The announced keys never take over, and the account's keys sign again.");
      });
}

void AccountRecoveryScreen::addChangeCard(ui::DataModelHandle, ui::Event &, const ui::VariantList &) {
  addCard(changeKeys_);
}

void AccountRecoveryScreen::dropChangeKey(ui::DataModelHandle, ui::Event &, const ui::VariantList &args) {
  changeKeys_.drop(indexArg(args));
  refresh();
}

void AccountRecoveryScreen::change(ui::DataModelHandle, ui::Event &, const ui::VariantList &) {
  auto needed = parseAmount(changeNeeded_);
  auto days = parseAmount(changeDays_);
  if (changeKeys_.keys.empty()) {
    say("Add the new recovery keys' cards (or remove the set).");
    return;
  }
  if (!needed || needed.value() == 0 || needed.value() > changeKeys_.keys.size()) {
    say("How many of the new recovery keys must sign: between 1 and the keys chosen.");
    return;
  }
  if (!days) {
    say("Type the delay in days.");
    return;
  }
  const auto keys = changeKeys_.keys;
  const uint32_t n = static_cast<uint32_t>(needed.value());
  const uint64_t d = days.value();
  bySet(
      "Proving the account, and making the change…",
      [keys, n, d](uint64_t target, const pp::ledger::UserAccount &state, const net::ChainInfo &chain)
          -> pp::Roe<pp::ledger::operation::Operation> {
        auto delay = net::delaySecondsFor(chain, d);
        if (!delay) {
          return delay.error();
        }
        return net::makeRecoveryChange(chain, target, state, keys, n, delay.value(), {now(), 3600, "recovery set"});
      },
      [](const net::VerifiedAccount &, const net::ChainInfo &) {
        return std::string("The new set stands above the account's keys from then on; this one acts no more.");
      });
}

void AccountRecoveryScreen::remove(ui::DataModelHandle, ui::Event &, const ui::VariantList &) {
  bySet(
      "Proving the account, and making the removal…",
      [](uint64_t target, const pp::ledger::UserAccount &state, const net::ChainInfo &chain) {
        return net::makeRecoveryChange(chain, target, state, {}, 0, 0, {now(), 3600, "no recovery"});
      },
      [](const net::VerifiedAccount &, const net::ChainInfo &) {
        return std::string("With no recovery set, an account whose keys are lost or stolen is lost; its keys may "
                           "name a new set.");
      });
}

void AccountRecoveryScreen::afterSent() {
  if (actedOn_) {
    const uint64_t target = *actedOn_;
    actedOn_.reset();
    withProven(target, [this](const net::VerifiedAccount &account, const pp::ledger::UserAccount &,
                              const net::ChainInfo &chain) {
      newKeys_.clear();
      changeKeys_.clear();
      const auto &r = account.wallet.recovery;
      say("", "Done. Proven at block " + formatAmount(account.provenAtBlock) + ": " +
                  (r.pending ? announcedText(r, account.tip.epoch, net::epochSeconds(chain), "")
                   : r.hasSet() ? "its recovery: " + recoveryText(r) + "."
                                : "it has no recovery set."));
    });
    return;
  }
  setKeys_.clear();
  read();
}

} // namespace apps::online
