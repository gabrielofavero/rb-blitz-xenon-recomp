// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include <array>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <vector>
#include "settings/ultimate_adapter.h"
#include "ui/dtb_author.h"

namespace rb_blitz::ui::input_font {
struct MobileSceneGroups;
using MobileSongSceneGroups = MobileSceneGroups;
}

namespace rb_blitz::settings {
using RecordReader = std::function<bool(const std::string&, std::vector<uint8_t>*, std::string*)>;
using MenuRecords = std::map<std::string, std::vector<uint8_t>>;
struct MenuRefreshRoutes {
  bool rows = false;
  bool headers = false;
  bool ready() const { return rows && headers; }
};

// Read through the mounted archive view, so provider edits survive the extension.
//
// `notes`, when given, receives one line per *optional* edit that was requested and refused - a
// main-menu row, the store's server rewrite, the credit line - with the authoring side's own
// reason. An optional refusal is not a boot failure, but it is a difference from what the boot
// configured, and the log is the only place that can say so: the caller's boot line knows the
// request, not the outcome (measured 2026-10-20: P1's row was reported "built" while the menu did
// not draw it).
bool BuildMenuRecords(const RecordReader& read, const std::vector<std::string>& locales,
                      MenuRecords* records, std::string* error, bool merge_provider = false,
                      bool refresh_row_active = false,
                      std::vector<std::string>* notes = nullptr,
                      const std::vector<std::string>& hidden_menu_rows = {},
                      bool skip_startup_logos = false,
                      MenuRefreshRoutes* refresh_routes = nullptr,
                      const std::function<void()>& pump_startup_window = {},
                      bool portrait_interface = false,
                      bool skip_offline_prompts = false,
                      std::optional<bool> portrait_gameplay = std::nullopt,
                      bool rename_ultimate_settings = true);
// Add the retail routes together after other menu/layout edits have been built.
// Inactive or refused requests leave the already-built records intact.
bool InstallOfflinePowerupRoutes(const RecordReader& read, bool requested, MenuRecords* records,
                                std::string* why);
struct NotePrecisionWindows {
  std::array<float, 4> default_ms{};
  std::array<float, 4> precise_ms{};
  static constexpr float kLooseMs = 150.f;
};
// Read the installed beatmatcher windows in native difficulty order.
bool ReadNotePrecisionWindows(const std::vector<uint8_t>& original,
                              NotePrecisionWindows* windows, std::string* why);
// Set the beatmatcher window at boot if the live route is unavailable.
bool PatchNotePrecision(const std::vector<uint8_t>& original, std::string_view mode,
                        std::vector<uint8_t>* patched, std::string* why);
// Empty the native startup playlist and release its wait, before the guest boots.
bool SkipStartupLogos(std::vector<ui::dtb::Node>* roots, std::string* why);
// Validate a normal boot's playlist while preserving the title's authored wait flag.
bool KeepStartupLogos(std::vector<ui::dtb::Node>* roots, std::string* why);
// Show Harmonix, then the ESRB scene carrying Ultimate Mods art, on Normal Ultimate boots.
bool SelectUltimateStartupLogo(std::vector<ui::dtb::Node>* roots, std::string* why);
// Copy the installed Ultimate bitmap into the distinct ESRB splash scene.
bool BuildUltimateRatingScene(const RecordReader& read, std::vector<uint8_t>* output,
                             std::string* why);
// Select the title's authored autosave warning on normal boots, and the title
// screen directly on fast boots, for either retail or Ultimate UI records.
bool SetFirstBootScreen(std::vector<ui::dtb::Node>* roots, bool fast, std::string* why);
// Remove the retail balance chrome from the two screens that draw it.
bool ConfigurePowerupCurrency(std::vector<ui::dtb::Node>* roots, std::string* why);
bool ConfigureResultsCurrency(std::vector<ui::dtb::Node>* roots, std::string* why);
// Start the native button fade when calibration's countdown releases input sampling.
bool FadeCalibrationButtonAfterCountdown(std::vector<ui::dtb::Node>* roots, std::string* why);
// Separate the result toast from portrait calibration art, restoring art on retry.
bool PreparePortraitCalibrationFlow(std::vector<ui::dtb::Node>* roots, std::string* why);
// The formerly transient state 28 can now span frames while a refresh scans.
// Give it the same content-loading label as state 29; retain real connection labels.
bool SetDiscoveryStartLabel(std::vector<ui::dtb::Node>* roots);
// Existing splash lifecycle and native error_popup_panel, preserving provider handlers.
bool AddCrashRecoveryHooks(std::vector<ui::dtb::Node>* roots, std::string* why);
// Center the existing splash art, start button, list and hints in portrait.
bool AddPortraitSplashLayout(std::vector<ui::dtb::Node>* roots, float aspect, std::string* why);
bool AddPortraitSongsLayout(std::vector<ui::dtb::Node>* roots, float aspect, std::string* why,
                            const ui::input_font::MobileSongSceneGroups* mobile = nullptr);
bool AddPortraitStoreLayout(std::vector<ui::dtb::Node>* roots, float aspect, bool info, std::string* why);
bool AddPortraitPowerupsLayout(std::vector<ui::dtb::Node>* roots, float aspect, std::string* why,
                              bool mobile = false);
// Center the autosave icon and wrapped warning using the native label height.
bool AddPortraitAutosaveLayout(std::vector<ui::dtb::Node>* roots, std::string* why,
                              float aspect = 9.f / 16);
bool AddPortraitMessagesLayout(std::vector<ui::dtb::Node>* roots, float aspect, std::string* why,
                               bool live = false);
bool AddPortraitRecommendationsLayout(std::vector<ui::dtb::Node>* roots, float aspect, std::string* why,
                                      bool live = false);
bool AddPortraitLoadingLayout(std::vector<ui::dtb::Node>* roots, bool song_loading,
                              float aspect, std::string* why);
bool BypassAutomaticUnlockError(std::vector<ui::dtb::Node>* roots, std::string* why);
// Replace every connect-panel menu continuation with the same deferred guest
// method. Refuses an unknown shape instead of leaving an ungated menu route.
bool AddGraphicsLoadingGate(std::vector<ui::dtb::Node>* roots, std::string* why,
                            bool portrait = false);
// Initialize the touch power-up label and start both guest button animations.
bool AddTouchHudAnimation(std::vector<ui::dtb::Node>* roots, std::string* why);
// Deliver iOS inactivity to the native pause method from the game panel's poll.
bool AddIOSAutoPause(std::vector<ui::dtb::Node>* roots, std::string* why);
// Applied the same way, for the main menu's downloadable-content row: with R7 on the row *is*
// the library refresh (`TapNativeDiscovery`), so the label it draws has to say so. Built into the
// locale record here rather than left to the in-flight menu_filter relabel, which cannot reach a
// record spanning more than two archive reads (measured 2026-10-15: with a provider installed the
// 87 KB English locale sits across three read blocks and the relabel was silently refused).
bool SetRefreshRowLabel(std::vector<ui::dtb::Node>* roots, bool refresh_row_active,
                        std::string_view locale = "eng");
// The recompilation project's credit line, inserted into the credits DTA the title loads. The
// DTA is the list the credits screen renders (`credits_file` in `config/gen/sync_keep.dtb`
// points at it): the retail file carries the official sections starting with "Core Development
// Team", and the Ultimate payload's own copy starts with its "Rock Band Blitz Ultimate 2.0
// Development Team" heading followed by one "Only Dev" row.
//
// Default (retail file): a "Recompilation Project" heading and a "Developer" / "Gabriel Fávero"
// row are inserted before the first official section, then a "Thanks To" section naming what the
// build stands on (ReXGlue, XenonRecomp, Xenia, band3_recomp, RhythmVerse, MiloLib) and, since
// 2026-10-29, the adapted button and controller layout artists
// (assets/controller/Attributions.txt) - one table in the implementation, so the two credit files
// cannot drift - separated from it by blank rows.
// Ultimate (the payload's file): the Ultimate heading is renamed to "Recompilation Project &
// Ultimate 2.0 Mod" and its one row becomes two - "Recompilation Developer" / "Gabriel Fávero"
// and "Ultimate 2.0 Developer" / "Synchrony" - followed by the same "Thanks To" section.
//
// A file whose first non-empty section is not one of those two headings is left alone (false):
// a mod release may change what its credits say, and that must not turn into a boot failure.
bool AddRecompilationCredits(std::vector<ui::dtb::Node>* roots, bool ultimate, std::string* why,
                             std::string_view locale = "eng");
// The same row's *action*, built into the payload's own copy of the splash record
// (`ui/splash/gen/splash.dtb`; the in-flight twin is menu_filter's `TapNativeDiscovery`). Two sibling
// statements - the title's connect/discovery screen, then the `file_exists` the host answers by
// re-scanning - with no byte budget: the payload's record may grow, so both always fit and nothing
// is padded. The overlay prefers this copy, and the in-flight edit cannot be relied on for it
// (measured 2026-10-15: with a provider installed the press still ran the title's own store body
// while every read that carried the row was rewritten - out/_swap/menu-run/refresh14). False when
// the flag is off, when the roots hold no such case, or when it already carries the sentinel.
bool SetRefreshRowAction(std::vector<ui::dtb::Node>* roots, bool refresh_row_active);
// Capture the complete ordered splash inventory before boot visibility edits, then
// install an entry-time guest refresh after those edits. Both functions refuse
// unfamiliar panel/list shapes without mutating the record.
bool CaptureMainMenuInventory(const std::vector<ui::dtb::Node>& roots,
                              ui::dtb::Node* inventory, std::string* why);
bool AddLoadedMainMenuRefresh(std::vector<ui::dtb::Node>* roots,
                               const ui::dtb::Node& inventory, bool trial_mode,
                               std::string* why);
// The shared header ring is Your Songs -> RhythmVerse -> Messages -> Recommended.
// Your Songs is always enabled; every trigger skips disabled entries.
// Clicks on the drawn headers use direct destinations and the same departure work.
enum class LibraryHeader { kSongs = 0, kStore = 1, kMessages = 2, kRecommendations = 3 };
struct LibraryHeaderOptions {
  bool store = false;
  bool messages = true;
  bool recommendations = false;
  bool navigation_enabled() const { return store || messages || recommendations; }
};
// Header-only transition wrapper: destination, then +1 for RT or -1 for LT.
inline constexpr const char* kLibraryHeaderTransition = "rbbz_header_transition_to";
bool ConfigureLibraryHeaderAnimations(std::vector<ui::dtb::Node>* roots, std::string* why);
bool ConfigureLibraryHeaderBar(std::vector<ui::dtb::Node>* roots,
                                LibraryHeaderOptions options, std::string* why);
// Opt-in runtime header path. Rebuilds the shared label/position group on panel
// entry and whenever the three host predicates change while a panel is loaded.
bool ConfigureLibraryHeaderRuntimeBar(std::vector<ui::dtb::Node>* roots, std::string* why);
bool RouteLibraryHeaderNavigation(std::vector<ui::dtb::Node>* roots, LibraryHeader current,
                                   LibraryHeaderOptions options, std::string* why);
bool RouteLibraryHeaderRuntimeNavigation(std::vector<ui::dtb::Node>* roots,
                                          LibraryHeader current, std::string* why);
// Messages-only START hint/action and guest confirmation (plan D6/D7, M4).
bool ConfigureMessagesUpdateInbox(std::vector<ui::dtb::Node>* roots, std::string* why);
// Extend an existing patch index with our records. Existing records retain their offsets,
// compression and checksums, and the ark keeps the part count it had: when the mounted index has a
// single part its bytes are carried into the new one (`mounted_part`) and only the last records
// move, which is what keeps the archive shaped like every archive this title reads. With no
// mounted part (the base game), our own part is appended instead. `part_path` receives the record
// path to write `part` to. No installed archive is modified on disk.
std::vector<uint8_t> ExtendMenuArchive(ultimate_adapter::ArkIndex index, const MenuRecords& records,
                                       const std::vector<uint8_t>& mounted_part,
                                       std::string* part_path, std::vector<uint8_t>* part);
}
