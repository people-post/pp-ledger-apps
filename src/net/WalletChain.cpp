#include "net/WalletChain.h"

#include "net/TokenOperations.h"
#include "ledger/chain/AccountBuffer.h"
#include "ledger/chain/ClientVerify.h"
#include "ledger/chain/Domains.h"
#include "ledger/chain/RecordHandler.h"
#include "ledger/ledger/AccountIds.h"
#include "ledger/common/BinaryPack.hpp"

#include <algorithm>
#include <cctype>
#include <ctime>
#include <string>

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

std::string provenWhere(uint64_t provenAtBlock, const VerifiedTip &tip) {
  const std::string at = "at block " + pp::ledger::operation::groupDigits(provenAtBlock);
  if (provenAtBlock >= tip.height) {
    return at + ", the tip";
  }
  const uint64_t under = tip.height - provenAtBlock;
  return at + ", " + std::to_string(under) + (under == 1 ? " block" : " blocks") + " under the tip " +
         pp::ledger::operation::groupDigits(tip.height);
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

namespace {

/** Drop from `waiting` every record `blocks` hold (type and data). */
void dropFound(std::vector<pp::ledger::Ledger::Record> &waiting, const std::vector<pp::ledger::Ledger::ChainNode> &blocks) {
  for (const auto &node : blocks) {
    std::erase_if(waiting, [&node](const pp::ledger::Ledger::Record &want) {
      return std::any_of(node.block.records.begin(), node.block.records.end(),
                         [&want](const pp::ledger::Ledger::Record &r) { return r.type == want.type && r.data == want.data; });
    });
  }
}

} // namespace

pp::Roe<InclusionWatch> Verifier::watch(ChainLink &link, const pp::ledger::operation::Operation &operation) {
  if (operation.kind == pp::ledger::operation::Kind::Recovery) {
    return pp::Error("A recovery is found on the chain itself (its pending or applied admin set), not in a payer's "
                     "blocks");
  }
  auto summary = pp::ledger::operation::summarize(operation);
  if (!summary) {
    return pp::Error("The operation does not read: " + summary.error().message);
  }
  InclusionWatch out;
  out.waiting.push_back(operation.record);
  for (const auto &more : operation.moreRecords) {
    out.waiting.push_back(more); // matched on type and data: its signatures are not compared
  }
  out.validUntil = summary.value().validUntil;
  const int64_t opens = summary.value().validFrom;
  auto signed_ = signedTip(link);
  if (!signed_) {
    return signed_.error();
  }
  const pp::ledger::Client::SignedTip &tip = signed_.value();
  // Down from the tip to the last block made before the window opened: no record can be under it.
  std::vector<pp::ledger::Ledger::ChainNode> blocks;
  for (uint64_t id = tip.height + 1; id-- > 0;) {
    if (blocks.size() >= kInclusionMaxBlocks) {
      return pp::Error("The operation's window opened more than " + std::to_string(kInclusionMaxBlocks) +
                       " blocks back: whether it is in a block cannot be checked from here");
    }
    auto block = link.block(id);
    if (!block) {
      return block.error();
    }
    const bool beforeWindow = block.value().block.timestamp < opens;
    blocks.push_back(std::move(block.value()));
    if (beforeWindow || opens == 0) {
      break;
    }
  }
  auto checked = checkUnder(link, tip, std::move(blocks));
  if (!checked) {
    return checked.error();
  }
  dropFound(out.waiting, checked.value().blocks);
  out.checkedTo = tip.height;
  out.checkedHash = checked.value().blocks.front().hash;
  out.checkedTime = checked.value().blocks.front().block.timestamp;
  return out;
}

pp::Roe<bool> Verifier::advance(ChainLink &link, InclusionWatch &watch) {
  if (watch.found()) {
    return true;
  }
  auto signed_ = signedTip(link);
  if (!signed_) {
    return signed_.error();
  }
  const pp::ledger::Client::SignedTip &tip = signed_.value();
  if (tip.height <= watch.checkedTo) {
    return false; // nothing new under a signature yet
  }
  if (tip.height - watch.checkedTo > kInclusionMaxBlocks) {
    return pp::Error("The chain moved " + std::to_string(tip.height - watch.checkedTo) +
                     " blocks since the last check: more than one read checks. Whether it is in a block cannot be "
                     "checked from here");
  }
  // Down to the block checked last, included: the new ones must link to it, so no range is skipped.
  std::vector<pp::ledger::Ledger::ChainNode> blocks;
  for (uint64_t id = tip.height + 1; id-- > watch.checkedTo;) {
    auto block = link.block(id);
    if (!block) {
      return block.error();
    }
    blocks.push_back(std::move(block.value()));
  }
  if (blocks.back().hash != watch.checkedHash) {
    return pp::Error(kAnswerDoesNotCheck, "Block " + std::to_string(watch.checkedTo) +
                                              " is not the one checked before: the node serves another chain");
  }
  auto checked = checkUnder(link, tip, std::move(blocks));
  if (!checked) {
    return checked.error();
  }
  dropFound(watch.waiting, checked.value().blocks);
  watch.checkedTo = tip.height;
  watch.checkedHash = checked.value().blocks.front().hash;
  watch.checkedTime = checked.value().blocks.front().block.timestamp;
  return watch.found();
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
    return pp::Error("The account holds " + pp::ledger::operation::groupDigits(held) + " of the native token: not enough for " +
                     std::to_string(payments.size() + 1) + " transfers' fees (" + pp::ledger::operation::groupDigits(fees) + ")");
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
