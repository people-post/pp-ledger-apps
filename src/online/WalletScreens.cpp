#include "online/WalletScreens.h"

#include "net/AccountRule.h"
#include "net/TokenOperations.h"
#include "core/Operations.h"
#include "core/Roles.h"
#include "ledger/common/BinaryPack.hpp"
#include "core/AtomicFile.h"
#include "core/KeyCard.h"
#include "core/Amounts.h"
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
std::vector<AccountsScreen::CheckLine> checkLines(const net::RuleCheck &c) {
  std::vector<AccountsScreen::CheckLine> lines;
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

std::string WalletDesk::load() {
  auto book = wallet::WalletBook::load(session_.vault);
  book_ = book ? std::move(book.value()) : wallet::WalletBook{};
  online_.useCard(book_.card);
  return book ? "" : book.error().message;
}

pp::Roe<void> WalletDesk::save() { return book_.save(session_.vault); }

pp::Roe<void> WalletDesk::pinCard(const pp::ledger::NetworkCard &card) {
  if (card.nodes.empty()) {
    return pp::Error("The card names no node to ask");
  }
  book_.card = card;
  if (auto saved = save(); !saved) {
    return saved;
  }
  online_.useCard(card);
  return online_.saveAddress(card.nodes.front());
}

// ---- Accounts ----

void AccountsScreen::bind(ui::DataModelConstructor &model) {
  if (auto row = model.RegisterStruct<Row>()) {
    row.RegisterMember("label", &Row::label);
    row.RegisterMember("account", &Row::account);
    row.RegisterMember("balance", &Row::balance);
    row.RegisterMember("tokens", &Row::tokens);
    row.RegisterMember("keys", &Row::keys);
    row.RegisterMember("renewal", &Row::renewal);
    row.RegisterMember("recovery", &Row::recovery);
    row.RegisterMember("alert", &Row::alert);
    row.RegisterMember("domain", &Row::domain);
    row.RegisterMember("state", &Row::state);
    row.RegisterMember("proven", &Row::proven);
    row.RegisterMember("absent", &Row::absent);
    row.RegisterMember("not_mine", &Row::notMine);
    row.RegisterMember("can_act", &Row::canAct);
    row.RegisterMember("can_recover", &Row::canRecover);
    row.RegisterMember("signing", &Row::signing);
    row.RegisterMember("recovery_held", &Row::recoveryHeld);
  }
  model.RegisterArray<std::vector<Row>>();
  if (auto line = model.RegisterStruct<CheckLine>()) {
    line.RegisterMember("title", &CheckLine::title);
    line.RegisterMember("text", &CheckLine::text);
    line.RegisterMember("danger", &CheckLine::danger);
  }
  model.RegisterArray<std::vector<CheckLine>>();
  model.Bind("checking", &checking_);
  model.Bind("check_name", &checkName_);
  model.Bind("check_lines", &checkLines_);
  model.BindEventCallback("check_keep", &AccountsScreen::keepChecked, this);
  model.BindEventCallback("check_remove", &AccountsScreen::removeChecked, this);
  model.Bind("tip", &tip_);
  model.Bind("rows", &rows_);
  model.Bind("new_account", &newAccount_);
  model.Bind("new_label", &newLabel_);
  model.Bind("error", &error_);
  model.Bind("notice", &notice_);
  model.Bind("busy", &busy_);
  model.BindEventCallback("accounts_add", &AccountsScreen::add, this);
  model.BindEventCallback("accounts_remove", &AccountsScreen::remove, this);
  model.BindEventCallback("accounts_refresh", &AccountsScreen::refreshAll, this);
  model.BindEventCallback("accounts_send", &AccountsScreen::sendFrom, this);
  model.BindEventCallback("accounts_evacuate", &AccountsScreen::evacuate, this);
  model.BindEventCallback("accounts_recovery", &AccountsScreen::recovery, this);
  model.BindEventCallback("accounts_copy", &AccountsScreen::copyNumber, this);
  model.BindEventCallback("accounts_open", &AccountsScreen::openFor, this);
}

void AccountsScreen::say(const std::string &error, const std::string &notice) {
  error_ = error;
  notice_ = notice;
  refresh();
}

void AccountsScreen::willShow() {
  rows_.clear();
  for (const auto &a : desk_.book().accounts) {
    rows_.push_back({a.label, formatAmount(a.id), "…", "", "", "", "reading…", "", "", "", false});
  }
  if (!desk_.verifier()) {
    tip_ = "no network pinned";
    say("Pin your network first (Network): the wallet shows nothing it cannot check.");
    return;
  }
  read();
}

void AccountsScreen::read() {
  auto verifier = desk_.verifier();
  if (!verifier || busy_) {
    return;
  }
  busy_ = true;
  say("", rows_.empty() ? "" : "Proving each account from block 0…");
  struct Read {
    uint64_t id{0};
    std::optional<net::VerifiedAccount> account;
    std::string error;
    std::string renewal;
    uint64_t epochSeconds{0};
  };
  auto results = std::make_shared<std::vector<Read>>();
  auto tip = std::make_shared<std::optional<net::VerifiedTip>>();
  auto tipError = std::make_shared<std::string>();
  // Token id → its symbol: the domain of the account that issues it (the genesis account's for the
  // native token), proven.
  auto symbols = std::make_shared<std::map<uint64_t, std::string>>();
  std::vector<uint64_t> ids;
  for (const auto &a : desk_.book().accounts) {
    ids.push_back(a.id);
  }
  online_.withChain(
      [verifier, ids, results, tip, tipError, symbols](net::ChainLink &link) -> std::string {
        auto verifiedTip = verifier->tip(link);
        if (verifiedTip) {
          *tip = verifiedTip.value();
        } else {
          *tipError = verifiedTip.error().message;
        }
        for (uint64_t id : ids) {
          Read r;
          r.id = id;
          auto account = verifier->account(link, id);
          if (account) {
            r.account = account.value();
            // The renewal fee depends on the config and the account's attachment: the node's word.
            auto chain = link.info();
            auto state = link.account(id);
            if (chain) {
              r.epochSeconds = net::epochSeconds(chain.value());
            }
            if (chain && state && account.value().exists) {
              if (auto fee = net::renewalFee(chain.value(), id, state.value())) {
                r.renewal = "about " + formatAmount(fee.value()) + " a renewal (the node's word)";
              }
            }
          } else {
            r.error = account.error().message;
          }
          results->push_back(std::move(r));
        }
        std::set<uint64_t> tokens = {pp::ledger::AccountIds::ID_GENESIS};
        for (const auto &r : *results) {
          if (r.account && r.account->exists) {
            for (const auto &[token, amount] : r.account->wallet.mBalances) {
              if (amount != 0) {
                tokens.insert(token);
              }
            }
          }
        }
        for (uint64_t token : tokens) {
          if (auto issuer = verifier->account(link, token); issuer && issuer.value().exists) {
            (*symbols)[token] = issuer.value().wallet.domain;
          }
        }
        return "";
      },
      [this, results, tip, tipError, symbols](const std::string &error) {
        busy_ = false;
        tip_ = *tip ? tipText(**tip) : "not verified: " + (tipError->empty() ? error : *tipError);
        const auto &accounts = desk_.book().accounts;
        const auto keys = session_.vault.keys();
        const std::vector<KeyInfo> vaultKeys = keys ? keys.value() : std::vector<KeyInfo>{};
        std::vector<std::string> held;
        for (const auto &k : vaultKeys) {
          held.push_back(k.publicKey);
        }
        rows_.clear();
        desk_.cannotAct.clear();
        for (size_t i = 0; i < accounts.size(); ++i) {
          const Read *proof = i < results->size() ? &(*results)[i] : nullptr;
          WalletDesk::Proven kept;
          if (proof && proof->account && proof->account->exists) {
            kept = {true, "", proof->account->wallet.mBalances, *symbols};
          } else {
            kept.why = !proof ? error : proof->account ? "the account does not exist (proven)" : proof->error;
          }
          desk_.remember(accounts[i].id, std::move(kept));
          Row row{accounts[i].label, formatAmount(accounts[i].id), "", "", "", "", "", "", "", "", false};
          const Read *r = i < results->size() ? &(*results)[i] : nullptr;
          if (!r || !r->account) {
            row.balance = "unknown";
            row.state = "not verified: " + (r ? r->error : error);
          } else if (!r->account->exists) {
            row.balance = "—";
            row.state = provenText("proven absent", *r->account);
            row.absent = true;
            row.proven = true;
            desk_.cannotAct.insert(accounts[i].id);
          } else {
            const auto &w = r->account->wallet;
            const auto check = net::checkAccountRule(w, held);
            auto symbol = [&](uint64_t token) {
              const auto it = symbols->find(token);
              return it == symbols->end() ? std::string() : it->second;
            };
            row.balance = formatAmount(native(w)) + (symbol(pp::ledger::AccountIds::ID_GENESIS).empty()
                                                         ? ""
                                                         : " " + symbol(pp::ledger::AccountIds::ID_GENESIS));
            row.domain = w.domain;
            for (const auto &[token, amount] : w.mBalances) {
              if (token != pp::ledger::AccountIds::ID_GENESIS && amount != 0) {
                const std::string named = symbol(token);
                row.tokens += (row.tokens.empty() ? "" : ", ") + std::string(amount < 0 ? "-" : "") +
                              formatAmount(static_cast<uint64_t>(amount < 0 ? -amount : amount)) +
                              (named.empty() ? " of token " + formatAmount(token)
                                             : " " + named + " (token " + formatAmount(token) + ")");
              }
            }
            row.keys = std::to_string(w.minSignatures) + " of " + std::to_string(w.publicKeys.size()) + " keys";
            row.renewal = r->renewal;
            row.recovery = w.recovery.hasSet() ? "Recovery: " + recoveryText(w.recovery) : "";
            row.alert = announcedText(w.recovery, r->account->tip.epoch, r->epochSeconds,
                                      "If you did not ask for it, ask its recovery keys' holders to withdraw it.");
            row.state = provenText("proven", *r->account);
            row.proven = true;
            row.notMine = check.watched();
            // WL016: what the vault can sign for decides what the row offers; the chain still decides what lands.
            row.canAct = !check.watched() && !check.nobodyCanSign();
            row.canRecover = row.canAct || check.recoveryMine > 0;
            if (check.nobodyCanSign()) {
              row.signing = "Nobody can sign for it: it needs " + std::to_string(check.minSignatures) +
                            " signatures from " + counted(check.keys, "key", "keys") + ".";
            } else if (row.canAct && check.needsOthers()) {
              row.signing = "This wallet holds " + std::to_string(check.mine) + " of the " +
                            std::to_string(check.minSignatures) +
                            " signatures it needs: what you prepare for it is saved as an operation file for its "
                            "other signers.";
            }
            if (check.watched() && check.recoveryMine > 0) {
              row.recoveryHeld = "This wallet holds keys of its recovery set: Recovery… acts as that set.";
            }
            if (!row.canAct) {
              desk_.cannotAct.insert(accounts[i].id);
            }
          }
          rows_.push_back(std::move(row));
        }
        // WL015: every account proven with a key of the wallet's, against its own rule; one that breaks it is asked
        // about unless the person accepted it as it is.
        const auto &book = desk_.book().accounts;
        waiting_.clear();
        for (const auto &r : *results) {
          const auto it = std::find_if(book.begin(), book.end(),
                                       [&](const wallet::FollowedAccount &a) { return a.id == r.id; });
          if (it == book.end() || !r.account || !r.account->exists) {
            continue;
          }
          const auto check = net::checkAccountRule(r.account->wallet, held);
          if (check.watched() || check.keepsRule()) {
            continue; // someone else's (its row says so), or as the wallet opens accounts
          }
          const std::string shape = net::accountShape(r.account->wallet);
          if (shape == it->accepted) {
            continue;
          }
          const std::string named = it->label.empty() ? "" : " (" + it->label + ")";
          waiting_.push_back({r.id, "Account " + formatAmount(r.id) + named, shape, checkLines(check)});
        }
        const std::string problem = error.empty() ? "" : error + ".";
        showCheck();
        say(problem);
      });
}

void AccountsScreen::showCheck() {
  checking_ = !waiting_.empty();
  checkName_ = checking_ ? waiting_.front().name : "";
  checkLines_ = checking_ ? waiting_.front().lines : std::vector<CheckLine>{};
}

void AccountsScreen::keepChecked(ui::DataModelHandle, ui::Event &, const ui::VariantList &) {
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
  showCheck();
  say("", "Kept account " + formatAmount(id) +
              " as it is. This wallet asks again only if its keys or recovery set change.");
}

void AccountsScreen::removeChecked(ui::DataModelHandle, ui::Event &, const ui::VariantList &) {
  if (waiting_.empty()) {
    return;
  }
  const uint64_t id = waiting_.front().id;
  auto &accounts = desk_.book().accounts;
  const auto it =
      std::find_if(accounts.begin(), accounts.end(), [&](const wallet::FollowedAccount &a) { return a.id == id; });
  if (it != accounts.end()) {
    const auto index = static_cast<size_t>(it - accounts.begin());
    const auto before = accounts;
    accounts.erase(it);
    if (auto saved = desk_.save(); !saved) {
      accounts = before;
      say(saved.error().message);
      return;
    }
    if (index < rows_.size()) {
      rows_.erase(rows_.begin() + static_cast<std::ptrdiff_t>(index));
    }
  }
  waiting_.erase(waiting_.begin());
  showCheck();
  say("", "Removed account " + formatAmount(id) + " from this wallet. The account itself is unchanged on the chain.");
}

void AccountsScreen::add(ui::DataModelHandle, ui::Event &, const ui::VariantList &) {
  const std::string typed = trimmed(newAccount_);
  if (typed.empty()) {
    say("Type the account's number, or its domain (an issuer's symbol).");
    return;
  }
  auto follow = [this](uint64_t id) {
    auto &accounts = desk_.book().accounts;
    if (std::any_of(accounts.begin(), accounts.end(), [&](const wallet::FollowedAccount &a) { return a.id == id; })) {
      say("That account is listed already.");
      return;
    }
    accounts.push_back({id, trimmed(newLabel_)});
    if (auto saved = desk_.save(); !saved) {
      say(saved.error().message);
      return;
    }
    newAccount_.clear();
    newLabel_.clear();
    willShow();
  };
  if (auto id = parseAmount(typed)) {
    follow(id.value());
    return;
  }
  // A domain: the account it names, proven.
  auto verifier = desk_.verifier();
  if (!verifier || busy_) {
    return;
  }
  busy_ = true;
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
      [this, found, follow](const std::string &error) {
        busy_ = false;
        if (!error.empty()) {
          say(error + ".");
          return;
        }
        follow(*found);
      });
}

