#pragma once
// The two names the apps give amounts' units (AD011), held here alone: every screen of every app takes them from
// here, and scripts/check_unit_names.py fails on either spelled in any other source or view, so changing one here
// changes it everywhere.

#include <string>

namespace apps {

/** A unit's name for exactly one of it and for any other amount, each held as written (no plural is made). */
struct UnitName {
  const char *one;
  const char *other;
};

/** The native token's unit: what an amount in its units is counted in (10^kTokenDecimals base units). */
constexpr UnitName kNativeUnit{"PP token", "PP tokens"};

/** The smallest unit of any token: what the chain holds. */
constexpr UnitName kBaseUnit{"base unit", "base units"};

/** Unit `name` for exactly one of it, else (0, fractions, more) its other form: "PP token", "PP tokens". */
inline std::string unitNamed(const UnitName &name, bool one) { return one ? name.one : name.other; }

/** "base units": how a screen names the chain's own numbers ("Amount, in base units"). */
inline std::string baseUnits() { return unitNamed(kBaseUnit, false); }

/** The note after words from elsewhere (a library's, a node's) that write amounts as the chain holds them. */
inline std::string baseUnitsNote() { return "Amounts in this message are in " + baseUnits() + "."; }

} // namespace apps
