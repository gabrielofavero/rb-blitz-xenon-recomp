// SPDX-License-Identifier: GPL-2.0-only
#include "ui/xbox_app_mode.h"

#include "localization/catalog.h"

#include <algorithm>
#include <array>
#include <cfloat>
#include <chrono>
#include <exception>
#include <filesystem>
#include <future>
#include <map>
#include <mutex>
#include <span>
#include <system_error>
#include <thread>
#include <utility>
#include <vector>

#include <rex/app/app.h>
#include <rex/apu/audio_system.h>
#include <rex/gpu/graphics_system.h>
#include <rex/hid/input_system.h>
#include <rex/logging/log_category.h>
#include <rex/path_settings.h>
#include <rex/ui/ui_system.h>

#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.Storage.h>
#include <winrt/Windows.Storage.Pickers.h>
#include <winrt/Windows.System.h>

#include "diag/session_logs.h"
#include "platform/xbox_dlc_path.h"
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
namespace fs = std::filesystem;

enum class RecoveryPreset { kDefault, kPerformance };

std::string_view PresetLabel(RecoveryPreset preset) {
  return localization::Text(preset == RecoveryPreset::kDefault
      ? "recomp.xbox.app_mode.restore_default" : "recomp.xbox.app_mode.restore_720p");
}

