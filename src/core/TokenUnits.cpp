#include "core/TokenUnits.h"

#include "core/Amounts.h"

#include <algorithm>
#include <cctype>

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
  const std::string what =
      tokenId == 0 ? "Amounts in " + unitNamed(kNativeUnit, false) : "Amounts of token " + std::to_string(tokenId);
  return what + ", at most " + std::to_string(decimals) + " decimals: " + asTyped + " is " + formatNumber(example) +
         " " + baseUnits() + ".";
}

std::string amountText(uint64_t value, uint64_t tokenId) {
  return formatUnits(value, tokenDecimals(tokenId)) +
         (tokenId == 0 ? " " + nativeUnitFor(value) : " of token " + std::to_string(tokenId));
}

std::string unitsText(uint64_t value, uint64_t tokenId) { return formatUnits(value, tokenDecimals(tokenId)); }

pp::Roe<uint64_t> parseAmountOf(const std::string &text, uint64_t tokenId) {
  return parseUnits(text, tokenDecimals(tokenId));
}

pp::Roe<uint64_t> amountToSend(const std::string &text, uint64_t tokenId) {
  auto amount = parseAmountOf(text, tokenId);
  if (amount && amount.value() == 0) {
    return pp::Error("Type an amount above 0");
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
