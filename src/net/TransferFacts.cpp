#include "net/TransferFacts.h"

#include "core/Localization.h"
#include "core/Operations.h"
#include "ledger/chain/AccountBuffer.h"
#include "ledger/common/Utilities.h"
#include "ledger/ledger/AccountIds.h"

#include <set>

namespace apps::net {

namespace {

using pp::ledger::AccountIds;

} // namespace

bool issuesToken(uint64_t account, uint64_t token) { return pp::ledger::AccountBuffer::issuesToken(account, token); }

std::vector<TokenOption> tokenOptions(const std::map<uint64_t, int64_t> &balances,
                                      const std::map<uint64_t, std::string> &symbols,
                                      std::optional<uint64_t> account) {
  auto symbolOf = [&](uint64_t token) {
    const auto it = symbols.find(token);
    return it == symbols.end() ? std::string() : it->second;
  };
  std::vector<TokenOption> options = {
      {std::to_string(AccountIds::ID_GENESIS), tokenName(AccountIds::ID_GENESIS, symbolOf(AccountIds::ID_GENESIS))}};
  std::set<uint64_t> tokens; // ordered by number
  for (const auto &[token, amount] : balances) {
    if (amount > 0) {
      tokens.insert(token);
    }
  }
  if (account && issuesToken(*account, *account)) {
    tokens.insert(*account);
  }
  tokens.erase(AccountIds::ID_GENESIS);
  for (const uint64_t token : tokens) {
    options.push_back({std::to_string(token), tokenName(token, symbolOf(token))});
  }
  return options;
}

pp::Roe<std::vector<CheckRow>> checkLines(const pp::ledger::operation::Operation &operation,
                                          std::optional<TransferFacts> facts, const AccountText &accountText,
                                          uint32_t held) {
  auto summarized = summarizeOperation(operation);
  if (!summarized) {
    return summarized.error();
  }
  const auto &summary = summarized.value().summary;
  const SaidSummary said = saySummary(summary);
  std::vector<CheckRow> lines;
  lines.push_back({i18n::tr("facts.what"), said.title, ""});
  if (facts) {
    facts->money = moneyOf(operation);
    // A batch's rows are restated only for the one its builder says moves everything; any other keeps the
    // library's own lines.
    if (facts->money.batch && !facts->everything) {
      facts->money.known = false;
    }
  }
  if (facts && facts->money.known) {
    facts->payer = facts->money.from ? accountText(*facts->money.from, "") : "";
    facts->payee = facts->money.to ? accountText(*facts->money.to, facts->payeeDomain) : "";
    facts->needed = operation.signers.minSignatures;
    facts->keys = static_cast<uint32_t>(operation.signers.publicKeys.size());
    facts->held = held;
    facts->deadline = summary.validUntil > 0 ? pp::ledger::utl::formatTimestampLocal(summary.validUntil) : "";
    for (auto &[label, value] : confirmationLines(*facts)) {
      lines.push_back({std::move(label), std::move(value), ""});
    }
  }
  // The summary's own To, Amount and Fee lines are dropped by their keys: should the library give them others they
  // show twice, which is safe; do not tighten this into a silent drop.
  // The record's own From, Account and Funded by lines stay, so a payer or receiver that differs would show; a
  // batch's lines list every transfer.
  const bool restated = facts && facts->money.known && !facts->everything;
  for (const auto &line : said.lines) {
    const std::string &key = line.keyed.label.key;
    const bool same = key == "op.line.to" || key == "op.line.amount" || key == "op.line.fee";
    if (!(restated && same)) {
      lines.push_back({line.label, line.value, key});
    }
  }
  // The amounts as the chain holds them (AD011), last.
  for (const auto &[label, value] : summarized.value().baseLines) {
    lines.push_back({label, value, ""});
  }
  return lines;
}

} // namespace apps::net
