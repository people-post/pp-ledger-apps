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
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <utility>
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
  /** Slot length (seconds) and slots per epoch of the config the tip's trail checked back to block 0; 0: unknown. */
  uint64_t slotDuration{0};
  uint64_t slotsPerEpoch{0};
  /** tipFresh when tipAndBlocks checked it, on this computer's clock. Only that check says fresh: a tip nobody
   * checked is not. */
  bool fresh{false};
};

/** "12 s", "5 min", "3 h", "2 days": a span of seconds as people read it (negative counts as 0). */
std::string spanText(int64_t seconds);

/** How long `slots` slots of `slotSeconds` each last; none when it is past any span (int64 seconds). */
std::optional<int64_t> slotsSeconds(uint64_t slots, uint64_t slotSeconds);

/** "3600 s (60 min)", "5000 s (about 83 min)", "90 s"; empty when either parameter is 0 (unknown) or the
 * product is past any span. */
std::string epochLengthText(uint64_t slotDuration, uint64_t slotsPerEpoch);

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

/** How a watch for arrivals takes one proven read of the account it watches (watchTake). */
struct WatchTake {
  enum class Kind {
    /** The first read taken: what arrives is counted from its balances. */
    Baseline,
    /** A read proven in a block above the baseline's: its balances are compared with the baseline's. */
    Compare,
    /** Not above the baseline's block: it can show nothing new, and a node behind would show less. */
    NotNewer,
    /** The tip was not fresh: nothing is taken from it. */
    NotFresh,
  };
  Kind kind{Kind::NotFresh};
  /** For NotFresh: why, as a sentence. */
  std::string why;
};

/**
 * A read proven at `provenAtBlock` under `tip`, `now` on this computer's clock, by a watch whose baseline was proven at
 * `baselineHeight` (none before the first). Only a fresh tip gives a baseline or a comparison, and a comparison only
 * from a block above the baseline's.
 */
WatchTake watchTake(const VerifiedTip &tip, uint64_t provenAtBlock, std::optional<uint64_t> baselineHeight,
                    int64_t now);

/** `previous` and `next` are cards of one network (the same genesis hash), or both none. */
bool sameNetwork(const std::optional<pp::ledger::NetworkCard> &previous,
                 const std::optional<pp::ledger::NetworkCard> &next);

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

/**
 * Whether a read failed because the link to the node refuses new dials for a while (pp-cpp-amp's "dial in backoff"):
 * it says nothing of the account, and a read a little later can work. The error reaches the wallet as text (an account
 * read keeps only its message), so this reads the text, here alone; another wording reads as a node that did not
 * answer, which is said too.
 */
bool inBackoff(const std::string &error);

/**
 * Reads of the same accounts that overlap (a read of the whole list, and a read of one account alone): each read takes
 * a stamp when it starts, and its answer for an account is taken only when no read started later was taken for it
 * already. A read that began earlier and ended later never replaces a newer answer.
 */
class ReadStamps {
public:
  /** A read starts: its stamp, higher than every stamp before it. */
  uint64_t start() { return ++started_; }
  /** Whether the answer for `account` of the read stamped `stamp` is taken; when it is, it is the newest taken. */
  bool take(uint64_t account, uint64_t stamp);

private:
  uint64_t started_{0};
  std::map<uint64_t, uint64_t> taken_;
};

/** What a proof shows and where it stands, as people read it: "proven at block N, the tip", or "proven absent at
 * block N, M blocks under the tip T". */
std::string provenWhere(bool exists, uint64_t provenAtBlock, const VerifiedTip &tip);

/** Who signs for a proven account: its keys and threshold as the proof shows them. */
pp::ledger::operation::SignerSet signersOf(const VerifiedAccount &account);

/**
 * The chain's slot for `timestamp` (Unix seconds) under `config`'s slot timing, which genesis fixes: SlotCommittee's
 * own formula, the one the chain admits records by. Refused for a config with no slot timing.
 */
pp::Roe<uint64_t> slotAt(const pp::ledger::BlockChainConfig &config, int64_t timestamp);

/**
 * A record's window as it signs it (validationTsMin, validationTsMax: Unix seconds). The chain admits it only into a
 * block whose slot lies from slotAt(min) to slotAt(max), both included. A record kind with no window, or one whose
 * idempotentId is 0 (the chain then checks no window): 0 to INT64_MAX, so it is never found missing.
 */
pp::Roe<std::pair<int64_t, int64_t>> recordWindow(const pp::ledger::Ledger::Record &record);

