#pragma once
// Numbers and amounts as people type and read them. An amount is a token's base units on chain, shown and typed in
// the token's own units (its decimals, TokenUnits.h); a number (an account, a token id, a count, a block, an epoch) is
// an integer, digits grouped, and never goes through units (AD011).

#include "common/Error.h"

#include <cstdint>
#include <optional>
#include <string>

namespace apps {

/** A number: "1,000,000", "1 000 000", "1_000_000" or "1000000"; refused if anything else, or above 2^63-1. */
pp::Roe<uint64_t> parseNumber(const std::string &text);
/** A count, a size or an amount, digits grouped: "1,000,000". */
std::string formatNumber(uint64_t value);
/**
 * A number that names something: an account, a token, a block, an epoch or a slot. Plain digits ("1075425"), as
 * people type and copy it and as the chain writes it.
 */
std::string plainNumber(uint64_t value);

/**
 * `value` base units of a token with `decimals` decimals, as people read it: the whole part grouped, the fraction with
 * its trailing zeros dropped, no point when whole ("1,234.5", "0.000001", "1"). Exact for every uint64_t. Past 18
 * decimals it writes the base units, named as such (kBaseUnit).
 */
std::string formatUnits(uint64_t value, uint32_t decimals);

/**
 * An amount typed in a token's units, in base units: the whole part grouped or not (",", " ", "_"), then "." and at
 * most `decimals` digits. More digits than the token has are refused, never rounded; so is a value past 2^63-1 base
 * units, a sign, or anything else. A token with more than 18 decimals is refused.
 */
pp::Roe<uint64_t> parseUnits(const std::string &text, uint32_t decimals);

/** "2026-10-31" or "2026-10-31 18:00", in UTC, as Unix seconds; none when it is not such a date. */
std::optional<int64_t> parseUtcDate(const std::string &text);

/** The note under a signing-deadline field: "" unless `typed` hours exceed the chain's longest window (0: unknown). */
std::string hoursOverLimit(const std::string &typed, uint64_t longestSeconds);

/** Whether a tip stamped `tipTime` is more than one epoch old at `now`; false when the epoch length is unknown (0). */
bool olderThanEpoch(int64_t tipTime, int64_t now, uint64_t epochSeconds);

} // namespace apps
