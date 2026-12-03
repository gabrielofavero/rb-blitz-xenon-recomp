// SPDX-License-Identifier: GPL-2.0-only
#include "ui/xbox_app_mode.h"

#include "localization/catalog.h"

#include <algorithm>
#include <array>
#include <cfloat>
#include <chrono>
#include <exception>
#include <filesystem>
#include <map>
#include <mutex>
#include <system_error>
#include <thread>
#include <utility>

#include <rex/app/app.h>
#include <rex/apu/audio_system.h>
#include <rex/gpu/graphics_system.h>
#include <rex/hid/input_system.h>
#include <rex/logging/log_category.h>
#include <rex/path_settings.h>
#include <rex/ui/ui_system.h>

#include <winrt/Windows.Storage.h>
#include <winrt/Windows.System.h>

#include "diag/session_logs.h"
#include "platform/xbox_importer.h"
#include "profile/profile_path.h"
#include "settings/paths.h"
#include "settings/store.h"
#include "ui/dialog_border.h"
#include "ui/keyboard_theme.h"

namespace rb_blitz::ui {
namespace {

constexpr std::uint64_t kAppBudgetCeiling = 2ull * 1024 * 1024 * 1024;
namespace xbox = platform::xbox;

enum class RecoveryPreset { kDefault, kPerformance };

std::string_view PresetLabel(RecoveryPreset preset) {
  return localization::Text(preset == RecoveryPreset::kDefault
      ? "recomp.xbox.app_mode.restore_default" : "recomp.xbox.app_mode.restore_720p");
}

bool RestorePreset(RecoveryPreset preset) {
  try {
    const std::filesystem::path local_root =
        winrt::Windows::Storage::ApplicationData::Current().LocalFolder().Path().c_str();
    if (local_root.empty()) {
      REXLOG_ERROR("xbox_recovery: local storage is unavailable");
      return false;
    }
    const auto file = settings::SettingsFileForProfile(local_root / "Config" /
                                                       profile::kProfileFileName);
    std::map<settings::SettingId, settings::Value> overrides;
    if (preset == RecoveryPreset::kPerformance) {
      const settings::Value scale{.kind = settings::ValueKind::kInt, .integer = 720};
      overrides = {{settings::SettingId::kInterfaceRenderScale, scale},
                   {settings::SettingId::kGameplayRenderScale, scale}};
    }
    const auto result = settings::RestoreSettingsDocument(file, overrides);
    if (result.wrote) {
      REXLOG_INFO("xbox_recovery: restored {} settings",
                  preset == RecoveryPreset::kDefault ? "default" : "720p");
      return true;
    }
    for (const auto& error : result.errors) REXLOG_ERROR("xbox_recovery: {}", error);
  } catch (const winrt::hresult_error& error) {
    REXLOG_ERROR("xbox_recovery: {}", winrt::to_string(error.message()));
  }
  return false;
}

struct PanelContent {
  std::string_view title;
  std::string_view message;
  std::string_view heading;
  std::string_view detail;
  std::array<std::string_view, 2> actions{};
  std::optional<float> progress;
};

class StartupDialog : public rex::ui::DialogBase {
 public:
  StartupDialog(rex::ui::IUISystem& ui, rex::hid::IInputSystem& input)
      : ui_(ui), input_(input), theme_(ui.GetStyle().toast) {}

  bool WantsExclusiveInput() const override { return true; }

