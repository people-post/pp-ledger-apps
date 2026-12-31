#include "core/TokenUnits.h"

#include "core/Amounts.h"
#include "core/Localization.h"
#include "core/UnitNames.h"

#include <algorithm>
#include <cctype>
#include <map>

namespace apps {

uint32_t tokenDecimals(uint64_t /*tokenId*/) { return kTokenDecimals; }

std::string nativeUnitFor(uint64_t value) {
  uint64_t one = 1;
  for (uint32_t i = 0; i < tokenDecimals(0); ++i) {
    one *= 10;
  }
  return unitNamed(kNativeUnit, value == one);
}

std::string unitsHint(uint64_t tokenId) {
  const uint64_t example = 1'500'000; // 1.5 at 6 decimals; true in whatever decimals the token has
  const uint64_t decimals = tokenDecimals(tokenId);
  const std::string asTyped = tokenId == 0 ? amountText(example, 0) : formatUnits(example, decimals);
  std::map<std::string, std::string> args{{"decimals", std::to_string(decimals)},
                                          {"example", asTyped},
                                          {"base", formatNumber(example)},
                                          {"base_unit", baseUnits()}};
  if (tokenId == 0) {
    args["unit"] = unitNamed(kNativeUnit, false);
    return i18n::catalog().text("amount.hint_native", args);
  }
  args["token"] = std::to_string(tokenId);
  return i18n::catalog().text("amount.hint_token", args);
}

std::string amountText(uint64_t value, uint64_t tokenId) {
  const std::string amount = formatUnits(value, tokenDecimals(tokenId));
  return tokenId == 0 ? amount + " " + nativeUnitFor(value)
                      : i18n::catalog().text("amount.of_token", {{"amount", amount}, {"token", std::to_string(tokenId)}});
}

std::string unitsText(uint64_t value, uint64_t tokenId) { return formatUnits(value, tokenDecimals(tokenId)); }

pp::Roe<uint64_t> parseAmountOf(const std::string &text, uint64_t tokenId) {
  return parseUnits(text, tokenDecimals(tokenId));
}

pp::Roe<uint64_t> amountToSend(const std::string &text, uint64_t tokenId) {
  auto amount = parseAmountOf(text, tokenId);
  if (amount && amount.value() == 0) {
    return pp::Error(i18n::catalog().text("amount.error.above_zero"));
  }
  return amount;
}

std::string withBaseUnitsNote(const std::string &message) {
  const bool digits =
      std::any_of(message.begin(), message.end(), [](unsigned char c) { return std::isdigit(c) != 0; });
  if (!digits) {
    return message;
  }
  const bool ends = !message.empty() && (message.back() == '.' || message.back() == '!' || message.back() == '?');
  return message + (ends ? " " : ". ") + baseUnitsNote();
}

} // namespace apps
