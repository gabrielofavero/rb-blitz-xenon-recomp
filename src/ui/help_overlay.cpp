// SPDX-License-Identifier: GPL-2.0-only
// rb_blitz - ReXGlue Recompiled Project
//
// The caption overlay's drawing and its two publishers. See src/ui/help_overlay.h for the design
// and the threading rules.
//
// Two things here are deliberately *not* the SDK's defaults (owner request, 2026-10-14):
//
//   * **The typeface.** The drawer's own font is ProggyTiny at 10 px (imgui_drawer.cpp), a pixel
//     face chosen for the debug overlays; the caption is player-facing text, so a system sans is
//     loaded instead and the caption falls back to the SDK's face if none can be read. The atlas is
//     baked at `kCaptionBakedSize` because this build's ImGui backend is a **legacy** one (it has
//     no `ImGuiBackendFlags_RendererHasTextures`, so glyphs are preloaded at each font's
//     `LegacySize` and any other requested size is scaled from the nearest bake): baking large and
//     drawing smaller is what keeps the text crisp, so the drawn size is clamped to the baked one.
//   * **Where it sits.** The caption is a subtitle above the A/B button prompts, not at the very
//     bottom of the frame where those prompts are drawn.
//
// Everything is derived from `io.DisplaySize`, which the drawer converts from the window's physical
// size into 96-DPI *logical* units, so a fraction of the display keeps the caption's proportion to
// the game's own UI at 720p, 1080p, ultrawide and at every DPI scale.

#include "ui/help_overlay.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <mutex>
#include <string>

#include <imgui.h>
#include "settings/runtime_settings.h"
#include <rex/logging/log_category.h>
#include <rex/ui/ui_system.h>

#include "hooks/settings_bridge.h"
#include "input/input_capture.h"
#include "input/remap.h"
#include "settings/input_bindings.h"
#include "store/store_search.h"
#include "ui/help_topics.h"
#include "ui/help_layout.h"
#include "ui/settings_screen.h"
#ifdef RB_BLITZ_ANDROID
#include "platform/android_paths.h"
#include "ui/android_font.h"
#endif
#ifdef __APPLE__
#include "ui/apple_font.h"
#endif

// Only live text-entry feedback belongs in the caption strip. Outcomes use notifications.
namespace store_ns = rb_blitz::store;





namespace rb_blitz::ui::help {
namespace {

// The current caption. Written by whichever source just changed it (guest thread), read and
// copied by the dialog's draw (UI thread). Equal text is a no-op, which is what makes the
// observer's once-per-frame publication free.
std::mutex g_text_mutex;
std::string g_text;
uint64_t g_text_revision = 0;

// The face the caption draws with: a system sans when one could be read, null for the SDK's own
// font (the fallback). Written once, inside the drawer's initialization, before any draw.
ImFont* g_caption_font = nullptr;

// --- the caption's type -------------------------------------------------------------------------
//
// The atlas bakes the face at this size, and it is the ceiling for the drawn size (see the file
// comment: this backend cannot add glyphs after the atlas is built, and upscaling a bake is what
// makes text soft).
constexpr float kCaptionBakedSize = 96.0f;
constexpr float kCaptionBackgroundAlpha = 0.32f;

// The system faces to try, in order of preference: the Windows UI face first, then two broadly
// present sans faces. Tried by name under the Windows font directory, so the list names faces and
// never a machine's absolute path.
constexpr const char* kCaptionFontCandidates[] = {"segoeui.ttf", "tahoma.ttf", "arial.ttf"};

// The directory the candidates are looked up in, from the environment rather than a literal: an
// unset `WINDIR` means "cannot look", which falls back to the SDK's font instead of guessing a
// path.
std::string SystemFontDirectory() {
#ifdef _WIN32
  const char* windir = std::getenv("WINDIR");
  if (windir == nullptr || windir[0] == '\0') {
    return {};
  }
  return std::string(windir) + "\\Fonts\\";
#else
  return {};
#endif
}

class CaptionSink final : public settings::bridge::HelpSink {
 public:
  void Show(const std::string_view symbol) override { PublishSymbol(symbol); }
};
CaptionSink g_sink;

class HelpOverlayDialog final : public rex::ui::DialogBase {
 public:
  HelpOverlayDialog() = default;
  ~HelpOverlayDialog() override {
    if (settings::bridge::GetHelpSink() == &g_sink) {
      settings::bridge::SetHelpSink(nullptr);
    }
  }

