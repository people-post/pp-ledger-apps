#pragma once
// The two names the apps give amounts' units (AD011): their words are the catalogs' (common.unit.*, in every
// language), and every screen of every app takes them through here. scripts/check_unit_names.py fails on either
// spelled in any source or view, so changing one in the catalogs changes it everywhere.

#include "core/Localization.h"

#include <string>

namespace apps {

/** A unit's catalog keys for exactly one of it and for any other amount (no plural is made). */
struct UnitName {
  const char *one;
  const char *other;
};

/** The native token's unit: what an amount in its units is counted in (10^kTokenDecimals base units). */
constexpr UnitName kNativeUnit{"common.unit.pp_token.one", "common.unit.pp_token.other"};

/** The smallest unit of any token: what the chain holds. */
constexpr UnitName kBaseUnit{"common.unit.base_unit.one", "common.unit.base_unit.other"};

/** Unit `name` for exactly one of it, else (0, fractions, more) its other form: "PP token", "PP tokens". */
inline std::string unitNamed(const UnitName &name, bool one) { return i18n::catalog().text(one ? name.one : name.other); }

/** "base units": how a screen names the chain's own numbers ("Amount, in base units"). */
inline std::string baseUnits() { return unitNamed(kBaseUnit, false); }

/**
 * "base units" in English, whatever the language: for a label made of a library's English words ("Fee, in base
 * units"), which stays one language until the library's words come keyed.
 */
inline std::string baseUnitsInEnglish() { return i18n::englishTexts().at(kBaseUnit.other); }

/** The note after words from elsewhere (a library's, a node's) that write amounts as the chain holds them. */
inline std::string baseUnitsNote() { return i18n::catalog().text("amount.base_units_note", {{"base_units", baseUnits()}}); }

} // namespace apps
