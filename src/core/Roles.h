#pragma once
// What a key is for: the chain's system accounts and key sets (DESIGN.md § Who uses them).

#include <optional>
#include <string>
#include <vector>

namespace apps {

enum class Role {
  Admin,     ///< the genesis account: minting, config updates, beacon certificates
  Recovery,  ///< the recovery set: replaces the admin keys
  Reserve,   ///< the treasury
  Registrar, ///< creates issued accounts
  Fee,       ///< collects fees
  Recycle,   ///< takes ended accounts' balances
  Beacon,    ///< the beacon's signing key (on key cards only: the beacon holds it)
  Miner,     ///< a genesis miner's key (on key cards only: the miner holds it)
  Owner,     ///< an account owner's key: the registrar creates their account (a token issuer's operators)
  Operator,  ///< a service's operator key: certifies a relay's hot keys (projects/operator-app OP004)
};

/** The name in files ("admin", "reserve", …). */
std::string roleName(Role role);
std::optional<Role> roleFromName(const std::string &name);
/** As people read it in English ("Admin", "Reserve", …): the words of errors and files. */
std::string roleTitle(Role role);
/** As a screen names it, in the catalog's language (keys.role.<name>: "Reserve", "储备"). */
std::string roleWord(Role role);
/** The roles a vault holds keys for (not the beacon's nor a miner's). */
const std::vector<Role> &vaultRoles();

} // namespace apps
