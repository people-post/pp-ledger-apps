#include "ui/ViewFiles.h"

#include "core/Localization.h"

#include <algorithm>
#include <cstdio>
#include <fstream>
#include <sstream>

namespace apps::ui_host {

namespace {

bool isView(const std::string &path) {
  return path.size() >= 4 && path.compare(path.size() - 4, 4, ".rml") == 0;
}

} // namespace

ui::FileHandle ViewFiles::Open(const ui::String &path) {
  std::ifstream in(path, std::ios::binary);
  if (!in) {
    return 0;
  }
  std::ostringstream text;
  text << in.rdbuf();
  auto file = std::make_unique<Opened>();
  file->data = isView(path) ? i18n::localizeView(text.str(), i18n::catalog()) : text.str();
  const auto handle = reinterpret_cast<ui::FileHandle>(file.get());
  opened_[handle] = std::move(file);
  return handle;
}

void ViewFiles::Close(ui::FileHandle file) { opened_.erase(file); }

size_t ViewFiles::Read(void *buffer, size_t size, ui::FileHandle file) {
  const auto it = opened_.find(file);
  if (it == opened_.end()) {
    return 0;
  }
  Opened &opened = *it->second;
  const size_t count = std::min(size, opened.data.size() - opened.at);
  std::copy_n(opened.data.data() + opened.at, count, static_cast<char *>(buffer));
  opened.at += count;
  return count;
}

bool ViewFiles::Seek(ui::FileHandle file, long offset, int origin) {
  const auto it = opened_.find(file);
  if (it == opened_.end()) {
    return false;
  }
  Opened &opened = *it->second;
  const long base = origin == SEEK_SET ? 0 : origin == SEEK_CUR ? static_cast<long>(opened.at)
                                                               : static_cast<long>(opened.data.size());
  const long to = base + offset;
  if (to < 0 || static_cast<size_t>(to) > opened.data.size()) {
    return false;
  }
  opened.at = static_cast<size_t>(to);
  return true;
}

size_t ViewFiles::Tell(ui::FileHandle file) {
  const auto it = opened_.find(file);
  return it == opened_.end() ? 0 : it->second->at;
}

} // namespace apps::ui_host
