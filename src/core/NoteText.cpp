#include "core/NoteText.h"

#include "core/FeeRounds.h"
#include "core/payment/codec/PayReference.h"

#include <cstdint>
#include <optional>
#include <vector>

namespace apps {

namespace {

/** The code point at `text[at]`, moving `at` past it; none when the bytes there are not UTF-8 (or an overlong form,
    a surrogate, or past U+10FFFF). */
std::optional<uint32_t> nextCodePoint(const std::string &text, size_t &at) {
  const auto byte = [&](size_t i) { return static_cast<uint8_t>(text[i]); };
  const uint8_t lead = byte(at);
  size_t length = 0;
  uint32_t cp = 0;
  uint32_t least = 0;
  if (lead < 0x80) {
    ++at;
    return lead;
  } else if ((lead & 0xE0) == 0xC0) {
    length = 2, cp = lead & 0x1F, least = 0x80;
  } else if ((lead & 0xF0) == 0xE0) {
    length = 3, cp = lead & 0x0F, least = 0x800;
  } else if ((lead & 0xF8) == 0xF0) {
    length = 4, cp = lead & 0x07, least = 0x10000;
  } else {
    return std::nullopt;
  }
  if (text.size() - at < length) {
    return std::nullopt;
  }
  for (size_t i = 1; i < length; ++i) {
    if ((byte(at + i) & 0xC0) != 0x80) {
      return std::nullopt;
    }
    cp = (cp << 6) | (byte(at + i) & 0x3F);
  }
  if (cp < least || cp > 0x10FFFF || (cp >= 0xD800 && cp <= 0xDFFF)) {
    return std::nullopt;
  }
  at += length;
  return cp;
}

/**
 * Control characters; those that change the direction of the text around them or break its line; the deprecated
 * format characters (U+206A–206F) and the interlinear annotation marks (U+FFF9–FFFB), which hide text.
 */
bool refused(uint32_t cp) {
  return cp < 0x20 || (cp >= 0x7F && cp <= 0x9F) || cp == 0x061C || cp == 0x200E || cp == 0x200F ||
         (cp >= 0x2028 && cp <= 0x202E) || (cp >= 0x2066 && cp <= 0x206F) || cp == 0xFEFF ||
         (cp >= 0xFFF9 && cp <= 0xFFFB);
}

} // namespace

std::string noteText(const std::string &meta, size_t most) {
  std::vector<std::pair<size_t, size_t>> chars; // each character's bytes: start, end
  for (size_t at = 0; at < meta.size();) {
    const size_t start = at;
    const auto cp = nextCodePoint(meta, at);
    if (!cp || refused(*cp)) {
      return "";
    }
    chars.emplace_back(start, at);
  }
  size_t first = 0;
  size_t last = chars.size();
  while (first < last && meta[chars[first].first] == ' ') {
    ++first;
  }
  while (last > first && meta[chars[last - 1].first] == ' ') {
    --last;
  }
  if (first == last) {
    return "";
  }
  if (last - first <= most) {
    return meta.substr(chars[first].first, chars[last - 1].second - chars[first].first);
  }
  const size_t keep = most > 0 ? most - 1 : 0;
  std::string out = meta.substr(chars[first].first, chars[first + keep].first - chars[first].first);
  while (!out.empty() && out.back() == ' ') {
    out.pop_back();
  }
  return out + "\xE2\x80\xA6"; // …
}

std::string transferNote(const std::string &meta) {
  if (pp::core::IsPayReference(meta)) {
    return "for a payment request";
  }
  if (const auto round = fees::parseRoundMeta(meta)) {
    return "fee round " + std::to_string(round->number);
  }
  return noteText(meta);
}

} // namespace apps
