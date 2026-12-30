#include "views/AccountParts.h"

namespace apps::views {

std::string proofBadgeName(const ProofBadge badge) {
  switch (badge) {
  case ProofBadge::Proven:
    return "proven";
  case ProofBadge::Stale:
    return "stale";
  case ProofBadge::NoAnswer:
    return "no-answer";
  case ProofBadge::DoesNotCheck:
    return "does-not-check";
  case ProofBadge::Absent:
    return "absent";
  }
  return "no-answer";
}

void registerAccountParts(ui::DataModelConstructor &model) {
  if (auto amount = model.RegisterStruct<Amount>()) {
    amount.RegisterMember("amount", &Amount::amount);
    amount.RegisterMember("unit", &Amount::unit);
    amount.RegisterMember("note", &Amount::note);
  }
  model.RegisterArray<std::vector<Amount>>();
  if (auto note = model.RegisterStruct<Note>()) {
    note.RegisterMember("text", &Note::text);
    note.RegisterMember("danger", &Note::danger);
  }
  model.RegisterArray<std::vector<Note>>();
  if (auto line = model.RegisterStruct<CheckLine>()) {
    line.RegisterMember("title", &CheckLine::title);
    line.RegisterMember("text", &CheckLine::text);
    line.RegisterMember("danger", &CheckLine::danger);
  }
  model.RegisterArray<std::vector<CheckLine>>();
  model.RegisterArray<std::vector<std::string>>();
}

} // namespace apps::views