  bool Draw(ImGuiIO& io) override {
    if (io.DisplaySize.x <= 0 || io.DisplaySize.y <= 0) return true;
    constexpr char kPopup[] = "##xbox_startup";
    if (!opened_) {
      ImGui::OpenPopup(kPopup);
      opened_ = true;
    }

    const float scale = std::min(io.DisplaySize.x / 1280.f, io.DisplaySize.y / 720.f);
    const float width = 920 * scale;
    const float padding = 30 * scale;
    const float spacing = 14 * scale;
    const float heading_size = 36 * scale;
    const float subtitle_size = 28 * scale;
    const float body_size = 24 * scale;
    const float button_height = std::max(44.f, 54 * scale);
    const float progress_height = 10 * scale;
    const float content_width = width - 2 * padding;
    const PanelContent panel = Content();
    const auto line_height = [&](ImFont* font, float size, std::string_view text) {
      return text.empty() ? 0.f : TextHeight(font, size, content_width, text) + spacing;
    };
    const float heading_height = line_height(theme_.heading_font, heading_size, panel.title);
    const float text_height = line_height(theme_.font, body_size, panel.message) +
        line_height(theme_.heading_font, subtitle_size, panel.heading) +
        line_height(theme_.font, body_size, panel.detail);
    const float footer_height = (panel.actions.front().empty() ? 0 : button_height + spacing) +
        (panel.progress ? progress_height + spacing : 0);
    const float height = std::min(heading_height + text_height + footer_height + 2 * padding - spacing,
                                  io.DisplaySize.y - 2 * spacing);
    const ImVec2 size(width, height);
    const ImVec2 position((io.DisplaySize.x - width) / 2, (io.DisplaySize.y - height) / 2);
    ImGui::SetNextWindowPos(position);
    ImGui::SetNextWindowSize(size);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(padding, padding));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 8 * scale);
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(spacing, spacing));
    ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 4 * scale);
    ImGui::PushStyleColor(ImGuiCol_PopupBg, ImVec4(.025f, .015f, .02f, .98f));
    ImGui::PushStyleColor(ImGuiCol_ModalWindowDimBg, ImVec4(0, 0, 0, .55f));
    ImGui::PushStyleColor(ImGuiCol_Text, rex::ui::ToImVec4(theme_.text));
    ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(.18f, .12f, .16f, 1));
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(.32f, .18f, .25f, 1));
    ImGui::PushStyleColor(ImGuiCol_ButtonActive, ImVec4(.24f, .14f, .20f, 1));
    ImGui::PushStyleColor(ImGuiCol_PlotHistogram, theme_.border_highlight);

    constexpr auto flags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
                           ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoNav;
    if (ImGui::BeginPopupModal(kPopup, nullptr, flags)) {
      DrawDialogBorder(*ImGui::GetWindowDrawList(), ImGui::GetWindowPos(), ImGui::GetWindowSize(),
                       scale, theme_);
      DrawText(theme_.heading_font, heading_size, panel.title);
      const float available = std::max(1.f, ImGui::GetContentRegionAvail().y - footer_height);
      const bool overflowing = text_height > available + spacing + 1.f;
      if (overflowing) ImGui::BeginChild("##startup_text", ImVec2(0, available));
      DrawText(theme_.font, body_size, panel.message);
      DrawText(theme_.heading_font, subtitle_size, panel.heading);
      DrawText(theme_.font, body_size, panel.detail);
      if (overflowing) ImGui::EndChild();
      if (panel.progress) {
        ImGui::ProgressBar(*panel.progress, ImVec2(-1, progress_height), "");
      }
      const bool focused = ui_.IsFocused();
      const unsigned pressed = ReadPressed(focused);
      if (!panel.actions.front().empty()) {
        DrawActions(panel.actions, button_height, scale, focused, pressed);
      }
      if (focused) {
        if (pressed & kBack) CancelAction();
        Tick((held_ & kActivate) || ImGui::IsMouseDown(ImGuiMouseButton_Left));
      }
      ImGui::EndPopup();
    }

    ImGui::PopStyleColor(7);
    ImGui::PopStyleVar(5);
    return true;
  }

 protected:
  virtual PanelContent Content() = 0;
  virtual void ChooseAction(bool second) = 0;
  virtual void CancelAction() {}
  virtual void Tick(bool) {}
  bool second_action_ = false;

 private:
  enum Command : unsigned {
    kFirst = 1 << 0, kSecond = 1 << 1, kNext = 1 << 2, kActivate = 1 << 3, kBack = 1 << 4,
  };

  unsigned ReadPressed(bool focused) {
    unsigned held = 0;
    const auto key = ImGui::IsKeyDown;
    if (key(ImGuiKey_LeftArrow) || key(ImGuiKey_UpArrow)) held |= kFirst;
    if (key(ImGuiKey_RightArrow) || key(ImGuiKey_DownArrow)) held |= kSecond;
    if (key(ImGuiKey_Tab)) held |= kNext;
    if (key(ImGuiKey_Enter) || key(ImGuiKey_Space)) held |= kActivate;
    if (key(ImGuiKey_Escape)) held |= kBack;
    using namespace rex::hid;
    for (unsigned user = 0; user < IInputSystem::kMaxUsers; ++user) {
      const auto reading = input_.GetState(user);
      if (!reading) continue;
      const auto& pad = reading->state;
      if ((pad.buttons & (kPadDPadLeft | kPadDPadUp)) || pad.thumb_lx < -16000 ||
          pad.thumb_ly > 16000) held |= kFirst;
      if ((pad.buttons & (kPadDPadRight | kPadDPadDown)) || pad.thumb_lx > 16000 ||
          pad.thumb_ly < -16000) held |= kSecond;
      if (pad.buttons & kPadA) held |= kActivate;
      if (pad.buttons & kPadB) held |= kBack;
    }
    // The same press must never open the confirmation and apply the restore.
    const unsigned pressed = focused && previously_focused_ ? held & ~held_ : 0;
    previously_focused_ = focused;
    held_ = held;
    return pressed;
  }

  static float TextHeight(ImFont* font, float size, float width, std::string_view text) {
    ImGui::PushFont(font, size);
    const float height = ImGui::GetFont()->CalcTextSizeA(
        ImGui::GetFontSize(), FLT_MAX, width, text.data(), text.data() + text.size()).y;
    ImGui::PopFont();
    return height;
  }

  static void DrawText(ImFont* font, float size, std::string_view text) {
    if (text.empty()) return;
    ImGui::PushFont(font, size);
    ImGui::PushTextWrapPos(0);
    ImGui::TextUnformatted(text.data(), text.data() + text.size());
    ImGui::PopTextWrapPos();
    ImGui::PopFont();
  }

  bool DrawAction(std::string_view label, ImVec2 size, bool selected, float scale) const {
    ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, selected ? 2 * scale : 0);
    ImGui::PushStyleColor(ImGuiCol_Border, theme_.border_highlight);
    const bool clicked = ImGui::Button(label.data(), size);
    ImGui::PopStyleColor();
    ImGui::PopStyleVar();
    return clicked;
  }

  void DrawActions(const std::array<std::string_view, 2>& actions, float height, float scale,
                   bool focused, unsigned pressed) {
    const bool paired = !actions.back().empty();
    if (!paired || (pressed & kFirst)) second_action_ = false;
    if (paired && (pressed & kSecond)) second_action_ = true;
    if (paired && (pressed & kNext)) second_action_ = !second_action_;
    const float available_width = ImGui::GetContentRegionAvail().x;
    const float width = paired ? (available_width - ImGui::GetStyle().ItemSpacing.x) / 2
                               : available_width;
    const ImVec2 size(width, height);
    ImGui::PushFont(theme_.font, 22 * scale);
    float label_width = 0;
    for (const auto action : actions) {
      if (!action.empty()) label_width = std::max(label_width, ImGui::CalcTextSize(action.data()).x);
    }
    const float label_space = width - 2 * ImGui::GetStyle().FramePadding.x;
    if (label_space > 0 && label_width > label_space) {
      ImGui::PopFont();
      ImGui::PushFont(theme_.font, 22 * scale * (label_space / label_width));
    }
    const bool first_clicked = DrawAction(actions.front(), size, !second_action_, scale);
    bool second_clicked = false;
    if (paired) {
      ImGui::SameLine();
      second_clicked = DrawAction(actions.back(), size, second_action_, scale);
    }
    ImGui::PopFont();
    if (focused && !(pressed & kBack) && (first_clicked || second_clicked || (pressed & kActivate))) {
      ChooseAction(second_clicked || (!first_clicked && second_action_));
    }
  }

  rex::ui::IUISystem& ui_;
  rex::hid::IInputSystem& input_;
  const rex::ui::ToastStyle& theme_;
  bool opened_ = false;
  bool previously_focused_ = false;
  unsigned held_ = 0;
};

