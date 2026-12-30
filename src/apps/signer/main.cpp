// pp-ledger-signer: every key holder's app. Keeps the vault's operations, shows what each does, signs it
// with a key from the vault — offline. Usage: pp-ledger-signer [operation file]
#include "ui/IdleLock.h"
#include "ui/KeysScreen.h"
#include "ui/Nav.h"
#include "ui/OperationsScreen.h"
#include "ui/ReviewScreen.h"
#include "ui/UiApp.h"
#include "ui/VaultScreen.h"

#include "core/Vault.h"

#include <SDL3/SDL_main.h>

#include <cstdlib>

using namespace apps;
using namespace apps::ui_host;

int main(int argc, char **argv) {
  std::vector<std::string> args;
  AppOptions options = UiApp::parseArgs(argc, argv, {.title = "Signer - PP Ledger"}, args);
  UiApp app(options);
  if (!app.start()) {
    return 1;
  }
  Session session(Vault::defaultDir());
  Nav nav(session);
  VaultScreen vault(session);
  OperationsScreen operations(session);
  ReviewScreen review(session);
  KeysScreen keys(session);
  if (!nav.build(app.context(), "Signer", {{"operations", "Operations"}, {"review", "Review and sign"}, {"keys", "Keys and people"}}) || !vault.build(app) || !operations.build(app) || !review.build(app) || !keys.build(app)) {
    return 1;
  }
  operations.onOpen = [&](const std::string &id) {
    review.openEntry(id);
    session.navigate("review");
  };
  session.navigate = [&](const std::string &screen) {
    if (!session.vault.isUnlocked() || screen == "vault") {
      app.show(vault);
      return;
    }
    // Unlocking asks for "" (the first screen): the open operation if there is one, else the list.
    const bool toReview = screen == "review" || (screen.empty() && review.active());
    const std::string shown = screen == "keys" ? "keys" : toReview ? "review" : "operations";
    nav.select(shown);
    if (shown == "keys") {
      app.show(keys);
    } else if (shown == "operations") {
      app.show(operations);
    } else {
      app.show(review);
    }
  };
  installIdleLock(app, session);
  std::string first = "vault";
#ifdef PP_APPS_DEV_HOOKS
  // Development only: unattended unlock and a first screen, for screenshots.
  for (size_t i = 0; i + 1 < args.size(); ++i) {
    if (args[i] == "--show") {
      first = args[i + 1];
      args.erase(args.begin() + static_cast<long>(i), args.begin() + static_cast<long>(i) + 2);
      break;
    }
  }
  if (const char *passphrase = std::getenv("PP_APPS_DEV_PASSPHRASE")) {
    (void)session.vault.unlock(passphrase);
  }
#endif
  if (!args.empty()) {
    review.open(args.front()); // shown once the vault is unlocked
  }
  session.navigate(first);
  return app.run();
}
