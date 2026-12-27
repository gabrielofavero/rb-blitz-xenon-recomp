// SPDX-License-Identifier: GPL-2.0-only
// rb_blitz - ReXGlue Recompiled Project
//
// The guest half of the typed settings channel (P1 of docs/settings/plan.md).
// src/hooks/settings_bridge.h holds the transport decision and the frame rules; this file is the
// overridden guest builtins that carry it, plus the boot line that reports them.
//
// Why overridden guest functions and not a file hook: the title's own script builtins are ordinary
// recompiled functions, so a strong `extern "C" REX_FUNC(sub_...)` replaces every call site while
// `__imp__sub_...` stays the original - the pattern already used by src/hooks/ultimate.cpp and
// src/hooks/shell_music.cpp. It adds **no** `Nt*` definition, so the read/query hooks owned by
// src/hooks/menu_filter.cpp and src/hooks/dlc_refresh.cpp keep their single strong definitions.
//
// Measured addresses and ABI (docs/settings/architecture.md (part 1, the bridge) Ã‚Â§2, from the
// pinned retail image and the recompiled bodies):
//
//   0x8241DFB0  file_exists(path)     -> writes {bool, type 0} into the caller's 8-byte result
//   0x8241DE48  write_file(path, data) -> writes {0, 0}
//   0x8241DD48  read_file(path)       -> native type-16 binding-row array
//   0x823F9538  node -> string: takes the argument's payload field address (arg i's payload is
//               at `*(u32*)r4 + 8 + 8*i`) and returns a guest string pointer
//
// The rule for all three hooks is the same and is the reason the channel is safe:
//
//   * a path in the exact `rbbz-settings/` namespace is **ours** - it is parsed, dispatched and
//     answered here, and the original is *not* called, because a name in our namespace is a name
//     no content file can have;
//   * every other path is forwarded to the original **exactly once**, unchanged.
//
// Faithful behaviour is therefore "no content file is named like that": with the channel idle the
// hooks only add a prefix comparison to a call the title already makes, and the game is the
// game it was. `settings_bridge_forward_only` is the diagnostic that makes even our own namespace
// forward, so the no-op forwarded hook can be compared against the answering one in one boot.
//
// The cvar registry is read once, in Configure(), on a host thread: a guest thread must not touch
// it (project rule, docs/plans/cancelled/2026-10-10-song-cache-plan.md Ã‚Â§7). The hooks only read the
// cached flags.

#include "settings/runtime_values.h"
#include "platform/guest_memory.h"
#include "settings/resolution_profiles.h"
#include "hooks/settings_bridge.h"
#include "hooks/settings_bridge_hooks.h"
#include "hooks/content_progress.h"
#include "hooks/dlc_refresh.h"
#include "library/song_management_guest.h"
#include "ui/notifications.h"
#include "ui/download_prompt.h"
#include "ui/download_queue_view.h"
#include "localization/format.h"
#include "graphics/preparation_loading.h"
#include "loading/crash_recovery.h"
#if defined(RB_BLITZ_IOS)
#include "diag/shader_trace.h"
#include "platform/ios_runtime.h"
#include "platform/ios_startup.h"
#elif defined(RB_BLITZ_ANDROID)
#include "diag/shader_trace.h"
#include "platform/android_lifecycle.h"
#include "platform/android_paths.h"
#endif

#include <algorithm>
#include <bit>
#include <atomic>
#include <charconv>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <cstdlib>
#include <filesystem>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

#include "settings/runtime_settings.h"
#include <rex/ppc/hook.h>
#include <rex/logging/log_category.h>
#include <rex/memory/endian.h>
#include <rex/memory/mapped_ptr.h>
#include <rex/types.h>

#include "hooks/ultimate.h"
#include "hooks/offline_powerups.h"
#include "assets/texture_override.h"
#include "hooks/action_hint_probe.h"
#include "hooks/anti_aliasing_runtime.h"
#include "hooks/shell_music.h"
#include "hooks/menu_music_guest.h"
#include "hooks/note_precision.h"
#include "hooks/menu_filter.h"
#include "hooks/hot_apply_runtime.h"
#include "hooks/render_settings.h"
#include "input/input_store.h"
#include "input/input_icons.h"
#include "input/effective_input.h"
#include "input/native_menu.h"
#include "ui/portrait_dialog.h"
#include "ui/portrait_menu.h"
#include "ui/settings_screen.h"
#include "input/remap.h"
#include "input/title_input.h"
#include "messages/messages_update.h"
#include "profile/profile_apply.h"
#include "settings/boot.h"
#include "settings/bridge_sink.h"
#include "settings/hot_apply.h"
#include "settings/input_bindings.h"
#include "settings/menu_compat.h"
#include "settings/schema.h"
#include "settings/ultimate_adapter.h"
#include "settings/ultimate_runtime.h"
#include "settings/ultimate_scenery.h"
#include "store/store_catalogue.h"
#include "store/album_art.h"
#include "store/store_download_service.h"
#include "store/store_search.h"
#include "store/store_settings.h"
#include "ui/settings_screen.h"
#include "ui/menu_options.h"
#include "ui/input_icon_rows.h"
#include "ui/input_font_scene.h"

// The builtins the channel rides on and the node -> string helper the originals use. The
// originals are the __imp__ aliases; the strong definitions below replace the call sites.
REX_EXTERN(__imp__sub_8241DFB0);
REX_EXTERN(__imp__sub_8241DE48);
REX_EXTERN(__imp__sub_823F9538);
REX_EXTERN(__imp__sub_8241DD48);  // read_file(path), registered at 0x82421A60
REX_EXTERN(__imp__sub_82457F50);  // size-class allocator (size, class)
REX_EXTERN(__imp__sub_823FB260);  // DataArray(this, node_count), initial refcount 1
REX_EXTERN(__imp__sub_8245C878);  // Symbol(out_slot, chars)
REX_EXTERN(sub_823F9FE8);  // Data variable lookup by symbol.
REX_EXTERN(sub_823F92E0);  // DataNode assignment.
REX_EXTERN(sub_82362520);          // SystemSetLanguage(Symbol, cheat)
REX_EXTERN(sub_824192D0);          // Clear the DataReadFile cache
REX_EXTERN(sub_82462FA0);          // Localize(Symbol, found, Locale*)












