// SPDX-License-Identifier: GPL-2.0-only
// rb_blitz - ReXGlue Recompiled Project
//
// The P3 schema table (src/settings/schema.h). Every row the parent plan §3 names that P3
// can describe without a capability probe is listed here, in presentation order, with its
// storage location and its submenu group. Rows whose choices come from a capability record
// carry a `choices_source` and leave `Descriptor::choices` empty until BuildDescriptors
// fills it from a snapshot.
//
// Provider rows (Ultimate) are described too, because the migration and the service must
// know they exist; their choices are the provider's own inventory (P6), so the static table
// leaves them empty with `choices_source = "provider"`.

#include "settings/schema.h"
#include "settings/capabilities.h"
#include "settings/resolution_profiles.h"

#include <cstdio>
#include <cstdlib>
#include <string>
#include <utility>
#include <tuple>

namespace rb_blitz::settings::schema {

namespace {

Value BoolValue(bool value) {
  Value out;
  out.kind = ValueKind::kBool;
  out.boolean = value;
  return out;
}

Value IntValue(int32_t value) {
  Value out;
  out.kind = ValueKind::kInt;
  out.integer = value;
  return out;
}

Value EnumValue(std::string token) {
  Value out;
  out.kind = ValueKind::kEnum;
  out.text = std::move(token);
  return out;
}

Value ResolutionValue(int32_t width, int32_t height) {
  Value out;
  out.kind = ValueKind::kResolution;
  out.width = width;
  out.height = height;
  return out;
}

// The "never chosen" value: §7.3's absent hidden-row selection. A list row whose persisted
// value is kNone means the user has never picked, which is what lets the default offline
// trio apply without an explicit empty selection hiding nothing.
Value NoneValue() { return Value{}; }

std::vector<Choice> Choices(std::initializer_list<std::pair<const char*, const char*>> pairs) {
  std::vector<Choice> out;
  out.reserve(pairs.size());
  for (const auto& pair : pairs) {
    out.push_back(Choice{pair.first, pair.second});
  }
  return out;
}

Descriptor Make(SettingId id, Category category, Provider provider, WidgetKind widget,
                ValueKind kind, Value default_value, std::string choices_source = {}) {
  Descriptor descriptor;
  descriptor.id = id;
  descriptor.category = category;
  descriptor.provider = provider;
  descriptor.widget = widget;
  descriptor.value_kind = kind;
  descriptor.compiled_default = std::move(default_value);
  descriptor.choices_source = std::move(choices_source);
  descriptor.label_key = "settings." + std::string(SettingIdToken(id));
  descriptor.help_key = descriptor.label_key + ".help";
  return descriptor;
}

SchemaRow Row(Descriptor descriptor, StorageKey storage, std::string group, std::string label,
              std::string help) {
  SchemaRow row;
  row.descriptor = std::move(descriptor);
  row.storage = storage;
  row.group = std::move(group);
  row.label = std::move(label);
  row.help = std::move(help);
  return row;
}

// A provider (Ultimate) row: available only when a compatible payload is active.
SchemaRow ProviderRow(Descriptor descriptor, std::string group, std::string label,
                      std::string help) {
  return Row(std::move(descriptor), StorageKey{}, std::move(group), std::move(label),
             std::move(help));
}

// Defined below with the §5.5 table it materializes, and applied at the end of BuildTable().
void ApplyStrategies(std::vector<SchemaRow>& rows);

std::vector<SchemaRow> BuildTable() {
  std::vector<SchemaRow> rows;

  // --- General -------------------------------------------------------------
  {
    Descriptor d = Make(SettingId::kTarget, Category::kGeneral, Provider::kNative,
                        WidgetKind::kSubmenu, ValueKind::kEnum, EnumValue("common"));
    d.choices = Choices({{"common", "Rock Band Blitz"},
                         {"ultimate", "Rock Band Blitz Ultimate"},
                         {"demo", "Rock Band Blitz Demo"}});
    rows.push_back(Row(std::move(d), {"general", "target"}, "launch", "Game Version",
                       "Which game the launch runs."));
  }
  {
    Descriptor d = Make(SettingId::kStartup, Category::kGeneral, Provider::kNative,
                        WidgetKind::kHorizontalSelect, ValueKind::kEnum, EnumValue("normal"));
    d.choices = Choices({{"normal", "Normal"}, {"fast", "Fast"}});
    rows.push_back(Row(std::move(d), {"general", "startup"}, "launch", "Startup",
                       "Normal: Show startup logos and 'Press A to Start'. Fast: Skip both and continue automatically to the main menu."));
  }
  {
    Descriptor d = Make(SettingId::kLanguage, Category::kGeneral, Provider::kNative,
                        WidgetKind::kHorizontalSelect, ValueKind::kEnum, EnumValue("auto"));
    d.choices = Choices({{"auto", "Auto"}, {"eng", "English"}, {"fre", "Français"},
                         {"deu", "Deutsch"}, {"ita", "Italiano"}, {"esl", "Español"},
                         {"ptb", "Português"}});
    rows.push_back(Row(std::move(d), {"general", "language"}, "launch", "Language",
                       "Choose a language or follow the system."));
  }
  // The main menu's refresh entry (owner request, 2026-10-15): the row `splash_dlc` carries
  // TapNativeDiscovery, so it is a feature toggle of its own - a player who does not
  // want the entry can remove it in Main Menu / Extra Items. It is a
  // restart row like the other menu-shaping ones: the row list is baked when the menu's records
  // are read (src/hooks/menu_filter.cpp) and in the payload's own locale. Off by default: the
  // player can enable the shortcut here. The visible row and the
  // main-menu entry are both named "Refresh Songs" (renamed with the same owner request).
  rows.push_back(Row(Make(SettingId::kRefreshMusicLibrary, Category::kGeneral, Provider::kNative,
                          WidgetKind::kBoolean, ValueKind::kBool, BoolValue(false)),
                     {"general", "refresh_music_library"}, "main_menu_extra", "Refresh Songs",
                     "Show the main menu entry that re-scans your DLC folders."));
  {
    Descriptor d = Make(SettingId::kDlcScanThreads, Category::kGeneral, Provider::kNative,
                        WidgetKind::kHorizontalSelect, ValueKind::kInt, IntValue(1),
                        "processor_count");
    rows.push_back(Row(std::move(d), {"general", "dlc_scan_threads"}, "song_library", "Scan Threads",
                       "How many threads scan the DLC library."));
  }
  // `general.dlc_menu_songs` controls R9 - the menu's DLC background music - and is a visible row
  // again (owner request, 2026-10-14): it was retired to "always on" on 2026-10-13, and reviving it
  // as an ordinary boolean whose compiled default is *on* keeps every existing boot's behaviour while
  // giving the feature a control. `src/hooks/shell_music.cpp` is its only consumer, and it reads the
  // store before it mounts anything.
  rows.push_back(Row(Make(SettingId::kDlcMenuSongs, Category::kGeneral, Provider::kNative,
                          WidgetKind::kBoolean, ValueKind::kBool, BoolValue(true)),
                     {"general", "dlc_menu_songs"}, "audio", "Background Music",
                     "Play bundled songs and installed DLC as the main menu's background music."));
  {
    Descriptor d = Make(SettingId::kLoadGuard, Category::kGeneral, Provider::kNative,
                        WidgetKind::kHorizontalSelect, ValueKind::kEnum, EnumValue("60s"));
    d.choices = Choices({{"off", "Off"}, {"30s", "30s"}, {"60s", "60s"}});
    rows.push_back(Row(std::move(d), {"general", "load_guard"}, "", "Load Guard",
                       "Restart to the main menu if a song takes too long to load. Unsaved progress may be lost."));
  }
  // `general.play_current_song`: the main menu's second entry exists only while this row is on and
  // the menu really has a track playing (owner feature, 2026-10-14). The loaded menu now rebuilds
  // this row at menu return. On by default, like the cache row
  // (owner request, 2026-10-20). The shortcut preference remains reachable without DLC; its
  // caption explains the missing dependency while the actual shortcut is absent.
  rows.push_back(Row(Make(SettingId::kPlayCurrentSong, Category::kGeneral, Provider::kNative,
                          WidgetKind::kBoolean, ValueKind::kBool, BoolValue(true)),
                     {"general", "play_current_song"}, "main_menu_extra", "Play Current Song",
                     "Add an entry that starts the song the main menu is playing."));
  // RhythmVerse store (plan P6). The master is a plain boolean in the `song_library` group; the instrument
  // filter is a submenu of its own (no SettingId), so its five leaves carry their own group. The
  // master defaults **on** (owner pass, plan §9/P9-1, 2026-10-22): the store is a shipped feature,
  // and Off is the switch that silences it - the workers still ask `StoreSettings::enabled` before
  // they touch the network, so an Off session makes no request (RhythmVerse plan §5/P8's control
  // leg). A master change is restart-scoped (plan §9/P9-2): see its entry in the strategy table.
  rows.push_back(Row(Make(SettingId::kRhythmVerse, Category::kGeneral, Provider::kNative,
                          WidgetKind::kBoolean, ValueKind::kBool, BoolValue(true)),
                     {"general", "rhythmverse"}, "song_library", "RhythmVerse",
                     "Browse the RhythmVerse customs catalogue in the store and download songs."));
  rows.push_back(Row(Make(SettingId::kRhythmVerseGuitar, Category::kGeneral, Provider::kNative,
                          WidgetKind::kBoolean, ValueKind::kBool, BoolValue(true)),
                     {"general", "rhythmverse_guitar"}, "rhythmverse", "Guitar",
                     "Only list songs that have a guitar chart."));
  rows.push_back(Row(Make(SettingId::kRhythmVerseBass, Category::kGeneral, Provider::kNative,
                          WidgetKind::kBoolean, ValueKind::kBool, BoolValue(true)),
                     {"general", "rhythmverse_bass"}, "rhythmverse", "Bass",
                     "Only list songs that have a bass chart."));
  rows.push_back(Row(Make(SettingId::kRhythmVerseDrums, Category::kGeneral, Provider::kNative,
                          WidgetKind::kBoolean, ValueKind::kBool, BoolValue(true)),
                     {"general", "rhythmverse_drums"}, "rhythmverse", "Drums",
                     "Only list songs that have a drum chart."));
  rows.push_back(Row(Make(SettingId::kRhythmVerseVocals, Category::kGeneral, Provider::kNative,
                          WidgetKind::kBoolean, ValueKind::kBool, BoolValue(true)),
                     {"general", "rhythmverse_vocals"}, "rhythmverse", "Vocals",
                     "Only list songs that have a vocal chart."));
  rows.push_back(Row(Make(SettingId::kRhythmVerseKeys, Category::kGeneral, Provider::kNative,
                          WidgetKind::kBoolean, ValueKind::kBool, BoolValue(false)),
                     {"general", "rhythmverse_keys"}, "rhythmverse", "Keys",
                     "Only list songs that have a keys chart."));
  rows.push_back(Row(Make(SettingId::kHideAchievements, Category::kGeneral, Provider::kNative,
                          WidgetKind::kBoolean, ValueKind::kBool, BoolValue(false)),
                     {"general", "hide_achievements"}, "achievements", "Achievement Alerts",
                     "Hide achievement unlock notifications. Achievements are still earned and saved."));
  {
    Descriptor d = Make(SettingId::kAchievementSize, Category::kGeneral, Provider::kNative,
                        WidgetKind::kHorizontalSelect, ValueKind::kEnum, EnumValue("normal"));
    d.choices = Choices({{"small", "Small"}, {"normal", "Normal"}, {"big", "Big"}});
    rows.push_back(Row(std::move(d), {"general", "achievement_size"}, "achievements",
                       "Achievement Size", "Big uses Normal if space is tight"));
  }
  rows.push_back(Row(Make(SettingId::kUnlockPowerups, Category::kGeneral, Provider::kNative,
                          WidgetKind::kBoolean, ValueKind::kBool, BoolValue(true)),
                     {"general", "unlock_powerups"}, "achievements", "Unlock Powerups",
                     "All powerups free offline"));
  rows.push_back(ProviderRow(Make(SettingId::kUnlockAll, Category::kGeneral, Provider::kUltimate,
                                  WidgetKind::kBoolean, ValueKind::kBool, BoolValue(true)),
                             "achievements", "Unlock All",
                             "Unlock every song and achievement."));
  rows.push_back(ProviderRow(Make(SettingId::kUnlockOnlineAchievements, Category::kGeneral,
                                  Provider::kUltimate, WidgetKind::kAction, ValueKind::kNone,
                                  NoneValue()),
                             "achievements", "Unlock Online Achievements",
                             "Grant the online-only achievements once."));

  // --- Graphics ------------------------------------------------------------
  for (const auto& [id, key, label] : {
      std::tuple{SettingId::kInterfaceResolution, "interface_resolution", "Interface"},
      std::tuple{SettingId::kGameplayResolution, "gameplay_resolution", "Gameplay"}}) {
    auto d = Make(id, Category::kGraphics, Provider::kNative,
                  WidgetKind::kHorizontalSelect, ValueKind::kEnum, EnumValue("native"),
                  "profile_resolutions");
    rows.push_back(Row(std::move(d), {"graphics", key}, "resolution_profiles", label,
                       "Choose the rendering resolution for this part of the game."));
  }
  rows.push_back(Row(Make(SettingId::kForce16By9, Category::kGraphics, Provider::kNative,
                          WidgetKind::kBoolean, ValueKind::kBool, BoolValue(false)),
                     {"graphics", "force_16_by_9"}, "resolution_profiles", "Force 16:9",
                     "Use 16:9 rendering proportions."));
  {
    auto d = Make(SettingId::kMobileRenderScaleMode, Category::kGraphics, Provider::kNative,
                  WidgetKind::kHorizontalSelect, ValueKind::kEnum, EnumValue("performance"));
    d.choices = Choices({{"manual", "Manual"}, {"quality", "Quality"},
                         {"performance", "Performance"}});
    rows.push_back(Row(std::move(d), {"graphics", "mobile_render_scale_mode"},
                       "render_scale_profiles", "Mode",
                       "Choose manual or automatic render scale. Reopen to apply."));
  }
  for (const auto& [id, key, label] : {
      std::tuple{SettingId::kInterfaceRenderScale, "interface_render_scale", "Interface"},
      std::tuple{SettingId::kGameplayRenderScale, "gameplay_render_scale", "Gameplay"}}) {
    auto d = Make(id, Category::kGraphics, Provider::kNative,
                  WidgetKind::kHorizontalSelect, ValueKind::kInt, IntValue(10));
    d.choices = DeviceRenderScaleChoices({1280, 720}, false);
    rows.push_back(Row(std::move(d), {"graphics", key}, "render_scale_profiles", label,
                       "Choose the game's internal rendering resolution."));
  }
  {
    Descriptor d = Make(SettingId::kResolution, Category::kGraphics, Provider::kNative,
                        WidgetKind::kHorizontalSelect, ValueKind::kResolution,
                        ResolutionValue(0, 0), "resolutions");
    rows.push_back(Row(std::move(d), {"graphics", "resolution"}, "legacy_resolution", "Resolution",
                       "Auto fits your display using the highest supported resolution."));
  }
  for (const auto& [id, key, label] : {
      std::tuple{SettingId::kOrientation, "orientation", "Orientation"},
      std::tuple{SettingId::kInterfaceOrientation, "interface_orientation", "Interface"},
      std::tuple{SettingId::kGameplayOrientation, "gameplay_orientation", "Gameplay"}}) {
    Descriptor d = Make(id, Category::kGraphics, Provider::kNative,
                        WidgetKind::kHorizontalSelect, ValueKind::kEnum, EnumValue("landscape"));
    d.choices = Choices({{"landscape", "Landscape"}, {"portrait", "Portrait"}});
    rows.push_back(Row(std::move(d), {"graphics", key}, "orientation_profiles", label,
                       "Choose landscape or portrait for this part of the game. Restart to apply."));
  }
  {
    Descriptor d = Make(SettingId::kAspectRatio, Category::kGraphics, Provider::kNative,
                        WidgetKind::kHorizontalSelect, ValueKind::kEnum, EnumValue("auto"));
    d.choices = Choices({{"auto", "Auto"}, {"16:9", "16:9"}, {"16:10", "16:10"},
                         {"4:3", "4:3"}, {"21:9", "21:9"}, {"32:9", "32:9"}});
    rows.push_back(Row(std::move(d), {"graphics", "aspect_ratio"}, "", "Aspect Ratio",
                       "Auto follows your display's proportions."));
  }
  {
    Descriptor d = Make(SettingId::kRenderScale, Category::kGraphics, Provider::kNative,
                        WidgetKind::kHorizontalSelect, ValueKind::kEnum, EnumValue("auto"),
                        "render_scales");
    rows.push_back(Row(std::move(d), {"graphics", "render_scale"}, "", "Render Scale",
                       "Higher scales sharpen the picture and use more GPU power and memory."));
  }
  rows.push_back(Row(Make(SettingId::kVsync, Category::kGraphics, Provider::kNative,
                          WidgetKind::kBoolean, ValueKind::kBool, BoolValue(true)),
                     {"graphics", "vsync"}, "", "V-Sync", "Synchronize presentation to the display."));
  {
    Descriptor d = Make(SettingId::kFpsLimit, Category::kGraphics, Provider::kNative,
                        WidgetKind::kHorizontalSelect, ValueKind::kEnum, EnumValue("60"));
    d.choices = Choices({{"30", "30 FPS"}, {"60", "60 FPS"},
                         {"120", "120 FPS"}, {"uncapped", "Unlocked"}});
    rows.push_back(Row(std::move(d), {"graphics", "fps_limit"}, "", "FPS Limit",
                       "Turn off V-Sync to exceed 60 FPS."));
  }
  {
    Descriptor d = Make(SettingId::kFpsCounter, Category::kGraphics, Provider::kNative,
                        WidgetKind::kHorizontalSelect, ValueKind::kEnum, EnumValue("off"));
    d.choices = Choices({{"off", "Off"}, {"top_right", "Top Right"}, {"top_left", "Top Left"},
                         {"bottom_right", "Bottom Right"}, {"bottom_left", "Bottom Left"}});
    rows.push_back(Row(std::move(d), {"graphics", "fps_counter"}, "", "Overlay",
                       "Show FPS, render and display resolutions, and memory usage."));
  }
  {
    // The window mode (owner decision, 2026-10-13): three states over two SDK cvars - `windowed`
    // and `borderless` share `fullscreen = false`, and `borderless` adds the undecorated window.
    Descriptor d = Make(SettingId::kDisplay, Category::kGraphics, Provider::kNative,
                        WidgetKind::kHorizontalSelect, ValueKind::kEnum, EnumValue("fullscreen"));
    d.choices = Choices({{"windowed", "Windowed"},
                         {"borderless", "Borderless"},
                         {"fullscreen", "Full Screen"}});
    rows.push_back(Row(std::move(d), {"graphics", "display"}, "", "Display",
                       "How the game's window is drawn."));
  }
  {
    Descriptor d = Make(SettingId::kRenderer, Category::kGraphics, Provider::kNative,
                        WidgetKind::kHorizontalSelect, ValueKind::kEnum, EnumValue("d3d12"),
                        "renderers");
    rows.push_back(
        Row(std::move(d), {"graphics", "renderer"}, "", "Renderer", "Which graphics backend runs."));
  }
  {
    Descriptor d = Make(SettingId::kAntiAliasing, Category::kGraphics, Provider::kNative,
                        WidgetKind::kHorizontalSelect, ValueKind::kEnum, EnumValue("native"));
    d.choices = Choices({{"none", "None"},
                         {"native", "Native (2x)"},
                         {"fxaa", "FXAA"},
                         {"fxaa_extreme", "FXAA Extreme"}});
    rows.push_back(Row(std::move(d), {"graphics", "anti_aliasing"}, "", "Anti-Aliasing",
                       "Changes to edge smoothing take effect after a restart."));
  }
  {
    Descriptor d = Make(SettingId::kFiltering, Category::kGraphics, Provider::kNative,
                        WidgetKind::kHorizontalSelect, ValueKind::kEnum, EnumValue("native"));
    d.choices = Choices({{"native", "Native"},
                         {"none", "None"},
                         {"1x", "1x"},
                         {"2x", "2x"},
                         {"4x", "4x"},
                         {"8x", "8x"},
                         {"16x", "16x"}});
    rows.push_back(Row(std::move(d), {"graphics", "filtering"}, "", "A. Filtering",
                       "Anisotropic filtering, capped by the device."));
  }

  // --- Interface -----------------------------------------------------------
  rows.push_back(Row(Make(SettingId::kShowRunComparison, Category::kInterface, Provider::kNative,
                          WidgetKind::kBoolean, ValueKind::kBool, BoolValue(true)),
                     {"interface", "show_run_comparison"}, "hud", "Run Comparison",
                     "Show the right-side score comparison. Restart."));
  rows.push_back(ProviderRow(Make(SettingId::kLetterbox, Category::kInterface,
                                  Provider::kUltimate, WidgetKind::kBoolean, ValueKind::kBool,
                                  BoolValue(false)),
                             "", "4:3 Letterboxing", "Letterbox 4:3 presentation."));
  rows.push_back(ProviderRow(Make(SettingId::kHideHud, Category::kInterface, Provider::kUltimate,
                                  WidgetKind::kBoolean, ValueKind::kBool, BoolValue(false)),
                             "hud", "Hide HUD", "Hide the whole HUD."));
  rows.push_back(ProviderRow(Make(SettingId::kGoldProgress, Category::kInterface,
                                  Provider::kUltimate, WidgetKind::kBoolean, ValueKind::kBool,
                                  BoolValue(false)),
                             "hud", "Gold Star Progress", "Show gold-star progress."));
  rows.push_back(ProviderRow(Make(SettingId::kProgressBar, Category::kInterface,
                                  Provider::kUltimate, WidgetKind::kBoolean, ValueKind::kBool,
                                  BoolValue(false)),
                             "hud", "Song Progress Bar", "Show the song progress bar."));
  rows.push_back(ProviderRow(Make(SettingId::kShowTimer, Category::kInterface, Provider::kUltimate,
                                  WidgetKind::kBoolean, ValueKind::kBool, BoolValue(false)),
                             "hud", "Timer", "Show the song timer."));
  rows.push_back(ProviderRow(Make(SettingId::kShowPb, Category::kInterface, Provider::kUltimate,
                                  WidgetKind::kBoolean, ValueKind::kBool, BoolValue(false)),
                             "hud", "Personal Best", "Show personal-best progress."));
  rows.push_back(ProviderRow(Make(SettingId::kShowSteak, Category::kInterface, Provider::kUltimate,
                                  WidgetKind::kBoolean, ValueKind::kBool, BoolValue(false)),
                             "hud", "Note Streak", "Show the note streak counter."));
  rows.push_back(ProviderRow(Make(SettingId::kInputViewer, Category::kInterface,
                                  Provider::kUltimate, WidgetKind::kBoolean, ValueKind::kBool,
                                  BoolValue(false)),
                             "hud", "Input Viewer", "Show the input viewer."));
  rows.push_back(Row(Make(SettingId::kHideOfflinePrompts, Category::kInterface, Provider::kNative,
                          WidgetKind::kBoolean, ValueKind::kBool, BoolValue(true)),
                     {"interface", "hide_offline_prompts"}, "hide_items", "Offline Mode Prompts",
                     "Hide the offline-mode prompts."));
  rows.push_back(Row(Make(SettingId::kScrollbarShortcuts, Category::kInterface, Provider::kNative,
                          WidgetKind::kBoolean, ValueKind::kBool, BoolValue(true)),
                     {"interface", "scrollbar_shortcuts"}, "", "Scrollbar Shortcuts",
                     "Preview and jump to song groups when dragging the scrollbar."));
  // `interface.settings_labels` is the caption overlay's own switch (owner request, 2026-10-14):
  // it is the *one* row with a measured live effect (docs/settings/status.md), because the overlay
  // reads the `settings_help_overlay` cvar on every draw, so the `§5.5` strategy table below marks
  // it `kHot` and the runtime applier writes that cvar.
  rows.push_back(Row(Make(SettingId::kSettingsLabels, Category::kInterface, Provider::kNative,
                          WidgetKind::kBoolean, ValueKind::kBool, BoolValue(true)),
                     {"interface", "settings_labels"}, "settings_labels", "Captions",
                     "Show a description of the highlighted row at the bottom of the screen."));
  {
    Descriptor d = Make(SettingId::kSettingsLabelSize, Category::kInterface, Provider::kNative,
                        WidgetKind::kHorizontalSelect, ValueKind::kEnum, EnumValue("big"));
    d.choices = Choices({{"normal", "Small"}, {"big", "Normal"}, {"biggest", "Big"}});
    rows.push_back(Row(std::move(d), {"interface", "settings_label_size"}, "settings_labels",
                       "Size", "Choose the settings description size. Applies immediately."));
  }
  {
    Descriptor d = Make(SettingId::kButtonLayoutMode, Category::kController, Provider::kNative,
                        WidgetKind::kHorizontalSelect, ValueKind::kEnum, EnumValue("auto"));
    d.choices = Choices({{"auto", "Auto"}, {"manual", "Manual"}});
    rows.push_back(Row(std::move(d), {"controller", "layout_mode"}, "", "Mode",
                       "Match your controller automatically or choose a layout in Manual mode."));
  }
  rows.push_back(Row(Make(SettingId::kButtonScheme, Category::kController, Provider::kNative,
                          WidgetKind::kHorizontalSelect, ValueKind::kEnum, EnumValue("retail"),
                          "controller_schemes"),
                     {"controller", "scheme"}, "", "Controller Layout",
                     "Choose controller icons and preset art. Each selection applies immediately."));
  rows.push_back(Row(Make(SettingId::kInvertFaceButtons, Category::kController, Provider::kNative,
                          WidgetKind::kBoolean, ValueKind::kBool, BoolValue(false)),
                     {"controller", "invert_face_buttons"}, "", "Invert Face Buttons",
                     "Swap A/B and X/Y in the default menu bindings when Layout is Manual."));
  {
    Descriptor d = Make(SettingId::kTouchLaneSwipe, Category::kController, Provider::kNative,
                        WidgetKind::kHorizontalSelect, ValueKind::kEnum, EnumValue("inverted"));
    d.choices = Choices({{"inverted", "Inverted"}, {"normal", "Normal"}});
    rows.push_back(Row(std::move(d), {"controller", "touch_lane_swipe"}, "touch", "Lane Swipe",
                       "Normal follows your swipe; Inverted reverses it."));
  }
  rows.push_back(Row(Make(SettingId::kHideExitGame, Category::kInterface, Provider::kNative,
                          WidgetKind::kBoolean, ValueKind::kBool, BoolValue(false)),
                     {"interface", "hide_exit_game"}, "main_menu_base", "Exit Game",
                     "Show or hide Exit Game. Restart to apply."));
  rows.push_back(Row(Make(SettingId::kHidePauseAchievements, Category::kInterface, Provider::kNative,
                          WidgetKind::kBoolean, ValueKind::kBool, BoolValue(false)),
                     {"interface", "hide_pause_achievements"}, "pause_menu", "Achievements",
                     "Show or hide Achievements in the pause menu."));
  rows.push_back(Row(Make(SettingId::kQuickRestart, Category::kInterface, Provider::kNative,
                          WidgetKind::kBoolean, ValueKind::kBool, BoolValue(true)),
                     {"interface", "quick_restart"}, "pause_menu", "Quick Restart",
                     "Restart the song with the same power-ups."));
  rows.push_back(Row(Make(SettingId::kHidePauseExitGame, Category::kInterface, Provider::kNative,
                          WidgetKind::kBoolean, ValueKind::kBool, BoolValue(false)),
                     {"interface", "hide_pause_exit_game"}, "pause_menu", "Exit Game",
                     "Show or hide Exit Game in the pause menu."));
  {
    Descriptor d = Make(SettingId::kTouchMotionDeploy, Category::kController, Provider::kNative,
                        WidgetKind::kHorizontalSelect, ValueKind::kEnum, EnumValue("tilt"));
    d.choices = Choices({{"tilt", "Tilt"}, {"shake", "Shake"}, {"none", "None"}});
    rows.push_back(Row(std::move(d), {"controller", "touch_motion_deploy"}, "touch", "Motion Deploy",
                       "Tilt away or shake lightly; None disables motion."));
  }
  rows.push_back(Row(Make(SettingId::kTouchButtons, Category::kController, Provider::kNative,
                          WidgetKind::kBoolean, ValueKind::kBool, BoolValue(true)),
                     {"controller", "touch_buttons"}, "touch", "Pause Button",
                     "Show the pause button while using touch. Applies immediately."));
  rows.push_back(Row(Make(SettingId::kBackgroundMusicNavigation, Category::kInterface,
                          Provider::kNative, WidgetKind::kBoolean, ValueKind::kBool, BoolValue(true)),
                     {"interface", "background_music_navigation"}, "", "Menu Music Navigation",
                     "Navigate library menu music with controller buttons or keyboard/media keys."));
  rows.push_back(Row(Make(SettingId::kMusicPlayer, Category::kInterface, Provider::kNative,
                          WidgetKind::kBoolean, ValueKind::kBool, BoolValue(true)),
                     {"interface", "music_player"}, "main_menu_extra", "Music Player",
                     "Show the main menu music player. Requires Library music."));
  // P9-4: the shared background panel is authored once at boot.
  rows.push_back(Row(Make(SettingId::kShowMessages, Category::kInterface,
                          Provider::kNative, WidgetKind::kBoolean, ValueKind::kBool, BoolValue(true)),
                     {"interface", "show_messages"}, "music_library_store", "Messages",
                     "Show the MESSAGES tab in the music library and store. Requires a restart."));
  rows.push_back(Row(Make(SettingId::kShowRecommendations, Category::kInterface,
                          Provider::kNative, WidgetKind::kBoolean, ValueKind::kBool, BoolValue(false)),
                     {"interface", "show_recommendations"}, "music_library_store", "Recommendations",
                     "Show the RECOMMENDED tab in the music library and store. Requires a restart."));
  rows.push_back(Row(Make(SettingId::kShowCurrency, Category::kInterface,
                          Provider::kNative, WidgetKind::kBoolean, ValueKind::kBool, BoolValue(false)),
                     {"interface", "show_currency"}, "music_library_store", "Coins & Blitz Cred",
                     "Show power-up costs and coin and Blitz Cred balances."));
  rows.push_back(Row(Make(SettingId::kHiddenSongsInSearch, Category::kInterface,
                          Provider::kNative, WidgetKind::kBoolean, ValueKind::kBool, BoolValue(true)),
                     {"interface", "hidden_songs_in_search"}, "hidden_songs",
                     "Hidden Songs in Search", "Include hidden songs in music library search results."));
  rows.push_back(Row(Make(SettingId::kGroupSongVersions, Category::kInterface,
                          Provider::kNative, WidgetKind::kBoolean, ValueKind::kBool, BoolValue(true)),
                     {"interface", "group_song_versions"}, "music_library_store",
                     "Group Song Versions", "Group versions under one song title."));
  rows.push_back(Row(Make(SettingId::kAutoHideFailedSongs, Category::kInterface,
                          Provider::kNative, WidgetKind::kBoolean, ValueKind::kBool, BoolValue(true)),
                     {"interface", "auto_hide_failed_songs"}, "hidden_songs",
                     "Auto-hide Failed Songs",
                     "Hide a song after load guard restarts the game following a loading crash."));
  rows.push_back(Row(Make(SettingId::kUnhideAllSongs, Category::kInterface,
                          Provider::kNative, WidgetKind::kAction, ValueKind::kNone, {}),
                     {"interface", "unhide_all_songs"}, "hidden_songs",
                     "Unhide All Songs", "Restore hidden songs to the music library."));
  // The main menu's Download Content row (owner request, 2026-10-20). R7's refresh took the row
  // over (`splash_dlc`), so the retail entry lost its label and action; the payload now restores
  // it as a row of its own. This switch is its visibility, and `true` means hidden: a fresh
  // install does not offer a store entry that only ever worked online.
  rows.push_back(Row(Make(SettingId::kHideDownloadContent, Category::kInterface, Provider::kNative,
                          WidgetKind::kBoolean, ValueKind::kBool, BoolValue(true)),
                     {"interface", "hide_download_content"}, "hide_items", "Download content",
                     "Show the main menu's Download content entry."));
  {
    Descriptor d = Make(SettingId::kHideMainMenu, Category::kInterface, Provider::kNative,
                        WidgetKind::kBooleanWithSubmenu, ValueKind::kBool, BoolValue(true));
    d.submenu_parent = SettingId::kHiddenMainMenu;
    rows.push_back(Row(std::move(d), {"interface", "hide_main_menu"}, "hide_items", "Main Menu",
                       "Hide the chosen main-menu rows."));
  }
  {
    Descriptor d = Make(SettingId::kHiddenMainMenu, Category::kInterface, Provider::kNative,
                        WidgetKind::kSubmenu, ValueKind::kList, NoneValue(), "menu_rows");
    rows.push_back(Row(std::move(d), {"interface", "hidden_main_menu"}, "hide_items",
                       "Hidden Rows", "Which main-menu rows the hide master hides."));
  }

  // --- Gameplay ------------------------------------------------------------
  {
    Descriptor d = Make(SettingId::kNotePrecision, Category::kGameplay, Provider::kNative,
                        WidgetKind::kSubmenu, ValueKind::kEnum, EnumValue("default"));
    d.choices = Choices({{"loose", "Loose"}, {"default", "Default"}, {"precise", "Precise"}});
    rows.push_back(Row(std::move(d), {"gameplay", "note_precision"}, "tracks", "Note Precision",
                       "Set how closely presses must match note timing."));
  }
  rows.push_back(ProviderRow(Make(SettingId::kPrecisionMode, Category::kGameplay,
                                  Provider::kUltimate, WidgetKind::kBoolean, ValueKind::kBool,
                                  BoolValue(false)),
                             "", "Precision Mode", "Tighter hit timing."));
  rows.push_back(ProviderRow(Make(SettingId::kDisableRandomWiggles, Category::kGameplay,
                                  Provider::kUltimate, WidgetKind::kBoolean, ValueKind::kBool,
                                  BoolValue(false)),
                             "", "Disable Random Track Wiggles", "Stop the track wiggling."));
  {
    Descriptor d = Make(SettingId::kCameraAngle, Category::kGameplay, Provider::kUltimate,
                        WidgetKind::kHorizontalSelect, ValueKind::kEnum, EnumValue("default"));
    d.choices = Choices({{"default", "Default"}, {"high", "High"}, {"low", "Low"}});
    rows.push_back(ProviderRow(std::move(d), "", "Camera Angle", "Camera height."));
  }
  {
    Descriptor d = Make(SettingId::kGameSpeed, Category::kGameplay, Provider::kUltimate,
                        WidgetKind::kHorizontalSelect, ValueKind::kInt, IntValue(100));
    for (int percent = 100; percent <= 150; percent += 5) {
      d.choices.push_back(Choice{std::to_string(percent), std::to_string(percent) + "%"});
    }
    rows.push_back(ProviderRow(std::move(d), "", "Game Speed", "Song speed percentage."));
  }
  rows.push_back(ProviderRow(Make(SettingId::kDisableDof, Category::kGameplay,
                                  Provider::kUltimate, WidgetKind::kBoolean, ValueKind::kBool,
                                  BoolValue(false)),
                             "", "Disable Depth of Field", "Turn off depth of field."));
  rows.push_back(ProviderRow(Make(SettingId::kDisablePlots, Category::kGameplay,
                                  Provider::kUltimate, WidgetKind::kBoolean, ValueKind::kBool,
                                  BoolValue(false)),
                             "plots", "Disable Plots", "Turn off plot backgrounds."));
  rows.push_back(ProviderRow(Make(SettingId::kForcePlot, Category::kGameplay, Provider::kUltimate,
                                  WidgetKind::kBooleanWithSubmenu, ValueKind::kEnum,
                                  EnumValue("off"), "provider"),
                             "plots", "Force Plot", "Force a background while plots are on."));
  rows.push_back(ProviderRow(Make(SettingId::kForceSkybox, Category::kGameplay,
                                  Provider::kUltimate, WidgetKind::kBooleanWithSubmenu,
                                  ValueKind::kEnum, EnumValue("default_skybox"), "provider"),
                             "plots", "Force Skybox", "Force a skybox."));
  rows.push_back(ProviderRow(Make(SettingId::kGems, Category::kGameplay, Provider::kUltimate,
                                  WidgetKind::kHorizontalSelect, ValueKind::kEnum,
                                  EnumValue("default"), "provider"),
                             "", "Gems", "Which note gems the provider draws."));

  // §5.5: every row carries its application strategy, from the one table above.
  ApplyStrategies(rows);
  return rows;
}

// ------------------------------------------------------------------------------------------------
// §5.5's classification table: one entry per SettingId, in one place
// ------------------------------------------------------------------------------------------------
// This table is the source of truth; `Descriptor::strategy` is its materialization, so the UI, the
// acceptance matrix and the docs read the same facts the service commits by. The provider
// adapter's own row table carries a `Strategy` column too (it is the payload's inventory), and
// tests/settings_hot_apply_tests.cpp asserts the two agree row by row, which is what keeps them
// from drifting.
//
// **`kHot` is a measurement, not a preference.** Seven rows carry it, every one because something
// observed the live effect and the evidence column names it:
//
//   * `kVsync` - the GPU plugin's worker re-reads `vsync` every iteration.
//   * `kSettingsLabels` - the caption overlay re-reads `settings_help_overlay` every draw.
//   * The five RhythmVerse filter leaves - the store's workers read the snapshot before every
//     request, and the applier replaces it in-process.
//
// The RhythmVerse **master** is `restart` (owner pass, plan §9/P9-2, 2026-10-22): the switch owns
// what is *drawn*, not only what a worker reads - the main-menu row is compiled into the record the
// boot generates (plan §5/P1) and the store's heading is a locale entry the payload replaces - so a
// value committed mid-boot would leave one of the two lying until the next start. The tab P9-9 adds
// and the hidden flow P9-10 adds will owe the same surface. `settings_hot_apply_tests.cpp` pins
// this as a row that must stay restart, so a future session promotes it only with a measurement.
//
// Everything else is `restart`, and that is a measurement rather than a policy:
//
//   * Every Ultimate row is `restart` because P6 measured *when* the provider's values are read:
//     the payload's own loader fills its DTA variables before the first frame of a boot, so
//     writing its file cannot change this process (docs/settings/architecture.md (part 5, the Ultimate adapter)
//     §4). That includes Hide HUD, which the parent plan §5.5 named as its hot example before that
//     measurement existed.
//   * The render-path rows (resolution, renderer, anti-aliasing, filtering) are structurally
//     restart: they change render-target and backend state at initialization, and re-initializing
//     the renderer from inside a menu is its own spike (parent plan §5.5).
//   * The remaining native rows are read at boot by the code that consumes them (the DLC scan, the
//     main-menu transform, the offline prompts), so they need a new process until one of them is
//     measured live - `kDlcMenuSongs` is the standing candidate (the menu music pool is built when
//     the menu is entered), and the experiment for it is in the P9 handoff.
struct StrategyEntry {
  SettingId id;
  ApplicationStrategy strategy;
  const char* evidence;  // what was observed; empty for a `restart` row
};

constexpr StrategyEntry kStrategies[] = {
    // General
    {SettingId::kTarget, ApplicationStrategy::kRestart, ""},
    {SettingId::kStartup, ApplicationStrategy::kRestart, ""},
    {SettingId::kLanguage, ApplicationStrategy::kHot,
     "The guest settings commit reloads the native locale and repopulates the current page."},
    {SettingId::kRefreshMusicLibrary, ApplicationStrategy::kRestart, ""},
    {SettingId::kDlcScanThreads, ApplicationStrategy::kRestart, ""},
    {SettingId::kLoadGuard, ApplicationStrategy::kHot,
     "Host atomic policy publication; the next attempt snapshots its deadline. See load_policy.h and song_load_monitor_tests.cpp."},
    // Read while the menu's music pool is built (src/hooks/shell_music.cpp, at
    // OnPostLoadXexImage), so a new process is what a change needs.
    {SettingId::kDlcMenuSongs, ApplicationStrategy::kHot,
     "ShellMusic applies the committed source on its native playback thread."},
    {SettingId::kPlayCurrentSong, ApplicationStrategy::kMenuReturn,
     "D3D12 hide and restore on first menu return: docs/plans/finished/2026-10-24-settings-hot-apply-plan.md C2 (2026-11-09)"},
    {SettingId::kRhythmVerse, ApplicationStrategy::kHot,
     "Store workers, main-menu visibility and library headers read the committed store snapshot."},
    // The **filter leaves** are `hot`: nothing in the guest reads them. The store's own workers read
    // the snapshot the applier replaces in-process, so a commit is effective for the next request
    // with no restart. The behaviour is measured by the `store_client` suite (a committed leaf bumps
    // the snapshot generation and the next read sees the new value; an equal one does not).
    {SettingId::kRhythmVerseGuitar, ApplicationStrategy::kHot,
     "the applier replaces the store's in-process snapshot; `store_client` observes the filter "
     "change after a commit"},
    {SettingId::kRhythmVerseBass, ApplicationStrategy::kHot,
     "the applier replaces the store's in-process snapshot; `store_client` observes the filter "
     "change after a commit"},
    {SettingId::kRhythmVerseDrums, ApplicationStrategy::kHot,
     "the applier replaces the store's in-process snapshot; `store_client` observes the filter "
     "change after a commit"},
    {SettingId::kRhythmVerseVocals, ApplicationStrategy::kHot,
     "the applier replaces the store's in-process snapshot; `store_client` observes the filter "
     "change after a commit"},
    {SettingId::kRhythmVerseKeys, ApplicationStrategy::kHot,
     "the applier replaces the store's in-process snapshot; `store_client` observes the filter "
     "change after a commit"},
    {SettingId::kUnlockAll, ApplicationStrategy::kHot,
     "Updates the Ultimate script and offline player from the same settings commit."},
    {SettingId::kUnlockOnlineAchievements, ApplicationStrategy::kHot,
     "The confirmed button submits the four grants to the guest accomplishment manager."},
    {SettingId::kHideAchievements, ApplicationStrategy::kHot,
     "The running notification service subscribes to the active alert preference."},
    {SettingId::kAchievementSize, ApplicationStrategy::kHot,
     "the themed achievement alert reads the active size each time it draws"},
    {SettingId::kUnlockPowerups, ApplicationStrategy::kHot,
     "The mounted retail selectors and load routes read the active offline powerup policy."},
    // Graphics
    {SettingId::kInterfaceResolution, ApplicationStrategy::kHot,
     "guest frame boundary rebuilds render targets and resolve textures; visual acceptance pending"},
    {SettingId::kGameplayResolution, ApplicationStrategy::kHot,
     "guest frame boundary rebuilds render targets and resolve textures; visual acceptance pending"},
    {SettingId::kInterfaceRenderScale, ApplicationStrategy::kHot,
     "guest frame boundary rebuilds render targets and resolve textures; visual acceptance pending"},
    {SettingId::kGameplayRenderScale, ApplicationStrategy::kHot,
     "guest frame boundary rebuilds render targets and resolve textures; visual acceptance pending"},
    {SettingId::kMobileRenderScaleMode, ApplicationStrategy::kRestart, ""},
    {SettingId::kForce16By9, ApplicationStrategy::kHot,
     "The desktop render frame applies the new aspect and preserves the selected resolution tiers."},
    {SettingId::kResolution, ApplicationStrategy::kRestart, ""},
    {SettingId::kOrientation, ApplicationStrategy::kRestart, ""},
    {SettingId::kInterfaceOrientation, ApplicationStrategy::kRestart, ""},
    {SettingId::kGameplayOrientation, ApplicationStrategy::kRestart, ""},
    {SettingId::kAspectRatio, ApplicationStrategy::kRestart, ""},
    {SettingId::kRenderScale, ApplicationStrategy::kRestart, ""},
    // The first row promoted to `hot`, and its evidence is a measurement rather than a guess about
    // reloadability: with the guest running, the host flipped this exact cvar and the discovery
    // rate moved from 16.66 ms per item to 5.68 ms (46.7 s -> 15.96 s for 2,807 items), with the
    // log recording `vsync false, was true` 7 ms after the flip (docs/tech-guides/dlc.md, "Frame pacing
    // for the discovery"; the mechanism is the GPU plugin's worker re-reading `vsync` every
    // iteration).
    {SettingId::kVsync, ApplicationStrategy::kHot,
     "flipping the `vsync` cvar with the guest running moved the discovery rate from 16.66 ms per "
     "item to 5.68 ms (46.7 s -> 15.96 s, docs/tech-guides/dlc.md), i.e. a live effect measured in a boot"},
    {SettingId::kRenderer, ApplicationStrategy::kRestart, ""},
    {SettingId::kFpsLimit, ApplicationStrategy::kHot,
     "The game loop reads the active limit after each draw."},
    {SettingId::kFpsCounter, ApplicationStrategy::kHot,
     "The FPS overlay reads the active position on every draw."},
    // The authored Window Mode row previews through SetDisplayMode on the UI thread. Keep only
    // follows a successful post-switch presentation, then acknowledges the saved running value.
    // All six directed transitions and rollback were observed on both backends (hot-apply P2).
    {SettingId::kDisplay, ApplicationStrategy::kHot,
     "all six Windowed/Borderless/Full Screen transitions and rollback were observed on D3D12 "
     "and Vulkan; Keep requires a post-switch UI presentation"},
    {SettingId::kAntiAliasing, ApplicationStrategy::kHot,
     "The compositor applies post-processing changes on the GPU and acknowledges the submitted frame."},
    {SettingId::kFiltering, ApplicationStrategy::kHot,
     "Both backends read the live anisotropy override when binding sampler state."},
    // Interface
    {SettingId::kLetterbox, ApplicationStrategy::kRestart, ""},
    {SettingId::kHideDownloadContent, ApplicationStrategy::kMenuReturn,
     "D3D12 show and hide on first menu return: docs/plans/finished/2026-10-24-settings-hot-apply-plan.md C2 (2026-11-09)"},
    {SettingId::kShowMessages, ApplicationStrategy::kRestart, ""},
    {SettingId::kShowRecommendations, ApplicationStrategy::kRestart, ""},
    {SettingId::kShowCurrency, ApplicationStrategy::kHot,
     "The power-up chooser and song results read the committed currency visibility predicate."},
    {SettingId::kHiddenSongsInSearch, ApplicationStrategy::kHot,
     "SongManagementSearchIncludesHidden reads the applied value when building library results"},
    {SettingId::kGroupSongVersions, ApplicationStrategy::kHot,
     "The library rebuilds its native song provider when the grouping preference changes"},
    {SettingId::kAutoHideFailedSongs, ApplicationStrategy::kHot,
     "The monitor replacement boot reads the effective value before consuming its failed attempt"},
    {SettingId::kHideOfflinePrompts, ApplicationStrategy::kRestart, ""},
    {SettingId::kScrollbarShortcuts, ApplicationStrategy::kHot,
     "Read from the runtime setting when processing scrollbar gestures."},
    {SettingId::kBackgroundMusicNavigation, ApplicationStrategy::kHot,
     "The music command channel checks the committed navigation preference."},
    {SettingId::kMusicPlayer, ApplicationStrategy::kHot,
     "The existing player reads the committed visibility preference."},
    {SettingId::kHideMainMenu, ApplicationStrategy::kRestart, ""},
    {SettingId::kHiddenMainMenu, ApplicationStrategy::kRestart, ""},
    {SettingId::kHideHud, ApplicationStrategy::kHot,
     "The guest refresh hides and restores the existing HUD drawables."},
    {SettingId::kShowRunComparison, ApplicationStrategy::kHot,
     "The comparison draw hook reads the current visibility setting."},
    {SettingId::kGoldProgress, ApplicationStrategy::kHot,
     "The guest refresh updates or restores the star frame materials."},
    {SettingId::kProgressBar, ApplicationStrategy::kHot,
     "The guest refresh sets visibility on the progress slider."},
    {SettingId::kShowTimer, ApplicationStrategy::kHot,
     "The guest refresh sets visibility on the timer label."},
    {SettingId::kShowPb, ApplicationStrategy::kHot,
     "The guest refresh sets visibility on the offline Personal Best widgets."},
    {SettingId::kShowSteak, ApplicationStrategy::kHot,
     "The guest refresh sets visibility on the streak label."},
    {SettingId::kInputViewer, ApplicationStrategy::kHot,
     "The guest refresh sets visibility on the input label."},
    // The second hot row, and the same shape as `kVsync`: the caption overlay re-reads its cvar in
    // `HelpOverlayDialog::OnDraw` (src/ui/help_overlay.cpp) on every frame, so a write to it takes
    // effect on the next draw without a new process. Measured in a boot: the row is flipped in
    // Help & Options and the caption disappears on the next draw, with the log recording
    // `hot_apply: settings_help_overlay = false (was true), applied to the running game`
    // (docs/settings/status.md, the Settings Labels evidence).
    {SettingId::kSettingsLabels, ApplicationStrategy::kHot,
     "the overlay re-reads `settings_help_overlay` every draw, so flipping the row in Help & Options "
     "hid the caption on the next frame (docs/settings/status.md, Settings Labels)"},
    {SettingId::kSettingsLabelSize, ApplicationStrategy::kHot,
     "the caption renderer reads settings_help_size on every draw; no guest rebuild is needed"},
    {SettingId::kButtonLayoutMode, ApplicationStrategy::kHot,
     "The texture provider switches between the detected controller and the saved layout."},
    {SettingId::kButtonScheme, ApplicationStrategy::kHot,
     "The texture provider refreshes button art when the active layout changes."},
    {SettingId::kInvertFaceButtons, ApplicationStrategy::kHot,
     "The input filter and controller hints use the new defaults on the next poll."},
    {SettingId::kHideExitGame, ApplicationStrategy::kRestart, ""},
    {SettingId::kHidePauseAchievements, ApplicationStrategy::kMenuReturn,
     "The pause panel rebuilds its native list and acknowledges the saved visibility at entry."},
    {SettingId::kHidePauseExitGame, ApplicationStrategy::kMenuReturn,
     "The pause panel rebuilds its native list and acknowledges the saved visibility at entry."},
    {SettingId::kQuickRestart, ApplicationStrategy::kMenuReturn,
     "The pause panel rebuilds its native list and acknowledges the saved visibility at entry."},
    {SettingId::kTouchLaneSwipe, ApplicationStrategy::kHot,
     "The touch event handler reads touch_lane_swipe before recognizing each swipe."},
    {SettingId::kTouchButtons, ApplicationStrategy::kHot,
     "Guest HUD draw and placement hooks read touch_buttons each frame; no scene reload is needed."},
    {SettingId::kTouchMotionDeploy, ApplicationStrategy::kHot,
     "The accelerometer event handler reads touch_motion_deploy for every sample."},
    // Gameplay (Ultimate provider)
    {SettingId::kPrecisionMode, ApplicationStrategy::kRestart, ""},
    {SettingId::kNotePrecision, ApplicationStrategy::kNextSong,
     "The beatmatcher initializes its note judgement window for each new attempt."},
    {SettingId::kDisableRandomWiggles, ApplicationStrategy::kNextSong,
     "Ultimate reads the setting while constructing the attempt's track geometry."},
    {SettingId::kCameraAngle, ApplicationStrategy::kNextSong,
     "Ultimate's game entry reads the saved camera angle before setting up the track."},
    {SettingId::kGameSpeed, ApplicationStrategy::kNextSong,
     "Ultimate latches the saved speed for the next attempt before the audio callback consumes it."},
    {SettingId::kDisableDof, ApplicationStrategy::kHot,
     "The native depth-of-field render pass reads the committed guest variable on every draw."},
    {SettingId::kDisablePlots, ApplicationStrategy::kNextSong,
     "The loading screen rebuilds the plot cache before constructing the next track."},
    {SettingId::kForcePlot, ApplicationStrategy::kNextSong,
     "The loading screen selects the installed plot before constructing the next track."},
    {SettingId::kForceSkybox, ApplicationStrategy::kNextSong,
     "The loading screen selects and loads the skybox before constructing the next track."},
    {SettingId::kGems, ApplicationStrategy::kNextSong,
     "Ultimate's game entry reads the saved gem style before setting up note visuals."},
};

// Materializes the table into the rows. A row with no entry keeps the model's default
// (`kRestart`, no evidence), which the test then reports as uncovered rather than allowing it to
// look deliberate.
void ApplyStrategies(std::vector<SchemaRow>& rows) {
  for (SchemaRow& row : rows) {
    for (const StrategyEntry& entry : kStrategies) {
      if (entry.id == row.descriptor.id) {
        row.descriptor.strategy = entry.strategy;
        row.descriptor.strategy_evidence = entry.evidence;
        break;
      }
    }
  }
}

// P10's seam: the effective main-menu row tokens. Empty until a host installs them.
std::vector<Choice>& MutableMenuRows() {
  static std::vector<Choice> rows;
  return rows;
}

std::vector<Choice>& MutableControllerSchemes() {
  static std::vector<Choice> schemes{{"retail", "Xbox 360"}};
  return schemes;
}

void FillChoiceSource(Descriptor& descriptor, const CapabilitySnapshot& caps) {
  const std::string& source = descriptor.choices_source;
  if (source.empty() || source == "provider") {
    return;  // provider choices are P6's; an empty source keeps the static list.
  }
  descriptor.choices.clear();
  if (source == "renderers") {
    for (const RendererCapability& renderer : caps.renderers) {
      if (!renderer.usable && !renderer.active) {
        continue;
      }
      std::string label = renderer.token;
      for (char& character : label) {
        if (character >= 'a' && character <= 'z') {
          character = static_cast<char>(character - 'a' + 'A');
        }
      }
      if (renderer.token == "vulkan") label = "Vulkan";
      descriptor.choices.push_back(Choice{renderer.token, label});
    }
  } else if (source == "render_scales") {
    descriptor.choices.push_back(Choice{"auto", "Auto"});
    for (int32_t scale : caps.supported_render_scales) {
      if (scale < 1 || scale > 3) continue;
      const std::string token = std::to_string(scale) + "x";
      descriptor.choices.push_back(Choice{token, token});
    }
  } else if (source == "profile_resolutions") {
    descriptor.choices = ProfileResolutionChoices(caps.primary_display_size);
  } else if (source == "resolutions") {
    descriptor.choices.push_back(Choice{"auto", "Auto"});
    for (const DisplayMode& mode : caps.supported_resolutions) {
      if (!IsResolutionPreset(mode)) {
        continue;
      }
      const std::string token = std::to_string(mode.width) + "x" + std::to_string(mode.height);
      descriptor.choices.push_back(Choice{token, token});
    }
  } else if (source == "processor_count") {
    const int ceiling = static_cast<int>(caps.logical_processors < 1 ? 1 : caps.logical_processors);
    const int highest = ceiling > 32 ? 32 : ceiling;
    for (int count = 1; count <= highest; ++count) {
      descriptor.choices.push_back(Choice{std::to_string(count), std::to_string(count)});
    }
  } else if (source == "menu_rows") {
    descriptor.choices = MutableMenuRows();
  } else if (source == "controller_schemes") {
    descriptor.choices = MutableControllerSchemes();
  }
}

}  // namespace

const std::vector<SchemaRow>& Rows() {
  static const std::vector<SchemaRow> rows = BuildTable();
  return rows;
}

const SchemaRow* FindRow(SettingId id) {
  if (id == SettingId::kUnknown) {
    return nullptr;
  }
  for (const SchemaRow& row : Rows()) {
    if (row.descriptor.id == id) {
      return &row;
    }
  }
  return nullptr;
}

// P11a: the wire spelling, both forms. This used to live in the runtime applier (src/hooks/
// hot_apply_runtime.cpp) because that was the only consumer; the boot's service-backed sink needs
// the same vocabulary and is SDK-free, so the lookup belongs with the table it searches.
SettingId IdForToken(std::string_view token) {
  if (token.empty()) {
    return SettingId::kUnknown;
  }
  for (const SchemaRow& row : Rows()) {
    const Descriptor& descriptor = row.descriptor;
    if (SettingIdToken(descriptor.id) == token) {
      return descriptor.id;
    }
    if (std::string(CategoryToken(descriptor.category)) + "." +
            std::string(SettingIdToken(descriptor.id)) ==
        token) {
      return descriptor.id;
    }
  }
  return SettingId::kUnknown;
}

// P9: the strategy, without materializing a descriptor list. Same table, same answer - the point of
// having one table is that the boot path and the UI cannot disagree.
ApplicationStrategy StrategyOf(SettingId id) {
  const SchemaRow* row = FindRow(id);
  return row == nullptr ? ApplicationStrategy::kRestart : row->descriptor.strategy;
}

ReleaseSettings SettingsForRelease(HostPlatform platform, std::string_view version,
                                   std::span<const VersionRule> version_rules,
                                   bool mobile_preview, bool rotation_mobile_preview) {
  ReleaseSettings release;
  release.platform = platform;
  release.mobile_preview = mobile_preview && platform != HostPlatform::kXbox;
  release.rotation_mobile_preview = release.mobile_preview && rotation_mobile_preview;
  release.version = version;
  if (!IsMobile(release)) {
    RowRule touch;
    touch.hidden = true;
    release.rules.emplace(SettingId::kTouchLaneSwipe, touch);
    release.rules.emplace(SettingId::kTouchButtons, touch);
    release.rules.emplace(SettingId::kTouchMotionDeploy, std::move(touch));
  }
  if (platform == HostPlatform::kLinux || platform == HostPlatform::kMacOS ||
      platform == HostPlatform::kIOS || platform == HostPlatform::kXbox) {
    RowRule renderer;
    renderer.hidden = true;
    renderer.fixed_default = true;
    const bool xbox = platform == HostPlatform::kXbox;
    renderer.default_value = EnumValue(xbox ? "d3d12" : "vulkan");
    renderer.choices = xbox ? Choices({{"d3d12", "D3D12"}}) : Choices({{"vulkan", "Vulkan"}});
    release.rules.emplace(SettingId::kRenderer, std::move(renderer));
  }
  if (IsMobile(release)) {
    RowRule comparison;
    comparison.default_value = BoolValue(false);
    release.rules.emplace(SettingId::kShowRunComparison, std::move(comparison));
    if (!UsesMobileWindowOrientation(release)) {
      for (const auto id : {SettingId::kInterfaceOrientation, SettingId::kGameplayOrientation})
        release.rules[id].default_value = EnumValue("portrait");
    }
    RowRule exit;
    exit.default_value = BoolValue(true);
    release.rules.emplace(SettingId::kHideExitGame, exit);
    release.rules.emplace(SettingId::kHidePauseExitGame, std::move(exit));
  }
  if (UsesAdaptiveVideoModes(platform)) {
    auto& mode = release.rules[SettingId::kMobileRenderScaleMode];
    mode.default_value = EnumValue("performance");
    mode.choices = Choices({{"quality", "Quality"}, {"performance", "Performance"},
                            {"performance_plus", "Performance+"}});
    if (platform == HostPlatform::kXbox) mode.choices->push_back({"xbox_1080", "1080p"});
    for (const auto id : {SettingId::kInterfaceRenderScale, SettingId::kGameplayRenderScale})
      release.rules[id].hidden = true;
    if (IsMobile(platform)) release.rules[SettingId::kVsync].hidden = true;
  }
  if (release.mobile_preview) {
    // Match the mobile menu without changing the host's window or graphics backend.
    for (const auto id : {SettingId::kRenderer, SettingId::kDisplay, SettingId::kResolution})
      release.rules[id].hidden = true;
  }
  if (platform == HostPlatform::kIOS) {
    RowRule target;
#if defined(RB_BLITZ_IOS_IMPORTER)
    target.default_value = EnumValue("common");
#else
    target.default_value = EnumValue("ultimate");
#endif
    release.rules.emplace(SettingId::kTarget, std::move(target));
  }
  if (platform == HostPlatform::kXbox) {
    release.rules[SettingId::kTarget].default_value = EnumValue("ultimate");
  }
  if (platform == HostPlatform::kIOS || platform == HostPlatform::kXbox) {
    // Follow the device's aspect at 1x. The boot planner supplies the internal
    // pixel size; copied desktop preferences cannot choose the device layout.
    for (const auto& [id, value] : std::map<SettingId, Value>{
             {SettingId::kDisplay, EnumValue("fullscreen")},
             {SettingId::kResolution, ResolutionValue(0, 0)},
             {SettingId::kAspectRatio, EnumValue("auto")},
             {SettingId::kRenderScale, EnumValue("1x")}}) {
      RowRule rule;
      rule.hidden = true;
      rule.fixed_default = id != SettingId::kResolution;
      rule.default_value = value;
      release.rules.emplace(id, std::move(rule));
    }
  }
  if (platform == HostPlatform::kXbox) {
    for (const auto id : {SettingId::kOrientation, SettingId::kInterfaceOrientation,
                          SettingId::kGameplayOrientation}) {
      auto& rule = release.rules[id];
      rule.hidden = true;
      rule.fixed_default = true;
      rule.default_value = EnumValue("landscape");
    }
    release.rules[SettingId::kButtonScheme].default_value = EnumValue("xbox-series");
  }
  // A future release adds its reviewed rules here. Exact-version rules take precedence over
  // platform-wide ones; saved values keep their stable IDs and are reconciled by the service.
  for (const std::string_view match : {std::string_view("*"), version})
    for (const VersionRule& entry : version_rules)
      if (entry.platform == platform && entry.version == match)
        release.rules[entry.id] = entry.rule;
  if (UsesWindowOrientation(release)) {
    for (const auto id : {SettingId::kOrientation, SettingId::kInterfaceOrientation,
                          SettingId::kGameplayOrientation})
      release.rules[id].hidden = true;
  }
  return release;
}

namespace {
bool g_mobile_preview = false;
bool g_mobile_rotation_preview = false;
}

void SetMobilePreviewEnabled(bool enabled, bool rotation_enabled) {
  g_mobile_preview = enabled;
  g_mobile_rotation_preview = rotation_enabled;
}

bool CurrentReleaseUsesMobileWindowOrientation() {
#if defined(RB_BLITZ_IOS) || defined(__ANDROID__)
  return true;
#elif defined(__APPLE__)
  return g_mobile_preview && g_mobile_rotation_preview;
#else
  return false;
#endif
}

ReleaseSettings CurrentReleaseSettings() {
#if defined(RBBLITZ_GAME_VERSION)
  constexpr std::string_view version = RBBLITZ_GAME_VERSION;
#else
  constexpr std::string_view version = "unversioned";
#endif
#if defined(RB_BLITZ_XBOX_UWP)
  constexpr auto platform = HostPlatform::kXbox;
#elif defined(_WIN32)
  constexpr auto platform = HostPlatform::kWindows;
#elif defined(RB_BLITZ_IOS)
  constexpr auto platform = HostPlatform::kIOS;
#elif defined(__ANDROID__)
  constexpr auto platform = HostPlatform::kAndroid;
#elif defined(__APPLE__)
  constexpr auto platform = HostPlatform::kMacOS;
#else
  constexpr auto platform = HostPlatform::kLinux;
#endif
  return SettingsForRelease(platform, version, {}, g_mobile_preview && !IsMobile(platform),
                            platform == HostPlatform::kMacOS && g_mobile_rotation_preview);
}

std::vector<Descriptor> BuildDescriptors(const CapabilitySnapshot& caps,
                                         const ReleaseSettings& release) {
  std::vector<Descriptor> descriptors;
  descriptors.reserve(Rows().size());
  for (const SchemaRow& row : Rows()) {
    Descriptor descriptor = row.descriptor;
    FillChoiceSource(descriptor, caps);
    if (descriptor.id == SettingId::kMobileRenderScaleMode) {
      if (UsesAdaptiveVideoModes(release.platform)) {
        descriptor.strategy = ApplicationStrategy::kHot;
      } else if (!UsesDeviceRenderScale(release)) {
        descriptor.strategy = ApplicationStrategy::kHot;
        descriptor.choices = Choices({{"off", "Off"}, {"quality", "Quality"},
                                      {"performance", "Performance"}, {"performance_plus", "Performance+"}});
      } else {
        std::erase_if(descriptor.choices, [](const Choice& choice) { return choice.token == "quality"; });
      }
    }
    if (descriptor.id == SettingId::kInterfaceRenderScale || descriptor.id == SettingId::kGameplayRenderScale) {
      const auto drawable = caps.mobile_drawable_size;
      const bool window = UsesMobileWindowOrientation(release) &&
          drawable.width > 0 && drawable.height > 0;
      const bool portrait = window && drawable.width < drawable.height;
      const auto basis = window ? MobileModeDisplayBasis(drawable)
          : release.mobile_preview ? MobilePreviewDisplayBasis(caps.primary_display_size)
          : IsMobile(release.platform) ? MobileModeDisplayBasis(caps.primary_display_size)
          : ProfileDisplayBasis(caps.primary_display_size, false);
      if (release.platform == HostPlatform::kXbox) {
        descriptor.choices = XboxRenderScaleChoices();
        descriptor.compiled_default = IntValue(720);
        descriptor.strategy = ApplicationStrategy::kRestart;
      } else {
        descriptor.choices = DeviceRenderScaleChoices(basis, portrait);
        descriptor.compiled_default = IntValue(
            RecommendedDeviceRenderScale(basis, portrait, caps.verified_sustainable_resolution));
      }
    }

    if (descriptor.id == SettingId::kInterfaceResolution || descriptor.id == SettingId::kGameplayResolution) {
      descriptor.compiled_default = EnumValue(UsesDeviceRenderScale(release)
          ? RecommendedProfileResolution(descriptor.choices, caps.verified_sustainable_resolution)
          : "native");
    }
    if (descriptor.id == SettingId::kAspectRatio || descriptor.id == SettingId::kRenderScale ||
        (descriptor.id == SettingId::kForce16By9 && UsesDeviceRenderScale(release)) ||
        ((descriptor.id == SettingId::kInterfaceResolution || descriptor.id == SettingId::kGameplayResolution)
             ? UsesDeviceRenderScale(release)
             : (descriptor.id == SettingId::kInterfaceRenderScale ||
                descriptor.id == SettingId::kGameplayRenderScale)
                   && !UsesDeviceRenderScale(release)))
      descriptor.availability = Availability::kHidden;
    if (descriptor.id == SettingId::kDlcScanThreads && !descriptor.choices.empty())
      descriptor.compiled_default = IntValue(std::stoll(descriptor.choices.back().token));
    if (row.group == "legacy_resolution" || descriptor.id == SettingId::kOrientation)
      descriptor.availability = Availability::kHidden;
    if (descriptor.id == SettingId::kUnlockPowerups && !caps.offline_powerups_eligible)
      descriptor.availability = Availability::kHidden;
    if (descriptor.provider == Provider::kUltimate) {
      if (!caps.provider.installed || !caps.provider.compatible) {
        descriptor.availability = Availability::kHidden;
      } else if (!caps.provider.active) {
        descriptor.availability = Availability::kVisibleDisabled;
        descriptor.disabled_reason_key = "settings.requires_ultimate";
      } else {
        descriptor.availability = Availability::kVisible;
      }
    }
    if (const auto rule = release.rules.find(descriptor.id); rule != release.rules.end()) {
      if (rule->second.default_value) descriptor.compiled_default = *rule->second.default_value;
      if (rule->second.choices) descriptor.choices = *rule->second.choices;
      if (rule->second.hidden) descriptor.availability = Availability::kHidden;
    }
    descriptors.push_back(std::move(descriptor));
  }
  return descriptors;
}

void SetMenuRows(std::vector<Choice> rows) { MutableMenuRows() = std::move(rows); }

std::vector<Choice> MenuRows() { return MutableMenuRows(); }

void SetControllerSchemes(std::vector<Choice> schemes) {
  MutableControllerSchemes() = std::move(schemes);
}

std::vector<Choice> ControllerSchemes() { return MutableControllerSchemes(); }

bool ParseTokenToValue(const Descriptor& descriptor, std::string_view token, Value* out) {
  switch (descriptor.value_kind) {
    case ValueKind::kNone:
      return false;
    case ValueKind::kBool: {
      if (token == "true" || token == "on") {
        *out = BoolValue(true);
        return true;
      }
      if (token == "false" || token == "off") {
        *out = BoolValue(false);
        return true;
      }
      return false;
    }
    case ValueKind::kInt: {
      if (token.empty()) {
        return false;
      }
      long long parsed = 0;
      for (const char character : token) {
        if (character < '0' || character > '9') {
          return false;
        }
        parsed = parsed * 10 + (character - '0');
        if (parsed > 0x7FFFFFFF) {
          return false;
        }
      }
      *out = IntValue(static_cast<int32_t>(parsed));
      return true;
    }
    case ValueKind::kResolution: {
      if (token == "auto") {
        *out = ResolutionValue(0, 0);
        return true;
      }
      const std::size_t x = token.find('x');
      if (x == std::string_view::npos || x == 0 || x + 1 >= token.size()) {
        return false;
      }
      int width = 0;
      int height = 0;
      for (const char character : token.substr(0, x)) {
        if (character < '0' || character > '9') {
          return false;
        }
        width = width * 10 + (character - '0');
      }
      for (const char character : token.substr(x + 1)) {
        if (character < '0' || character > '9') {
          return false;
        }
        height = height * 10 + (character - '0');
      }
      if (width <= 0 || height <= 0) {
        return false;
      }
      *out = ResolutionValue(width, height);
      return true;
    }
    case ValueKind::kEnum:
    case ValueKind::kString: {
      if (!descriptor.choices.empty()) {
        for (const Choice& choice : descriptor.choices) {
          if (choice.token == token) {
            *out = EnumValue(std::string(token));
            return true;
          }
        }
        return false;
      }
      if (token.empty()) {
        return false;
      }
      *out = EnumValue(std::string(token));
      return true;
    }
    case ValueKind::kList:
      return false;
  }
  return false;
}

std::string LabelForToken(const Descriptor& descriptor, std::string_view token) {
  for (const Choice& choice : descriptor.choices) {
    if (choice.token == token) {
      return choice.label;
    }
  }
  return std::string(token);
}

}  // namespace rb_blitz::settings::schema

namespace rb_blitz::settings {

StorageKey StorageKeyFor(SettingId id) {
  const schema::SchemaRow* row = schema::FindRow(id);
  return row == nullptr ? StorageKey{} : row->storage;
}

}  // namespace rb_blitz::settings
