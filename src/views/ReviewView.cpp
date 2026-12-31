#include "views/ReviewView.h"

#include "views/AccountParts.h"

namespace apps::views {

std::string keptStatusName(const KeptStatus status) {
  switch (status) {
  case KeptStatus::Ready:
    return "ready";
  case KeptStatus::Expired:
    return "expired";
  case KeptStatus::Submitted:
    return "submitted";
  case KeptStatus::Unreadable:
    return "unreadable";
  case KeptStatus::Newer:
    return "newer";
  case KeptStatus::Open:
    break;
  }
  return "open";
}

void bindReviewView(ui::DataModelConstructor &model, ReviewView &view, ReviewActions &actions) {
  if (auto row = model.RegisterStruct<KeptRow>()) {
    row.RegisterMember("id", &KeptRow::id);
    row.RegisterMember("kind", &KeptRow::kind);
    row.RegisterMember("title", &KeptRow::title);
    row.RegisterMember("network", &KeptRow::network);
    row.RegisterMember("origin", &KeptRow::origin);
    row.RegisterMember("created", &KeptRow::created);
    row.RegisterMember("progress", &KeptRow::progress);
    row.RegisterMember("status", &KeptRow::statusName);
    row.RegisterMember("status_text", &KeptRow::statusText);
    row.RegisterMember("problem", &KeptRow::problem);
  }
  if (auto copy = model.RegisterStruct<CopyRow>()) {
    copy.RegisterMember("source", &CopyRow::source);
    copy.RegisterMember("added", &CopyRow::added);
    copy.RegisterMember("signed_by", &CopyRow::signedBy);
  }
  if (auto line = model.RegisterStruct<ReviewLine>()) {
    line.RegisterMember("label", &ReviewLine::label);
    line.RegisterMember("value", &ReviewLine::value);
    line.RegisterMember("detail", &ReviewLine::detail);
  }
  if (auto signer = model.RegisterStruct<ReviewSigner>()) {
    signer.RegisterMember("name", &ReviewSigner::name);
    signer.RegisterMember("done", &ReviewSigner::done);
  }
  if (auto key = model.RegisterStruct<ReviewKey>()) {
    key.RegisterMember("id", &ReviewKey::id);
    key.RegisterMember("label", &ReviewKey::label);
  }
  model.RegisterArray<std::vector<KeptRow>>();
  model.RegisterArray<std::vector<CopyRow>>();
  model.RegisterArray<std::vector<ReviewLine>>();
  model.RegisterArray<std::vector<ReviewSigner>>();
  model.RegisterArray<std::vector<ReviewKey>>();
  model.Bind("kept", &view.kept);
  model.Bind("pending_remove", &view.pendingRemove);
  model.Bind("loaded", &view.loaded);
  model.Bind("read_only", &view.readOnly);
  model.Bind("read_only_line", &view.readOnlyLine);
  model.Bind("file", &view.file);
  model.Bind("title", &view.title);
  model.Bind("headline", &view.headline);
  model.Bind("lines", &view.lines);
  model.Bind("detail_count", &view.detailCount);
  model.Bind("detail_label", &view.detailLabel);
  model.Bind("deadline", &view.deadline);
  model.Bind("expired", &view.expired);
  model.Bind("signers", &view.signers);
  model.Bind("progress", &view.progress);
  model.Bind("complete", &view.complete);
  model.Bind("notes", &view.notes);
  model.Bind("signable", &view.signable);
  model.Bind("copies", &view.copies);
  model.Bind("can_submit", &view.canSubmit);
  model.Bind("submitting", &view.submitting);
  model.Bind("submit_status", &view.submitStatus);
  model.Bind("submitted", &view.submitted);
  model.Bind("against", &view.against);
  model.Bind("against_title", &view.againstTitle);
  model.Bind("comparing", &view.comparing);
  model.Bind("error", &view.error);
  model.Bind("notice", &view.notice);
  // An action the view calls with no argument.
  const auto plain = [&actions](void (ReviewActions::*action)()) {
    return [&actions, action](ui::DataModelHandle, ui::Event &, const ui::VariantList &) { (actions.*action)(); };
  };
  // One it calls with a row's id or a key's id.
  const auto withId = [&actions](void (ReviewActions::*action)(const std::string &)) {
    return withString([&actions, action](const std::string &id) { (actions.*action)(id); });
  };
  model.BindEventCallback("review_open", plain(&ReviewActions::open));
  model.BindEventCallback("review_open_kept", withId(&ReviewActions::openKept));
  model.BindEventCallback("review_export_kept", withId(&ReviewActions::exportKept));
  model.BindEventCallback("review_remove_ask", withId(&ReviewActions::askRemove));
  model.BindEventCallback("review_remove_confirm", plain(&ReviewActions::confirmRemove));
  model.BindEventCallback("review_remove_cancel", plain(&ReviewActions::cancelRemove));
  model.BindEventCallback("review_sign", withId(&ReviewActions::sign));
  model.BindEventCallback("review_submit", plain(&ReviewActions::submit));
  model.BindEventCallback("review_add_copies", plain(&ReviewActions::addCopies));
  model.BindEventCallback("review_export", plain(&ReviewActions::exportOpen));
  model.BindEventCallback("review_close", plain(&ReviewActions::close));
}

} // namespace apps::views