bool RestorePreset(const fs::path& local_state, RecoveryPreset preset) {
  try {
    const auto file = settings::SettingsFileForProfile(local_state / "Config" /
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
  std::array<std::string_view, 3> actions{};
  std::span<const std::string> folders;
  std::optional<float> progress;
};

enum class FolderPickerResult { kCanceled, kSaved, kUnavailable, kSaveFailed };

winrt::fire_and_forget PickDlcFolder(fs::path local_state, std::promise<FolderPickerResult> result) {
  using namespace winrt::Windows::Storage::Pickers;
  auto selected = FolderPickerResult::kCanceled;
  try {
    FolderPicker picker;
    picker.ViewMode(PickerViewMode::List);
    picker.SuggestedStartLocation(PickerLocationId::ComputerFolder);
    picker.FileTypeFilter().Append(L"*");
    if (const auto folder = co_await picker.PickSingleFolderAsync()) {
      co_await winrt::resume_background();
      std::string error;
      if (xbox::SavePickedDlcDirectory(local_state, folder, &error)) {
        selected = FolderPickerResult::kSaved;
      } else {
        REXLOG_WARN("xbox_dlc: {}", error);
        selected = FolderPickerResult::kSaveFailed;
      }
    }
  } catch (const winrt::hresult_error& error) {
    REXLOG_WARN("xbox_dlc: system folder picker failed: {}", winrt::to_string(error.message()));
    selected = FolderPickerResult::kUnavailable;
  } catch (const std::exception& error) {
    REXLOG_WARN("xbox_dlc: system folder picker failed: {}", error.what());
    selected = FolderPickerResult::kUnavailable;
  }
  result.set_value(std::move(selected));
}

class DlcFolderBrowser {
 public:
  enum class Result { kOpen, kSaved, kFallback };

  explicit DlcFolderBrowser(const fs::path& local_state) : local_state_(local_state) {}

  void Open() {
    levels_.clear();
    error_key_ = {};
    Refresh();
  }

  void GrantAccess(rex::ui::IUISystem& ui) {
    std::promise<FolderPickerResult> result;
    picker_ = result.get_future();
    ui.PostTask([local = local_state_, result = std::move(result)]() mutable {
      PickDlcFolder(std::move(local), std::move(result));
    });
  }

  Result Update() {
    if (!picker_.valid() || picker_.wait_for(std::chrono::seconds(0)) != std::future_status::ready) {
      return Result::kOpen;
    }
    const auto result = picker_.get();
    if (result == FolderPickerResult::kSaved) return Result::kSaved;
    if (result == FolderPickerResult::kCanceled) return Result::kFallback;
    if (result == FolderPickerResult::kSaveFailed) error_key_ = "recomp.xbox.dlc.save_failed";
    Refresh();
    return Result::kFallback;
  }

  void Describe(PanelContent& panel) const {
    using localization::Text;
    panel.heading = Text("recomp.xbox.dlc.path");
    if (picker_.valid()) return;
    panel.message = Text(error_key_.empty() ? "recomp.xbox.dlc.browse" : error_key_);
    panel.detail = path_text_;
    panel.folders = labels_;
    panel.actions = levels_.empty()
        ? decltype(panel.actions){Text("recomp.setup.cancel"), Text("recomp.xbox.dlc.use_default"),
                                  Text("recomp.xbox.dlc.grant_access")}
        : decltype(panel.actions){Text("recomp.xbox.dlc.parent"), Text("recomp.xbox.dlc.use_folder")};
  }

  void Enter(std::size_t entry) {
    const auto& folder = entries_[entry];
    if (!xbox::ListXboxDlcFolders(folder)) {
      Refresh();
      error_key_ = "recomp.xbox.dlc.unavailable";
      return;
    }
    levels_.push_back(folder);
    error_key_ = {};
    Refresh();
  }

  bool GoBack() {
    if (picker_.valid()) return true;
    if (levels_.empty()) return false;
    levels_.pop_back();
    error_key_ = {};
    Refresh();
    return true;
  }

  bool Save() {
    return levels_.empty() ? SaveDefault() : Save(levels_.back());
  }

  bool SaveDefault() { return Save({}); }

 private:
  bool Save(const fs::path& folder) {
    std::string error;
    if (xbox::SaveDlcDirectory(local_state_, folder, &error)) {
      return true;
    }
    REXLOG_ERROR("xbox_dlc: {}", error);
    error_key_ = "recomp.xbox.dlc.save_failed";
    return false;
  }

  static std::string PathText(const fs::path& path) { return winrt::to_string(path.native()); }

  void Refresh() {
    entries_.clear();
    labels_.clear();
    if (levels_.empty()) {
      const auto active = xbox::ResolveDlcDirectory(local_state_);
      path_text_ = active == local_state_ / "DLCs" ? "LocalState/DLCs" : PathText(active);
      entries_.push_back(local_state_);
      labels_.emplace_back(localization::Text("recomp.xbox.dlc.local_storage"));
      if (active != local_state_ / "DLCs" && active != local_state_) {
        entries_.push_back(active);
        labels_.push_back(PathText(active));
      }
      for (unsigned index = 0; index < 26; ++index) {
        const fs::path root(std::wstring{static_cast<wchar_t>(L'A' + index), L':', L'\\'});
        const auto type = GetDriveTypeW(root.c_str());
        if ((type == DRIVE_REMOVABLE || type == DRIVE_FIXED || type == DRIVE_NO_ROOT_DIR) &&
            active != root &&
            xbox::CanBrowseDlcDirectory(root)) {
          entries_.push_back(root);
          labels_.push_back(PathText(root));
        }
      }
      return;
    }
    path_text_ = PathText(levels_.back());
    if (auto folders = xbox::ListXboxDlcFolders(levels_.back())) entries_ = std::move(*folders);
    else error_key_ = "recomp.xbox.dlc.unavailable";
    std::sort(entries_.begin(), entries_.end());
    for (const auto& entry : entries_) labels_.push_back(PathText(entry.filename()));
  }

  const fs::path& local_state_;
  std::future<FolderPickerResult> picker_;
  std::vector<fs::path> levels_;
  std::vector<fs::path> entries_;
  std::vector<std::string> labels_;
  std::string path_text_;
  std::string_view error_key_;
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
    const float folders_height = panel.folders.empty() ? 0.f : 245 * scale;
    const auto line_height = [&](ImFont* font, float size, std::string_view text) {
      return text.empty() ? 0.f : TextHeight(font, size, content_width, text) + spacing;
    };
    const float heading_height = line_height(theme_.heading_font, heading_size, panel.title);
    const float text_height = line_height(theme_.font, body_size, panel.message) +
        line_height(theme_.heading_font, subtitle_size, panel.heading) +
        line_height(theme_.font, body_size, panel.detail);
    const float footer_height = (panel.actions.front().empty() ? 0 : button_height + spacing) +
        (folders_height > 0 ? folders_height + spacing : 0) +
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
        DrawActions(panel, button_height, folders_height, scale, focused, pressed);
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
  virtual void ChooseAction(std::size_t action) = 0;
  virtual void ChooseFolder(std::size_t) {}
  virtual void CancelAction() {}
  virtual void Tick(bool) {}
  void OpenDlcBrowser(DlcFolderBrowser& browser) {
    browser.Open();
    ResetFolderSelection();
  }
  void GrantDlcFolderAccess(DlcFolderBrowser& browser) {
    browser.GrantAccess(ui_);
    ResetFolderSelection();
  }
  void DisarmPickerInput() { suppress_picker_input_ = true; }
  void ResetFolderSelection() {
    selection_ = 0;
    reset_folder_scroll_ = true;
  }
  std::size_t selection_ = 0;

 private:
  enum Command : unsigned {
    kUp = 1 << 0, kDown = 1 << 1, kLeft = 1 << 2, kRight = 1 << 3,
    kTab = 1 << 4, kActivate = 1 << 5, kBack = 1 << 6,
  };

  unsigned ReadPressed(bool focused) {
    unsigned held = 0;
    const auto key = ImGui::IsKeyDown;
    if (key(ImGuiKey_UpArrow)) held |= kUp;
    if (key(ImGuiKey_DownArrow)) held |= kDown;
    if (key(ImGuiKey_LeftArrow)) held |= kLeft;
    if (key(ImGuiKey_RightArrow)) held |= kRight;
    if (key(ImGuiKey_Tab)) held |= kTab;
    if (key(ImGuiKey_Enter) || key(ImGuiKey_Space)) held |= kActivate;
    if (key(ImGuiKey_Escape)) held |= kBack;
    using namespace rex::hid;
    for (unsigned user = 0; user < IInputSystem::kMaxUsers; ++user) {
      const auto reading = input_.GetState(user);
      if (!reading) continue;
      const auto& pad = reading->state;
      if ((pad.buttons & kPadDPadUp) || pad.thumb_ly > 16000) held |= kUp;
      if ((pad.buttons & kPadDPadDown) || pad.thumb_ly < -16000) held |= kDown;
      if ((pad.buttons & kPadDPadLeft) || pad.thumb_lx < -16000) held |= kLeft;
      if ((pad.buttons & kPadDPadRight) || pad.thumb_lx > 16000) held |= kRight;
      if (pad.buttons & kPadA) held |= kActivate;
      if (pad.buttons & kPadB) held |= kBack;
    }
    // The same press must never open the confirmation and apply the restore.
    const unsigned pressed = focused && previously_focused_ ? held & ~held_ : 0;
    previously_focused_ = focused;
    held_ = held;
    if (suppress_picker_input_) {
      if (focused && !(held & (kActivate | kBack))) suppress_picker_input_ = false;
      return pressed & ~(kActivate | kBack);
    }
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

  void DrawActions(const PanelContent& panel, float height, float folders_height, float scale,
                   bool focused, unsigned pressed) {
    const auto actions = std::span(panel.actions).first(
        std::ranges::find(panel.actions, std::string_view{}) - panel.actions.begin());
    const std::size_t folders = panel.folders.size();
    const std::size_t last = folders + actions.size() - 1;
    selection_ = std::min(selection_, last);
    if ((pressed & kUp) && selection_ > 0) --selection_;
    if ((pressed & kDown) && selection_ < last) ++selection_;
    if (pressed & kLeft) selection_ = selection_ > folders ? selection_ - 1 : folders;
    if (pressed & kRight) selection_ = selection_ < folders ? last : std::min(selection_ + 1, last);
    if (pressed & kTab) selection_ = (selection_ + 1) % (last + 1);

    std::optional<std::size_t> clicked;
    ImGui::PushFont(theme_.font, 22 * scale);
    if (folders != 0) {
      if (std::exchange(reset_folder_scroll_, false)) ImGui::SetNextWindowScroll(ImVec2(0, 0));
      ImGui::PushStyleColor(ImGuiCol_ScrollbarBg, ImVec4(.16f, .16f, .16f, 1));
      ImGui::PushStyleColor(ImGuiCol_ScrollbarGrab, ImVec4(.50f, .50f, .50f, 1));
      ImGui::PushStyleColor(ImGuiCol_ScrollbarGrabHovered, ImVec4(.62f, .62f, .62f, 1));
      ImGui::PushStyleColor(ImGuiCol_ScrollbarGrabActive, ImVec4(.72f, .72f, .72f, 1));
      if (ImGui::BeginChild("##dlc_folders", ImVec2(0, folders_height),
                            ImGuiChildFlags_None, ImGuiWindowFlags_AlwaysVerticalScrollbar)) {
        for (std::size_t i = 0; i < folders; ++i) {
          ImGui::PushID(static_cast<int>(i));
          // The label comes from disk. Draw it separately from the button ID.
          if (DrawAction("##folder", ImVec2(-1, height), i == selection_, scale)) clicked = i;
          const auto start = ImGui::GetItemRectMin();
          const auto end = ImGui::GetItemRectMax();
          const float padding = ImGui::GetStyle().FramePadding.x;
          const auto& name = panel.folders[i];
          auto& draw = *ImGui::GetWindowDrawList();
          draw.PushClipRect(start, end, true);
          draw.AddText(ImVec2(start.x + 2 * padding, start.y + (height - ImGui::GetFontSize()) / 2),
                       ImGui::GetColorU32(ImGuiCol_Text), name.data(), name.data() + name.size());
          draw.PopClipRect();
          if (i == selection_ && (pressed & (kUp | kDown | kTab))) ImGui::SetScrollHereY();
          ImGui::PopID();
        }
      }
      ImGui::EndChild();
      ImGui::PopStyleColor(4);
    }

    const float width = (ImGui::GetContentRegionAvail().x -
        (actions.size() - 1) * ImGui::GetStyle().ItemSpacing.x) / actions.size();
    const ImVec2 size(width, height);
    float label_width = 0;
    for (const auto action : actions) {
      if (!action.empty()) label_width = std::max(label_width, ImGui::CalcTextSize(action.data()).x);
    }
    const float label_space = width - 2 * ImGui::GetStyle().FramePadding.x;
    if (label_space > 0 && label_width > label_space) {
      ImGui::PopFont();
      ImGui::PushFont(theme_.font, 22 * scale * (label_space / label_width));
    }
    for (std::size_t i = 0; i < actions.size(); ++i) {
      if (i != 0) ImGui::SameLine();
      if (DrawAction(actions[i], size, i + folders == selection_, scale)) clicked = i + folders;
    }
    ImGui::PopFont();
    if (focused && !(pressed & kBack) && (clicked || (pressed & kActivate))) {
      const auto choice = clicked.value_or(selection_);
      if (choice < folders) ChooseFolder(choice);
      else ChooseAction(choice - folders);
    }
  }

  rex::ui::IUISystem& ui_;
  rex::hid::IInputSystem& input_;
  const rex::ui::ToastStyle& theme_;
  bool opened_ = false;
  bool previously_focused_ = false;
  bool suppress_picker_input_ = false;
  bool reset_folder_scroll_ = false;
  unsigned held_ = 0;
};

class AppModeDialog final : public StartupDialog {
 public:
  AppModeDialog(rex::ui::IUISystem& ui, rex::hid::IInputSystem& input,
                const fs::path& local_state, bool game_installed)
      : StartupDialog(ui, input), local_state_(local_state), browser_(local_state),
        game_installed_(game_installed) {}

 private:
  enum class Page { kWarning, kAdvanced, kDlc, kRestore };

  PanelContent Content() override {
    using localization::Text;
    if (page_ == Page::kDlc) {
      const auto result = browser_.Update();
      if (result != DlcFolderBrowser::Result::kOpen) {
        DisarmPickerInput();
        if (result == DlcFolderBrowser::Result::kSaved) DlcPathSaved();
      }
    }
    PanelContent panel{.title = Text("recomp.xbox.app_mode.title")};
    switch (page_) {
      case Page::kWarning:
        panel.message = Text("recomp.xbox.app_mode.body");
        panel.actions[0] = Text("recomp.settings.label.settings_mm_exit");
        if (game_installed_) panel.actions[1] = Text("recomp.xbox.app_mode.advanced");
        break;
      case Page::kAdvanced:
        panel.title = Text("recomp.xbox.app_mode.advanced");
        panel.detail = Text(status_key_.empty() ? "recomp.xbox.app_mode.advanced_description" : status_key_);
        panel.actions = {Text("recomp.xbox.dlc.path"), PresetLabel(RecoveryPreset::kDefault),
                         PresetLabel(RecoveryPreset::kPerformance)};
        break;
      case Page::kDlc:
        browser_.Describe(panel);
        break;
      case Page::kRestore:
        panel.heading = PresetLabel(preset_);
        panel.detail = Text("recomp.xbox.app_mode.confirm");
        panel.actions = {Text("recomp.settings.label.settings_restore_cancel"), panel.heading};
        break;
    }
    return panel;
  }

  void ChooseAction(std::size_t action) override {
    switch (page_) {
      case Page::kWarning:
        if (action == 0) rex::app::RequestShutdown(0);
        else if (game_installed_) {
          selection_ = 0;
          page_ = Page::kAdvanced;
        }
        break;
      case Page::kAdvanced:
        if (action == 0) {
          OpenDlcBrowser(browser_);
          page_ = Page::kDlc;
        } else {
          preset_ = action == 1 ? RecoveryPreset::kDefault : RecoveryPreset::kPerformance;
          selection_ = 0;
          page_ = Page::kRestore;
        }
        break;
      case Page::kDlc:
        if (action == 0) CancelAction();
        else if (action == 2) GrantDlcFolderAccess(browser_);
        else if (browser_.Save()) DlcPathSaved();
        break;
      case Page::kRestore:
        if (action == 1) {
          status_key_ = RestorePreset(local_state_, preset_) ? "recomp.xbox.app_mode.restored"
                                                             : "recomp.xbox.app_mode.restore_failed";
        }
        CancelAction();
        break;
    }
  }

  void DlcPathSaved() {
    status_key_ = "recomp.xbox.dlc.saved";
    selection_ = 0;
    page_ = Page::kAdvanced;
  }

  void ChooseFolder(std::size_t entry) override {
    browser_.Enter(entry);
    ResetFolderSelection();
  }

  void CancelAction() override {
    switch (page_) {
      case Page::kWarning:
        break;
      case Page::kAdvanced:
        selection_ = 1;
        page_ = Page::kWarning;
        break;
      case Page::kDlc:
        if (browser_.GoBack()) ResetFolderSelection();
        else {
          selection_ = 0;
          page_ = Page::kAdvanced;
        }
        break;
      case Page::kRestore:
        selection_ = preset_ == RecoveryPreset::kDefault ? 1 : 2;
        page_ = Page::kAdvanced;
        break;
    }
  }

  const fs::path& local_state_;
  DlcFolderBrowser browser_;
  const bool game_installed_;
  Page page_ = Page::kWarning;
  RecoveryPreset preset_ = RecoveryPreset::kDefault;
  std::string_view status_key_;
};

class SetupDialog final : public StartupDialog {
 public:
  SetupDialog(rex::ui::IUISystem& ui, rex::hid::IInputSystem& input,
              const std::filesystem::path& local_state, const xbox::ImportSources& sources)
      : StartupDialog(ui, input), local_state_(local_state), browser_(local_state) {
    ShowSources(sources);
    if (step_ == Step::kMissing) REXLOG_INFO("xbox_setup: waiting for a game source in LocalState/Import");
  }

  bool ReadyToLaunch() const { return ready_to_launch_; }

 private:
  enum class Step { kMissing, kOffer, kDetected, kDlcOffer, kDlcBrowse, kWorking, kFailed, kReady };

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
    UpdateSources();
    UpdateImport();
    if (step_ == Step::kDlcBrowse) {
      const auto result = browser_.Update();
      if (result != DlcFolderBrowser::Result::kOpen) {
        DisarmPickerInput();
        if (result == DlcFolderBrowser::Result::kSaved) StartImport(choice_);
      }
    }
    PanelContent panel{.title = Text("recomp.xbox.setup.title")};
    switch (step_) {
      case Step::kMissing:
        panel.message = Text("recomp.xbox.setup.input_needed");
        panel.detail = sources_.error;
        break;
      case Step::kOffer:
        panel.message = Text("recomp.xbox.setup.offer_ultimate");
        panel.actions = {Text("recomp.setup.download_ultimate"), Text("recomp.setup.skip_ultimate")};
        break;
      case Step::kDetected:
        panel.message = Text("recomp.xbox.setup.found_both");
        panel.progress = -static_cast<float>(ImGui::GetTime());
        break;
      case Step::kDlcOffer:
        panel.message = Text("recomp.xbox.dlc.install_offer");
        if (default_dlc_save_failed_) panel.detail = Text("recomp.xbox.dlc.save_failed");
        panel.actions = {Text("recomp.xbox.dlc.use_default"), Text("recomp.xbox.dlc.choose_folder")};
        break;
      case Step::kDlcBrowse:
        browser_.Describe(panel);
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
        if (choice_ != xbox::ImportChoice::kRetail) panel.actions[1] = Text("recomp.setup.skip_ultimate");
        break;
      case Step::kReady:
        panel.message = Text("recomp.xbox.setup.installed");
        panel.actions.front() = Text("recomp.xbox.setup.start_game");
        break;
    }
    return panel;
  }

  void ChooseAction(std::size_t action) override {
    switch (step_) {
      case Step::kOffer:
        OfferDlcPath(action == 0 ? xbox::ImportChoice::kDownloadUltimate : xbox::ImportChoice::kRetail);
        break;
      case Step::kDlcOffer:
        if (action == 0) {
          default_dlc_save_failed_ = !browser_.SaveDefault();
          if (!default_dlc_save_failed_) StartImport(choice_);
        } else {
          OpenDlcBrowser(browser_);
          step_ = Step::kDlcBrowse;
        }
        break;
      case Step::kDlcBrowse:
        if (action == 0) CancelAction();
        else if (action == 2) GrantDlcFolderAccess(browser_);
        else if (browser_.Save()) StartImport(choice_);
        break;
      case Step::kFailed:
        StartImport(action == 1 ? xbox::ImportChoice::kRetail : choice_);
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

  void ChooseFolder(std::size_t entry) override {
    browser_.Enter(entry);
    ResetFolderSelection();
  }

  void CancelAction() override {
    if (step_ == Step::kDlcBrowse) {
      if (browser_.GoBack()) ResetFolderSelection();
      else OfferDlcPath(choice_);
      return;
    }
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
      if (now - *detected_at_ >= 1.0) OfferDlcPath(xbox::ImportChoice::kLocalUltimate);
    }
    if (step_ == Step::kReady && !activation_held) {
      ready_to_launch_ = launch_requested_ || now - ready_at_ >= 8.0;
    }
  }

  void OfferDlcPath(xbox::ImportChoice choice) {
    choice_ = choice;
    step_ = Step::kDlcOffer;
    selection_ = 0;
    default_dlc_save_failed_ = false;
  }

  void ShowSources(xbox::ImportSources sources) {
    sources_ = std::move(sources);
    if (sources_.retail.empty() || !sources_.error.empty()) {
      step_ = Step::kMissing;
    } else {
      step_ = sources_.ultimate.empty() ? Step::kOffer : Step::kDetected;
    }
  }

  void UpdateSources() {
    if (step_ != Step::kMissing) return;
    if (source_scan_.valid()) {
      if (source_scan_.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return;
      try {
        ShowSources(source_scan_.get());
      } catch (const std::exception& error) {
        REXLOG_WARN("xbox_setup: import source check failed: {}", error.what());
      }
      if (step_ != Step::kMissing) {
        REXLOG_INFO("xbox_setup: detected a game source while waiting (local Ultimate: {})",
                    !sources_.ultimate.empty());
      }
      return;
    }
    const auto now = std::chrono::steady_clock::now();
    if (now < next_source_scan_) return;
    next_source_scan_ = now + std::chrono::seconds(1);
    try {
      source_scan_ = std::async(std::launch::async, [local = local_state_] {
        return xbox::FindImportSources(local);
      });
    } catch (const std::system_error& error) {
      REXLOG_WARN("xbox_setup: could not schedule an import source check: {}", error.what());
    }
  }

  void StartImport(xbox::ImportChoice choice) {
    choice_ = choice;
    step_ = Step::kWorking;
    selection_ = 0;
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
  xbox::ImportSources sources_;
  DlcFolderBrowser browser_;
  std::chrono::steady_clock::time_point next_source_scan_ =
      std::chrono::steady_clock::now() + std::chrono::seconds(1);
  std::future<xbox::ImportSources> source_scan_;
  Step step_ = Step::kMissing;
  xbox::ImportChoice choice_ = xbox::ImportChoice::kRetail;
  std::optional<double> detected_at_;
  double ready_at_ = 0.0;
  bool default_dlc_save_failed_ = false;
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
  StartupApp(std::uint64_t memory_limit, const xbox::GameStorage& storage)
      : App("rb_blitz"), memory_limit_(memory_limit), local_state_(storage.local_state),
        game_installed_(!storage.game_root.empty()) {}

  StartupApp(const std::filesystem::path& local_state, const xbox::ImportSources& sources)
      : App("rb_blitz"), local_state_(local_state), sources_(&sources) {}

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
    const auto diagnostics = cache / "Diagnostics";
    REX_TRY_VOID(log_root.SetText(SettingLayer::kTitle, diagnostics.string()));
    REX_TRY_VOID(REX_PATHS().config_file.SetText(SettingLayer::kRuntime, ""));
    REX_TRY_VOID(settings.SetText(SettingLayer::kTitle, "log.file_name",
                                  (diagnostics / "setup.log").string()));
    REX_TRY_VOID(settings.SetText(SettingLayer::kTitle, "log.max_file_size_bytes", "2097152"));
    REX_TRY_VOID(settings.SetText(SettingLayer::kTitle, "log.max_files", "1"));
    REXLOG_INFO("host_system: game_version={} xbox_setup\n{}", RBBLITZ_GAME_VERSION,
                diag::DescribeHostSystem());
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
      AppModeDialog dialog(GetUI(), GetInput(), local_state_, game_installed_);
      const auto registration = GetUI().AddDialog(dialog);
      App::OnRun();
      return;
    }
    SetupDialog dialog(GetUI(), GetInput(), local_state_, *sources_);
    const auto registration = GetUI().AddDialog(dialog);
    while (!dialog.ReadyToLaunch() && RunFrame()) {
      std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    launch_requested_ = dialog.ReadyToLaunch() && !rex::app::IsShutdownRequested();
  }

  std::optional<std::uint64_t> memory_limit_;
  const fs::path& local_state_;
  const xbox::ImportSources* sources_ = nullptr;
  bool game_installed_ = false;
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

int RunXboxAppModeDialog(std::uint64_t memory_limit, const xbox::GameStorage& storage) {
  StartupApp warning(memory_limit, storage);
  if (warning.Init(rex::CLIArgList{})) warning.Run();
  return warning.Shutdown();
}

bool RunXboxSetupDialog(const std::filesystem::path& local_state, const xbox::ImportSources& sources) {
  StartupApp setup(local_state, sources);
  if (setup.Init(rex::CLIArgList{})) setup.Run();
  return setup.Shutdown() == 0 && setup.LaunchRequested();
}

}  // namespace rb_blitz::ui
