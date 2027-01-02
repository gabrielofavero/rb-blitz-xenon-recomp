// SPDX-License-Identifier: GPL-2.0-only
// rb_blitz - ReXGlue Recompiled Project
//
// P11a — the boot wiring: the settings service, the path file and the legacy migration, wired into
// the game's own lifecycle.
//
// P3 built the store, the path file and the service as a host-tested lane and left the five
// insertion points named in docs/settings/architecture.md (part 3, storage) §6 to the coordinator; P9 left
// the guest channel's sink (`docs/settings/architecture.md (part 6, hot apply and restart)` §6.3) and the
// restart bootstrap to the same place. This module is that wiring, and it is deliberately *only*
// wiring: every decision it makes is a call into a module that is already tested without a boot
// (settings/service.h, settings/bridge_sink.h, settings/capabilities.h, settings/graphics_policy.h,
// settings/cvars.h, settings/paths.h).
//
// ---------------------------------------------------------------------------------------------
// Order of operations, and why each step is where it is (§4.2 / §7)
// ---------------------------------------------------------------------------------------------
//
//   1. ConfigurePaths  (OnConfigurePaths - silent, logging is not up yet)
//        identity -> paths.toml -> legacy profile -> migrate -> load settings.toml
//        apply the target and licence, the renderer, the DLC/interface rows and the two path roots
//        at the *config* rank, so the game's own rb_blitz.toml - loaded by the SDK right after this
//        hook - still outranks every one of them.
//   2. LogConfigured   (OnPostInitLogging - the first point a line goes anywhere)
//   3. AfterLoadXexImage (OnPostLoadXexImage, after ultimate::Configure)
//        the provider reaches the service; the GPU plugin's own cvars are written now, because
//        they do not exist at step 1; the guest channel is pointed at the service.
//   4. FinishInit      (OnPreLaunchModule - the last hook before the guest thread exists)
//        read the applied cvars back and record any row an explicit source won, so a row the player
//        cannot change says so instead of silently saving a value that never takes effect.
//
// The display probe uses the current Windows mode and the resolution route uses measured title
// guest sizes with the backend's integer draw scale. Settings that affect graphics are applied in
// OnPreSetup after the plugin registers its cvars and before presentation resources are created.

#pragma once

#include <array>
#include <cstdint>
#include <atomic>
#include <mutex>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "settings/bridge_sink.h"
#include "settings/capabilities.h"
#include "settings/cvars.h"
#include "settings/graphics_policy.h"
#include "settings/graphics_boot.h"
#include "settings/hot_apply.h"
#include "settings/migration.h"
#include "settings/mobile_render_budget.h"
#include "settings/mobile_render_scale_policy.h"
#include "settings/model.h"
#include "settings/paths.h"
#include "settings/service.h"
#include "settings/store.h"
#include "settings/window_policy.h"

namespace rb_blitz::settings::boot {

enum class MenuRefreshSurface : uint8_t { kRows, kHeaders, kPause };

// The licence masks the target translation writes. The same values the app's own default uses
// (`license_mask = 1` means "this console owns the title"), and 0 is the emulated console that owns
// nothing - the trial path (contracts §12 keeps the bit values out of the model, so the game passes
// them in).
inline constexpr uint32_t kPurchasedLicenseMask = 1;
inline constexpr uint32_t kTrialLicenseMask = 0;

// The roots the path file selects, resolved the way P3's `ResolvePathValue` resolves them (empty =
// the caller's fallback). Returned rather than applied, because the app owns `PathConfig` and this
// module never sees it.
struct PathRoots {
  bool have_dlc_root = false;
  std::string dlc_root;
  bool have_user_data_root = false;
  std::string user_data_root;
};

class SettingsBoot {
 public:
  SettingsBoot();
  ~SettingsBoot();

  SettingsBoot(const SettingsBoot&) = delete;
  SettingsBoot& operator=(const SettingsBoot&) = delete;

