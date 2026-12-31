#pragma once

#include <ui/base/FileInterface.h>

#include <map>
#include <memory>
#include <string>

namespace apps::ui_host {

/**
 * The UI engine's files: a view's file (.rml, its templates too) is read whole and given to the engine through
 * i18n::localizeView, so its {{i18n:key}} tokens are the catalog's text before the view is parsed; every other file
 * (styles, fonts, images) is read as it is. Text a model binds later never passes through here.
 */
class ViewFiles : public ui::FileInterface {
public:
  ui::FileHandle Open(const ui::String &path) override;
  void Close(ui::FileHandle file) override;
  size_t Read(void *buffer, size_t size, ui::FileHandle file) override;
  bool Seek(ui::FileHandle file, long offset, int origin) override;
  size_t Tell(ui::FileHandle file) override;

private:
  struct Opened {
    std::string data;
    size_t at = 0;
  };
  std::map<ui::FileHandle, std::unique_ptr<Opened>> opened_;
};

} // namespace apps::ui_host
