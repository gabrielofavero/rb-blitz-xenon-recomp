// SPDX-License-Identifier: GPL-2.0-only
#include "platform/desktop_portable_setup.h"

#include <SDL3/SDL.h>
#include <rex/platform/file.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <exception>
#include <future>
#include <initializer_list>
#include <memory>
#include <string>
#include <thread>
#include <vector>

#include "fs/path_policy.h"
#include "import_session.h"
#include "localization/format.h"
#include "platform/desktop_portable_paths.h"
#include "settings/paths.h"

namespace rb_blitz::platform {
namespace {

namespace disk = std::filesystem;
namespace setup = installer::ios;
using installer::portable::ImportCallbacks;
using localization::Format;
using localization::Text;

enum Action {
  kCancel = -1, kContinue, kFile, kFolder, kSaves, kDlc, kDefaults,
  kDownload, kSkip, kRetry,
};

int Prompt(std::string_view title, std::string_view body,
           std::initializer_list<std::pair<int, std::string_view>> choices,
           SDL_MessageBoxFlags flags = SDL_MESSAGEBOX_INFORMATION) {
  std::vector<SDL_MessageBoxButtonData> buttons;
  for (const auto& [id, label] : choices) {
    const SDL_MessageBoxButtonFlags focus = id == kCancel
        ? SDL_MESSAGEBOX_BUTTON_ESCAPEKEY_DEFAULT : 0;
    buttons.push_back({focus, id, label.data()});
  }
  const std::string title_text(title), body_text(body);
  const SDL_MessageBoxData dialog{flags, nullptr, title_text.c_str(), body_text.c_str(),
      static_cast<int>(buttons.size()), buttons.data(), nullptr};
  int selected = kCancel;
  if (!SDL_ShowMessageBox(&dialog, &selected)) SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "%s", SDL_GetError());
  return selected;
}

void Alert(std::string_view message) {
  Prompt(Text("recomp.setup.welcome"), message, {{kCancel, Text("recomp.setup.close")}},
         SDL_MESSAGEBOX_ERROR);
}

disk::path Pick(bool folder) {
  struct Selection { disk::path path; std::string error; };
  std::promise<Selection> result;
  auto selection = result.get_future();
  const auto complete = +[](void* context, const char* const* files, int) {
    auto& promise = *static_cast<std::promise<Selection>*>(context);
    if (!files) promise.set_value({{}, SDL_GetError()});
    else if (*files) promise.set_value({disk::path(std::u8string(
        reinterpret_cast<const char8_t*>(*files))), {}});
    else promise.set_value({});
  };
  if (folder) SDL_ShowOpenFolderDialog(complete, &result, nullptr, nullptr, false);
  else SDL_ShowOpenFileDialog(complete, &result, nullptr, nullptr, 0, nullptr, false);
  // Cocoa and portals deliver the callback while the main thread pumps events.
  while (selection.wait_for(std::chrono::milliseconds(0)) != std::future_status::ready) {
    SDL_PumpEvents();
    SDL_Delay(10);
  }
  const auto picked = selection.get();
  if (!picked.error.empty()) Alert(picked.error);
  return picked.path;
}

enum class WorkResult { kDone, kFailed, kCanceled };

template <typename Work>
WorkResult WithProgress(std::string_view title, Work work, std::string* error) {
  const std::string title_text(title);
  const std::unique_ptr<SDL_Window, decltype(&SDL_DestroyWindow)> window(
      SDL_CreateWindow(title_text.c_str(), 520, 96, SDL_WINDOW_HIGH_PIXEL_DENSITY), SDL_DestroyWindow);
  if (!window || !SDL_GetWindowSurface(window.get())) {
    *error = Format("recomp.setup.desktop.progress_error", SDL_GetError());
    return WorkResult::kFailed;
  }
  const auto window_id = SDL_GetWindowID(window.get());
  std::atomic<int> percent{0};
  std::atomic<bool> done{false};
  bool success = false;
  std::jthread worker([&](std::stop_token stop) {
    try {
      ImportCallbacks callbacks;
      callbacks.cancelled = [stop] { return stop.stop_requested(); };
      callbacks.progress = [&](int value, std::string_view) { percent.store(std::clamp(value, 0, 100)); };
      callbacks.translate = static_cast<std::string_view (*)(std::string_view)>(Text);
      success = work(callbacks);
    } catch (const std::exception& exception) {
      *error = exception.what();
    }
    done.store(true);
  });

  int shown = -1;
  while (!done.load()) {
    SDL_Event event;
    while (SDL_PollEvent(&event)) {
      if (event.type == SDL_EVENT_QUIT ||
          (event.type == SDL_EVENT_WINDOW_CLOSE_REQUESTED && event.window.windowID == window_id) ||
          (event.type == SDL_EVENT_KEY_DOWN && event.key.windowID == window_id &&
           event.key.key == SDLK_ESCAPE)) {
        worker.request_stop();
        SDL_SetWindowTitle(window.get(), Text("recomp.setup.canceling").data());
      }
    }
    const int current = percent.load();
    if (shown != current && !worker.get_stop_token().stop_requested()) {
      const auto label = title_text + " " + std::to_string(current) + "%";
      SDL_SetWindowTitle(window.get(), label.c_str());
      shown = current;
    }
    if (SDL_Surface* surface = SDL_GetWindowSurface(window.get())) {
      const int inset = surface->w / 20;
      const SDL_Rect track{inset, surface->h * 2 / 5, surface->w - 2 * inset, surface->h / 5};
      const SDL_Rect fill{track.x, track.y, track.w * current / 100, track.h};
      SDL_FillSurfaceRect(surface, nullptr, SDL_MapSurfaceRGB(surface, 13, 16, 34));
      SDL_FillSurfaceRect(surface, &track, SDL_MapSurfaceRGB(surface, 58, 67, 98));
      SDL_FillSurfaceRect(surface, &fill, SDL_MapSurfaceRGB(surface, 106, 203, 255));
      SDL_UpdateWindowSurface(window.get());
    }
    SDL_Delay(16);
  }
  worker.join();
  if (success) return WorkResult::kDone;
  return worker.get_stop_token().stop_requested() ? WorkResult::kCanceled : WorkResult::kFailed;
}

bool Retry(std::string_view message) {
  return Prompt(Text("recomp.setup.welcome"), message,
      {{kRetry, Text("recomp.setup.retry")}, {kCancel, Text("recomp.setup.cancel")}},
      SDL_MESSAGEBOX_ERROR) == kRetry;
}

std::string StorePath(const disk::path& root, const disk::path& path) {
  std::error_code error;
  if (fs::IsSameOrInside(path, root)) {
    const auto relative = disk::relative(path, root, error);
    if (!error && !relative.empty()) return DesktopPathText(relative);
  }
  return DesktopPathText(path);
}

bool ConfigureFolders(const disk::path& data, const disk::path& file) {
  auto loaded = settings::LoadPathFile(file);
  if (loaded.status == settings::PathFileResult::Status::kMalformed) {
    Alert(loaded.error);
    return false;
  }
  auto& paths = loaded.paths;
  for (;;) {
    const auto saves = settings::ResolvePathValue(paths.user_data_root, file, data / "saves");
    const auto local = data / "DLCs";
    const auto dlc = settings::ResolvePathValue(paths.dlc_root, file, local);
    const auto downloads = rex::platform::IsDirectoryWritable(dlc) ? dlc : local;
    const auto details = Format("recomp.setup.desktop.folders",
        DesktopPathText(saves), DesktopPathText(dlc), DesktopPathText(downloads));
    const int action = Prompt(Text("recomp.setup.desktop.folders_title"), details,
        {{kContinue, Text("recomp.setup.continue")}, {kSaves, Text("recomp.setup.desktop.change_saves")},
         {kDlc, Text("recomp.setup.desktop.change_dlc")}, {kDefaults, Text("recomp.setup.desktop.default_folders")},
         {kCancel, Text("recomp.setup.cancel")}});
    if (action == kCancel) return false;
    if (action == kDefaults) { paths = {}; continue; }
    if (action == kContinue) {
      std::string error;
      std::error_code code;
      if (fs::IsSameOrInside(saves, data / "game")) {
        Alert(Format("recomp.setup.desktop.invalid_folder", DesktopPathText(saves)));
        continue;
      }
      if (paths.user_data_root.empty()) disk::create_directories(saves, code);
      if (code || !rex::platform::IsDirectoryWritable(saves)) {
        Alert(Format("recomp.setup.desktop.invalid_folder", DesktopPathText(saves)));
        continue;
      }
      if (settings::SavePathFile(file, paths, &error)) return true;
      Alert(error);
      continue;
    }
    const auto selected = Pick(true);
    if (selected.empty()) continue;
    std::error_code code;
    if (fs::IsSameOrInside(selected, data / "game") ||
        !disk::is_directory(selected, code)) {
      Alert(Format("recomp.setup.desktop.invalid_folder", DesktopPathText(selected)));
      continue;
    }
    if (action == kSaves) paths.user_data_root = StorePath(data, selected);
    else paths.dlc_root = StorePath(data, selected);
  }
}

bool ImportBase(setup::ImportSession& session) {
  if (session.BaseReady()) return true;
  for (;;) {
    const int choice = Prompt(Text("recomp.setup.welcome"),
        Format("recomp.setup.desktop.import", DesktopPathText(session.GameRoot())),
        {{kFile, Text("recomp.setup.choose_game_file")}, {kFolder, Text("recomp.setup.choose_game_folder")},
         {kCancel, Text("recomp.setup.cancel")}});
    if (choice == kCancel) return false;
    const auto source = Pick(choice == kFolder);
    if (source.empty()) continue;
    std::string error;
    const auto status = WithProgress(Text("recomp.setup.importing_game"),
        [&](const ImportCallbacks& callbacks) { return session.ImportSource(source, callbacks, &error); }, &error);
    if (status == WorkResult::kDone) return true;
    if (status == WorkResult::kFailed && !Retry(Format("recomp.setup.import_failed", error))) return false;
    if (status == WorkResult::kCanceled) return false;
  }
}

bool FinishSetup(setup::ImportSession& session) {
  for (;;) {
    const int choice = Prompt(Text("recomp.setup.ultimate_offer_title"), Text("recomp.setup.ultimate_offer_detail"),
        {{kDownload, Text("recomp.setup.download_ultimate")}, {kFile, Text("recomp.setup.choose_ultimate_zip")},
         {kFolder, Text("recomp.setup.choose_ultimate_folder")}, {kSkip, Text("recomp.setup.skip_ultimate")},
         {kCancel, Text("recomp.setup.cancel")}});
    if (choice == kCancel) return false;
    if (choice == kSkip && session.Ready()) return true;
    disk::path source;
    auto mode = setup::UltimateChoice::kSkip;
    if (choice == kDownload) mode = setup::UltimateChoice::kDownload;
    if (choice == kFile || choice == kFolder) {
      source = Pick(choice == kFolder);
      if (source.empty()) continue;
      mode = setup::UltimateChoice::kLocal;
    }
    std::string warning, error;
    const auto status = WithProgress(Text(choice == kSkip ? "recomp.setup.checking_setup"
                                                          : "recomp.setup.windows.install_ultimate"),
        [&](const ImportCallbacks& callbacks) {
          return session.Finish(mode, source, callbacks, &warning, &error);
        }, &error);
    if (status == WorkResult::kFailed && !Retry(Format("recomp.setup.ultimate_install_failed", error))) return false;
    if (status == WorkResult::kCanceled) return false;
    if (!warning.empty()) {
      Prompt(Text("recomp.setup.ultimate_offer_title"), warning, {{kCancel, Text("recomp.setup.close")}},
             SDL_MESSAGEBOX_WARNING);
    }
    if (status == WorkResult::kDone) return true;
  }
}

}  // namespace

