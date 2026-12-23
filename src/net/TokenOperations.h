#pragma once
// An account's operations, for a token issuer (projects/token-app/DESIGN.md) and the wallet: the issuer is an issued account, its
// token the one with its own id (TA004). Issuing is a transfer of that token out of the account (its
// balance of it goes negative: minus the supply); sending moves the native token or the issuer's; a
// key replacement is the account's own update. Built against the chain as a node shows it and
// checked before anyone signs, like the admin set's (AdminOperations).

#include "net/AdminOperations.h"

#include "core/payment/codec/PayRequest.h"

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace apps::net {

/** One of the issuer's transactions, as the overview lists it. */
struct TokenActivity {
  std::string what; ///< "Issued 1,000 to account 1,073,741,831", "Renewal", …
  std::string fee;  ///< "1" (native), "" when none
};

/** What the issuer's operators watch (TA005). */
struct TokenOverview {
  uint64_t account{0};
  /** Tokens issued and not come back: minus the account's balance of its own token. */
  uint64_t supply{0};
  /** The native balance (fees and renewals are paid from it). */
  int64_t native{0};
  /** About what a renewal costs: the fee for the account's metadata under the config in force. */
  uint64_t renewalFee{0};
  /** The native balance covers fewer renewals than kRenewalsToKeep. */
  bool low{false};
  uint32_t minSignatures{0};
  std::vector<std::string> publicKeys;
  /** Its domain: its token's symbol (pp-ledger projects/domains); "" when the registrar gave none. */
  std::string domain;
  /** Its recovery set and any recovery announced (pp-ledger projects/account-recovery). */
  pp::ledger::AccountRecovery recovery;
  /** Other tokens the account holds: id and balance. */
  std::vector<std::pair<uint64_t, int64_t>> otherTokens;
  /** Latest first, at most kRecentShown. */
  std::vector<TokenActivity> recent;
};

/** The renewals the native balance should cover before the overview warns. */
constexpr uint64_t kRenewalsToKeep = 5;

/** The transactions the overview lists, at most. */
constexpr size_t kRecentShown = 20;

/** The overview of issuer `account`, from its account and its `transactions` (latest first). */
pp::Roe<TokenOverview> tokenOverview(const ChainInfo &chain, uint64_t account, const pp::ledger::UserAccount &state,
                                     const std::vector<pp::ledger::Ledger::Record> &transactions);

/** About what a renewal of `state` costs under the config in force. */
pp::Roe<uint64_t> renewalFee(const ChainInfo &chain, uint64_t account, const pp::ledger::UserAccount &state);

/**
 * New tokens of issuer `issuer` (its signers) to account `to`: a transfer of the token whose id is
 * the issuer's. The native balance pays the fee.
 */
pp::Roe<pp::ledger::operation::Operation> makeIssue(const ChainInfo &chain, const pp::ledger::operation::SignerSet &issuer,
                                            const pp::ledger::UserAccount &state, uint64_t to, uint64_t amount, uint64_t fee,
                                            const Making &making);

/**
 * A transfer of `token` (0: native) from the account (`from`, its signers) to `to`, within what it
 * holds — but for its own token, which it issues (makeIssue). `meta`: the transaction's (empty for a plain send).
 */
pp::Roe<pp::ledger::operation::Operation> makeSend(const ChainInfo &chain, const pp::ledger::operation::SignerSet &from,
                                           const pp::ledger::UserAccount &state, uint64_t to, uint64_t token,
                                           uint64_t amount, uint64_t fee, const Making &making,
                                           const std::string &meta = {});

/** A payment request a person pasted, as the wallet reads it (readPastedRequest). */
struct PastedRequest {
  /** What to pay; none when the text is not one to pay, with `why`. */
  std::optional<pp::core::PayRequest> request;
  /** Why not, in words for the person who pasted it. */
  std::string why;
};

/**
 * A pasted payment request (pp-specs contracts/relay/PAYMENT.md) for the wallet whose card is of `network`: read by
 * pp-cpp-core's ReadPayRequest, which refuses a text longer than the request's bound before it decodes it. A request for
 * another network is not paid. Whether it has ended is the caller's (makePayment checks it again).
 */
PastedRequest readPastedRequest(const std::string &text, const std::string &network);

/**
 * What pays `request` (pp-specs contracts/relay/PAYMENT.md, read by pp-cpp-core's ReadPayRequest): a transfer of the
 * native token to its `pay_to` for its `amount`, the fee on top, its `reference` the whole meta. Valid from a minute
 * before `now` until the request ends, or the longest the chain allows if that comes first (PayTransferValidUntilS).
 * Refused on another network than the chain's, or once the request has ended.
 */
pp::Roe<pp::ledger::operation::Operation> makePayment(const ChainInfo &chain, const pp::ledger::operation::SignerSet &from,
                                              const pp::ledger::UserAccount &state,
                                              const pp::core::PayRequest &request, uint64_t fee, int64_t now);

/** The account numbers any account opens (user accounts): [2^30, 2^63). */
bool isUserId(uint64_t id);

/**
 * A new user account `id` (T_NEW_USER from the account `from`, its signers) for `key` alone (1 of 1), starting with
 * `amount` of the native token. The amount and the fee leave `from`'s native balance; the fee is at least the
 * metadata fee plus the config's newAccountFee (newAccountFee).
 */
pp::Roe<pp::ledger::operation::Operation> makeUserAccount(const ChainInfo &chain, const pp::ledger::operation::SignerSet &from,
                                                  const pp::ledger::UserAccount &state, uint64_t id,
                                                  const std::string &key, uint64_t amount, uint64_t fee,
                                                  const Making &making);

/**
 * The account's keys and threshold replaced (T_USER_UPDATE), signed by the keys in force. The rest
 * of the account stays as the chain has it; the fee leaves its native balance.
 */
pp::Roe<pp::ledger::operation::Operation> makeKeyReplacement(const ChainInfo &chain, const pp::ledger::operation::SignerSet &current,
                                                     const pp::ledger::UserAccount &state,
                                                     const std::vector<std::string> &keys, uint32_t minSignatures,
                                                     uint64_t fee, const Making &making);
/** The least fee of a key replacement to `keys`. */
pp::Roe<uint64_t> keyReplacementFee(const ChainInfo &chain, const pp::ledger::operation::SignerSet &current,
                                    const pp::ledger::UserAccount &state, const std::vector<std::string> &keys,
                                    uint32_t minSignatures);

// ---- Account recovery (pp-ledger projects/account-recovery) ----
// An account's recovery set stands above its keys: it announces the account's next keys — the
// account frozen until they take over, at the first epoch start after its delay — withdraws that, or
// changes itself. The account's keys name the first set. Each of these pays the least fee.

/** Refused while the account is frozen: its recovery set announced new keys. */
pp::Roe<void> checkNotFrozen(const pp::ledger::UserAccount &state);

/** Seconds an epoch lasts under the config in force (0 when the config does not say). */
uint64_t epochSeconds(const ChainInfo &chain);
/** The epoch at Unix time `now`, by the chain's clock (its genesis time and epoch length). */
uint64_t epochAt(const ChainInfo &chain, int64_t now);
/** The delay of `days`, in seconds; refused below the chain's least (half an epoch). */
pp::Roe<uint64_t> delaySecondsFor(const ChainInfo &chain, uint64_t days);

/**
 * The account's first recovery set (`keys`, `minSignatures` of them to act) and delay, named by the
 * keys in force (`current`). Its keys stay. Refused once it has a set: only the set changes it.
 */
pp::Roe<pp::ledger::operation::Operation> makeRecoverySet(const ChainInfo &chain, const pp::ledger::operation::SignerSet &current,
                                                  const pp::ledger::UserAccount &state,
                                                  const std::vector<std::string> &keys, uint32_t minSignatures,
                                                  uint64_t delaySeconds, const Making &making);
/** Who signs for account `account`'s recovery set: its keys and threshold, as `state` holds them. */
pp::Roe<pp::ledger::operation::SignerSet> recoverySignersOf(uint64_t account, const pp::ledger::UserAccount &state);
/**
 * Account `account`'s next keys (`keys`, `minSignatures` of them), announced by its recovery set: the
 * account is frozen until they take over. The account pays the fee.
 */
pp::Roe<pp::ledger::operation::Operation> makeRecoveryAnnouncement(const ChainInfo &chain, uint64_t account,
                                                           const pp::ledger::UserAccount &state,
                                                           const std::vector<std::string> &keys,
                                                           uint32_t minSignatures, const Making &making);
/** The announcement withdrawn by the recovery set: the account's keys sign again. */
pp::Roe<pp::ledger::operation::Operation> makeRecoveryWithdrawal(const ChainInfo &chain, uint64_t account,
                                                         const pp::ledger::UserAccount &state, const Making &making);
/** The recovery set replaced by itself (`keys`, `minSignatures`, `delaySeconds`), or removed (no keys). */
pp::Roe<pp::ledger::operation::Operation> makeRecoveryChange(const ChainInfo &chain, uint64_t account,
                                                     const pp::ledger::UserAccount &state,
                                                     const std::vector<std::string> &keys, uint32_t minSignatures,
                                                     uint64_t delaySeconds, const Making &making);

} // namespace apps::net
