// SPDX-License-Identifier: GPL-2.0-only
#include "ui/keyboard_theme.h"
#ifdef __APPLE__
#include "ui/apple_font.h"
#endif
#ifdef RB_BLITZ_ANDROID
#include "platform/android_paths.h"
#include "ui/android_font.h"
#endif

#include "input/last_device.h"
#include "input/native_menu.h"
#include "input/title_input.h"
#include "platform/virtual_keyboard.h"
#include "settings/runtime_settings.h"

#include <imgui.h>
#include <rex/logging/log_category.h>
#include <rex/ui/style.h>

#include <cstdlib>
#include <filesystem>
#include <string>

namespace rb_blitz::ui {
namespace {
ImFont *g_font = nullptr;
ImFont *g_heading_font = nullptr;
// The legacy renderer uploads its atlas once. Bake above the largest drawn
// heading (46 logical pixels) so larger windows never enlarge a tiny debug
// face.
constexpr float kBakedSize = 64.0f;

ImFont *LoadFont(ImFontAtlas *atlas, const char *const *candidates,
                 size_t count) {
#ifdef _WIN32
  const char *windir = std::getenv("WINDIR");
  if (windir && windir[0]) {
    for (size_t i = 0; i < count; ++i) {
      const auto path = std::filesystem::path(windir) / "Fonts" / candidates[i];
      std::error_code ec;
      if (!std::filesystem::is_regular_file(path, ec)) {
        continue;
      }
      if (auto *font =
              atlas->AddFontFromFileTTF(path.string().c_str(), kBakedSize)) {
        REXLOG_INFO("keyboard: font '{}' baked at 64 px", candidates[i]);
        return font;
      }
    }
  }
#endif
  return nullptr;
}
}  // namespace

void ConfigureKeyboardFonts(ImFontAtlas *atlas) {
  if (!atlas) {
    return;
  }
  // Approximate the retail popup's bold sans heading and condensed prompts
  // using installed fonts; the game's typefaces are packed guest assets.
  const char *regular[] = {"arialnb.ttf", "tahomabd.ttf", "arialbd.ttf"};
  const char *heading[] = {"arialbd.ttf", "tahomabd.ttf", "seguisb.ttf"};
  g_font = LoadFont(atlas, regular, 3);
  g_heading_font = LoadFont(atlas, heading, 3);
#ifdef RB_BLITZ_ANDROID
  const auto font_directory = platform::AndroidAppPaths().resources / "assets" / "fonts";
  const auto fonts = LoadAndroidKeyboardFonts(atlas, font_directory, kBakedSize);
  g_font = fonts.regular ? fonts.regular : fonts.heading;
  g_heading_font = fonts.heading;
  if (g_font && g_heading_font) {
    REXLOG_INFO("keyboard: Android sans fonts '{}' / '{}' baked at 64 px",
                g_font->GetDebugName(), g_heading_font->GetDebugName());
  }
#endif
#ifdef __APPLE__
  const char* apple_regular[] = {"ArialNarrow-Bold", "Arial-BoldMT", "Helvetica-Bold"};
  const char* apple_heading[] = {"Arial-BoldMT", "Helvetica-Bold"};
  g_font = LoadAppleFont(atlas, kBakedSize, apple_regular);
  g_heading_font = LoadAppleFont(atlas, kBakedSize, apple_heading);
  if (g_font && g_heading_font) {
    REXLOG_INFO("keyboard: Apple sans fonts '{}' / '{}' baked at 64 px",
                g_font->GetDebugName(), g_heading_font->GetDebugName());
  }
#endif
  if (!g_font) {
    ImFontConfig config;
    config.SizePixels = kBakedSize;
    g_font = atlas->AddFontDefault(&config);
    REXLOG_WARN(
        "keyboard: system sans unavailable; using the bundled font at 64 px");
  }
  if (!g_heading_font) {
    g_heading_font = g_font;
  }
}

void ConfigureKeyboardTheme(rex::ui::Style &style, std::function<void*()> native_window) {
  auto &keyboard = style.keyboard;
  keyboard.enabled = true;
  keyboard.hide_shortcut_hints = [] { return input::last_device::Current().using_touch; };
  keyboard.request_keyboard = [native_window] {
    return platform::RequestVirtualKeyboard(native_window ? native_window() : nullptr);
  };
  keyboard.dismiss_keyboard = [native_window] {
    platform::DismissVirtualKeyboard(native_window ? native_window() : nullptr);
  };
  keyboard.sample_controller = [] {
    using Pad = rex::ui::KeyboardControllerSample;
    using namespace rex::hid;
    IInputSystem::PadReading state{};
    Pad sample;
    sample.connected = input::SamplePhysicalPad(&state, true);
    // The window's actual focus is authoritative; text/IME keyboard focus and
    // ImGui capture must not disable this dialog's own cancel button.
    sample.focused = input::HostInputFocused();
    if (!sample.connected) {
      return sample;
    }
    const uint16_t buttons = state.state.buttons;
    if (buttons & kPadA) sample.buttons |= Pad::ShowKeyboard;
    if (buttons & kPadB) sample.buttons |= Pad::Cancel;
    return sample;
  };
  keyboard.font = g_font;
  keyboard.heading_font = g_heading_font;
  keyboard.background = ImVec4(0.025f, 0.015f, 0.02f, 0.66f);
  keyboard.border = ImVec4(1.0f, 0.08f, 0.10f, 1.0f);
  keyboard.border_highlight = ImVec4(1.0f, 0.70f, 0.65f, 0.95f);
  keyboard.layered_border = true;
  keyboard.text = ImVec4(1.0f, 1.0f, 1.0f, 1.0f);
  keyboard.muted_text = ImVec4(0.94f, 0.92f, 0.91f, 1.0f);
  keyboard.input = ImVec4(0.0f, 0.0f, 0.0f, 0.48f);
  keyboard.accent = ImVec4(0.55f, 0.035f, 0.045f, 0.60f);
  keyboard.accent_hovered = ImVec4(0.85f, 0.06f, 0.08f, 0.78f);
  keyboard.accent_active = ImVec4(0.40f, 0.02f, 0.03f, 0.85f);
  keyboard.secondary = ImVec4(0.06f, 0.02f, 0.025f, 0.40f);
  keyboard.dim = ImVec4(0.0f, 0.0f, 0.0f, 0.12f);

  // Share the keyboard's fonts and palette with the unlock toast.
  auto &toast = style.toast;
  toast.themed = true;
  toast.size_scale = [] {
    const auto size = settings::title::achievement_size.Get();
    if (size == "small") return 0.8f;
    if (size == "big") return 1.25f;
    return 1.0f;
  };
  toast.font = keyboard.font;
  toast.heading_font = keyboard.heading_font;
  toast.background = keyboard.background;
  style.metrics.window_alpha.toast = keyboard.background.w;
  toast.border = keyboard.border;
  toast.border_highlight = keyboard.border_highlight;
  toast.text = rex::ui::FromImVec4(keyboard.text);
  toast.title = rex::ui::FromImVec4(keyboard.text);
  toast.muted_text = keyboard.muted_text;
}
}  // namespace rb_blitz::ui