class AppModeDialog final : public StartupDialog {
 public:
  AppModeDialog(rex::ui::IUISystem& ui, rex::hid::IInputSystem& input, bool installed)
      : StartupDialog(ui, input), installed_(installed) {}

 private:
  PanelContent Content() override {
    using localization::Text;
    PanelContent panel{.title = Text("recomp.xbox.app_mode.title"),
                       .message = Text("recomp.xbox.app_mode.body")};
    if (!installed_) return panel;
    if (pending_) {
      panel.heading = PresetLabel(*pending_);
      panel.detail = Text("recomp.xbox.app_mode.confirm");
      panel.actions = {Text("recomp.settings.label.settings_restore_cancel"), panel.heading};
    } else {
      panel.heading = Text("recomp.xbox.app_mode.recovery");
      panel.detail = Text(status_key_.empty() ? "recomp.xbox.app_mode.performance_note" : status_key_);
      panel.actions = {PresetLabel(RecoveryPreset::kDefault), PresetLabel(RecoveryPreset::kPerformance)};
    }
    return panel;
  }

  void ChooseAction(bool second) override {
    if (!pending_) {
      pending_ = second ? RecoveryPreset::kPerformance : RecoveryPreset::kDefault;
      second_action_ = false;
      return;
    }
    if (second) {
      status_key_ = RestorePreset(*pending_) ? "recomp.xbox.app_mode.restored"
                                             : "recomp.xbox.app_mode.restore_failed";
    }
    CancelAction();
  }

