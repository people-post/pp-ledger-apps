// pp-ledger-wallet: everyone's last-resort wallet (projects/wallet-app). Accounts proven from the
// network's pinned genesis hash, believing no node; review and sign operations.
// Usage: pp-ledger-wallet [operation file]
#include "online/Online.h"
#include "online/WalletScreens.h"
#include "ui/IdleLock.h"
#include "ui/KeysScreen.h"
#include "ui/Nav.h"
#include "ui/ReviewScreen.h"
#include "ui/UiApp.h"
#include "ui/VaultScreen.h"

#include "core/Vault.h"

#include <SDL3/SDL_main.h>

#include <map>
#include <set>

using namespace apps;
using namespace apps::ui_host;
using namespace apps::online;

int main(int argc, char **argv) {
  std::vector<std::string> args;
  AppOptions options = UiApp::parseArgs(argc, argv, {.title = "Wallet - PP Ledger"}, args);
  UiApp app(options);
  if (!app.start()) {
    return 1;
  }
  Session session(Vault::defaultDir());
  Online online(app, session);
  WalletDesk desk(online, session);
  Nav nav(session);
  VaultScreen vault(session);
  ReviewScreen review(session);
  KeysScreen keys(session, "owner");
  NetworkCardScreen network(online, desk);
  AccountsScreen accounts(online, session, desk);
  AccountScreen account(online, session, desk);
  ReceiveScreen receive(online, session, desk);
  auto made = [&](const std::string &path) {
    review.openMade(path);
    session.navigate("review");
  };
  WalletSendScreen send(online, session, desk, made);
  EvacuateScreen evacuate(online, session, desk, made);
  OpenAccountScreen open(online, session, desk, made);
  AccountRecoveryScreen recovery(online, session, desk, made);
  online.onStatus = [&](const std::string &status) { nav.setStatus(status); };
  const std::map<std::string, Screen *> screens = {
      {"accounts", &accounts}, {"account", &account},   {"receive", &receive},   {"send", &send},
      {"open", &open},         {"evacuate", &evacuate}, {"recovery", &recovery}, {"recover", &recovery},
      {"review", &review},     {"keys", &keys},         {"network", &network}};
  // The bar: the accounts, the keys, the network, and the rest under More. What is done with an account is reached
  // from its page, and the bar shows Accounts meanwhile. Recovery under More is for a recovery set's holder acting
  // on an account typed in, so no account is chosen for it.
  const std::set<std::string> fromAnAccount = {"account", "receive", "send", "open", "evacuate", "recovery"};
  if (!nav.build(app.context(), i18n::tr("nav.app.wallet"),
                 {{"accounts", i18n::tr("nav.accounts")},
                  {"keys", i18n::tr("nav.keys")},
                  {"network", i18n::tr("nav.network")},
                  {"review", i18n::tr("nav.review")},
                  {"recover", i18n::tr("nav.recover")}}) ||
      !vault.build(app)) {
    return 1;
  }
  std::set<Screen *> built; // Recovery is listed twice, built once
  for (const auto &[name, screen] : screens) {
    if (built.insert(screen).second && !screen->build(app)) {
      return 1;
    }
  }
  bool loaded = false;
  session.navigate = [&](const std::string &name) {
    if (!session.vault.isUnlocked() || name == "vault") {
      loaded = false;
      app.show(vault);
      return;
    }
    if (!loaded) { // just unlocked: the network pinned, the accounts followed, the node asked
      online.load();
      if (const std::string error = desk.load(); !error.empty()) {
        nav.setStatus(error);
      }
      loaded = true;
    }
    if (name == "recover") {
      desk.selected.reset();
    }
    const auto it = screens.find(name);
    // No network pinned yet: that comes first.
    const std::string shown = it == screens.end() ? (desk.book().card ? "accounts" : "network") : name;
    nav.select(fromAnAccount.count(shown) ? "accounts" : shown);
    app.show(*screens.at(shown));
  };
  installIdleLock(app, session);
  if (!args.empty()) {
    review.open(args.front());
  }
  session.navigate("vault");
  return app.run();
}