namespace rb_blitz::settings::bridge {
namespace {
#if defined(RB_BLITZ_IOS) || defined(RB_BLITZ_ANDROID)
std::atomic<bool> g_mobile_mode_requested{false};
#endif

// Set once in Configure() on a host thread; the hooks only read them.
bool g_enabled = true;
bool g_forward_only = false;
bool g_ultimate_refresh_trial = false;
uint32_t g_system_language = 0;
std::array<bool, localization::kLocales.size()> g_installed_locales{};
ultimate_runtime::SongEntryReceipt g_song_entry_receipt;
ultimate_runtime::SelectionReceipt g_selection_receipt;
std::optional<uint64_t> g_loading_gameplay_revision;
std::optional<uint64_t> g_scenery_revision;
bool g_legacy_plot_applied = false;
constexpr std::array kSceneryRows{SettingId::kDisablePlots, SettingId::kForcePlot,
                                 SettingId::kForceSkybox};
struct PendingHudApply {
  Value value;
  uint64_t generation;
};
std::map<SettingId, PendingHudApply> g_pending_hud;

bool HudRouteEnabled() {
  return ultimate_runtime::CanRunSongEntry(::rb_blitz::ultimate::Provider(),
      ultimate_runtime::HudRouteReady(), false, g_enabled, g_forward_only);
}

bool GameplayRouteEnabled(SettingId id) {
  bool ready = ultimate_runtime::SongEntryRouteReady();
  switch (id) {
    case SettingId::kCameraAngle:
      break;
    case SettingId::kGems:
      ready = ready && ultimate_runtime::LoadingGameplayRouteReady() &&
              ultimate_runtime::GemsLoaderRouteReady();
      break;
    case SettingId::kGameSpeed:
      ready = ready && ultimate_runtime::LoadingGameplayRouteReady() &&
              ultimate_runtime::GameSpeedRouteReady();
      break;
    case SettingId::kDisableRandomWiggles:
      ready = ultimate_runtime::TrackWigglesRouteReady();
      break;
    case SettingId::kDisablePlots:
    case SettingId::kForcePlot:
    case SettingId::kForceSkybox:
      ready = ultimate_runtime::SceneryRouteReady();
      break;
    default:
      return false;
  }
  return ultimate_runtime::CanRunSongEntry(::rb_blitz::ultimate::Provider(), ready,
                                           false, g_enabled, g_forward_only);
}

// The guest mapping list keeps its row identities while left/right pages through long image rows.
// These offsets are display state only: binding changes do not write the settings profile.
std::mutex g_icon_page_mutex;
std::map<std::string, std::vector<size_t>> g_icon_page_offsets;

bool AdvanceIconPage(std::string_view path) {
  constexpr std::string_view prefix = "rbbz-settings/icon-page/";
  if (!path.starts_with(prefix)) return false;
  path.remove_prefix(prefix.size());
  const size_t panel_end = path.find('/');
  if (panel_end == std::string_view::npos || panel_end == 0) return true;
  const std::string panel(path.substr(0, panel_end));
  path.remove_prefix(panel_end + 1);
  const size_t row_end = path.find('/');
  if (row_end == std::string_view::npos) return true;
  size_t row = 0;
  const auto index = path.substr(0, row_end);
  const auto parsed = std::from_chars(index.data(), index.data() + index.size(), row);
  if (parsed.ec != std::errc{} || parsed.ptr != index.data() + index.size() || row >= 128)
    return true;
  path.remove_prefix(row_end + 1);
  if (path != "next" && path != "prev") return true;
  std::lock_guard lock(g_icon_page_mutex);
  auto& offsets = g_icon_page_offsets[panel];
  if (offsets.size() <= row) offsets.resize(row + 1);
  constexpr size_t step = ::rb_blitz::ui::input_icon_rows::kVisibleLongRowIcons;
  if (path == "next") {
    offsets[row] = std::min(offsets[row] + step, size_t{1000000});
  } else {
    offsets[row] = offsets[row] >= step ? offsets[row] - step : 0;
  }
  return true;
}

// P11a: the channel's store is a seam. P1's in-memory sink is the default and is what a build with
// no settings service keeps using; the boot installs the service-backed one (settings/bridge_sink.h)
// once the store is up, before the guest can send a frame. The two pointers always name the same
// object - `RequestSink` is what a request is handed to, `SinkQueries` is what the one-bit read and
// ack answers are built from - so they are installed together.
MemorySink g_memory;
RequestSink* g_sink = &g_memory;
SinkQueries* g_queries = &g_memory;
Dispatcher g_dispatcher(&g_memory);
// P7: the controller profile's binding rows, created once at Configure() and kept for the life of
// the process. The help caption and the sink both borrow it; nothing else owns it.
std::unique_ptr<::rb_blitz::input::InputStore> g_input_store;

// Rejection logs are rate-limited: a guest that asks about a malformed frame every frame must not
// fill the log, and the first one is the one that matters.
int g_rejections_logged = 0;
constexpr int kMaxRejectionLogs = 8;

// A big-endian u32 out of guest memory, or 0 when the address is not mapped.
uint32_t GuestU32(uint8_t* base, const uint32_t addr) {
  const uint8_t* p = rex::memory::GuestPtr<const uint8_t*>(base, addr);
  if (p == nullptr) {
    return 0;
  }
  return (uint32_t(p[0]) << 24) | (uint32_t(p[1]) << 16) | (uint32_t(p[2]) << 8) | uint32_t(p[3]);
}

// The argument array's element i payload address. `r4` points at the array; its first word is
// argument 0's node pointer, and argument i's payload field is at `node0 + 8 + 8*i` - the exact
// arithmetic the originals use.
uint32_t PayloadAddress(uint8_t* base, const uint32_t arg_array, const unsigned index) {
  const uint32_t node0 = GuestU32(base, arg_array);
  if (node0 == 0) {
    return 0;
  }
  return node0 + 8 + 8 * index;
}

// The guest string an argument names, via the engine's own helper. Bounded and validated before
// it is copied: the length is the string's own, and anything that is not a plausible path is
// treated as "no path" rather than passed on.
std::string ArgumentString(uint8_t* base, PPCContext& ctx, const uint32_t arg_array,
                           const unsigned index) {
  const uint32_t payload = PayloadAddress(base, arg_array, index);
  if (payload == 0) {
    return {};
  }
  PPCContext call(ctx);
  call.r3.u64 = payload;
  __imp__sub_823F9538(call, base);
  if (call.r3.u32 == 0) {
    return {};
  }
  const char* text = rex::memory::GuestPtr<const char*>(base, call.r3.u32);
  if (text == nullptr) {
    return {};
  }
  // A settings path is short and printable; anything else is not one of ours. Reading stops at
  // the first byte outside the path's own alphabet, which also means a missing terminator cannot
  // walk off into unrelated memory. Bytes at or above 0x80 are admitted because they are the
  // UTF-8 of a *typed* query: P9-11's search field is written by the title's own keyboard as
  // `rbbz-store/search/text/<query>` (src/store/store_search.h), and a song or artist name may
  // carry an accent. Every other namespace matches ASCII tokens only, so admitting them costs
  // those parsers nothing - their comparisons simply fail on a name they never spell.
  constexpr size_t kMaxScan = 4096;
  std::string out;
  for (size_t i = 0; i < kMaxScan; ++i) {
    const unsigned char c = static_cast<unsigned char>(text[i]);
    if (c == 0) {
      break;
    }
    if (c < 0x20 || c == 0x7F) {
      return {};
    }
    out.push_back(static_cast<char>(c));
  }
  return out;
}

// The 8-byte result cell the builtins write: `{u32 value, u32 type}` in guest byte order.
void WriteResultCell(uint8_t* base, const uint32_t cell, const uint32_t value,
                     const uint32_t type = 0) {
  uint8_t* p = rex::memory::GuestPtr<uint8_t*>(base, cell);
  if (p == nullptr) {
    return;
  }
  p[0] = uint8_t((value >> 24) & 0xFF);
  p[1] = uint8_t((value >> 16) & 0xFF);
  p[2] = uint8_t((value >> 8) & 0xFF);
  p[3] = uint8_t(value & 0xFF);
  p[4] = uint8_t(type >> 24);
  p[5] = uint8_t(type >> 16);
  p[6] = uint8_t(type >> 8);
  p[7] = uint8_t(type);
}

void LogRejection(const char* why, const std::string_view path, const std::string& error) {
  if (g_rejections_logged >= kMaxRejectionLogs) {
    return;
  }
  ++g_rejections_logged;
  REXLOG_WARN("settings_bridge: refusing a {} request ({}): {}", why, error, path.substr(0, 96));
}

const char* StatusName(const Status status) {
  switch (status) {
    case Status::kOk: return "ok";
    case Status::kUnsupported: return "unsupported";
    case Status::kBadVersion: return "bad version";
    case Status::kMalformed: return "malformed";
    case Status::kTooLarge: return "too large";
    case Status::kUnknownOp: return "unknown op";
    case Status::kStaleRequest: return "stale request";
    case Status::kConflict: return "conflict";
    case Status::kInvalid: return "invalid";
    case Status::kIoError: return "io error";
  }
  return "?";
}

const char* OpName(const Op op) {
  switch (op) {
    case Op::kUnknown: return "unknown";
    case Op::kSnapshot: return "snapshot";
    case Op::kBeginEdit: return "begin_edit";
    case Op::kSet: return "set";
    case Op::kCancelField: return "cancel_field";
    case Op::kCommit: return "commit";
    case Op::kCancelEdit: return "cancel_edit";
    case Op::kInvoke: return "invoke";
    case Op::kRequestRestart: return "request_restart";
    case Op::kHelp: return "help";
    case Op::kCapture: return "capture";
    case Op::kCaptureCancel: return "capture_cancel";
    case Op::kBindReset: return "bind_reset";
    case Op::kBindResetAll: return "bind_reset_all";
  }
  return "?";
}

// The two wire forms, in the order a path is tried: the text form a DTA script writes, then the
// checksummed frame a caller that can build bytes writes. Both land in the same Request.
bool ParseAnyRequest(const std::string_view path, Request* out, std::string* error) {
  std::string text_error;
  if (ParseTextRequest(path, out, &text_error)) {
    return true;
  }
  std::string frame_error;
  if (ParseRequestPath(path, out, &frame_error)) {
    return true;
  }
  *error = text_error + "; as a frame: " + frame_error;
  return false;
}

// A frame that arrived on the write channel: apply it. The answer is the *ack*, not a value, so
// nothing has to be built for the guest here.
//
// P6's write-through is declared here and defined below with the rest of the provider half: it is
// what a commit of a provider row does (see "the provider's two ends of the channel").
void PersistProviderRows();

// P9's live half, defined below with the rest of the application-strategy seam.
void ApplyHotRows(PPCContext* ctx = nullptr, uint8_t* base = nullptr, bool force_restart = false,
                  std::optional<bool> active_user_offline = std::nullopt);

void HandleRequest(const std::string_view path, PPCContext& ctx, uint8_t* base,
                   std::optional<bool> active_user_offline = std::nullopt) {
  Request request;
  std::string error;
  if (!ParseAnyRequest(path, &request, &error)) {
    LogRejection("malformed", path, error);
    return;
  }
  // The caption event (owner request 2026-10-13) is the one request that is not an edit: it is
  // delivered to whatever is drawing the help overlay and never reaches the store, so it is routed
  // here, before the dispatcher, and answered like any other write by the caller (there is no
  // result to build). No sink means no overlay in this build; the request is still consumed.
  if (request.op == Op::kHelp) {
    if (HelpSink* sink = GetHelpSink()) {
      if (auto* boot = boot::SettingsBoot::Current(); boot && boot->service())
        sink->Show(ultimate_runtime::HelpSymbolForApplicationState(
            request.setting, boot->service()->GetSnapshot()));
      else sink->Show(request.setting);
    }
    REXLOG_DEBUG("settings_bridge: help '{}'", request.setting.empty() ? "-" : request.setting);
    return;
  }
  const Response response = g_dispatcher.Dispatch(request);
  // Save/restart errors already have dedicated guest dialogs. A refused Controls row
  // change has no such route and otherwise leaves the player with an unexplained no-op.
  if (g_dispatcher.last_outcome() == Dispatcher::Outcome::kForwarded &&
      response.status != Status::kOk && request.setting.starts_with("input.") &&
      (request.op == Op::kSet || request.op == Op::kBindReset ||
       request.op == Op::kBindResetAll || request.op == Op::kCapture)) {
    ::rb_blitz::ui::notifications::Post("input.change", ::rb_blitz::ui::notifications::Level::kWarning,
        "Input setting could not change", response.message.empty()
            ? "The input setting was refused. Check your controls and try again." : response.message);
  }
  REXLOG_INFO("settings_bridge: {} '{}' -> {} ({}{})", OpName(request.op),
              request.setting.empty() ? "-" : request.setting, StatusName(response.status),
              response.message.empty() ? "no message" : response.message,
              g_dispatcher.last_outcome() == Dispatcher::Outcome::kReplayed ? ", replayed" : "");
  if (request.op == Op::kCommit &&
      g_dispatcher.last_outcome() == Dispatcher::Outcome::kForwarded &&
      (response.status == Status::kOk ||
       (dynamic_cast<ServiceSink*>(g_sink) &&
        static_cast<ServiceSink*>(g_sink)->last_commit_durable()))) {
    // A committed session is written through to the provider's own file, because that file is what
    // the provider's own loader reads on the next boot. A replayed commit is not written again.
    if (response.status == Status::kOk && g_sink == static_cast<RequestSink*>(&g_memory))
      PersistProviderRows();
    // P9: and every row the commit changed whose strategy is `hot` is applied to the running
    // process now; the rest keep their restart, which is what the menu's prompt covers.
    const auto* service_sink = dynamic_cast<ServiceSink*>(g_sink);
    ApplyHotRows(&ctx, base, service_sink && service_sink->last_commit_restored_defaults(),
                 active_user_offline);
  }
}

// A frame that arrived on the query channel: answer one bit. `ours` is false when the path is in
// our namespace but is not a frame we can read, which the caller answers with "no such file".
bool QueryValue(const std::string_view path, bool* ours) {
  Request request;
  std::string error;
  if (!ParseAnyRequest(path, &request, &error)) {
    LogRejection("unparsable", path, error);
    *ours = false;
    return false;
  }
  *ours = true;
  if (request.op == Op::kSnapshot) {
    // The read half: "does this setting currently hold this value?"
    const bool match = g_queries->Matches(request);
    REXLOG_DEBUG("settings_bridge: read '{}' -> {}", request.setting, match ? "true" : "false");
    return match;
  }
  // Anything else is the acknowledgement: has this request id been applied durably?
  const bool acknowledged = g_queries->Acknowledged(request.request_id);
  REXLOG_DEBUG("settings_bridge: ack for request {} -> {}", request.request_id,
               acknowledged ? "true" : "false");
  return acknowledged;
}

// ------------------------------------------------------------------------------------------------
// P6: the provider's two ends of the channel
// ------------------------------------------------------------------------------------------------
// The Ultimate payload's settings live in a file the provider writes (`GAME:/ulti_settings.dta`,
// redirected into user storage by src/fs/payload_overlay.cpp) and in the DTA variables its loader
// fills from that file. Our rows are an *alternative editor* of those same settings, so the channel
// has two jobs the stub could not do:
//
//   * **seed** - a row's state query reads the store's *committed* map, so the provider's current
//     values are put there at boot. Without this every provider row would draw "off" no matter what
//     the payload holds.
//   * **write through** - a commit that names provider rows is written into the provider's own
//     file, which is what the provider's loader reads on the next boot. *This* boot does not
//     change: the provider's DTA variables were read before the first frame, which is exactly why
//     every provider row is a `restart` row (plan Ã‚Â§5.5) and why nothing here claims otherwise.
//
// Both run on a host thread (Configure) or on the guest thread the write hook already runs on, and
// neither touches the cvar registry.

using ModelValue = ::rb_blitz::settings::Value;
using ModelValueKind = ::rb_blitz::settings::ValueKind;
using ProviderBinding = ::rb_blitz::settings::ultimate_adapter::RowBinding;

// The wire spelling of a value lives in settings/bridge_sink.h (one place, so the store and this
// file cannot disagree about a kind); the provider half below needs its own reader because a
// provider row's *kind* is the payload's, not this build's schema.
using ::rb_blitz::settings::ModelValueFromWire;
using ::rb_blitz::settings::WireFromModelValue;

// The value a row's own token means, read back out of the store on a commit. The row's *kind* is
// what decides how: the provider's `speedmod` is a slider whose tokens are percentages, its
// `camera_angle` a slider whose tokens are names, and both arrive on the wire as text.
bool ValueFromWire(const ProviderBinding& binding, const WireValue& wire, ModelValue* out) {
  switch (binding.kind) {
    case ::rb_blitz::settings::ultimate_adapter::RowKind::kBool:
      if (wire.kind != ValueKind::kBool) {
        return false;
      }
      out->kind = ModelValueKind::kBool;
      out->boolean = wire.boolean;
      return true;
    case ::rb_blitz::settings::ultimate_adapter::RowKind::kSlider:
      if (binding.id == ::rb_blitz::settings::SettingId::kCameraAngle) {
        if (wire.kind != ValueKind::kText) {
          return false;
        }
        out->kind = ModelValueKind::kEnum;
        out->text = wire.text;
        return true;
      }
      if (wire.kind != ValueKind::kText) {
        return false;
      }
      out->kind = ModelValueKind::kInt;
      out->integer = static_cast<int32_t>(std::strtol(wire.text.c_str(), nullptr, 10));
      return true;
    case ::rb_blitz::settings::ultimate_adapter::RowKind::kSelect:
      if (wire.kind != ValueKind::kText) {
        return false;
      }
      out->kind = ModelValueKind::kEnum;
      out->text = wire.text;
      return true;
    default:
      return false;
  }
}

// A read of this namespace is a typed guest assignment source, not a provider-file reload.
// The guest command calls file_exists first; both probes use this same validator so an invalid
// token can never turn a provider global into the read hook's absent-value zero.
bool UltimateRuntimeValue(std::string_view path,
                          ::rb_blitz::settings::ultimate_runtime::RuntimeValue* out) {
  using namespace ::rb_blitz::settings;
  const ProviderBinding* binding = ultimate_runtime::BindingForValuePath(path);
  // Product commits use the Service's provider sink. Those values are never in ServiceSink's
  // local map; that map is only the memory fallback. The provider's committed map advances only
  // after the installed provider file was written durably. It excludes staged edits and native
  // overrides, so the guest cannot assign an unsaved or unrelated value.
  auto* sink = dynamic_cast<ServiceSink*>(g_sink);
  auto* boot = boot::SettingsBoot::Current();
  if (binding == nullptr || sink == nullptr || boot == nullptr || boot->service() == nullptr ||
      !::rb_blitz::ultimate::Provider().Active())
    return false;
  if ((ultimate_runtime::IsProductionSongEntryBinding(*binding) ||
       ultimate_runtime::IsSceneryBinding(*binding) ||
       binding->id == SettingId::kDisableRandomWiggles ||
       binding->id == SettingId::kGameSpeed) && !GameplayRouteEnabled(binding->id))
    return false;
  const auto& provider = ::rb_blitz::ultimate::Provider();
  const ModelValue* value = boot->service()->CommittedProviderValue(binding->id);
  // A fresh Ultimate profile leaves the scenery globals unset. The cache refresh needs all
  // three values together, including the defaults for siblings that have never been edited.
  ModelValue default_scenery;
  if (value == nullptr && ultimate_runtime::IsSceneryBinding(*binding)) {
    if (binding->position_value) {
      const auto* choices = provider.ChoicesFor(binding->variable);
      if (choices == nullptr || choices->empty()) return false;
      default_scenery.kind = ModelValueKind::kEnum;
      default_scenery.text = choices->front();
    } else {
      default_scenery.kind = ModelValueKind::kBool;
    }
    value = &default_scenery;
  }
  if (value == nullptr) return false;
  return ultimate_runtime::EncodeRuntimeValue(provider, *binding, *value, out);
}

// The provider's readiness and its current values, put into the store before the guest can ask.
void SeedProvider() {
  // The diagnostic override, kept from P5b: a boot with `REX_SETTINGS_BRIDGE_PROVIDER_ACTIVE=1`
  // forces the gate open so the six-row root can be exercised without an installed payload. It is
  // read from the **environment** rather than through the registry because `Configure()` runs about
  // 3 ms before `cvar: initialization finalized`, where `REXCVAR_GET` still answers with the
  // compiled default. It never replaces the adapter's answer for the product path - it only adds to
  // it - and `--settings_bridge_provider_active=false` is what turns it off.
  const char* provider_env = std::getenv("REX_SETTINGS_BRIDGE_PROVIDER_ACTIVE");
  const bool forced = provider_env != nullptr && provider_env[0] != '\0' && provider_env[0] != '0';

  const ::rb_blitz::settings::ultimate_adapter::ProviderRuntime& provider =
      ::rb_blitz::ultimate::Provider();
  const bool active = forced || provider.Active();
  // The gate is also cached for guest-thread callers (the help observer reads it every menu
  // frame); this is the one place it is set, on a host thread.
  SetProviderGateActive(active);

  int seeded = 0;
  for (const ProviderBinding& binding : ::rb_blitz::settings::ultimate_adapter::RowBindings()) {
    const ModelValue* value = provider.ValueFor(binding.id);
    if (value == nullptr) {
      continue;
    }
    WireValue wire;
    if (!WireFromModelValue(*value, &wire)) {
      continue;
    }
    Request seed;
    seed.op = Op::kSet;
    seed.setting = std::string(binding.token);
    seed.value = wire;
    if (auto* service = dynamic_cast<ServiceSink*>(g_sink)) {
      service->SeedLocal(seed.setting, seed.value);
    } else {
      g_dispatcher.Dispatch(seed);
    }
    ++seeded;
  }
  // The gate the merged root asks before it draws any provider row (plan Ã‚Â§3): the adapter's real
  // readiness, plus the diagnostic.
  {
    Request gate;
    gate.op = Op::kSet;
    gate.setting = "provider.active";
    gate.value = WireValue::Bool(active);
    if (auto* service = dynamic_cast<ServiceSink*>(g_sink)) {
      service->SeedLocal(gate.setting, gate.value);
    } else {
      g_dispatcher.Dispatch(gate);
    }
  }
  Request commit;
  commit.op = Op::kCommit;
  const Response response = g_dispatcher.Dispatch(commit);
  REXLOG_INFO("settings_bridge: provider {} - {} row value(s) seeded from {} ({})",
              active ? "active" : "not active", seeded, provider.summary.empty() ? "no payload"
                                                                                : provider.summary,
              StatusName(response.status));
  for (const auto& [variable, choices] : provider.choices) {
    std::string joined;
    for (const std::string& choice : choices) {
      joined += (joined.empty() ? "" : ", ");
      joined += choice;
    }
    REXLOG_INFO("settings_bridge: provider choice list '{}' = {}", variable, joined);
  }
}

// A commit that touched provider rows, written into the provider's own file. The pairs the provider
// persists and this build does not draw are preserved by the adapter's own writer, which is why the
// file is read, merged and replaced rather than regenerated.
void PersistProviderRows() {
  const auto& provider = ::rb_blitz::ultimate::Provider();
  if (provider.settings_path.empty()) {
    return;
  }
  std::map<::rb_blitz::settings::SettingId, ModelValue> values;
  for (const ProviderBinding& binding : ::rb_blitz::settings::ultimate_adapter::RowBindings()) {
    WireValue wire;
    if (!g_queries->Get(binding.token, &wire)) {
      continue;
    }
    ModelValue value;
    if (ValueFromWire(binding, wire, &value)) {
      values[binding.id] = std::move(value);
    }
  }
  std::map<std::string, std::string> updates;
  std::string encode_error;
  if (!::rb_blitz::settings::ultimate_adapter::EncodeProviderValues(values, &updates,
                                                                   &encode_error)) {
    REXLOG_WARN("settings_bridge: {}", encode_error);
  }
  if (updates.empty()) {
    return;
  }
  std::string error;
  if (::rb_blitz::ultimate::SaveProvider(updates, &error)) {
    REXLOG_INFO("settings_bridge: {} provider value(s) written to the provider's own file",
                updates.size());
  } else {
    REXLOG_WARN("settings_bridge: the provider's own file was not written: {}", error);
  }
}

// ------------------------------------------------------------------------------------------------
// P9: the live half of a commit
// ------------------------------------------------------------------------------------------------
// The commit above wrote the rows durably; this is what turns a *hot* one into a change the running
// process already has. It is the only place in the project where the Ã‚Â§5.5 strategy is acted on:
//
//   * the store reports what the commit really changed (`last_commit_changes`), so a value written
//     back unchanged is not applied again;
//   * the plan comes from the schema table, so the UI's claim and this behaviour cannot drift;
//   * a `hot` row with no applier in this build goes back into the restart set, which is why a
//     build the coordinator has not wired yet still behaves honestly.
//
// It runs on the guest thread the write hook already runs on, and it does not touch the cvar
// registry itself: the applier (src/hooks/hot_apply_runtime.cpp) performs the write on a host
// thread and waits for it, so "applied" means "written and read back".

// A committed wire value as the model's own kind: the shared reader in settings/bridge_sink.h, with
// the row's declared `value_kind` as the arbiter, so a wrong-kind value is refused rather than
// coerced. It is the same function the store's own set path uses.

void PublishMenuVisibility(const std::map<::rb_blitz::settings::SettingId, ModelValue>& changed) {
  using ::rb_blitz::settings::SettingId;
  bool menu_changed = false;
  bool pause_changed = false;
  for (const auto& [id, value] : changed) {
    (void)value;
    pause_changed |= ::rb_blitz::settings::IsPauseMenuSetting(id);
    if (id == SettingId::kHiddenMainMenu || id == SettingId::kHideMainMenu ||
        id == SettingId::kRefreshMusicLibrary || id == SettingId::kPlayCurrentSong ||
        id == SettingId::kHideDownloadContent || id == SettingId::kHideExitGame ||
        id == SettingId::kShowMessages ||
        id == SettingId::kShowRecommendations) {
      menu_changed = true;
    }
  }
  if (!menu_changed && !pause_changed) return;
  const auto* boot = ::rb_blitz::settings::boot::SettingsBoot::Current();
  if (!boot || !boot->service()) return;
  const auto* service = boot->service();
  auto visibility = ::rb_blitz::menu_filter::SnapshotRuntimeVisibility();
  if (pause_changed) ::rb_blitz::menu_filter::ReadPauseMenuVisibility(visibility, *service);
  visibility.revision = service->revision();
  if (!menu_changed) {
    ::rb_blitz::menu_filter::PublishRuntimeVisibility(std::move(visibility));
    return;
  }
  visibility.exit_game = !service->EffectiveValue(SettingId::kHideExitGame).boolean;
  visibility.refresh_songs = service->EffectiveValue(SettingId::kRefreshMusicLibrary).boolean;
  visibility.play_current_song = service->EffectiveValue(SettingId::kPlayCurrentSong).boolean;
  visibility.download_content = !service->EffectiveValue(SettingId::kHideDownloadContent).boolean;
  visibility.messages = service->EffectiveValue(SettingId::kShowMessages).boolean;
  visibility.recommendations = service->EffectiveValue(SettingId::kShowRecommendations).boolean;
  ::rb_blitz::settings::menu_compat::HideRequest request;
  const auto selected = service->EffectiveValue(SettingId::kHiddenMainMenu);
  request.selection_explicit = service->EffectiveSource(SettingId::kHiddenMainMenu) !=
                               ::rb_blitz::settings::Source::kCompiledDefault;
  request.master = service->EffectiveValue(SettingId::kHideMainMenu).boolean ||
                   request.selection_explicit;
  request.selected = selected.list;
  request.defaults = ::rb_blitz::menu_options::ParseRowNames(
      ::rb_blitz::menu_options::kDefaultRows);
  request.refresh_row_enabled = visibility.refresh_songs;
  visibility.hidden_rows = ::rb_blitz::settings::menu_compat::DecideHiddenRows(request).hidden;
  const bool leaderboard_hidden = std::find(visibility.hidden_rows.begin(),
      visibility.hidden_rows.end(), "splash_leaderboard") != visibility.hidden_rows.end();
  REXLOG_INFO("settings_bridge: menu visibility rev={} selected={} hidden={} leaderboard_hidden={}",
              visibility.revision, selected.list.size(), visibility.hidden_rows.size(),
              leaderboard_hidden);
  ::rb_blitz::menu_filter::PublishRuntimeVisibility(std::move(visibility));
  REXLOG_INFO("settings_bridge: published menu visibility after durable commit");
}

HotApplyOutcome ApplyGuestLanguage(const Value& value, PPCContext* ctx, uint8_t* base) {
  constexpr auto id = SettingId::kLanguage;
  constexpr uint32_t locale_instance = 0x8298D810;
  const auto locale = value.text == "auto" ? localization::LocaleForLanguageId(g_system_language)
                                           : std::string_view(value.text);
  const auto target = std::ranges::find(localization::kLocales, locale);
  if (!ctx || value.kind != ModelValueKind::kEnum || target == localization::kLocales.end() ||
      !g_installed_locales[target - localization::kLocales.begin()]) {
    return {id, HotApplyStatus::kRefused, "the requested guest locale is unavailable"};
  }

  // This runs on the guest UI thread inside the settings commit, after the profile
  // is durable and before the script repopulates the page.
  PPCContext call = *ctx;
  rex::ScopeGuard restore_fpscr([&] { ctx->fpscr = call.fpscr; });
  rex::ppc::OpenCallFrame(call, base, 0x100);
  const uint32_t slot = call.r1.u32 + 0x80;
  const uint32_t chars = slot + 4;
  const auto symbol = [&](std::string_view text) {
    std::memcpy(base + chars, text.data(), text.size());
    base[chars + text.size()] = 0;
    rex::ppc::Call<void>(call, base, __imp__sub_8245C878, slot, chars);
    return rex::memory::load_and_swap<uint32_t>(base + slot);
  };
  const uint32_t marker = symbol(localization::kGuestLocaleToken);
  const auto read_locale = [&]() -> std::string_view {
    const uint32_t translated =
        rex::ppc::Call<uint32_t>(call, base, sub_82462FA0, marker, 0u, locale_instance);
    if (!translated) return {};
    const auto* text = reinterpret_cast<const char*>(base + translated);
    const auto known = std::ranges::find(localization::kLocales, std::string_view(text));
    return known == localization::kLocales.end() ? std::string_view{} : *known;
  };
  const auto previous = read_locale();
  if (previous.empty())
    return {id, HotApplyStatus::kRefused, "the active guest locale could not be identified"};

  const auto reload = [&](std::string_view language) {
    const uint32_t token = symbol(language);
    // The reader caches the original English path before FileOpen substitutes
    // the current language. Finish the read session on both sides of the reload.
    rex::ppc::Call<void>(call, base, sub_824192D0);
    rex::ppc::Call<void>(call, base, sub_82362520, token, 0u);
    rex::ppc::Call<void>(call, base, sub_824192D0);
    return read_locale();
  };
  if (locale != previous && reload(locale) != locale) {
    if (reload(previous) != previous)
      REXLOG_ERROR("settings_bridge: could not restore guest locale '{}'", previous);
    return {id, HotApplyStatus::kFailed, "the guest did not load the requested locale"};
  }
  localization::SetActiveLocale(locale);
  return {id, HotApplyStatus::kApplied, {}};
}

// This is the same byte AppUser::Handle's set_unlock_all arm writes at 0x821D5C70.
bool SetOfflineUserUnlockAll(uint8_t* base, bool enabled) {
  constexpr uint32_t kUserMgrSlot = 0x8284987C;
  constexpr uint32_t kAppUserMgrVtable = 0x8201409C;
  constexpr uint32_t kParticipatingUserOffset = 80;
  constexpr uint32_t kOnlineOffset = 12;
  constexpr uint32_t kUnlockAllOffset = 14;
  const auto guest_ptr = [&](uint32_t address) {
    return rex::memory::GuestPtr<uint8_t*>(base, address);
  };
  const auto* slot = guest_ptr(kUserMgrSlot);
  if (!platform::GuestRangeReadable(slot, sizeof(uint32_t))) return false;
  const auto manager = rex::memory::load_and_swap<uint32_t>(slot);
  if (!manager) return true;
  const auto* fields = guest_ptr(manager);
  if (manager % alignof(uint32_t) ||
      !platform::GuestRangeReadable(fields, kParticipatingUserOffset + sizeof(uint32_t)) ||
      rex::memory::load_and_swap<uint32_t>(fields) != kAppUserMgrVtable) return false;
  const auto user = rex::memory::load_and_swap<uint32_t>(fields + kParticipatingUserOffset);
  if (!user) return true;
  auto* user_fields = guest_ptr(user);
  if (user % alignof(uint32_t) ||
      !platform::GuestRangeReadable(user_fields, kUnlockAllOffset + 1) ||
      user_fields[kOnlineOffset]) return false;
  auto* flag = user_fields + kUnlockAllOffset;
  size_t available = 0;
  auto access = rex::memory::PageAccess::kNoAccess;
  if (!rex::memory::QueryProtect(flag, available, access) || available < 1 ||
      access != rex::memory::PageAccess::kReadWrite) return false;
  *flag = enabled;
  return true;
}

HotApplyOutcome ApplyGuestUnlockAll(const Value& value, PPCContext* ctx, uint8_t* base,
                                    std::optional<bool> active_user_offline) {
  constexpr auto id = SettingId::kUnlockAll;
  if (!ctx || !base || !active_user_offline || value.kind != ModelValueKind::kBool ||
      !ultimate_runtime::UnlockAllRouteReady()) {
    return {id, HotApplyStatus::kRefused, "the Ultimate Unlock All guest route is unavailable"};
  }

  PPCContext call = *ctx;
  rex::ScopeGuard restore_fpscr([&] { ctx->fpscr = call.fpscr; });
  rex::ppc::OpenCallFrame(call, base, 0x100);
  const uint32_t slot = call.r1.u32 + 0x80;
  const uint32_t chars = slot + 8;
  constexpr char name[] = "unlockall";
  std::memcpy(base + chars, name, sizeof(name));
  rex::ppc::Call<void>(call, base, __imp__sub_8245C878, slot, chars);
  const auto symbol = rex::memory::load_and_swap<uint32_t>(base + slot);
  const auto variable = rex::ppc::Call<uint32_t>(call, base, sub_823F9FE8, symbol);
  if (!variable || (*active_user_offline && !SetOfflineUserUnlockAll(base, value.boolean))) {
    return {id, HotApplyStatus::kRefused, "the Ultimate player unlock state is unavailable"};
  }
  WriteResultCell(base, slot, value.boolean ? 1u : 0u);
  rex::ppc::Call<void>(call, base, sub_823F92E0, variable, slot);
  return {id, HotApplyStatus::kApplied, {}};
}

HotApplyOutcome ApplyGuestDepthOfField(const Value& value, PPCContext* ctx, uint8_t* base) {
  constexpr auto id = SettingId::kDisableDof;
  const auto& provider = ::rb_blitz::ultimate::Provider();
  if (!ctx || !base || value.kind != ModelValueKind::kBool ||
      !provider.Active() || !provider.shape.ok) {
    return {id, HotApplyStatus::kRefused, "the Ultimate Depth of Field guest route is unavailable"};
  }

  // NgDOFProc evaluates the same DataVar before every post-process pass. Its early exit leaves
  // the scene's lens and blur state in place, so clearing the variable resumes the native pass.
  constexpr uint32_t kDisableDofNameAddress = 0x82107AB0;
  constexpr uint32_t kDofReadAddress = 0x827639AC;
  constexpr char kDisableDofName[] = "disable_dof";
  constexpr std::array<uint8_t, 12> kDofReadAndBranch = {
      0x4B, 0xC9, 0x5C, 0x85, 0x2C, 0x03, 0x00, 0x00, 0x40, 0x82, 0x03, 0x7C};
  const auto* name = rex::memory::GuestPtr<uint8_t*>(base, kDisableDofNameAddress);
  const auto* consumer = rex::memory::GuestPtr<uint8_t*>(base, kDofReadAddress);
  if (!platform::GuestRangeReadable(name, sizeof(kDisableDofName)) ||
      std::memcmp(name, kDisableDofName, sizeof(kDisableDofName)) != 0 ||
      !platform::GuestRangeReadable(consumer, kDofReadAndBranch.size()) ||
      std::memcmp(consumer, kDofReadAndBranch.data(), kDofReadAndBranch.size()) != 0) {
    return {id, HotApplyStatus::kRefused, "the native Depth of Field consumer is unavailable"};
  }

  PPCContext call = *ctx;
  rex::ScopeGuard restore_fpscr([&] { ctx->fpscr = call.fpscr; });
  rex::ppc::OpenCallFrame(call, base, 0x100);
  const uint32_t slot = call.r1.u32 + 0x80;
  rex::ppc::Call<void>(call, base, __imp__sub_8245C878, slot, kDisableDofNameAddress);
  const uint32_t symbol = rex::memory::load_and_swap<uint32_t>(base + slot);
  if (!symbol) return {id, HotApplyStatus::kRefused, "the Depth of Field symbol is unavailable"};
  const uint32_t variable = rex::ppc::Call<uint32_t>(call, base, sub_823F9FE8, symbol);
  const auto* node = rex::memory::GuestPtr<uint8_t*>(base, variable);
  if (!variable || !platform::GuestRangeReadable(node, 2 * sizeof(uint32_t))) {
    return {id, HotApplyStatus::kRefused, "the Depth of Field variable is unavailable"};
  }

  const uint32_t disabled = value.boolean ? 1u : 0u;
  WriteResultCell(base, slot, disabled);
  rex::ppc::Call<void>(call, base, sub_823F92E0, variable, slot);
  if (rex::memory::load_and_swap<uint32_t>(node) != disabled ||
      rex::memory::load_and_swap<uint32_t>(node + sizeof(uint32_t)) != 0u) {
    return {id, HotApplyStatus::kFailed, "the guest rejected the Depth of Field value"};
  }
  return {id, HotApplyStatus::kApplied, {}};
}

void ApplyHotRows(PPCContext* ctx, uint8_t* base, bool force_restart,
                  std::optional<bool> active_user_offline) {
  const std::vector<std::string>& tokens = g_queries->last_commit_changes();
  if (tokens.empty()) {
    return;
  }
  auto* boot = ::rb_blitz::settings::boot::SettingsBoot::Current();
  const auto* service = boot ? boot->service() : nullptr;
  std::map<::rb_blitz::settings::SettingId, ModelValue> changed;
  std::map<::rb_blitz::settings::SettingId, std::string> tokens_by_id;
  for (const std::string& token : tokens) {
    const ::rb_blitz::settings::SettingId id = ::rb_blitz::settings::IdForToken(token);
    if (id == ::rb_blitz::settings::SettingId::kUnknown) {
      continue;  // a provider row: its value lives in the provider's file, not in this build
    }
    const ::rb_blitz::settings::schema::SchemaRow* row =
        ::rb_blitz::settings::schema::FindRow(id);
    const auto* descriptor = service ? service->DescriptorFor(id) : (row ? &row->descriptor : nullptr);
    WireValue wire;
    if (!descriptor || !g_queries->Get(token, &wire)) {
      continue;
    }
    ModelValue value;
    if (!ModelValueFromWire(*descriptor, wire, &value)) {
      REXLOG_WARN("settings_bridge: the committed value of '{}' is not the kind its row takes; it "
                  "is not applied live and the row keeps its restart",
                  token);
      continue;
    }
    changed[id] = value;
    tokens_by_id[id] = token;
  }
  if (changed.empty()) {
    return;
  }

#if defined(RB_BLITZ_IOS) || defined(RB_BLITZ_ANDROID)
  for (const auto id : {SettingId::kInterfaceRenderScale, SettingId::kGameplayRenderScale,
                       SettingId::kVsync})
    changed.erase(id);
  if (changed.empty()) return;
#endif

  if (!force_restart) PublishMenuVisibility(changed);

  ::rb_blitz::settings::HotApplyPlan plan = service
      ? ::rb_blitz::settings::PlanHotApply(changed, service->descriptors())
      : ::rb_blitz::settings::PlanHotApply(changed, {});
  if (boot && boot->MobileRenderScaleAutomatic()) {
    using ::rb_blitz::settings::SettingId;
    // Manual requests can be edited while a switch to Manual awaits reopen.
    // Keep them out of the running automatic profiles.
    for (const auto id : {SettingId::kInterfaceRenderScale, SettingId::kGameplayRenderScale})
      if (plan.live.erase(id)) plan.pending_restart.push_back(id);
  }
  for (auto it = plan.deferred_menu.begin(); it != plan.deferred_menu.end();) {
    const bool ready = ::rb_blitz::settings::IsPauseMenuSetting(it->first)
        ? ::rb_blitz::menu_filter::RuntimePauseMenuRefreshReady()
        : ::rb_blitz::menu_filter::RuntimeMenuRefreshReady();
    if (ready) {
      ++it;
    } else {
      plan.pending_restart.push_back(it->first);
      it = plan.deferred_menu.erase(it);
    }
  }
  const bool song_entry_ready = ultimate_runtime::CanRunSongEntry(
      ::rb_blitz::ultimate::Provider(), ultimate_runtime::SongEntryRouteReady(),
      g_ultimate_refresh_trial, g_enabled, g_forward_only);
  const bool selection_ready = ultimate_runtime::CanRunSongEntry(
      ::rb_blitz::ultimate::Provider(), ultimate_runtime::SelectionRouteReady(),
      g_ultimate_refresh_trial, g_enabled, g_forward_only);
  const bool live_hud = HudRouteEnabled();
  if (!live_hud) {
    for (auto it = plan.live.begin(); it != plan.live.end();) {
      const auto* binding = ultimate_adapter::BindingForToken(tokens_by_id.at(it->first));
      if (!binding || !ultimate_runtime::IsHudBinding(*binding)) {
        ++it;
        continue;
      }
      const bool next_song = binding->id == SettingId::kShowPb ? selection_ready :
          song_entry_ready && ultimate_runtime::IsSongEntryBinding(*binding) &&
              (binding->id == SettingId::kShowTimer || g_ultimate_refresh_trial);
      if (next_song)
        plan.deferred_song.emplace(it->first, it->second);
      else
        plan.pending_restart.push_back(it->first);
      it = plan.live.erase(it);
    }
  }
  for (auto it = plan.deferred_song.begin(); it != plan.deferred_song.end();) {
    bool ready = song_entry_ready;
    switch (it->first) {
      case SettingId::kShowPb:
        ready = selection_ready;
        break;
      case SettingId::kNotePrecision:
        ready = note_precision::Ready();
        break;
      case SettingId::kCameraAngle:
      case SettingId::kGems:
      case SettingId::kGameSpeed:
      case SettingId::kDisableRandomWiggles:
      case SettingId::kDisablePlots:
      case SettingId::kForcePlot:
      case SettingId::kForceSkybox:
        ready = GameplayRouteEnabled(it->first);
        break;
      default:
        break;
    }
    if (ready) {
      ++it;
    } else {
      plan.pending_restart.push_back(it->first);
      it = plan.deferred_song.erase(it);
    }
  }
  if (force_restart) {
    plan.live.clear();
    plan.deferred_menu.clear();
    plan.deferred_song.clear();
    plan.pending_restart.clear();
    for (const auto& [id, value] : changed) plan.pending_restart.push_back(id);
  }
  const uint64_t generation = boot ? boot->NoteCommittedRows(
      changed, plan, boot->service() ? boot->service()->revision() : 0) : 0;
  if (boot && !plan.pending_restart.empty()) boot->NoteRestartRows(plan.pending_restart);
  if (service) {
    const auto precision = plan.deferred_song.find(SettingId::kNotePrecision);
    if (precision != plan.deferred_song.end())
      note_precision::Queue(precision->second.text, service->revision());
  }
  if (!force_restart && boot && boot->service() && ::rb_blitz::menu_filter::RuntimeMenuRefreshReady())
    boot->NoteMenuReturnRows(changed, boot->service()->revision());
  if (!force_restart && boot && boot->service() && ultimate_runtime::CanRunSongEntry(
          ::rb_blitz::ultimate::Provider(), ultimate_runtime::SongEntryRouteReady(),
          g_ultimate_refresh_trial, g_enabled, g_forward_only)) {
    if (g_ultimate_refresh_trial)
      boot->NoteNextSongRows(changed, boot->service()->revision());
    g_song_entry_receipt.Queue(changed, boot->service()->revision(), g_ultimate_refresh_trial);
  }
  if (!force_restart && boot && boot->service() && ultimate_runtime::CanRunSongEntry(
          ::rb_blitz::ultimate::Provider(), ultimate_runtime::SelectionRouteReady(),
          g_ultimate_refresh_trial, g_enabled, g_forward_only)) {
    boot->NoteSongSelectionRows(changed, boot->service()->revision());
    g_selection_receipt.Queue(plan.deferred_song, boot->service()->revision());
  }
  if (plan.live.empty()) {
    REXLOG_DEBUG("settings_bridge: the commit changed {} row(s) with no immediate live apply",
                 plan.pending_restart.size());
    return;
  }

  for (auto it = plan.live.begin(); it != plan.live.end();) {
    const auto* binding = ultimate_adapter::BindingForToken(tokens_by_id.at(it->first));
    if (binding && ultimate_runtime::IsHudBinding(*binding)) {
      g_pending_hud.insert_or_assign(it->first, PendingHudApply{it->second, generation});
      // A missed guest refresh must still leave the saved value eligible for restart.
      if (boot) boot->NoteRestartRows({it->first});
      it = plan.live.erase(it);
    } else {
      ++it;
    }
  }
  auto language = plan.live.extract(SettingId::kLanguage);
  auto unlock_all = plan.live.extract(SettingId::kUnlockAll);
  auto depth_of_field = plan.live.extract(SettingId::kDisableDof);
  std::vector<::rb_blitz::settings::HotApplyOutcome> outcomes =
      ::rb_blitz::settings::ApplyHotPlan(plan, ::rb_blitz::settings::RuntimeHotApplier());
  if (language) {
    outcomes.push_back(ApplyGuestLanguage(language.mapped(), ctx, base));
    plan.live.insert(std::move(language));
  }
  if (unlock_all) {
    outcomes.push_back(ApplyGuestUnlockAll(unlock_all.mapped(), ctx, base, active_user_offline));
    plan.live.insert(std::move(unlock_all));
  }
  if (depth_of_field) {
    outcomes.push_back(ApplyGuestDepthOfField(depth_of_field.mapped(), ctx, base));
    plan.live.insert(std::move(depth_of_field));
  }
  std::vector<::rb_blitz::settings::HotApplyOutcome> completed;
  for (auto& outcome : outcomes) {
    if (boot && outcome.id == SettingId::kAntiAliasing &&
        outcome.status == HotApplyStatus::kApplied) {
      boot->NoteAntiAliasingQueued(RuntimeAntiAliasingTicket(), generation, plan.live.at(outcome.id));
      continue;
    }
    if (boot && (IsResolutionProfile(outcome.id) || IsDesktopDisplaySetting(outcome.id)) &&
        outcome.status == ::rb_blitz::settings::HotApplyStatus::kApplied) {
      boot->NoteResolutionProfileQueued(outcome.id, generation, plan.live.at(outcome.id));
      continue;
    }
    if (::rb_blitz::settings::IsControllerLayoutSetting(outcome.id) &&
        outcome.status == ::rb_blitz::settings::HotApplyStatus::kApplied) {
      const uint64_t ticket = ::rb_blitz::settings::RuntimeControllerSchemeTicket();
      if (boot && ticket != 0) {
        boot->NoteControllerLayoutQueued(outcome.id, ticket, generation, plan.live.at(outcome.id));
        continue;
      }
      outcome.status = ::rb_blitz::settings::HotApplyStatus::kFailed;
      outcome.error = "controller layout has no GPU completion ticket";
    }
    completed.push_back(outcome);
  }
  if (boot) boot->NoteAppliedRows(plan.live, completed, generation);
  const std::vector<::rb_blitz::settings::SettingId> restart =
      ::rb_blitz::settings::RestartSetAfterApply(plan, outcomes);
  if (!restart.empty()) {
    // The boot owns the restart prompt's answer now: it compares the store against what this
    // process is running, so a row that failed to apply live is only owed a restart while its value
    // still differs - and it is owed one even when the commit itself reported none.
    if (auto* boot = ::rb_blitz::settings::boot::SettingsBoot::Current()) {
      boot->NoteRestartRows(restart);
    }
    if (auto* service = dynamic_cast<ServiceSink*>(g_sink)) service->RequireRestartAfterApply();
  }
  size_t applied = 0;
  for (const ::rb_blitz::settings::HotApplyOutcome& outcome : outcomes) {
    const auto found = tokens_by_id.find(outcome.id);
    const std::string token =
        found == tokens_by_id.end() ? std::string(SettingIdToken(outcome.id)) : found->second;
    if (::rb_blitz::settings::IsControllerLayoutSetting(outcome.id) &&
        outcome.status == ::rb_blitz::settings::HotApplyStatus::kApplied) {
      REXLOG_INFO("settings_bridge: queued '{}' for provider refresh at the GPU poll boundary",
                  token);
    } else if (outcome.status == ::rb_blitz::settings::HotApplyStatus::kApplied) {
      ++applied;
      REXLOG_INFO("settings_bridge: applied '{}' to the running game; the row carries no pending "
                  "state",
                  token);
    } else {
      REXLOG_WARN("settings_bridge: '{}' could not be applied live ({}); it needs a restart", token,
                  outcome.error.empty()
                      ? ::rb_blitz::settings::HotApplyStatusToken(outcome.status)
                      : outcome.error.c_str());
    }
  }
  REXLOG_INFO("settings_bridge: {} of {} changed row(s) applied live; {} row(s) still need a "
              "restart",
              applied, changed.size(), restart.size());
}

// The diagnostic, gated the way P5b's provider gate is: it puts a hot row through the *real*
// channel (a set and a commit, exactly what the menu writes), so a boot log proves the live path
// and not only the tests. It writes the row's own cvar and therefore changes this run, which is why
// it is off by default and read from the environment.
void RunHotApplyDiagnostic() {
  const char* env = std::getenv("REX_SETTINGS_HOT_APPLY_DIAGNOSTIC");
  if (env == nullptr || env[0] == '\0' || env[0] == '0') {
    return;
  }
  Request set;
  set.op = Op::kSet;
  set.setting = "graphics.vsync";
  set.value = WireValue::Bool(false);
  g_dispatcher.Dispatch(set);
  Request commit;
  commit.op = Op::kCommit;
  const Response response = g_dispatcher.Dispatch(commit);
  REXLOG_INFO("settings_bridge: hot-apply diagnostic committed '{}' -> {}", set.setting,
              StatusName(response.status));
  ApplyHotRows();
}

}  // namespace

// The entry points the overridden builtins call, and the only names this file exports besides
// Configure(). They are named rather than anonymous because the hooks at the bottom of the file
// are at global scope (that is where a strong REX_FUNC definition belongs), and they stay out of
// the header because they take the guest register context while the header is SDK-free on purpose.
//
// Each returns true when the call was ours and the guest has already been given its answer, so the
// hook forwards only when this returns false.

bool TakeExists(PPCContext& ctx, uint8_t* base) {
  const std::string path = ArgumentString(base, ctx, ctx.r4.u32, 0);
  if (g_enabled && !g_forward_only && path == ui::screen::kForcedResolutionProfileQuery) {
    const auto* boot = boot::SettingsBoot::Current();
    const auto* service = boot ? boot->service() : nullptr;
    const bool forced = service && service->UsesForcedResolutionAspect();
    WriteResultCell(base, ctx.r3.u32, forced ? 1u : 0u);
    return true;
  }
  if (path == ultimate_runtime::kUnlockAllClear) {
    const bool applied = g_enabled && !g_forward_only && ultimate_runtime::UnlockAllRouteReady() &&
                         SetOfflineUserUnlockAll(base, false);
    WriteResultCell(base, ctx.r3.u32, applied ? 1u : 0u);
    return true;
  }
  if (path == ::rb_blitz::offline_powerups::kActiveQuery) {
    WriteResultCell(base, ctx.r3.u32, ::rb_blitz::offline_powerups::Active(base) ? 1u : 0u);
    return true;
  }
#if defined(RB_BLITZ_IOS) || defined(RB_BLITZ_ANDROID)
  if (path == "rbbz-ios/pause-request") {
#if defined(RB_BLITZ_ANDROID)
    const bool pending = ::rb_blitz::platform::ConsumeAndroidAutoPause();
#else
    const bool pending = ::rb_blitz::platform::ConsumeIOSAutoPause();
#endif
    WriteResultCell(base, ctx.r3.u32, pending ? 1u : 0u);
    return true;
  }
#endif
  // Read the GPU provider's completed ticket on this guest thread, where the
  // settings service and ledger are owned. No GPU thread mutates either one.
  if (const auto progress = ::rb_blitz::assets::LatestAppliedControllerScheme()) {
    if (auto* boot = ::rb_blitz::settings::boot::SettingsBoot::Current())
      boot->AcknowledgeControllerLayout(progress->ticket, progress->scheme);
  }
  const bool selection_enabled = ::rb_blitz::settings::ultimate_runtime::CanRunSongEntry(
      ::rb_blitz::ultimate::Provider(),
      ::rb_blitz::settings::ultimate_runtime::SelectionRouteReady(),
      g_ultimate_refresh_trial, g_enabled, g_forward_only);
  if (path == ::rb_blitz::settings::ultimate_runtime::kSelectionTrialQuery) {
    if (selection_enabled) g_selection_receipt.Begin();
    WriteResultCell(base, ctx.r3.u32, selection_enabled ? 1u : 0u);
    return true;
  }
  if (path == ::rb_blitz::settings::ultimate_runtime::kSelectionSetQuery) {
    WriteResultCell(base, ctx.r3.u32,
                    selection_enabled && g_selection_receipt.Witness(path) ? 1u : 0u);
    return true;
  }
  if (path == ::rb_blitz::settings::ultimate_runtime::kSelectionAppliedQuery) {
    bool dispatched = false;
    if (selection_enabled) {
      if (auto* boot = ::rb_blitz::settings::boot::SettingsBoot::Current();
          boot && boot->service() && g_selection_receipt.Ready(boot->service()->revision())) {
        boot->AcknowledgeSongSelectionRefresh(boot->service()->revision());
        g_selection_receipt.Complete();
        dispatched = true;
      }
    }
    WriteResultCell(base, ctx.r3.u32, dispatched ? 1u : 0u);
    return true;
  }
  if (path == ::rb_blitz::settings::ultimate_runtime::kSongBeginQuery) {
    const bool enabled = ::rb_blitz::settings::ultimate_runtime::CanRunSongEntry(
        ::rb_blitz::ultimate::Provider(),
        ::rb_blitz::settings::ultimate_runtime::SongEntryRouteReady(),
        g_ultimate_refresh_trial, g_enabled, g_forward_only);
    if (enabled) g_song_entry_receipt.BeginSong();
    WriteResultCell(base, ctx.r3.u32, enabled ? 1u : 0u);
    return true;
  }
  if (path == ultimate_runtime::kLoadingGameplayBeginQuery) {
    auto* boot = boot::SettingsBoot::Current();
    g_loading_gameplay_revision.reset();
    if (boot && boot->service() && (GameplayRouteEnabled(SettingId::kGems) ||
                                     GameplayRouteEnabled(SettingId::kGameSpeed)))
      g_loading_gameplay_revision = boot->service()->revision();
    WriteResultCell(base, ctx.r3.u32, g_loading_gameplay_revision ? 1u : 0u);
    return true;
  }
  if (const auto* binding = ultimate_runtime::ProductionSongEntryBindingForPath(path)) {
    auto* boot = boot::SettingsBoot::Current();
    const auto revision = binding->id == SettingId::kGems ? g_loading_gameplay_revision :
        (boot && boot->service() ? std::optional{boot->service()->revision()} : std::nullopt);
    const bool enabled = boot && revision && GameplayRouteEnabled(binding->id);
    if (enabled)
      boot->AcknowledgeNextSongSetting(binding->id, *revision);
    WriteResultCell(base, ctx.r3.u32, enabled ? 1u : 0u);
    return true;
  }
  if (path == ultimate_runtime::kGameSpeedAppliedQuery) {
    auto* boot = boot::SettingsBoot::Current();
    const bool enabled = boot && g_loading_gameplay_revision &&
                         GameplayRouteEnabled(SettingId::kGameSpeed);
    if (enabled)
      boot->AcknowledgeNextSongSetting(SettingId::kGameSpeed, *g_loading_gameplay_revision);
    WriteResultCell(base, ctx.r3.u32, enabled ? 1u : 0u);
    return true;
  }
  if (path == ultimate_runtime::kTrackWigglesAppliedQuery) {
    // The loading screen's transition-complete handler builds track geometry on the UI thread.
    constexpr auto id = SettingId::kDisableRandomWiggles;
    auto* boot = boot::SettingsBoot::Current();
    const bool enabled = boot && boot->service() && GameplayRouteEnabled(id);
    if (enabled) boot->AcknowledgeNextSongSetting(id, boot->service()->revision());
    WriteResultCell(base, ctx.r3.u32, enabled ? 1u : 0u);
    return true;
  }
  if (path == ultimate_runtime::kSceneryPendingQuery) {
    auto* boot = boot::SettingsBoot::Current();
    g_scenery_revision.reset();
    if (boot && boot->service() && GameplayRouteEnabled(SettingId::kForcePlot)) {
      const uint64_t revision = boot->service()->revision();
      const bool legacy_plot = !g_legacy_plot_applied &&
          ::rb_blitz::ultimate::Provider().legacy_numeric_force_plot;
      if (legacy_plot || std::ranges::any_of(kSceneryRows, [&](SettingId id) {
            return boot->NextSongSettingPending(id, revision);
          })) g_scenery_revision = revision;
    }
    WriteResultCell(base, ctx.r3.u32, g_scenery_revision ? 1u : 0u);
    return true;
  }
  if (path == ultimate_runtime::kSceneryAppliedQuery) {
    auto* boot = boot::SettingsBoot::Current();
    const auto revision = std::exchange(g_scenery_revision, std::nullopt);
    if (boot && revision) {
      g_legacy_plot_applied = true;
      for (const SettingId id : kSceneryRows) boot->AcknowledgeNextSongSetting(id, *revision);
    }
    WriteResultCell(base, ctx.r3.u32, boot && revision ? 1u : 0u);
    return true;
  }
  if (::rb_blitz::settings::ultimate_runtime::CanRunSongEntry(
          ::rb_blitz::ultimate::Provider(),
          ::rb_blitz::settings::ultimate_runtime::SongEntryRouteReady(),
          g_ultimate_refresh_trial, g_enabled, g_forward_only) &&
      g_song_entry_receipt.Witness(path)) {
    WriteResultCell(base, ctx.r3.u32, 1u);
    return true;
  }
  if (path == ::rb_blitz::settings::ultimate_runtime::kSongAppliedQuery) {
    bool dispatched = false;
    uint64_t revision = 0;
    if (::rb_blitz::settings::ultimate_runtime::CanRunSongEntry(
            ::rb_blitz::ultimate::Provider(),
            ::rb_blitz::settings::ultimate_runtime::SongEntryRouteReady(),
            g_ultimate_refresh_trial, g_enabled, g_forward_only)) {
      if (auto* boot = ::rb_blitz::settings::boot::SettingsBoot::Current();
          boot && boot->service()) {
        revision = boot->service()->revision();
        if (g_song_entry_receipt.Ready(revision)) {
          boot->AcknowledgeNextSongRefresh(revision);
          g_song_entry_receipt.Complete();
          dispatched = true;
        }
      }
    }
    WriteResultCell(base, ctx.r3.u32, dispatched ? 1u : 0u);
    REXLOG_INFO("settings_bridge: Ultimate song-entry command completed for revision {} ({})",
                revision,
                dispatched ? "sent to the pending-row ledger" : "not eligible");
    return true;
  }
  if (path == ultimate_runtime::kHudRouteQuery) {
    WriteResultCell(base, ctx.r3.u32, HudRouteEnabled() ? 1u : 0u);
    return true;
  }
  if (path.starts_with(ultimate_runtime::kHudAppliedPrefix)) {
    bool applied = false;
    const auto* binding = ultimate_adapter::BindingForToken(
        std::string_view(path).substr(ultimate_runtime::kHudAppliedPrefix.size()));
    auto* boot = boot::SettingsBoot::Current();
    if (binding && boot && boot->service() && HudRouteEnabled()) {
      const auto pending = g_pending_hud.find(binding->id);
      const auto* value = boot->service()->CommittedProviderValue(binding->id);
      if (pending != g_pending_hud.end() && value && ValueEquals(*value, pending->second.value)) {
        boot->NoteAppliedRows({{binding->id, *value}},
                              {{binding->id, HotApplyStatus::kApplied, {}}},
                              pending->second.generation);
        g_pending_hud.erase(pending);
        applied = true;
      }
    }
    WriteResultCell(base, ctx.r3.u32, applied ? 1u : 0u);
    return true;
  }
  bool menu_answer = false;
  if (::rb_blitz::menu_filter::AnswerRuntimeMenuQuery(path, &menu_answer)) {
    WriteResultCell(base, ctx.r3.u32, menu_answer ? 1u : 0u);
    return true;
  }
  bool update_answer = false;
  if (::rb_blitz::messages::AnswerUpdateQuery(path, &update_answer)) {
    WriteResultCell(base, ctx.r3.u32, update_answer ? 1u : 0u);
    return true;
  }
  bool management_answer = false;
  if (::rb_blitz::library::guest::Query(ctx, base, path, &management_answer)) {
    WriteResultCell(base, ctx.r3.u32, management_answer ? 1u : 0u);
    return true;
  }
  bool recovery_answer = false;
  if (::rb_blitz::loading::CrashRecoveryQuery(path, &recovery_answer)) {
    WriteResultCell(base, ctx.r3.u32, recovery_answer ? 1u : 0u);
    return true;
  }
  bool dialog_answer = false;
  if (::rb_blitz::ui::portrait_dialog::AnswerQuery(path, &dialog_answer)) {
    WriteResultCell(base, ctx.r3.u32, dialog_answer ? 1u : 0u);
    return true;
  }
  bool header_answer = false;
  if (::rb_blitz::input::AnswerMenuHeaderQuery(path, &header_answer)) {
    WriteResultCell(base, ctx.r3.u32, header_answer ? 1u : 0u);
    return true;
  }
  uint32_t graphics_answer = 0;
  if (::rb_blitz::graphics::LoadingQuery(path, &graphics_answer) ||
      ::rb_blitz::content_progress::ViewQuery(path, &graphics_answer)) {
    WriteResultCell(base, ctx.r3.u32, graphics_answer);
    return true;
  }
  // The "Play Current Song" probes (owner feature, 2026-10-14) ride the same builtin but are not part
  // of the settings channel: they are the main menu's only way to ask the host which pooled DLC song
  // is playing, so they are answered even on a boot that turns the settings channel off or makes it
  // forward-only. The whole `rbbz-play/` namespace is ours (src/hooks/menu_music_pool.h).
  bool play_answer = false;
  if (::rb_blitz::shell_music::AnswerPlayQuery(path, &play_answer)) {
    WriteResultCell(base, ctx.r3.u32, play_answer ? 1u : 0u);
    return true;
  }
  // The RhythmVerse store's own one-bit queries (plan P1) ride this builtin too, and are answered
  // even on a boot that turns the settings channel off: they ask the host store rather than the
  // settings store, and the main menu's entry depends on them (src/store/store_settings.h).
  bool store_answer = false;
  if (::rb_blitz::store::AnswerStoreQuery(path, &store_answer)) {
    WriteResultCell(base, ctx.r3.u32, store_answer ? 1u : 0u);
    return true;
  }
  // P9-10's press gate (`rbbz-store/catalogue/failed`): the catalogue holds no offers and its
  // last walk failed. Answered by the catalogue worker rather than the settings snapshot, and
  // before the settings gate for the same reason (the main menu's store row depends on it).
  bool catalogue_answer = false;
  if (::rb_blitz::store::AnswerCatalogueQuery(path, &catalogue_answer)) {
    WriteResultCell(base, ctx.r3.u32, catalogue_answer ? 1u : 0u);
    return true;
  }
  // P5's download state predicates (`rbbz-store/state/<job>/<state>`,
  // `progress/<job>/at-least/<bucket>`, `error/<job>/<token>`) are the same one-bit read. They
  // are answered here for the same reason: the store owns them, not the settings channel.
  bool download_answer = false;
  if (path == "rbbz-store/discovery/pending" || path == "rbbz-store/discovery/take-hold") {
    const bool answer = ::rb_blitz::store::Settings()->enabled &&
        (path.ends_with("/pending") ? !::rb_blitz::store::PendingDownloads().empty() :
         ::rb_blitz::ui::download_prompt::RefreshHold().TakeRequest());
    WriteResultCell(base, ctx.r3.u32, answer ? 1u : 0u);
    return true;
  }
  if (path == "rbbz-store/queue/paused-all" || path.starts_with("rbbz-store/queue/paused/")) {
    const auto queue = ::rb_blitz::store::SnapshotDownloads();
    const auto token = std::string_view(path).substr(path.find_last_of('/') + 1);
    const bool paused = path.ends_with("/paused-all") ? queue.paused_all :
        std::any_of(queue.jobs.begin(), queue.jobs.end(), [&](const auto& row) {
          return std::to_string(row.id) == token && row.manually_paused;
        });
    WriteResultCell(base, ctx.r3.u32, paused ? 1u : 0u);
    return true;
  }
  if (::rb_blitz::store::AnswerDownloadQuery(path, &download_answer)) {
    WriteResultCell(base, ctx.r3.u32, download_answer ? 1u : 0u);
    return true;
  }
  // P4's search bits (`rbbz-store/search/show|seed`) are the store record's read half - the same
  // one-bit channel again, answered with the settings channel off for the same reason. P9-11
  // retired the key pages' own probes (`open`, `ready`, `state/<token>`, `count/at-least/<n>`)
  // along with the pages.
  bool search_answer = false;
  if (::rb_blitz::store::AnswerSearchQuery(path, &search_answer)) {
    WriteResultCell(base, ctx.r3.u32, search_answer ? 1u : 0u);
    return true;
  }
  bool art_answer = false;
  if (::rb_blitz::store::AnswerArtQuery(path, &art_answer)) {
    WriteResultCell(base, ctx.r3.u32,
                    art_answer && ::rb_blitz::store::Settings()->enabled ? 1u : 0u);
    return true;
  }
  if (!g_enabled || g_forward_only) {
    return false;
  }
  if (path == "rbbz-settings/ultimate/trial-enabled") {
    WriteResultCell(base, ctx.r3.u32,
                    g_ultimate_refresh_trial && ::rb_blitz::ultimate::Provider().Active()
                        ? 1u : 0u);
    return true;
  }
  if (path.starts_with(::rb_blitz::settings::ultimate_runtime::kValuePrefix)) {
    ::rb_blitz::settings::ultimate_runtime::RuntimeValue value;
    WriteResultCell(base, ctx.r3.u32, UltimateRuntimeValue(path, &value) ? 1u : 0u);
    return true;
  }
  if (!IsNamespacedPath(path)) {
    return false;
  }
  bool ours = false;
  const bool answer = QueryValue(path, &ours);
  WriteResultCell(base, ctx.r3.u32, (ours && answer) ? 1u : 0u);
  return true;
}

template <typename WriteRow>
void ReturnRows(PPCContext& ctx, uint8_t* base, size_t count, size_t scratch, WriteRow write_row) {
  // Use the title's own allocator/constructor pair: DataArray is a 16-byte header with a
  // separately allocated node buffer and a u16 reference count at +10. A raw node buffer is
  // not an array. Transfer the constructor's one reference to the returned DataNode; normal
  // variable/list ownership then releases it, just as the original read_file does.
  PPCContext call=ctx;
  rex::ScopeGuard restore_fpscr([&] { ctx.fpscr=call.fpscr; });
  rex::ppc::OpenCallFrame(call, base, static_cast<uint32_t>((scratch + 0x100 + 15) & ~size_t{15}));
  const uint32_t chars = call.r1.u32 + 0x80;
  call.r3.u32 = 16;
  call.r4.u32 = 16;
  __imp__sub_82457F50(call, base);
  const uint32_t array = call.r3.u32;
  if (array == 0) {
    WriteResultCell(base, ctx.r3.u32, 0);
    return;
  }
  call.r3.u32 = array;
  call.r4.u32 = static_cast<uint32_t>(count);
  __imp__sub_823FB260(call, base);
  const uint32_t nodes = rex::memory::load_and_swap<uint32_t>(base + array);
  for (size_t i = 0; i < count; ++i)
    write_row(call, i, nodes + static_cast<uint32_t>(i * 8), chars);
  WriteResultCell(base, ctx.r3.u32, array, 16);
}

void ReturnTextRows(PPCContext& ctx, uint8_t* base, const std::vector<std::string>& lines) {
  size_t longest = 0;
  for (const auto& line : lines) longest = std::max(longest, line.size());
  ReturnRows(ctx, base, lines.size(), longest + 1, [&](PPCContext& call, size_t i, uint32_t node, uint32_t chars) {
    std::memcpy(base + chars, lines[i].c_str(), lines[i].size() + 1);
    call.r3.u32 = node;
    call.r4.u32 = chars;
    __imp__sub_8245C878(call, base);
    const uint32_t symbol = rex::memory::load_and_swap<uint32_t>(base + node);
    WriteResultCell(base, node, symbol, 5);
  });
}

::rb_blitz::ui::download_queue::Row DownloadViewRow(
    const ::rb_blitz::store::DownloadQueueRow& row, bool history, std::string_view locale) {
  using namespace ::rb_blitz;
  using store::JobState;
  const auto key = [&] -> std::string_view {
    switch (row.status.state) {
      case JobState::kPaused: return "recomp.store.download.paused";
      case JobState::kDownloading: return "recomp.store.download.transferring";
      case JobState::kWaitingToInstall: return "recomp.store.download.waiting";
      case JobState::kInstalled: return "recomp.store.download.installed";
      case JobState::kCancelled: return "recomp.store.download.canceled";
      case JobState::kFailed: return "recomp.store.download.failed";
      default: return "recomp.store.download.queued";
    }
  }();
  std::string status(localization::Text(locale, key));
  std::string timestamp;
  if (history && row.stamp > 0) {
    const auto time = std::chrono::sys_seconds{std::chrono::seconds(row.stamp)};
    const std::chrono::year_month_day date{std::chrono::floor<std::chrono::days>(time)};
    const std::chrono::hh_mm_ss clock{time - std::chrono::floor<std::chrono::days>(time)};
    timestamp = std::format("{:04}-{:02}-{:02} {:02}:{:02} UTC", int(date.year()),
                            unsigned(date.month()), unsigned(date.day()),
                            clock.hours().count(), clock.minutes().count());
  }
  const auto clean = [](std::string text) {
    for (auto& ch : text)
      if (static_cast<unsigned char>(ch) < 32 || ch == '<' || ch == '>') ch = ' ';
    return text;
  };
  const bool active = row.status.state == JobState::kDownloading ||
                      row.status.state == JobState::kWaitingToInstall;
  const int percent = row.status.total > 0 ? row.status.bucket :
      row.status.state == JobState::kQueued ? 0 : -1;
  return {row.id, clean(row.title), clean(row.artist), std::move(status), std::move(timestamp),
          percent, active, row.status.state == JobState::kDownloading};
}

bool TakeRead(PPCContext& ctx, uint8_t* base) {
  const std::string path = ArgumentString(base, ctx, ctx.r4.u32, 0);
  if (path == "rbbz-mobile-layout/songs/revision" || path == "rbbz-mobile-layout/songs/portrait") {
    const auto viewport = ui::CurrentPortraitViewport();
    WriteResultCell(base, ctx.r3.u32, path.ends_with("/revision")
        ? uint32_t(viewport.geometry_version & 0x7fffffff) : uint32_t(InterfacePortraitEnabled()));
    return true;
  }
  if (path == "rbbz-mobile-layout/songs/header") {
    WriteResultCell(base, ctx.r3.u32, input::PortraitLibraryActive() ? 1u : 0u);
    return true;
  }
  if (path == "rbbz-mobile-layout/songs/ready" || path == "rbbz-mobile-layout/lists/ready") {
    WriteResultCell(base, ctx.r3.u32, input::MobileListReady() ? 1u : 0u);
    return true;
  }
  if (path == "rbbz-mobile-layout/revision") {
    const auto viewport = ui::CurrentPortraitViewport();
    WriteResultCell(base, ctx.r3.u32, uint32_t(viewport.geometry_version & 0x7fffffff));
    return true;
  }
  if (path == "rbbz-mobile-layout/portrait") {
    WriteResultCell(base, ctx.r3.u32, InterfacePortraitEnabled() ? 1u : 0u);
    return true;
  }
  if (path == "rbbz-mobile-layout/gameplay/portrait") {
    WriteResultCell(base, ctx.r3.u32, GameplayPortraitEnabled() ? 1u : 0u);
    return true;
  }
  constexpr std::string_view startup_layout = "rbbz-mobile-layout/startup/";
  if (path.starts_with(startup_layout)) {
    const auto field = std::string_view(path).substr(startup_layout.size());
    const auto viewport = ui::CurrentPortraitViewport();
    const float aspect = viewport.drawable_height > 0 ? float(viewport.drawable_width) / viewport.drawable_height
        : ui::screen::CurrentMenuConfiguration().portrait_aspect;
    const auto splash = ui::PortraitSplash(aspect);
    const auto connection = ui::PortraitLoading(aspect);
    const auto song = ui::PortraitSongLoading(aspect);
    const auto fit = ui::FitPortraitViewport(splash.width / 480, viewport);
    const std::pair<std::string_view, float> values[] = {
        {"center_x", fit.x}, {"center_z", fit.z}, {"warning_width", splash.width * .84f * fit.scale},
        {"warning_text", 16.5f * fit.scale},
        {"warning_spinner", ui::kPortraitAutosaveSpinnerScale * fit.scale},
        {"warning_spinner_radius", ui::kPortraitAutosaveSpinnerRadius * fit.scale},
        {"warning_gap", ui::kPortraitAutosaveGap * fit.scale},
        {"connection_width", connection.text_width * fit.scale}, {"connection_text", connection.text_size * fit.scale},
        {"connection_status_z", fit.Z(connection.text_bottom_z)}, {"connection_percent_z", fit.Z(connection.percent_z)},
        {"connection_bar_scale", connection.bar_width / 256 * fit.scale},
        {"connection_bar_offset", (connection.bar_gap + connection.bar_height / 2) * fit.scale},
        {"connection_button_x", connection.button_x * fit.scale},
        {"connection_button_scale", connection.button_scale * fit.scale},
        {"connection_button_width_scale", connection.button_width / ui::input_font::kMobileConnectionSurfaceWidth * fit.scale},
        {"connection_footer_z", fit.Z(-187)},
        {"song_tip_z", fit.Z(song.tip_z)}, {"song_tip_width", song.tip_width * fit.scale},
        {"song_tip_text", song.tip_size * fit.scale}, {"song_powerups_z", fit.Z(song.powerup_z)},
        {"song_powerup_step", song.powerup_step * fit.scale}, {"song_powerup_scale", song.powerup_radius / 60 * fit.scale},
        {"song_powerup_width", song.powerup_name_width * fit.scale}, {"song_powerup_text", song.powerup_name_size * fit.scale},
        {"song_powerup_name_z", (-song.powerup_radius - 9) * fit.scale}, {"song_status_width", song.status_width * fit.scale},
        {"song_status_text", song.status_size * fit.scale}, {"song_ready_width", splash.start_text_width * splash.start_scale * fit.scale},
        {"song_ready_text", splash.start_text_size * splash.start_scale * fit.scale}};
    const auto value = std::ranges::find(values, field, &std::pair<std::string_view, float>::first);
    if (value == std::end(values)) return false;
    WriteResultCell(base, ctx.r3.u32, std::bit_cast<uint32_t>(value->second), 1u);
    return true;
  }
  constexpr std::string_view splash_layout = "rbbz-mobile-layout/splash/";
  if (path.starts_with(splash_layout)) {
    const auto field = std::string_view(path).substr(splash_layout.size());
    const auto viewport = ui::CurrentPortraitViewport();
    const auto authored_aspect = ui::screen::CurrentMenuConfiguration().portrait_aspect;
    const float aspect = viewport.drawable_height > 0
        ? float(viewport.drawable_width) / viewport.drawable_height : authored_aspect;
    if (field == "revision") {
      WriteResultCell(base, ctx.r3.u32, uint32_t(viewport.geometry_version & 0x7fffffff));
    } else if (field == "portrait") {
      WriteResultCell(base, ctx.r3.u32, InterfacePortraitEnabled() ? 1u : 0u);
    } else {
      const auto layout = ui::PortraitSplash(aspect, true);
      const auto fit = ui::FitMobilePortraitSplash(layout, viewport);
      const float backdrop_scale = layout.width / (480 * 16.f / 9);
      const std::pair<std::string_view, float> values[] = {
          {"center_x", fit.x}, {"center_z", fit.z}, {"logo_scale", layout.logo_scale * fit.scale},
          {"logo_z", fit.Z(layout.logo_z)}, {"start_scale", layout.start_scale * fit.scale},
          {"start_z", fit.Z(layout.start_z)}, {"list_fit", fit.scale}, {"list_scale", layout.menu_list_scale},
          {"list_z", layout.list_z}, {"city_scale", layout.city_scale}, {"city_z", layout.city_z},
          {"backdrop_scale", backdrop_scale}, {"backdrop_x", 7.18688965f * backdrop_scale},
          {"shade_scale", layout.width / ui::PortraitSplash(authored_aspect).width}};
      const auto value = std::ranges::find(values, field, &std::pair<std::string_view, float>::first);
      if (value == std::end(values)) return false;
      WriteResultCell(base, ctx.r3.u32, std::bit_cast<uint32_t>(value->second), 1u);
    }
    return true;
  }
  if (path == "rbbz-store/queue/revision") {
    WriteResultCell(base, ctx.r3.u32, static_cast<uint32_t>(
        ::rb_blitz::store::DownloadQueueRevision() & 0x7fffffff));
    return true;
  }
  const bool queue_rows = path.starts_with("rbbz-store/queue/rows/");
  const bool queue_history = path.starts_with("rbbz-store/queue/history/");
  auto& queue_view = ::rb_blitz::ui::download_queue::CurrentView();
  if (path == "rbbz-store/queue/structure") {
    WriteResultCell(base, ctx.r3.u32, queue_view.structure);
    return true;
  }
  if (queue_rows || queue_history || path == "rbbz-store/queue/tokens") {
    std::vector<std::string> lines;
    if (path.ends_with("/tokens")) {
      for (const auto& row : queue_view.rows) lines.push_back(std::to_string(row.id));
    } else {
      const auto snapshot = ::rb_blitz::store::SnapshotDownloads();
      const auto locale = std::string_view(path).substr(path.find_last_of('/') + 1);
      const auto& visible = queue_history ? snapshot.history : snapshot.jobs;
      std::vector<::rb_blitz::ui::download_queue::Row> next;
      next.reserve(visible.size());
      for (const auto& row : visible) {
        next.push_back(DownloadViewRow(row, queue_history, locale));
        lines.push_back(std::to_string(row.id));
      }
      queue_view.Update(std::move(next), queue_history);
    }
    ReturnTextRows(ctx, base, lines);
    return true;
  }
  if (path == "rbbz-load/recovery/song") {
    ::rb_blitz::shell_music::ReturnSongSymbol(ctx, base, ::rb_blitz::loading::RecoveredSongTitle());
    return true;
  }
  if (path == "rbbz-messages/update/message") {
    ::rb_blitz::shell_music::ReturnSongSymbol(ctx, base, ::rb_blitz::messages::UpdateMessage());
    return true;
  }
  // Independent of the settings channel, like the rbbz-play/begin query. Use
  // the same native Symbol constructor as binding text below, preserving the
  // exact metadata spelling that SongMgr expects (DataNode type 5).
  if (path == "rbbz-manage/focus") {
    WriteResultCell(base, ctx.r3.u32, ::rb_blitz::library::guest::FocusIndex());
    return true;
  }
  if (const auto representative = ::rb_blitz::library::guest::VersionRepresentative(path)) {
    WriteResultCell(base, ctx.r3.u32, static_cast<uint32_t>(*representative));
    return true;
  }
  if (path == "rbbz-manage/version-ids") {
    const auto rows = ::rb_blitz::library::guest::VersionRows();
    ReturnRows(ctx, base, rows.size(), 0, [&](PPCContext&, size_t i, uint32_t node, uint32_t) {
      WriteResultCell(base, node, static_cast<uint32_t>(rows[i]));
    });
    return true;
  }
  constexpr std::string_view card_key = "rbbz-manage/card-key/";
  if (path.starts_with(card_key)) {
    ::rb_blitz::shell_music::ReturnSongSymbol(
        ctx, base, ::rb_blitz::library::guest::CardSongKey(std::string_view(path).substr(card_key.size())));
    return true;
  }
  std::vector<std::string> management_text;
  if (::rb_blitz::library::guest::Read(path, &management_text)) {
    ReturnTextRows(ctx, base, management_text);
    return true;
  }
  if (path == "rbbz-play/song") {
    const auto key = ::rb_blitz::shell_music::SelectedSongKey();
    ::rb_blitz::shell_music::ReturnSongSymbol(ctx, base, key);
    return true;
  }
  if (!g_enabled || g_forward_only) return false;
  if (path == "rbbz-settings/song-management/hidden-count") {
    const auto* boot = ::rb_blitz::settings::boot::SettingsBoot::Current();
    const size_t count = boot && boot->service() ? boot->service()->HiddenSongCount() : 0;
    WriteResultCell(base, ctx.r3.u32, static_cast<uint32_t>(count));
    return true;
  }
  if (!IsNamespacedPath(path)) return false;
  if (path.starts_with(::rb_blitz::settings::ultimate_runtime::kValuePrefix)) {
    ::rb_blitz::settings::ultimate_runtime::RuntimeValue value;
    if (!UltimateRuntimeValue(path, &value)) {
      WriteResultCell(base, ctx.r3.u32, 0);
      return true;
    }
    if (value.kind == ::rb_blitz::settings::ultimate_runtime::RuntimeValue::Kind::kSymbol) {
      ::rb_blitz::shell_music::ReturnSongSymbol(ctx, base, value.symbol);
    } else {
      WriteResultCell(base, ctx.r3.u32, value.scalar,
                      value.kind == ::rb_blitz::settings::ultimate_runtime::RuntimeValue::Kind::kFloat
                          ? 1u : 0u);
    }
    return true;
  }
  constexpr std::string_view prefix = "rbbz-settings/text/";
  const auto snapshot = ::rb_blitz::input::CurrentInput();
  std::vector<std::string> lines;
  if (path.starts_with(prefix)) {
    const std::string_view panel = std::string_view(path).substr(prefix.size());
    lines = ::rb_blitz::ui::screen::PanelBindingText(panel, *snapshot);
    if (::rb_blitz::settings::title::mouse_native_trace.Get() && !lines.empty()) {
      // Keep source names readable alongside the private font glyphs sent to the guest.
      std::string sources;
      for (const auto& line : lines) {
        if (!sources.empty()) sources += " | ";
        sources += line;
      }
      REXLOG_INFO("settings_bridge: binding sources {}: {}", panel, sources);
    }
    if (!lines.empty() && ::rb_blitz::assets::InputIconsAvailable()) {
      auto view = ::rb_blitz::input::icons::CaptureActive(
          ::rb_blitz::assets::ControllerSchemeRegistry());
      view.input = snapshot;
      view.revision = snapshot->revision;
      std::vector<size_t> windows;
      {
        std::lock_guard lock(g_icon_page_mutex);
        const auto it = g_icon_page_offsets.find(std::string(panel));
        if (it != g_icon_page_offsets.end()) windows = it->second;
      }
      const auto catalog = ::rb_blitz::hooks::EnsureInputCatalog(view);
      auto page = ::rb_blitz::ui::input_icon_rows::Build(
          ::rb_blitz::ui::screen::PanelRowSymbols(panel), lines, view, windows,
          catalog.get());
      {
        std::lock_guard lock(g_icon_page_mutex);
        g_icon_page_offsets[std::string(panel)] = page.window_starts;
      }
      if (page.overflow) {
        REXLOG_WARN("input_icons: '{}' needs more than {} distinct image slots; affected rows retain full text",
                    panel, ::rb_blitz::ui::input_font::kRowIconCount);
      }
      lines = std::move(page.lines);
    }
  }
  if (lines.empty()) {
    WriteResultCell(base, ctx.r3.u32, 0);
    return true;
  }

  ReturnTextRows(ctx, base, lines);
  std::string logged;
  for (const auto& line : lines) {
    if (!logged.empty()) logged += " | ";
    logged += line;
  }
  REXLOG_INFO("settings_bridge: binding text {}: {}", path.substr(prefix.size()), logged);
  return true;
}

bool TakeWrite(PPCContext& ctx, uint8_t* base) {
  const std::string path = ArgumentString(base, ctx, ctx.r4.u32, 0);
  if (path == "rbbz-mobile-layout/songs/capture" || path == "rbbz-mobile-layout/songs/restore" ||
      path == "rbbz-mobile-layout/lists/capture" || path == "rbbz-mobile-layout/lists/restore") {
    input::PreserveMobileList(ctx, base, path.ends_with("/capture"));
    WriteResultCell(base, ctx.r3.u32, 0);
    return true;
  }
#if defined(RB_BLITZ_IOS) || defined(RB_BLITZ_ANDROID)
  if (path == "rbbz-ios/game/enter" || path == "rbbz-ios/game/exit") {
#if defined(RB_BLITZ_ANDROID)
    ::rb_blitz::platform::SetAndroidInSong(path == "rbbz-ios/game/enter");
#else
    ::rb_blitz::platform::SetIOSInSong(path == "rbbz-ios/game/enter");
#endif
    WriteResultCell(base, ctx.r3.u32, 0);
    return true;
  }
  if (path == "rbbz-ios/game/won" || path == "rbbz-ios/game/lost") {
    ::rb_blitz::diag::shader_trace::ObserveFrameSongOutcome(path == "rbbz-ios/game/won");
    WriteResultCell(base, ctx.r3.u32, 0);
    return true;
  }
#endif
  if (path == "rbbz-notice/play-current" || path == "rbbz-notice/unhide-songs") {
    const bool play = path.ends_with("/play-current");
    ::rb_blitz::ui::notifications::Post(play ? "library.play-current" : "library.unhide",
        play ? ::rb_blitz::ui::notifications::Level::kInfo : ::rb_blitz::ui::notifications::Level::kError,
        std::string(::rb_blitz::localization::Text(play ? "recomp.menu.play_current_song" :
                                                        "recomp.library.manage.title")),
        std::string(::rb_blitz::localization::Text(play ? "recomp.settings.guest.settings_play_unavailable" :
                                                        "recomp.settings.guest.settings_unhide_songs_error")));
    WriteResultCell(base, ctx.r3.u32, 0);
    return true;
  }
  if (::rb_blitz::library::guest::Write(ctx, base, path)) {
    WriteResultCell(base, ctx.r3.u32, 0);
    return true;
  }
  if (::rb_blitz::messages::HandleUpdateWrite(path)) {
    WriteResultCell(base, ctx.r3.u32, 0);
    return true;
  }
  if (::rb_blitz::store::HandleArtWrite(path, ::rb_blitz::store::Settings()->enabled)) {
    WriteResultCell(base, ctx.r3.u32, 0);
    return true;
  }
  // P4's search keys (`rbbz-store/search/open|done|cancel|key/<token>|text/<hex>`) come first
  // because the download handler below claims the *whole* `rbbz-store/` prefix: it answers `true`
  // for anything it cannot parse as a job command ("refusing a malformed write"), which would
  // otherwise swallow every key press. This parser answers `false` for a `download/...` path, so
  // P5's commands still reach it unchanged.
  std::string search_why;
  if (::rb_blitz::store::HandleStoreSearchWrite(path, &search_why)) {
    // One line per key the guest sends: the measurement's evidence that a press reached the host,
    // and the only way to tell a dropped press from a refused one.
    if (search_why.empty()) {
      REXLOG_INFO("store_search: '{}'", path);
    } else {
      REXLOG_INFO("store_search: '{}' {}", path, search_why);
    }
    WriteResultCell(base, ctx.r3.u32, 0);
    return true;
  }
  // P9-10's retry (`rbbz-store/catalogue/retry`) has to be parsed **before** the download handler,
  // which claims the whole `rbbz-store/` prefix and answers `true` for anything it cannot parse as
  // a job command ("refusing a malformed write") - the same reason P4's search keys come first.
  if (::rb_blitz::store::HandleCatalogueWrite(path)) {
    REXLOG_INFO("store_catalogue: '{}' asked for a fresh walk", path);
    WriteResultCell(base, ctx.r3.u32, 0);
    return true;
  }
  if (path == "rbbz-store/discovery/begin" || path == "rbbz-store/discovery/leave") {
    if (path.ends_with("/begin")) ::rb_blitz::dlc::CaptureDownloadDiscoveryIntent();
    else ::rb_blitz::dlc::ClearDownloadDiscoveryIntent();
    WriteResultCell(base, ctx.r3.u32, 0);
    return true;
  }
  // P5's download commands (`rbbz-store/download/start|cancel|again/<job>`) are the store's, not
  // the settings channel's, so they are consumed before the settings gate - the same ordering the
  // store's read queries use above.
  if (::rb_blitz::store::HandleDownloadWrite(path)) {
    WriteResultCell(base, ctx.r3.u32, 0);
    return true;
  }
  if (!g_enabled || g_forward_only) {
    return false;
  }
  if (path == ultimate_runtime::kUnlockAllCommitOffline || path == ultimate_runtime::kUnlockAllCommitOnline) {
    HandleRequest("rbbz-settings/commit/-/-", ctx, base, path == ultimate_runtime::kUnlockAllCommitOffline);
    WriteResultCell(base, ctx.r3.u32, 0);
    return true;
  }
  if (!IsNamespacedPath(path)) {
    return false;
  }
  if (AdvanceIconPage(path)) {
    WriteResultCell(base, ctx.r3.u32, 0);
    return true;
  }
  HandleRequest(path, ctx, base);
  WriteResultCell(base, ctx.r3.u32, 0);
  return true;
}

void SetInstalledLocales(std::array<bool, localization::kLocales.size()> installed) {
  g_installed_locales = installed;
}

void Configure(uint32_t system_language) {
  g_system_language = system_language;
  g_enabled = rb_blitz::settings::title::settings_bridge.Get();
  g_forward_only = rb_blitz::settings::title::settings_bridge_forward_only.Get();
  g_ultimate_refresh_trial = rb_blitz::settings::title::settings_ultimate_refresh_trial.Get();
  g_song_entry_receipt.Complete();
  g_selection_receipt.Complete();
  g_loading_gameplay_revision.reset();
  g_scenery_revision.reset();
  g_legacy_plot_applied = false;
  g_pending_hud.clear();

  // P7: one writer for the controller profile. The two device gates are read from the cvars here
  // - the boot applied the profile at config rank before this point, so an explicit command-line
  // or environment value has already won - and a row whose value came from either of those stays
  // read-only in the menu. The store publishes the initial binding snapshot before the input
  // system is created, so the first poll reads the profile's tables rather than a default. The
  // old `gameplay_mapping_*` switches are not read at all (restructure plan D3): custom is
  // inferred from the tables.
  {
    const auto effective_bool = [](const char* name, const bool compiled_default) {
      const std::string text = rb_blitz::settings::InspectRuntimeSetting(name).active_value;
      if (text.empty()) return compiled_default;
      return text != "false";
    };
    const auto locked = [](const char* name) {
      const rex::SettingLayer source = rb_blitz::settings::InspectRuntimeSetting(name).staged_source;
      return source == rex::SettingLayer::kCommandLine ||
             source == rex::SettingLayer::kEnvironment;
    };
    ::rb_blitz::input::InputStoreOptions options;
    options.keyboard_support = effective_bool("keyboard_support", true);
    options.mouse_support = effective_bool("mouse_ui_nav", true);
    options.keyboard_locked = locked("keyboard_support");
    options.mouse_locked = locked("mouse_ui_nav");
    options.apply_switch = [](std::string_view name, const bool value, std::string* error) {
      const std::string text = value ? "true" : "false";
      bool ok = false;
      std::string why;
      // The project rule: a guest thread must not touch the cvar registry. This runs from the
      // settings write hook, so the write goes to a short-lived host thread and is read back.
      std::thread worker([&name, &text, &ok, &why] {
        if (!rb_blitz::settings::WriteRuntimeSetting(std::string(name), text, rex::SettingLayer::kRuntime).accepted()) {
          why = "the cvar refused the value";
          return;
        }
        const std::string after = rb_blitz::settings::InspectRuntimeSetting(std::string(name)).active_value;
        if (after != text) {
          why = "the cvar still reads '" + after + "'";
          return;
        }
        ok = true;
      });
      worker.join();
      if (!ok && error != nullptr) {
        *error = why;
      }
      return ok;
    };
    options.on_published = [] { ::rb_blitz::input::InvalidateGameplayInput(); };
    options.pad_connected = [] {
      rex::hid::IInputSystem::PadReading state{};
      return ::rb_blitz::input::SamplePhysicalPad(&state);
    };

    const std::filesystem::path path = ::rb_blitz::profile::CurrentProfilePath();
    ::rb_blitz::profile::ProfileLoadResult load;
    if (!path.empty()) {
      load = ::rb_blitz::profile::LoadProfile(path);
    }
    g_input_store = ::rb_blitz::input::InputStore::Load(path, load, options);
    g_input_store->PublishInitial();
    ::rb_blitz::settings::SetInputBindings(g_input_store.get());
    if (auto* sink = dynamic_cast<ServiceSink*>(g_sink)) {
      sink->SetInputBindingStore(g_input_store.get());
    }
    if (path.empty()) {
      REXLOG_WARN("settings_bridge: Controls store has nowhere to keep the profile; edits will "
                  "not be saved");
    } else {
      REXLOG_INFO("settings_bridge: Controls store '{}'; {}", path.string(),
                  g_input_store->Summary());
    }
  }

  SeedProvider();
  REXLOG_INFO("settings_bridge: typed guest channel {} (namespace '{}', forward-only {})",
              g_enabled ? "on" : "off", kNamespacePrefix, g_forward_only ? "on" : "off");
  // P11a: name the store the channel is editing, so a boot says whether the menu's writes are
  // going to settings.toml (the product path) or to the in-memory stand-in (a build with no
  // settings service, which is what the tests and an unwired tree keep).
  REXLOG_INFO("settings_bridge: store {}", g_sink == static_cast<RequestSink*>(&g_memory)
                                              ? "in-memory (no settings service installed)"
                                              : "the native settings service (settings.toml)");
  // P9: name the live set once, so a boot says what a commit can apply without a restart.
  REXLOG_INFO("settings_bridge: live applier: {}", ::rb_blitz::settings::HotApplierSummary());
  RunHotApplyDiagnostic();
}

void InstallSink(RequestSink* sink, SinkQueries* queries) {
  g_sink = sink != nullptr ? sink : static_cast<RequestSink*>(&g_memory);
  g_queries = queries != nullptr ? queries : static_cast<SinkQueries*>(&g_memory);
  g_dispatcher.SetSink(g_sink);
}

#if defined(RB_BLITZ_IOS) || defined(RB_BLITZ_ANDROID)
void RequestMobilePerformanceApply() { g_mobile_mode_requested = true; }

void ApplyPendingMobilePerformancePlus() {
  if (!g_mobile_mode_requested.exchange(false)) return;
  auto* runtime = boot::SettingsBoot::Current();
  auto* service = runtime ? runtime->service() : nullptr;
  if (!service) return;
#if defined(RB_BLITZ_IOS)
  const auto request = platform::IOSSettingsRestoreRequest();
#else
  const auto request = platform::AndroidAppPaths().user.parent_path() / "settings-restore";
#endif
  const auto result = ApplyQueuedSettingsRestore(request, runtime->paths().settings_file, [&] {
    const auto committed = service->SelectMobilePerformancePlus();
    if (committed.status != CommitStatus::kSaved && committed.status != CommitStatus::kNoChanges)
      return SaveOutcome{.status = committed.status, .errors = committed.errors};

    constexpr auto id = SettingId::kMobileRenderScaleMode;
    const std::map<SettingId, Value> changed{{id, service->RequestedValue(id)}};
    const auto plan = PlanHotApply(changed, service->descriptors());
    const auto generation = runtime->NoteCommittedRows(changed, plan, service->revision());
    const auto outcomes = ApplyHotPlan(plan, RuntimeHotApplier());
    runtime->NoteAppliedRows(plan.live, outcomes, generation);
    if (outcomes.empty() || outcomes.front().status != HotApplyStatus::kApplied)
      return SaveOutcome{.status = CommitStatus::kIoError,
                         .errors = {"could not apply Performance+ to the running game"}};
    return SaveOutcome{.status = committed.status, .wrote = committed.status == CommitStatus::kSaved};
  });
  for (const auto& error : result.errors) REXLOG_ERROR("settings_recovery: {}", error);
}
#endif

}  // namespace rb_blitz::settings::bridge

// 0x8241DFB0 file_exists(path): answer the query channel, forward everything else exactly once.
extern "C" REX_FUNC(sub_8241DFB0) {
  if (rb_blitz::settings::bridge::TakeExists(ctx, base)) {
    return;
  }
  __imp__sub_8241DFB0(ctx, base);
}

// 0x8241DE48 write_file(path, data): take the request channel, forward everything else once.
extern "C" REX_FUNC(sub_8241DE48) {
  if (rb_blitz::settings::bridge::TakeWrite(ctx, base)) {
    return;
  }
  __imp__sub_8241DE48(ctx, base);
}

extern "C" REX_FUNC(sub_8241DD48) {
  if (rb_blitz::settings::bridge::TakeRead(ctx, base)) return;
  __imp__sub_8241DD48(ctx, base);
}