  // --- 1. OnConfigurePaths ----------------------------------------------------------------
  // `executable_dir` is the folder holding rb_blitz.exe: where paths.toml lives, and where a portable
  // profile marker is looked for. Returns the roots the path file names, for the caller to put into
  // its PathConfig; everything else (the cvars, the migration, the store) is done here.
  PathRoots ConfigurePaths(const std::filesystem::path& executable_dir,
                           schema::ReleaseSettings release = schema::CurrentReleaseSettings());

  // --- 2. OnPostInitLogging ---------------------------------------------------------------
  void LogConfigured() const;

  // OnSettingsLoaded, before native driver plugins register their settings.
  bool BeforeGraphicsSetup(const std::string& active_renderer);

  // OnInit, after the graphics plugin registers Xenos settings and before guest launch.
  void ApplyInitialMobileDrawable(DisplayMode drawable);
  void BeginStartupShaderCompilation();

  // --- 3. OnPostLoadXexImage (after ultimate::Configure) ----------------------------------
  // `active_renderer` is the backend token this boot selected ("d3d12" / "vulkan" / empty when
  // nothing was named), which is what the capability snapshot reports as active.
  void AfterLoadXexImage(const std::string& active_renderer, bool retail_executable);

  // --- 4. OnPreLaunchModule ---------------------------------------------------------------
  void FinishInit();
  void SetPresentedProbe(std::function<bool()> probe) { presented_probe_ = std::move(probe); }
  void SetResolutionFailureProbe(std::function<bool()> probe) { resolution_failure_probe_ = std::move(probe); }
  void SetResolutionFailureHandler(std::function<void()> handler) { resolution_failure_handler_ = std::move(handler); }
  void NoteGraphicsStartupFailure();
  bool BeginResolutionProfileFrame(SettingId id, const Value& value, DisplayMode source_pixels,
                                   const GuestScreenPlan& frame, bool automatic_trial = false);
  bool MobileRenderScaleAutomatic() const {
    return mobile_render_scale_mode_ != MobileRenderScaleMode::kInactive;
  }
#if defined(RB_BLITZ_XBOX_UWP)
  int XboxModeHeight(MobileRenderScaleMode mode) const {
    return XboxRenderModeTier(xbox_render_policy_, mode);
  }
  XboxResolutionPolicy XboxVideoPolicy() const { return xbox_render_policy_; }
#endif
  void MenuFrame();
  // Restore the player's shader compilation preference after the native
  // startup and content discovery have reached the usable menu.
  void RestoreAsyncShaderCompilation();
  void Closing();

  // The store. Null only when this machine has nowhere to keep settings (no profile path and no app
  // data folder), which leaves the guest channel on its in-memory stand-in.
  Service* service() { return service_.get(); }
  const Service* service() const { return service_.get(); }
  ServiceSink* sink() { return sink_.get(); }

  bool store_available() const { return store_available_; }
  bool graphics_recovered() const { return graphics_recovered_; }
  const StorePaths& paths() const { return paths_; }
  const PathFileResult& path_file() const { return path_file_; }
  const MigrationResult& migration() const { return migration_; }
  DocumentStatus load_status() const { return load_status_; }
  const CapabilitySnapshot& capabilities() const { return capability_snapshot_; }
  const std::string& active_renderer() const { return active_renderer_; }

  // P10's seam: the effective main menu's rows, so the Hide Items list offers the menu that really
  // exists. The *caller* has the record bytes (the menu filter's read buffer); this forwards the
  // same list to the two tables that need it (the schema's choices and the service's descriptors).
  void SetMenuRows(std::vector<Choice> rows);

  // One row this boot applied at the config rank, and whether the value stood.
  struct Applied {
    SettingId id = SettingId::kUnknown;
    std::string cvar;
    std::string expected;
    bool verified = false;
  };
  const std::vector<Applied>& applied() const { return applied_; }
  const std::map<SettingId, Source>& overrides() const { return overrides_; }

