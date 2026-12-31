#pragma once
// An app's frame: the window, the UI engine, assets, the main loop, work off the UI thread, native
// file dialogs. Screens (Screen.h) are shown in it, one at a time.

#include "core/Localization.h"
#include "ui/ViewFiles.h"
#include "ui/WindowHost.h"

#include <atomic>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

namespace ui {
class Context;
class Element;
class ElementDocument;
} // namespace ui

namespace apps::ui_host {

class Screen;

struct AppOptions {
  std::string title;
  int width{1000};
  int height{720};
  /** Development: save the window as a PNG after `screenshotFrames` frames, then quit. */
  std::string screenshot;
  int screenshotFrames{30};
  /**
   * Development (PP_APPS_DEV_HOOKS): steps to drive the app, one per line — `click #id`,
   * `type <text>`, `enter` (Return in the focused field), `clear` (the focused field), `wait <frames>`,
   * `idle` (background work done), `answer <path>[|<path>…]` (the next file dialog's choice), `drop <path>[|<path>…]` (files dropped on the window), `sleep <ms>`,
   * `scroll #id`, `expect #id` (fails the run unless the screen shown has it), `expect-not #id` (fails it if so),
   * `expect-text #id <words>` (fails it unless that element is shown with the words in it), `expect-text-not
   * #id <words>` (fails it if so), `expect-disabled #id` and `expect-enabled #id` (fail it unless that control is
   * off, or on),
   * `clipboard <text>` (fails it unless the clipboard holds exactly that text), `shot <png>`, `quit`. A failed step
   * ends the run with exit code 1.
   */
  std::string script;
};

/** A file type a dialog offers: "Operation files", "json" (extensions separated by `;`). */
struct FileFilter {
  std::string name;
  std::string pattern;
};

/**
 * Files to open (pp-specs contracts/sharing/FILES.md): key cards, `.ppcard` (one saved before them is refused when
 * read); operation files, `.ppop` and the `.json` ones saved before them (still read).
 */
inline std::vector<FileFilter> keyCardFiles() { return {{i18n::tr("files.key_cards"), "ppcard"}}; }
inline std::vector<FileFilter> operationFiles() { return {{i18n::tr("files.operation_files"), "ppop;json"}}; }
/** Operation files to save. */
inline std::vector<FileFilter> newOperationFiles() { return {{i18n::tr("files.operation_files"), "ppop"}}; }

/** `path`'s extension without the dot, lower case. */
std::string fileExtension(const std::string &path);
/** Whether `path`'s extension is one of `filters`'. */
bool matchesFilters(const std::string &path, const std::vector<FileFilter> &filters);

class UiApp {
public:
  explicit UiApp(AppOptions options);
  ~UiApp();
  UiApp(const UiApp &) = delete;
  UiApp &operator=(const UiApp &) = delete;

  /** Take --screenshot <png> [--frames N] from the command line; the rest stay in `args`. */
  static AppOptions parseArgs(int argc, char **argv, AppOptions defaults, std::vector<std::string> &args);

  /** Open the window and start the UI engine; false (logged) when it cannot. */
  bool start();
  ui::Context *context() { return context_; }

  /**
   * A file under the app's assets: $PP_APPS_ASSETS, else the bundle's (packaged builds), else the
   * source tree's (development builds).
   */
  std::string assetPath(const std::string &relative) const;
  /** The apps' settings file, beside the vault's folder: one for every app on this computer. */
  static std::string settingsPath();
  /** The language the views were loaded in ("en", "zh-Hans"): the kept choice, else the system's (start). */
  const std::string &language() const { return language_; }
  /** The system's preferred locales, as SDL gives them ("zh-CN"), read at start. */
  const std::vector<std::string> &systemLocales() const { return systemLocales_; }

  /** Load assets/views/`view` (hidden). */
  ui::ElementDocument *loadView(const std::string &view);

  /** Show `screen` (hiding the one shown). */
  void show(Screen &screen);
  Screen *shown() const { return shown_; }

  /** Run `fn` on the UI thread, at the next frame (from any thread). */
  void post(std::function<void()> fn);
  /** Run `work` on a worker thread, then `done` on the UI thread. */
  void runInBackground(std::function<void()> work, std::function<void()> done);

  /** Ask for a file to open; `done` gets it, or nothing when cancelled. */
  void chooseFileToOpen(const std::vector<FileFilter> &filters, std::function<void(std::optional<std::string>)> done);
  /** Ask for one or more files to open; `done` gets them (none when cancelled). */
  void chooseFilesToOpen(const std::vector<FileFilter> &filters, std::function<void(std::vector<std::string>)> done);
  /** Ask where to save; `suggested` is where the dialog starts. */
  void chooseFileToSave(const std::vector<FileFilter> &filters, const std::string &suggested,
                        std::function<void(std::optional<std::string>)> done);

  /** Files dropped on the window: refused when one is not a regular file, else offered to the screen shown. */
  void dropFiles(const std::vector<std::string> &paths);

  /** Call `onIdle` once nobody has touched the app for `seconds` (again after the next touch). */
  /** Put `text` on the system clipboard, exactly as given; false when the system refused it. */
  bool copyText(const std::string &text);
  /**
   * Every view's click-to-copy values: a click on an element of class `fp` (a key's fingerprint, wherever a screen
   * shows one) copies its whole text and says "Copied" beside it for a moment. Screens only mark the element.
   */
  void copyClicked(ui::Element &element);
  void setIdleTimeout(int seconds, std::function<void()> onIdle);

  /** The main loop, until the window closes or quit(); the exit code. */
  int run();
  void quit() { running_ = false; }
  /** False once the app is closing: long background work stops early. */
  bool running() const { return running_; }

private:
  class DisabledGuard;
  class CopyOnClick;
  void drainPosted();
  std::optional<std::vector<std::string>> takeAnswer();
  /** Advance the development script; false once it quits. */
  bool stepScript();

  AppOptions options_;
  WindowHost host_;
  ui::Context *context_{nullptr};
  bool engineStarted_{false};
  std::atomic<bool> running_{true};
  Screen *shown_{nullptr};
  std::mutex postedMutex_;
  std::vector<std::function<void()>> posted_;
  int backgroundJobs_{0};
  std::vector<std::string> script_;
  size_t scriptLine_{0};
  int scriptWait_{0};
  bool scriptFailed_{false};
  std::vector<std::string> dialogAnswers_;
  /** The paths of a script's last `drop`, alive while its events wait in SDL's queue. */
  std::vector<std::string> scriptDrops_;
  int idleSeconds_{0};
  std::function<void()> onIdle_;
  bool idleFired_{false};
  std::unique_ptr<DisabledGuard> disabledGuard_;
  std::unique_ptr<CopyOnClick> copyOnClick_;
  /** The engine's files; set before it starts and kept until it shuts down. */
  ViewFiles viewFiles_;
  std::string language_ = "en";
  std::vector<std::string> systemLocales_;
};

} // namespace apps::ui_host
