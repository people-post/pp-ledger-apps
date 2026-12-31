#include "core/Roles.h"

#include "core/Localization.h"

#include <utility>

namespace apps {

namespace {

const std::vector<std::pair<Role, std::pair<const char *, const char *>>> &names() {
  static const std::vector<std::pair<Role, std::pair<const char *, const char *>>> table = {
      {Role::Admin, {"admin", "Admin"}},       {Role::Recovery, {"recovery", "Recovery"}},
      {Role::Reserve, {"reserve", "Reserve"}}, {Role::Registrar, {"registrar", "Registrar"}},
      {Role::Fee, {"fee", "Fee"}},             {Role::Recycle, {"recycle", "Recycle"}},
      {Role::Beacon, {"beacon", "Beacon"}},    {Role::Miner, {"miner", "Miner"}},
      {Role::Owner, {"owner", "Account owner"}}, {Role::Operator, {"operator", "Operator"}}};
  return table;
}

} // namespace

std::string roleName(Role role) {
  for (const auto &[r, n] : names()) {
    if (r == role) {
      return n.first;
    }
  }
  return "";
}

std::optional<Role> roleFromName(const std::string &name) {
  for (const auto &[r, n] : names()) {
    if (name == n.first) {
      return r;
    }
  }
  return std::nullopt;
}

std::string roleTitle(Role role) {
  for (const auto &[r, n] : names()) {
    if (r == role) {
      return n.second;
    }
  }
  return "";
}

// Not Operator yet: its keys come with a service (operator-app op2's New service), not from the Keys screen.
const std::vector<Role> &vaultRoles() {
  static const std::vector<Role> roles = {Role::Admin, Role::Recovery, Role::Reserve, Role::Registrar,
                                          Role::Fee,   Role::Recycle,  Role::Owner};
  return roles;
}

std::string roleWord(Role role) {
  const std::string key = "keys.role." + roleName(role);
  return i18n::englishTexts().count(key) ? i18n::tr(key) : roleTitle(role);
}

} // namespace apps
