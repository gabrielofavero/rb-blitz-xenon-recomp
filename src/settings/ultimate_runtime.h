// SPDX-License-Identifier: GPL-2.0-only
// Typed values and guest commands for the installed Ultimate provider.
#pragma once

#include <algorithm>
#include <array>
#include <atomic>
#include <cstdint>
#include <cstring>
#include <map>
#include <optional>
#include <span>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "settings/ultimate_adapter.h"
#include "ui/dtb_author.h"

namespace rb_blitz::settings::ultimate_runtime {

inline constexpr std::string_view kValuePrefix = "rbbz-settings/ultimate/value/";
inline constexpr std::string_view kTrialQuery = "rbbz-settings/ultimate/trial-enabled";
inline constexpr std::string_view kSongBeginQuery = "rbbz-ultimate/song-begin";
inline constexpr std::string_view kSongAppliedQuery = "rbbz-ultimate/song-applied";
inline constexpr std::string_view kSongSetPrefix = "rbbz-ultimate/song-set/";
inline constexpr std::string_view kLoadingGameplayBeginQuery = "rbbz-ultimate/loading-gameplay-begin";
inline constexpr std::string_view kGameSpeedAppliedQuery = "rbbz-ultimate/game-speed-applied";
inline constexpr std::string_view kTrackWigglesAppliedQuery = "rbbz-ultimate/track-wiggles-applied";
inline constexpr std::string_view kSelectionTrialQuery = "rbbz-ultimate/selection-trial";
inline constexpr std::string_view kSelectionSetQuery = "rbbz-ultimate/selection-set/show_pb";
inline constexpr std::string_view kSelectionAppliedQuery = "rbbz-ultimate/selection-applied";
inline constexpr char kHudRouteQuery[] = "rbbz-ultimate/hud-live";
inline constexpr char kHudRefreshMethod[] = "rbbz_refresh_ultimate_hud";
inline constexpr std::string_view kHudAppliedPrefix = "rbbz-ultimate/hud-applied/";
inline constexpr std::string_view kUnlockAllCommitOffline = "rbbz-ultimate/unlock-all/commit-offline";
inline constexpr std::string_view kUnlockAllCommitOnline = "rbbz-ultimate/unlock-all/commit-online";
inline constexpr std::string_view kUnlockAllClear = "rbbz-ultimate/unlock-all/clear";

inline std::atomic<bool> g_unlock_all_route_ready{false};
inline void SetUnlockAllRouteReady(bool ready) {
  g_unlock_all_route_ready.store(ready, std::memory_order_release);
}
inline bool UnlockAllRouteReady() {
  return g_unlock_all_route_ready.load(std::memory_order_acquire);
}

inline bool PatchUnlockAllRecord(const std::vector<uint8_t>& source, std::vector<uint8_t>* output,
                                 std::string* reason) {
  using namespace ui::dtb;
  std::vector<Node> roots;
  RootHeader header;
  if (!Parse(source.data(), source.size(), &roots, &header, reason)) return false;
  const auto named = [](const Node& node, uint32_t tag, std::string_view name) {
    return node.tag == tag && node.text == name;
  };
  Node* route = nullptr;
  for (auto& root : roots) {
    if (root.tag != kCommand || root.kids.size() < 3 ||
        !named(root.kids[2], kSymbol, "splash_panel")) continue;
    for (auto& method : root.kids) {
      if (method.tag != kArray || method.kids.empty() ||
          !named(method.kids[0], kSymbol, "check_trial")) continue;
      for (auto& statement : method.kids) {
        if (statement.tag != kCommand) continue;
        for (auto& child : statement.kids) {
          if (child.tag != kCommand || child.kids.size() != 3 ||
              !named(child.kids[0], kSymbol, "if")) continue;
          const auto& condition = child.kids[1];
          const auto& setter = child.kids[2];
          if (condition.tag != kCommand || condition.kids.size() != 3 ||
              !named(condition.kids[0], kSymbol, "&&") ||
              !named(condition.kids[1], kVar, "unlockall") ||
              setter.tag != kCommand || setter.kids.size() != 2 ||
              !named(setter.kids[1], kSymbol, "set_unlock_all")) continue;
          if (route) {
            if (reason) *reason = "multiple Ultimate splash unlock routes";
            return false;
          }
          route = &child;
        }
      }
    }
  }
  if (!route) {
    if (reason) *reason = "the Ultimate splash unlock route changed";
    return false;
  }
  auto condition = route->kids[1].kids[2];  // The provider's own offline check.
  auto setter = route->kids[2];
  *route = Node::Command({Node::Symbol("if"), std::move(condition),
      Node::Command({Node::Symbol("if_else"), Node::Var("unlockall"), std::move(setter),
          Node::Command({Node::Symbol("file_exists"), Node::String(kUnlockAllClear)})})}, route->line);
  *output = Compile(roots, header);
  return true;
}

inline bool IsHudBinding(const ultimate_adapter::RowBinding& binding) {
  switch (binding.id) {
    case SettingId::kHideHud:
    case SettingId::kGoldProgress:
    case SettingId::kProgressBar:
    case SettingId::kShowTimer:
    case SettingId::kShowPb:
    case SettingId::kShowSteak:
    case SettingId::kInputViewer:
      return true;
    default:
      return false;
  }
}

inline std::atomic<bool> g_hud_route_ready{false};
inline void SetHudRouteReady(bool ready) {
  g_hud_route_ready.store(ready, std::memory_order_release);
}
inline bool HudRouteReady() {
  return g_hud_route_ready.load(std::memory_order_acquire);
}

inline std::string HudAppliedPath(std::string_view token) {
  return std::string(kHudAppliedPrefix) + std::string(token);
}

// These eight provider globals are read by the installed ulti_game_enter record while it builds
// the HUD, camera or gem visuals. Other provider settings have different or untraced consumers.
inline constexpr std::array<std::string_view, 8> kSongEntryTokens = {
    "interface.progressbar", "interface.show_timer", "interface.show_steak",
    "interface.input_viewer", "interface.hide_hud", "interface.letterbox",
    "gameplay.camera_angle", "gameplay.gems"};

inline std::atomic<bool> g_song_entry_route_ready{false};
inline void SetSongEntryRouteReady(bool ready) {
  g_song_entry_route_ready.store(ready, std::memory_order_release);
}
inline bool SongEntryRouteReady() {
  return g_song_entry_route_ready.load(std::memory_order_acquire);
}

inline std::atomic<bool> g_loading_gameplay_route_ready{false};
inline void SetLoadingGameplayRouteReady(bool ready) {
  g_loading_gameplay_route_ready.store(ready, std::memory_order_release);
}
inline bool LoadingGameplayRouteReady() {
  return g_loading_gameplay_route_ready.load(std::memory_order_acquire);
}

inline std::atomic<bool> g_gems_loader_route_ready{false};
inline void SetGemsLoaderRouteReady(bool ready) {
  g_gems_loader_route_ready.store(ready, std::memory_order_release);
}
inline bool GemsLoaderRouteReady() {
  return g_gems_loader_route_ready.load(std::memory_order_acquire);
}

inline std::atomic<bool> g_game_speed_route_ready{false};
inline void SetGameSpeedRouteReady(bool ready) {
  g_game_speed_route_ready.store(ready, std::memory_order_release);
}
inline bool GameSpeedRouteReady() {
  return g_game_speed_route_ready.load(std::memory_order_acquire);
}

inline std::atomic<bool> g_track_wiggles_route_ready{false};
inline void SetTrackWigglesRouteReady(bool ready) {
  g_track_wiggles_route_ready.store(ready, std::memory_order_release);
}
inline bool TrackWigglesRouteReady() {
  return g_track_wiggles_route_ready.load(std::memory_order_acquire);
}

inline std::atomic<bool> g_selection_route_ready{false};
inline void SetSelectionRouteReady(bool ready) {
  g_selection_route_ready.store(ready, std::memory_order_release);
}
inline bool SelectionRouteReady() {
  return g_selection_route_ready.load(std::memory_order_acquire);
}

inline bool CanRunSongEntry(const ultimate_adapter::ProviderRuntime& provider,
                            bool route_ready, bool trial_enabled,
                            bool bridge_enabled, bool forward_only) {
  (void)trial_enabled;
  return bridge_enabled && !forward_only && route_ready &&
         provider.Active() && provider.shape.ok;
}

inline bool CanRunTrial(const ultimate_adapter::ProviderRuntime& provider,
                        bool route_ready, bool trial_enabled,
                        bool bridge_enabled, bool forward_only) {
  return trial_enabled && CanRunSongEntry(provider, route_ready, trial_enabled,
                                          bridge_enabled, forward_only);
}

inline bool IsSongEntryBinding(const ultimate_adapter::RowBinding& binding) {
  return std::find(kSongEntryTokens.begin(), kSongEntryTokens.end(), binding.token) !=
         kSongEntryTokens.end();
}

inline bool IsProductionSongEntryBinding(const ultimate_adapter::RowBinding& binding) {
  return binding.id == SettingId::kCameraAngle || binding.id == SettingId::kGems;
}

inline const ultimate_adapter::RowBinding* ProductionSongEntryBindingForPath(std::string_view path) {
  if (!path.starts_with(kSongSetPrefix)) return nullptr;
  const auto* binding = ultimate_adapter::BindingForToken(path.substr(kSongSetPrefix.size()));
  return binding && IsProductionSongEntryBinding(*binding) ? binding : nullptr;
}

inline std::string SongSetPath(std::string_view token) {
  return std::string(kSongSetPrefix) + std::string(token);
}

// A song-entry completion may acknowledge a queued row only after that row's guarded guest
// assignment ran. A failed value guard must leave the row deferred for a later song or restart.
class SongEntryReceipt {
 public:
  void Queue(const std::map<SettingId, Value>& changed, uint64_t revision,
             bool trial_enabled = true) {
    for (const auto token : kSongEntryTokens) {
      const auto* binding = ultimate_adapter::BindingForToken(token);
      if (!binding || binding->id == SettingId::kLetterbox || IsProductionSongEntryBinding(*binding) ||
          (!trial_enabled && binding->id != SettingId::kShowTimer) ||
          changed.find(binding->id) == changed.end()) continue;
      pending_[binding->id] = revision;
      witnessed_.erase(binding->id);
    }
  }

