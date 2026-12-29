#pragma once
// Receiving into one of the wallet's accounts (assets/views/receive.rml): the number to give the payer, and watching
// for what arrives. What it asks the screen to do comes back as ReceiveActions.

#include "views/AccountParts.h"

#include <string>
#include <vector>

namespace apps::views {

/** The data model the page binds (its data-model attribute) and the view file. */
inline constexpr const char *kReceiveModel = "receive";
inline constexpr const char *kReceiveViewFile = "receive.rml";

/** An account the person can receive into. */
struct ReceiveChoice {
  std::string number;
  std::string name;
};

struct ReceiveView {
  std::string number; ///< plain digits; "" until one is picked
  std::string name;
  std::string domain;    ///< an issuer can give its symbol instead; "" when none
  std::string proofLine; ///< the balance watching starts from, and how it is proven
  std::vector<ReceiveChoice> choices; ///< shown when there is more than one to pick from
  bool watching{false};
  std::string arrived; ///< what arrived since watching began; "" until something does
  std::string error;
};

/** What the page asks for. The screen answers; the view never sees ledger or network types. */
class ReceiveActions {
public:
  virtual void back() = 0;
  /** Receive into this account (ReceiveChoice::number, as the person saw it). */
  virtual void pick(const std::string &number) = 0;
  virtual void copyNumber() = 0;
  /** Read the account again until something arrives. */
  virtual void watch() = 0;
  virtual void stopWatching() = 0;

protected:
  ~ReceiveActions() = default;
};

/** Binds `view` and `actions` to the page's model; both must outlive it. */
void bindReceiveView(ui::DataModelConstructor &model, ReceiveView &view, ReceiveActions &actions);

} // namespace apps::views
