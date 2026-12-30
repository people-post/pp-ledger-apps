#pragma once
// A transfer's `meta` shown as words beside it: what any payer may put there, so only plain text is shown.

#include <cstddef>
#include <string>

namespace apps {

/**
 * `meta` as words to show: UTF-8 text with no control character and none that turns the direction of the text around
 * it, spaces at its ends dropped, cut to `most` characters with "…". "" when it is not such text (bytes another app
 * reads, or nothing).
 */
std::string noteText(const std::string &meta, size_t most = 60);

/**
 * `meta` as a wallet shows it beside a transfer: the kinds these apps write named ("for a payment request", "fee
 * round 3"), any other as noteText. Words the payer chose: a name says what the note reads as, not who sent it.
 */
std::string transferNote(const std::string &meta);

} // namespace apps
