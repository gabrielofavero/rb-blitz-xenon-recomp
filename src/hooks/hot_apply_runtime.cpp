// SPDX-License-Identifier: GPL-2.0-only
// rb_blitz - ReXGlue Recompiled Project
//
// P9's runtime applier. See src/hooks/hot_apply_runtime.h for the two constraints this file obeys;
// this is their implementation.

#include "settings/runtime_values.h"
#include "hooks/hot_apply_runtime.h"
#include "hooks/anti_aliasing_runtime.h"
#include "hooks/offline_powerups.h"

#include <atomic>
#include <string>
#include <map>
#include <thread>

#include "settings/runtime_settings.h"
#include <rex/logging/log_category.h>

#include "settings/schema.h"
#include "settings/boot.h"
#include "settings/cvars.h"
#include "assets/texture_override.h"
#include "loading/load_policy.h"
#include "store/store_settings.h"
#include "store/store_catalogue.h"
#include "hooks/render_settings.h"
#include "hooks/menu_filter.h"
#include "hooks/shell_music.h"
#include "settings/resolution_profiles.h"

namespace rb_blitz::settings {
namespace {

std::atomic<uint64_t> g_controller_scheme_ticket{0};

// The cvar a hot row writes, by name, and the wire token the guest names it by. One entry per row
// the applier knows; a row that is `hot` in the schema but absent here is refused honestly (the
// seam reports `kNoApplier` and the row keeps its restart).
struct HotRow {
  SettingId id;
  const char* token;
  const char* cvar;
};

constexpr HotRow kHotRows[] = {
    {SettingId::kDlcMenuSongs, "general.dlc_menu_songs", "enhancements_menu_dlc_songs"},
    {SettingId::kBackgroundMusicNavigation, "interface.background_music_navigation", "enhancements_background_music_nav"},
    {SettingId::kMusicPlayer, "interface.music_player", "enhancements_music_player"},
    {SettingId::kHideAchievements, "general.hide_achievements", "enhancements_hide_achievements"},
    {SettingId::kUnlockPowerups, "general.unlock_powerups", "enhancements_unlock_powerups"},
    {SettingId::kShowRunComparison, "interface.show_run_comparison", "show_run_comparison"},
    {SettingId::kLoadGuard, "general.load_guard", "song_load_guard"},
    {SettingId::kHiddenSongsInSearch, "interface.hidden_songs_in_search", "hidden_songs_in_search"},
    {SettingId::kAutoHideFailedSongs, "interface.auto_hide_failed_songs", "auto_hide_failed_songs"},
    {SettingId::kVsync, "graphics.vsync", "vsync"},
    {SettingId::kFiltering, "graphics.filtering", "anisotropic_override"},
    {SettingId::kFpsLimit, "graphics.fps_limit", "fps_limit"},
    {SettingId::kFpsCounter, "graphics.fps_counter", "fps_counter"},
    // The caption overlay's switch (owner request, 2026-10-14). Its cvar is defined by the game
    // itself (src/ui/help_overlay.cpp) and read on every draw, so the write takes effect on the
    // next frame; the row is `kHot` in the schema for that measured reason.
    {SettingId::kSettingsLabels, "interface.settings_labels", "settings_help_overlay"},
    {SettingId::kSettingsLabelSize, "interface.settings_label_size", "settings_help_size"},
    {SettingId::kScrollbarShortcuts, "interface.scrollbar_shortcuts", "scrollbar_shortcuts"},
    {SettingId::kAchievementSize, "general.achievement_size", "achievement_size"},
    {SettingId::kTouchLaneSwipe, "controller.touch_lane_swipe", "touch_lane_swipe"},
    {SettingId::kTouchButtons, "controller.touch_buttons", "touch_buttons"},
    {SettingId::kTouchMotionDeploy, "controller.touch_motion_deploy", "touch_motion_deploy"},
};

// Store workers and guest visibility queries read the same immutable settings snapshot.
struct StoreRow {
  SettingId id;
  const char* token;
};

constexpr StoreRow kStoreRows[] = {
    {SettingId::kRhythmVerse, "general.rhythmverse"},
    {SettingId::kRhythmVerseGuitar, "general.rhythmverse_guitar"},
    {SettingId::kRhythmVerseBass, "general.rhythmverse_bass"},
    {SettingId::kRhythmVerseDrums, "general.rhythmverse_drums"},
    {SettingId::kRhythmVerseVocals, "general.rhythmverse_vocals"},
    {SettingId::kRhythmVerseKeys, "general.rhythmverse_keys"},
};

const StoreRow* FindStoreRow(SettingId id) {
  for (const StoreRow& row : kStoreRows) {
    if (row.id == id) {
      return &row;
    }
  }
  return nullptr;
}

constexpr char kCvarError[] = "the applier has no cvar for this row";

// The value as the cvar's own text form. `vsync` is a bool cvar; a value of the wrong kind is
// refused rather than spelled, because a guessed spelling is how a write silently does nothing.
bool CvarText(SettingId id, const Value& value, std::string* out) {
  if (id == SettingId::kFiltering) {
    int32_t filter = 0;
    if (value.kind != ValueKind::kEnum || !FilteringToCvarValue(value.text, &filter)) return false;
    *out = std::to_string(filter);
    return true;
  }
  if (id == SettingId::kFpsLimit || id == SettingId::kFpsCounter) {
    if (value.kind != ValueKind::kEnum) return false;
    *out = value.text;
    return true;
  }
  if (id == SettingId::kTouchMotionDeploy) {
    if (value.kind != ValueKind::kEnum ||
        (value.text != "tilt" && value.text != "shake" && value.text != "none")) return false;
    *out = value.text;
    return true;
  }
  if (id == SettingId::kTouchLaneSwipe) {
    if (value.kind != ValueKind::kEnum ||
        (value.text != "inverted" && value.text != "normal")) return false;
    *out = value.text;
    return true;
  }
  if (id == SettingId::kSettingsLabelSize) {
    if (value.kind != ValueKind::kEnum ||
        (value.text != "normal" && value.text != "big" && value.text != "biggest")) return false;
    *out = value.text;
    return true;
  }
  if (id == SettingId::kAchievementSize) {
    if (value.kind != ValueKind::kEnum ||
        (value.text != "small" && value.text != "normal" && value.text != "big")) return false;
    *out = value.text;
    return true;
  }
  if (id == SettingId::kLoadGuard) {
    uint32_t seconds = 0;
    if (value.kind != ValueKind::kEnum || !loading::ParseLoadGuardSeconds(value.text, &seconds)) return false;
    *out = value.text;
    return true;
  }
  if (value.kind != ValueKind::kBool) {
    return false;
  }
  *out = value.boolean ? "true" : "false";
  return true;
}

// The write, performed on its own thread: this never runs on the guest thread.
bool WriteCvar(const std::string& name, const std::string& text, std::string* error) {
  const std::string before = rb_blitz::settings::InspectRuntimeSetting(name).active_value;
  if (before.empty()) {
    *error = "the cvar '" + name + "' is not defined in this build";
    return false;
  }
  if (before == text) {
    REXLOG_INFO("hot_apply: '{}' is already {}; nothing to write", name, text);
    return true;
  }
  if (!rb_blitz::settings::WriteRuntimeSetting(name, text, rex::SettingLayer::kRuntime).accepted()) {
    *error = "the cvar '" + name + "' refused the value '" + text + "'";
    return false;
  }
  // Read it back: "the setter returned true" is not the evidence the seam promises, and a
  // lifecycle that quietly ignores the write must not be reported as applied.
  const std::string after = rb_blitz::settings::InspectRuntimeSetting(name).active_value;
  if (after != text) {
    *error = "the cvar '" + name + "' still reads '" + after + "' after the write";
    return false;
  }
  REXLOG_INFO("hot_apply: {} = {} (was {}), applied to the running game", name, after, before);
  return true;
}

class CvarHotApplier : public HotApplier {
 public:
  std::vector<HotApplyOutcome> ApplyBatch(
      const std::map<SettingId, Value>& values) override {
    std::map<SettingId, Value> store_rows;
    std::map<SettingId, Value> other_rows;
    for (const auto& [id, value] : values) {
      (FindStoreRow(id) ? store_rows : other_rows)[id] = value;
    }
    std::map<SettingId, HotApplyOutcome> by_id;
    if (!store_rows.empty()) {
      std::string error;
      const bool applied = store::ApplyCommittedRows(store_rows, &error);
      for (const auto& [id, value] : store_rows) {
        (void)value;
        by_id[id] = {id, applied ? HotApplyStatus::kApplied : HotApplyStatus::kRefused,
                     applied ? std::string{} : error};
      }
      if (applied)
        if (store_rows.contains(SettingId::kRhythmVerse) && store::Settings()->enabled)
          store::RequestCatalogueRefreshNow("RhythmVerse was enabled");
        REXLOG_INFO("hot_apply: published {} RhythmVerse settings in one store snapshot",
                    store_rows.size());
    }
    for (HotApplyOutcome& outcome : HotApplier::ApplyBatch(other_rows))
      by_id[outcome.id] = std::move(outcome);
    std::vector<HotApplyOutcome> outcomes;
    outcomes.reserve(values.size());
    for (const auto& [id, value] : values) {
      (void)value;
      outcomes.push_back(std::move(by_id.at(id)));
    }
    return outcomes;
  }