  // The restart prompt's real question (owner requirement, 2026-10-13): does anything the player
  // saved still differ from what this process is running, in a way only a new process can fix?
  // Answered by value against the last acknowledged running values, so changing a value and
  // changing it back leaves Help & Options without a prompt - the sticky "a restart-scoped change
  // happened" bit alone cannot tell those apart.
  bool RestartPending() const;
  // The rows a live apply pass could not apply (`RestartSetAfterApply`): a `kHot` row with no
  // applier or a refused write. They are owed a restart while their value still differs from the
  // running one. Called by the guest channel's commit path.
  void NoteRestartRows(const std::vector<SettingId>& rows);
  uint64_t NoteCommittedRows(const std::map<SettingId, Value>& changed,
                             const HotApplyPlan& plan, uint64_t revision);
  // Menu rows and headers are acknowledged when their authored guest methods
  // finish. A saved choice alone never advances the running baseline.
  void NoteMenuReturnRows(const std::map<SettingId, Value>& changed, uint64_t revision);
  void AcknowledgeMenuRefresh(MenuRefreshSurface surface, uint64_t revision);
  // Provider variables consumed while a new song constructs its HUD are
  // acknowledged only after the authored song-entry commands return.
  void NoteNextSongRows(const std::map<SettingId, Value>& changed, uint64_t revision);
  void AcknowledgeNextSongRefresh(uint64_t revision);
  bool NextSongSettingPending(SettingId id, uint64_t revision) const;
  void AcknowledgeNextSongSetting(SettingId id, uint64_t revision);
  void NoteSongSelectionRows(const std::map<SettingId, Value>& changed, uint64_t revision);
  void AcknowledgeSongSelectionRefresh(uint64_t revision);
  void NoteControllerLayoutQueued(SettingId id, uint64_t ticket, uint64_t generation,
                                  const Value& value);
  void AcknowledgeControllerLayout(uint64_t ticket, const std::string& scheme);
  void NoteResolutionProfileQueued(SettingId id, uint64_t generation, const Value& value);
  void NoteAntiAliasingQueued(uint64_t ticket, uint64_t generation, const Value& value);
  void ObserveAntiAliasingReceipt();
  void AcknowledgeResolutionProfile(SettingId id, const Value& value, bool applied,
                                    const std::string& error = {});
  // A successful live write advances the running baseline. A failed write leaves it unchanged,
  // including when the requested value happens to equal the original boot value.
  void NoteAppliedRows(const std::map<SettingId, Value>& requested,
                       const std::vector<HotApplyOutcome>& outcomes, uint64_t generation);

  // The process-wide instance, for the hooks that need the store (the menu-rows seam). Owned by the
  // app; null before it is set.
  static SettingsBoot* Current();
  static void SetCurrent(SettingsBoot* boot);

 private:
  bool MobileRenderScaleHighRisk(SettingId id, const Value& candidate) const;
  Value BootResolutionProfile(SettingId id) const;
  // Applies one row's cvars at the config rank. `defer_unregistered` keeps the rows whose cvar does
  // not exist yet (the GPU plugin's) for AfterLoadXexImage, which is where the plugin has loaded.
  void ApplyRow(SettingId id, bool defer_unregistered);
  void ApplyCvars(const std::vector<CvarAssignment>& assignments, SettingId id,
                  bool defer_unregistered);
  // Writes one cvar and remembers it for the read-back verification. False when the registry refused
  // it (an unknown name: a plugin cvar before its plugin loaded).
  bool WriteCvar(const std::string& name, const std::string& value, SettingId id);
  // The window's own cvars (P2): `video_mode_*`, `window_*` and `window_resizable`. They are not
  // settings rows, so they are written and verified here rather than through `WriteCvar`'s
  // `applied_` list, and a cvar another source already named is left alone instead of beaten.
  bool WriteWindowCvar(const std::string& name, const std::string& value);
  // Called once, from BeforeGraphicsSetup: make the *window* and the presenter follow the effective
  // render size (src/settings/window_policy.h).
  void ApplyWindowPolicy();
  // Publishes the six RhythmVerse rows into the store's in-process settings snapshot
  // (src/store/store_settings.h). The hot applier keeps it current afterwards; this is what makes a
  // persisted value survive a restart, since the workers never read the settings store themselves.
  void SeedStoreSettings();
  // True when an explicit source (environment / command line) already owns this cvar, so the stored
  // row must not be written over it.
  bool ExplicitlyOwned(const std::string& name, SettingId id);
  // Caller holds graphics_marker_mutex_. The handler may post shutdown to the UI thread.
  bool ObserveResolutionAllocationFailure();

