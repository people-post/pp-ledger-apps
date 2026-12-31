#pragma once
// Parts the wallet's account pages share (AccountsView, AccountView, ReceiveView): how an account's proof came out,
// an amount as people read it, and a note about the account. All words come from the screen.

#include <ui/base/Variant.h>
#include <ui/data/DataModelHandle.h>

#include <string>
#include <vector>

namespace apps::views {

/** How the last proof of an account came out; the badge's colour follows it, its words say it. Proof only: whose the
    account is (the person's, or one they watch) is where the page lists it. */
enum class ProofBadge {
  Proven,       ///< proven at a tip the wallet checked, still fresh; never "final"
  Stale,        ///< proven, but at a tip past the wallet's freshness bound
  NoAnswer,     ///< no node answered: nothing is said against the account
  DoesNotCheck, ///< a node answered and the answer is false
  Absent,       ///< proven: no account has this number yet
};

/** The badge as the view's class suffix (badge-<name>). */
std::string proofBadgeName(ProofBadge badge);

/** An amount as people read it: grouped digits, the unit apart so the view can draw it smaller. Never a sum of
    different units. */
struct Amount {
  std::string amount; ///< "12,480", "−5,000"; "" when it cannot be known
  std::string unit;   ///< "PP tokens", "ACME"
  std::string note;   ///< words after it, with their separator (", issued by this account"); "" when none
};

/** A note about an account, in view beside it; a danger one shows as a warning. */
struct Note {
  std::string text;
  bool danger{false};
};

/** A line of the check the wallet asks for an account unlike the ones it makes (WL015). */
struct CheckLine {
  std::string title;
  std::string text;
  bool danger{false};
};

/** Registers Amount, Note and CheckLine and their arrays with `model`; each page's bind calls it first. */
void registerAccountParts(ui::DataModelConstructor &model);

/** An event callback that hands the view's first argument, a string, to `handler`; nothing when there is none. */
template <class Handler> auto withString(Handler handler) {
  return [handler](ui::DataModelHandle, ui::Event &, const ui::VariantList &args) {
    if (!args.empty()) {
      handler(args[0].Get<ui::String>());
    }
  };
}

} // namespace apps::views
