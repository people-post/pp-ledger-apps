#include "core/Amounts.h"

#include "core/Localization.h"
#include "core/UnitNames.h"

#include <ctime>
#include <sstream>
#include <iomanip>

#include "ledger/operation/Operation.h"

#include <cctype>
#include <limits>

namespace apps {

namespace {

/** The most base units an amount on chain holds. */
constexpr uint64_t kMaxBase = static_cast<uint64_t>(std::numeric_limits<int64_t>::max());
/** The most decimals the formatting below takes: 10^19 would not fit. */
constexpr uint32_t kMaxDecimals = 18;

uint64_t pow10(uint32_t n) {
  uint64_t out = 1;
  for (uint32_t i = 0; i < n; ++i) {
    out *= 10;
  }
  return out;
}

/** Days from 1970-01-01 to a date of the proleptic Gregorian calendar (H. Hinnant's days_from_civil). */
int64_t daysFromCivil(int64_t y, unsigned m, unsigned d) {
  y -= m <= 2 ? 1 : 0;
  const int64_t era = (y >= 0 ? y : y - 399) / 400;
  const auto yoe = static_cast<unsigned>(y - era * 400);
  const unsigned doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
  const unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
  return era * 146097 + static_cast<int64_t>(doe) - 719468;
}

/** "2026-10-31" or "2026-10-31 18:00" (UTC) → Unix seconds. */
std::optional<int64_t> parseDateText(const std::string &text) {
  std::tm tm{};
  const auto first = text.find_first_not_of(" \t\r\n");
  if (first == std::string::npos) {
    return std::nullopt;
  }
  std::istringstream in(text.substr(first, text.find_last_not_of(" \t\r\n") - first + 1));
  in >> std::get_time(&tm, "%Y-%m-%d");
  if (in.fail()) {
    return std::nullopt;
  }
  if (!in.eof()) {
    in >> std::ws;
    if (!in.eof()) {
      in >> std::get_time(&tm, "%H:%M");
      if (in.fail()) {
        return std::nullopt;
      }
    }
  }
  if (tm.tm_mon < 0 || tm.tm_mon > 11 || tm.tm_mday < 1 || tm.tm_mday > 31) {
    return std::nullopt;
  }
  const int64_t days = daysFromCivil(tm.tm_year + 1900, static_cast<unsigned>(tm.tm_mon + 1),
                                     static_cast<unsigned>(tm.tm_mday));
  return days * 86400 + tm.tm_hour * 3600 + tm.tm_min * 60;
}

} // namespace

std::optional<int64_t> parseUtcDate(const std::string &text) { return parseDateText(text); }

pp::Roe<uint64_t> parseNumber(const std::string &text) {
  uint64_t value = 0;
  bool digits = false;
  for (const char c : text) {
    if (std::isdigit(static_cast<unsigned char>(c))) {
      const uint64_t digit = static_cast<uint64_t>(c - '0');
      if (value > (kMaxBase - digit) / 10) {
        return pp::Error(i18n::catalog().text("number.error.too_large"));
      }
      value = value * 10 + digit;
      digits = true;
    } else if (c != ',' && c != ' ' && c != '_') {
      return pp::Error(i18n::catalog().text("number.error.form"));
    }
  }
  if (!digits) {
    return pp::Error(i18n::catalog().text("number.error.empty"));
  }
  return value;
}

std::string formatNumber(uint64_t value) { return pp::ledger::operation::groupDigits(value); }

std::string plainNumber(uint64_t value) { return std::to_string(value); }

std::string formatUnits(uint64_t value, uint32_t decimals) {
  if (decimals == 0) {
    return formatNumber(value);
  }
  if (decimals > kMaxDecimals) { // past what parseUnits takes: the base units, said as such
    return formatNumber(value) + " " + unitNamed(kBaseUnit, value == 1);
  }
  const uint64_t one = pow10(decimals);
  std::string fraction = std::to_string(value % one);
  fraction.insert(0, decimals - fraction.size(), '0');
  fraction.erase(fraction.find_last_not_of('0') + 1);
  return formatNumber(value / one) + (fraction.empty() ? "" : "." + fraction);
}

pp::Roe<uint64_t> parseUnits(const std::string &text, uint32_t decimals) {
  if (decimals > kMaxDecimals) {
    return pp::Error(i18n::catalog().text("amount.error.max_decimals", {{"max", std::to_string(kMaxDecimals)}}));
  }
  const auto first = text.find_first_not_of(" \t\r\n");
  if (first == std::string::npos) {
    return pp::Error(i18n::catalog().text("amount.error.empty"));
  }
  const std::string trimmed = text.substr(first, text.find_last_not_of(" \t\r\n") - first + 1);
  const auto point = trimmed.find('.');
  const std::string whole = trimmed.substr(0, point);
  const std::string fraction = point == std::string::npos ? "" : trimmed.substr(point + 1);
  const auto wrong = [] {
    return pp::Error(i18n::catalog().text("amount.error.form"));
  };
  uint64_t units = 0;
  bool digits = false;
  for (const char c : whole) {
    if (std::isdigit(static_cast<unsigned char>(c))) {
      const uint64_t digit = static_cast<uint64_t>(c - '0');
      if (units > (std::numeric_limits<uint64_t>::max() - digit) / 10) {
        return pp::Error(i18n::catalog().text("amount.error.too_large"));
      }
      units = units * 10 + digit;
      digits = true;
    } else if (c != ',' && c != ' ' && c != '_') {
      return wrong();
    }
  }
  uint64_t part = 0;
  for (const char c : fraction) {
    if (!std::isdigit(static_cast<unsigned char>(c))) {
      return wrong();
    }
    part = part * 10 + static_cast<uint64_t>(c - '0'); // at most 18 digits: fits
    digits = true;
    if (fraction.size() > decimals) {
      break;
    }
  }
  if (point != std::string::npos && fraction.empty()) {
    return wrong();
  }
  if (!digits) {
    return wrong();
  }
  if (fraction.size() > decimals) {
    return pp::Error(decimals == 0 ? i18n::catalog().text("amount.error.whole")
                                   : i18n::catalog().text("amount.error.decimals",
                                                          {{"decimals", std::to_string(decimals)}}));
  }
  part *= pow10(decimals - static_cast<uint32_t>(fraction.size()));
  const uint64_t one = pow10(decimals);
  if (units > (kMaxBase - part) / one) {
    return pp::Error("That amount is too large");
  }
  return units * one + part;
}

std::string hoursOverLimit(const std::string &typed, uint64_t longestSeconds) {
  const auto hours = parseNumber(typed);
  if (!hours || longestSeconds == 0 || hours.value() <= longestSeconds / 3600) {
    return "";
  }
  const uint64_t most = longestSeconds / 3600;
  return i18n::counted("common.hours_over_limit", most, {{"hours", formatNumber(most)}});
}

bool olderThanEpoch(int64_t tipTime, int64_t now, uint64_t epochSeconds) {
  return epochSeconds > 0 && now > tipTime && static_cast<uint64_t>(now - tipTime) > epochSeconds;
}

} // namespace apps