  bool Knows(SettingId id) const override {
    if (id == SettingId::kShowCurrency) return true;
    if (id == SettingId::kAntiAliasing) return true;
    if (id == SettingId::kMobileRenderScaleMode) return true;
    if (IsResolutionProfile(id) || IsDesktopDisplaySetting(id)) return true;
    if (IsControllerLayoutSetting(id) || id == SettingId::kInvertFaceButtons) return true;
    if (FindStoreRow(id) != nullptr) {
      return true;
    }
    for (const HotRow& row : kHotRows) {
      if (row.id == id) {
        return true;
      }
    }
    return false;
  }

  bool Apply(SettingId id, const Value& value, std::string* error) override {
    if (id == SettingId::kAntiAliasing) return QueueAntiAliasing(value, error);
    if (id == SettingId::kShowCurrency) {
      if (value.kind != ValueKind::kBool) {
        *error = "currency visibility must be a boolean";
        return false;
      }
      menu_filter::SetRuntimeCurrencyVisibility(value.boolean);
      return true;
    }
    if (id == SettingId::kUnlockPowerups && !offline_powerups::RoutesReady()) {
      *error = "the offline powerup route is unavailable";
      return false;
    }
#if defined(RB_BLITZ_IOS) || defined(RB_BLITZ_ANDROID) || defined(RB_BLITZ_XBOX_UWP)
    if (id == SettingId::kMobileRenderScaleMode) {
      if (value.kind != ValueKind::kEnum) {
        *error = "unsupported mobile graphics mode";
        return false;
      }
      return ApplyMobileGraphicsMode(ParseMobileRenderScaleMode(value.text), error);
    }
#else
    if (id == SettingId::kMobileRenderScaleMode) {
      if (value.kind != ValueKind::kEnum ||
          (value.text != "off" && !IsAdaptiveMobileMode(ParseMobileRenderScaleMode(value.text)))) {
        *error = "unsupported desktop graphics mode";
        return false;
      }
      return ApplyDesktopGraphicsMode(ParseMobileRenderScaleMode(value.text), error);
    }
#endif
    if (IsResolutionProfile(id)) return QueueResolutionProfile(id, value, error);
    if (IsDesktopDisplaySetting(id)) {
      auto* boot = boot::SettingsBoot::Current();
      auto* service = boot ? boot->service() : nullptr;
      if (!service) {
        *error = "desktop settings are unavailable";
        return false;
      }
      if (id != SettingId::kForce16By9)
        return QueueDesktopDisplaySetting(id, value, {}, {}, error);
      const bool previous_aspect = service->UsesForcedResolutionAspect();
      service->SetResolutionProfileAspect(value.boolean);
      const std::map<SettingId, Value> profiles{
          {SettingId::kInterfaceResolution, service->EffectiveValue(SettingId::kInterfaceResolution)},
          {SettingId::kGameplayResolution, service->EffectiveValue(SettingId::kGameplayResolution)}};
      const bool queued = QueueDesktopDisplaySetting(id, value, service->ResolutionProfileDisplay(),
                                                     profiles, error);
      if (!queued) service->SetResolutionProfileAspect(previous_aspect);
      return queued;
    }
    if (id == SettingId::kInvertFaceButtons) {
      assets::SetManualFaceButtonInversion(value.boolean);
      return true;
    }
    if (IsControllerLayoutSetting(id)) {
      const auto* boot = boot::SettingsBoot::Current();
      const auto* service = boot ? boot->service() : nullptr;
      const Value mode = id == SettingId::kButtonLayoutMode ? value :
          service ? service->EffectiveValue(SettingId::kButtonLayoutMode) : Value{};
      const Value scheme = id == SettingId::kButtonScheme ? value :
          service ? service->EffectiveValue(SettingId::kButtonScheme) : Value{};
      uint64_t ticket = 0;
      if (mode.kind != ValueKind::kEnum || scheme.kind != ValueKind::kEnum ||
          !assets::ConfigureControllerLayout(mode.text == "auto", scheme.text,
              service && service->EffectiveValue(SettingId::kInvertFaceButtons).boolean, &ticket)) {
        g_controller_scheme_ticket.store(0, std::memory_order_release);
        *error = "controller layouts are unavailable";
        return false;
      }
      g_controller_scheme_ticket.store(ticket, std::memory_order_release);
      REXLOG_INFO("button_schemes: queued selected layout '{}' ticket={} for the next GPU frame",
                  value.text, ticket);
      return true;
    }
    if (const StoreRow* store_row = FindStoreRow(id)) {
      // Host-side only: the snapshot is immutable and swapped under a mutex, so this is safe on the
      // thread the commit arrives on and needs no worker thread of its own.
      if (!store::ApplyCommittedRow(id, value, error)) {
        return false;
      }
      if (id == SettingId::kRhythmVerse && value.boolean)
        store::RequestCatalogueRefreshNow("RhythmVerse was enabled");
      REXLOG_INFO("hot_apply: {} = {}, applied to the store's settings snapshot", store_row->token,
                  value.boolean ? "true" : "false");
      return true;
    }

    const HotRow* row = nullptr;
    for (const HotRow& candidate : kHotRows) {
      if (candidate.id == id) {
        row = &candidate;
        break;
      }
    }
    if (row == nullptr) {
      *error = kCvarError;
      return false;
    }
    std::string text;
    if (!CvarText(id, value, &text)) {
      *error = "the row's value is not the kind its cvar takes";
      return false;
    }
    // The host thread, and the join that makes "applied" mean "written and read back".
    bool ok = false;
    std::string thread_error;
    std::thread worker([&row, &text, &ok, &thread_error] {
      ok = WriteCvar(row->cvar, text, &thread_error);
      if (ok && (row->id == SettingId::kDlcMenuSongs || row->id == SettingId::kBackgroundMusicNavigation ||
                 row->id == SettingId::kMusicPlayer)) {
        shell_music::QueueMusicSettings(title::enhancements_menu_dlc_songs.Get(),
            title::enhancements_background_music_nav.Get(), title::enhancements_music_player.Get());
      }
    });
    worker.join();
    if (!ok) {
      *error = thread_error;
      return false;
    }
    if (id == SettingId::kUnlockPowerups && !offline_powerups::SetEnabled(value.boolean)) {
      *error = "the offline powerup route is no longer available";
      return false;
    }
    return true;
  }
};

CvarHotApplier& Instance() {
  static CvarHotApplier applier;
  return applier;
}

}  // namespace

HotApplier* RuntimeHotApplier() { return &Instance(); }

uint64_t RuntimeControllerSchemeTicket() {
  return g_controller_scheme_ticket.load(std::memory_order_acquire);
}

SettingId IdForToken(std::string_view token) {
  // The vocabulary now lives with the table it searches (P11a moved it to schema.cpp), because the
  // boot's service-backed sink needs it and that module is SDK-free. This stays as the name the
  // channel has always called.
  return schema::IdForToken(token);
}

std::string_view HotRowToken(SettingId id) {
  if (id == SettingId::kShowCurrency) return "interface.show_currency";
  if (id == SettingId::kButtonScheme) return "controller.scheme";
  if (id == SettingId::kButtonLayoutMode) return "controller.layout_mode";
  if (id == SettingId::kInvertFaceButtons) return "controller.invert_face_buttons";
  for (const StoreRow& row : kStoreRows) {
    if (row.id == id) {
      return row.token;
    }
  }
  for (const HotRow& row : kHotRows) {
    if (row.id == id) {
      return row.token;
    }
  }
  return {};
}

std::string HotApplierSummary() {
  std::string out = "controller.scheme -> GPU texture override, interface.show_currency -> menu visibility";
  for (const HotRow& row : kHotRows) {
    if (!out.empty()) {
      out += ", ";
    }
    out += row.token;
    out += " -> cvar '";
    out += row.cvar;
    out += "'";
  }
  for (const StoreRow& row : kStoreRows) {
    if (!out.empty()) {
      out += ", ";
    }
    out += row.token;
    out += " -> store snapshot";
  }
  return out.empty() ? std::string("none") : out;
}

}  // namespace rb_blitz::settings
