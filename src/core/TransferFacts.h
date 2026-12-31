#pragma once
// What an operation states before it is signed: the money it moves, from the operation itself, and (where a chain
// is read) the balances around it. Network-free: the Signer shows the same rows without the balances (AD005).

#include "ledger/operation/Operation.h"

#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace apps {

/** A system account's name ("Reserve", …, in the catalog's language), else "account 1048576". */
std::string accountTitle(uint64_t id);

/** An account as people name it: "Reserve (1)", else "1048576, domain" (the domain when known). */
std::string accountLabel(uint64_t id, const std::string &domain = "");

/** A token as people read it: its symbol, else "token N" ("native" for the native token). Never a unit beside an
 * amount: the native token's amounts are named by their unit (amountText). */
std::string tokenName(uint64_t token, const std::string &symbol);

/** What an operation moves, as its record says. */
struct Money {
  /** The account that pays, as the record names it. */
  std::optional<uint64_t> from;
  /** The account that receives: none for an operation that sends nowhere (a key replacement). */
  std::optional<uint64_t> to;
  /** The receiving account is created by this operation. */
  bool newAccount{false};
  uint64_t token{0};
  /** None when nothing is sent, or for a batch (what a batch moves is its builder's word: TransferFacts::everything). */
  std::optional<uint64_t> amount;
  /** Several transfers, every one from `from` to `to`; a batch with another shape is not `known`. */
  bool batch{false};
  /** The chain's fee, all records together. */
  uint64_t fee{0};
  /** The operation is a transfer, a new account, a key replacement or a batch; false for any other kind. */
  bool known{false};
};

Money moneyOf(const pp::ledger::operation::Operation &operation);

/** The confirmation page's facts: `moneyOf`, plus what the caller proved around it. */
struct TransferFacts {
  Money money;
  /** The accounts as the page shows them. */
  std::string payer;
  std::string payee;
  /** The receiving account's domain, proven; "" when none. */
  std::string payeeDomain;
  /** The token's symbol, "" when it has none. */
  std::string symbol;
  /** Balances before the operation: none when not known. */
  std::optional<uint64_t> payerToken;
  std::optional<uint64_t> payerNative;
  std::optional<uint64_t> payeeToken;
  /**
   * The paying account issues the token it sends: it holds none of it, and its balance of it is not read. The
   * genesis account, which issues the native token, is never a payer here (it mints in the Admin app), so a native
   * send never counts as issued.
   */
  bool issues{false};
  /** The builder moves everything the account holds (a batch it made for that); not read from the operation. */
  bool everything{false};
  /** The caller computed the fee as the chain's least; otherwise the fee is named as the operation sets it. */
  bool feeIsMinimum{false};
  /** The balance rows are listed: false where no chain is read (the Signer). */
  bool balances{true};
  /** The signature rows (needed, held here, sign before) are listed: false where the page states them itself (the
   * Signer's review, with its signers and its deadline). */
  bool signatures{true};
  uint32_t needed{0};
  uint32_t keys{0};
  uint32_t held{0};
  /** When the signers' window ends, as shown. */
  std::string deadline;
};

/** The labelled rows of the confirmation page. */
std::vector<std::pair<std::string, std::string>> confirmationLines(const TransferFacts &facts);

/**
 * The suggested name of a transfer's operation file, from the operation's own record: "transfer-<amount in base
 * units>-to-<account>.ppop". "transfer.ppop" for anything but one transfer (a batch, another kind, an unreadable
 * record), so the name never states an amount or a payee the file does not hold.
 */
std::string transferFileName(const pp::ledger::operation::Operation &operation);

/**
 * A summary line the confirmation rows restate, by its label's key: the library's From and Funded by (the record's
 * payer, which the Paying account row reads from the same field), To, Amount and Fee ("op.line.from",
 * "op.line.funded_by", "op.line.to", "op.line.amount", "op.line.fee"). A page showing those rows drops these lines;
 * should the library give them other keys they show twice, which is safe: do not tighten this into a drop by
 * anything else.
 */
bool restatedByCheck(const std::string &key);

} // namespace apps