  bool Witness(std::string_view path) {
    if (!path.starts_with(kSongSetPrefix)) return false;
    const auto* binding = ultimate_adapter::BindingForToken(path.substr(kSongSetPrefix.size()));
    if (!binding || !IsSongEntryBinding(*binding) || IsProductionSongEntryBinding(*binding))
      return false;
    if (pending_.contains(binding->id)) witnessed_.insert(binding->id);
    return true;
  }

  bool Ready(uint64_t revision) const {
    if (pending_.empty()) return false;
    for (const auto& [id, queued_revision] : pending_)
      if (queued_revision > revision || !witnessed_.contains(id)) return false;
    return true;
  }

  void BeginSong() { witnessed_.clear(); }

  void Complete() {
    pending_.clear();
    witnessed_.clear();
  }

 private:
  std::map<SettingId, uint64_t> pending_;
  std::set<SettingId> witnessed_;
};

class SelectionReceipt {
 public:
  void Queue(const std::map<SettingId, Value>& changed, uint64_t revision) {
    if (!changed.contains(SettingId::kShowPb)) return;
    pending_revision_ = revision;
    witnessed_ = false;
  }
  void Begin() { witnessed_ = false; }
  bool Witness(std::string_view path) {
    if (path != kSelectionSetQuery) return false;
    if (pending_revision_) witnessed_ = true;
    return true;
  }
  bool Ready(uint64_t revision) const {
    return pending_revision_ && *pending_revision_ <= revision && witnessed_;
  }
  void Complete() {
    pending_revision_.reset();
    witnessed_ = false;
  }
 private:
  std::optional<uint64_t> pending_revision_;
  bool witnessed_ = false;
};

inline SettingId NextSongHelpSetting(std::string_view symbol) {
  constexpr std::pair<std::string_view, SettingId> rows[]{
      {"settings_hud_hide", SettingId::kHideHud},
      {"settings_hud_progress", SettingId::kProgressBar},
      {"settings_hud_timer", SettingId::kShowTimer},
      {"settings_hud_streak", SettingId::kShowSteak},
      {"settings_hud_input", SettingId::kInputViewer},
      {"settings_camera", SettingId::kCameraAngle},
      {"settings_gems", SettingId::kGems},
      {"settings_speed", SettingId::kGameSpeed},
      {"settings_wiggles", SettingId::kDisableRandomWiggles},
      {"settings_disable_plots", SettingId::kDisablePlots},
      {"settings_force_plot", SettingId::kForcePlot},
      {"settings_force_skybox", SettingId::kForceSkybox},
      {"settings_note_precision", SettingId::kNotePrecision},
      {"settings_note_precision_default", SettingId::kNotePrecision},
      {"settings_note_precision_loose", SettingId::kNotePrecision},
      {"settings_note_precision_precise", SettingId::kNotePrecision}};
  for (const auto& [row, id] : rows)
    if (row == symbol) return id;
  return SettingId::kUnknown;
}

inline std::string HelpSymbolForApplicationState(std::string_view symbol,
                                                  const Snapshot& snapshot) {
  const SettingId id = symbol == "settings_hud_pb" ? SettingId::kShowPb : NextSongHelpSetting(symbol);
  if (id == SettingId::kUnknown) return std::string(symbol);
  for (const FieldState& field : snapshot.fields) {
    if (field.id == id && field.application_phase == ApplyPhase::kDeferred &&
        field.application_boundary == ApplyBoundary::kNextSong) {
      if (id == SettingId::kShowPb) return "settings_hud_pb_next_selection";
      return std::string(symbol) + "_next_song";
    }
  }
  return std::string(symbol);
}

struct RuntimeValue {
  enum class Kind : uint8_t { kInt, kFloat, kSymbol } kind = Kind::kInt;
  uint32_t scalar = 0;  // integer value or IEEE-754 float bits
  std::string symbol;
};

inline std::string ValuePath(std::string_view token) {
  return std::string(kValuePrefix) + std::string(token);
}

inline const ultimate_adapter::RowBinding* BindingForValuePath(std::string_view path) {
  if (!path.starts_with(kValuePrefix)) return nullptr;
  return ultimate_adapter::BindingForToken(path.substr(kValuePrefix.size()));
}

// The installed provider reads most settings while constructing a song or its widgets. Assigning
// those globals from a paused song cannot rebuild already-created objects, and Game Speed can
// desynchronize transport and judgment. Gold Star Progress is read by the score callback after
// resume, so it is the sole bounded in-song assignment trial. Keep its strategy restart-scoped
// until a same-process consumer observation confirms the effect.
inline bool CanTrialDuringSong(const ultimate_adapter::RowBinding& binding) {
  return binding.id == SettingId::kGoldProgress;
}

// The provider's globals use integer booleans and choice positions, symbols for plots and gems,
// and a fractional float for Game Speed. Resolve payload-owned choices against this installation,
// never against a fixed token list. The caller must supply the value from a durable commit.
inline bool EncodeRuntimeValue(const ultimate_adapter::ProviderRuntime& provider,
                               const ultimate_adapter::RowBinding& binding, const Value& value,
                               RuntimeValue* out, std::string* reason = nullptr) {
  const auto fail = [&](const char* why) {
    if (reason) *reason = why;
    return false;
  };
  if (!provider.Active() || !provider.shape.ok) return fail("Ultimate provider is not active and compatible");
  if (out == nullptr || ultimate_adapter::BindingForToken(binding.token) != &binding)
    return fail("unknown Ultimate binding");
  RuntimeValue result;
  if (binding.kind == ultimate_adapter::RowKind::kBool) {
    if (value.kind != ValueKind::kBool) return fail("boolean value required");
    result.scalar = value.boolean ? 1u : 0u;
  } else if (binding.id == SettingId::kGameSpeed) {
    if (value.kind != ValueKind::kInt || value.integer < 100 || value.integer > 150 ||
        value.integer % 5 != 0) return fail("unsupported Game Speed percentage");
    result.kind = RuntimeValue::Kind::kFloat;
    const float speed = static_cast<float>(value.integer) / 100.0f;
    std::memcpy(&result.scalar, &speed, sizeof(speed));
  } else if (binding.id == SettingId::kCameraAngle) {
    if (value.kind != ValueKind::kEnum) return fail("Camera Angle token required");
    const int index = value.text == "default" ? 0 : value.text == "high" ? 1
                      : value.text == "low" ? 2 : -1;
    if (index < 0) return fail("unknown Camera Angle token");
    result.scalar = static_cast<uint32_t>(index);
  } else if (binding.position_value) {
    if (value.kind != ValueKind::kEnum) return fail("provider choice token required");
    const auto* choices = provider.ChoicesFor(binding.variable);
    if (choices == nullptr) return fail("provider choice list unavailable");
    const auto found = std::find(choices->begin(), choices->end(), value.text);
    if (found == choices->end()) return fail("token missing from installed provider choice list");
    if (binding.id == SettingId::kForcePlot && found != choices->begin()) {
      result.kind = RuntimeValue::Kind::kSymbol;
      result.symbol = *found;
    } else {
      result.scalar = static_cast<uint32_t>(found - choices->begin());
    }
  } else if (binding.id == SettingId::kGems) {
    if (value.kind != ValueKind::kEnum) return fail("Gems token required");
    const auto* choices = provider.ChoicesFor(binding.variable);
    if (choices == nullptr || std::find(choices->begin(), choices->end(), value.text) == choices->end())
      return fail("token missing from installed provider choice list");
    result.kind = RuntimeValue::Kind::kSymbol;
    result.symbol = value.text;
  } else {
    return fail("Ultimate binding has no runtime codec");
  }
  *out = std::move(result);
  if (reason) reason->clear();
  return true;
}

// Insert this command only at a guest-thread boundary where the setting's consumer may refresh.
// The file_exists guard prevents an absent, inactive, incompatible or invalid provider value from
// assigning a bogus zero. read_file returns the typed scalar selected by EncodeRuntimeValue.
inline ui::dtb::Node GuestAssignmentFor(const ultimate_adapter::RowBinding& binding) {
  using ui::dtb::Node;
  const std::string path = ValuePath(binding.token);
  return Node::Command({Node::Symbol("if"),
                        Node::Command({Node::Symbol("file_exists"), Node::String(path)}),
                        Node::Command({Node::Symbol("set"), Node::Var(binding.variable),
                                       Node::Command({Node::Symbol("read_file"), Node::String(path)})})});
}

inline ui::dtb::Node SongEntryAssignmentFor(const ultimate_adapter::RowBinding& binding) {
  using ui::dtb::Node;
  Node guarded = GuestAssignmentFor(binding);
  Node assignment = std::move(guarded.kids[2]);
  guarded.kids[2] = Node::Command({
      Node::Symbol("do"), std::move(assignment),
      Node::Command({Node::Symbol("file_exists"), Node::String(SongSetPath(binding.token))})});
  return guarded;
}

inline constexpr std::string_view kCameraPrepared = "rbbz_camera_prepared";
inline constexpr std::string_view kGemsPrepared = "rbbz_gems_prepared";
inline constexpr std::string_view kGemsForAttempt = "rbbz_gems_for_attempt";
inline constexpr std::string_view kSpeedPrepared = "rbbz_speed_prepared";
inline constexpr std::string_view kSpeedForAttempt = "rbbz_speed_for_attempt";
inline constexpr std::string_view kSpeedAwaitingBeat = "rbbz_speed_awaiting_beat";

inline ui::dtb::Node SetGuestFlag(std::string_view variable, bool enabled) {
  using ui::dtb::Node;
  return Node::Command({Node::Symbol("set"), Node::Var(variable), Node::Int(enabled ? 1 : 0)});
}

inline ui::dtb::Node PrepareGameplayValue(const ultimate_adapter::RowBinding& binding,
                                          std::string_view destination, std::string_view flag) {
  using ui::dtb::Node;
  Node guarded = GuestAssignmentFor(binding);
  guarded.kids[2].kids[1] = Node::Var(destination);
  guarded.kids.push_back(SetGuestFlag(flag, true));
  return guarded;
}

inline bool PatchLoadingGameplayRecord(const std::vector<uint8_t>& source,
                                       std::vector<uint8_t>* output,
                                       std::string* reason = nullptr) {
  using namespace ui::dtb;
  if (!output) return false;
  std::vector<Node> roots;
  RootHeader header;
  if (!Parse(source.data(), source.size(), &roots, &header, reason)) return false;
  const auto* gems = ultimate_adapter::BindingForToken("gameplay.gems");
  const auto* speed = ultimate_adapter::BindingForToken("gameplay.game_speed");
  Node* enter = nullptr;
  size_t load_index = 0;
  for (auto& root : roots) {
    if (root.tag != kCommand || root.kids.size() < 4 || root.kids[0].text != "new" ||
        root.kids[1].text != "LoadingScreen" || root.kids[2].text != "loading_screen") continue;
    for (auto& method : root.kids) {
      if (method.tag != kArray || method.kids.empty() || method.kids[0].text != "enter")
        continue;
      for (size_t i = 1; i < method.kids.size(); ++i) {
        const Node& statement = method.kids[i];
        if (statement.tag != kCommand || statement.kids.size() != 1 ||
            statement.kids[0].text != "load_gems") continue;
        if (enter) {
          if (reason) *reason = "the Ultimate loading screen has multiple gem loaders";
          return false;
        }
        enter = &method;
        load_index = i;
      }
    }
  }
  if (!enter || !gems || !speed) {
    if (reason) *reason = "the Ultimate loading gameplay route changed";
    return false;
  }
  // Gems must use the selected visual assets when LoadingScreen calls the provider loader.
  // Stage the speed separately until game entry so the preceding game cannot see it.
  enter->kids.insert(enter->kids.begin() + load_index, Node::Command({Node::Symbol("do"),
      SetGuestFlag(kGemsPrepared, false), SetGuestFlag(kSpeedPrepared, false),
      SetGuestFlag(kSpeedAwaitingBeat, false),
      Node::Command({Node::Symbol("if"),
          Node::Command({Node::Symbol("file_exists"), Node::String(kLoadingGameplayBeginQuery)}),
          PrepareGameplayValue(*gems, kGemsForAttempt, kGemsPrepared),
          Node::Command({Node::Symbol("if"), Node::Var(kGemsPrepared),
              Node::Command({Node::Symbol("set"), Node::Var(gems->variable),
                             Node::Var(kGemsForAttempt)})}),
          PrepareGameplayValue(*speed, kSpeedForAttempt, kSpeedPrepared)})}));
  *output = Compile(roots, header);
  if (reason) reason->clear();
  return true;
}

inline bool PatchGemsLoaderRecord(const std::vector<uint8_t>& source,
                                  std::vector<uint8_t>* output, std::string* reason = nullptr) {
  using namespace ui::dtb;
  if (!output) return false;
  std::vector<Node> roots;
  RootHeader header;
  if (!Parse(source.data(), source.size(), &roots, &header, reason)) return false;
  Node* cleanup = nullptr;
  for (auto& root : roots) {
    if (root.tag != kCommand || root.kids.size() != 3 || root.kids[0].text != "func" ||
        root.kids[1].text != "load_gems") continue;
    Node& refresh = root.kids[2];
    if (refresh.tag != kCommand || refresh.kids.size() < 3 || refresh.kids[0].text != "unless")
      continue;
    for (auto& statement : refresh.kids) {
      if (statement.tag != kCommand || statement.kids.size() != 3 ||
          statement.kids[0].text != "if" || statement.kids[1].tag != kVar ||
          statement.kids[1].text != "gems_dir") continue;
      const auto& discard = statement.kids[2];
      if (discard.tag == kCommand && discard.kids.size() == 2 && discard.kids[0].text == "delete" &&
          discard.kids[1].tag == kVar && discard.kids[1].text == "gems_dir") cleanup = &statement;
    }
  }
  if (!cleanup) {
    if (reason) *reason = "the Ultimate gem directory cleanup changed";
    return false;
  }
  // Styles without an asset directory leave this variable unset. Clear the old object after
  // deletion so the next pickup cannot use it when testing whether its style already matches.
  cleanup->kids.push_back(SetGuestFlag("gems_dir", false));
  *output = Compile(roots, header);
  if (reason) reason->clear();
  return true;
}

inline bool PatchBeatmatcherRecord(const std::vector<uint8_t>& source,
                                  std::vector<uint8_t>* output, std::string* reason = nullptr) {
  using namespace ui::dtb;
  if (!output) return false;
  std::vector<Node> roots;
  RootHeader header;
  if (!Parse(source.data(), source.size(), &roots, &header, reason)) return false;
  Node* speed = nullptr;
  for (auto& root : roots) {
    if (root.tag != kArray || root.kids.empty() || root.kids[0].text != "sixteenth_note") continue;
    for (auto& statement : root.kids) {
      if (statement.tag != kCommand || statement.kids.size() != 3 ||
          statement.kids[0].text != "audio" || statement.kids[1].text != "set_music_speed")
        continue;
      const Node& value = statement.kids[2];
      if (value.tag == kCommand && value.kids.size() == 3 && value.kids[0].text == "max" &&
          value.kids[1].tag == kVar && value.kids[1].text == "speedmod" &&
          value.kids[2].tag == kFloat && value.kids[2].scalar == 0x3f800000) speed = &statement;
    }
  }
  if (!speed) {
    if (reason) *reason = "the Ultimate beatmatcher music speed consumer changed";
    return false;
  }
  const auto line = speed->line;
  *speed = Node::Command({Node::Symbol("do"), std::move(*speed),
      Node::Command({Node::Symbol("if"), Node::Var(kSpeedAwaitingBeat),
          SetGuestFlag(kSpeedAwaitingBeat, false),
          Node::Command({Node::Symbol("file_exists"), Node::String(kGameSpeedAppliedQuery)})})},
      line);
  *output = Compile(roots, header);
  if (reason) reason->clear();
  return true;
}

inline bool PatchTrackWigglesRecord(const std::vector<uint8_t>& source,
                                   std::vector<uint8_t>* output, std::string* reason = nullptr) {
  using namespace ui::dtb;
  if (!output) return false;
  std::vector<Node> roots;
  RootHeader header;
  if (!Parse(source.data(), source.size(), &roots, &header, reason)) return false;
  const auto* binding = ultimate_adapter::BindingForToken("gameplay.disable_random_wiggles");
  if (!binding) return false;
  Node* consumer = nullptr;
  for (auto& root : roots) {
    if (root.tag != kArray || root.kids.empty() || root.kids[0].text != "curvature") continue;
    for (auto& property : root.kids) {
      if (property.tag != kArray || property.kids.size() != 2 ||
          property.kids[0].text != "apply_random_wiggles") continue;
      Node& value = property.kids[1];
      if (value.tag == kCommand && value.kids.size() == 2 && value.kids[0].text == "!" &&
          value.kids[1].tag == kVar && value.kids[1].text == binding->variable) consumer = &value;
    }
  }
  if (!consumer) {
    if (reason) *reason = "the Ultimate track wiggles consumer changed";
    return false;
  }
  // Track construction evaluates this config expression for each new geometry. Keep the
  // original provider value as fallback and send the resulting boolean to the native caller.
  const auto path = ValuePath(binding->token);
  const auto result = Node::Var("rbbz_apply_random_wiggles");
  const auto line = consumer->line;
  *consumer = Node::Command({Node::Symbol("if_else"),
      Node::Command({Node::Symbol("file_exists"), Node::String(path)}),
      Node::Command({Node::Symbol("do"), Node::Array({result,
          Node::Command({Node::Symbol("!"),
              Node::Command({Node::Symbol("read_file"), Node::String(path)})})}),
          Node::Command({Node::Symbol("file_exists"), Node::String(kTrackWigglesAppliedQuery)}),
          result}),
      std::move(*consumer)}, line);
  *output = Compile(roots, header);
  if (reason) reason->clear();
  return true;
}

inline bool PatchSongSelectionRecord(const std::vector<uint8_t>& source,
                                     std::vector<uint8_t>* patched,
                                     std::string* reason = nullptr) {
  using ui::dtb::Node;
  const auto fail = [&](const char* why) {
    if (reason) *reason = why;
    return false;
  };
  if (!patched) return fail("no output for song-selection record");
  const auto* binding = ultimate_adapter::BindingForToken("interface.show_pb");
  if (!binding || binding->variable != "show_pb") return fail("Personal Best binding changed");
  std::vector<Node> roots;
  ui::dtb::RootHeader header;
  std::string parse_error;
  if (!ui::dtb::Parse(source.data(), source.size(), &roots, &header, &parse_error))
    return fail("cannot parse song-selection record");
  Node* panel = nullptr;
  for (Node& root : roots)
    if (root.tag == ui::dtb::kCommand && root.kids.size() >= 3 &&
        root.kids[0].text == "new" && root.kids[1].text == "SongSelectPanel" &&
        root.kids[2].text == "song_select_panel") panel = &root;
  if (!panel) return fail("song-selection panel changed");
  Node* enter = nullptr;
  const Node* update = nullptr;
  const Node* select = nullptr;
  for (Node& child : panel->kids) {
    if (child.tag != ui::dtb::kArray || child.kids.empty()) continue;
    if (child.kids[0].text == "enter") enter = &child;
    if (child.kids[0].text == "update_current_song") update = &child;
    if (child.kids[0].text == "SELECT_MSG") select = &child;
  }
  const auto reads_pb = [](const auto& self, const Node& node) -> bool {
    if (node.tag == ui::dtb::kVar && node.text == "show_pb") return true;
    return std::any_of(node.kids.begin(), node.kids.end(), [&](const Node& child) {
      return self(self, child);
    });
  };
  if (!enter || !update || !select || !reads_pb(reads_pb, *update) ||
      !reads_pb(reads_pb, *select))
    return fail("Personal Best selection consumers changed");
  Node guarded = GuestAssignmentFor(*binding);
  Node assignment = std::move(guarded.kids[2]);
  guarded.kids[2] = Node::Command({Node::Symbol("do"), std::move(assignment),
      Node::Command({Node::Symbol("file_exists"), Node::String(kSelectionSetQuery)})});
  enter->kids.insert(enter->kids.begin() + 1, Node::Command({
      Node::Symbol("if"),
      Node::Command({Node::Symbol("file_exists"), Node::String(kSelectionTrialQuery)}),
      Node::Command({Node::Symbol("do"), std::move(guarded),
          Node::Command({Node::Symbol("file_exists"), Node::String(kSelectionAppliedQuery)})})}));
  *patched = ui::dtb::Compile(roots, header);
  if (reason) reason->clear();
  return true;
}

// The generated archive substitutes this provider-owned script only when its installed shape
// matches the read sites above. Apply the attempt's values before the original roots execute.
// Camera and Gems acknowledge after the original roots have returned. Game Speed acknowledges
// separately when the existing beatmatcher callback passes the activated value to audio.
inline bool PatchSongEntryRecord(const std::vector<uint8_t>& source,
                                 std::vector<uint8_t>* patched, std::string* reason = nullptr) {
  using ui::dtb::Node;
  const auto fail = [&](const char* why) {
    if (reason) *reason = why;
    return false;
  };
  if (patched == nullptr) return fail("no output for song-entry record");
  std::vector<Node> roots;
  ui::dtb::RootHeader header;
  std::string parse_error;
  if (!ui::dtb::Parse(source.data(), source.size(), &roots, &header, &parse_error))
    return fail("cannot parse installed song-entry record");
  if (roots.size() != 3 || roots[1].tag != ui::dtb::kCommand ||
      roots[1].kids.empty() || roots[1].kids[0].text != "with")
    return fail("installed song-entry command layout changed");
  const auto contains_var = [](const auto& self, const Node& node, std::string_view variable) -> bool {
    if (node.tag == ui::dtb::kVar && node.text == variable) return true;
    return std::any_of(node.kids.begin(), node.kids.end(), [&](const Node& child) {
      return self(self, child, variable);
    });
  };
  const auto has_timer_consumer = [](const auto& self, const Node& node) -> bool {
    if (node.tag == ui::dtb::kCommand && node.kids.size() == 3 &&
        node.kids[0].text == "timer.lbl" && node.kids[1].text == "set_showing" &&
        node.kids[2].tag == ui::dtb::kVar && node.kids[2].text == "show_timer")
      return true;
    return std::any_of(node.kids.begin(), node.kids.end(), [&](const Node& child) {
      return self(self, child);
    });
  };
  if (!std::any_of(roots.begin(), roots.end(), [&](const Node& root) {
        return has_timer_consumer(has_timer_consumer, root);
      })) return fail("timer visibility consumer is absent from installed record");
  std::vector<Node> assignments{Node::Symbol("do")};
  for (const auto token : kSongEntryTokens) {
    const auto* binding = ultimate_adapter::BindingForToken(token);
    if (binding == nullptr) return fail("missing song-entry binding");
    if (!std::any_of(roots.begin(), roots.end(), [&](const Node& root) {
          return contains_var(contains_var, root, binding->variable);
        })) return fail("song-entry consumer is absent from installed record");
    if (binding->id != SettingId::kShowTimer && !IsProductionSongEntryBinding(*binding))
      assignments.push_back(SongEntryAssignmentFor(*binding));
  }
  const auto* timer = ultimate_adapter::BindingForToken("interface.show_timer");
  const auto* camera = ultimate_adapter::BindingForToken("gameplay.camera_angle");
  const auto* gems = ultimate_adapter::BindingForToken("gameplay.gems");
  const auto* speed = ultimate_adapter::BindingForToken("gameplay.game_speed");
  if (!timer || !camera || !gems || !speed) return fail("missing production song-entry binding");
  roots.insert(roots.begin(), Node::Command({
      Node::Symbol("if"),
      Node::Command({Node::Symbol("file_exists"), Node::String(kTrialQuery)}),
      Node::Command(std::move(assignments))}));
  roots.insert(roots.begin(), Node::Command({
      Node::Symbol("if"),
      Node::Command({Node::Symbol("file_exists"), Node::String(kSongBeginQuery)}),
      SongEntryAssignmentFor(*timer), SetGuestFlag(kCameraPrepared, false),
      PrepareGameplayValue(*camera, camera->variable, kCameraPrepared),
      Node::Command({Node::Symbol("if"), Node::Var(kGemsPrepared),
          Node::Command({Node::Symbol("set"), Node::Var(gems->variable),
                         Node::Var(kGemsForAttempt)})}),
      Node::Command({Node::Symbol("if"), Node::Var(kSpeedPrepared),
          Node::Command({Node::Symbol("set"), Node::Var(speed->variable),
                         Node::Var(kSpeedForAttempt)}),
          SetGuestFlag(kSpeedPrepared, false), SetGuestFlag(kSpeedAwaitingBeat, true)})}));
  const auto acknowledge = [](std::string_view prepared, std::string_view token) {
    return Node::Command({Node::Symbol("if"), Node::Var(prepared), SetGuestFlag(prepared, false),
        Node::Command({Node::Symbol("file_exists"), Node::String(SongSetPath(token))})});
  };
  roots.push_back(Node::Command({Node::Symbol("do"),
      acknowledge(kCameraPrepared, camera->token), acknowledge(kGemsPrepared, gems->token),
      Node::Command({Node::Symbol("file_exists"), Node::String(kSongAppliedQuery)})}));
  *patched = ui::dtb::Compile(roots, header);
  if (reason) reason->clear();
  return true;
}

}  // namespace rb_blitz::settings::ultimate_runtime
