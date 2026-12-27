// SPDX-License-Identifier: GPL-2.0-only
// rb_blitz - ReXGlue Recompiled Project
//
// The small, SDK-free helpers declared in src/settings/model.h. The id table is the one
// place that maps a SettingId to its stable token; schema.cpp maps it to its storage key.
// Keeping the two apart is what lets the bridge carry a token without knowing the file
// layout.

#include "settings/model.h"

#include <algorithm>
#include <cstdio>
#include <utility>

namespace rb_blitz::settings {

bool SplitLegacyResolution(const Value& resolution, Value* aspect, Value* scale) {
  if (!aspect || !scale || resolution.kind != ValueKind::kResolution) return false;
  Value ratio, multiplier;
  ratio.kind = multiplier.kind = ValueKind::kEnum;
  ratio.text = multiplier.text = "auto";
  if (!IsAutoResolution(resolution)) {
    if (resolution.width <= 0 || resolution.height <= 0) return false;
    for (const auto& entry : {std::pair{16, 9}, {16, 10}, {4, 3}, {21, 9}, {32, 9}}) {
      if (int64_t(resolution.width) * entry.second == int64_t(resolution.height) * entry.first)
        ratio.text = std::to_string(entry.first) + ":" + std::to_string(entry.second);
    }
    if (ratio.text == "auto") return false;
    // First verify that the legacy dimensions were an exact measured layout.
    // Its 540-line layout made 1080p at 2x; carrying that literal scale into
    // the new 720-line baseline would increase both memory and GPU work.
    for (const int height : {720, 540}) {
      if (resolution.height % height) continue;
      const int factor = resolution.height / height;
      if (factor < 1 || factor > 3 || resolution.width % factor) continue;
      const int width = resolution.width / factor;
      if (width < 640 || width > 1920 || (width & 15)) continue;
      multiplier.text = std::to_string(factor) + "x";
      break;
    }
    if (multiplier.text == "auto") return false;
    const int baseline = ratio.text == "32:9" ? 540 : 720;
    const int new_scale = std::max(1, std::min(3, resolution.height / baseline));
    multiplier.text = std::to_string(new_scale) + "x";
  }
  *aspect = std::move(ratio);
  *scale = std::move(multiplier);
  return true;
}

std::string_view SettingIdToken(SettingId id) {
  switch (id) {
    case SettingId::kButtonScheme:
      return "scheme";
    case SettingId::kButtonLayoutMode:
      return "layout_mode";
    case SettingId::kInvertFaceButtons:
      return "invert_face_buttons";
    case SettingId::kTouchLaneSwipe:
      return "touch_lane_swipe";
    case SettingId::kHideExitGame:
      return "hide_exit_game";
    case SettingId::kHidePauseAchievements:
      return "hide_pause_achievements";
    case SettingId::kHidePauseExitGame:
      return "hide_pause_exit_game";
    case SettingId::kQuickRestart:
      return "quick_restart";
    case SettingId::kShowRunComparison:
      return "show_run_comparison";
    case SettingId::kTouchButtons:
      return "touch_buttons";
    case SettingId::kTouchMotionDeploy:
      return "touch_motion_deploy";
    case SettingId::kTouchShakeDeploy:
      return "touch_shake_deploy";
    case SettingId::kTarget:
      return "target";
    case SettingId::kDlcScanThreads:
      return "dlc_scan_threads";
    case SettingId::kDlcMenuSongs:
      return "dlc_menu_songs";
    case SettingId::kPlayCurrentSong:
      return "play_current_song";
    case SettingId::kRefreshMusicLibrary:
      return "refresh_music_library";
    case SettingId::kUnlockAll:
      return "unlock_all";
    case SettingId::kUnlockOnlineAchievements:
      return "unlock_online_achievements";
    case SettingId::kHideAchievements:
      return "hide_achievements";
    case SettingId::kAchievementSize:
      return "achievement_size";
    case SettingId::kUnlockPowerups:
      return "unlock_powerups";
    case SettingId::kLoadGuard:
      return "load_guard";
    case SettingId::kStartup:
      return "startup";
    case SettingId::kLanguage:
      return "language";
    case SettingId::kOrientation:
      return "orientation";
    case SettingId::kInterfaceOrientation:
      return "interface_orientation";
    case SettingId::kGameplayOrientation:
      return "gameplay_orientation";
    case SettingId::kInterfaceResolution:
      return "interface_resolution";
    case SettingId::kGameplayResolution:
      return "gameplay_resolution";
    case SettingId::kInterfaceRenderScale:
      return "interface_render_scale";
    case SettingId::kGameplayRenderScale:
      return "gameplay_render_scale";
    case SettingId::kMobileRenderScaleMode:
      return "mobile_render_scale_mode";
    case SettingId::kForce16By9:
      return "force_16_by_9";
    case SettingId::kAspectRatio:
      return "aspect_ratio";
    case SettingId::kRenderScale:
      return "render_scale";
    case SettingId::kResolution:
      return "resolution";
    case SettingId::kVsync:
      return "vsync";
    case SettingId::kFpsCounter:
      return "fps_counter";
    case SettingId::kFpsLimit:
      return "fps_limit";
    case SettingId::kRenderer:
      return "renderer";
    case SettingId::kAntiAliasing:
      return "anti_aliasing";
    case SettingId::kFiltering:
      return "filtering";
    case SettingId::kDisplay:
      return "display";
    case SettingId::kLetterbox:
      return "letterbox";
    case SettingId::kHideOfflinePrompts:
      return "hide_offline_prompts";
    case SettingId::kHideMainMenu:
      return "hide_main_menu";
    case SettingId::kHiddenMainMenu:
      return "hidden_main_menu";
    case SettingId::kHideHud:
      return "hide_hud";
    case SettingId::kGoldProgress:
      return "goldprogress";
    case SettingId::kProgressBar:
      return "progressbar";
    case SettingId::kShowTimer:
      return "show_timer";
    case SettingId::kShowPb:
      return "show_pb";
    case SettingId::kShowSteak:
      return "show_steak";
    case SettingId::kInputViewer:
      return "input_viewer";
    case SettingId::kBackgroundMusicNavigation:
      return "background_music_navigation";
    case SettingId::kMusicPlayer:
      return "music_player";
    case SettingId::kSettingsLabels:
      return "settings_labels";
    case SettingId::kSettingsLabelSize:
      return "settings_label_size";
    case SettingId::kScrollbarShortcuts:
      return "scrollbar_shortcuts";
    case SettingId::kHideDownloadContent:
      return "hide_download_content";
    case SettingId::kShowMessages:
      return "show_messages";
    case SettingId::kShowRecommendations:
      return "show_recommendations";
    case SettingId::kShowCurrency:
      return "show_currency";
    case SettingId::kHiddenSongsInSearch:
      return "hidden_songs_in_search";
    case SettingId::kGroupSongVersions:
      return "group_song_versions";
    case SettingId::kAutoHideFailedSongs:
      return "auto_hide_failed_songs";
    case SettingId::kUnhideAllSongs:
      return "unhide_all_songs";
    case SettingId::kShowMessagesRecommendations:
      return "show_messages_recommendations";
    case SettingId::kRhythmVerse:
      return "rhythmverse";
    case SettingId::kRhythmVerseGuitar:
      return "rhythmverse_guitar";
    case SettingId::kRhythmVerseBass:
      return "rhythmverse_bass";
    case SettingId::kRhythmVerseDrums:
      return "rhythmverse_drums";
    case SettingId::kRhythmVerseVocals:
      return "rhythmverse_vocals";
    case SettingId::kRhythmVerseKeys:
      return "rhythmverse_keys";
    case SettingId::kPrecisionMode:
      return "precision_mode";
    case SettingId::kNotePrecision:
      return "note_precision";
    case SettingId::kDisableRandomWiggles:
      return "disable_random_wiggles";
    case SettingId::kCameraAngle:
      return "camera_angle";
    case SettingId::kGameSpeed:
      return "game_speed";
    case SettingId::kDisableDof:
      return "disable_dof";
    case SettingId::kDisablePlots:
      return "disable_plots";
    case SettingId::kForcePlot:
      return "forceplot";
    case SettingId::kForceSkybox:
      return "which_skybox";
    case SettingId::kGems:
      return "gems";
    case SettingId::kUnknown:
      break;
  }
  return "unknown";
}

bool ValueEquals(const Value& lhs, const Value& rhs) {
  if (lhs.kind != rhs.kind) {
    return false;
  }
  switch (lhs.kind) {
    case ValueKind::kNone:
      return true;
    case ValueKind::kBool:
      return lhs.boolean == rhs.boolean;
    case ValueKind::kInt:
      return lhs.integer == rhs.integer;
    case ValueKind::kEnum:
    case ValueKind::kString:
      return lhs.text == rhs.text;
    case ValueKind::kList:
      return lhs.list == rhs.list;
    case ValueKind::kResolution:
      return lhs.width == rhs.width && lhs.height == rhs.height;
  }
  return false;
}

std::string ValueToString(const Value& value) {
  switch (value.kind) {
    case ValueKind::kNone:
      return "<none>";
    case ValueKind::kBool:
      return value.boolean ? "true" : "false";
    case ValueKind::kInt: {
      char buffer[16];
      std::snprintf(buffer, sizeof(buffer), "%d", value.integer);
      return buffer;
    }
    case ValueKind::kEnum:
    case ValueKind::kString:
      return value.text;
    case ValueKind::kList: {
      std::string out = "[";
      for (std::size_t i = 0; i < value.list.size(); ++i) {
        if (i != 0) {
          out += ", ";
        }
        out += value.list[i];
      }
      out += "]";
      return out;
    }
    case ValueKind::kResolution: {
      char buffer[32];
      std::snprintf(buffer, sizeof(buffer), "%dx%d", value.width, value.height);
      return buffer;
    }
  }
  return "<invalid>";
}

bool IsAction(SettingId id) {
  return id == SettingId::kUnlockOnlineAchievements || id == SettingId::kUnhideAllSongs;
}

std::string_view CategoryToken(Category category) {
  switch (category) {
    case Category::kGeneral:
      return "general";
    case Category::kGraphics:
      return "graphics";
    case Category::kInterface:
      return "interface";
    case Category::kGameplay:
      return "gameplay";
    case Category::kController:
      return "controller";
  }
  return "general";
}

std::string_view ProviderToken(Provider provider) {
  switch (provider) {
    case Provider::kNative:
      return "native";
    case Provider::kUltimate:
      return "ultimate";
  }
  return "native";
}

std::string_view WidgetToken(WidgetKind widget) {
  switch (widget) {
    case WidgetKind::kBoolean:
      return "boolean";
    case WidgetKind::kHorizontalSelect:
      return "horizontal_select";
    case WidgetKind::kSubmenu:
      return "submenu";
    case WidgetKind::kBooleanWithSubmenu:
      return "boolean_with_submenu";
    case WidgetKind::kAction:
      return "action";
  }
  return "boolean";
}

// Stable strategy tokens used by the schema, diagnostics and application seam.
std::string_view ApplicationStrategyToken(ApplicationStrategy strategy) {
  switch (strategy) {
    case ApplicationStrategy::kHot:
      return "hot";
    case ApplicationStrategy::kMenuReturn:
      return "menu_return";
    case ApplicationStrategy::kNextSong:
      return "next_song";
    case ApplicationStrategy::kRestart:
      return "restart";
  }
  return "restart";
}

std::string_view ApplyBoundaryToken(ApplyBoundary boundary) {
  switch (boundary) {
    case ApplyBoundary::kNow: return "now";
    case ApplyBoundary::kMenuReturn: return "menu_return";
    case ApplyBoundary::kNextSong: return "next_song";
    case ApplyBoundary::kProcessRestart: return "process_restart";
  }
  return "process_restart";
}

std::string_view ApplyPhaseToken(ApplyPhase phase) {
  switch (phase) {
    case ApplyPhase::kApplied: return "applied";
    case ApplyPhase::kQueued: return "queued";
    case ApplyPhase::kDeferred: return "deferred";
    case ApplyPhase::kRefused: return "refused";
    case ApplyPhase::kFailed: return "failed";
  }
  return "failed";
}

std::string_view SourceToken(Source source) {
  switch (source) {
    case Source::kCompiledDefault:
      return "compiled_default";
    case Source::kRecommendedFirstRun:
      return "recommended_first_run";
    case Source::kSettingsFile:
      return "settings_file";
    case Source::kDeveloperConfig:
      return "developer_config";
    case Source::kEnvironment:
      return "environment";
    case Source::kCommandLine:
      return "command_line";
    case Source::kProvider:
      return "provider";
  }
  return "compiled_default";
}

std::string_view OriginToken(Origin origin) {
  switch (origin) {
    case Origin::kDefault:
      return "default";
    case Origin::kAutomatic:
      return "automatic";
    case Origin::kManual:
      return "manual";
  }
  return "default";
}

std::string_view CommitStatusToken(CommitStatus status) {
  switch (status) {
    case CommitStatus::kSaved:
      return "saved";
    case CommitStatus::kNoChanges:
      return "no_changes";
    case CommitStatus::kConflict:
      return "conflict";
    case CommitStatus::kInvalid:
      return "invalid";
    case CommitStatus::kIoError:
      return "io_error";
    case CommitStatus::kPartial:
      return "partial";
  }
  return "no_changes";
}

}  // namespace rb_blitz::settings
