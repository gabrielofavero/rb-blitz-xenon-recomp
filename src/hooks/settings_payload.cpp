// SPDX-License-Identifier: GPL-2.0-only
#include "settings/runtime_values.h"
#include "hooks/settings_payload.h"

#include <chrono>
#include <algorithm>
#include <array>
#include <cstdlib>
#include <fstream>
#include <set>
#include <span>
#include <utility>
#include "settings/runtime_settings.h"
#include <rex/kernel/title_runtime.h>
#include <rex/logging/log_category.h>
#include <rex/filesystem/file.h>
#include <rex/path_settings.h>
#include <rex/memory/endian.h>
#include <rex/memory/mapped_ptr.h>

#include "fs/menu_archive_cache.h"
#include "fs/payload_overlay.h"
#include "assets/texture_override.h"
#include "localization/catalog.h"
#include "loading/hidden_tips.h"
#include "loading/overdrive_icon.h"
#include "hooks/menu_filter.h"
#include "hooks/settings_bridge_hooks.h"
#include "hooks/offline_powerups.h"
#include "hooks/note_precision.h"
#include "hooks/render_settings.h"
#include "hooks/dlc.h"
#include "hooks/shell_music.h"
#include "hooks/startup_splasher.h"
#include "hooks/ultimate.h"
#include "settings/boot.h"
#include "settings/bridge_sink.h"
#include "settings/menu_payload.h"
#include "settings/store.h"
#include "settings/schema.h"
#include "settings/resolution_profiles.h"
#include "settings/window_policy.h"
#include "settings/ultimate_runtime.h"
#include "settings/ultimate_hud_payload.h"
#include "settings/ultimate_scenery.h"
#include "store/store_probe.h"
#include "ui/settings_screen.h"
#include "platform/game_restart.h"
#include "platform/mobile_window_geometry.h"
#include "ui/menu_options.h"
#if defined(RB_BLITZ_ANDROID)
#include "hooks/android_menu_record_cache.h"
#endif


