// SPDX-License-Identifier: GPL-2.0-only
#include "ui/xbox_app_mode.h"

#include <algorithm>
#include <filesystem>

#include <rex/app/app.h>
#include <rex/apu/audio_system.h>
#include <rex/gpu/graphics_system.h>
#include <rex/logging/log_category.h>
#include <rex/path_settings.h>
#include <rex/ui/ui_system.h>

#include <winrt/Windows.Storage.h>
#include <winrt/Windows.System.h>

#include "diag/session_logs.h"
#include "ui/dialog_border.h"
#include "ui/keyboard_theme.h"

namespace rb_blitz::ui {
namespace {

constexpr std::uint64_t kAppBudgetCeiling = 2ull * 1024 * 1024 * 1024;
constexpr char kHeading[] = "Xbox App Mode";
constexpr char kMessage[] =
    "Rock Band Blitz is running as an App and needs the Xbox Game memory budget.\n\n"
    "Quit Rock Band Blitz from the Xbox guide. In Dev Home, highlight Rock Band Blitz, "
    "press Menu, and open View details. "
    "Set App type to Game, then launch Rock Band Blitz again.";

class AppModeDialog final : public rex::ui::DialogBase {
 public:
  explicit AppModeDialog(const rex::ui::ToastStyle& theme) : theme_(theme) {}

  bool WantsExclusiveInput() const override { return true; }

  bool Draw(ImGuiIO& io) override {
    if (io.DisplaySize.x <= 0 || io.DisplaySize.y <= 0) return true;
    constexpr char kPopup[] = "##xbox_app_mode";
    if (!opened_) {
      ImGui::OpenPopup(kPopup);
      opened_ = true;
    }

    const float scale = std::min(io.DisplaySize.x / 1280.f, io.DisplaySize.y / 720.f);
    const float width = 720 * scale;
    const float padding = 30 * scale;
    const float heading_size = 36 * scale;
    const float body_size = 25 * scale;
    ImGui::PushFont(theme_.font, body_size);
    const float body_height = ImGui::GetFont()->CalcTextSizeA(
        body_size, width, width - 2 * padding, kMessage).y;
    const float height = heading_size + body_height + 3 * padding;
    const ImVec2 size(width, height);
    const ImVec2 position((io.DisplaySize.x - width) / 2, (io.DisplaySize.y - height) / 2);
    ImGui::SetNextWindowPos(position);
    ImGui::SetNextWindowSize(size);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(padding, padding));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 8 * scale);
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(0, padding));
    ImGui::PushStyleColor(ImGuiCol_PopupBg, ImVec4(.025f, .015f, .02f, .98f));
    ImGui::PushStyleColor(ImGuiCol_ModalWindowDimBg, ImVec4(0, 0, 0, .55f));
    ImGui::PushStyleColor(ImGuiCol_Text, rex::ui::ToImVec4(theme_.text));

    constexpr auto flags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
                           ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoInputs;
    if (ImGui::BeginPopupModal(kPopup, nullptr, flags)) {
      DrawDialogBorder(*ImGui::GetWindowDrawList(), position, size, scale, theme_);
      ImGui::PushFont(theme_.heading_font, heading_size);
      ImGui::TextUnformatted(kHeading);
      ImGui::PopFont();
      ImGui::PushTextWrapPos(0);
      ImGui::TextUnformatted(kMessage);
      ImGui::PopTextWrapPos();
      ImGui::EndPopup();
    }

    ImGui::PopStyleColor(3);
    ImGui::PopStyleVar(4);
    ImGui::PopFont();
    return true;
  }

 private:
  const rex::ui::ToastStyle& theme_;
  bool opened_ = false;
};

// Use the host presenter without constructing a TitleRuntime or reading the game profile.
class AppModeWarning final : public rex::app::App {
 public:
  explicit AppModeWarning(std::uint64_t memory_limit)
      : App("rb_blitz"), memory_limit_(memory_limit) {}

 private:
  rex::AppSysRequirements GetRequirements() const override {
    return {.graphics_family = rex::GraphicsFamily::kXenos, .ui = true};
  }

  void OnModules(std::vector<std::string>& modules) override {
    modules = {"rexapu", "rexui", "rexgpu"};
  }

  rex::Result<void> OnConfigure(rex::SettingsRegistry& settings) override {
    using rex::SettingLayer;
    const std::filesystem::path cache =
        winrt::Windows::Storage::ApplicationData::Current().LocalCacheFolder().Path().c_str();
    REX_TRY_VOID(log_root.SetText(SettingLayer::kTitle, (cache / "Diagnostics").string()));
    REX_TRY_VOID(REX_PATHS().config_file.SetText(SettingLayer::kRuntime, ""));
    const auto log = diag::PrepareSessionLog(cache);
    if (!log.empty()) REX_TRY_VOID(settings.SetText(SettingLayer::kTitle, "log.file_name", log.string()));
    return rex::Ok();
  }

  rex::Result<void> OnSettingsLoaded(rex::SettingsRegistry&) override {
    using rex::SettingLayer;
    REX_TRY_VOID(GetAudio().GetSettings().driver.SetText(SettingLayer::kRuntime, "none"));
    REX_TRY_VOID(GetGraphics().GetSettings().driver.SetText(SettingLayer::kRuntime, "d3d12"));
    auto& window = GetUI().GetSettings();
    REX_TRY_VOID(window.window_width.SetText(SettingLayer::kRuntime, "1280"));
    REX_TRY_VOID(window.window_height.SetText(SettingLayer::kRuntime, "720"));
    return rex::Ok();
  }

  rex::Result<void> OnInit() override {
    auto& ui = GetUI();
    ConfigureKeyboardFonts(&ui.GetFonts());
    ConfigureKeyboardTheme(ui.GetStyle(), {});
    REXLOG_WARN("xbox_memory: guest startup blocked in App mode, expected limit={} bytes",
                memory_limit_);
    return rex::Ok();
  }

  void OnRun() override {
    AppModeDialog dialog(GetUI().GetStyle().toast);
    const auto registration = GetUI().AddDialog(dialog);
    App::OnRun();
  }

  std::uint64_t memory_limit_;
};

}  // namespace

std::optional<std::uint64_t> XboxAppModeMemoryLimit() {
  try {
    // The current limit may be temporarily small while Xbox releases memory for a Game.
    const auto limit = winrt::Windows::System::MemoryManager::ExpectedAppMemoryUsageLimit();
    if (limit > 0 && limit <= kAppBudgetCeiling) return limit;
  } catch (const winrt::hresult_error&) {
    // An unavailable limit cannot identify the App memory tier.
  }
  return std::nullopt;
}

int RunXboxAppModeDialog(std::uint64_t memory_limit) {
  AppModeWarning warning(memory_limit);
  if (warning.Init(rex::CLIArgList{})) warning.Run();
  return warning.Shutdown();
}

}  // namespace rb_blitz::ui
