#include "ui/UiApp.h"

#include "ui/Screen.h"

#include "core/AtomicFile.h"
#include "core/Localization.h"
#include "core/Vault.h"

#include <ui/base/SystemInterface.h>
#include <ui/core/Core.h>
#include <ui/dom/Context.h>
#include <ui/dom/Element.h>
#include <ui/dom/ElementDocument.h>
#include <ui/dom/Event.h>
#include <ui/dom/EventListener.h>

#include <SDL3/SDL.h>

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <thread>

namespace apps::ui_host {

namespace {

/** What a file dialog's callback carries back to the UI thread. */
struct DialogRequest {
  UiApp *app;
  std::function<void(std::vector<std::string>)> done;
  std::vector<FileFilter> filters;
  std::vector<SDL_DialogFileFilter> sdlFilters;
};

void dialogDone(void *userdata, const char *const *files, int) {
  auto *request = static_cast<DialogRequest *>(userdata);
  std::vector<std::string> chosen;
  for (size_t i = 0; files && files[i]; ++i) {
    chosen.emplace_back(files[i]);
  }
  request->app->post([request, chosen] {
    request->done(chosen);
    delete request;
  });
}

DialogRequest *newRequest(UiApp *app, const std::vector<FileFilter> &filters,
                          std::function<void(std::vector<std::string>)> done) {
  auto *request = new DialogRequest{app, std::move(done), filters, {}};
  for (const auto &filter : request->filters) {
    request->sdlFilters.push_back({filter.name.c_str(), filter.pattern.c_str()});
  }
  return request;
}

} // namespace

UiApp::UiApp(AppOptions options) : options_(std::move(options)) {}

UiApp::~UiApp() {
  if (context_) {
    ui::RemoveContext("main");
    context_ = nullptr;
  }
  if (engineStarted_) {
    ui::Shutdown();
  }
  host_.close();
}

AppOptions UiApp::parseArgs(int argc, char **argv, AppOptions defaults, std::vector<std::string> &args) {
  for (int i = 1; i < argc; ++i) {
    const std::string arg = argv[i];
    if (arg == "--screenshot" && i + 1 < argc) {
      defaults.screenshot = argv[++i];
    } else if (arg == "--frames" && i + 1 < argc) {
      defaults.screenshotFrames = std::atoi(argv[++i]);
#ifdef PP_APPS_DEV_HOOKS
    } else if (arg == "--script" && i + 1 < argc) {
      defaults.script = argv[++i];
#endif
    } else {
      args.push_back(arg);
    }
  }
  return defaults;
}

bool UiApp::start() {
  if (!host_.open(options_.title, options_.width, options_.height)) {
    return false;
  }
  // The catalog first: every view's file takes its words from it as the engine reads the file (ViewFiles).
  int count = 0;
  if (SDL_Locale **locales = SDL_GetPreferredLocales(&count)) {
    for (int i = 0; i < count; ++i) {
      systemLocales_.push_back(std::string(locales[i]->language) +
                              (locales[i]->country ? "-" + std::string(locales[i]->country) : ""));
    }
    SDL_free(locales);
  }
  language_ = i18n::resolveLanguage(i18n::keptLanguage(settingsPath()), systemLocales_);
  auto catalogOf = [this](const std::string &tag) -> pp::Roe<i18n::Texts> {
    auto json = readFile(assetPath("locales/" + tag + ".json"));
    return json ? i18n::readCatalog(json.value(), tag) : pp::Roe<i18n::Texts>(json.error());
  };
  auto english = catalogOf("en");
  if (!english) {
    SDL_Log("Cannot read the English catalog: %s", english.error().message.c_str());
    return false;
  }
  i18n::Texts chosen;
  if (language_ != "en") {
    if (auto texts = catalogOf(language_)) {
      chosen = std::move(texts.value());
    } else {
      SDL_Log("Cannot read the %s catalog, so English: %s", language_.c_str(), texts.error().message.c_str());
      language_ = "en";
    }
  }
  i18n::useCatalog(i18n::Catalog(language_, std::move(chosen), std::move(english.value())));
  ui::SetFileInterface(&viewFiles_);
  ui::SetSystemInterface(host_.systemInterface());
  ui::SetRenderInterface(host_.renderInterface());
  if (!ui::Initialise()) {
    SDL_Log("Cannot start the UI engine");
    return false;
  }
  engineStarted_ = true;
  host_.setDropHandler([this](std::vector<std::string> paths) { dropFiles(paths); });
  // Lato for the words; Noto Sans Mono for what a person compares character by character (hashes, fingerprints);
  // Noto Sans SC for the glyphs those lack (Chinese), as a fallback face, so Latin text stays in Lato.
  for (const char *font : {"fonts/LatoLatin-Regular.ttf", "fonts/NotoSansMono-Regular.ttf"}) {
    if (!ui::LoadFontFace(assetPath(font))) {
      SDL_Log("Cannot load the font %s", assetPath(font).c_str());
      return false;
    }
  }
  if (!ui::LoadFontFace(assetPath("fonts/NotoSansSC-Regular.otf"), /*fallback_face=*/true)) {
    SDL_Log("Cannot load the font %s", assetPath("fonts/NotoSansSC-Regular.otf").c_str());
    return false;
  }
  int width = 0;
  int height = 0;
  SDL_GetWindowSizeInPixels(host_.window(), &width, &height);
  context_ = ui::CreateContext("main", {width, height});
  if (!context_) {
    SDL_Log("Cannot create the UI context");
    return false;
  }
  context_->SetDensityIndependentPixelRatio(host_.densityRatio());
#ifdef PP_APPS_DEV_HOOKS
  if (!options_.script.empty()) {
    std::ifstream in(options_.script);
    for (std::string line; std::getline(in, line);) {
      if (!line.empty() && line.front() != '#') {
        script_.push_back(line);
      }
    }
  }
#endif
  return true;
}

std::string UiApp::settingsPath() {
  return (std::filesystem::path(Vault::defaultDir()).parent_path() / "settings.json").string();
}

std::string UiApp::assetPath(const std::string &relative) const {
  namespace fs = std::filesystem;
  if (const char *dir = std::getenv("PP_APPS_ASSETS"); dir && *dir) {
    return (fs::path(dir) / relative).string();
  }
  if (const char *base = SDL_GetBasePath()) {
    // A macOS bundle's Resources/assets; on Linux the package's share/ — the wallet's package carries
    // its own copy, the others share one.
    const std::vector<fs::path> places = {
        fs::path(base) / "assets",
        fs::path(base) / ".." / "share" / "pp-ledger-wallet" / "assets",
        fs::path(base) / ".." / "share" / "pp-ledger-apps" / "assets"};
    for (const auto &bundled : places) {
      std::error_code ec;
      if (fs::exists(bundled / relative, ec)) {
        return (bundled / relative).string();
      }
    }
  }
  return (fs::path(PP_APPS_ASSETS_DIR) / relative).string();
}

/**
 * A button is a plain element here, not a form control: its `disabled` attribute neither stops a click nor sets
 * `:disabled`. One listener on every view, ahead of the button's own (capture phase), stops a click on a button that
 * has it, so `data-attrif-disabled` means off; the theme styles `button[disabled]`.
 */
class UiApp::DisabledGuard : public ui::EventListener {
public:
  void ProcessEvent(ui::Event &event) override {
    for (ui::Element *at = event.GetTargetElement(); at; at = at->GetParentNode()) {
      if (at->GetTagName() == "button") {
        if (at->HasAttribute("disabled")) {
          event.StopImmediatePropagation();
        }
        return;
      }
    }
  }
};

/** One listener on every view: a click inside an element of class `fp` copies it (UiApp::copyClicked). */
class UiApp::CopyOnClick : public ui::EventListener {
public:
  explicit CopyOnClick(UiApp &app) : app_(app) {}
  void ProcessEvent(ui::Event &event) override {
    for (ui::Element *at = event.GetTargetElement(); at; at = at->GetParentNode()) {
      if (at->IsClassSet("fp")) {
        app_.copyClicked(*at);
        return;
      }
    }
  }

private:
  UiApp &app_;
};

ui::ElementDocument *UiApp::loadView(const std::string &view) {
  ui::ElementDocument *document = context_->LoadDocument(assetPath("views/" + view));
  if (!document) {
    SDL_Log("Cannot load the view %s", view.c_str());
    return nullptr;
  }
  if (!disabledGuard_) {
    disabledGuard_ = std::make_unique<DisabledGuard>();
    copyOnClick_ = std::make_unique<CopyOnClick>(*this);
  }
  document->AddEventListener("click", disabledGuard_.get(), true);
  document->AddEventListener("click", copyOnClick_.get());
  return document;
}

void UiApp::copyClicked(ui::Element &element) {
  // The whole value as the element holds it, whatever the screen shortens it to.
  std::string text = element.GetInnerRML();
  const auto first = text.find_first_not_of(" \t\n");
  const auto last = text.find_last_not_of(" \t\n");
  text = first == std::string::npos ? "" : text.substr(first, last - first + 1);
  ui::ElementDocument *document = element.GetOwnerDocument();
  if (text.empty() || !document) {
    return;
  }
  const bool copied = copyText(text);
  // "Copied" (or why not) just under the value, for a moment.
  ui::ElementPtr made = document->CreateElement("div");
  made->SetClass("copied-tip", true);
  made->SetId("copied-tip");
  made->SetInnerRML(copied ? "Copied" : "Not copied");
  const ui::Vector2f at = element.GetAbsoluteOffset(ui::BoxArea::Border) - document->GetAbsoluteOffset(ui::BoxArea::Content);
  made->SetProperty("left", std::to_string(static_cast<int>(at.x)) + "px");
  made->SetProperty("top",
                    std::to_string(static_cast<int>(at.y + element.GetBox().GetSize(ui::BoxArea::Border).y) + 2) + "px");
  ui::Element *tip = document->AppendChild(std::move(made));
  runInBackground([] { SDL_Delay(1200); },
                  [document, tip] {
                    if (tip->GetParentNode() == document) {
                      document->RemoveChild(tip);
                    }
                  });
}

void UiApp::show(Screen &screen) {
  if (shown_ == &screen) {
    screen.willShow();
    return;
  }
  if (shown_ && shown_->document()) {
    shown_->document()->Hide();
  }
  shown_ = &screen;
  screen.willShow();
  if (screen.document()) {
    screen.document()->Show();
  }
}

void UiApp::post(std::function<void()> fn) {
  {
    std::lock_guard lock(postedMutex_);
    posted_.push_back(std::move(fn));
  }
  SDL_Event wake{};
  wake.type = SDL_EVENT_USER;
  SDL_PushEvent(&wake);
}

void UiApp::drainPosted() {
  std::vector<std::function<void()>> pending;
  {
    std::lock_guard lock(postedMutex_);
    pending.swap(posted_);
  }
  for (auto &fn : pending) {
    fn();
  }
}

void UiApp::runInBackground(std::function<void()> work, std::function<void()> done) {
  ++backgroundJobs_;
  std::thread([this, work = std::move(work), done = std::move(done)]() mutable {
    work();
    post([this, done = std::move(done)] {
      --backgroundJobs_;
      done();
    });
  }).detach();
}

namespace {

/** What a script line names: "#id" (or a bare id), or ".class" for the first visible element with that class. */
ui::Element *scriptTarget(ui::ElementDocument *document, const std::string &what) {
  if (!document || what.empty()) {
    return nullptr;
  }
  if (what.front() == '.') {
    ui::ElementList found;
    document->QuerySelectorAll(found, what);
    for (ui::Element *element : found) {
      if (element->IsVisible(true)) {
        return element;
      }
    }
    return nullptr;
  }
  return document->GetElementById(what.substr(what.front() == '#'));
}

/** A development script's "a|b" as its files. */
std::vector<std::string> splitPaths(const std::string &answer) {
  std::vector<std::string> files;
  for (size_t start = 0;;) {
    const size_t bar = answer.find('|', start);
    files.push_back(answer.substr(start, bar - start));
    if (bar == std::string::npos) {
      break;
    }
    start = bar + 1;
  }
  return files;
}

} // namespace

/** A development script's answer to the next dialog, if it gave one. */
std::optional<std::vector<std::string>> UiApp::takeAnswer() {
  if (dialogAnswers_.empty()) {
    return std::nullopt;
  }
  const std::string answer = dialogAnswers_.front();
  dialogAnswers_.erase(dialogAnswers_.begin());
  return splitPaths(answer);
}

std::string fileExtension(const std::string &path) {
  std::string extension = std::filesystem::path(path).extension().string();
  if (!extension.empty()) {
    extension.erase(0, 1);
  }
  std::transform(extension.begin(), extension.end(), extension.begin(), [](unsigned char c) { return std::tolower(c); });
  return extension;
}

bool matchesFilters(const std::string &path, const std::vector<FileFilter> &filters) {
  const std::string extension = fileExtension(path);
  for (const auto &filter : filters) {
    for (size_t start = 0; start <= filter.pattern.size();) {
      const size_t end = std::min(filter.pattern.find(';', start), filter.pattern.size());
      if (filter.pattern.substr(start, end - start) == extension) {
        return true;
      }
      start = end + 1;
    }
  }
  return false;
}

void UiApp::dropFiles(const std::vector<std::string> &paths) {
  if (!shown_ || paths.empty()) {
    return;
  }
  for (const auto &path : paths) {
    std::error_code ec;
    // symlink_status: a link is refused, not followed.
    if (!std::filesystem::is_regular_file(std::filesystem::symlink_status(path, ec)) || ec) {
      shown_->dropRefused(std::filesystem::path(path).filename().string() + " is not a file this page can take.");
      return;
    }
  }
  if (const std::string reason = shown_->acceptDroppedFiles(paths); !reason.empty()) {
    shown_->dropRefused(reason);
  }
}

void UiApp::chooseFilesToOpen(const std::vector<FileFilter> &filters,
                              std::function<void(std::vector<std::string>)> done) {
  if (auto answer = takeAnswer()) {
    post([done = std::move(done), files = *answer] { done(files); });
    return;
  }
  auto *request = newRequest(this, filters, std::move(done));
  SDL_ShowOpenFileDialog(dialogDone, request, host_.window(), request->sdlFilters.data(),
                         static_cast<int>(request->sdlFilters.size()), nullptr, true);
}

void UiApp::chooseFileToOpen(const std::vector<FileFilter> &filters,
                             std::function<void(std::optional<std::string>)> done) {
  auto first = [done = std::move(done)](std::vector<std::string> files) {
    done(files.empty() ? std::nullopt : std::optional<std::string>(files.front()));
  };
  if (auto answer = takeAnswer()) {
    post([first = std::move(first), files = *answer] { first(files); });
    return;
  }
  auto *request = newRequest(this, filters, std::move(first));
  SDL_ShowOpenFileDialog(dialogDone, request, host_.window(), request->sdlFilters.data(),
                         static_cast<int>(request->sdlFilters.size()), nullptr, false);
}

void UiApp::chooseFileToSave(const std::vector<FileFilter> &filters, const std::string &suggested,
                             std::function<void(std::optional<std::string>)> done) {
  auto first = [done = std::move(done)](std::vector<std::string> files) {
    done(files.empty() ? std::nullopt : std::optional<std::string>(files.front()));
  };
  if (auto answer = takeAnswer()) {
    post([first = std::move(first), files = *answer] { first(files); });
    return;
  }
  auto *request = newRequest(this, filters, std::move(first));
  SDL_ShowSaveFileDialog(dialogDone, request, host_.window(), request->sdlFilters.data(),
                         static_cast<int>(request->sdlFilters.size()),
                         suggested.empty() ? nullptr : suggested.c_str());
}

namespace {

std::atomic<uint64_t> g_lastTouchMs{0};

bool noteTouch(void *, SDL_Event *event) {
  switch (event->type) {
  case SDL_EVENT_KEY_DOWN:
  case SDL_EVENT_TEXT_INPUT:
  case SDL_EVENT_MOUSE_MOTION:
  case SDL_EVENT_MOUSE_BUTTON_DOWN:
  case SDL_EVENT_MOUSE_WHEEL:
  case SDL_EVENT_FINGER_DOWN:
    g_lastTouchMs = SDL_GetTicks();
    break;
  default:
    break;
  }
  return true;
}

} // namespace

bool UiApp::copyText(const std::string &text) {
  ui::SystemInterface *system = ui::GetSystemInterface();
  if (!system) {
    return false;
  }
  system->SetClipboardText(text);
  ui::String held;
  system->GetClipboardText(held);
  return held == text;
}

void UiApp::setIdleTimeout(int seconds, std::function<void()> onIdle) {
  idleSeconds_ = seconds;
  onIdle_ = std::move(onIdle);
  g_lastTouchMs = SDL_GetTicks();
  SDL_AddEventWatch(noteTouch, nullptr);
}

bool UiApp::stepScript() {
  if (scriptWait_ > 0) {
    --scriptWait_;
    return true;
  }
  while (scriptLine_ < script_.size()) {
    const std::string line = script_[scriptLine_];
    const auto space = line.find(' ');
    const std::string verb = line.substr(0, space);
    const std::string rest = space == std::string::npos ? "" : line.substr(space + 1);
    if (verb == "idle" && backgroundJobs_ > 0) {
      return true; // again next frame
    }
    ++scriptLine_;
    if (verb == "wait") {
      scriptWait_ = std::atoi(rest.c_str());
      return true;
    } else if (verb == "click") {
      ui::Element *element =
          scriptTarget(shown_ ? shown_->document() : nullptr, rest);
      if (!element) {
        SDL_Log("script: no element %s", rest.c_str());
        scriptFailed_ = true;
        return false;
      }
      element->ScrollIntoView(false); // as a person scrolls to it
      context_->Update();
      const ui::Vector2f at =
          element->GetAbsoluteOffset(ui::BoxArea::Border) + element->GetBox().GetSize(ui::BoxArea::Border) / 2.0f;
      context_->ProcessMouseMove(static_cast<int>(at.x), static_cast<int>(at.y), 0);
      context_->ProcessMouseButtonDown(0, 0);
      context_->ProcessMouseButtonUp(0, 0);
      scriptWait_ = 2;
      return true;
    } else if (verb == "expect") {
      ui::Element *element =
          scriptTarget(shown_ ? shown_->document() : nullptr, rest);
      if (!element || !element->IsVisible(true)) {
        SDL_Log("script: expected %s on the screen shown", rest.c_str());
        scriptFailed_ = true;
        return false;
      }
    } else if (verb == "expect-not") { // fails the run when the screen shown has it, visible
      ui::Element *element =
          scriptTarget(shown_ ? shown_->document() : nullptr, rest);
      if (element && element->IsVisible(true)) {
        SDL_Log("script: did not expect %s on the screen shown", rest.c_str());
        scriptFailed_ = true;
        return false;
      }
    } else if (verb == "expect-disabled" || verb == "expect-enabled") { // a control on the screen shown, off or on
      const bool wanted = verb == "expect-disabled";
      ui::Element *element =
          scriptTarget(shown_ ? shown_->document() : nullptr, rest);
      if (!element || element->HasAttribute("disabled") != wanted) {
        SDL_Log(element ? (wanted ? "script: expected %s off" : "script: expected %s on")
                        : "script: no element %s",
                rest.c_str());
        scriptFailed_ = true;
        return false;
      }
    } else if (verb == "expect-text" || verb == "expect-text-not") { // `#id words`: shown in that element, or not
      const bool wanted = verb == "expect-text";
      const size_t space = rest.find(' ');
      std::string id = rest.substr(0, space);
      const std::string words = space == std::string::npos ? std::string() : rest.substr(space + 1);
      if (!id.empty() && id.front() == '#') {
        id.erase(0, 1);
      }
      if (words.empty()) {
        SDL_Log("script: %s names no words", verb.c_str());
        scriptFailed_ = true;
        return false;
      }
      ui::Element *element = shown_ && shown_->document() ? shown_->document()->GetElementById(id) : nullptr;
      const bool shows = element && element->IsVisible(true) && element->GetInnerRML().find(words) != ui::String::npos;
      if (shows != wanted) {
        SDL_Log(wanted ? "script: expected \"%s\" in %s" : "script: did not expect \"%s\" in %s", words.c_str(),
                id.c_str());
        scriptFailed_ = true;
        return false;
      }
    } else if (verb == "clipboard") { // the clipboard holds exactly the rest of the line
      ui::String held;
      if (ui::SystemInterface *system = ui::GetSystemInterface()) {
        system->GetClipboardText(held);
      }
      if (held != rest) {
        SDL_Log("script: the clipboard holds \"%s\", not \"%s\"", held.c_str(), rest.c_str());
        scriptFailed_ = true;
        return false;
      }
    } else if (verb == "scroll") {
      if (ui::Element *element = scriptTarget(shown_ ? shown_->document() : nullptr, rest)) {
        element->ScrollIntoView(false);
      }
    } else if (verb == "sleep") {
      SDL_Delay(static_cast<Uint32>(std::atoi(rest.c_str())));
      return true;
    } else if (verb == "clear") { // empty the focused field: select all, delete
      context_->ProcessKeyDown(ui::Input::KI_A, ui::Input::KM_CTRL);
      context_->ProcessKeyDown(ui::Input::KI_BACK, 0);
    } else if (verb == "enter") {
      context_->ProcessKeyDown(ui::Input::KI_RETURN, 0);
      context_->ProcessKeyUp(ui::Input::KI_RETURN, 0);
    } else if (verb == "type") {
      context_->ProcessTextInput(rest);
    } else if (verb == "answer") {
      dialogAnswers_.push_back(rest);
    } else if (verb == "drop") {
      // As the window gets them: a batch of SDL drop events, taken by WindowHost on the next frame.
      scriptDrops_ = splitPaths(rest);
      SDL_Event event{};
      event.type = SDL_EVENT_DROP_BEGIN;
      SDL_PushEvent(&event);
      for (const auto &path : scriptDrops_) {
        event = SDL_Event{};
        event.type = SDL_EVENT_DROP_FILE;
        event.drop.data = path.c_str(); // kept in scriptDrops_ until the next drop
        SDL_PushEvent(&event);
      }
      event = SDL_Event{};
      event.type = SDL_EVENT_DROP_COMPLETE;
      SDL_PushEvent(&event);
    } else if (verb == "shot") {
      context_->Update();
      host_.beginFrame();
      context_->Render();
      host_.endFrame();
      if (!host_.saveFrame(rest)) {
        SDL_Log("script: cannot save %s", rest.c_str());
      }
      host_.presentFrame();
    } else if (verb == "quit") {
      return false;
    }
  }
  return true;
}

int UiApp::run() {
  int frames = 0;
  while (running_) {
    if (!script_.empty() && !stepScript()) {
      running_ = false;
      while (backgroundJobs_ > 0) { // let workers see it and finish
        SDL_Delay(10);
        drainPosted();
      }
      return scriptFailed_ ? 1 : 0;
    }
    // Sleep until something happens, unless the UI animates, a screenshot is due or a script runs.
    const bool idle = options_.screenshot.empty() && script_.empty() && context_->GetNextUpdateDelay() > 0.1;
    if (!host_.processEvents(context_, idle)) {
      break;
    }
    drainPosted();
    if (onIdle_) {
      const bool idleNow = SDL_GetTicks() - g_lastTouchMs.load() > static_cast<uint64_t>(idleSeconds_) * 1000;
      if (idleNow && !idleFired_) {
        onIdle_();
      }
      idleFired_ = idleNow;
    }
    context_->Update();
    host_.beginFrame();
    context_->Render();
    host_.endFrame();
    if (!options_.screenshot.empty() && ++frames >= options_.screenshotFrames && backgroundJobs_ == 0) {
      const bool saved = host_.saveFrame(options_.screenshot);
      host_.presentFrame();
      return saved ? 0 : 1;
    }
    host_.presentFrame();
  }
  running_ = false;
  // A worker may still post: let it finish before the app goes.
  while (backgroundJobs_ > 0) {
    SDL_Delay(10);
    drainPosted();
  }
  return 0;
}

} // namespace apps::ui_host