namespace rb_blitz::settings {
namespace {
using ultimate_adapter::ArkIndex;
using Bytes = std::vector<uint8_t>;

void ApplyLoadingTipProbe(const RecordReader& read, MenuRecords& records) {
  const char* requested = std::getenv("RBBLITZ_PROBE_LOADING_TIP");
  if (!requested || !*requested) return;
  const std::string_view id(requested);
  if (id.size() != 2 || id[0] < '0' || id[0] > '7' || id[1] < '0' ||
      id[1] > '9' || id > "70") {
    REXLOG_WARN("loading tip probe: expected a two-digit ID from 00 to 70");
    return;
  }
  const auto token = "loading_tip_" + std::string(id);
  if (loading::IsTipHidden(token)) {
    REXLOG_WARN("loading tip probe: {} is hidden", token);
    return;
  }

  constexpr char path[] = "ui/loading/gen/loading.dtb";
  Bytes source;
  std::string why;
  const auto staged = records.find(path);
  if (staged == records.end() && !read(path, &source, &why)) {
    REXLOG_WARN("loading tip probe: {}", why);
    return;
  }
  const auto& bytes = staged == records.end() ? source : staged->second;
  namespace dtb = ui::dtb;
  std::vector<dtb::Node> roots;
  dtb::RootHeader header;
  if (!dtb::Parse(bytes.data(), bytes.size(), &roots, &header, &why)) {
    REXLOG_WARN("loading tip probe: {}", why);
    return;
  }

  for (auto& panel : roots) {
    if (panel.tag != dtb::kCommand || panel.kids.size() < 4 ||
        panel.kids[0].text != "new" || panel.kids[2].text != "loading_panel") continue;
    for (auto& method : panel.kids) {
      if (method.tag != dtb::kArray || method.kids.size() != 2 ||
          method.kids[0].text != "display_loading_tip") continue;
      std::vector<dtb::Node*> selectors;
      const auto collect = [&](auto&& self, dtb::Node& node) -> void {
        if (node.tag == dtb::kCommand && node.kids.size() == 3 &&
            node.kids[0].text == "tip.lbl" && node.kids[1].text == "set_dynamic_controller_token") {
          selectors.push_back(&node.kids[2]);
          return;
        }
        for (auto& child : node.kids) self(self, child);
      };
      collect(collect, method.kids[1]);
      // Ultimate has a separate setter for its offline Unlock All chooser.
      if (selectors.empty() || selectors.size() > 2 ||
          std::ranges::any_of(selectors, [](const auto* selector) {
            return selector->tag != dtb::kVar && selector->tag != dtb::kCommand;
          })) continue;
      for (auto* selector : selectors) *selector = dtb::Node::Symbol(token);
      records.insert_or_assign(path, dtb::Compile(roots, header));
      REXLOG_INFO("loading tip probe: displaying {}", token);
      return;
    }
  }
  REXLOG_WARN("loading tip probe: the native tip setter did not match");
}

void PumpStartupWindow(const std::function<void()>& pump) {
  if (pump) pump();
}

bool Read(rex::filesystem::IFileSystem* vfs, const std::string& path,
          uint64_t offset, size_t length, Bytes* bytes, std::string* error) {
  auto opened=vfs->Open("game:\\"+path,{});
  auto fail=[&](std::string reason) {
    if(error)*error="cannot read "+path+": "+reason;
    return false;
  };
  if(!opened)return fail(opened.error().message);
  auto& file=*opened->file;
  file.Refresh();
  const auto size=file.GetInfo().size;
  if(offset>size)return fail("offset exceeds file size");
  if(length==0) {
    if(size-offset>32*1024*1024)return fail("file exceeds archive read limit");
    length=static_cast<size_t>(size-offset);
  }
  if(length>size-offset || length>32*1024*1024)return fail("record exceeds archive bounds");
  bytes->resize(length);
  if(length==0)return true;
  auto read=file.Read(*bytes,offset);
  return read && *read==length ? true : fail(read ? "short read" : read.error().message);

}

bool ReadRecord(rex::filesystem::IFileSystem* vfs, const ArkIndex& index,
                const std::string& path, Bytes* bytes, std::string* error) {
  const auto* entry = index.Find(path);
  if (!entry || entry->compressed()) {
    if (error) *error = "missing or compressed UI record: " + path;
    return false;
  }
  uint64_t offset = entry->offset;
  for (size_t i = 0; i < index.parts.size(); ++i) {
    if (offset >= index.part_sizes[i]) { offset -= index.part_sizes[i]; continue; }
    if (entry->size > index.part_sizes[i] - offset) break;
    return Read(vfs, index.parts[i], offset, entry->size, bytes, error);
  }
  if (error) *error = "UI record outside its archive: " + path;
  return false;
}

bool WriteEphemeralBytes(const std::filesystem::path& path, const Bytes& bytes,
                         const std::function<void()>& pump, std::string* error) {
  // The archive is mounted only after this stream closes and lives in a session-specific
  // cache directory. A durable, atomic replace would wait for a 50+ MB disk flush
  // before launch, although no process can use a partial archive from this boot.
  std::error_code ec;
  std::filesystem::create_directories(path.parent_path(), ec);
  if (ec) {
    if (error) *error = "cannot create generated UI archive directory: " + ec.message();
    return false;
  }
  std::ofstream stream(path, std::ios::binary | std::ios::trunc);
  if (stream) {
    constexpr size_t kWriteChunk = 256 * 1024;
    auto next_pump = std::chrono::steady_clock::now() + std::chrono::milliseconds(50);
    for (size_t offset = 0; offset < bytes.size(); offset += kWriteChunk) {
      const size_t count = std::min(kWriteChunk, bytes.size() - offset);
      stream.write(reinterpret_cast<const char*>(bytes.data() + offset),
                   static_cast<std::streamsize>(count));
      if (!stream) break;
      const auto now = std::chrono::steady_clock::now();
      if (now >= next_pump) {
        PumpStartupWindow(pump);
        next_pump = now + std::chrono::milliseconds(50);
      }
    }
    stream.close();
  }
  if (stream) return true;
  std::filesystem::remove(path, ec);
  if (error) *error = "cannot write generated UI archive " + path.string();
  return false;
}

void CollectLocale(const ui::dtb::Node& node, std::map<std::string, std::string>* labels) {
  if (node.kids.size() >= 2 && node.kids[0].tag == ui::dtb::kSymbol &&
      node.kids[1].tag == ui::dtb::kString)
    (*labels)[node.kids[0].text] = node.kids[1].text;
  for (const auto& child : node.kids) CollectLocale(child, labels);
}

}

bool InstallMenuPayload(rex::kernel::TitleRuntime* runtime, fs::MenuArchiveCache& cache,
                        bool settings_restart_boot, const std::function<void()>& pump_startup_window) {
  offline_powerups::ConfigureRoutes(false, false);
  SetDesktopOrientationRouteReady(false);
  ultimate_runtime::SetSongEntryRouteReady(false);
  ultimate_runtime::SetLoadingGameplayRouteReady(false);
  ultimate_runtime::SetGemsLoaderRouteReady(false);
  ultimate_runtime::SetGameSpeedRouteReady(false);
  ultimate_runtime::SetTrackWigglesRouteReady(false);
  ultimate_runtime::SetSceneryRouteReady(false);
  ultimate_runtime::SetSelectionRouteReady(false);
  ultimate_runtime::SetUnlockAllRouteReady(false);
  const auto started = std::chrono::steady_clock::now();
  // The boot icon shares this UI thread. Repaint between record reads and
  // checksum updates so a large generated menu cannot freeze its animation.
  auto last_paint = started;
  auto maybe_pump = [&] {
    if (!pump_startup_window) return;
    const auto now = std::chrono::steady_clock::now();
    if (now - last_paint < std::chrono::milliseconds(33)) return;
    PumpStartupWindow(pump_startup_window);
    last_paint = std::chrono::steady_clock::now();
  };
  auto* vfs = &runtime->GetFileSystem();
  ArkIndex main, patch;
  Bytes bytes;
  std::string error;
  auto fail = [&] {
    REXLOG_ERROR("settings_menu: installation refused: {}", error);
    return false;
  };
  if (!Read(vfs, "gen/main_xbox.hdr", 0, 0, &bytes, &error) ||
      !ultimate_adapter::ReadArkIndex(bytes.data(), bytes.size(), &main, &error)) return fail();
  if (vfs->Stat("game:\\gen\\patch_xbox.hdr")) {
    if (!Read(vfs, "gen/patch_xbox.hdr", 0, 0, &bytes, &error) ||
        !ultimate_adapter::ReadArkIndex(bytes.data(), bytes.size(), &patch, &error)) return fail();
  }
  MenuRecords originals;
  auto read_into = [&](MenuRecords& source, const std::string& path, Bytes* out, std::string* why) {
    auto found = source.find(path);
    if (found != source.end()) { *out = found->second; maybe_pump(); return true; }
    if (!ReadRecord(vfs, patch.Find(path) ? patch : main, path, out, why)) return false;
    source[path] = *out;
    maybe_pump();
    return true;
  };
  const RecordReader read = [&](const std::string& path, Bytes* out, std::string* why) {
    return read_into(originals, path, out, why);
  };
  std::set<std::string> locale_set;
  for (const auto* index : {&main, &patch}) {
    for (const auto& entry : index->entries) {
      if (entry.path.starts_with("ui/locale/") && entry.path.ends_with("/gen/locale_keep.dtb"))
        locale_set.insert(entry.path);
    }
  }
  if (locale_set.empty()) { error = "no installed UI locale"; return fail(); }
  std::map<std::string, std::string> menu_labels;
  const std::string active_locale(localization::ActiveLocale());
  auto locale = locale_set.find("ui/locale/" + active_locale + "/gen/locale_keep.dtb");
  if (locale == locale_set.end()) locale = locale_set.find("ui/locale/eng/gen/locale_keep.dtb");
  if (locale == locale_set.end()) locale = locale_set.begin();
  if (read(*locale, &bytes, &error)) {
    std::vector<ui::dtb::Node> roots;
    ui::dtb::RootHeader header;
    if (ui::dtb::Parse(bytes.data(), bytes.size(), &roots, &header, &error))
      for (const auto& root : roots) CollectLocale(root, &menu_labels);
  }
  // The refresh entry has a switch of its own (owner request, 2026-10-15): with it off, the row
  // is hidden by menu_filter, so the locale does not repaint it either - the label and the row it
  // belongs to are decided by the same answer.
  const bool refresh_row_on =
      rb_blitz::settings::InspectRuntimeSetting("enhancements_refresh_music_library").active_value == "true";
  menu_labels["splash_dlc"] = localization::Text("recomp.library.refresh_songs");
  if (ultimate::Provider().Active()) {
    menu_labels[menu_options::kModSettingsKey] = localization::Text(
        title::enhancements_rename_mod_settings.Get() ? "ultimate.settings.ultimate"
                                                       : "ultimate.settings.mod");
  }
  // The restored Download Content row (owner request, 2026-10-20). Its visibility setting is a
  // normal row (`interface.hide_download_content`, true means hidden), and the row that backs it is
  // offered because Refresh Songs now owns the retail `splash_dlc` row.
  bool hide_download_content = true;
  if (auto* boot = boot::SettingsBoot::Current(); boot && boot->service()) {
    hide_download_content =
        boot->service()->EffectiveValue(SettingId::kHideDownloadContent).boolean;
  }
  const bool download_content_row = !hide_download_content;

  // The menu-music state, settled before anything that lists the menu's rows (owner feature,
  // 2026-10-14). `shell_music::Configure` has already run - it is called earlier in
  // OnPostLoadXexImage - so these three answers are final for this boot:
  //   * the setting itself ("DLC Menu Songs"), which decides whether a pool was built at all;
  //   * whether that pool really holds a song (the state the settings screen reports as
  //     unavailable, and the reason the new menu entry is absent when it is false);
  //   * the pool's song keys, which the menu record bakes as the probes that name the song playing.
  const bool menu_music_on = rb_blitz::shell_music::MenuMusicEnabled();
  const bool menu_music_pool = rb_blitz::shell_music::HasPool();
  const std::vector<std::string> menu_music_songs = rb_blitz::shell_music::PoolSongNames();
  // Whether the boot found any DLC at all. This is the "no DLC during loading" answer the owner
  // asked for on 2026-10-20: the Play Current Song row is hidden (not disabled) when it is false,
  // because there is nothing the row could start - and the main-menu entry is absent for the same
  // reason (`menu_music_pool` is false without packages).
  const bool has_dlc_library = !rb_blitz::dlc::LibraryPackagePaths().empty();
  bool play_current_setting = true;
  if (auto* boot = boot::SettingsBoot::Current(); boot && boot->service()) {
    play_current_setting =
        boot->service()->EffectiveValue(SettingId::kPlayCurrentSong).boolean;
  }
  const bool play_current_row = play_current_setting && menu_music_pool;
  REXLOG_INFO("settings_menu: \"DLC Menu Songs\" is {}; {} menu-music song(s); the Play Current "
              "Song entry is {}",
              menu_music_on ? "on" : "off", menu_music_songs.size(),
              !has_dlc_library
                  ? "hidden (no DLC is loaded)"
                  : (play_current_row
                         ? "built as the menu's second row"
                         : (play_current_setting ? "not built (no DLC song is playing)"
                                                 : "off (its setting is off)")));
  REXLOG_INFO("settings_menu: the restored Download Content row is {} (download_content_row={}, "
              "visibility={})",
              download_content_row ? "built after splash_dlc"
                                   : "not built (its visibility row says hidden)",
              download_content_row ? "true" : "false",
              hide_download_content ? "hidden" : "visible");

  if (read("ui/splash/gen/splash.dtb", &bytes, &error)) {
    const auto inventory = menu_options::MenuInventory(bytes.data(), bytes.size());
    if (auto* boot = boot::SettingsBoot::Current(); inventory.parsed && boot) {
      std::vector<Choice> rows;
      for (const auto& row : inventory.rows) {
        rows.push_back({row.token, menu_labels.contains(row.token) ? menu_labels.at(row.token) : row.token});
        // The row this payload adds is not in the installed menu, so the inventory cannot carry it:
        // it is inserted here, right after PLAY, both so the Hide Items mirror lists it where the
        // menu draws it and so the hide selection's own choices agree with the menu it mirrors.
        if (play_current_row && row.token == "splash_start") {
          rows.push_back({ui::screen::kPlayCurrentRow,
                          std::string(localization::Text("recomp.menu.play_current_song"))});
        }
      }
      boot->SetMenuRows(std::move(rows));
    }
  }
  constexpr char kScoring[] = "config/gen/scoring.dtb";
  Bytes scoring;
  if (auto* boot = boot::SettingsBoot::Current(); boot && boot->service()) {
    ui::screen::MenuConfiguration configuration;
    configuration.offline_powerups_eligible = boot->capabilities().offline_powerups_eligible;
    const std::string precision = boot->service()->EffectiveValue(SettingId::kNotePrecision).text;
    Bytes original_scoring;
    std::string scoring_reason;
    const bool has_scoring = read(kScoring, &original_scoring, &scoring_reason);
    if (has_scoring && note_precision::Configure(original_scoring, precision, &scoring_reason)) {
      REXLOG_INFO("settings_menu: note precision applies at song construction");
    } else if (has_scoring &&
               PatchNotePrecision(original_scoring, precision, &scoring, &scoring_reason)) {
      if (scoring == original_scoring) scoring.clear();
      REXLOG_INFO("settings_menu: note precision at boot {}", precision);
    } else {
      configuration.hidden.insert("gameplay.note_precision");
      REXLOG_WARN("settings_menu: note precision unavailable: {}", scoring_reason);
    }
#if defined(RB_BLITZ_IOS) || defined(RB_BLITZ_ANDROID) || defined(RB_BLITZ_XBOX_UWP)
    configuration.manual_restart = true;
#endif
    configuration.mobile_video_modes =
        schema::UsesAdaptiveVideoModes(schema::CurrentReleaseSettings().platform);
#if defined(RB_BLITZ_XBOX_UWP)
    configuration.video_vsync = true;
#endif
#if defined(RB_BLITZ_IOS) || defined(RB_BLITZ_ANDROID)
    configuration.native_results_screenshots = true;
#endif
    configuration.mobile_window_orientation = schema::CurrentReleaseUsesMobileWindowOrientation();
    const auto release = schema::CurrentReleaseSettings();
    configuration.desktop_dynamic_resolution = !schema::UsesDeviceRenderScale(release);
    configuration.desktop_window_orientation = !configuration.mobile_window_orientation &&
        !schema::IsMobile(release.platform) && release.platform != schema::HostPlatform::kXbox;
    const auto native_basis = boot->service()->ResolutionProfileDisplay(false);
    const auto forced_basis = boot->service()->ResolutionProfileDisplay(true);
    if (!schema::UsesDeviceRenderScale(release) &&
        (native_basis.width != forced_basis.width || native_basis.height != forced_basis.height)) {
      for (const bool force : {false, true}) {
        for (const auto& choice : ProfileResolutionChoices(boot->service()->ResolutionProfileDisplay(force)))
          configuration.desktop_resolution_choices[force].emplace_back(choice.token, choice.label);
      }
    }
    configuration.controller_layout_enabled =
        rb_blitz::settings::InspectRuntimeSetting("enhancements_icon_schemes").active_value == "true";
    const auto& provider = ultimate::Provider();
    for (const auto& descriptor : boot->service()->descriptors()) {
      const std::string token = std::string(CategoryToken(descriptor.category)) + "." +
                                std::string(SettingIdToken(descriptor.id));
      if (descriptor.availability == Availability::kHidden)
        configuration.hidden.insert(token);
      if (!descriptor.choices.empty() &&
          !(configuration.mobile_video_modes && descriptor.id == SettingId::kFpsCounter)) {
        for (const auto& choice : descriptor.choices)
          configuration.choices[token].emplace_back(choice.token, choice.label);
      }
      if (boot->service()->IsOverridden(descriptor.id))
        configuration.disabled[token] = "External";
    }
#if defined(RB_BLITZ_XBOX_UWP)
    auto& resolutions = configuration.choices["graphics.mobile_render_scale_mode"];
    resolutions.clear();
    const auto selected = ParseMobileRenderScaleMode(
        boot->service()->EffectiveValue(SettingId::kMobileRenderScaleMode).text);
    for (const auto& choice : XboxResolutionChoices(boot->XboxVideoPolicy(), selected)) {
      resolutions.emplace_back(choice.token, choice.label);
      configuration.fixed_video_heights[choice.token] =
          boot->XboxModeHeight(ParseMobileRenderScaleMode(choice.token));
    }
#endif
    const auto renderer = boot->service()->EffectiveValue(SettingId::kRenderer).text;
    for (const auto& [key, tokens] : std::map<std::string, std::vector<std::string>>{
        {"graphics.anti_aliasing", AntiAliasingTokens(boot->capabilities(), renderer)},
        {"graphics.filtering", FilteringTokens(boot->capabilities(), renderer)}}) {
      auto& choices = configuration.choices[key];
      const auto* descriptor = boot->service()->DescriptorFor(schema::IdForToken(key));
      choices.clear();
      for (const auto& token : tokens)
        choices.emplace_back(token, schema::LabelForToken(*descriptor, token));
    }
    // Auto uses the current desktop on each boot; only the fixed 16:9 presets are listed.
    {
      const auto& supported = boot->capabilities().supported_resolutions;
      if (!supported.empty()) {
        auto& choices = configuration.choices["graphics.resolution"];
        choices.clear();
        choices.emplace_back("auto", "Auto");
        std::string listed;
        for (const auto& size : supported) {
          if (!IsResolutionPreset(size)) continue;
          const std::string token = DisplayModeToken(size);
          choices.emplace_back(token, token);
          listed += (listed.empty() ? "" : ", ") + token;
        }
        REXLOG_INFO("settings_menu: Resolution offers {} size(s): {}", choices.size(), listed);
      }
    }
    // The renderer row is the one choice a player can be misled by: what it offers is decided by the
    // build's backends (RBBLITZ_BACKENDS) plus the machine's Vulkan loader, so a single-choice row is
    // either a one-backend build or a machine with no loader - both worth saying out loud, in the
    // same words Controller Settings prints for the payload (`payload renderer backends:`).
    if (const auto renderers = configuration.choices.find("graphics.renderer");
        renderers != configuration.choices.end() && !renderers->second.empty()) {
      std::string listed;
      for (const auto& choice : renderers->second) {
        listed += (listed.empty() ? "" : ", ") + choice.second;
      }
      // A one-entry list also means the in-game row is not drawn at all (owner decision,
      // 2026-10-14, src/ui/settings_screen.cpp), so say so here - the log is the only place that
      // still names the backend when the row is gone.
      REXLOG_INFO("settings_menu: Renderer offers {}: {}{}", renderers->second.size(), listed,
                  renderers->second.size() < 2
                      ? " (the row is hidden: one backend is not a choice)"
                      : "");
    }
    for (const auto& binding : ultimate_adapter::RowBindings()) {
      const auto found = provider.choices.find(std::string(binding.variable));
      if (found != provider.choices.end()) {
        auto& choices = configuration.choices[std::string(binding.token)];
        choices.clear();
        for (const auto& token : found->second) choices.emplace_back(token, token);
      }
    }
    // The demo (trial) target is offered by name: the recorded trial-boot fault is a separate
    // matter and no longer a reason to omit the choice (owner decision, 2026-10-13). Trial still
    // routes through the same translation as always - `--license_mask=0` and no Ultimate mode.
    // The page title already says TARGET, so the options do not repeat the game's name (owner
    // request, 2026-10-19): \"Ultimate\" and \"Demo\" are the labels, and the base target keeps the
    // one full name the page needs.
    configuration.choices["general.target"] = {{"common", "Rock Band Blitz"}};
    if (provider.payload_present)
      configuration.choices["general.target"].emplace_back("ultimate", "Ultimate");
    configuration.choices["general.target"].emplace_back(
        "demo", std::string(localization::Text("recomp.menu.demo")));
    if (provider.Active() && boot->service()->store().document().values.contains(SettingId::kUnlockAll))
      configuration.boot_booleans["unlockall"] = boot->service()->EffectiveValue(SettingId::kUnlockAll).boolean;
    configuration.trial_mode = boot->service()->EffectiveValue(SettingId::kTarget).text == "demo";
    if (boot->sink()) {
      const auto& hidden = menu_filter::HiddenRows();
      const bool refresh_visible = refresh_row_on &&
          std::find(hidden.begin(), hidden.end(), "splash_dlc") == hidden.end();
      boot->sink()->SeedMenuVisibility(hidden, refresh_visible);
    }
    configuration.background_music_navigation =
        boot->service()->EffectiveValue(SettingId::kBackgroundMusicNavigation).boolean;
    REXLOG_INFO("settings_menu: Menu Music Navigation {}; Background Music Play row/page always present "
                "(P2 action bindings; Next/Previous and native pause/resume connected)",
                configuration.background_music_navigation ? "on" : "off");
    configuration.play_current_song = play_current_row;
    configuration.rhythmverse_row = true;
    configuration.rhythmverse_hidden_at_boot =
        !boot->service()->EffectiveValue(SettingId::kRhythmVerse).boolean;
    configuration.show_messages =
        boot->service()->EffectiveValue(SettingId::kShowMessages).boolean;
    configuration.show_recommendations =
        boot->service()->EffectiveValue(SettingId::kShowRecommendations).boolean;
    menu_filter::SetRuntimeCurrencyVisibility(
        boot->service()->EffectiveValue(SettingId::kShowCurrency).boolean);
    // P2's data-layer spike (RhythmVerse plan Â§5/P2): empty is the ordinary boot.
    configuration.store_local_server_root = std::string(store::LocalServerRoot());
    if (!configuration.store_local_server_root.empty()) {
      REXLOG_INFO("settings_menu: the P2 store probe points netcache at the local server '{}'",
                  configuration.store_local_server_root);
    }
    configuration.menu_music_songs = menu_music_songs;
    // Every boot carries the complete main-menu inventory and the runtime header
    // routes. Settings commits publish visibility; the guest applies that snapshot
    // at its existing menu-entry boundary.
    configuration.menu_refresh_trial = true;
    configuration.four_by_three = uint64_t(BootRenderWidth()) * 3 ==
                                  uint64_t(BootRenderHeight()) * 4;
    const auto geometry = platform::CurrentMobileWindowGeometry();
    if (configuration.mobile_window_orientation && geometry.active) {
      const auto [short_side, long_side] = std::minmax(geometry.drawable_width, geometry.drawable_height);
      configuration.portrait_aspect = float(short_side) / long_side;
    } else if (configuration.desktop_window_orientation) {
      if (geometry.active) {
        const auto [short_side, long_side] = std::minmax(geometry.drawable_width, geometry.drawable_height);
        if (long_side > 0) configuration.portrait_aspect = float(short_side) / long_side;
      } else {
        const auto portrait = PortraitCropSize(boot->service()->ResolutionProfileDisplay());
        if (portrait.height > 0) configuration.portrait_aspect = float(portrait.width) / portrait.height;
      }
    } else if (InterfacePortraitEnabled() && BootPortraitHeight())
      configuration.portrait_aspect = float(BootPortraitWidth()) / BootPortraitHeight();
    else if (GameplayPortraitEnabled() && GameplayPortraitHeight())
      configuration.portrait_aspect = float(GameplayPortraitWidth()) / GameplayPortraitHeight();
    configuration.download_content_row = download_content_row;
    // Shortcut settings have a fixed inventory; these boot values control the actual menu rows.
    configuration.refresh_row_on = refresh_row_on;
    configuration.has_dlc_library = has_dlc_library;
    for (const auto& row : schema::MenuRows()) {
      configuration.menu_rows.emplace_back(row.token, row.label);
    }
    menu_filter::RuntimeVisibility visibility;
    visibility.revision = boot->service()->revision();
    visibility.hidden_rows = menu_filter::HiddenRows();
    visibility.exit_game = !boot->service()->EffectiveValue(SettingId::kHideExitGame).boolean;
    visibility.refresh_songs = refresh_row_on;
    visibility.play_current_song = play_current_setting;
    visibility.download_content = download_content_row;
    visibility.messages = configuration.show_messages;
    visibility.recommendations = configuration.show_recommendations;
    menu_filter::ReadPauseMenuVisibility(visibility, *boot->service());
    menu_filter::PublishRuntimeVisibility(std::move(visibility));
    ui::screen::ConfigureMenu(std::move(configuration));
  }
  MenuRecords records;
  MenuRefreshRoutes refresh_routes;
  std::vector<std::string> build_notes;
  // A settings restart is a one-shot short boot regardless of the saved
  // startup preference. The handoff already auto-starts the local user and
  // skips offline prompts; use the same reason for the logo and first screen.
  const bool skip_startup_logos = settings_restart_boot ||
      rb_blitz::settings::InspectRuntimeSetting("startup_mode").active_value == "fast";
  const std::vector<std::string> locales(locale_set.begin(), locale_set.end());
  const bool merge_provider = ultimate::Provider().Active();
  const bool portrait_interface = InterfacePortraitEnabled();
  const bool skip_offline_prompts = menu_filter::SkipOfflinePromptsEnabled();
  const bool portrait_gameplay = GameplayPortraitEnabled();
  const bool rename_ultimate_settings = title::enhancements_rename_mod_settings.Get();
  auto build_records = [&](const RecordReader& source) {
    const bool desktop_layout = ui::screen::CurrentMenuConfiguration().desktop_window_orientation;
    return BuildMenuRecords(source, locales, &records, &error, merge_provider, refresh_row_on,
                            &build_notes, menu_filter::HiddenRows(), skip_startup_logos,
                            &refresh_routes, maybe_pump, portrait_interface && !desktop_layout,
                            skip_offline_prompts, portrait_gameplay && !desktop_layout,
                            rename_ultimate_settings);
  };
#if defined(RB_BLITZ_ANDROID)
  const auto menu_cache_root = REX_PATHS().cache_root.Get();
  const auto menu_cache_path = menu_cache_root / "settings-menu" / "android-records.bin";
  const auto menu_cache_key = android_menu_cache::Key(
      locales, merge_provider, refresh_row_on, menu_filter::HiddenRows(), skip_startup_logos,
      portrait_interface, skip_offline_prompts, portrait_gameplay, rename_ultimate_settings);
  auto load_cache = [&] {
    MenuRecords verified_sources;
    const RecordReader verify = [&](const std::string& path, Bytes* out, std::string* why) {
      return read_into(originals.contains(path) ? originals : verified_sources, path, out, why);
    };
    if (!android_menu_cache::Load(menu_cache_path, menu_cache_key, verify, &records,
                                  &refresh_routes, &build_notes)) return false;
    // The checksum database must only see originals used by the current recipe.
    originals.merge(verified_sources);
    return true;
  };
  if (menu_cache_key.empty() || menu_cache_root.empty()) {
    if (!build_records(read)) return fail();
  } else if (load_cache()) {
    REXLOG_INFO("settings_menu: reused {} generated Android records", records.size());
  } else {
    android_menu_cache::Dependencies dependencies;
    const RecordReader track_inputs = [&](const std::string& path, Bytes* out, std::string* why) {
      const bool found = read(path, out, why);
      if (!dependencies.contains(path)) {
        dependencies.emplace(path, found ? android_menu_cache::Digest(*out) : std::string{});
      }
      return found;
    };
    if (!build_records(track_inputs)) return fail();
    std::string cache_error;
    if (!android_menu_cache::Save(menu_cache_path, menu_cache_key, dependencies, records,
                                  refresh_routes, build_notes, &cache_error) && !cache_error.empty()) {
      REXLOG_WARN("settings_menu: could not cache generated records: {}", cache_error);
    }
  }
#else
  if (!build_records(read)) {
    auto configuration = ui::screen::CurrentMenuConfiguration();
    if (!configuration.desktop_window_orientation) return fail();
    REXLOG_WARN("settings_menu: could not install live desktop orientation: {}", error);
    configuration.desktop_window_orientation = false;
    ui::screen::ConfigureMenu(std::move(configuration));
    records.clear();
    build_notes.clear();
    error.clear();
    if (!build_records(read)) return fail();
  }
#endif
  ApplyLoadingTipProbe(read, records);
  if (ui::screen::CurrentMenuConfiguration().controller_layout_enabled && assets::InputIconsAvailable()) {
    for (size_t i = 0; i < loading::kOverdriveIcons.size(); ++i) {
      const auto path = "ui/powerup_select/img/gen/" +
          std::string(loading::kOverdriveIcons[i].powerup) + "_keep.bmp_xbox";
      Bytes icon;
      std::string why;
      if (!read(path, &icon, &why) || !assets::PublishLoadingOverdriveIcon(i, icon))
        REXLOG_WARN("loading tips: Overdrive artwork unavailable in {}", path);
    }
  }
  if (!scoring.empty()) records[kScoring] = std::move(scoring);
  const auto* active_boot = boot::SettingsBoot::Current();
  const bool offline_powerups_eligible = active_boot && active_boot->capabilities().offline_powerups_eligible;
  const bool offline_powerups_requested = offline_powerups_eligible && title::enhancements_unlock_powerups.Get();
  std::string offline_powerup_reason;
  const bool offline_powerup_routes = InstallOfflinePowerupRoutes(
      read, offline_powerups_eligible, &records, &offline_powerup_reason);
  if (offline_powerups_eligible && !offline_powerup_routes)
    REXLOG_WARN("offline_powerups: retail routes declined: {}", offline_powerup_reason);
  if (offline_powerups_eligible && !offline_powerups_requested)
    REXLOG_INFO("offline_powerups: disabled by boot preference");
  PumpStartupWindow(pump_startup_window);
  bool song_entry_patched = false;
  bool loading_gameplay_patched = false;
  bool gems_loader_patched = false;
  bool game_speed_patched = false;
  bool track_wiggles_patched = false;
  bool scenery_patched = false;
  bool song_selection_patched = false;
  bool live_hud_patched = false;
  bool unlock_all_patched = false;
  if (ultimate::Provider().Active()) {
    constexpr char kSplash[] = "ui/splash/gen/splash.dtb";
    constexpr char kSongEntry[] = "ulti/gen/ulti_game_enter.dtb";
    Bytes original;
    std::string reason;
    if (auto splash = records.find(kSplash); splash != records.end()) {
      Bytes patched;
      if (ultimate_runtime::PatchUnlockAllRecord(splash->second, &patched, &reason)) {
        splash->second = std::move(patched);
        unlock_all_patched = true;
      }
    }
    if (!unlock_all_patched)
      REXLOG_WARN("settings_menu: Ultimate Unlock All live route unavailable: {}", reason);
    if (read(kSongEntry, &original, &reason)) {
      Bytes patched;
      if (ultimate_runtime::PatchSongEntryRecord(original, &patched, &reason)) {
        records[kSongEntry] = std::move(patched);
        song_entry_patched = true;
      }
    }
    if (!song_entry_patched)
      REXLOG_WARN("settings_menu: Ultimate song-entry refresh unavailable: {}", reason);
    const auto patch_gameplay_record = [&](const char* path, auto patch) {
      Bytes source, patched;
      std::string why;
      const auto staged = records.find(path);
      if ((staged != records.end() || read(path, &source, &why)) &&
          patch(staged != records.end() ? staged->second : source, &patched, &why)) {
        records.insert_or_assign(path, std::move(patched));
        return true;
      }
      REXLOG_WARN("settings_menu: Ultimate gameplay refresh unavailable at '{}': {}", path, why);
      return false;
    };
    if (song_entry_patched) {
      loading_gameplay_patched = patch_gameplay_record(
          "ui/loading/gen/loading.dtb", ultimate_runtime::PatchLoadingGameplayRecord);
      if (loading_gameplay_patched) {
        gems_loader_patched = patch_gameplay_record(
            "ulti/gen/ulti_funcs.dtb", ultimate_runtime::PatchGemsLoaderRecord);
        game_speed_patched = patch_gameplay_record(
            "ulti/gen/beatmatcher_callbacks.dtb", ultimate_runtime::PatchBeatmatcherRecord);
      }
    }
    track_wiggles_patched = patch_gameplay_record(
        "config/gen/track.dtb", ultimate_runtime::PatchTrackWigglesRecord);
    Bytes plot_info;
    if (read("config/gen/plot_info.dtb", &plot_info, &reason) &&
        ultimate_runtime::HasScenerySelectors(plot_info, &reason)) {
      scenery_patched = patch_gameplay_record(
          "ui/loading/gen/loading.dtb", ultimate_runtime::PatchLoadingSceneryRecord);
    } else {
      REXLOG_WARN("settings_menu: Ultimate scenery selectors unavailable: {}", reason);
    }
    constexpr char kSongSelection[] = "ui/song_select/gen/song_select.dtb";
    if (const auto found = records.find(kSongSelection); found != records.end()) {
      Bytes patched;
      if (ultimate_runtime::PatchSongSelectionRecord(found->second, &patched, &reason)) {
        found->second = std::move(patched);
        song_selection_patched = true;
      }
    }
    if (!song_selection_patched)
      REXLOG_WARN("settings_menu: Ultimate Personal Best selection refresh unavailable: {}", reason);
    if (song_entry_patched && song_selection_patched) {
      live_hud_patched = ultimate_runtime::InstallLiveHud(read, records, &reason);
      if (!live_hud_patched)
        REXLOG_WARN("settings_menu: Ultimate live HUD refresh unavailable: {}", reason);
    }
  }
  if (skip_startup_logos) REXLOG_INFO("startup: native logo playlist skipped for this boot ({})",
                                      settings_restart_boot ? "settings restart" : "fast preference");
  // What the boot asked for and the authoring side refused. Not fatal - the menu it produced is
  // still a menu - but each line is a difference between the configuration and what the guest
  // sees, so it is said rather than inferred from a later screenshot.
  for (const std::string& line : build_notes) {
    REXLOG_WARN("settings_menu: {}", line);
  }
  const bool recomp_credits =
      records.contains("ulti/gen/credits.dtb") ||
      records.contains("ui/locale/gen/locale_credits_keep.dtb");
  REXLOG_INFO("settings_menu: recompilation credits {}",
              recomp_credits ? "added to the credits DTA the title loads"
                             : "not added (the credits DTA was not recognised)");
  for (const auto& locale : locale_set) {
    std::vector<ui::dtb::Node> roots;
    ui::dtb::RootHeader header;
    const auto& bytes = records.at(locale);
    std::map<std::string, std::string> labels;
    if (ui::dtb::Parse(bytes.data(), bytes.size(), &roots, &header, &error)) {
      for (const auto& node : roots) CollectLocale(node, &labels);
      const auto at = labels.find(menu_options::kEnumeratingContentKey);
      REXLOG_INFO("settings_menu: discovery locale '{}' key='{}' value='{}'",
                  locale, menu_options::kEnumeratingContentKey,
                  at == labels.end() ? "(missing)" : at->second);
    }
  }
  const auto records_ready = std::chrono::steady_clock::now();
  Bytes part;
  std::string part_path;
  // The mounted part's own bytes, so the extended archive can stay a *one-part* archive: the title
  // only ever reads single-part archives, and a second part is what hung the Ultimate boot.
  Bytes mounted_part;
  if (!patch.parts.empty() && patch.parts.size() == patch.part_sizes.size()) {
    for (const std::string& name : patch.parts) {
      Bytes one;
      if (!Read(vfs, name, 0, 0, &one, &error)) return fail();
      mounted_part.insert(mounted_part.end(), one.begin(), one.end());
    }
  }
  const Bytes header = ExtendMenuArchive(patch, records, mounted_part, &part_path, &part);
  const auto archive_ready = std::chrono::steady_clock::now();
  PumpStartupWindow(pump_startup_window);
  // Only generated records live in the cache root, and when a payload is installed the part also
  // carries a byte-for-byte copy of the mounted part those records were appended to. Installed game
  // and provider files on disk stay read-only either way: nothing here is ever written back.
  if (!cache.Prepare(REX_PATHS().cache_root.Get(), platform::ThisProcessId(), &error)) return fail();
  const auto& root = cache.directory();
  if (!WriteEphemeralBytes(root / part_path, part, pump_startup_window, &error) ||
      !WriteEphemeralBytes(root / "gen/patch_xbox.hdr", header, pump_startup_window,
                           &error)) return fail();
  const auto archive_written = std::chrono::steady_clock::now();
  PumpStartupWindow(pump_startup_window);
  constexpr std::string_view mount = "\\Device\\BlitzSettingsMenu";
  if(!fs::MountPayloadOverlay(*vfs,mount,root,"game:",{}, {}, {}, &error))return fail();
  std::array<bool, localization::kLocales.size()> installed_locales{};
  for (size_t i = 0; i < installed_locales.size(); ++i) {
    installed_locales[i] = records.contains(
        "ui/locale/" + std::string(localization::kLocales[i]) + "/gen/locale_keep.dtb");
  }
  bridge::SetInstalledLocales(installed_locales);
  // In the generated Ultimate playlist the logo with the replacement artwork
  // is the final entry. Publish that contract only after mounting the records.
  hooks::startup_splasher::ultimate_logo_playlist_installed =
      records.contains("ui/startup/gen/esrb.milo_xbox");
  ultimate::EnableSettingsArchive(runtime);
  SetDesktopOrientationRouteReady(ui::screen::CurrentMenuConfiguration().desktop_window_orientation);
  offline_powerups::ConfigureRoutes(offline_powerup_routes, offline_powerups_requested);
  if (offline_powerup_routes) REXLOG_INFO("offline_powerups: retail routes ready for offline play");
  ultimate_runtime::SetSongEntryRouteReady(song_entry_patched);
  ultimate_runtime::SetLoadingGameplayRouteReady(loading_gameplay_patched);
  ultimate_runtime::SetGemsLoaderRouteReady(gems_loader_patched);
  ultimate_runtime::SetGameSpeedRouteReady(game_speed_patched);
  ultimate_runtime::SetTrackWigglesRouteReady(track_wiggles_patched);
  ultimate_runtime::SetSceneryRouteReady(scenery_patched);
  ultimate_runtime::SetSelectionRouteReady(song_selection_patched);
  ultimate_runtime::SetHudRouteReady(live_hud_patched);
  ultimate_runtime::SetUnlockAllRouteReady(unlock_all_patched);
  if (song_entry_patched)
    REXLOG_INFO("settings_menu: Ultimate song-entry refresh installed in the mounted archive");
  if (live_hud_patched)
    REXLOG_INFO("settings_menu: Ultimate live HUD refresh installed in the mounted archive");
  menu_filter::SetRuntimeMenuRefreshReady(refresh_routes.ready(), true);
  if (!refresh_routes.ready())
    REXLOG_WARN("settings_menu: menu-return refresh unavailable (rows={}, headers={}); "
                "affected settings retain their restart requirement",
                refresh_routes.rows, refresh_routes.headers);
#if defined(RB_BLITZ_ANDROID)
  std::vector<menu_filter::ChecksumRetarget> checksums;
  checksums.reserve(records.size());
#endif
  for (const auto& [path, replacement] : records) {
    const auto original = originals.find(path);
    if (original == originals.end()) continue;
#if defined(RB_BLITZ_ANDROID)
    auto& change = checksums.emplace_back();
    menu_options::Sha1Digest(original->second.data(), original->second.size(), change.before.data());
    menu_options::Sha1Digest(replacement.data(), replacement.size(), change.after.data());
#else
    uint8_t before[20], after[20];
    menu_options::Sha1Digest(original->second.data(), original->second.size(), before);
    menu_options::Sha1Digest(replacement.data(), replacement.size(), after);
    menu_filter::RetargetRecord(runtime->GetMembase().GetBase(), before, after, maybe_pump);
#endif
    maybe_pump();
  }
#if defined(RB_BLITZ_ANDROID)
  menu_filter::RetargetRecords(runtime->GetMembase().GetBase(), checksums, maybe_pump);
#endif
  REXLOG_INFO("settings_menu: mounted {} generated records over {} provider records in {} ms "
              "(build={} ms, assemble={} ms, write={} ms)",
              records.size(), patch.entries.size(),
              std::chrono::duration_cast<std::chrono::milliseconds>(
                  std::chrono::steady_clock::now() - started).count(),
              std::chrono::duration_cast<std::chrono::milliseconds>(records_ready - started).count(),
              std::chrono::duration_cast<std::chrono::milliseconds>(archive_ready - records_ready).count(),
              std::chrono::duration_cast<std::chrono::milliseconds>(archive_written - archive_ready).count());
  return true;
}
}