std::optional<bool> RunDesktopPortableSetup(const disk::path& data, bool configure) {
  auto config = setup::EmbeddedImportSessionConfig();
  config.marker_name = ".desktop-import-v1";
  config.marker_magic = "rb-blitz-desktop-import";
  const auto game = data / "game";
  const auto path_file = data / settings::kPathFileName;
  setup::ImportSession session(game, std::move(config));
  const bool recovery = installer::portable::ImportNeedsRecovery(game) ||
                        installer::portable::ImportNeedsRecovery(game / "ultimate");
  const bool cached = !recovery && session.OpenCached();
  const auto paths = settings::LoadPathFile(path_file);
  const auto saves = settings::ResolvePathValue(paths.paths.user_data_root, path_file, {});
  const bool bad_saves = !saves.empty() && (fs::IsSameOrInside(saves, game) ||
                                            !rex::platform::IsDirectoryWritable(saves));
  configure = configure || bad_saves || paths.status == settings::PathFileResult::Status::kMalformed;
  if (cached && !configure) return session.Choice() != setup::UltimateChoice::kSkip;

  if (!SDL_InitSubSystem(SDL_INIT_VIDEO)) {
    Alert(SDL_GetError());
    return std::nullopt;
  }
  struct VideoLifetime { ~VideoLifetime() { SDL_QuitSubSystem(SDL_INIT_VIDEO); } } video;
  std::error_code status_error;
  if (!cached && (recovery || disk::exists(game, status_error) || status_error)) {
    std::string error;
    const auto status = WithProgress(Text("recomp.setup.checking_import"),
        [&](const ImportCallbacks& callbacks) {
          session.Open(&error);
          return !callbacks.cancelled();
        }, &error);
    if (status != WorkResult::kDone) {
      if (status == WorkResult::kFailed) Alert(error);
      return std::nullopt;
    }
  }
  if ((configure || !session.Ready()) && !ConfigureFolders(data, path_file)) return std::nullopt;
  if (!ImportBase(session)) return std::nullopt;
  if ((!session.Ready() || (configure && session.Choice() == setup::UltimateChoice::kSkip)) &&
      !FinishSetup(session)) return std::nullopt;
  return session.Choice() != setup::UltimateChoice::kSkip;
}

}  // namespace rb_blitz::platform