  void CancelAction() override {
    if (!pending_) return;
    second_action_ = *pending_ == RecoveryPreset::kPerformance;
    pending_.reset();
  }

  const bool installed_;
  std::optional<RecoveryPreset> pending_;
  std::string_view status_key_;
};

class SetupDialog final : public StartupDialog {
 public:
  SetupDialog(rex::ui::IUISystem& ui, rex::hid::IInputSystem& input,
              const std::filesystem::path& local_state, const xbox::ImportSources& sources)
      : StartupDialog(ui, input), local_state_(local_state), sources_(sources) {
    if (sources_.retail.empty() || !sources_.error.empty()) step_ = Step::kMissing;
    else step_ = sources_.ultimate.empty() ? Step::kOffer : Step::kDetected;
  }

  bool ReadyToLaunch() const { return ready_to_launch_; }

 private:
  enum class Step { kMissing, kOffer, kDetected, kWorking, kFailed, kReady };

  struct ImportResult {
    bool installed = false;
    bool canceled = false;
    std::string error;
  };

  static std::string_view ProgressLabel(xbox::ImportPhase phase) {
    using localization::Text;
    switch (phase) {
      case xbox::ImportPhase::kDownloading: return Text("recomp.setup.downloading_ultimate");
      case xbox::ImportPhase::kRetail: return Text("recomp.setup.installing_data");
      case xbox::ImportPhase::kUltimate: return Text("recomp.setup.installing_ultimate");
      case xbox::ImportPhase::kFinalizing: return Text("recomp.setup.verifying_import");
    }
    return Text("recomp.setup.preparing_game");
  }

