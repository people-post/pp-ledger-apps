#include "core/SharedFiles.h"

#include "core/AtomicFile.h"
#include "core/people/card/SharedFile.h"

#include <limits>

namespace apps {

pp::Roe<std::string> readSharedFile(const std::string &path) {
  auto text = readFile(path);
  if (!text) {
    return text.error();
  }
  // FILES.md bounds a card and a certificate file (their readers check it), not an operation: no bound here.
  if (auto envelope = pp::core::ReadSharedFile(text.value(), std::numeric_limits<size_t>::max()); !envelope) {
    return pp::Error(path + ": " + envelope.error().message);
  }
  return text;
}

} // namespace apps