/** What a record does, in a few words for a line that lists several ("500 to account 1048626"). */
std::string recordWhat(const pp::ledger::Ledger::Record &record);

/**
 * An operation's records looked for in checked blocks (Verifier::watch, deepen, advance). The blocks from `bottom` up
 * to `checkedTo` have been read under a signed tip, one run each the one under the last, their records the ones their
 * headers commit. The walk goes down to the last block before the earliest window opened and up past the latest
 * window's end; nothing outside the run counts until it is checked the same way and linked to it.
 */
struct InclusionWatch {
  struct Item {
    /** Type and data, as signed: matched without its signatures. */
    pp::ledger::Ledger::Record record;
    /** Its window in the chain's slots (recordWindow, slotAt). */
    uint64_t slotFrom{0};
    uint64_t slotUntil{0};
    /** Its window's end (Unix seconds), for a clock to wait by. */
    int64_t validUntil{0};
    /** The checked block that holds it. */
    std::optional<uint64_t> block;
    /** What the node said when it refused it at sending (its word only: it may still land); "" when it took it. */
    std::string refused;
  };
  std::vector<Item> items;
  /** The top of the run: the signed tip it was read under last. */
  uint64_t checkedTo{0};
  std::string checkedHash;
  uint64_t checkedSlot{0};
  /** The bottom of the run, and the hash its header names for the block under it (the next page's top). */
  uint64_t bottom{0};
  std::string bottomPrevHash;
  uint64_t bottomSlot{0};

  /** Items found in a checked block. */
  size_t landed() const;
  bool found() const { return landed() == items.size(); }
  /** Down to block 0, or to a block before `slotFrom`: no block under it can hold the record. */
  bool belowWindow(uint64_t slotFrom) const { return bottom == 0 || bottomSlot < slotFrom; }
  /** Past every window's start: the walk down is done. */
  bool bottomReached() const;
  /** Checked from before `item`'s window to past its end, and not found: it did not land. */
  bool missed(const Item &item) const;
  /** Every item found or missed: nothing more to check. */
  bool complete() const;
};

/** Blocks one read holds and checks at once (a page): the walk to where a window opened takes as many as it needs. */
inline constexpr uint64_t kInclusionPageBlocks = 1024;

/**
 * One transfer to or from an account, listed by a node (TX_TO_ACCOUNT) and checked in its block under a signed tip
 * (verify::checkTransfer, checkTransferFrom): a T_DEFAULT, or the T_NEW_USER that opened an account.
 */
struct ActivityRow {
  /** Its block, and its record's place in the block: together they name it. */
  uint64_t height{0};
  uint64_t index{0};
  /** To the account; else from it. */
  bool incoming{false};
  /** Ledger::T_DEFAULT or Ledger::T_NEW_USER. */
  uint16_t type{0};
  uint64_t tokenId{0};
  /** The payer of a transfer to the account; the account paid, or opened, by one from it. */
  uint64_t counterpart{0};
  uint64_t amount{0};
  /** Paid by the payer, in the native token. */
  uint64_t fee{0};
  /** The transfer's `meta`, as signed. */
  std::string meta;
  /** Unix seconds from which its block is final (its header's `finalAt`). */
  int64_t finalAt{0};
  /** Its block's time (Unix seconds), from the header checked. */
  int64_t time{0};
  /** Final under the tip it was checked under: its block's finalAt at or before the tip block's slot start. */
  bool final{false};
};

/**
 * An account's transfers, read down from one signed tip (Verifier::activity, then older). Every row is checked in
 * its block, the blocks linked from the tip down. What the listing leaves out is the node's choice: no read of a
 * listing proves a transfer is missing from it, short of reading every block. Programs' moves are not listed.
 */
struct ActivityRead {
  uint64_t accountId{0};
  /** The node lists transfers from the account too (TX_TO_ACCOUNT version 3); false: only those to it. */
  bool both{true};
  /** Newest first: by block, then by place in the block. */
  std::vector<ActivityRow> rows;
  /** The signed tip read under. */
  uint64_t tipHeight{0};
  /** The lowest block listed: the listing covers it up to the tip. 0 once block 0 is. */
  uint64_t listedFrom{0};
  /** Listed down to block 0: nothing older to list. */
  bool done() const { return listedFrom == 0; }
  /** Listed and not checked yet: the blocks down to them are still to read (Verifier::walk). */
  std::vector<pp::ledger::Client::TransferTo> pendingTo;
  std::vector<pp::ledger::Client::TransferFrom> pendingFrom;
  bool waiting() const { return !pendingTo.empty() || !pendingFrom.empty(); }
  /** Blocks one listing stretch covers (kActivityPageBlocks; fewer in tests). */
  uint64_t pageBlocks{0};
  /** The size of the next stretch: smaller after one that listed more than kActivityMaxRows; 0 = pageBlocks. */
  uint64_t stretchBlocks{0};