  StorePaths paths_;
  PathFileResult path_file_;
  MigrationResult migration_;
  DocumentStatus load_status_ = DocumentStatus::kMissing;
  bool store_available_ = false;
  std::unique_ptr<Service> service_;
  std::unique_ptr<ServiceSink> sink_;
  std::unique_ptr<ProviderSink> provider_sink_;
  GraphicsReconciler reconciler_;
  CapabilitySnapshot capability_snapshot_;
  std::vector<Applied> applied_;
  std::vector<Applied> deferred_writes_;
  RenderPathLimits render_limits_;
  GuestScreenPlan screen_plan_;
  int profile_draw_scale_ = 0;
  MobileRenderScaleMode mobile_render_scale_mode_ = MobileRenderScaleMode::kInactive;
  MobileModeCeiling mobile_mode_ceiling_;
#if defined(RB_BLITZ_XBOX_UWP)
  XboxResolutionPolicy xbox_render_policy_{720, 720};
#endif
  std::map<SettingId, Value> mobile_automatic_profiles_;
  GraphicsValues mobile_automatic_recovery_request_;
  bool probe_render_active_ = false;
  GraphicsBootState graphics_boot_;
  bool graphics_recovered_ = false;
  ResolutionProfileState resolution_profile_state_;
  std::function<bool()> resolution_failure_probe_;
  std::function<void()> resolution_failure_handler_;
  bool resolution_allocation_failed_ = false;
  SettingId resolution_active_context_ = SettingId::kUnknown;
  MobileRenderScaleMode resolution_active_mode_ = MobileRenderScaleMode::kInactive;
  std::array<int32_t, 5> resolution_active_frame_{};
  std::function<bool()> presented_probe_;
  unsigned menu_frames_ = 0;
  std::atomic<bool> menu_presented_{false};
  bool graphics_marker_attempted_ = false;
  bool restore_async_shader_compilation_ = false;
  bool display_preview_recovery_pending_ = false;
  std::mutex graphics_marker_mutex_;
  // The rows staged locally, for diagnostics.
  std::map<SettingId, Source> overrides_;
  std::map<SettingId, Value> override_values_;
  // The last acknowledged running value of every row. Initialized at boot, then advanced only
  // after an applier reports success.
  std::map<SettingId, Value> running_values_;
  ApplicationLedger application_ledger_;
  struct QueuedControllerLayout {
    uint64_t ticket;
    uint64_t generation;
    Value value;
  };
  std::map<SettingId, QueuedControllerLayout> controller_layout_queue_;
  std::map<SettingId, std::pair<uint64_t, Value>> resolution_profiles_queued_;
  uint64_t anti_aliasing_ticket_ = 0;
  unsigned application_diagnostics_logged_ = 0;
  // Rows a live apply pass could not apply this session (see `NoteRestartRows`).
  std::vector<SettingId> restart_rows_noted_;
  std::string active_renderer_;
  std::vector<std::string> diagnostics_;  // lines to write once logging exists
};

}  // namespace rb_blitz::settings::boot
