#include "core/TokenUnits.h"

#include "core/Amounts.h"

#include <algorithm>
#include <cctype>

namespace apps {

uint32_t tokenDecimals(uint64_t /*tokenId*/) { return kTokenDecimals; }

std::string amountText(uint64_t value, uint64_t tokenId) {
  return formatUnits(value, tokenDecimals(tokenId)) +
         (tokenId != 0 ? " of token " + std::to_string(tokenId) : "");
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
  return message + (ends ? " " : ". ") + "Amounts in this message are in base units.";
}

} // namespace apps
