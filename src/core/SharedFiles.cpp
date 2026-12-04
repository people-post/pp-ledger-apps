#include "core/SharedFiles.h"

#include "core/AtomicFile.h"
#include "core/people/card/SharedFile.h"

namespace apps {

pp::Roe<std::string> readSharedFile(const std::string &path) {
  auto text = readFile(path);
  if (!text) {
    return text.error();
  }
  if (auto envelope = pp::core::ReadSharedFile(text.value(), text.value().size()); !envelope) {
    return pp::Error(path + ": " + envelope.error().message);
  }
  return text;
}

} // namespace apps
