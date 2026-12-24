#pragma once
// The wallet's view of the chain (projects/wallet-app/DESIGN.md, WL003): every read verified from the
// network card's genesis hash — block 0, the authority proof to the beacon key, the beacon's signed
// tip, the blocks under it, an account's Merkle path (pp-ledger's verify::). A node can refuse to
// answer, or answer with an older tip; it cannot make the wallet show what the chain does not hold.

#include "net/AdminOperations.h"
#include "net/ChainLink.h"
#include "net/WalletBook.h"
#include "ledger/chain/AuthorityTrail.h"

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace apps::net {

/**
 * The pp::Error code of a read the node answered but whose answer does not check: block 0 of another chain or
 * network, a beacon authority or tip signature that does not follow from block 0, blocks that do not lead to the tip,
 * a proof that does not hold. Any other error is the node not answering (unreachable, a request that failed, nothing
 * signed yet), which says nothing against it.
 */
inline constexpr int32_t kAnswerDoesNotCheck = 4001;

/** A tip the beacon signed, checked back to block 0. */
struct VerifiedTip {
  uint64_t height{0};
  uint64_t generation{0};
  uint64_t epoch{0};
  /** The tip block's timestamp (Unix seconds). */
  int64_t timestamp{0};
  /** How old the tip may be on this computer's clock (freshBoundSeconds of the config in force); 0: no bound. */
  int64_t freshForSeconds{0};
  /** tipFresh when tipAndBlocks checked it, on this computer's clock. Only that check says fresh: a tip nobody
   * checked is not. */
  bool fresh{false};
};

/** Seconds a tip may trail this computer's clock beyond the chain's own heartbeat: room for clock skew. */
inline constexpr int64_t kClockSkewSeconds = 120;

/**
 * How old a tip may be and still be the chain's now, from the config in force: the chain makes a block at least every
 * heartbeat, so two heartbeats plus kClockSkewSeconds. 0 when the chain sets no heartbeat: its tip's age then says
 * nothing, as an idle chain makes no block.
 */
int64_t freshBoundSeconds(const pp::ledger::BlockChainConfig &config);

/**
 * Whether a tip signed at `timestamp` is fresh at `now` (Unix seconds): no older than `boundSeconds` (0: no age bound),
 * and no further ahead of this computer's clock than kClockSkewSeconds, which says the clock is behind: then no age
 * can be judged, and an operation made would carry a wrong validity window.
 */
bool tipFresh(int64_t timestamp, int64_t now, int64_t boundSeconds);

/** The tip's signed time is ahead of `now` by more than kClockSkewSeconds: this computer's clock is behind. */
bool clockBehind(int64_t timestamp, int64_t now);

/**
 * The tip an operation is built under is fresh, else why not, in words that name both causes (the node is behind, or
 * this computer's clock is wrong) and the way out (another node). The one check every operation built from a balance
 * passes (provenState).
 */
pp::Roe<void> requireFresh(const VerifiedTip &tip, int64_t now);

/** An account proven at a verified tip, or at most kProofLagBlocks under it. */
struct VerifiedAccount {
  uint64_t id{0};
  bool exists{false};
  pp::ledger::Client::Wallet wallet;
  /** The hash of the account's attachment, as its last write recorded it (proven with it). */
  std::string attachmentHash;
  uint64_t provenAtBlock{0};
  VerifiedTip tip;
};

/** A domain proven at a verified tip, or at most kProofLagBlocks under it (pp-ledger projects/domains): its account,
 * or nobody's. */
struct VerifiedDomain {
  std::string domain;
  std::optional<uint64_t> accountId;
  uint64_t provenAtBlock{0};
  VerifiedTip tip;
};

/**
 * The account a proven domain names, read only under a fresh tip (requireFresh): a domain resolved under an old tip
 * names no account an operation is built for, and its absence is not said either. accountOf's decision.
 */
pp::Roe<uint64_t> accountOfDomain(const VerifiedDomain &found, int64_t now);

/** The least fee `record` pays under `chain`'s config (a proven one: Verifier::chain). */
pp::Roe<uint64_t> minimumFee(const ChainInfo &chain, const pp::ledger::Ledger::Record &record);

/**
 * Whether the genesis account proven at blocks.back() and the admin set the authority trail holds at blocks.front()
 * (the tip) are one state, for an operation built from both (Verifier::chain). `blocks` runs from the tip down to the
 * proof's block, checked. Above the proof's block, only an authority record (a config update, a beacon certificate,
 * a recovery) or a recovery's apply block (an epoch's first) can make them differ: then the node's state is not at
 * the tip yet, and asking again once it has applied the blocks it holds finds one state (no new block is needed).
 * Keys that differ with neither does not check.
 */
pp::Roe<void> checkAdminSnapshot(const std::vector<pp::ledger::Ledger::ChainNode> &blocks,
                                 const pp::ledger::Client::Wallet &proven, const pp::ledger::Client::Wallet &trailAdmin);

/**
 * Blocks a proof's block may stand under the tip the wallet verified: a node applies its state a moment after the
 * beacon signs. A proof from further down is refused, so the node does not choose which balance the wallet shows.
 */
inline constexpr uint64_t kProofLagBlocks = 2;

/**
 * Whether a proof at block `proofBlock` may be read under a verified tip at `tipHeight`: at the tip, or at most
 * kProofLagBlocks under it. Above the tip is the node's state a block ahead of the signature (ask again); further
 * under is a state the wallet does not take.
 */
pp::Roe<void> checkProofDepth(uint64_t tipHeight, uint64_t proofBlock);

/** Where a proof stands, as people read it: "at block N, the tip", or "at block N, M under the tip T". */
std::string provenWhere(uint64_t provenAtBlock, const VerifiedTip &tip);

/** Who signs for a proven account: its keys and threshold as the proof shows them. */
pp::ledger::operation::SignerSet signersOf(const VerifiedAccount &account);

/**
 * An operation's records looked for in checked blocks (Verifier::watch, then Verifier::advance). Every block from the
 * one before the operation's window opened up to `checkedTo` has been read under a signed tip, its records the ones
 * its header commits; nothing above `checkedTo` counts until it is checked the same way, linked to `checkedHash`.
 */
struct InclusionWatch {
  /** The records not found yet (type and data, as signed). */
  std::vector<pp::ledger::Ledger::Record> waiting;
  uint64_t checkedTo{0};
  std::string checkedHash;
  /** checkedTo's timestamp: once past the operation's window, a record still waiting did not land. */
  int64_t checkedTime{0};
  /** The window's end (Unix seconds; 0: none). */
  int64_t validUntil{0};

  bool found() const { return waiting.empty(); }
  /** Checked past the window's end with a record still missing: it did not land. */
  bool missed() const { return !found() && validUntil != 0 && checkedTime > validUntil; }
};

/** Blocks one read may check, from a signed tip down to where the watch stands or the window opened. */
inline constexpr uint64_t kInclusionMaxBlocks = 1024;

/**
 * Whether the recovery `operation` announces is on the chain `chain` proves (Verifier::chain): pending, or applied
 * (the admin set its keys). Refused for another kind of operation.
 */
pp::Roe<bool> recoveryOnChain(const ChainInfo &chain, const pp::ledger::operation::Operation &operation);

/**
 * The whole account an operation is built from: the proven wallet, and its attachment from the node,
 * believed only if it hashes to the proven attachment hash. Refused under a tip that is not fresh (requireFresh).
 */
pp::Roe<pp::ledger::UserAccount> provenState(ChainLink &link, const VerifiedAccount &account);

/**
 * Everything account `state` (signed by `from`) holds, to account `to`: a transfer per token it holds
 * (not its own token, if it issues one), the native balance last less every transfer's fee. A batch, or
 * a transfer when it holds the native token only. Each pays the least fee for a plain transfer.
 */
pp::Roe<pp::ledger::operation::Operation> makeMoveAll(const ChainInfo &chain, const pp::ledger::operation::SignerSet &from,
                                              const pp::ledger::UserAccount &state, uint64_t to, const Making &making);

/**
 * Verified reads through one node, from `card`'s anchor. Keeps block 0 once checked; everything else
 * is checked afresh each read.
 */
class Verifier {
public:
  explicit Verifier(pp::ledger::NetworkCard card) : card_(std::move(card)) {}

  /** The node's signed tip, checked: the authority proof from block 0, the beacon's signature, the block. */
  pp::Roe<VerifiedTip> tip(ChainLink &link);
  /** Account `id` (or its absence) proven under a verified tip. */
  pp::Roe<VerifiedAccount> account(ChainLink &link, uint64_t id);
  /** `domain` (any case) proven under a verified tip: the account it is bound to, or nobody. */
  pp::Roe<VerifiedDomain> domain(ChainLink &link, const std::string &domain);
  /**
   * An account typed as its number or its domain (`1048626`, `acme`): the number, proven when a
   * domain names it.
   */
  pp::Roe<uint64_t> accountOf(ChainLink &link, const std::string &typed);
  /**
   * What an operation is built against, proven: the network and genesis hash from the card, the config in force,
   * any update pending, the authority and the admin set from the trail checked back to block 0 at a fresh tip,
   * the genesis account (its attachment) from its proof, the next block from the tip. Nothing from the node's word.
   */
  pp::Roe<ChainInfo> chain(ChainLink &link);
  /** Account `id`'s state, proven at a fresh tip (account, then provenState); refused if it does not exist. */
  pp::Roe<pp::ledger::UserAccount> state(ChainLink &link, uint64_t id);
  /** Whether account `id` exists, proven at a fresh tip. */
  pp::Roe<bool> exists(ChainLink &link, uint64_t id);
  /** Who signs for account `id`, proven at a fresh tip; refused if it does not exist. */
  pp::Roe<pp::ledger::operation::SignerSet> signers(ChainLink &link, uint64_t id);
  /**
   * Start looking for `operation`'s records (before sending it): the blocks from the signed tip down to the last one
   * before its window opened, checked, and any record already in them found (a resend). Refused for a recovery, which
   * no account pays (recoveryOnChain), and when its window opened more than kInclusionMaxBlocks blocks back.
   */
  pp::Roe<InclusionWatch> watch(ChainLink &link, const pp::ledger::operation::Operation &operation);
  /**
   * The blocks from the signed tip down to `watch.checkedTo`, checked and linked to `watch.checkedHash`, looked
   * through; `watch` moves up to the tip only once they are. Whether every record is found.
   */
  pp::Roe<bool> advance(ChainLink &link, InclusionWatch &watch);

  const pp::ledger::NetworkCard &card() const { return card_; }

private:
  /** Block 0, checked against the card (its hash, its network) once. */
  pp::Roe<pp::ledger::Ledger::ChainNode> genesis(ChainLink &link);
  /** A signed tip checked: the tip, the blocks from it down to a proof's, the authority trail at it. */
  struct TipCheck {
    VerifiedTip tip;
    std::vector<pp::ledger::Ledger::ChainNode> blocks;
    pp::ledger::AuthorityTrail trail;
  };
  /** The signed tip checked, and the blocks from it down to `downTo` (the tip's alone by default). */
  pp::Roe<TipCheck> tipAndBlocks(ChainLink &link, std::optional<uint64_t> downTo);
  /** The node's signed tip (none is an error). */
  pp::Roe<pp::ledger::Client::SignedTip> signedTip(ChainLink &link);
  /** `blocks` (the tip's first, each the one under the last) checked under `tip`: the trail from block 0, its
      signature, the headers and their records. */
  pp::Roe<TipCheck> checkUnder(ChainLink &link, const pp::ledger::Client::SignedTip &tip,
                               std::vector<pp::ledger::Ledger::ChainNode> blocks);
  /** Account `id` proven, with the check of the tip it was proven under (its blocks and its trail): one read. */
  struct AccountCheck {
    VerifiedAccount account;
    TipCheck check;
  };
  pp::Roe<AccountCheck> accountChecked(ChainLink &link, uint64_t id);

  pp::ledger::NetworkCard card_;
  std::optional<pp::ledger::Ledger::ChainNode> genesis_;
};

/** Blocks a node may trail the highest verified tip before the wallet says it is behind. */
inline constexpr uint64_t kBehindBlocks = 3;

/**
 * How one node of the card stands after a check. Verified says its answer is the chain's (signed by the beacon,
 * checked back to block 0); not that the tip is final, nor that the node is current.
 */
enum class NodeState {
  Verified, ///< its signed tip checked back to block 0
  Behind,   ///< checked, but more than kBehindBlocks under the highest checked tip of the same check, or its tip
            ///< older than the chain allows on this computer's clock (VerifiedTip::fresh)
  NoAnswer, ///< no answer to check: unreachable, a request failed, or no signed tip yet
  Failed,   ///< it answered and the answer does not check (kAnswerDoesNotCheck)
};

/** What one node of the card says: its verified tip, or why not. */
struct NodeView {
  std::string address;
  NodeState state{NodeState::NoAnswer};
  /** Verified and Behind: the tip checked. */
  std::optional<VerifiedTip> tip;
  /** Behind: blocks under the highest checked tip. */
  uint64_t behindBy{0};
  /** NoAnswer and Failed: why. */
  std::string error;
};

/** Each of `card`'s nodes asked for its tip, verified, one link each (blocking: off the UI thread). */
std::vector<NodeView> checkNodes(const pp::ledger::NetworkCard &card);

/** Marks Behind each verified view more than kBehindBlocks under the highest verified tip among `views`. */
void markBehind(std::vector<NodeView> &views);

} // namespace apps::net
