#include "net/WalletChain.h"

#include "core/Localization.h"
#include "net/TokenOperations.h"

#include "core/Amounts.h"
#include "core/TokenUnits.h"
#include "ledger/chain/AccountBuffer.h"
#include "ledger/chain/ClientVerify.h"
#include "ledger/chain/Domains.h"
#include "ledger/chain/RecordHandler.h"
#include "ledger/ledger/AccountIds.h"
#include "ledger/common/BinaryPack.hpp"
#include "ledger/consensus/SlotCommittee.h"

#include <algorithm>
#include <cctype>
#include <ctime>
#include <limits>
#include <utility>
#include <set>
#include <string>
#include <type_traits>
#include <variant>

namespace apps::net {

pp::Roe<void> checkProofDepth(uint64_t tipHeight, uint64_t proofBlock) {
  if (proofBlock > tipHeight) {
    return pp::Error("The node's state is ahead of its signed tip: ask again");
  }
  if (tipHeight - proofBlock > kProofLagBlocks) {
    return pp::Error("The node's proof is from block " + std::to_string(proofBlock) + ", " +
                     std::to_string(tipHeight - proofBlock) + " under its signed tip " + std::to_string(tipHeight) +
                     ": only a proof at the tip is taken");
  }
  return {};
}

int64_t freshBoundSeconds(const pp::ledger::BlockChainConfig &config) {
  if (config.heartbeatSlots == 0 || config.slotDuration == 0) {
    return 0;
  }
  return static_cast<int64_t>(2 * config.heartbeatSlots * config.slotDuration) + kClockSkewSeconds;
}

namespace {

/** The unit spanText counts a span in, and its name: s below 2 min, min below 2 h, h below 2 days, then days. */
std::pair<int64_t, const char *> spanUnit(int64_t seconds) {
  if (seconds < 120) {
    return {1, "common.span.s"};
  }
  if (seconds < 7200) {
    return {60, "common.span.min"};
  }
  if (seconds < 172800) {
    return {3600, "common.span.h"};
  }
  return {86400, "common.span.days"};
}

} // namespace

std::string spanText(int64_t seconds) {
  seconds = std::max<int64_t>(0, seconds);
  const auto [unit, name] = spanUnit(seconds);
  return i18n::tr(name, {{"n", std::to_string(seconds / unit)}});
}

std::optional<int64_t> slotsSeconds(uint64_t slots, uint64_t slotSeconds) {
  if (slotSeconds != 0 && slots > static_cast<uint64_t>(std::numeric_limits<int64_t>::max()) / slotSeconds) {
    return std::nullopt;
  }
  return static_cast<int64_t>(slots * slotSeconds);
}

std::string epochLengthText(uint64_t slotDuration, uint64_t slotsPerEpoch) {
  const auto length = slotsSeconds(slotsPerEpoch, slotDuration);
  if (slotDuration == 0 || slotsPerEpoch == 0 || !length) {
    return "";
  }
  const int64_t seconds = *length;
  const int64_t unit = spanUnit(seconds).first;
  if (unit == 1) {
    return spanText(seconds);
  }
  return i18n::tr(seconds % unit == 0 ? "common.span.epoch" : "common.span.epoch_about",
                  {{"seconds", std::to_string(seconds)}, {"span", spanText(seconds)}});
}

bool clockBehind(int64_t timestamp, int64_t now) { return timestamp - now > kClockSkewSeconds; }

bool tipFresh(int64_t timestamp, int64_t now, int64_t boundSeconds) {
  return !clockBehind(timestamp, now) && (boundSeconds == 0 || now - timestamp <= boundSeconds);
}

pp::Roe<void> requireFresh(const VerifiedTip &tip, int64_t now) {
  const bool freshNow = tipFresh(tip.timestamp, now, tip.freshForSeconds);
  if (tip.fresh && freshNow) {
    return {};
  }
  if (freshNow) {
    // Not fresh when it was read (or never checked), and it would be now: the clock was set since, so read again.
    return pp::Error("This was read when the node's latest block did not look fresh on this computer's clock, and "
                     "it would now: read it again (Accounts) before anything is made from it");
  }
  if (clockBehind(tip.timestamp, now)) {
    return pp::Error("The node's latest block is " + std::to_string((tip.timestamp - now) / 60) +
                     " min ahead of this computer's clock: this computer's clock is behind the chain's, so no age "
                     "can be judged and an operation would carry a wrong validity window. Set the clock");
  }
  return pp::Error("The node's latest block is " + std::to_string((now - tip.timestamp) / 60) +
                   " min old on this computer's clock, and this chain makes one at least every " +
                   std::to_string(std::max<int64_t>(1, (tip.freshForSeconds - kClockSkewSeconds) / 2)) +
                   " s: this node is behind, or this computer's clock is wrong. Nothing is made from a balance that "
                   "may be old: choose another node (Network), or set the clock");
}

WatchTake watchTake(const VerifiedTip &tip, uint64_t provenAtBlock, std::optional<uint64_t> baselineHeight,
                    int64_t now) {
  if (auto fresh = requireFresh(tip, now); !fresh) {
    if (!tip.fresh && tipFresh(tip.timestamp, now, tip.freshForSeconds)) {
      // The clock was set since the read: the next read is judged on it.
      return {WatchTake::Kind::NotFresh, "The node's latest block did not look fresh on this computer's clock when "
                                         "this was read"};
    }
    return {WatchTake::Kind::NotFresh, fresh.error().message};
  }
  if (!baselineHeight) {
    return {WatchTake::Kind::Baseline, ""};
  }
  return {provenAtBlock > *baselineHeight ? WatchTake::Kind::Compare : WatchTake::Kind::NotNewer, ""};
}

bool sameNetwork(const std::optional<pp::ledger::NetworkCard> &previous,
                 const std::optional<pp::ledger::NetworkCard> &next) {
  if (!previous || !next) {
    return !previous && !next;
  }
  return previous->genesisHash == next->genesisHash;
}

std::string provenWhere(uint64_t provenAtBlock, const VerifiedTip &tip) {
  const std::string at = "at block " + plainNumber(provenAtBlock);
  if (provenAtBlock >= tip.height) {
    return at + ", the tip";
  }
  const uint64_t under = tip.height - provenAtBlock;
  return at + ", " + std::to_string(under) + (under == 1 ? " block" : " blocks") + " under the tip " +
         plainNumber(tip.height);
}

pp::Roe<pp::ledger::Ledger::ChainNode> Verifier::genesis(ChainLink &link) {
  if (genesis_) {
    return *genesis_;
  }
  auto block = link.block(0);
  if (!block) {
    return block.error();
  }
  if (auto ok = pp::ledger::verify::checkGenesis(block.value(), card_.genesisHash); !ok) {
    return pp::Error(kAnswerDoesNotCheck, ok.error().message + ": this node serves another chain");
  }
  // Its network: the genesis record's config.
  const auto &records = block.value().block.records;
  auto tx = records.empty() ? pp::Roe<pp::ledger::Ledger::TxGenesis>(pp::Error("no genesis record"))
                            : pp::ledger::utl::binaryUnpack<pp::ledger::Ledger::TxGenesis>(records.front().data);
  pp::ledger::GenesisAccountMeta meta;
  if (!tx || !meta.ltsFromString(tx.value().meta) || meta.config.networkId != card_.networkId) {
    return pp::Error(kAnswerDoesNotCheck, "Block 0 is not network " + card_.networkId + "'s");
  }
  genesis_ = block.value();
  return *genesis_;
}

pp::Roe<pp::ledger::Client::SignedTip> Verifier::signedTip(ChainLink &link) {
  auto signedTip = link.signedTip();
  if (!signedTip) {
    return signedTip.error();
  }
  if (!signedTip.value()) {
    return pp::Error("The node holds no tip the beacon signed");
  }
  return *signedTip.value();
}

pp::Roe<Verifier::TipCheck> Verifier::tipAndBlocks(ChainLink &link, std::optional<uint64_t> downTo) {
  auto zero = genesis(link);
  if (!zero) {
    return zero.error();
  }
  auto signed_ = signedTip(link);
  if (!signed_) {
    return signed_.error();
  }
  const pp::ledger::Client::SignedTip &tip = signed_.value();
  // The bound is from the tip just verified below, never from a height the node states apart from it.
  const uint64_t bottom = downTo.value_or(tip.height);
  if (auto deep = checkProofDepth(tip.height, bottom); !deep) {
    return deep.error();
  }
  std::vector<pp::ledger::Ledger::ChainNode> blocks;
  for (uint64_t id = tip.height + 1; id-- > bottom;) {
    auto block = link.block(id);
    if (!block) {
      return block.error();
    }
    blocks.push_back(std::move(block.value()));
  }
  return checkUnder(link, tip, std::move(blocks));
}

pp::Roe<Verifier::TipCheck> Verifier::checkUnder(ChainLink &link, const pp::ledger::Client::SignedTip &tip,
                                                 std::vector<pp::ledger::Ledger::ChainNode> blocks) {
  auto zero = genesis(link);
  if (!zero) {
    return zero.error();
  }
  if (blocks.empty() || blocks.front().block.index != tip.height) {
    return pp::Error("No block read under the tip");
  }
  auto proof = link.authorityProof(tip.height);
  if (!proof) {
    return proof.error();
  }
  auto trail = pp::ledger::verify::authorityAt(zero.value(), card_.genesisHash, proof.value(), tip.height,
                                       blocks.front().block.epoch);
  if (!trail) {
    return pp::Error(kAnswerDoesNotCheck,
                     "The beacon authority does not follow from block 0: " + trail.error().message);
  }
  if (auto ok = trail.value().verifyTip(tip); !ok) {
    return pp::Error(kAnswerDoesNotCheck, "The tip is not the beacon's: " + ok.error().message);
  }
  if (auto ok = pp::ledger::verify::checkBlocksUnderTip(tip, blocks); !ok) {
    return pp::Error(kAnswerDoesNotCheck, ok.error().message);
  }
  VerifiedTip verified;
  verified.height = tip.height;
  verified.generation = tip.generation;
  verified.epoch = blocks.front().block.epoch;
  verified.timestamp = blocks.front().block.timestamp;
  // The bound from the config the trail checked back to block 0, never from the node's word; the time from this
  // computer's clock.
  verified.freshForSeconds = freshBoundSeconds(trail.value().config());
  verified.fresh = tipFresh(verified.timestamp, std::time(nullptr), verified.freshForSeconds);
  verified.slotDuration = trail.value().config().slotDuration;
  verified.slotsPerEpoch = trail.value().config().slotsPerEpoch;
  return TipCheck{verified, std::move(blocks), std::move(trail.value())};
}

pp::Roe<VerifiedTip> Verifier::tip(ChainLink &link) {
  auto checked = tipAndBlocks(link, std::nullopt);
  if (!checked) {
    return checked.error();
  }
  return checked.value().tip;
}

pp::Roe<Verifier::AccountCheck> Verifier::accountChecked(ChainLink &link, uint64_t id) {
  pp::Error why; // the last attempt's, whole: its code says whether the answer did not check
  // The node's state may be a block ahead of the beacon's latest signature: a moment later it is not.
  for (int attempt = 0; attempt < 3; ++attempt) {
    auto proof = link.accountProof(id);
    if (!proof) {
      why = proof.error();
      continue;
    }
    auto checked = tipAndBlocks(link, proof.value().blockId);
    if (!checked) {
      if (checked.error().code == kAnswerDoesNotCheck) {
        return checked.error(); // the retry is for a state a block ahead of the signature, not for a failed check
      }
      why = checked.error();
      continue;
    }
    auto proven = pp::ledger::verify::checkAccountProof(checked.value().blocks.back().block, proof.value(), id);
    if (!proven) {
      return pp::Error(kAnswerDoesNotCheck,
                       "The node's account proof does not hold: " + proven.error().message);
    }
    VerifiedAccount out;
    out.id = id;
    out.exists = proven.value().wallet.has_value();
    if (out.exists) {
      out.wallet = *proven.value().wallet;
    }
    out.attachmentHash = proven.value().attachmentHash;
    out.provenAtBlock = proven.value().blockId;
    out.tip = checked.value().tip;
    return AccountCheck{std::move(out), std::move(checked.value())};
  }
  return why;
}

pp::Roe<VerifiedAccount> Verifier::account(ChainLink &link, uint64_t id) {
  auto checked = accountChecked(link, id);
  if (!checked) {
    return checked.error();
  }
  return std::move(checked.value().account);
}

pp::Roe<VerifiedDomain> Verifier::domain(ChainLink &link, const std::string &typed) {
  auto name = pp::ledger::chain_domain::normalize(typed);
  if (!name) {
    return pp::Error("Not a domain: 1 to 7 letters A-Z");
  }
  pp::Error why; // the last attempt's, whole: its code says whether the answer did not check
  for (int attempt = 0; attempt < 3; ++attempt) {
    auto proof = link.domainProof(*name);
    if (!proof) {
      why = proof.error();
      continue;
    }
    auto checked = tipAndBlocks(link, proof.value().blockId);
    if (!checked) {
      if (checked.error().code == kAnswerDoesNotCheck) {
        return checked.error(); // the retry is for a state a block ahead of the signature, not for a failed check
      }
      why = checked.error();
      continue;
    }
    auto proven = pp::ledger::verify::checkDomainProof(checked.value().blocks.back().block, proof.value(), *name);
    if (!proven) {
      return pp::Error(kAnswerDoesNotCheck,
                       "The node's domain proof does not hold: " + proven.error().message);
    }
    VerifiedDomain out;
    out.domain = *name;
    out.accountId = proven.value().accountId;
    out.provenAtBlock = proven.value().blockId;
    out.tip = checked.value().tip;
    return out;
  }
  return why;
}

pp::Roe<uint64_t> Verifier::accountOf(ChainLink &link, const std::string &typed) {
  std::string text;
  for (char c : typed) {
    if (c != ' ' && c != ',' && c != '\t') {
      text.push_back(c);
    }
  }
  if (!text.empty() && std::all_of(text.begin(), text.end(), [](unsigned char c) { return std::isdigit(c); })) {
    try {
      return static_cast<uint64_t>(std::stoull(text));
    } catch (const std::exception &) {
      return pp::Error("Not an account number: " + typed);
    }
  }
  auto found = domain(link, text);
  if (!found) {
    return found.error();
  }
  return accountOfDomain(found.value(), std::time(nullptr));
}

pp::Roe<uint64_t> accountOfDomain(const VerifiedDomain &found, int64_t now) {
  if (auto fresh = requireFresh(found.tip, now); !fresh) {
    return fresh.error();
  }
  if (!found.accountId) {
    return pp::Error("No account has the domain " + found.domain + " (proven)");
  }
  return *found.accountId;
}

pp::Roe<uint64_t> minimumFee(const ChainInfo &chain, const pp::ledger::Ledger::Record &record) {
  auto typed = record.decode();
  if (!typed) {
    return pp::Error("The transaction does not decode: " + typed.error().message);
  }
  auto fee = pp::ledger::minimumFeeFor(chain.meta.config, typed.value());
  if (!fee) {
    return pp::Error("Cannot work out the fee: " + fee.error().message);
  }
  return fee.value();
}

pp::Roe<void> checkAdminSnapshot(const std::vector<pp::ledger::Ledger::ChainNode> &blocks,
                                 const pp::ledger::Client::Wallet &proven, const pp::ledger::Client::Wallet &trailAdmin) {
  bool authorityMoved = false;
  bool epochBegan = false;
  for (size_t i = 0; i + 1 < blocks.size(); ++i) { // the blocks above the proof's
    for (const auto &record : blocks[i].block.records) {
      authorityMoved = authorityMoved || pp::ledger::AuthorityTrail::changesAuthority(record);
    }
    epochBegan = epochBegan || blocks[i].block.epoch != blocks[i + 1].block.epoch;
  }
  const bool same = proven.publicKeys == trailAdmin.publicKeys && proven.minSignatures == trailAdmin.minSignatures;
  if (authorityMoved || (!same && epochBegan)) {
    return pp::Error("The admin set or the chain's authority changed in the last block or two, and this node's state "
                     "is not at the tip yet: ask again in a moment (once it applies the blocks it holds)");
  }
  if (!same) {
    return pp::Error(kAnswerDoesNotCheck,
                     "The node's genesis account and the admin set its blocks give are not the same");
  }
  return {};
}

pp::Roe<ChainInfo> Verifier::chain(ChainLink &link) {
  // One read: the genesis account's proof and the tip it was proven under, with that tip's trail and blocks.
  auto proven = accountChecked(link, pp::ledger::AccountIds::ID_GENESIS);
  if (!proven) {
    return proven.error();
  }
  const VerifiedAccount &genesis = proven.value().account;
  const TipCheck &checked = proven.value().check;
  const VerifiedTip &tip = checked.tip;
  if (auto fresh = requireFresh(tip, std::time(nullptr)); !fresh) {
    return fresh.error();
  }
  const pp::ledger::AuthorityTrail &trail = checked.trail;
  if (trail.config().networkId != card_.networkId) {
    return pp::Error(kAnswerDoesNotCheck, "The chain's config names network '" + trail.config().networkId +
                                              "', and the network card '" + card_.networkId + "'");
  }
  if (!genesis.exists) {
    return pp::Error(kAnswerDoesNotCheck, "The node proves no genesis account");
  }
  if (auto one = checkAdminSnapshot(checked.blocks, genesis.wallet, trail.admin()); !one) {
    return one.error();
  }
  auto state = provenState(link, genesis); // its attachment, checked against the proven hash
  if (!state) {
    return state.error();
  }
  ChainInfo out;
  out.networkId = card_.networkId;
  out.genesisHash = card_.genesisHash;
  out.nextBlockId = tip.height + 1;
  out.tipSlot = checked.blocks.front().block.slot;
  out.meta.config = trail.config();
  out.meta.authority = trail.authority();
  out.meta.hasPending = trail.pending().has_value();
  if (trail.pending()) {
    out.meta.pending = *trail.pending();
  }
  out.meta.genesis = std::move(state.value());
  return out;
}

pp::Roe<pp::ledger::UserAccount> Verifier::state(ChainLink &link, uint64_t id) {
  auto proven = account(link, id);
  if (!proven) {
    return proven.error();
  }
  return provenState(link, proven.value());
}

pp::Roe<bool> Verifier::exists(ChainLink &link, uint64_t id) {
  auto proven = account(link, id);
  if (!proven) {
    return proven.error();
  }
  if (auto fresh = requireFresh(proven.value().tip, std::time(nullptr)); !fresh) {
    return fresh.error();
  }
  return proven.value().exists;
}

pp::Roe<pp::ledger::operation::SignerSet> Verifier::signers(ChainLink &link, uint64_t id) {
  auto proven = account(link, id);
  if (!proven) {
    return proven.error();
  }
  if (auto fresh = requireFresh(proven.value().tip, std::time(nullptr)); !fresh) {
    return fresh.error();
  }
  if (!proven.value().exists) {
    return pp::Error("Account " + std::to_string(id) + " does not exist (proven)");
  }
  return signersOf(proven.value());
}

pp::Roe<uint64_t> slotAt(const pp::ledger::BlockChainConfig &config, int64_t timestamp) {
  if (config.slotDuration == 0 || config.slotsPerEpoch == 0) {
    return pp::Error("The chain's config sets no slot timing");
  }
  pp::ledger::consensus::SlotCommittee slots;
  pp::ledger::consensus::SlotCommittee::Config timing;
  timing.genesisTime = config.genesisTime;
  timing.slotDuration = config.slotDuration;
  timing.slotsPerEpoch = config.slotsPerEpoch;
  slots.init(timing);
  return slots.getSlotFromTimestamp(timestamp);
}

pp::Roe<std::pair<int64_t, int64_t>> recordWindow(const pp::ledger::Ledger::Record &record) {
  auto typed = record.decode();
  if (!typed) {
    return pp::Error("The record does not decode: " + typed.error().message);
  }
  return std::visit(
      [](const auto &tx) -> std::pair<int64_t, int64_t> {
        if constexpr (std::is_base_of_v<pp::ledger::Ledger::TxIdempotencyWindow, std::decay_t<decltype(tx)>>) {
          if (tx.idempotentId != 0) { // the chain skips the window of a record with none (validateIdempotencyRules)
            return {tx.validationTsMin, tx.validationTsMax};
          }
          return {0, std::numeric_limits<int64_t>::max()};
        } else {
          return {0, std::numeric_limits<int64_t>::max()};
        }
      },
      typed.value());
}

std::string recordWhat(const pp::ledger::Ledger::Record &record) {
  if (record.type == pp::ledger::Ledger::T_DEFAULT) {
    if (auto tx = pp::ledger::utl::binaryUnpack<pp::ledger::Ledger::TxDefault>(record.data)) {
      return amountText(tx.value().amount, tx.value().tokenId) + " to account " +
             std::to_string(tx.value().toWalletId);
    }
  }
  return "a record of type " + std::to_string(record.type);
}

size_t InclusionWatch::landed() const {
  return static_cast<size_t>(std::count_if(items.begin(), items.end(), [](const Item &i) { return i.block.has_value(); }));
}

bool InclusionWatch::bottomReached() const {
  return std::all_of(items.begin(), items.end(), [this](const Item &i) { return i.block || belowWindow(i.slotFrom); });
}

bool InclusionWatch::missed(const Item &item) const {
  return !item.block && belowWindow(item.slotFrom) && checkedSlot > item.slotUntil;
}

bool InclusionWatch::complete() const {
  return std::all_of(items.begin(), items.end(), [this](const Item &i) { return i.block || missed(i); });
}

namespace {

/** Mark in `watch` every record `blocks` hold (type and data) with the block that holds it. */
void markFound(InclusionWatch &watch, const std::vector<pp::ledger::Ledger::ChainNode> &blocks) {
  for (const auto &node : blocks) {
    for (auto &item : watch.items) {
      if (item.block) {
        continue;
      }
      for (const auto &r : node.block.records) {
        if (r.type == item.record.type && r.data == item.record.data) {
          item.block = node.block.index;
          break;
        }
      }
    }
  }
}

/** The run's bottom moved down to `blocks.back()`. */
void setBottom(InclusionWatch &watch, const std::vector<pp::ledger::Ledger::ChainNode> &blocks) {
  watch.bottom = blocks.back().block.index;
  watch.bottomPrevHash = blocks.back().block.previousHash;
  watch.bottomSlot = blocks.back().block.slot;
}

/** The run's top moved up to `blocks.front()`, the signed tip's. */
void setTop(InclusionWatch &watch, const std::vector<pp::ledger::Ledger::ChainNode> &blocks) {
  watch.checkedTo = blocks.front().block.index;
  watch.checkedHash = blocks.front().hash;
  watch.checkedSlot = blocks.front().block.slot;
}

/**
 * Up to `count` blocks from `top` down, stopping at `stop` (included) or block 0, checked against `topHash`: each
 * hashes to its hash and holds the records its header commits, each the one its upper neighbour names. The page under
 * a page already checked: `topHash` is that page's lowest block's previousHash.
 */
pp::Roe<std::vector<pp::ledger::Ledger::ChainNode>>
linkedPage(ChainLink &link, uint64_t top, const std::string &topHash, uint64_t count,
           const std::function<bool(const pp::ledger::Ledger::ChainNode &)> &stop) {
  std::vector<pp::ledger::Ledger::ChainNode> blocks;
  for (uint64_t id = top + 1; id-- > 0 && blocks.size() < count;) {
    auto block = link.block(id);
    if (!block) {
      return block.error();
    }
    blocks.push_back(std::move(block.value()));
    if (stop(blocks.back())) {
      break;
    }
  }
  pp::ledger::Client::SignedTip anchor;
  anchor.height = top;
  anchor.blockHash = topHash;
  if (auto ok = pp::ledger::verify::checkBlocksUnderTip(anchor, blocks); !ok) {
    return pp::Error(kAnswerDoesNotCheck, ok.error().message);
  }
  return blocks;
}

/** The run is `blocks` alone (the signed tip's first), its records looked through. */
void startRun(InclusionWatch &watch, const std::vector<pp::ledger::Ledger::ChainNode> &blocks) {
  markFound(watch, blocks);
  setTop(watch, blocks);
  setBottom(watch, blocks);
}

} // namespace

pp::Roe<Verifier::TipCheck> Verifier::pageUnderTip(ChainLink &link, const pp::ledger::Client::SignedTip &tip,
                                                   uint64_t pageBlocks,
                                                   const std::function<bool(const pp::ledger::Ledger::ChainNode &)> &stop) {
  std::vector<pp::ledger::Ledger::ChainNode> blocks;
  for (uint64_t id = tip.height + 1; id-- > 0 && blocks.size() < std::max<uint64_t>(pageBlocks, 1);) {
    auto block = link.block(id);
    if (!block) {
      return block.error();
    }
    blocks.push_back(std::move(block.value()));
    if (stop(blocks.back())) {
      break;
    }
  }
  return checkUnder(link, tip, std::move(blocks));
}

pp::Roe<InclusionWatch> Verifier::watch(ChainLink &link, const pp::ledger::operation::Operation &operation) {
  if (operation.kind == pp::ledger::operation::Kind::Recovery) {
    return pp::Error("A recovery is found on the chain itself (its pending or applied admin set), not in a payer's "
                     "blocks");
  }
  auto signed_ = signedTip(link);
  if (!signed_) {
    return signed_.error();
  }
  InclusionWatch out;
  std::vector<pp::ledger::Ledger::Record> records{operation.record};
  records.insert(records.end(), operation.moreRecords.begin(), operation.moreRecords.end());
  std::vector<std::pair<int64_t, int64_t>> windows;
  for (const auto &record : records) {
    auto window = recordWindow(record);
    if (!window) {
      return pp::Error("The operation does not read: " + window.error().message);
    }
    windows.push_back(window.value());
  }
  // The tip's block alone first: the slots the windows span need the config it checks back to block 0. deepen walks
  // down from it.
  auto checked = pageUnderTip(link, signed_.value(), 1, [](const auto &) { return true; });
  if (!checked) {
    return checked.error();
  }
  const pp::ledger::BlockChainConfig &config = checked.value().trail.config();
  for (size_t i = 0; i < records.size(); ++i) {
    auto from = slotAt(config, windows[i].first);
    auto until = slotAt(config, windows[i].second);
    if (!from || !until) {
      return from ? until.error() : from.error();
    }
    InclusionWatch::Item item;
    item.record = records[i]; // matched on type and data: its signatures are not compared
    item.slotFrom = from.value();
    item.slotUntil = until.value();
    item.validUntil = windows[i].second;
    out.items.push_back(std::move(item));
  }
  startRun(out, checked.value().blocks);
  return out;
}

pp::Roe<bool> Verifier::deepen(ChainLink &link, InclusionWatch &watch, uint64_t pageBlocks) {
  if (watch.bottomReached()) {
    return true;
  }
  uint64_t from = std::numeric_limits<uint64_t>::max();
  for (const auto &item : watch.items) {
    if (!item.block) {
      from = std::min(from, item.slotFrom);
    }
  }
  auto page = linkedPage(link, watch.bottom - 1, watch.bottomPrevHash, std::max<uint64_t>(pageBlocks, 1),
                         [from](const pp::ledger::Ledger::ChainNode &node) { return node.block.slot < from; });
  if (!page) {
    return page.error();
  }
  markFound(watch, page.value());
  setBottom(watch, page.value());
  return watch.bottomReached();
}

pp::Roe<bool> Verifier::advance(ChainLink &link, InclusionWatch &watch, uint64_t pageBlocks) {
  if (watch.found()) {
    return true;
  }
  auto signed_ = signedTip(link);
  if (!signed_) {
    return signed_.error();
  }
  const pp::ledger::Client::SignedTip &tip = signed_.value();
  if (tip.height < watch.checkedTo || (tip.height == watch.checkedTo && tip.blockHash == watch.checkedHash)) {
    return false; // nothing new under a signature yet (or a node behind the one read before)
  }
  // Down to the block checked last, included: the new ones must link to it, so no range is skipped.
  const uint64_t to = watch.checkedTo;
  auto atTop = [to](const pp::ledger::Ledger::ChainNode &node) { return node.block.index <= to; };
  bool links = tip.height > to;
  std::vector<pp::ledger::Ledger::ChainNode> run;
  if (links) {
    auto checked = pageUnderTip(link, tip, pageBlocks, atTop);
    if (!checked) {
      return checked.error();
    }
    run = std::move(checked.value().blocks);
    while (run.back().block.index > to) {
      auto page = linkedPage(link, run.back().block.index - 1, run.back().block.previousHash,
                             std::max<uint64_t>(pageBlocks, 1), atTop);
      if (!page) {
        return page.error();
      }
      run.insert(run.end(), page.value().begin(), page.value().end());
    }
    links = run.back().hash == watch.checkedHash;
  }
  if (!links) {
    // The chain under the signed tip is not the one checked before (another block at the height checked last): what
    // was found there may not be on it. Start again from this tip; the walk down is made again.
    auto checked = pageUnderTip(link, tip, 1, [](const auto &) { return true; });
    if (!checked) {
      return checked.error();
    }
    for (auto &item : watch.items) {
      item.block.reset();
    }
    startRun(watch, checked.value().blocks);
    return watch.found();
  }
  run.pop_back(); // the block checked before: looked through already
  markFound(watch, run);
  setTop(watch, run);
  return watch.found();
}

namespace {

using pp::ledger::Client;

/** Newest first: by block, then by place in the block. */
bool newerFirst(const ActivityRow &a, const ActivityRow &b) {
  return a.height != b.height ? a.height > b.height : a.index > b.index;
}

/**
 * List `read`'s account down from `read.listedFrom` (excluded), a stretch of blocks at a time, until one holds
 * transfers or kActivityScanPages are listed; `read.listedFrom` moves down to the lowest block listed. What is listed
 * waits in `read.pendingTo` and `read.pendingFrom` for its blocks (Verifier::walk). A reply's rows are kept only from
 * the block it was asked from to the one it says it read up to, and below where the read stood (the rows above were
 * taken already). A stretch that lists more than kActivityMaxRows is listed again at half the size, down to one
 * block; the size doubles back after a stretch under half the bound. What the wallet holds is bounded here, not by
 * what a node sends.
 *
 * One block is listed in one reply: the first reply's nextHeight is past the block, or it is refused. That reply is
 * bounded by the wire (rpc::kMaxMessageBytes, which AmpLedgerTransport refuses a response above), so a one-block
 * stretch takes what it lists with no count of the wallet's own: a chain's maxTransactionsPerBlock may be 0 (no
 * limit), or lower now than when an older block was made. Each row is checked in the block, lowest first; the first
 * that is not there ends the read.
 */
pp::Roe<void> listDown(ChainLink &link, ActivityRead &read) {
  const uint64_t asked = std::clamp<uint64_t>(read.pageBlocks, 1, kActivityPageBlocks);
  uint64_t page = std::clamp<uint64_t>(read.stretchBlocks == 0 ? asked : read.stretchBlocks, 1, asked);
  for (uint64_t pages = 0; read.listedFrom > 0 && pages < kActivityScanPages && !read.waiting(); ++pages) {
    const uint64_t top = read.listedFrom;
    uint64_t start = 0;
    std::vector<Client::TransferTo> to;
    std::vector<Client::TransferFrom> from;
    for (;;) {
      start = top > page ? top - page : 0;
      to.clear();
      from.clear();
      // A transfer listed again (in a reply or the next) is taken once: it is checked once, and counts once.
      std::set<std::pair<uint64_t, uint64_t>> seenTo;
      std::set<std::pair<uint64_t, uint64_t>> seenFrom;
      bool over = false;
      for (uint64_t cursor = start; cursor < top && !over;) {
        Client::TransfersToRequest request;
        request.accountId = read.accountId;
        request.fromHeight = cursor;
        request.throughTip = true; // the blocks above the final height too: each row says whether its block is final
        request.alsoFrom = read.both;
        auto listed = link.transfersTo(request);
        const bool firstAsk = read.rows.empty() && top == read.tipHeight + 1 && cursor == start;
        if (!listed && firstAsk && read.both && listed.error().code == Client::E_SERVER_ERROR) {
          // A node built before transfers from an account were listed refuses version 3; one that refuses version 2
          // too refused for another reason, and says which.
          request.alsoFrom = false;
          auto toOnly = link.transfersTo(request);
          if (toOnly) {
            read.both = false;
          }
          listed = std::move(toOnly);
        }
        if (!listed) {
          return listed.error();
        }
        const Client::TransfersToResponse &reply = listed.value();
        if (reply.nextHeight <= cursor) {
          return pp::Error("The node lists no block from " + std::to_string(cursor) +
                           ", under its signed tip at block " + std::to_string(read.tipHeight));
        }
        const uint64_t end = std::min(top, reply.nextHeight); // the blocks this reply says it read, below the read
        for (const auto &t : reply.transfers) {
          if (t.height >= cursor && t.height < end && seenTo.emplace(t.height, t.index).second) {
            to.push_back(t);
          }
        }
        for (const auto &t : reply.transfersFrom) {
          if (t.height >= cursor && t.height < end && seenFrom.emplace(t.height, t.index).second) {
            from.push_back(t);
          }
        }
        over = top - start > 1 && to.size() + from.size() > kActivityMaxRows; // one block: one reply, see above
        cursor = end;
      }
      if (!over) {
        break;
      }
      page = std::max<uint64_t>((top - start) / 2, 1);
    }
    // Taken only once the whole stretch is listed: a stretch listed in part is listed again. After a stretch under
    // the bound, the next is twice the size again, up to the size asked.
    const size_t rows = to.size() + from.size();
    read.stretchBlocks = rows <= kActivityMaxRows / 2 ? std::min(asked, page * 2) : page;
    page = read.stretchBlocks;
    read.listedFrom = start;
    read.pendingTo = std::move(to);
    read.pendingFrom = std::move(from);
  }
  return {};
}

/** The lowest block a listed transfer waiting for its check is in. */
uint64_t lowestPending(const ActivityRead &read) {
  uint64_t lowest = std::numeric_limits<uint64_t>::max();
  for (const auto &t : read.pendingTo) {
    lowest = std::min(lowest, t.height);
  }
  for (const auto &t : read.pendingFrom) {
    lowest = std::min(lowest, t.height);
  }
  return lowest;
}

/** What a served block carries that its hash does not cover, and that nothing here reads (checkBlocksUnderTip). */
void dropUnhashed(pp::ledger::Ledger::ChainNode &node) {
  node.block.committee.clear();
  node.block.committee.shrink_to_fit();
  node.block.producerSignatures.clear();
  node.block.producerSignatures.shrink_to_fit();
}

/**
 * Up to `budget` of the waiting transfers checked in their blocks under `read`'s tip, lowest first, against the run
 * from the tip's block down to each (the run reaches the lowest already); each joins `read.rows` (newest first). A
 * check reads its whole block, so a step checks a bounded number. Once none waits, records are kept only in the
 * blocks rows are in.
 */
pp::Roe<void> checkPending(ActivityRead &read, size_t budget) {
  // Highest first, so the lowest is at the back of each.
  auto higher = [](const auto &a, const auto &b) {
    return a.height != b.height ? a.height > b.height : a.index > b.index;
  };
  std::sort(read.pendingTo.begin(), read.pendingTo.end(), higher);
  std::sort(read.pendingFrom.begin(), read.pendingFrom.end(), higher);
  auto runLength = [&read](uint64_t height) { return static_cast<size_t>(read.tipHeight - height) + 1; };
  std::vector<pp::ledger::Ledger::ChainNode> run;
  for (size_t done = 0; done < budget && read.waiting(); ++done) {
    const bool to = !read.pendingTo.empty() &&
                    (read.pendingFrom.empty() || read.pendingTo.back().height <= read.pendingFrom.back().height);
    const uint64_t height = to ? read.pendingTo.back().height : read.pendingFrom.back().height;
    // Lowest first: the run from the tip only shortens, so one copy serves the step.
    if (run.empty()) {
      run.assign(read.blocks.begin(), read.blocks.begin() + static_cast<long>(runLength(height)));
    }
    run.resize(runLength(height));
    const int64_t time = run.back().block.timestamp;
    if (to) {
      auto checked = pp::ledger::verify::checkTransfer(*read.trail, read.tip, run, read.pendingTo.back(),
                                                       read.accountId);
      if (!checked) {
        return pp::Error(kAnswerDoesNotCheck, "The node listed a transfer to account " +
                                                  std::to_string(read.accountId) + " that block " +
                                                  std::to_string(height) + " does not show: " +
                                                  checked.error().message);
      }
      const auto &t = checked.value().transfer;
      read.rows.push_back(ActivityRow{t.height, t.index, true, t.type, t.tokenId, t.fromAccountId, t.amount, t.fee,
                                      t.meta, t.finalAt, time, checked.value().final});
      read.pendingTo.pop_back();
    } else {
      auto checked = pp::ledger::verify::checkTransferFrom(*read.trail, read.tip, run, read.pendingFrom.back(),
                                                           read.accountId);
      if (!checked) {
        return pp::Error(kAnswerDoesNotCheck, "The node listed a transfer from account " +
                                                  std::to_string(read.accountId) + " that block " +
                                                  std::to_string(height) + " does not show: " +
                                                  checked.error().message);
      }
      const auto &t = checked.value().transfer;
      read.rows.push_back(ActivityRow{t.height, t.index, false, t.type, t.tokenId, t.toAccountId, t.amount, t.fee,
                                      t.meta, t.finalAt, time, checked.value().final});
      read.pendingFrom.pop_back();
    }
  }
  std::sort(read.rows.begin(), read.rows.end(), newerFirst);
  read.rows.erase(std::unique(read.rows.begin(), read.rows.end(),
                              [](const auto &a, const auto &b) { return a.height == b.height && a.index == b.index; }),
                  read.rows.end());
  if (read.waiting()) {
    return {};
  }
  // Records are needed only in a row's own block: the headers above it are checked without theirs.
  std::vector<bool> keep(read.blocks.size(), false);
  for (const auto &row : read.rows) {
    keep[runLength(row.height) - 1] = true;
  }
  for (size_t i = 0; i < read.blocks.size(); ++i) {
    if (!keep[i]) {
      read.blocks[i].block.records.clear();
      read.blocks[i].block.records.shrink_to_fit();
    }
  }
  return {};
}

} // namespace

pp::Roe<ActivityRead> Verifier::activity(ChainLink &link, uint64_t id, uint64_t pageBlocks) {
  auto signed_ = signedTip(link);
  if (!signed_) {
    return signed_.error();
  }
  auto checked = pageUnderTip(link, signed_.value(), 1, [](const auto &) { return true; });
  if (!checked) {
    return checked.error();
  }
  ActivityRead read;
  read.accountId = id;
  read.pageBlocks = pageBlocks;
  read.tip = signed_.value();
  read.tipHeight = read.tip.height;
  read.listedFrom = read.tipHeight + 1;
  read.trail = std::move(checked.value().trail);
  read.blocks = std::move(checked.value().blocks);
  for (auto &node : read.blocks) {
    dropUnhashed(node);
  }
  if (auto listed = listDown(link, read); !listed) {
    return listed.error();
  }
  return read;
}

pp::Roe<void> Verifier::older(ChainLink &link, ActivityRead &read) {
  if (read.waiting()) {
    return pp::Error("The transfers listed last are still being checked");
  }
  if (!read.trail || read.blocks.empty()) {
    return pp::Error("No signed tip read: read the account's activity first");
  }
  return listDown(link, read);
}

pp::Roe<bool> Verifier::walk(ChainLink &link, ActivityRead &read, uint64_t pageBlocks) {
  if (!read.waiting()) {
    return true;
  }
  if (!read.trail || read.blocks.empty()) {
    return pp::Error("No signed tip read: read the account's activity first");
  }
  const uint64_t lowest = lowestPending(read);
  if (lowest > read.tipHeight) {
    return pp::Error("A transfer listed above the signed tip read");
  }
  const uint64_t bottom = read.blocks.back().block.index;
  if (lowest < bottom) {
    const uint64_t count = std::min(std::max<uint64_t>(pageBlocks, 1), bottom - lowest);
    auto page = linkedPage(link, bottom - 1, read.blocks.back().block.previousHash, count,
                           [](const auto &) { return false; });
    if (!page) {
      return page.error();
    }
    std::set<uint64_t> pending;
    for (const auto &t : read.pendingTo) {
      pending.insert(t.height);
    }
    for (const auto &t : read.pendingFrom) {
      pending.insert(t.height);
    }
    for (auto &node : page.value()) {
      dropUnhashed(node);
      if (!pending.count(node.block.index)) {
        node.block.records.clear(); // checked against its header in linkedPage; no listed transfer is in it
        node.block.records.shrink_to_fit();
      }
      read.blocks.push_back(std::move(node));
    }
    if (read.blocks.back().block.index > lowest) {
      return false; // more pages to walk
    }
  }
  if (auto checked = checkPending(read, kActivityChecksPerStep); !checked) {
    return checked.error();
  }
  return !read.waiting();
}

pp::Roe<bool> recoveryOnChain(const ChainInfo &chain, const pp::ledger::operation::Operation &operation) {
  if (operation.kind != pp::ledger::operation::Kind::Recovery) {
    return pp::Error("Not a recovery");
  }
  auto tx = pp::ledger::utl::binaryUnpack<pp::ledger::Ledger::TxRecovery>(operation.record.data);
  pp::ledger::RecoveryAnnouncement announcement;
  if (!tx || !announcement.ltsFromString(tx.value().meta)) {
    return pp::Error("The recovery does not decode");
  }
  const auto &pending = chain.meta.authority.pendingRecovery.announcement;
  const bool isPending = chain.meta.authority.hasPendingRecovery &&
                         pending.adminPublicKeys == announcement.adminPublicKeys &&
                         pending.adminMinSignatures == announcement.adminMinSignatures;
  const auto &admin = chain.meta.genesis.wallet;
  const bool applied =
      admin.publicKeys == announcement.adminPublicKeys && admin.minSignatures == announcement.adminMinSignatures;
  return isPending || applied;
}

pp::ledger::operation::SignerSet signersOf(const VerifiedAccount &account) {
  pp::ledger::operation::SignerSet signers;
  signers.account = account.id;
  signers.publicKeys = account.wallet.publicKeys;
  signers.minSignatures = account.wallet.minSignatures;
  return signers;
}

pp::Roe<pp::ledger::UserAccount> provenState(ChainLink &link, const VerifiedAccount &account) {
  if (auto fresh = requireFresh(account.tip, std::time(nullptr)); !fresh) {
    return fresh.error();
  }
  if (!account.exists) {
    return pp::Error("Account " + std::to_string(account.id) + " does not exist");
  }
  auto state = link.account(account.id);
  if (!state) {
    return state.error();
  }
  if (pp::ledger::AccountBuffer::attachmentHashOf(state.value().meta) != account.attachmentHash) {
    return pp::Error(kAnswerDoesNotCheck, "The node's copy of the account's attachment is not the proven one");
  }
  pp::ledger::UserAccount out;
  out.wallet = account.wallet;
  out.meta = state.value().meta;
  return out;
}

pp::Roe<pp::ledger::operation::Operation> makeMoveAll(const ChainInfo &chain, const pp::ledger::operation::SignerSet &from,
                                              const pp::ledger::UserAccount &state, uint64_t to, const Making &making) {
  if (!from.account || *from.account == to) {
    return pp::Error("Move it to another account");
  }
  if (auto ok = checkNotFrozen(state); !ok) {
    return ok.error();
  }
  pp::ledger::Ledger::TxDefault probe;
  probe.fromWalletId = *from.account;
  auto least = pp::ledger::minimumFeeFor(chain.meta.config, pp::ledger::Ledger::TypedTx(probe));
  if (!least) {
    return pp::Error("Cannot work out the fee: " + least.error().message);
  }
  const uint64_t fee = least.value();
  std::vector<pp::ledger::operation::Payment> payments;
  for (const auto &[token, amount] : state.wallet.mBalances) {
    if (token != pp::ledger::AccountIds::ID_GENESIS && token != *from.account && amount > 0) {
      payments.push_back({to, static_cast<uint64_t>(amount), token});
    }
  }
  const auto native = state.wallet.mBalances.find(pp::ledger::AccountIds::ID_GENESIS);
  const uint64_t held = native == state.wallet.mBalances.end() || native->second < 0 ? 0 : static_cast<uint64_t>(native->second);
  const uint64_t fees = fee * (payments.size() + 1);
  if (held <= fees) {
    return pp::Error("The account holds " + amountText(held, 0) + ": not enough for " +
                     std::to_string(payments.size() + 1) + " transfers' fees (" + amountText(fees, 0) + ")");
  }
  payments.push_back({to, held - fees, 0});
  pp::ledger::operation::Common common;
  common.networkId = chain.networkId;
  common.genesisHash = chain.genesisHash;
  common.signers = from;
  common.window = pp::ledger::operation::windowFrom(making.now, making.validForSeconds);
  common.notes = making.notes;
  common.createdAt = making.now;
  if (payments.size() == 1) {
    return pp::ledger::operation::transfer(common, to, payments.front().amount, fee);
  }
  return pp::ledger::operation::transfers(common, payments, fee);
}

std::vector<NodeView> checkNodes(const pp::ledger::NetworkCard &card) {
  std::vector<NodeView> views;
  for (const auto &address : card.nodes) {
    NodeView view;
    view.address = address;
    ChainLink link;
    if (auto linked = link.connect(address); !linked) {
      view.error = linked.error().message;
    } else {
      Verifier verifier(card);
      auto tip = verifier.tip(link);
      if (tip) {
        view.state = tip.value().fresh ? NodeState::Verified : NodeState::Behind;
        view.tip = tip.value();
      } else {
        view.state = tip.error().code == kAnswerDoesNotCheck ? NodeState::Failed : NodeState::NoAnswer;
        view.error = tip.error().message;
      }
    }
    views.push_back(std::move(view));
  }
  markBehind(views);
  return views;
}

void markBehind(std::vector<NodeView> &views) {
  uint64_t highest = 0;
  for (const auto &v : views) {
    if (v.tip) {
      highest = std::max(highest, v.tip->height);
    }
  }
  for (auto &v : views) {
    if (v.tip && highest - v.tip->height > kBehindBlocks) {
      v.state = NodeState::Behind;
      v.behindBy = highest - v.tip->height;
    }
  }
}

} // namespace apps::net
