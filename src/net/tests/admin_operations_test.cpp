// The admin set's operations, built against a chain state and checked by pp-ledger's rules.
#include "net/AdminOperations.h"
#include "core/UnitNames.h"

#include "ledger/chain/Genesis.h"

#include "ledger/ledger/AccountIds.h"
#include "ledger/common/BinaryPack.hpp"
#include "ledger/common/Utilities.h"

#include <set>
#include <gtest/gtest.h>

using namespace apps::net;
namespace op = pp::ledger::operation;

// The units' names, from the one place that holds them (UnitNames.h): a new name changes no test here.
const std::string kPPTokens = apps::unitNamed(apps::kNativeUnit, false);

namespace {

std::string key() { return pp::ledger::utl::mlDsaGenerate().value().publicKey; }

/** A chain as a node would show it: 2 of 3 admins, a recovery set, beacon generation 1. */
ChainInfo chain() {
  ChainInfo info;
  info.networkId = "test-net";
  info.genesisHash = std::string(32, '\x01');
  auto &c = info.meta.config;
  c.networkId = "test-net";
  c.genesisTime = 1'700'000'000;
  c.slotDuration = 7;
  c.slotsPerEpoch = 1800;
  c.maxTransactionsPerBlock = 4096;
  c.maxBlockBytes = 4u << 20;
  c.maxCustomMetaSize = 4096;
  c.minFeeCoefficients = {1, 1, 0};
  c.maxValidationTimespanSeconds = 86400;
  c.maxIssuancePerEpoch = 1'000'000;
  c.heartbeatSlots = 100;
  info.meta.genesis.wallet.publicKeys = {key(), key(), key()};
  info.meta.genesis.wallet.minSignatures = 2;
  info.meta.genesis.wallet.keyType = 1;
  info.meta.authority.recovery.publicKeys = {key(), key(), key()};
  info.meta.authority.recovery.minSignatures = 2;
  info.meta.authority.recovery.delayEpochs = 10;
  info.meta.authority.beacon.networkId = "test-net";
  info.meta.authority.beacon.generation = 1;
  info.meta.authority.beacon.publicKey = key();
  info.meta.authority.beacon.cutoverHeight = 0;
  return info;
}

Making making() { return {1'800'000'000, 86400, "as agreed"}; }

} // namespace

TEST(AdminOperationsTest, AMintGoesToTheReserveWithinTheCap) {
  const ChainInfo info = chain();
  EXPECT_FALSE(makeMint(info, 0, 1, making()));
  EXPECT_FALSE(makeMint(info, 1'000'001, 1, making())); // above the cap per epoch
  EXPECT_FALSE(makeMint(info, 1'000'000, 1, making())); // the fee counts too
  ChainInfo none = info;
  none.meta.config.maxIssuancePerEpoch = 0;
  EXPECT_FALSE(makeMint(none, 1000, 1, making())); // 0 mints nothing
  EXPECT_FALSE(makeMint(info, 1000, 0, making()));       // below the least fee
  Making tooLong = making();
  tooLong.validForSeconds = 2 * 86400;
  EXPECT_FALSE(makeMint(info, 1000, 1, tooLong));
  auto mint = makeMint(info, 999'999, 1, making());
  ASSERT_TRUE(mint) << mint.error().message;
  EXPECT_EQ(mint.value().kind, op::Kind::Mint);
  EXPECT_EQ(mint.value().signers.account, pp::ledger::AccountIds::ID_GENESIS);
  EXPECT_EQ(mint.value().signers.publicKeys, info.meta.genesis.wallet.publicKeys);
  EXPECT_EQ(mint.value().genesisHash, info.genesisHash);
}

TEST(AdminOperationsTest, AConfigUpdateChangesSettingsTheChainAllows) {
  const ChainInfo info = chain();
  pp::ledger::BlockChainConfig next = info.meta.config;
  EXPECT_FALSE(makeConfigUpdate(info, next, std::nullopt, making())); // nothing changes

  next.slotDuration = 5;
  EXPECT_FALSE(makeConfigUpdate(info, next, std::nullopt, making())); // fixed at genesis
  next = info.meta.config;
  next.maxBlockBytes = 8u << 20;
  EXPECT_FALSE(makeConfigUpdate(info, next, std::nullopt, making())); // above what a message carries

  next = info.meta.config;
  next.maxIssuancePerEpoch = 2'000'000;
  next.minFeeCoefficients = {2, 1, 0};
  auto update = makeConfigUpdate(info, next, std::nullopt, making());
  ASSERT_TRUE(update) << update.error().message;
  EXPECT_EQ(update.value().kind, op::Kind::ConfigUpdate);
  const auto changes = configChanges(info.meta.config, next);
  ASSERT_EQ(changes.size(), 2u);
  EXPECT_EQ(changes[0].title, "Mint per epoch, most");
  EXPECT_EQ(changes[0].before, "1 " + apps::unitNamed(apps::kNativeUnit, true)) << "a native amount, in its units";
  EXPECT_EQ(changes[0].after, "2 " + kPPTokens);
  EXPECT_EQ(changes[1].title, "Fee: base");
  EXPECT_EQ(changes[1].after, "0.000002 " + kPPTokens);
  // The record carries the whole next meta: the authority unchanged, nothing pending.
  auto tx = pp::ledger::utl::binaryUnpack<pp::ledger::Ledger::TxConfig>(update.value().record.data).value();
  pp::ledger::GenesisAccountMeta carried;
  ASSERT_TRUE(carried.ltsFromString(tx.meta));
  EXPECT_EQ(carried.config.maxIssuancePerEpoch, 2'000'000u);
  EXPECT_EQ(carried.authority, info.meta.authority);
  EXPECT_FALSE(carried.hasPending);
  EXPECT_EQ(tx.fee, 0u);
  EXPECT_TRUE(op::summarize(update.value()));

  ChainInfo pending = info;
  pending.meta.hasPending = true;
  pending.meta.pending.activationEpoch = 7;
  EXPECT_FALSE(makeConfigUpdate(pending, next, std::nullopt, making())); // one at a time
}

TEST(AdminOperationsTest, EverySettingAnUpdateMayChangeSaysWhatItIsFor) {
  std::set<std::string> names;
  for (const auto &field : configFields()) {
    EXPECT_FALSE(field.purpose.empty()) << field.name;
    EXPECT_TRUE(names.insert(field.name).second) << field.name << " is listed twice";
  }
  EXPECT_FALSE(names.empty());
}

TEST(AdminOperationsTest, AnAmountSettingReadsInTheNativeTokensUnitsAndAnyOtherAsANumber) {
  auto named = [](const std::string &name) {
    for (const auto &field : configFields()) {
      if (field.name == name) {
        return field;
      }
    }
    ADD_FAILURE() << name;
    return ConfigField{};
  };
  const std::set<std::string> amounts = {"maxIssuancePerEpoch", "newAccountFee", "minFeeCoefficients.0",
                                         "minFeeCoefficients.1", "minFeeCoefficients.2", "minerMinStake",
                                         "minerRegistrationFee"};
  for (const auto &field : configFields()) {
    EXPECT_EQ(field.amount, amounts.count(field.name) == 1) << field.name;
  }
  const ConfigField fee = named("newAccountFee");
  EXPECT_EQ(configValueText(fee, 1'500'000), "1.5 " + kPPTokens) << "as people read it";
  EXPECT_EQ(configFieldText(fee, 1'500'000), "1.5") << "as a field holds it";
  EXPECT_EQ(parseConfigValue(fee, configFieldText(fee, 1'500'000)).value(), 1'500'000u) << "which reads back";
  EXPECT_FALSE(parseConfigValue(fee, "1.0000001")) << "more decimals than the token has";
  const ConfigField bytes = named("maxBlockBytes");
  EXPECT_EQ(configValueText(bytes, 1'500'000), "1,500,000");
  EXPECT_EQ(configFieldText(bytes, 1'500'000), "1,500,000");
  EXPECT_EQ(parseConfigValue(bytes, "1,500,000").value(), 1'500'000u);
  EXPECT_FALSE(parseConfigValue(bytes, "1.5"));
  // A coefficient holds 16 bits: more is refused, never cut.
  const ConfigField base = named("minFeeCoefficients.0");
  EXPECT_EQ(parseConfigValue(base, "0.065535").value(), 65'535u);
  auto over = parseConfigValue(base, "0.065536");
  ASSERT_FALSE(over);
  EXPECT_EQ(over.error().message, "At most 0.065535 " + kPPTokens);
  EXPECT_FALSE(parseConfigValue(named("freeCustomMetaSize"), "4,294,967,296"));
}

TEST(AdminOperationsTest, RotatingTheAdminSetKeepsItsShape) {
  const ChainInfo info = chain();
  pp::ledger::Wallet two;
  two.publicKeys = {key(), key()};
  two.minSignatures = 2;
  EXPECT_FALSE(makeConfigUpdate(info, info.meta.config, two, making())); // at least 3 keys
  pp::ledger::Wallet fresh;
  fresh.publicKeys = {key(), key(), key(), key()};
  fresh.minSignatures = 3;
  auto rotation = makeConfigUpdate(info, info.meta.config, fresh, making());
  ASSERT_TRUE(rotation) << rotation.error().message;
  // Signed by the admin set in force; carries the next one.
  EXPECT_EQ(rotation.value().signers.publicKeys, info.meta.genesis.wallet.publicKeys);
  auto tx = pp::ledger::utl::binaryUnpack<pp::ledger::Ledger::TxConfig>(rotation.value().record.data).value();
  pp::ledger::GenesisAccountMeta carried;
  ASSERT_TRUE(carried.ltsFromString(tx.meta));
  EXPECT_EQ(carried.genesis.wallet.publicKeys, fresh.publicKeys);
  EXPECT_EQ(carried.genesis.wallet.minSignatures, 3u);
}

TEST(AdminOperationsTest, ABeaconKeyMayNotBeTheBeaconAnAdminOrARecoveryKey) {
  const auto info = chain();
  const auto &authority = info.meta.authority;
  EXPECT_TRUE(checkBeaconKey(info, key()));
  EXPECT_FALSE(checkBeaconKey(info, authority.beacon.publicKey));
  EXPECT_FALSE(checkBeaconKey(info, info.meta.genesis.wallet.publicKeys[1]));
  EXPECT_FALSE(checkBeaconKey(info, authority.recovery.publicKeys[2]));
}

TEST(AdminOperationsTest, TheNextBeaconCertificateIsTheNextGeneration) {
  const ChainInfo info = chain();
  // An admin key cannot be the beacon's.
  EXPECT_FALSE(makeBeaconCertificate(info, info.meta.genesis.wallet.publicKeys[0], {}, making()));
  const std::string beacon = key();
  auto cert = makeBeaconCertificate(info, beacon, {"/dns4/beacon.example/udp/8517"}, making());
  ASSERT_TRUE(cert) << cert.error().message;
  EXPECT_EQ(cert.value().kind, op::Kind::BeaconCertificate);
  auto tx = pp::ledger::utl::binaryUnpack<pp::ledger::Ledger::TxBeaconCert>(cert.value().record.data).value();
  pp::ledger::BeaconCertificate carried;
  ASSERT_TRUE(carried.ltsFromString(tx.meta));
  EXPECT_EQ(carried.generation, 2u);
  EXPECT_EQ(carried.publicKey, beacon);
  EXPECT_FALSE(carried.hasCutover());

  ChainInfo frozen = info;
  frozen.meta.authority.hasPendingRecovery = true;
  frozen.meta.authority.pendingRecovery.applyEpoch = 99;
  EXPECT_FALSE(makeBeaconCertificate(frozen, beacon, {}, making())); // a recovery pending
}

TEST(AdminOperationsTest, TheRegistrarCreatesIssuedAccountsAndPaysTheNewAccountFee) {
  ChainInfo info = chain();
  info.meta.config.newAccountFee = 50;
  op::SignerSet registrar;
  registrar.account = pp::ledger::AccountIds::ID_REGISTRAR;
  registrar.publicKeys = {key(), key()};
  registrar.minSignatures = 2;
  const std::vector<std::string> owner = {key()};
  const uint64_t id = pp::ledger::AccountIds::ID_FIRST_ISSUED + 7;
  auto least = newAccountFee(info, owner, 1);
  ASSERT_TRUE(least) << least.error().message;
  EXPECT_GE(least.value(), 51u); // base fee 1 + flat 50

  EXPECT_FALSE(makeIssuedAccount(info, registrar, pp::ledger::AccountIds::ID_FIRST_USER, owner, 1, 100, least.value(), making()));
  EXPECT_FALSE(makeIssuedAccount(info, registrar, 4, owner, 1, 100, least.value(), making()));
  EXPECT_FALSE(makeIssuedAccount(info, registrar, id, {}, 1, 100, least.value(), making()));
  EXPECT_FALSE(makeIssuedAccount(info, registrar, id, owner, 2, 100, least.value(), making()));
  EXPECT_FALSE(makeIssuedAccount(info, registrar, id, owner, 1, 100, least.value() - 1, making()));
  auto created = makeIssuedAccount(info, registrar, id, owner, 1, 100, least.value(), making());
  ASSERT_TRUE(created) << created.error().message;
  EXPECT_EQ(created.value().kind, op::Kind::NewAccount);
  EXPECT_EQ(created.value().signers, registrar);
  auto tx = pp::ledger::utl::binaryUnpack<pp::ledger::Ledger::TxNewUser>(created.value().record.data).value();
  EXPECT_EQ(tx.fromWalletId, pp::ledger::AccountIds::ID_REGISTRAR);
  EXPECT_EQ(tx.toWalletId, id);
  EXPECT_EQ(tx.amount, 100u);
}

TEST(AdminOperationsTest, TheRegistrarGivesIssuedAccountsTheirDomains) {
  ChainInfo info = chain();
  op::SignerSet registrar;
  registrar.account = pp::ledger::AccountIds::ID_REGISTRAR;
  registrar.publicKeys = {key(), key()};
  registrar.minSignatures = 2;
  const std::vector<std::string> owner = {key()};
  const uint64_t id = pp::ledger::AccountIds::ID_FIRST_ISSUED + 7;
  auto least = newAccountFee(info, owner, 1, "ACME");
  ASSERT_TRUE(least) << least.error().message;
  EXPECT_FALSE(makeIssuedAccount(info, registrar, id, owner, 1, 100, least.value(), making(), "ABC")); // 1-3: system
  EXPECT_FALSE(makeIssuedAccount(info, registrar, id, owner, 1, 100, least.value(), making(), "acme"));
  auto created = makeIssuedAccount(info, registrar, id, owner, 1, 100, least.value(), making(), "ACME");
  ASSERT_TRUE(created) << created.error().message;
  pp::ledger::UserAccount account;
  ASSERT_TRUE(account.ltsFromString(pp::ledger::utl::binaryUnpack<pp::ledger::Ledger::TxNewUser>(created.value().record.data).value().meta));
  EXPECT_EQ(account.wallet.domain, "ACME");

  // Given later, to an issued account with none.
  pp::ledger::UserAccount plain;
  plain.wallet.publicKeys = owner;
  plain.wallet.minSignatures = 1;
  auto assigned = makeDomainAssignment(info, registrar, id, plain, "SHOPCO", making());
  ASSERT_TRUE(assigned) << assigned.error().message;
  EXPECT_EQ(assigned.value().kind, op::Kind::DomainAssign);
  EXPECT_EQ(assigned.value().signers, registrar);
  auto tx = pp::ledger::utl::binaryUnpack<pp::ledger::Ledger::TxDomainAssign>(assigned.value().record.data).value();
  EXPECT_EQ(tx.domain, "SHOPCO");
  EXPECT_GT(tx.fee, 0u);
  EXPECT_FALSE(makeDomainAssignment(info, registrar, id, account, "SHOPCO", making())); // it has one
  EXPECT_FALSE(makeDomainAssignment(info, registrar, pp::ledger::AccountIds::ID_FIRST_USER, plain, "SHOPCO", making()));
  op::SignerSet other = registrar;
  other.account = pp::ledger::AccountIds::ID_RESERVE;
  EXPECT_FALSE(makeDomainAssignment(info, other, id, plain, "SHOPCO", making()));
}

TEST(AdminOperationsTest, TheRecoverySetNamesANewAdminSet) {
  const ChainInfo info = chain();
  const std::vector<std::string> fresh = {key(), key(), key()};
  EXPECT_FALSE(makeRecovery(info, {key(), key()}, 2, making()));                       // at least 3 keys
  EXPECT_FALSE(makeRecovery(info, {info.meta.authority.recovery.publicKeys[0], key(), key()}, 2, making())); // no recovery key
  auto recovery = makeRecovery(info, fresh, 2, making());
  ASSERT_TRUE(recovery) << recovery.error().message;
  EXPECT_EQ(recovery.value().kind, op::Kind::Recovery);
  EXPECT_FALSE(recovery.value().signers.account); // a key set signs
  EXPECT_EQ(recovery.value().signers.publicKeys, info.meta.authority.recovery.publicKeys);
}

TEST(AdminOperationsTest, AGenesisPlanIsBlockZeroForTheAdminSetToSign) {
  GenesisForm form;
  form.config = pp::ledger::chain_genesis::defaultConfig("new-net");
  form.config.genesisTime = 1'900'000'000;
  auto set = [](size_t n, uint32_t min) {
    PlanKeys k;
    for (size_t i = 0; i < n; ++i) {
      k.publicKeys.push_back(key());
    }
    k.minSignatures = min;
    return k;
  };
  form.admin = set(3, 2);
  form.reserve = set(3, 2);
  form.registrar = set(1, 1);
  form.fee = set(1, 1);
  form.recycle = set(1, 1);
  form.recovery = set(3, 2);
  form.recoveryDelayEpochs = pp::ledger::chain_genesis::defaultRecoveryDelayEpochs(form.config);
  form.miners = {{key(), pp::ledger::chain_genesis::defaultMinerStake(1)}};
  EXPECT_FALSE(makeGenesisPlan(form, "", 1'800'000'000)); // no beacon key yet
  form.beaconKey = key();
  auto plan = makeGenesisPlan(form, "launch", 1'800'000'000);
  ASSERT_TRUE(plan) << plan.error().message;
  EXPECT_EQ(plan.value().kind, op::Kind::Genesis);
  EXPECT_EQ(plan.value().networkId, "new-net");
  EXPECT_EQ(plan.value().signers.publicKeys, form.admin.publicKeys);
  EXPECT_EQ(plan.value().moreRecords.size(), 5u); // fee, reserve, registrar, recycle, one miner
  // The system accounts carry their domains; the native token's symbol is the genesis account's.
  auto summary = op::summarize(plan.value());
  ASSERT_TRUE(summary) << summary.error().message;
  bool symbol = false;
  for (const auto &[label, value] : summary.value().lines) {
    symbol = symbol || (label == "The native token's symbol" && value.rfind("PPL", 0) == 0);
  }
  EXPECT_TRUE(symbol);
  form.names.fee = "TOOLONG";
  EXPECT_FALSE(makeGenesisPlan(form, "", 1'800'000'000)); // 1-3 letters
  form.names = pp::ledger::chain_genesis::defaultSystemNames();

  form.admin = set(2, 2); // the admin set needs at least 3 keys
  EXPECT_FALSE(makeGenesisPlan(form, "", 1'800'000'000));
}

// A config with no heartbeat is said before it is made: wallets cannot then judge a tip's age.
TEST(AdminOperationsTest, NoHeartbeatIsSaidBeforeItIsMade) {
  pp::ledger::BlockChainConfig config;
  config.heartbeatSlots = 12;
  EXPECT_TRUE(heartbeatWarning(config).empty());
  config.heartbeatSlots = 0;
  EXPECT_NE(heartbeatWarning(config).find("wallets cannot tell an old tip from a quiet chain"), std::string::npos);
}
