// SPDX-License-Identifier: GPL-2.0-only
// Ultimate's existing results button calls Rnd::ScreenDumpUnique (82205C88).
// Replace the guest texture/file route with the presenter's guest-image capture,
// shared by D3D12 and Vulkan. No desktop pixels or host overlays are captured.
#include "hooks/screenshots.h"
#include "fs/screenshots.h"

#include <rex/ppc/hook.h>
#include <rex/kernel/title_runtime.h>
#include <rex/gpu/graphics_presentation.h>
#include <rex/path_settings.h>
#include <rex/memory/endian.h>
#include <rex/memory/mapped_ptr.h>

#if defined(_WIN32) && !defined(RB_BLITZ_XBOX_UWP)
#include "fs/atomic_file.h"

#include <charconv>
#include <cstdlib>
#include <fstream>
#include <memory>
#include <string_view>
#endif

#if defined(RB_BLITZ_IOS) || defined(RB_BLITZ_ANDROID)
#include "localization/catalog.h"
#include "platform/screenshot_library.h"
#include "ui/notifications.h"

#include <atomic>
#include <chrono>
#endif

REX_EXTERN(__imp__sub_82205C88);

namespace rb_blitz::screenshots {
namespace {
rex::kernel::TitleRuntime* g_runtime = nullptr;
#if defined(RB_BLITZ_IOS) || defined(RB_BLITZ_ANDROID)
std::atomic_bool g_saving = false;

void LibrarySaveFinished(platform::ScreenshotSaveResult result) {
  using platform::ScreenshotSaveResult;
  const bool success = result == ScreenshotSaveResult::kSaved;
  const auto text = [](std::string_view key) { return std::string(localization::Text(key)); };
#if defined(RB_BLITZ_IOS)
  constexpr auto destination = "recomp.results.screenshot_in_photos";
#else
  constexpr auto destination = "recomp.results.screenshot_in_gallery";
#endif
  if (success) REXLOG_INFO("screenshots: results PNG saved to the system photo library");
  else REXLOG_WARN("screenshots: results PNG was not saved to the system photo library");
  const auto detail = success ? destination : result == ScreenshotSaveResult::kAccessDenied ?
      "recomp.results.screenshot_access_denied" : "recomp.results.screenshot_try_again";
  using ui::notifications::Level;
  ui::notifications::Dismiss("results.screenshot");
  ui::notifications::Post("results.screenshot", success ? Level::kInfo : Level::kWarning,
                          text(success ? "recomp.results.screenshot_saved" :
                                         "recomp.results.screenshot_failed"), text(detail));
  g_saving.store(false);
}
#else
std::filesystem::path g_directory;
#endif
}  // namespace

void Configure(rex::kernel::TitleRuntime* runtime) {
  g_runtime = runtime;
#if defined(RB_BLITZ_IOS) || defined(RB_BLITZ_ANDROID)
  REXLOG_INFO("screenshots: results captures use PNG in the system photo library");
#else
  g_directory = PicturesDirectory(REX_PATHS().user_root.Get());
  REXLOG_INFO("screenshots: results captures use 24-bit BMP in {}", g_directory.string());
#endif
}

#if defined(_WIN32) && !defined(RB_BLITZ_XBOX_UWP)
void PollCaptureProbe() {
  static const auto request = []() -> std::filesystem::path {
    wchar_t* environment = nullptr;
    size_t length = 0;
    if (_wdupenv_s(&environment, &length, L"RBBLITZ_PROBE_CAPTURE_FILE") != 0 || !environment)
      return {};
    const std::unique_ptr<wchar_t, decltype(&std::free)> value(environment, std::free);
    const std::filesystem::path path(value.get());
    return path.is_absolute() && path.has_filename() ? path : std::filesystem::path{};
  }();
  if (request.empty() || !g_runtime || !g_runtime->IsLoaded()) return;

  // The test driver owns the request path. Limit each poll to a single serial
  // and publish the PNG atomically so readers never see a partial capture.
  static uint64_t completed_serial = 0;
  std::ifstream input(request);
  char command[24]{};
  if (!input.getline(command, sizeof(command))) return;
  input.close();
  const std::string_view text(command);
  uint64_t serial = 0;
  const auto [end, ec] = std::from_chars(text.data(), text.data() + text.size(), serial);
  if (ec != std::errc{} || end != text.data() + text.size() || serial <= completed_serial) return;

  auto* presentation = REX_INTERFACE(rex::gpu::IGraphicsPresentation);
  rex::gpu::CaptureImage image;
  if (!presentation || !presentation->CaptureGuestOutput(image)) return;

  completed_serial = serial;
  std::string error;
  const auto png = EncodeScreenshotPng(image.width, image.height, image.stride, image.data, error);
  const auto output = request.parent_path() / ("frame-" + std::to_string(serial) + ".png");
  if (png.empty() || !fs::WriteAtomic(output,
          std::string(reinterpret_cast<const char*>(png.data()), png.size()), &error)) {
    REXLOG_WARN("diagnostic_capture: serial={} failed: {}", serial, error);
    return;
  }
  REXLOG_INFO("diagnostic_capture: serial={} saved {}x{} to {}", serial, image.width,
              image.height, output.string());
}
#endif

void Capture(PPCContext& ctx, uint8_t* base) {
  if (!g_runtime) { __imp__sub_82205C88(ctx, base); return; }
#if defined(RB_BLITZ_IOS) || defined(RB_BLITZ_ANDROID)
  if (g_saving.exchange(true)) return;
#endif
  // ABI: r3 is Rnd*, r4 is a plain C string (the prefix), not a String object.
  // The original passes r4 through to ScreenDumpUniqueName's format argument.
  std::string prefix;
  if (ctx.r4.u32) {
    const char* text = rex::memory::GuestPtr<const char*>(base, ctx.r4.u32);
    if (text) for (size_t i = 0; i < 1024 && text[i]; ++i) prefix += text[i];
  }
  auto* presentation = REX_INTERFACE(rex::gpu::IGraphicsPresentation);
  rex::gpu::CaptureImage image;
  if (!g_runtime->IsLoaded() || !presentation || !presentation->CaptureGuestOutput(image)) {
    REXLOG_ERROR("screenshots: could not capture the results image");
#if defined(RB_BLITZ_IOS) || defined(RB_BLITZ_ANDROID)
    LibrarySaveFinished(platform::ScreenshotSaveResult::kFailed);
#endif
    return;
  }
  std::string error;
#if defined(RB_BLITZ_IOS) || defined(RB_BLITZ_ANDROID)
  const auto png = EncodeScreenshotPng(image.width, image.height, image.stride, image.data, error);
  if (png.empty()) {
    REXLOG_ERROR("screenshots: could not encode the results image: {}", error);
    LibrarySaveFinished(platform::ScreenshotSaveResult::kFailed);
    return;
  }
  const auto stamp = std::chrono::duration_cast<std::chrono::milliseconds>(
      std::chrono::system_clock::now().time_since_epoch()).count();
  const auto filename = ScreenshotStem(prefix) + "_" + std::to_string(stamp) + ".png";
  platform::SaveScreenshotToLibrary(png, filename, LibrarySaveFinished);
#else
  std::filesystem::path saved;
  if (!SaveBitmap(g_directory, prefix, image.width, image.height, image.stride,
                  image.data, saved, error)) {
    REXLOG_ERROR("screenshots: could not save to {}: {}", g_directory.string(), error);
    return;
  }
  REXLOG_INFO("screenshots: saved {}x{} to {}", image.width, image.height, saved.string());
#endif
}
}  // namespace rb_blitz::screenshots

extern "C" REX_FUNC(sub_82205C88) {
  rb_blitz::screenshots::Capture(ctx, base);
}