  PanelContent Content() override {
    using localization::Text;
    UpdateImport();
    PanelContent panel{.title = Text("recomp.xbox.setup.title")};
    switch (step_) {
      case Step::kMissing:
        panel.message = Text("recomp.xbox.setup.input_needed");
        panel.detail = sources_.error;
        break;
      case Step::kOffer:
        panel.message = Text("recomp.xbox.setup.offer_ultimate");
        panel.actions = {Text("recomp.setup.skip_ultimate"), Text("recomp.setup.download_ultimate")};
        break;
      case Step::kDetected:
        panel.message = Text("recomp.xbox.setup.found_both");
        panel.progress = -static_cast<float>(ImGui::GetTime());
        break;
      case Step::kWorking: {
        const std::lock_guard lock(import_mutex_);
        panel.message = cancel_requested_ ? Text("recomp.setup.canceling") : ProgressLabel(progress_.phase);
        panel.progress = progress_.total > 0
            ? static_cast<float>(std::min(progress_.completed, progress_.total)) / progress_.total
            : -static_cast<float>(ImGui::GetTime());
        if (!cancel_requested_ && progress_.phase != xbox::ImportPhase::kFinalizing) {
          panel.actions.front() = Text("recomp.setup.cancel");
        }
        break;
      }
      case Step::kFailed:
        panel.message = canceled_ ? Text("recomp.setup.game_setup_canceled") : Text("recomp.setup.setup_failed");
        panel.detail = error_;
        panel.actions.front() = Text("recomp.setup.retry");
        if (choice_ != xbox::ImportChoice::kRetail) panel.actions.back() = Text("recomp.setup.skip_ultimate");
        break;
      case Step::kReady:
        panel.message = Text("recomp.xbox.setup.installed");
        panel.actions.front() = Text("recomp.xbox.setup.start_game");
        break;
    }
    return panel;
  }

  void ChooseAction(bool second) override {
    switch (step_) {
      case Step::kOffer:
        StartImport(second ? xbox::ImportChoice::kDownloadUltimate : xbox::ImportChoice::kRetail);
        break;
      case Step::kFailed:
        StartImport(second ? xbox::ImportChoice::kRetail : choice_);
        break;
      case Step::kWorking:
        CancelAction();
        break;
      case Step::kReady:
        launch_requested_ = true;
        break;
      default:
        break;
    }
  }

  void CancelAction() override {
    if (step_ != Step::kWorking || cancel_requested_) return;
    {
      const std::lock_guard lock(import_mutex_);
      if (progress_.phase == xbox::ImportPhase::kFinalizing) return;
    }
    cancel_requested_ = true;
    worker_.request_stop();
  }

  void Tick(bool activation_held) override {
    const double now = ImGui::GetTime();
    if (step_ == Step::kDetected) {
      if (!detected_at_) detected_at_ = now;
      if (now - *detected_at_ >= 1.0) StartImport(xbox::ImportChoice::kLocalUltimate);
    }
    if (step_ == Step::kReady && !activation_held) {
      ready_to_launch_ = launch_requested_ || now - ready_at_ >= 8.0;
    }
  }

  void StartImport(xbox::ImportChoice choice) {
    choice_ = choice;
    step_ = Step::kWorking;
    second_action_ = false;
    cancel_requested_ = false;
    {
      const std::lock_guard lock(import_mutex_);
      progress_ = {choice == xbox::ImportChoice::kDownloadUltimate
                       ? xbox::ImportPhase::kDownloading : xbox::ImportPhase::kRetail};
    }
    try {
      worker_ = std::jthread([this, choice](std::stop_token stop) {
        ImportResult result;
        try {
          result.installed = xbox::InstallGame(local_state_, sources_, choice, stop,
              [this](xbox::ImportProgress progress) {
                const std::lock_guard lock(import_mutex_);
                progress_ = progress;
              }, &result.error);
        } catch (const winrt::hresult_error& error) {
          result.error = winrt::to_string(error.message());
        } catch (const std::exception& error) {
          result.error = error.what();
        }
        result.canceled = !result.installed && stop.stop_requested();
        const std::lock_guard lock(import_mutex_);
        result_ = std::move(result);
      });
    } catch (const std::system_error& error) {
      step_ = Step::kFailed;
      canceled_ = false;
      error_ = error.what();
      REXLOG_ERROR("xbox_setup: {}", error_);
    }
  }