  bool Draw(ImGuiIO& io) override {
    // P8 (plan Ã‚Â§14.4/Ã‚Â§17.2): the recovery path's observation point. This draw runs every frame,
    // whether or not a device is connected - the guest's state filter does not run while nothing
    // enumerates, which is exactly the state a recovery exists for.
    input::TickInputRecovery();
    std::string text;
    uint64_t revision;
    {
      std::lock_guard lock(g_text_mutex);
      text = g_text;
      revision = g_text_revision;
    }
    // Listening instructions and countdown stay with the input surface, including with
    // Settings Labels off. Wrong-kind presses and save failures use notifications.
    const std::string capture_status = input::capture::StatusText();
    const bool capturing = !capture_status.empty();
    // Only the editing field belongs here. Search progress has a guest modal, and terminal
    // results, validation and errors use notifications.
    const std::string search_status = store_ns::SearchEditingText();
    const bool searching = !search_status.empty();
    if (searching) {
      text = search_status;
    } else if (capturing) {
      text = capture_status;
    }
    // Off is invisible, not "drawn and empty", and the cvar is re-read here so the toggle is
    // live, so changing Settings Labels takes effect immediately.
    if (text.empty() ||
        (!capturing && !searching &&
         !rb_blitz::settings::title::settings_help_overlay.Get())) {
      scroll_.Reset();
      return true;
    }

    // Status messages keep their original size; the preference controls settings
    // descriptions. Every source uses the same bounded strip above the footer.
    const bool status = capturing || searching;
    const auto layout = LayoutCaption(io.DisplaySize.x, io.DisplaySize.y,
                                      status ? "normal" : rb_blitz::settings::title::settings_help_size.Get(),
                                      !status);
    const float size = layout.font_size;
    ImGui::PushFont(g_caption_font, size);
    ImFont* font = ImGui::GetFont();
    const auto wrap = [&](std::string_view value) {
      return WrapCaption(value,
          [&](const char* begin, const char* end) {
            return font->CalcWordWrapPosition(size, begin, end, layout.TextWidth());
          },
          [&](std::string_view line) {
            return font->CalcTextSizeA(size, 1e9f, 0, line.data(), line.data() + line.size()).x;
          });
    };
    if (status) {
      scroll_.Reset();
      text = FitCaption(std::move(text), [&](std::string_view value) {
        const auto lines = wrap(value);
        return lines.size() <= layout.LineCapacity() &&
               std::ranges::all_of(lines, [&](const auto& line) { return line.width <= layout.TextWidth(); });
      });
      if (text.empty()) {
        ImGui::PopFont();
        return true;
      }
    }
    const auto lines = wrap(text);
    float text_width = 0;
    for (const auto& line : lines) text_width = std::max(text_width, line.width);
    const float text_height = size * std::min(lines.size(), layout.LineCapacity());
    const float offset = status ? 0 : size * scroll_.Offset(layout, lines.size(), revision, ImGui::GetTime());
    const float panel_width = std::min(layout.width, text_width + 2 * layout.pad_x);
    const float panel_height = std::min(layout.bottom - layout.top,
                                        text_height + 2 * layout.pad_y);
    ImGui::SetNextWindowPos(ImVec2(io.DisplaySize.x * 0.5f, layout.bottom),
                            ImGuiCond_Always, ImVec2(0.5f, 1.0f));
    ImGui::SetNextWindowSize(ImVec2(panel_width, panel_height), ImGuiCond_Always);
    ImGui::SetNextWindowBgAlpha(kCaptionBackgroundAlpha);
    const ImGuiWindowFlags flags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoNav |
                                   ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings |
                                   ImGuiWindowFlags_NoInputs |
                                   ImGuiWindowFlags_NoFocusOnAppearing |
                                   ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse;
    // The default ImGui minimum window height exceeds the strip in tiny windows.
    ImGui::PushStyleVar(ImGuiStyleVar_WindowMinSize, ImVec2(1.0f, 1.0f));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, std::max(2.0f, size * 0.22f));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(layout.pad_x, layout.pad_y));
    ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.0f, 1.0f, 1.0f, 1.0f));
    if (ImGui::Begin("##rb_blitz_help", nullptr, flags)) {
      const auto origin = ImGui::GetWindowPos();
      const ImVec4 clip(origin.x + layout.pad_x, origin.y + layout.pad_y,
                        origin.x + panel_width - layout.pad_x,
                        origin.y + panel_height - layout.pad_y);
      auto* draw = ImGui::GetWindowDrawList();
      const auto color = ImGui::GetColorU32(ImGuiCol_Text);
      float y = clip.y - offset;
      for (const auto& line : lines) {
        if (y >= clip.w) break;
        if (y + size > clip.y && !line.text.empty()) {
          const float x = origin.x + (panel_width - line.width) * 0.5f;
          draw->AddText(font, size, ImVec2(x, y), color,
                        line.text.data(), line.text.data() + line.text.size(), 0, &clip);
        }
        y += size;
      }
    }
    ImGui::End();
    ImGui::PopStyleColor();
    ImGui::PopStyleVar(4);
    ImGui::PopFont();
    return true;
  }

 private:
  CaptionScroll scroll_;
};

}  // namespace

