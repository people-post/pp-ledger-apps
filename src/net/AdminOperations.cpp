#include "net/AdminOperations.h"

#include "core/Amounts.h"
#include "core/TokenUnits.h"

#include "ledger/chain/AccountPolicy.h"
#include "ledger/chain/ConfigPolicy.h"
#include "ledger/chain/Domains.h"
#include "ledger/chain/Genesis.h"
#include "ledger/chain/RecordHandler.h"
#include "ledger/client/AccountAttachment.h"
#include "ledger/ledger/AccountIds.h"
#include "ledger/common/Crypto.h"
#include "ledger/common/BinaryPack.hpp"

#include <sodium.h>

#include <algorithm>

namespace apps::net {

namespace op = pp::ledger::operation;

namespace {

ConfigField field(std::string name, std::string title, std::string purpose,
                  uint64_t pp::ledger::BlockChainConfig::*member) {
  return {std::move(name), std::move(title), std::move(purpose), [member](const pp::ledger::BlockChainConfig &c) { return c.*member; },
          [member](pp::ledger::BlockChainConfig &c, uint64_t v) { c.*member = v; }};
}

/** A field holding a native token amount. */
ConfigField amountField(ConfigField f) {
  f.amount = true;
  return f;
}

ConfigField feeCoefficient(size_t index, std::string title, std::string purpose) {
  return {"minFeeCoefficients." + std::to_string(index), std::move(title), std::move(purpose),
          [index](const pp::ledger::BlockChainConfig &c) -> uint64_t {
            return index < c.minFeeCoefficients.size() ? c.minFeeCoefficients[index] : 0;
          },
          [index](pp::ledger::BlockChainConfig &c, uint64_t v) {
            if (c.minFeeCoefficients.size() <= index) {
              c.minFeeCoefficients.resize(index + 1, 0);
            }
            c.minFeeCoefficients[index] = static_cast<uint16_t>(v);
          },
          true,
          UINT16_MAX};
}

/** The admin set in force signs, as account 0. */
op::Common adminCommon(const ChainInfo &chain, const Making &making) {
  op::Common common;
  common.networkId = chain.networkId;
  common.genesisHash = chain.genesisHash;
  common.signers.account = pp::ledger::AccountIds::ID_GENESIS;
  common.signers.publicKeys = chain.meta.genesis.wallet.publicKeys;
  common.signers.minSignatures = chain.meta.genesis.wallet.minSignatures;
  common.window = op::windowFrom(making.now, making.validForSeconds);
  common.notes = making.notes;
  common.createdAt = making.now;
  return common;
}

pp::Roe<void> checkValidity(const ChainInfo &chain, const Making &making) {
  const uint64_t longest = chain.meta.config.maxValidationTimespanSeconds;
  if (making.validForSeconds <= 0 || (longest > 0 && static_cast<uint64_t>(making.validForSeconds) > longest)) {
    return pp::Error("The chain lets an operation wait at most " + std::to_string(longest / 3600) + " hours");
  }
  return {};
}

uint64_t randomId() {
  uint64_t id = 0;
  while (id == 0) {
    randombytes_buf(&id, sizeof(id));
  }
  return id;
}

template <typename Tx> void stamp(Tx &tx, const op::Common &common) {
  tx.idempotentId = randomId();
  tx.validationTsMin = common.window.from;
  tx.validationTsMax = common.window.until;
}

std::string grouped(uint64_t value) { return formatNumber(value); }

/** Native token base units in the token's units. */
std::string native(uint64_t value) { return amountText(value, 0); }

} // namespace

std::string heartbeatWarning(const pp::ledger::BlockChainConfig &config) {
  if (config.heartbeatSlots != 0) {
    return "";
  }
  return "Heartbeat slots 0: the chain then makes no block while idle, so wallets cannot tell an old tip from a "
         "quiet chain, and cannot refuse a node that hides new blocks";
}

const std::vector<ConfigField> &configFields() {
  using C = pp::ledger::BlockChainConfig;
  // Each purpose says what the ledger does with the setting (pp-ledger's BlockChainConfig).
  static const std::vector<ConfigField> fields = {
      field("maxTransactionsPerBlock", "Transactions per block, most",
            "Records one block may hold, renewals included. 0: no limit.", &C::maxTransactionsPerBlock),
      field("maxBlockBytes", "Block bytes, most", "Bytes one block may take, as stored and sent. 0: no limit.",
            &C::maxBlockBytes),
      field("maxValidationTimespanSeconds", "Transaction validity, longest (seconds)",
            "Widest validity window a transaction may ask for.", &C::maxValidationTimespanSeconds),
      amountField(field("maxIssuancePerEpoch", "Mint per epoch, most",
            "Most native tokens the admins may mint to the reserve per epoch, fee included, net of what is sent "
            "back. 0: none.",
            &C::maxIssuancePerEpoch)),
      amountField(field("newAccountFee", "New account fee", "One-time fee for creating an account, on top of the metadata fee.",
            &C::newAccountFee)),
      feeCoefficient(0, "Fee: base",
                     "The metadata fee is base + per KiB × x + per KiB² × x², x = KiB of metadata beyond the free "
                     "bytes, rounded up."),
      feeCoefficient(1, "Fee: per KiB of metadata", "The per-KiB part of the metadata fee."),
      feeCoefficient(2, "Fee: per KiB² of metadata", "The per-KiB² part of the metadata fee."),
      {"freeCustomMetaSize", "Free metadata bytes", "Billable bytes the size fee does not count (the base still applies).",
       [](const C &c) -> uint64_t { return c.freeCustomMetaSize; },
       [](C &c, uint64_t v) { c.freeCustomMetaSize = static_cast<uint32_t>(v); }, false, UINT32_MAX},
      field("maxCustomMetaSize", "Metadata bytes, most", "Most billable bytes one record or account may have; more is refused.",
            &C::maxCustomMetaSize),
      field("heartbeatSlots", "Heartbeat slots",
            "Slots an idle chain waits before a leader seals an empty block. 0: never.", &C::heartbeatSlots),
      amountField(field("minerMinStake", "Miner stake, least", "Native balance a miner needs to register and to be elected.",
            &C::minerMinStake)),
      amountField(field("minerRegistrationFee", "Miner registration fee",
            "Fee a miner pays to register, on top of the metadata fee.", &C::minerRegistrationFee)),
      field("minerDueAfterSlots", "Miner due after (slots)",
            "Slots after its last block a miner is due to produce one. 0: never due.", &C::minerDueAfterSlots),
      field("minerMaxMissedSlots", "Miner missed slots, most",
            "Slots a due miner may lead in a row without a block before it is deregistered. 0: never.",
            &C::minerMaxMissedSlots),
      field("minerReregisterCooldownEpochs", "Miner re-registration wait (epochs)",
            "Epochs a deregistered miner waits before it may register again.", &C::minerReregisterCooldownEpochs),
      {"checkpoint.minBlocks", "Checkpoint, least blocks", "Least blocks between two checkpoints.",
       [](const C &c) -> uint64_t { return c.checkpoint.minBlocks; },
       [](C &c, uint64_t v) { c.checkpoint.minBlocks = v; }},
      {"checkpoint.minAgeSeconds", "Checkpoint, least age (seconds)",
       "Age a checkpoint's block must have; accounts last written before it must renew.",
       [](const C &c) -> uint64_t { return c.checkpoint.minAgeSeconds; },
       [](C &c, uint64_t v) { c.checkpoint.minAgeSeconds = v; }},
  };
  return fields;
}

std::string configValueText(const ConfigField &field, uint64_t value) {
  return field.amount ? amountText(value, 0) : grouped(value);
}

std::string configFieldText(const ConfigField &field, uint64_t value) {
  return field.amount ? unitsText(value, 0) : grouped(value);
}

pp::Roe<uint64_t> parseConfigValue(const ConfigField &field, const std::string &text) {
  auto value = field.amount ? parseAmountOf(text, 0) : parseNumber(text);
  if (value && value.value() > field.most) {
    return pp::Error("At most " + configValueText(field, field.most));
  }
  return value;
}

std::vector<ConfigChange> configChanges(const pp::ledger::BlockChainConfig &before, const pp::ledger::BlockChainConfig &after) {
  std::vector<ConfigChange> changes;
  for (const auto &f : configFields()) {
    if (f.get(before) != f.get(after)) {
      changes.push_back({f.title, configValueText(f, f.get(before)), configValueText(f, f.get(after))});
    }
  }
  return changes;
}

pp::Roe<op::Operation> makeMint(const ChainInfo &chain, uint64_t amount, uint64_t fee, const Making &making) {
  if (auto ok = checkValidity(chain, making); !ok) {
    return ok.error();
  }
  // The cap counts amount and fee; 0 mints nothing until a config update raises it.
  const uint64_t cap = chain.meta.config.maxIssuancePerEpoch;
  if (amount == 0) {
    return pp::Error("Mint an amount above 0");
  }
  if (cap == 0) {
    return pp::Error("The chain mints nothing until a config update raises its mint cap (Config)");
  }
  if (amount > cap || fee > cap - amount) {
    return pp::Error("The chain mints at most " + native(cap) + " per epoch, fee included");
  }
  auto mint = op::mint(adminCommon(chain, making), amount, fee);
  if (!mint) {
    return mint.error();
  }
  auto typed = mint.value().record.decode();
  auto least = typed ? pp::ledger::minimumFeeFor(chain.meta.config, typed.value()) : pp::ledger::chain_tx::Roe<uint64_t>(0);
  if (least && fee < least.value()) {
    return pp::Error("The fee must be at least " + native(least.value()));
  }
  return mint;
}

pp::Roe<op::Operation> makeConfigUpdate(const ChainInfo &chain, const pp::ledger::BlockChainConfig &config,
                                        const std::optional<pp::ledger::Wallet> &admins, const Making &making) {
  if (auto ok = checkValidity(chain, making); !ok) {
    return ok.error();
  }
  const auto &now = chain.meta.config;
  if (chain.meta.hasPending) {
    return pp::Error("A config update is pending already (from epoch " + grouped(chain.meta.pending.activationEpoch) +
                     "): one at a time");
  }
  if (auto frozen = pp::ledger::chain_tx::requireAdminSetNotFrozen(chain.meta.authority, "A config update"); !frozen) {
    return pp::Error(frozen.error().message);
  }
  if (config.networkId != now.networkId || config.genesisTime != now.genesisTime ||
      config.slotDuration != now.slotDuration || config.slotsPerEpoch != now.slotsPerEpoch) {
    return pp::Error("The network, genesis time and slot timing are fixed at genesis");
  }
  if (auto liveness = pp::ledger::chain_tx::validateLivenessSettings(config); !liveness) {
    return pp::Error(liveness.error().message);
  }
  if (auto limits = pp::ledger::chain_tx::validateBlockLimits(config); !limits) {
    return pp::Error(limits.error().message);
  }
  pp::ledger::GenesisAccountMeta next = chain.meta;
  next.config = config;
  next.hasPending = false;
  next.pending = {};
  if (admins) {
    next.genesis.wallet.publicKeys = admins->publicKeys;
    next.genesis.wallet.minSignatures = admins->minSignatures;
    if (auto shape = pp::ledger::chain_tx::validateGenesisWalletShape(next.genesis.wallet); !shape) {
      return pp::Error("The admin set: " + shape.error().message);
    }
  }
  const bool adminsChange = next.genesis.wallet.publicKeys != chain.meta.genesis.wallet.publicKeys ||
                            next.genesis.wallet.minSignatures != chain.meta.genesis.wallet.minSignatures;
  if (configChanges(now, config).empty() && !adminsChange) {
    return pp::Error("Nothing changes");
  }
  const op::Common common = adminCommon(chain, making);
  pp::ledger::Ledger::TxConfig tx;
  tx.fee = 0;
  tx.meta = next.ltsToString();
  stamp(tx, common);
  pp::ledger::Ledger::Record record;
  record.type = pp::ledger::Ledger::T_CONFIG;
  record.data = pp::ledger::utl::binaryPack(tx);
  return op::wrap(common, record);
}

namespace {

/** The next generation's certificate for `publicKey`, no cutover, as the ledger checks one (validateNextBeaconCertificate). */
pp::Roe<pp::ledger::BeaconCertificate> nextBeaconCertificate(const ChainInfo &chain, const std::string &publicKey,
                                                            const std::vector<std::string> &dialHints) {
  const auto &authority = chain.meta.authority;
  if (auto frozen = pp::ledger::chain_tx::requireAdminSetNotFrozen(authority, "A beacon certificate"); !frozen) {
    return pp::Error(frozen.error().message);
  }
  pp::ledger::BeaconCertificate cert;
  cert.networkId = chain.networkId;
  cert.generation = authority.beacon.generation + 1;
  cert.publicKey = publicKey;
  cert.cutoverHeight = pp::ledger::BeaconCertificate::kNoCutover;
  cert.dialHints = dialHints;
  if (auto hints = pp::ledger::chain_tx::validateCertificateHints(cert); !hints) {
    return pp::Error(hints.error().message);
  }
  if (auto valid = pp::ledger::chain_tx::validateNextBeaconCertificate(cert, authority, chain.meta.genesis.wallet,
                                                                chain.networkId, std::nullopt);
      !valid) {
    return pp::Error(valid.error().message);
  }
  return cert;
}

} // namespace

pp::Roe<void> checkBeaconKey(const ChainInfo &chain, const std::string &publicKey) {
  auto cert = nextBeaconCertificate(chain, publicKey, {});
  if (!cert) {
    return cert.error();
  }
  return {};
}

pp::Roe<op::Operation> makeBeaconCertificate(const ChainInfo &chain, const std::string &publicKey,
                                             const std::vector<std::string> &dialHints, const Making &making) {
  if (auto ok = checkValidity(chain, making); !ok) {
    return ok.error();
  }
  auto cert = nextBeaconCertificate(chain, publicKey, dialHints);
  if (!cert) {
    return cert.error();
  }
  const op::Common common = adminCommon(chain, making);
  pp::ledger::Ledger::TxBeaconCert tx;
  tx.fee = 0;
  tx.meta = cert.value().ltsToString();
  stamp(tx, common);
  pp::ledger::Ledger::Record record;
  record.type = pp::ledger::Ledger::T_BEACON_CERT;
  record.data = pp::ledger::utl::binaryPack(tx);
  return op::wrap(common, record);
}

bool isIssuedId(uint64_t id) {
  return id >= pp::ledger::AccountIds::ID_FIRST_ISSUED && id < pp::ledger::AccountIds::ID_FIRST_USER;
}

pp::ledger::UserAccount ownerAccount(const std::vector<std::string> &keys, uint32_t minSignatures, uint64_t amount,
                             const std::string &domain) {
  pp::ledger::UserAccount account;
  account.wallet.domain = domain;
  account.wallet.publicKeys = keys;
  account.wallet.minSignatures = static_cast<uint8_t>(minSignatures);
  account.wallet.keyType = pp::ledger::Crypto::TK_ML_DSA_65;
  account.wallet.mBalances[pp::ledger::AccountIds::ID_GENESIS] = static_cast<int64_t>(amount);
  account.meta = pp::ledger::AccountAttachment::emptySerialized();
  return account;
}

pp::Roe<uint64_t> newAccountFee(const ChainInfo &chain, const std::vector<std::string> &keys, uint32_t minSignatures,
                                const std::string &domain) {
  pp::ledger::Ledger::TxNewUser probe;
  probe.fromWalletId = pp::ledger::AccountIds::ID_REGISTRAR;
  probe.meta = ownerAccount(keys, minSignatures, 0, domain).ltsToString();
  // The metadata fee and the config's flat newAccountFee (pp-ledger's rule).
  auto fee = pp::ledger::minimumFeeFor(chain.meta.config, pp::ledger::Ledger::TypedTx(probe));
  if (!fee) {
    return pp::Error(fee.error().message);
  }
  return fee.value();
}

pp::Roe<op::Operation> makeIssuedAccount(const ChainInfo &chain, const op::SignerSet &registrar, uint64_t id,
                                         const std::vector<std::string> &keys, uint32_t minSignatures,
                                         uint64_t amount, uint64_t fee, const Making &making,
                                         const std::string &domain) {
  if (auto ok = checkValidity(chain, making); !ok) {
    return ok.error();
  }
  if (!isIssuedId(id)) {
    return pp::Error("Issued account numbers run from " + grouped(pp::ledger::AccountIds::ID_FIRST_ISSUED) + " to " +
                     grouped(pp::ledger::AccountIds::ID_FIRST_USER - 1));
  }
  if (keys.empty()) {
    return pp::Error("Add the owner's key");
  }
  for (const auto &k : keys) {
    if (k.size() != pp::ledger::utl::kMlDsaPublicKeyBytes) {
      return pp::Error("An owner key is not an ML-DSA-65 public key");
    }
    if (std::count(keys.begin(), keys.end(), k) > 1) {
      return pp::Error("The same key is listed twice");
    }
  }
  if (minSignatures == 0 || minSignatures > keys.size() || minSignatures > 255) {
    return pp::Error("Signatures needed: between 1 and the owner's keys");
  }
  if (registrar.account != pp::ledger::AccountIds::ID_REGISTRAR) {
    return pp::Error("Issued accounts are created by the registrar");
  }
  if (!domain.empty()) {
    if (auto valid = pp::ledger::chain_domain::validateFor(domain, id); !valid) {
      return pp::Error(valid.error().message);
    }
  }
  auto least = newAccountFee(chain, keys, minSignatures, domain);
  if (!least) {
    return least.error();
  }
  if (fee < least.value()) {
    return pp::Error("The fee must be at least " + native(least.value()));
  }
  op::Common common;
  common.networkId = chain.networkId;
  common.genesisHash = chain.genesisHash;
  common.signers = registrar;
  common.window = op::windowFrom(making.now, making.validForSeconds);
  common.notes = making.notes;
  common.createdAt = making.now;
  return op::newAccount(common, id, ownerAccount(keys, minSignatures, amount, domain), amount, fee);
}

pp::Roe<op::Operation> makeDomainAssignment(const ChainInfo &chain, const op::SignerSet &registrar, uint64_t id,
                                            const pp::ledger::UserAccount &state, const std::string &domain,
                                            const Making &making) {
  if (auto ok = checkValidity(chain, making); !ok) {
    return ok.error();
  }
  if (registrar.account != pp::ledger::AccountIds::ID_REGISTRAR) {
    return pp::Error("The registrar gives domains");
  }
  if (!isIssuedId(id)) {
    return pp::Error("Only issued accounts get a domain from the registrar");
  }
  if (!state.wallet.domain.empty()) {
    return pp::Error("Account " + grouped(id) + " has its domain already: " + state.wallet.domain);
  }
  if (auto valid = pp::ledger::chain_domain::validateFor(domain, id); !valid) {
    return pp::Error(valid.error().message);
  }
  op::Common common;
  common.networkId = chain.networkId;
  common.genesisHash = chain.genesisHash;
  common.signers = registrar;
  common.window = op::windowFrom(making.now, making.validForSeconds);
  common.notes = making.notes;
  common.createdAt = making.now;
  auto probe = op::assignDomain(common, id, domain, 0);
  if (!probe) {
    return probe;
  }
  auto typed = probe.value().record.decode();
  if (!typed) {
    return pp::Error("The assignment does not decode: " + typed.error().message);
  }
  auto least = pp::ledger::minimumFeeFor(chain.meta.config, typed.value());
  if (!least) {
    return pp::Error("Cannot work out the fee: " + least.error().message);
  }
  return op::assignDomain(common, id, domain, least.value());
}

pp::Roe<op::Operation> makeRecovery(const ChainInfo &chain, const std::vector<std::string> &adminKeys,
                                    uint32_t minSignatures, const Making &making) {
  if (auto ok = checkValidity(chain, making); !ok) {
    return ok.error();
  }
  if (minSignatures > 255) {
    return pp::Error("At most 255 signatures");
  }
  pp::ledger::RecoveryAnnouncement announcement;
  announcement.networkId = chain.networkId;
  announcement.adminPublicKeys = adminKeys;
  announcement.adminMinSignatures = static_cast<uint8_t>(minSignatures);
  const auto &authority = chain.meta.authority;
  if (auto valid = pp::ledger::chain_tx::validateRecoveryAnnouncement(announcement, authority, chain.networkId); !valid) {
    return pp::Error(valid.error().message);
  }
  op::Common common;
  common.networkId = chain.networkId;
  common.genesisHash = chain.genesisHash;
  common.signers.publicKeys = authority.recovery.publicKeys; // the recovery set signs: no account
  common.signers.minSignatures = authority.recovery.minSignatures;
  common.window = op::windowFrom(making.now, making.validForSeconds);
  common.notes = making.notes;
  common.createdAt = making.now;
  pp::ledger::Ledger::TxRecovery tx;
  tx.fee = 0;
  tx.meta = announcement.ltsToString();
  stamp(tx, common);
  pp::ledger::Ledger::Record record;
  record.type = pp::ledger::Ledger::T_RECOVERY;
  record.data = pp::ledger::utl::binaryPack(tx);
  return op::wrap(common, record);
}

const std::vector<ConfigField> &genesisFields() {
  using C = pp::ledger::BlockChainConfig;
  static const std::vector<ConfigField> fields = [] {
    std::vector<ConfigField> all = {
        field("slotDuration", "Slot (seconds)", "Seconds per slot, fixed for the chain's life.", &C::slotDuration),
        field("slotsPerEpoch", "Slots per epoch", "Slots in an epoch, fixed for the chain's life.",
              &C::slotsPerEpoch)};
    for (const auto &f : configFields()) {
      all.push_back(f);
    }
    return all;
  }();
  return fields;
}

pp::Roe<op::Operation> makeGenesisPlan(const GenesisForm &form, const std::string &notes, int64_t now) {
  if (form.config.networkId.empty()) {
    return pp::Error("Name the network");
  }
  if (form.config.genesisTime <= 0) {
    return pp::Error("Set when the network starts");
  }
  if (form.beaconKey.size() != pp::ledger::utl::kMlDsaPublicKeyBytes) {
    return pp::Error("Choose the beacon's key (its operator's key card)");
  }
  if (auto liveness = pp::ledger::chain_tx::validateLivenessSettings(form.config); !liveness) {
    return pp::Error(liveness.error().message);
  }
  if (auto limits = pp::ledger::chain_tx::validateBlockLimits(form.config); !limits) {
    return pp::Error(limits.error().message);
  }
  auto keys = [](const PlanKeys &k) {
    return pp::ledger::chain_genesis::AccountKeys{k.publicKeys, static_cast<uint8_t>(std::min<uint32_t>(k.minSignatures, 255))};
  };
  pp::ledger::chain_genesis::Plan plan;
  plan.config = form.config;
  plan.keys.genesis = keys(form.admin);
  plan.keys.reserve = keys(form.reserve);
  plan.keys.registrar = keys(form.registrar);
  plan.keys.fee = keys(form.fee);
  plan.keys.recycle = keys(form.recycle);
  plan.names = form.names;
  for (const auto *k : {&form.admin, &form.reserve, &form.registrar, &form.fee, &form.recycle, &form.recovery}) {
    if (k->publicKeys.empty() || k->minSignatures == 0 || k->minSignatures > k->publicKeys.size()) {
      return pp::Error("Every account and the recovery set need keys, and between 1 and that many to sign");
    }
  }
  uint64_t id = pp::ledger::AccountIds::ID_FIRST_ISSUED;
  for (const auto &[publicKey, stake] : form.miners) {
    plan.miners.push_back({id++, {publicKey}, 1, stake});
  }
  plan.authority.recovery.publicKeys = form.recovery.publicKeys;
  plan.authority.recovery.minSignatures = static_cast<uint8_t>(std::min<uint32_t>(form.recovery.minSignatures, 255));
  plan.authority.recovery.delayEpochs = form.recoveryDelayEpochs;
  plan.authority.beacon.generation = 1;
  plan.authority.beacon.publicKey = form.beaconKey;
  plan.authority.beacon.cutoverHeight = 0;
  auto records = pp::ledger::chain_genesis::records(plan);
  if (!records) {
    return pp::Error(records.error().message);
  }
  return op::genesis(records.value(), notes, now);
}

} // namespace apps::net
