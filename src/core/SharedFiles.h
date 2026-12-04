#pragma once
// The files people hand each other (pp-specs contracts/sharing/FILES.md): key cards, `.ppcard` (KeyCard.h);
// operations waiting for signatures, `.ppop`; finished certificates, `.ppcert`. None ever holds a secret, so any
// channel will do. Files saved before these types, with `.json`, still open by their format.

#include "common/Error.h"

#include <string>

namespace apps {

inline constexpr const char *kOperationExtension = "ppop";
inline constexpr const char *kCertificateExtension = "ppcert";

/** A shared file's text, refused when it is not a JSON object with `format` and `version`, or holds a secret. */
pp::Roe<std::string> readSharedFile(const std::string &path);

} // namespace apps