  void UpdateImport() {
    if (step_ != Step::kWorking) return;
    std::optional<ImportResult> result;
    {
      const std::lock_guard lock(import_mutex_);
      if (!result_) return;
      result = std::exchange(result_, std::nullopt);
    }
    worker_.join();
    if (result->installed) {
      step_ = Step::kReady;
      ready_at_ = ImGui::GetTime();
      return;
    }
    step_ = Step::kFailed;
    canceled_ = result->canceled;
    error_ = canceled_ ? std::string{} : std::move(result->error);
    if (!error_.empty()) REXLOG_ERROR("xbox_setup: {}", error_);
  }

  const std::filesystem::path& local_state_;
  const xbox::ImportSources& sources_;
  Step step_ = Step::kMissing;
  xbox::ImportChoice choice_ = xbox::ImportChoice::kRetail;
  std::optional<double> detected_at_;
  double ready_at_ = 0.0;
  bool cancel_requested_ = false;
  bool canceled_ = false;
  bool launch_requested_ = false;
  bool ready_to_launch_ = false;
  std::string error_;
  std::mutex import_mutex_;
  xbox::ImportProgress progress_{xbox::ImportPhase::kRetail};
  std::optional<ImportResult> result_;
  std::jthread worker_;
};

// Use the host presenter and controller input without starting the guest or loading its settings.
class StartupApp final : public rex::app::App {
 public:
  StartupApp(std::uint64_t memory_limit, bool installed)
      : App("rb_blitz"), memory_limit_(memory_limit), installed_(installed) {}

  StartupApp(const std::filesystem::path& local_state, const xbox::ImportSources& sources)
      : App("rb_blitz"), local_state_(&local_state), sources_(&sources) {}

  bool LaunchRequested() const { return launch_requested_; }

 private:
  rex::AppSysRequirements GetRequirements() const override {
    return {.graphics_family = rex::GraphicsFamily::kXenos, .ui = true};
  }

  void OnModules(std::vector<std::string>& modules) override {
    modules = {"rexhid", "rexapu", "rexui", "rexgpu"};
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
    REX_TRY_VOID(GetInput().GetSettings().drivers.SetText(SettingLayer::kRuntime, "uwp"));
    auto& window = GetUI().GetSettings();
    REX_TRY_VOID(window.window_width.SetText(SettingLayer::kRuntime, "1280"));
    REX_TRY_VOID(window.window_height.SetText(SettingLayer::kRuntime, "720"));
    return rex::Ok();
  }

  rex::Result<void> OnInit() override {
    auto& ui = GetUI();
    ConfigureKeyboardFonts(&ui.GetFonts());
    ConfigureKeyboardTheme(ui.GetStyle(), {});
    if (memory_limit_) {
      REXLOG_WARN("xbox_memory: guest startup blocked in App mode, expected limit={} bytes",
                  *memory_limit_);
    }
    return rex::Ok();
  }

  void OnRun() override {
    if (memory_limit_) {
      AppModeDialog dialog(GetUI(), GetInput(), installed_);
      const auto registration = GetUI().AddDialog(dialog);
      App::OnRun();
      return;
    }
    SetupDialog dialog(GetUI(), GetInput(), *local_state_, *sources_);
    const auto registration = GetUI().AddDialog(dialog);
    while (!dialog.ReadyToLaunch() && RunFrame()) {
      std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    launch_requested_ = dialog.ReadyToLaunch() && !rex::app::IsShutdownRequested();
  }

  std::optional<std::uint64_t> memory_limit_;
  bool installed_ = false;
  const std::filesystem::path* local_state_ = nullptr;
  const xbox::ImportSources* sources_ = nullptr;
  bool launch_requested_ = false;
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

int RunXboxAppModeDialog(std::uint64_t memory_limit, bool installed) {
  StartupApp warning(memory_limit, installed);
  if (warning.Init(rex::CLIArgList{})) warning.Run();
  return warning.Shutdown();
}

bool RunXboxSetupDialog(const std::filesystem::path& local_state, const xbox::ImportSources& sources) {
  StartupApp setup(local_state, sources);
  if (setup.Init(rex::CLIArgList{})) setup.Run();
  return setup.Shutdown() == 0 && setup.LaunchRequested();
}

}  // namespace rb_blitz::ui