ImFont* CaptionFont() { return g_caption_font; }

void ConfigureCaptionFont(ImFontAtlas* atlas) {
  if (atlas == nullptr) {
    return;
  }
  const std::string directory = SystemFontDirectory();
  static const ImWchar ranges[] = {0x20,0x024F,0x0370,0x052F,0x2000,0x206F,0};
#ifdef RB_BLITZ_ANDROID
  const auto font_directory = platform::AndroidAppPaths().resources / "assets" / "fonts";
  g_caption_font = LoadAndroidCaptionFont(atlas, font_directory, kCaptionBakedSize, ranges);
  if (g_caption_font) {
    REXLOG_INFO("help_overlay: Android sans font '{}' baked at {:.0f} px",
                g_caption_font->GetDebugName(), static_cast<double>(kCaptionBakedSize));
    return;
  }
#endif
#ifdef __APPLE__
  constexpr const char* names[] = {"ArialMT", "Helvetica"};
  g_caption_font = LoadAppleFont(atlas, kCaptionBakedSize, names, ranges);
  if (g_caption_font) {
    REXLOG_INFO("help_overlay: Apple sans font '{}' baked at {:.0f} px",
                g_caption_font->GetDebugName(), static_cast<double>(kCaptionBakedSize));
    return;
  }
#endif
  for (const char* candidate : kCaptionFontCandidates) {
    if (directory.empty()) {
      break;
    }
    const std::string path = directory + candidate;
    if (ImFont* font = atlas->AddFontFromFileTTF(path.c_str(), kCaptionBakedSize, nullptr,
                                                ranges)) {
      g_caption_font = font;
      REXLOG_INFO("help_overlay: caption font '{}' baked at {:.0f} px", candidate,
                  static_cast<double>(kCaptionBakedSize));
      return;
    }
  }
  // No face could be read. The caption is still drawn - the SDK's own font, at the same derived
  // size - and the log says so, because a fallback that looks different must not be a surprise.
  g_caption_font = nullptr;
  REXLOG_WARN("help_overlay: no system sans font could be loaded from '{}'; the caption uses the "
              "SDK's own font at the caption size",
              directory.empty() ? "(platform font lookup)" : directory);
}

void PublishText(std::string text) {
  {
    std::lock_guard lock(g_text_mutex);
    if (g_text == text) {
      return;
    }
    g_text = text;
    ++g_text_revision;
  }
  REXLOG_DEBUG("help_overlay: caption -> '{}'", text.empty() ? "(hidden)" : text);
}

void PublishSymbol(const std::string_view symbol) {
  // P7: a Controls binding row's caption is the row's current inputs, which the static table
  // cannot know. The store answers first; every other symbol keeps the existing resolution.
  if (settings::InputBindings() != nullptr) {
    const std::string described = settings::InputBindings()->Describe(symbol);
    if (!described.empty()) {
      PublishText(described);
      return;
    }
  }
  PublishText(TextForSymbol(symbol));
}

std::unique_ptr<rex::ui::IDialog> CreateOverlay() {
  settings::bridge::SetHelpSink(&g_sink);
  return std::make_unique<HelpOverlayDialog>();
}

}  // namespace rb_blitz::ui::help