void AccountsScreen::remove(ui::DataModelHandle, ui::Event &, const ui::VariantList &args) {
  const int index = indexArg(args);
  auto &accounts = desk_.book().accounts;
  if (index < 0 || index >= static_cast<int>(accounts.size())) {
    return;
  }
  accounts.erase(accounts.begin() + index);
  if (auto saved = desk_.save(); !saved) {
    say(saved.error().message);
    return;
  }
  willShow();
}

void AccountsScreen::copyNumber(ui::DataModelHandle, ui::Event &, const ui::VariantList &args) {
  const int index = indexArg(args);
  const auto &accounts = desk_.book().accounts;
  if (index < 0 || index >= static_cast<int>(accounts.size())) {
    return;
  }
  // Plain digits, no grouping: what a payer or another app reads back.
  const std::string number = std::to_string(accounts[static_cast<size_t>(index)].id);
  if (!app_->copyText(number)) {
    say("The system did not take the copy. The number is " + number + ".");
    return;
  }
  say("", "Copied account number " + number + ".");
}

void AccountsScreen::refreshAll(ui::DataModelHandle, ui::Event &, const ui::VariantList &) { read(); }

void AccountsScreen::choose(const ui::VariantList &args, const std::string &screen) {
  const int index = indexArg(args);
  const auto &accounts = desk_.book().accounts;
  if (index < 0 || index >= static_cast<int>(accounts.size()) || index >= static_cast<int>(rows_.size())) {
    return;
  }
  // The buttons are off for what the vault cannot sign; a click that reaches here anyway does nothing.
  const Row &row = rows_[static_cast<size_t>(index)];
  if (!(screen == "recovery" ? row.canRecover : row.canAct)) {
    return;
  }
  desk_.selected = accounts[static_cast<size_t>(index)].id;
  session_.navigate(screen);
}

