#pragma once
// A token's decimals: how many of its base units' digits are its fraction (AD011). The apps ask this one lookup for
// every amount they show or take, and rely on a token's decimals never changing.

#include "common/Error.h"
#include "core/UnitNames.h"

#include <cstdint>
#include <string>

namespace apps {

/** What every token has today. */
constexpr uint32_t kTokenDecimals = 6;

/**
 * The native unit's name (kNativeUnit) beside `value` base units of the native token in its units, singular for
 * exactly one. The chain's symbol for the native token says which token, never which unit: it does not stand here.
 */
std::string nativeUnitFor(uint64_t value);

/** Token `tokenId`'s decimals (0 is the native token, which every fee is in): kTokenDecimals for every token today. */
uint32_t tokenDecimals(uint64_t tokenId);

/** `value` base units of token `tokenId` in its units, then its unit (the native one's name, else "of token N"). */
std::string amountText(uint64_t value, uint64_t tokenId);

/** `value` base units of token `tokenId` in its units, the number alone: what an amount field holds, which
 * parseAmountOf reads back. A field is filled through this, never through amountText, so no token name lands in it. */
std::string unitsText(uint64_t value, uint64_t tokenId);

/** An amount of token `tokenId` typed in its units, in base units (parseUnits with its decimals). */
pp::Roe<uint64_t> parseAmountOf(const std::string &text, uint64_t tokenId);

/** An amount of token `tokenId` to send, typed in its units: parseAmountOf, and 0 refused ("Type an amount above
 * 0"). */
pp::Roe<uint64_t> amountToSend(const std::string &text, uint64_t tokenId);

/**
 * The line beside an amount field of the token: its unit, its decimals and what one amount is in base units ("Amounts
 * in PP tokens, at most 6 decimals: 1.5 PP tokens is 1,500,000 base units."; "Amounts of token 7, at most 6 decimals:
 * 1.5 is 1,500,000 base units.").
 */
std::string unitsHint(uint64_t tokenId);

/** baseUnitsNote() after `message` when it holds a digit: a library's or a node's
 * words, which write amounts as the chain holds them. */
std::string withBaseUnitsNote(const std::string &message);

} // namespace apps