  /**
   * The run checked: the signed tip, its trail, and its blocks from the tip's down. Records are kept only where rows
   * are; what a block's hash does not cover (its committee, its producer's signatures) is dropped.
   */
  pp::ledger::Client::SignedTip tip;
  std::optional<pp::ledger::AuthorityTrail> trail;
  std::vector<pp::ledger::Ledger::ChainNode> blocks;
};

/** Blocks one listing reply covers at most (TX_TO_ACCOUNT pages). */
inline constexpr uint64_t kActivityPageBlocks = pp::ledger::Client::kMaxTransfersToBlocks;
/**
 * Stretches one read lists down at most when it finds no transfer (Verifier::activity, older): an account quiet for
 * long is shown a stretch at a time.
 */
inline constexpr uint64_t kActivityScanPages = 10;
/**
 * Transfers a stretch of more than one block lists at most: past it the stretch is listed again at half the size, down
 * to a block, which is listed in one reply and bounded by the wire (Verifier::activity, older). What the wallet holds
 * of a listing is bounded by this, not by what a node sends.
 */
inline constexpr size_t kActivityMaxRows = 500;
/**
 * Listed transfers one walk step checks at most (Verifier::walk): each check reads its whole block (its records
 * hashed and read), so a busy block is checked over several steps and other reads go between them.
 */
inline constexpr size_t kActivityChecksPerStep = 32;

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
   * Start looking for `operation`'s records (once it is sent): the signed tip's block, checked, and each record's window
   * in slots from the config that check proves. deepen then walks down from it, advance up. Refused for a recovery,
   * which no account pays (recoveryOnChain).
   */
  pp::Roe<InclusionWatch> watch(ChainLink &link, const pp::ledger::operation::Operation &operation);
  /**
   * The next page down from `watch.bottom`, linked to it by hash and checked against its headers, looked through.
   * Whether the walk has reached below every window (InclusionWatch::bottomReached).
   */
  pp::Roe<bool> deepen(ChainLink &link, InclusionWatch &watch, uint64_t pageBlocks = kInclusionPageBlocks);
  /**
   * The blocks from the signed tip down to `watch.checkedTo`, checked page by page and linked to `watch.checkedHash`,
   * looked through; `watch` moves up to the tip only once they are. When they do not link (the chain under the tip
   * is not the one checked before), the watch starts again from the tip and must be walked down again. Whether every
   * record is found.
   */
  pp::Roe<bool> advance(ChainLink &link, InclusionWatch &watch, uint64_t pageBlocks = kInclusionPageBlocks);
  /**
   * Start reading account `id`'s transfers: the node's signed tip checked, then its listing read down from the tip a
   * stretch of `pageBlocks` at a time until one holds some, or kActivityScanPages are listed. What is listed waits for
   * walk to check it. A node built before transfers from an account were listed (it refuses version 3) is read for
   * those to it only: ActivityRead::both says which.
   */
  pp::Roe<ActivityRead> activity(ChainLink &link, uint64_t id, uint64_t pageBlocks = kActivityPageBlocks);
  /** List the next stretches down from `read.listedFrom` as activity does, under the same tip. Nothing once done. */
  pp::Roe<void> older(ChainLink &link, ActivityRead &read);
  /**
   * Up to `pageBlocks` more blocks read down toward the transfers waiting, linked by hash to the run read before;
   * once the run reaches the lowest, up to kActivityChecksPerStep of them are checked in their blocks
   * (verify::checkTransfer, checkTransferFrom) and join `read.rows`. Whether none waits. One page or one batch of
   * checks a call, so a caller lets other reads go between them.
   */
  pp::Roe<bool> walk(ChainLink &link, ActivityRead &read, uint64_t pageBlocks = kInclusionPageBlocks);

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
  /** The signed tip checked with up to `pageBlocks` blocks under it, stopping at `stop` (included) or block 0. */
  pp::Roe<TipCheck> pageUnderTip(ChainLink &link, const pp::ledger::Client::SignedTip &tip, uint64_t pageBlocks,
                                 const std::function<bool(const pp::ledger::Ledger::ChainNode &)> &stop);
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