void AccountsScreen::sendFrom(ui::DataModelHandle, ui::Event &, const ui::VariantList &args) { choose(args, "send"); }

void AccountsScreen::evacuate(ui::DataModelHandle, ui::Event &, const ui::VariantList &args) {
  choose(args, "evacuate");
}

void AccountsScreen::recovery(ui::DataModelHandle, ui::Event &, const ui::VariantList &args) {
  choose(args, "recovery");
}

void AccountsScreen::openFor(ui::DataModelHandle, ui::Event &, const ui::VariantList &args) { choose(args, "open"); }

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
    if (!desk_.cannotAct.count(a.id)) {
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
    // The record's own From, Account and Funded by lines stay, so a payer or receiver that differs would show; a
    // batch's lines list every transfer.
    const bool restated = facts && facts->money.known && !facts->money.everything;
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
  offerTokens();
  if (fromAccount()) {
    say("", "Who it goes to, and how much: the wallet checks both against the chain, proven, before you send.");
  }
}

void WalletSendScreen::offerTokens() {
  const auto from = desk_.selected;
  const WalletDesk::Proven *proven = from ? desk_.proven(*from) : nullptr;
  if (proven && proven->read) {
    tokenOptions_ = net::tokenOptions(proven->balances, proven->symbols);
    tokenNote_.clear();
  } else {
    tokenOptions_ = net::tokenOptions({}, {});
    tokenNote_ = !from ? "Choose the account under Accounts." : !proven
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
      [this, proven, id](const std::string &error) {
        if (!error.empty() || !*proven) {
          say("", "Sent and in a block. Reading it back, proven, failed for now: " + error + ".");
          return;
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
    say("", "Choose your account under Accounts (Recovery…) to give it a recovery set; or act below as an "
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
