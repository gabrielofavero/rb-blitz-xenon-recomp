// SPDX-License-Identifier: GPL-2.0-only
// rb_blitz - ReXGlue Recompiled Project
//
// P5b: the merged Help & Options surface, generated. src/ui/settings_screen.h explains what the
// retail surface is, why the merged root needs its own scene record, and how a row shows its
// state; this file is the table of the surface plus the generator that turns it into compiled DTA.

#include "ui/settings_screen.h"
#include "localization/catalog.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cstddef>
#include <initializer_list>
#include <iterator>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "input/effective_input.h"
#include "profile/gameplay_remap.h"
#include "profile/input_rows.h"
#include "profile/remap.h"
#include "settings/dependencies.h"
#include "settings/ultimate_runtime.h"
#include "store/store_settings.h"
#include "ui/input_font_scene.h"

namespace rb_blitz::ui::screen {
namespace {

using dtb::Node;
MenuConfiguration g_configuration;

bool ShowsOrientationMenu() {
  return !g_configuration.mobile_video_modes &&
      (!g_configuration.hidden.contains("graphics.interface_orientation") ||
       !g_configuration.hidden.contains("graphics.gameplay_orientation"));
}
bool g_emitting_pause = false;

// The one select row whose list belongs to the machine and whose *disappearance* is a decision
// rather than a failure - see the `Kind::kSelect` branch in `BuildPanels`.
constexpr char kRendererRowSetting[] = "graphics.renderer";
constexpr char kRenderScaleMode[] = "graphics.mobile_render_scale_mode";
constexpr char kVideoModeRow[] = "settings_video_mode";
constexpr char kDynamicResolutionRow[] = "settings_dynamic_resolution";
constexpr char kDesktopAdaptiveQuery[] = "rbbz-settings/snapshot/render_scale.desktop_available/b:1";
struct VideoModeCaption {
  const char* token;
  const char* symbol;
  const char* description;
};
constexpr VideoModeCaption kVideoModeCaptions[] = {
    {"quality", "settings_video_mode_quality", "Lower resolution only below 30 FPS."},
    {"performance", "settings_video_mode_performance", "Lower resolution only below 60 FPS."},
    {"performance_plus", "settings_video_mode_performance_plus", "Fixed 720p for the highest FPS."},
};
constexpr char kInterfaceScale[] = "settings_interface_scale";
constexpr char kGameplayScale[] = "settings_gameplay_scale";
constexpr char kScaleModeRow[] = "settings_scale_mode";
constexpr char kRenderScaleWarningScreen[] = "settings_render_scale_warning_screen";
constexpr char kRenderScaleWarningPath[] = "rbbz_scale_warning_path";
constexpr char kRenderScaleWarningRow[] = "rbbz_scale_warning_row";
constexpr char kRenderScaleReturnRow[] = "rbbz_scale_return_row";
constexpr char kRenderScaleRecommended[] = "settings_scale_recommended";
constexpr char kRenderScaleAdaptiveQuery[] = "rbbz-settings/snapshot/render_scale.adaptive_available/b:1";
constexpr char kUnhideSongsAction[] = "interface.unhide_all_songs";
constexpr char kControllerLayoutMode[] = "controller.layout_mode";
constexpr char kInvertFaceButtons[] = "controller.invert_face_buttons";
constexpr char kFaceOrderScreen[] = "settings_face_order_screen";
constexpr char kHiddenSongsScreen[] = "settings_hidden_songs_screen";
constexpr char kUnhideSongsConfirmScreen[] = "settings_unhide_songs_confirm_screen";
constexpr char kUnhideSongsMessage[] = "settings_unhide_songs_message";

// Small builders, so the definitions below read as the DTA they are.
Node Sym(const std::string_view name) { return Node::Symbol(name); }
Node Str(const std::string_view text) { return Node::String(text); }
Node Var(const std::string_view name) { return Node::Var(name); }
Node Arr(std::vector<Node> kids) { return Node::Array(std::move(kids)); }
Node Cmd(std::vector<Node> kids) { return Node::Command(std::move(kids)); }

// The list widget every panel of this surface drives, and the **project-owned** scene that holds
// it. Not `options_menu.milo`: that file is retail's `options_panel` scene, and naming it here is
// what made two panels share one list object (see the header). Same directory as the retail scene,
// because the retail scene's own references are relative (`neon_lights.milo`,
// `../resource/lists/list_options_main.milo`). One scene per context - `kSceneName` for the
// main-menu pages, `kPauseSceneName` for the in-song ones, for the same reason.
constexpr char kList[] = "options.lst";
constexpr char kUltimateTrialQuery[] = "rbbz-settings/ultimate/trial-enabled";

// The two statements that fill a list and place its selection:
// `{options.lst set_data {var rows}}` and `{options.lst set_selected 0}`, emitted as a *pair* and
// never separately. Retail pairs them everywhere it fills a list - `{songs.lst set_selected 0}`
// (song_select), `{cheat.lst set_selected 0}` (cheat), `{recommendations.lst set_selected 0}`
// (recommendations) - and P1's prototype proved the pairing is not optional: a list keeps its
// *selected* symbol across a `set_data`, so a panel that fills its list without saying where the
// selection is leaves the drawing and the selection disagreeing (measured: the first row was
// highlighted and Confirm ran the second row's action).
//
// The rows come from a **variable** rather than a literal array, because which symbols are in the
// list is decided at run time from bridge queries (see PopulateMenu).
std::vector<Node> FillStatements() {
  return {Cmd({Sym(kList), Sym("set_data"), Var("rows")}),
          Cmd({Sym(kList), Sym("set_selected"), Var("rbbz_settings_index")})};
}

// `{write_file "<path>" 0}` - the request channel's write side. The data argument is unused by the
// host (a settings request carries everything in its path), so it is a constant zero.
Node Write(const std::string_view path) {
  return Cmd({Sym("write_file"), Str(path), Node::Int(0)});
}

// `rbbz-settings/<op>/<setting>/<value>` - one text-form request, the only wire form a DTA script
// can spell (it cannot compute the binary frame's CRC-32; see src/hooks/settings_bridge.h).
std::string Path(const std::string_view op, const std::string_view setting,
                 const std::string_view value) {
  std::string out = "rbbz-settings/";
  out += op;
  out += '/';
  out += setting;
  out += '/';
  out += value;
  return out;
}

// `{write_file "rbbz-settings/help/<symbol>/-" 0}` - the caption event (owner request,
// 2026-10-13). It rides the settings channel's write side exactly like a set/commit, but carries no
// value and expects no answer: the host routes it to the help overlay, which shows the description
// registered for `symbol`. `-` means "no row" and hides the caption - what every leave emits.
// Most caption events use the row's canonical name. Video Mode describes the
// selected policy, including after a player cycles the value with Left or Right.
Node HelpWrite(const std::string_view symbol) {
  if (symbol == kVideoModeRow) {
    Node caption = Write(Path("help", kVideoModeCaptions[0].symbol, "-"));
    for (const auto& mode : std::span(kVideoModeCaptions).subspan(1)) {
      caption = Cmd({Sym("if_else"),
          Cmd({Sym("file_exists"), Str(Path("snapshot", kRenderScaleMode, std::string("t:") + mode.token))}),
          Write(Path("help", mode.symbol, "-")), std::move(caption)});
    }
    return caption;
  }
  return Write(Path("help", symbol.empty() ? "-" : symbol, "-"));
}

// ------------------------------------------------------------------------------------------------
// Navigation helpers
// ------------------------------------------------------------------------------------------------

// `{ui goto_screen {{ui current_screen} get back_screen}}` - how a panel hosted by more than one
// screen leaves: it asks the *current screen object* where back is rather than naming a
// destination. Transcribed from the shipped ui/av_options/gen/av_options.dtb, whose
// `av_options_panel` is hosted by both `av_options_screen` and `av_options_pause_screen` and leaves
// through exactly this statement.
Node Leave() {
  return Cmd({Sym("do"),
              // Leaving the page retires its caption first; whatever the destination draws next
              // (its own entry event, or the retail observer's table) then takes over.
              HelpWrite(""),
              Cmd({Sym("ui"), Sym("goto_screen"),
                   Cmd({Cmd({Sym("ui"), Sym("current_screen")}), Sym("get"),
                        Sym("back_screen")})})});
}

// Entering a screen of ours: point it back at whoever sent us, then go. The return target is set
// at navigation time rather than baked into the screen declaration, so one root panel can be
// hosted by the main-menu and the in-song screens and still return to the one it came from.
Node EnterScreen(const std::string_view screen) {
  return Cmd({Sym("do"),
              Cmd({Sym(screen), Sym("set"), Sym("back_screen"),
                   Cmd({Sym("ui"), Sym("current_screen")})}),
              Cmd({Sym("ui"), Sym("goto_screen"), Sym(screen)})});
}

// Entering a retail screen: the same "point it back at us" statement, on the member that screen's
// own Back actually reads - `back_screen` for most (controller_config, tutorials, credits,
// av_options), `cancel_screen` for `cal_welcome_screen`.
Node EnterRetail(const std::string_view screen, const std::string_view member) {
  return Cmd({Sym("do"),
              // Our row's caption ends here; a retail page either has a table of its own (the
              // screen observer publishes it when the screen becomes current) or shows nothing.
              HelpWrite(""),
              Cmd({Sym(screen), Sym("set"), Sym(member),
                   Cmd({Sym("ui"), Sym("current_screen")})}),
              Cmd({Sym("ui"), Sym("goto_screen"), Sym(screen)})});
}

// Entering the restart confirmation: it inherits **the leave target the root was about to use**, not
// the root itself.
//
// This is a reproduced defect, not a style choice (2026-10-14). `EnterScreen` points a destination
// back at `{ui current_screen}`, so the confirmation's Close returned to the *merged root* - and the
// confirmation is only ever reached from the root's Cancel, so every later Cancel asked the question
// again and Help & Options could not be left at all. Measured on the installed-build route:
// `07-leave-root.png` shows the confirmation, `08-after-close.png` shows the merged root again,
// `09-close-then-back.png` shows the confirmation again. The prompt belongs to the *act of leaving*,
// so dismissing it (A on Close or B) has to finish that leave - `splash_screen` from the main menu,
// the pause screen from a song. `Kind::kRestart` ("Restart now") closes the process instead.
Node RestartPrompt(const std::string_view screen) {
  return Cmd({Sym("do"),
              Cmd({Sym(screen), Sym("set"), Sym("back_screen"),
                   Cmd({Cmd({Sym("ui"), Sym("current_screen")}), Sym("get"),
                        Sym("back_screen")})}),
              Cmd({Sym("ui"), Sym("goto_screen"), Sym(screen)})});
}

// The cases every panel of this screen contributes to its `BUTTON_DOWN_MSG` switch.
//
// **How a press reaches a row, measured rather than transcribed.** An action-reporting table in a
// real boot (armS) showed the pad's A arriving as `kAction_Confirm`, so that is the case a row
// needs. Retail's own options panel forwards its *Start* case to `{handle {this button_down ...
// kAction_Confirm ...}}`, and copying that forwarding for Confirm is what crashed the boot
// (`read of guest 0x0000000F`): the message variables that form would pass - `user`, `raw_button`,
// `pad_num` - are not in scope for this panel. The row table is therefore reached through a method
// of our own (`select_row`), which needs no message variables at all.
//
// **Cancel is where the restart prompt lives** (owner decision, 2026-10-13). Every row of this
// surface commits durably the moment it is pressed, and a commit that needs a restart is *not*
// interrupted: only leaving the merged root asks `snapshot/restart.pending` and opens the restart
// confirmation when it answers true. Deeper pages just go back - the prompt belongs to the act of
// leaving Help & Options, not to each value that happens to need one.
//
// They are returned as a *list of case arrays*, not as a whole `{switch action ...}`, because that
// distinction is a real bug: a helper returning a complete switch gets spliced in as a child of the
// panel's own switch, which nests one switch inside another and leaves its cases **never
// evaluated** - measured, that shape made Start and Cancel do nothing at all while the switch above
// them still looked right in a dump.
std::vector<Node> ButtonCases(const bool root, const bool pause) {
  Node cancel = Leave();
  if (root) {
    const std::string restart = pause ? PauseScreen("settings_restart_screen")
                                      : std::string("settings_restart_screen");
    cancel = Cmd({Sym("if_else"),
                  Cmd({Sym("file_exists"), Str(Path("snapshot", "restart.pending", "b:1"))}),
                  RestartPrompt(restart), Leave()});
  }
  return {
      Arr({Sym("kAction_Confirm"), Cmd({Var("this"), Sym("select_row")})}),
      Arr({Sym("kAction_Start"), Cmd({Var("this"), Sym("select_row")})}),
      Arr({Sym("kAction_Cancel"), Cmd({Sym("shell_sfx"), Sym("play_back")}), std::move(cancel)}),
  };
}

// `{select_row {switch {options.lst selected_sym} <cases>}}` - the single row table, reached from
// the button table above. It replaces the retail `SELECT_MSG` route for this surface: a probe in a
// panel's own button table reported every press as a button action and never once as `SELECT_MSG`
// (docs/settings/architecture.md (part 1, the bridge) §12.2), so driving the rows from the message the
// engine demonstrably sends is the honest design. `on_select_msg` is still defined, because the
// *selection change* message is a different one and the retail panels use it for the move sound;
// `SCROLL_MSG` (see `ScrollHelpCases`) is where that change publishes the caption.

// `{switch action <cases...>}` - the panel's button table, extras first.
// `{switch action <extras...> <shared cases...>}` - the panel's button table. Extra cases come
// first because a switch takes the first matching case, so a panel's own `kAction_Left` /
// `kAction_Right` handling wins over the shared table.
Node ButtonTable(std::vector<Node> extras, const bool root, const bool pause) {
  std::vector<Node> kids = {Sym("switch"), Var("action")};
  for (Node& item : extras) {
    kids.push_back(std::move(item));
  }
  for (Node& item : ButtonCases(root, pause)) {
    kids.push_back(std::move(item));
  }
  return Cmd(std::move(kids));
}

// `{new UIPanel <name> {file <milo>} {focus <list>} {enter ...} {exit ...} ...}`
Node Panel(const std::string_view name, const std::string_view scene, std::vector<Node> members) {
  std::vector<Node> kids = {Sym("new"), Sym("UIPanel"), Sym(name),
                            Arr({Sym("file"), Str(scene)}), Arr({Sym("focus"), Sym(kList)})};
  for (Node& member : members) {
    kids.push_back(std::move(member));
  }
  return Cmd(std::move(kids));
}

// `{new UIScreen <name> {panels ...} {focus <panel>} {back_screen <screen>}}`
Node Screen(const std::string_view name, const std::vector<std::string_view>& panels,
            const std::string_view focus, const std::string_view back) {
  std::vector<Node> panel_kids = {Sym("panels")};
  for (const std::string_view panel : panels) {
    panel_kids.push_back(Sym(panel));
  }
  return Cmd({Sym("new"), Sym("UIScreen"), Sym(name), Arr(std::move(panel_kids)),
              Arr({Sym("focus"), Sym(focus)}), Arr({Sym("back_screen"), Sym(back)})});
}

// `{get_focus {{this loaded_dir} get focus_component}}` - the retail pause panel's own accessor, so
// a caller can ask this panel where the focus is (`{this update_focus {get_focus}}`).
Node GetFocusMember() {
  return Arr({Sym("get_focus"),
              Cmd({Cmd({Var("this"), Sym("loaded_dir")}), Sym("get"), Sym("focus_component")})});
}

// `{enter {this populate_menu} {shell_sfx set_interceptor {this}}}` - the panel fills its list,
// then takes the input, exactly as retail's own `options_panel` does.
//
// **Why there is no `{this update_focus {get_focus}}` here.** P1's prototype had one, and it worked
// there - but only because P1's panel loaded *retail's* scene, whose `options.lst` retail's own
// `options_panel` had already focused at boot, so `{get_focus}` answered with the list. On a
// project-owned scene that has just been loaded, `focus_component` is not the list, so calling
// `update_focus` with it moves the focus *away* from the panel's declared `{focus options.lst}` and
// the list stops taking direction keys (measured: the merged root drew its five rows with the
// highlight pinned to row 0 through every press). Retail's own `options_panel` - the panel this one
// is modelled on - declares `{focus options.lst}` and does *not* call `update_focus` on enter.
Node EnterExit() {
  return Arr({Sym("enter"),
              Cmd({Sym("set"), Var("rbbz_settings_index"), Node::Int(0)}),
              Cmd({Var("this"), Sym("populate_menu")}),
              Cmd({Sym("shell_sfx"), Sym("set_interceptor"), Var("this")})});
}

// ------------------------------------------------------------------------------------------------
// The merged surface, as data
// ------------------------------------------------------------------------------------------------
//
// Every row is a handful of facts: which symbol the list is given, how a press on it behaves, which
// bridge setting it addresses, and which screen it enters. A table rather than one function per
// panel is what keeps the whole surface (fifteen screens) reviewable, and what lets a test walk
// every row - symbol, label, request path, destination - without a boot.
//
// A row's *label* is the text its symbol resolves to in the locale. An empty `label` means the
// symbol is a retail row symbol whose text the installed locale already carries (`controls`,
// `calibration`, `audio_video_options`, `tutorial`, `credits`); reusing those is deliberate, because
// the merged root keeps the retail rows and their words.
//
// A row with `provider_only` set is dropped from its list when the gate query answers false, which
// is how a base install shows five root rows and an Ultimate install six (plan §3).

enum class Kind {
  kBool,            // boolean: an `_on`/`_off` symbol pair, Confirm flips it
  kSelect,          // horizontal select: one symbol per choice, Confirm advances, Left/Right pick
  kSubmenu,         // submenu: one symbol, Confirm enters `screen`
  kBindingSubmenu,  // live input text, Confirm opens this binding's Assign/Reset page
  // Reset's `_on` spelling writes `path` and commits; `_off` is inert.
  kStateAction,
  // D9's plain action (P3/P4): one symbol, a `path` write on press, a commit. No state query, so
  // the row always reads its label - it is how every `Reset All` stopped drawing a `: Nothing`
  // suffix, and why a table's reset works whether or not the table is custom.
  kPathAction,
  // One-shot Controls rows: `path` is a `rbbz-settings/` write. `kCapture` arms the listening
  // session and enters the dialog. The dialog is left by the capture itself (a valid press, or
  // the countdown's zero), so no row writes the bridge's `capture-cancel` op.
  kCapture,
  kChoose,  // one-shot choice: set `setting` to the row's own token, commit, leave
  kAction,  // one-shot action: invoke `setting`
  kInfo,    // a row that is present but deliberately does nothing (the protected entry)
  kRoute,   // a retail screen: set its `member` to the current screen, then enter it
  kRestart,
  kClose,
  kCalibration,
  kAchievements,
  kLinkedConfirm,
  kLinkedCancel,
  kDisplayKeep,
  kDisplayRevert,
  kControllerCaptureConfirm,
  kFaceOrderChoice,
  kControllerCaptureCancel,
  kRestoreDefaultsApply,
  kRenderScaleConfirm,
};

struct Choice {
  std::string token;  // the stable wire token: never an index, never a label
  std::string label;  // English, for the locale entry
};

struct Row {
  std::string symbol;
  Kind kind = Kind::kBool;
  std::string setting;
  std::string screen;
  std::string member;
  std::string label;
  enum class Visibility { kToggle, kHideWhenOn, kShowWhenOn };
  Visibility visibility = Visibility::kToggle;
  // An alternate label for a state-dependent action.
  std::string off_label;
  // The `rbbz-settings/` write a Controls row performs (capture, capture-cancel, reset, reset-all).
  std::string path;
  std::string secondary_path;
  // The one to two line caption the help overlay shows while this row is highlighted (owner
  // request, 2026-10-13). Every row carries one; the factories below take it as a required
  // argument so a row cannot be added without it, and tests/settings_screen_tests.cpp fails a row
  // whose text is empty. 1-2 lines is a layout contract: the overlay wraps at its own width, so
  // the table's texts stay under `kMaxHelpTextChars` (settings_screen.h) characters.
  std::string description;
  std::string prefix = "t:";  // the wire spelling of a value: `t:` token, `i:` integer
  bool provider_only = false;
  // A boolean whose *setting* is the negative of what its label says: `Depth of Field: On` is the
  // provider's `disable_dof == false`. The symbol pair keeps its usual meaning (`_on` = the label
  // reads On), so the query and the write flip - see PopulateMenu and RowCase.
  bool inverted = false;
  // Layout leaves show a marker for the saved choice without applying a new
  // package while the player browses the list.
  bool mark_selected = false;
  std::vector<Choice> choices;
  std::string display_state;
  std::optional<bool> forced_resolution_aspect;
  std::string original_symbol;
  const std::string& LocaleSymbol() const { return original_symbol.empty() ? symbol : original_symbol; }
};

struct PanelSpec {
  std::string name;
  std::string screen;
  std::string back;
  std::vector<std::string> panels;  // the shared retail panels this screen carries
  std::vector<Row> rows;
  std::string scene = kSceneName;  // the dir the panel loads, per context (see `kPauseSceneName`)
  std::string message;
  // A message the panel swaps in for a *reason* the host reports, queried on entry as
  // `snapshot/commit.failed/t:<reason>`. P3's rule is that a failed save must say what failed:
  // "check that the settings folder is writable" is only true of the I/O reason, and a journal or
  // a refused value that wears that text sends the player looking in the wrong place (measured on
  // an installed copy, 2026-10-14).
  std::vector<std::pair<std::string, std::string>> message_by_reason;
  // The title drawn by the scene's `header.lbl` while this page is open, and the locale key that
  // carries it. Empty leaves the scene's own title alone (the confirmation scene has no header
  // label of ours). The key is assigned from the panel name once, before the in-song copy is made,
  // so both contexts share one token and no page's own name (e.g. an action called Pause) can be
  // mistaken for the `_pause` twin suffix.
  std::string title;
  std::string title_key;
  std::string message_query = "commit.failed";
};

constexpr char kResolutionBasisProperty[] = "rbbz_resolution_basis";

bool HasResolutionBasisChoices(const PanelSpec& panel) {
  return std::ranges::any_of(panel.rows, [](const Row& row) {
    return row.forced_resolution_aspect.has_value();
  });
}

Row BoolRow(const char* symbol, const char* setting, const char* label, const char* description,
            bool provider_only = false) {
  Row row;
  row.symbol = symbol;
  row.kind = Kind::kBool;
  row.setting = setting;
  row.label = label;
  row.description = description;
  row.provider_only = provider_only;
  return row;
}

// The stored boolean is true when the element is hidden.
Row VisibilityRow(const char* symbol, const char* setting, const char* label,
                  const char* description, bool provider_only = false) {
  Row row = BoolRow(symbol, setting, label, description, provider_only);
  row.visibility = Row::Visibility::kHideWhenOn;
  return row;
}

// The stored boolean is true when the element is visible.
Row ElementVisibilityRow(const char* symbol, const char* setting, const char* label,
                         const char* description, bool provider_only = false) {
  Row row = BoolRow(symbol, setting, label, description, provider_only);
  row.visibility = Row::Visibility::kShowWhenOn;
  return row;
}

// The same row, drawn with the opposite sense: `label` says what "On" means, and the setting it
// writes is the negative of that (the provider's `disable_dof`).
Row InvertedBoolRow(const char* symbol, const char* setting, const char* label,
                    const char* description, bool provider_only = false) {
  Row row = BoolRow(symbol, setting, label, description, provider_only);
  row.inverted = true;
  return row;
}

Row SelectRow(const char* symbol, const char* setting, const char* label, const char* description,
              std::vector<Choice> choices, bool provider_only = false, const char* prefix = "t:") {
  Row row;
  row.symbol = symbol;
  row.kind = Kind::kSelect;
  row.setting = setting;
  row.label = label;
  row.description = description;
  row.prefix = prefix;
  row.provider_only = provider_only;
  row.choices = std::move(choices);
  return row;
}

Row SubmenuRow(const char* symbol, const char* screen, const char* label, const char* description,
               bool provider_only = false) {
  Row row;
  row.symbol = symbol;
  row.kind = Kind::kSubmenu;
  row.screen = screen;
  row.label = label;
  row.description = description;
  row.provider_only = provider_only;
  return row;
}

Row ChooseRow(const char* symbol, const char* setting, const char* token, const char* label,
              const char* description, bool provider_only = false) {
  Row row;
  row.symbol = symbol;
  row.kind = Kind::kChoose;
  row.setting = setting;
  row.label = label;
  row.description = description;
  row.provider_only = provider_only;
  row.choices = {Choice{token, label}};
  return row;
}

std::string SymbolToken(std::string_view token);

Row LayoutChoiceRow(const std::string& token, const std::string& label) {
  Row row = ChooseRow(("settings_layout_choice_" + SymbolToken(token)).c_str(),
                      "controller.scheme", token.c_str(), label.c_str(),
                      "");
  row.mark_selected = true;
  return row;
}

Row ActionRow(const char* symbol, const char* setting, const char* label, const char* description,
              bool provider_only = false) {
  Row row;
  row.symbol = symbol;
  row.kind = Kind::kAction;
  row.setting = setting;
  row.label = label;
  row.description = description;
  row.provider_only = provider_only;
  return row;
}

Row InfoRow(const char* symbol, std::string_view label, std::string_view description) {
  Row row;
  row.symbol = symbol;
  row.kind = Kind::kInfo;
  row.label = label;
  row.description = description;
  return row;
}

Row RouteRow(const char* symbol, const char* screen, const char* member, const char* label,
             const char* description) {
  Row row;
  row.symbol = symbol;
  row.kind = Kind::kRoute;
  row.screen = screen;
  row.member = member;
  row.label = label;
  row.description = description;
  return row;
}

// A binding row. LiveBindingRows supplies its effective inputs at page entry; Confirm enters
// its own Assign/Reset page. The canonical symbol identifies actions and help independently
// of the runtime display text.
Row BindingSubmenuRow(const char* symbol, const char* setting, const char* screen,
                      const char* label, const char* description) {
  Row row;
  row.symbol = symbol;
  row.kind = Kind::kBindingSubmenu;
  row.setting = setting;
  row.screen = screen;
  row.label = label;
  row.description = description;
  return row;
}

// A read-only state pair whose `_on` press writes `path` and commits: Reset on a binding row,
// Reset All on a table. The `_off` press is deliberately inert, which is what the plan's
// "disabled when no custom row exists" means on this surface.
Row StateActionRow(const char* symbol, const char* setting, const char* path, std::string_view label,
                   std::string_view off_label, std::string_view description) {
  Row row;
  row.symbol = symbol;
  row.kind = Kind::kStateAction;
  row.setting = setting;
  row.path = path;
  row.label = label;
  row.off_label = off_label.empty() ? label : off_label;
  row.description = description;
  return row;
}

// D9's plain action: one symbol, a `path` write on press, a commit - no query and no state
// spelling, so the row reads its label whatever the table holds. Used by `Reset All`; the
// per-row `Reset` keeps the read-only pair (`Reset: Default`), which is P3's deliberate split.
Row PathActionRow(const char* symbol, const char* path, std::string_view label,
                  std::string_view description) {
  Row row;
  row.symbol = symbol;
  row.kind = Kind::kPathAction;
  row.path = path;
  row.label = label;
  row.description = description;
  return row;
}

// A gated retail route used to live here (`Default Presets` while Controller Custom was off).
// P2 of the interface/gameplay mapping restructure plan removes the Custom switches, so the row
// is a plain `RouteRow` now: the preset page is always available.

// The Assign row: arm the capture for `path` (a `capture/<token>/-` write) and enter the shared
// listening dialog. The dialog sets its own back target when entered, so every binding row can
// share one screen.
Row CaptureRow(const char* symbol, const char* path, const char* screen, std::string_view label,
               std::string_view description) {
  Row row;
  row.symbol = symbol;
  row.kind = Kind::kCapture;
  row.path = path;
  row.screen = screen;
  row.label = label;
  row.description = description;
  return row;
}

std::vector<Choice> Choices(std::initializer_list<const char*> tokensAndLabels) {
  std::vector<Choice> out;
  const std::vector<const char*> words(tokensAndLabels);
  for (size_t i = 0; i + 1 < words.size(); i += 2) {
    out.push_back(Choice{words[i], words[i + 1]});
  }
  return out;
}

Row FpsLimitRow(bool mobile = false) {
  return SelectRow("settings_fps_limit", "graphics.fps_limit", "FPS Limit",
                   mobile ? "Set the FPS cap in any mode"
                          : "Turn off V-Sync to exceed 60 FPS",
                   Choices({"30", "30 FPS", "60", "60 FPS",
                            "120", "120 FPS", "uncapped", "Unlocked"}));
}

std::string UpperAscii(std::string text) {
  for (char& c : text) {
    if (c >= 'a' && c <= 'z') {
      c = static_cast<char>(c - 'a' + 'A');
    }
  }
  return text;
}

// The panels a main-menu screen carries besides the settings panel, and the ones an in-song screen
// carries. Both are the retail sets for the matching context (compare `options_screen` with
// `av_options_pause_screen`).
std::vector<std::string> MenuPanels() {
  return {"background_night_panel", "shell_music_panel", "menu_cache_panel"};
}

std::vector<std::string> PausePanels() {
  // Retail's own in-song panel set, read out of the shipped records: `av_options_pause_screen`
  // carries `game_panel pause_panel background_night_panel`, and the two pages retail enters with a
  // plain `{ui goto_screen ...}` (`controller_config_pause_screen`, `pause_credits_screen`) add
  // `game_fade_out_panel`.
  //
  // Which of them a page of ours needs is the question P5b-r2 could not close: a screen of ours that
  // names **any** of them faults the guest with `read of guest 0x00000024` while it is constructed -
  // measured one panel at a time, and with the screen declared in the pause record instead - while
  // retail's own in-song screens name them and open. So the set is retail's shape and is *not*
  // usable by the in-song twins as they stand; see docs/settings/menu.md (part 1, the merged menu) §3.2
  // for the matrix and §3.3 for the next arm. (An earlier reading of one arm had
  // `game_fade_out_panel` as the cure for that fault; the later arms show it is not the variable:
  // the fault appears with it and without it.)
  return {"game_panel", "pause_panel", "game_fade_out_panel", "background_night_panel"};
}

size_t LayoutGroupFor(std::string_view token) {
  if (token == "retail" || token.starts_with("xbox")) return 0;
  if (token == "ps3" || token.starts_with("playstation")) return 1;
  if (token.starts_with("nintendo-switch")) return 2;
  return 3;  // Steam Deck, Quest, and user packages without a platform prefix.
}

// P3's Interface Mapping rows. `profile::InterfaceTargetLabel` is the one spelling the list row,
// the overlay's replacement line and the help caption all read, and the token behind the row is
// still the `[remap]` target it always was (`input.general.a`).
Row InterfaceBindingRow(profile::remap::Target target, const char* description,
                        std::string_view locale) {
  const std::string token = profile::GeneralBindingToken(target);
  const std::string symbol = profile::InputRowSymbol(token);
  const std::string screen = symbol + "_screen";
  return BindingSubmenuRow(symbol.c_str(), token.c_str(), screen.c_str(),
                           std::string(profile::InterfaceTargetLabel(target, locale)).c_str(), description);
}

// One visible Interface row's Assign/Reset page. `back` is the page that *lists* the row, so a
// child of Navigation returns to Navigation rather than to the top of the tree.
PanelSpec InterfaceActionPage(profile::remap::Target target, const std::string& back,
                             std::string_view locale) {
  const std::string token = profile::GeneralBindingToken(target);
  const std::string symbol = profile::InputRowSymbol(token);
  const std::string assign = symbol + "_add";
  const std::string replace = symbol + "_replace";
  const std::string reset = symbol + "_reset";
  PanelSpec page{symbol + "_panel", symbol + "_screen", back, MenuPanels(),
                 {
                     CaptureRow(assign.c_str(), Path("capture", token, "-").c_str(),
                                "settings_listen_screen",
                                localization::Text(locale, "recomp.settings.label.capture_add"),
                                localization::Text(locale, "recomp.settings.caption.capture_add")),
                     CaptureRow(replace.c_str(), Path("capture", token, "b:1").c_str(),
                                "settings_listen_screen",
                                localization::Text(locale, "recomp.settings.label.capture_replace"),
                                localization::Text(locale, "recomp.settings.caption.capture_replace")),
                     StateActionRow(reset.c_str(), token.c_str(),
                                    Path("bind-reset", token, "-").c_str(),
                                    localization::Text(locale, "recomp.settings.label.capture_reset"),
                                    localization::Text(locale, "recomp.settings.label.capture_default"),
                                    localization::Text(locale, "recomp.settings.caption.capture_reset")),
                 }};
  page.title = profile::InterfaceTargetLabel(target, locale);
  return page;
}

// The whole merged tree, in the plan's §3 order. Setting tokens are `<category>.<id>` on top of
// docs/settings/contracts.md §5.1's stable ids.
//
// Two seams are handed over rather than faked, and are marked at the row:
//   * a row whose choices come from the *machine* (`RESOLUTION`, `RENDERER`, `A. FILTERING`,
//     `DLC SCAN THREADS`) carries a placeholder choice set here; P4's CapabilitySnapshot is what
//     fills it (P3's `choices_source` = renderers/resolutions/processor_count already models it),
//     and P10 owns that seam;
//   * a provider row's destination screen is reached through the bridge today and through the
//     installed Ultimate objects after P6.
std::vector<PanelSpec> AllPanels(std::string_view locale = localization::ActiveLocale()) {
  std::vector<PanelSpec> out;

  // Our own labels are spelled the way the retail rows beside them are spelled ("Controls",
  // "Calibration", "Audio/Video" - the options *page* locale strings), not in the all-caps the
  // main menu uses for its entries. The Main Menu mirror panel is the deliberate exception: it lists
  // the menu's own rows, so it mirrors the menu's own spelling ("PLAY", "EXIT GAME").

  // The feature-focused root has six entries in both game versions and contexts.
  out.push_back(PanelSpec{kRootPanel, kRootScreen, "splash_screen", MenuPanels(), {
      SubmenuRow("settings_general", "settings_general_screen", "Game", ""),
      RouteRow("calibration", "cal_welcome_screen", "cancel_screen", "", ""),
      SubmenuRow("controls", "settings_controls_screen", "", ""),
      SubmenuRow("audio_video_options", "settings_av_screen", "Audio / Video", ""),
      RouteRow("tutorial", "tutorials_screen", "back_screen", "", ""),
      RouteRow("credits", "credits_screen", "back_screen", "", "")
  }});

  // ----------------------------------------------------------------------------------------------
  // Calibration lives at the root; Controls lists device configuration directly.
  // Every branch keeps the same in-song twin and Back route.
  // ----------------------------------------------------------------------------------------------
  out.push_back(PanelSpec{"settings_controls_panel", "settings_controls_screen", kRootScreen, MenuPanels(), {
      SubmenuRow("settings_controls_layout", "settings_controller_layout_screen", "Layout", "Choose the visuals that represent your input type"),
      BoolRow("settings_invert_face_buttons", kInvertFaceButtons, "Invert Face Buttons",
              "Swap A/B and X/Y in the default menu bindings"),
      RouteRow("settings_controller_presets", "controller_config_screen", "back_screen", "Controller Presets", "Predefined configurations for controller inputs"),
      SubmenuRow("settings_controls_interface", "settings_interface_mapping_screen", "Menu Bindings", "Customize the inputs to navigate the interface"),
      SubmenuRow("settings_controls_gameplay", "settings_gameplay_mapping_screen", "Gameplay Bindings", "Customize gameplay inputs, which disables controller presets by default"),
      SubmenuRow("settings_controls_touch", "settings_touch_screen", "Touch", "Set touch and motion controls")
  }});
  out.push_back(PanelSpec{"settings_touch_panel", "settings_touch_screen",
                          "settings_controls_screen", MenuPanels(), {
      ElementVisibilityRow("settings_touch_buttons", "controller.touch_buttons", "Pause Button",
                           "Show the touch pause button"),
      SelectRow("settings_touch_lane_swipe", "controller.touch_lane_swipe", "Lane Swipe",
                "Reverse lane swipes with Inverted",
                Choices({"inverted", "Inverted", "normal", "Normal"})),
      SelectRow("settings_touch_motion_deploy", "controller.touch_motion_deploy", "Motion Deploy",
                "Tilt or shake to deploy a power-up, or choose None to disable it",
                Choices({"tilt", "Tilt", "shake", "Shake", "none", "None"}))
  }});

  // The boot catalog contains the built-in Xbox 360 layout and every valid package.
  // Group only known platform prefixes; arbitrary user packages stay discoverable
  // under Others. Opening a page or moving its selection never applies a package.
  struct LayoutGroup {
    const char* key;
    const char* name;
    const char* caption = "";
  };
  constexpr std::array<LayoutGroup, 4> layout_groups{{
      {"xbox", "Xbox"}, {"playstation", "PlayStation"},
      {"nintendo", "Nintendo Switch"}, {"others", "Others", "Handhelds and VR"}}};
  std::array<std::vector<Row>, layout_groups.size()> layout_rows;
  const auto catalog = g_configuration.choices.find("controller.scheme");
  if (catalog == g_configuration.choices.end() || catalog->second.empty()) {
    layout_rows[0].push_back(LayoutChoiceRow("retail", "Xbox 360"));
  } else {
    for (const auto& [token, label] : catalog->second)
      layout_rows[LayoutGroupFor(token)].push_back(LayoutChoiceRow(token, label));
  }
  std::vector<Row> group_rows;
  group_rows.push_back(SelectRow("settings_layout_mode", kControllerLayoutMode, "Mode",
                                 "Match your controller automatically or choose a layout in Manual mode",
                                 Choices({"auto", "Auto", "manual", "Manual"})));
  for (size_t i = 0; i < layout_groups.size(); ++i) {
    const LayoutGroup& group = layout_groups[i];
    const std::string symbol = std::string("settings_layout_") + group.key;
    const std::string screen = symbol + "_screen";
    group_rows.push_back(SubmenuRow(symbol.c_str(), screen.c_str(), group.name, group.caption));
    if (layout_rows[i].empty())
      layout_rows[i].push_back(InfoRow((std::string("settings_layout_empty_") +
                                      group.key).c_str(),
                                     localization::Text(locale, "recomp.settings.label.layout_empty"), ""));
    out.push_back(PanelSpec{symbol + "_panel",
                            screen, "settings_controller_layout_screen", MenuPanels(),
                            std::move(layout_rows[i])});
  }
  out.push_back(PanelSpec{"settings_controller_layout_panel", "settings_controller_layout_screen",
                          "settings_controls_screen", MenuPanels(), std::move(group_rows)});
  Row keep_buttons = InfoRow("settings_face_order_keep", "Keep Buttons", "");
  keep_buttons.kind = Kind::kFaceOrderChoice;
  keep_buttons.path = Path("invoke", "controller.face_order_resolve", "b:0");
  Row swap_buttons = InfoRow("settings_face_order_swap", "Swap Buttons", "");
  swap_buttons.kind = Kind::kFaceOrderChoice;
  swap_buttons.path = Path("invoke", "controller.face_order_resolve", "b:1");
  PanelSpec face_order{"settings_face_order_panel", kFaceOrderScreen, "settings_controller_layout_screen",
                       MenuPanels(), {keep_buttons, swap_buttons},
                       "../pause/settings_confirmation.milo", "settings_face_order_standard"};
  face_order.message_query = "controller.face_order_prompt";
  face_order.message_by_reason.emplace_back("switch", "settings_face_order_switch");
  out.push_back(std::move(face_order));

  // Menu binding rows keep the original remap targets, including X for Manage
  // Songs. The shoulder and stick-click targets are available through Reset All.
  {
    out.push_back(PanelSpec{"settings_interface_mapping_panel", "settings_interface_mapping_screen",
                            "settings_controls_screen", MenuPanels(),
                            {
                                SubmenuRow("settings_interface_navigation",
                                           "settings_interface_navigation_screen", "Navigation",
                                           "Up, down, left, and right"),
                                InterfaceBindingRow(profile::remap::Target::kA,
                                                    "", locale),
                                InterfaceBindingRow(profile::remap::Target::kB,
                                                    "", locale),
                                SubmenuRow("settings_interface_music_library",
                                           "settings_interface_music_library_screen",
                                           "Music Library Options",
                                           ""),
                                SubmenuRow("settings_interface_music_play",
                                           "settings_interface_music_play_screen",
                                           "Background Music Play",
                                           "Play, pause, or skip tracks in the background music"),
                                PathActionRow("settings_reset_general",
                                              Path("bind-reset-all", "input.reset.general", "-").c_str(),
                                              "Reset All",
                                              "Reset all menu inputs to the defaults"),
                            }});
    out.push_back(PanelSpec{"settings_interface_music_play_panel",
                            "settings_interface_music_play_screen",
                            "settings_interface_mapping_screen", MenuPanels(),
                            {
                                BindingSubmenuRow("settings_bind_music_next", "input.music.next",
                                    "settings_bind_music_next_screen", "Next Track",
                                    ""),
                                BindingSubmenuRow("settings_bind_music_previous", "input.music.previous",
                                    "settings_bind_music_previous_screen", "Previous Track",
                                    ""),
                                BindingSubmenuRow("settings_bind_music_pause", "input.music.pause",
                                    "settings_bind_music_pause_screen", "Play/Pause",
                                    ""),
                            }});
    for (const auto action : profile::music::kActions) {
      const std::string token = "input.music." + std::string(action);
      const std::string symbol = profile::InputRowSymbol(token);
      PanelSpec page{symbol + "_panel", symbol + "_screen",
                     "settings_interface_music_play_screen", MenuPanels(), {
          CaptureRow((symbol + "_add").c_str(), Path("capture", token, "-").c_str(),
                     "settings_listen_screen",
                     localization::Text(locale, "recomp.settings.label.capture_add"),
                     localization::Text(locale, "recomp.settings.caption.capture_add")),
          CaptureRow((symbol + "_replace").c_str(), Path("capture", token, "b:1").c_str(),
                     "settings_listen_screen",
                     localization::Text(locale, "recomp.settings.label.capture_replace"),
                     localization::Text(locale, "recomp.settings.caption.capture_replace")),
          StateActionRow((symbol + "_reset").c_str(), token.c_str(),
                         Path("bind-reset", token, "-").c_str(),
                         localization::Text(locale, "recomp.settings.label.capture_reset"),
                         localization::Text(locale, "recomp.settings.label.capture_default"),
                         localization::Text(locale, "recomp.settings.caption.capture_reset")),
      }};
      page.title = profile::music::Label(action, locale);
      out.push_back(std::move(page));
    }
    out.push_back(PanelSpec{"settings_interface_navigation_panel",
                            "settings_interface_navigation_screen",
                            "settings_interface_mapping_screen", MenuPanels(),
                            {
                                InterfaceBindingRow(profile::remap::Target::kDpadUp,
                                                    "", locale),
                                InterfaceBindingRow(profile::remap::Target::kDpadDown,
                                                    "", locale),
                                InterfaceBindingRow(profile::remap::Target::kDpadLeft,
                                                    "", locale),
                                InterfaceBindingRow(profile::remap::Target::kDpadRight,
                                                    "", locale),
                            }});
    out.push_back(PanelSpec{"settings_interface_music_library_panel",
                            "settings_interface_music_library_screen",
                            "settings_interface_mapping_screen", MenuPanels(),
                            {
                                InterfaceBindingRow(profile::remap::Target::kStart,
                                                    "Search in retail landscape and Ultimate", locale),
                                InterfaceBindingRow(profile::remap::Target::kY,
                                                    "", locale),
                                InterfaceBindingRow(profile::remap::Target::kX,
                                                    "Open Manage Songs", locale),
                                InterfaceBindingRow(profile::remap::Target::kBack,
                                                    "", locale),
                                InterfaceBindingRow(profile::remap::Target::kLeftTrigger,
                                                    "", locale),
                                InterfaceBindingRow(profile::remap::Target::kRightTrigger,
                                                    "", locale),
                            }});
    // One Assign/Reset page per visible row, in the page's own reading order. The back target is
    // the page that lists the row, so a child of Navigation returns to Navigation.
    for (const profile::remap::Target target : {profile::remap::Target::kDpadUp,
                                                profile::remap::Target::kDpadDown,
                                                profile::remap::Target::kDpadLeft,
                                                profile::remap::Target::kDpadRight}) {
      out.push_back(InterfaceActionPage(target, "settings_interface_navigation_screen", locale));
    }
    for (const profile::remap::Target target :
         {profile::remap::Target::kA, profile::remap::Target::kB}) {
      out.push_back(InterfaceActionPage(target, "settings_interface_mapping_screen", locale));
    }
    for (const profile::remap::Target target : {profile::remap::Target::kStart,
                                                profile::remap::Target::kY,
                                                profile::remap::Target::kX,
                                                profile::remap::Target::kBack,
                                                profile::remap::Target::kLeftTrigger,
                                                profile::remap::Target::kRightTrigger}) {
      out.push_back(InterfaceActionPage(target, "settings_interface_music_library_screen", locale));
    }
  }

  // Gameplay Mapping lists the actions once. Its binding text shows keyboard and mouse inputs;
  // a pad press in capture edits the separate Controller table after first-use confirmation.
  //
  // Three groups keep each page inside the six-visible-row budget: Notes, Move Lane, and
  // Pause & Power-up, two actions each, plus a plain Reset All. Each action page returns to its
  // group after capture or reset.
  out.push_back(PanelSpec{"settings_gameplay_mapping_panel", "settings_gameplay_mapping_screen",
                          "settings_controls_screen", MenuPanels(),
                          {
                              SubmenuRow("settings_keyboard_mouse_notes",
                                         "settings_keyboard_mouse_notes_screen", "Notes",
                                         "Controls for hitting notes in the current lane"),
                              SubmenuRow("settings_keyboard_mouse_move_lane",
                                         "settings_keyboard_mouse_move_lane_screen", "Move Lane",
                                         "Move to the next or previous lane"),
                              SubmenuRow("settings_keyboard_mouse_pause_powerup",
                                         "settings_keyboard_mouse_pause_powerup_screen", "Pause & Power-up",
                                         ""),
                              PathActionRow("settings_reset_gameplay",
                                            Path("bind-reset-all", "input.reset.keyboard_mouse", "-").c_str(),
                                            "Reset All", "Restore all keys to the default inputs"),
                          }});
  out.back().rows.back().secondary_path = Path("bind-reset-all", "input.reset.controller", "-");
  {
    // One group of a gameplay table: the page's own name and the actions it lists, in the order
    // the page draws them. Pause comes before Power-up because the group's name does.
    struct ActionGroup {
      const char* suffix;
      std::vector<profile::gameplay_remap::Action> actions;
    };
    const std::vector<ActionGroup> groups{
        {"notes",
         {profile::gameplay_remap::Action::kFirstNote,
          profile::gameplay_remap::Action::kSecondNote}},
        {"move_lane",
         {profile::gameplay_remap::Action::kMoveLaneRight,
          profile::gameplay_remap::Action::kMoveLaneLeft}},
        {"pause_powerup",
         {profile::gameplay_remap::Action::kPause, profile::gameplay_remap::Action::kPowerup}},
    };
    for (const profile::gameplay_remap::TableKind kind : {profile::gameplay_remap::TableKind::kKeyboardMouse}) {
      const std::string prefix = "settings_keyboard_mouse_";
      // Gameplay Mapping lists the groups directly.
      const std::string groups_screen = "settings_gameplay_mapping_screen";
      for (const ActionGroup& group : groups) {
        const std::string group_symbol = prefix + group.suffix;
        std::vector<Row> action_rows;
        for (const profile::gameplay_remap::Action action : group.actions) {
          const std::string token = profile::GameplayBindingToken(kind, action);
          const std::string symbol = profile::InputRowSymbol(token);
          action_rows.push_back(
              BindingSubmenuRow(symbol.c_str(), token.c_str(), (symbol + "_screen").c_str(),
                                std::string(profile::gameplay_remap::ActionLabel(action, locale)).c_str(),
                                ""));
        }
        out.push_back(PanelSpec{group_symbol + "_panel", group_symbol + "_screen", groups_screen,
                                MenuPanels(), std::move(action_rows)});
        for (const profile::gameplay_remap::Action action : group.actions) {
          const std::string token = profile::GameplayBindingToken(kind, action);
          const std::string symbol = profile::InputRowSymbol(token);
          const std::string assign = symbol + "_add";
          const std::string replace = symbol + "_replace";
          const std::string reset = symbol + "_reset";
          PanelSpec page{symbol + "_panel", symbol + "_screen", group_symbol + "_screen",
                         MenuPanels(),
                         {
                             CaptureRow(assign.c_str(), Path("capture", token, "-").c_str(),
                                        "settings_listen_screen",
                                        localization::Text(locale, "recomp.settings.label.capture_add"),
                                        localization::Text(locale, "recomp.settings.caption.capture_add_play")),
                             CaptureRow(replace.c_str(), Path("capture", token, "b:1").c_str(),
                                        "settings_listen_screen",
                                        localization::Text(locale, "recomp.settings.label.capture_replace"),
                                        localization::Text(locale, "recomp.settings.caption.capture_replace")),
                             PathActionRow(reset.c_str(), Path("bind-reset", token, "-").c_str(),
                                           localization::Text(locale, "recomp.settings.label.capture_reset"),
                                           localization::Text(locale, "recomp.settings.caption.capture_reset_play")),
                         }};
          page.rows.back().secondary_path = Path("bind-reset", profile::GameplayBindingToken(
              profile::gameplay_remap::TableKind::kController, action), "-");
          page.title = std::string(profile::gameplay_remap::ActionLabel(action, locale));
          out.push_back(std::move(page));
        }
      }
    }
  }
  Row controller_cancel = InfoRow("settings_controller_capture_cancel", "Cancel",
                                  "Keep controller presets active");
  controller_cancel.kind = Kind::kControllerCaptureCancel;
  Row controller_confirm = InfoRow("settings_controller_capture_confirm", "Continue",
                                   "Switch to custom controller inputs");
  controller_confirm.kind = Kind::kControllerCaptureConfirm;
  out.push_back(PanelSpec{"settings_controller_capture_warning_panel",
                          "settings_controller_capture_warning_screen",
                          "settings_gameplay_mapping_screen", MenuPanels(),
                          {controller_cancel, controller_confirm},
                          "../pause/settings_confirmation.milo",
                          "settings_controller_capture_warning_message"});

  // 6d. The listening dialog. One screen serves every binding row; the Assign row that opened it
  // is its back target (set at navigation time).
  //
  // The page carries no pressable Cancel row on purpose: while a capture is armed the guest is
  // handed a neutral pad, so a press could not reach a row here - and a press that did reach one
  // would be the very input the player is binding. There is no cancel gesture either: the live
  // caption counts 3, 2, 1 (restructure plan D11) and the page closes itself, which is what keeps
  // Back and Escape assignable - a tap of either binds it.
  out.push_back(PanelSpec{"settings_listen_panel", "settings_listen_screen",
                          "settings_controls_screen", MenuPanels(),
                          {
                              InfoRow("settings_listen_status", "Listening for input",
                                      "Press an input before time runs out"),
                          }});

  // Game groups settings by feature; native tutorials and credits live at the root.
  out.push_back(PanelSpec{"settings_general_panel", "settings_general_screen", kRootScreen, MenuPanels(), {
      SubmenuRow("settings_launch", "settings_launch_screen", "Startup", "Set game version, boot settings, and loading screens"),
      SubmenuRow("settings_achievements", "settings_achievements_screen", "Achievements & Unlocks", "Unlock content and manage achievement notifications"),
      SubmenuRow("settings_gameplay", "settings_gameplay_screen", "Gameplay", "Set HUD, camera, and scenery effects"),
      SubmenuRow("settings_interface", "settings_interface_screen", "Menus & Prompts", "Customize the main menu and how it behaves"),
      SubmenuRow("settings_rhythmverse_menu", "settings_rhythmverse_screen", "Library & Store",
                 "Manage hidden songs and RhythmVerse"),
      SubmenuRow("settings_restore_defaults", "settings_restore_defaults_screen", "Restore Settings", "Quick setting presets for restoring default behaviors")
  }});

  out.push_back(PanelSpec{"settings_launch_panel", "settings_launch_screen", "settings_general_screen", MenuPanels(), {
      SubmenuRow("settings_target", "settings_target_screen", "Game Version", ""),
      SelectRow("settings_language", "general.language", "Language", "",
                Choices({"auto", "Auto", "eng", "English", "fre", "Français", "deu", "Deutsch",
                         "ita", "Italiano", "esl", "Español", "ptb", "Português"})),
      SelectRow("settings_startup", "general.startup", "Fast Boot", "Skip splash screens and the button press at startup", Choices({"normal", "Off", "fast", "On"})),
      SelectRow("settings_dlc_threads", "general.dlc_scan_threads", "DLC Loading Threads", "Use more threads for faster DLC scans", Choices({"1", "1", "2", "2", "4", "4", "8", "8"}), false, "i:"),
      SelectRow("settings_load_guard", "general.load_guard", "Song Load Timeout", "Prevent bad DLC from soft-locking the game during song loads", Choices({"off", "Off", "30s", "30s", "60s", "60s"}))
  }});

  // 1a. Target: choose one, commit, leave. `ultimate_mode`/`license_mask` are consumed before
  // Ultimate configures, so the row is restart-scoped (plan §5.5) and the restart prompt is P9's.
  // The demo (trial) choice is offered by name; the plan's own note - that the trial boot used to
  // fault before the menu - is what the row's presence now records, because the owner asked for the
  // choice to be pickable rather than omitted.
  out.push_back(PanelSpec{"settings_target_panel", "settings_target_screen", "settings_launch_screen",
                          MenuPanels(),
                          {
                              ChooseRow("settings_target_common", "general.target", "common",
                                        "Rock Band Blitz", "The base game experience"),
                              ChooseRow("settings_target_ultimate", "general.target", "ultimate",
                                        "Rock Band Blitz Ultimate",
                                        "Fan-made mod with many gameplay enhancements"),
                              ChooseRow("settings_target_demo", "general.target", "demo",
                                        "Rock Band Blitz Demo", "The trial mode experience"),
                          }});

  // The filter remains reachable with the master off. Both contexts use this same page. P9-11's
  // follow-up (2026-10-23) shortened the row to `Filters` and the page title to `RhythmVerse
  // Filters`: the store's own footer button reads the same word, and the page filters what the
  // store lists - searching is the Search row's job.
  out.push_back(PanelSpec{"settings_rhythmverse_panel", "settings_rhythmverse_screen",
                          "settings_general_screen", MenuPanels(),
                          {
                              BoolRow("settings_rhythmverse", "general.rhythmverse", "RhythmVerse", ""),
                              VisibilityRow("settings_mm_rhythmverse", "interface.hidden_main_menu.rbbz_rhythmverse", "Main Menu Shortcut", "If hidden, you can still open the store from the My Songs header"),
                              SubmenuRow("settings_rhythmverse_filter",
                                         kRhythmVerseFilterScreen,
                                         "Filters",
                                         "Choose which instrument charts songs must have to appear in results"),
                              SubmenuRow("settings_hidden_songs", kHiddenSongsScreen,
                                         "Hidden Songs", "Choose how to hide and restore songs"),
                          }});

  Row unhide = StateActionRow("settings_unhide_songs", "song_management.has_hidden", "",
                             "Unhide All Songs", "Unhide All Songs: None",
                             "Restore all hidden songs");
  unhide.screen = kUnhideSongsConfirmScreen;
  out.push_back(PanelSpec{"settings_hidden_songs_panel", kHiddenSongsScreen,
                          "settings_rhythmverse_screen", MenuPanels(), {
      ElementVisibilityRow("settings_hidden_songs_search", "interface.hidden_songs_in_search",
                           "Show in Search", "Include hidden songs in search"),
      BoolRow("settings_auto_hide_failed_songs", "interface.auto_hide_failed_songs",
              "Auto-hide Failed Songs", "Hide a song after its loading crash restarts the game"),
      unhide,
  }});

  out.push_back(PanelSpec{kRhythmVerseFilterPanel,
                          kRhythmVerseFilterScreen, "settings_rhythmverse_screen", MenuPanels(),
                          {
                              BoolRow("settings_rv_guitar", "general.rhythmverse_guitar", "Require Guitar",
                                      "Hide songs without a guitar chart"),
                              BoolRow("settings_rv_bass", "general.rhythmverse_bass", "Require Bass",
                                      "Hide songs without a bass chart"),
                              BoolRow("settings_rv_drums", "general.rhythmverse_drums", "Require Drums",
                                      "Hide songs without a drums chart"),
                              BoolRow("settings_rv_vocals", "general.rhythmverse_vocals", "Require Vocals",
                                      "Hide songs without a vocals chart"),
                              BoolRow("settings_rv_keys", "general.rhythmverse_keys", "Require Keys",
                                      "Hide songs without a keys chart"),
                          }});

  // 1c. Achievements & Unlocks. Notification visibility is native; grants need Ultimate.
  out.push_back(PanelSpec{"settings_achievements_panel", "settings_achievements_screen", "settings_general_screen", MenuPanels(), {
      BoolRow("settings_unlock_all", "general.unlock_all", "Unlock All", "Unlock all content, such as power-ups", true),
      ActionRow("settings_unlock_online", "general.unlock_online_achievements", "Unlock Online Achievements", "Unlock online-only achievements that can no longer be earned", true),
      VisibilityRow("settings_hide_achievements", "general.hide_achievements", "Achievement Alerts", "Show a notification when you earn an achievement"),
      BoolRow("settings_unlock_powerups", "general.unlock_powerups", "Unlock Powerups",
              "All powerups free offline"),
      SelectRow("settings_achievement_size", "general.achievement_size", "Achievement Size",
                "Big uses Normal if space is tight",
                Choices({"small", "Small", "normal", "Normal", "big", "Big"}))
  }});

  out.push_back(PanelSpec{"settings_av_panel", "settings_av_screen", kRootScreen, MenuPanels(), {
      RouteRow("settings_audio", "av_options_screen", "back_screen", "Audio", "Adjust volume, bass, and background music"),
      SubmenuRow("settings_video_menu", "settings_video_screen", "Video", "Display and graphics settings")
  }});
  const bool show_orientation = ShowsOrientationMenu();
  out.push_back(PanelSpec{"settings_video_panel", "settings_video_screen", "settings_av_screen", MenuPanels(), {
      SubmenuRow("settings_display_menu", "settings_display_screen", "Display",
                 show_orientation ? "Set screen size and rotation" : "Set display options"),
      SubmenuRow("settings_graphics_menu", "settings_graphics_screen", "Graphics", "Set smoothing, textures, and effects")
  }});
  if (g_configuration.mobile_video_modes) {
    auto& rows = out.back().rows;
    rows.insert(rows.begin(),
        SelectRow(kVideoModeRow, kRenderScaleMode, "Mode",
                  "Choose how render resolution adapts",
                  Choices({"quality", "Quality", "performance", "Performance",
                           "performance_plus", "Performance+"})));
  }

  out.push_back(PanelSpec{"settings_display_panel", "settings_display_screen",
                          "settings_video_screen", MenuPanels(),
                          {
                              SubmenuRow("settings_resolution_menu", "settings_resolution_screen", "Resolution",
                                         "Set menu and gameplay resolution ceilings"),
                              SubmenuRow("settings_scale_menu", "settings_scale_screen", "Render Scale",
                                         "Scale menu and gameplay detail"),
                              SelectRow("settings_display", "graphics.display", "Window Mode",
                                        "Set how the window fills the screen",
                                        Choices({"windowed", "Windowed", "borderless",
                                                 "Borderless", "fullscreen", "Full Screen"})),
                              BoolRow("settings_overscan", "guest.overscan", "Overscan",
                                      "Fill the screen to its edges"),
                          }});
  if (g_configuration.desktop_dynamic_resolution) {
    auto& rows = out.back().rows;
    rows.insert(rows.begin() + 1,
        SelectRow(kDynamicResolutionRow, kRenderScaleMode, "Dynamic Res.",
                  "Quality targets 30 FPS, Performance 60 FPS, and Off uses the selected resolution.",
                  Choices({"off", "Off", "quality", "Quality", "performance", "Performance"})));
  }
  if (show_orientation) {
    auto& rows = out.back().rows;
    rows.insert(rows.end() - 1,
        SubmenuRow("settings_orientation_menu", "settings_orientation_screen", "Orientation",
                   "Set menu and gameplay orientation"));
  }
  if (g_configuration.mobile_video_modes) {
    auto& rows = out.back().rows;
    std::erase_if(rows, [](const Row& row) {
      return row.screen == "settings_resolution_screen" || row.screen == "settings_scale_screen";
    });
    if (g_configuration.video_vsync)
      rows.push_back(BoolRow("settings_vsync", "graphics.vsync", "V-Sync", "Prevent screen tearing"));
    rows.push_back(FpsLimitRow(true));
  }
  out.back().rows.push_back(SelectRow("settings_performance_overlay", "graphics.fps_counter",
                             "Overlay", "Show FPS, render and display resolutions, and memory usage",
                             Choices({"off", "Off", "top_right", "Top Right", "top_left", "Top Left",
                                      "bottom_right", "Bottom Right", "bottom_left", "Bottom Left"})));

  if (show_orientation) {
    out.push_back(PanelSpec{"settings_orientation_panel", "settings_orientation_screen",
        "settings_display_screen", MenuPanels(), {
        SelectRow("settings_interface_orientation", "graphics.interface_orientation", "Interface",
                  "Set menu orientation",
                  Choices({"landscape", "Landscape", "portrait", "Portrait"})),
        SelectRow("settings_gameplay_orientation", "graphics.gameplay_orientation", "Gameplay",
                  "Rotate gameplay and HUD",
                  Choices({"landscape", "Landscape", "portrait", "Portrait"})),
    }});
  }

  if (!g_configuration.mobile_video_modes) {
    out.push_back(PanelSpec{"settings_resolution_panel", "settings_resolution_screen",
        "settings_display_screen", MenuPanels(), {
        SelectRow("settings_interface_resolution", "graphics.interface_resolution", "Interface",
                  "Set menu detail (higher resolutions may require a restart)", Choices({"native", "Auto"})),
        SelectRow("settings_gameplay_resolution", "graphics.gameplay_resolution", "Gameplay",
                  "Set gameplay detail (higher resolutions may require a restart)", Choices({"native", "Auto"})),
        BoolRow("settings_force_16_by_9", "graphics.force_16_by_9", "Force 16:9",
                "Use 16:9 rendering proportions")}});
    if (!g_configuration.desktop_resolution_choices[0].empty()) {
      auto& rows = out.back().rows;
      std::vector<Row> forced;
      for (size_t i = 0; i < 2; ++i) {
        rows[i].forced_resolution_aspect = false;
        Row alternate = rows[i];
        alternate.original_symbol = alternate.symbol;
        alternate.symbol += "_16_by_9";
        alternate.forced_resolution_aspect = true;
        forced.push_back(std::move(alternate));
      }
      rows.insert(rows.begin() + 2, forced.begin(), forced.end());
    }
    PanelSpec scale_panel{"settings_scale_panel", "settings_scale_screen",
        "settings_display_screen", MenuPanels(), {
        SelectRow(kScaleModeRow, kRenderScaleMode, "Mode", "Choose a render scale policy",
                  Choices({"manual", "Manual", "quality", "Quality", "performance", "Performance"})),
        SelectRow(kInterfaceScale, "graphics.interface_render_scale", "Interface",
                  "Set menu render detail",
                  Choices({"720", "720p", "760", "760p", "800", "800p", "840", "840p", "880", "880p", "920", "920p", "960", "960p", "1000", "1000p", "1040", "1040p", "10", "1.0 (1080p)"}), false, "i:"),
        SelectRow(kGameplayScale, "graphics.gameplay_render_scale", "Gameplay",
                  "Set in-song render detail",
                  Choices({"720", "720p", "760", "760p", "800", "800p", "840", "840p", "880", "880p", "920", "920p", "960", "960p", "1000", "1000p", "1040", "1040p", "10", "1.0 (1080p)"}), false, "i:")},
        "../av_options/settings_scale.milo"};
    if (g_configuration.render_scales_in_display) {
      scale_panel.rows[1].label = "Interface Scale";
      scale_panel.rows[2].label = "Gameplay Scale";
      auto& display = *std::find_if(out.begin(), out.end(), [](const PanelSpec& panel) {
        return panel.screen == "settings_display_screen";
      });
      const auto submenu = std::find_if(display.rows.begin(), display.rows.end(), [](const Row& row) {
        return row.screen == "settings_scale_screen";
      });
      const auto position = display.rows.erase(submenu);
      display.rows.insert(position, scale_panel.rows.begin() + 1, scale_panel.rows.end());
      display.scene = std::move(scale_panel.scene);
    } else {
      out.push_back(std::move(scale_panel));
    }
  }

  // 3a-ii. Graphics: the render-path rows, with Depth of Field moved here from Gameplay and drawn
  // in the positive sense (`Depth of Field: On`), because that is what the provider variable
  // means when it is off.
  out.push_back(PanelSpec{"settings_graphics_panel", "settings_graphics_screen",
                          "settings_video_screen", MenuPanels(),
                          {
                              SelectRow("settings_aa", "graphics.anti_aliasing", "Anti-Aliasing",
                                        "Switching into or out of Native (2x) requires a restart",
                                        Choices({"none", "None", "native", "Native (2x)",
                                                 "fxaa", "FXAA", "fxaa_extreme", "FXAA Extreme"})),
                              SelectRow("settings_filtering", "graphics.filtering",
                                        "Texture Filtering",
                                        "Sharpen textures at a possible performance cost",
                                        Choices({"native", "Native", "none", "None", "1x", "1x",
                                                 "2x", "2x", "4x", "4x", "8x", "8x", "16x",
                                                 "16x"})),
                              InvertedBoolRow("settings_dof", "gameplay.disable_dof",
                                              "Depth of Field",
                                              "Blur distant scenery",
                                              true),
                              SelectRow("settings_renderer", "graphics.renderer", "Renderer", "Set graphics backend (restart required)", Choices({"d3d12", "D3D12", "vulkan", "Vulkan"})),
                          }});

  if (!g_configuration.mobile_video_modes) {
    out.back().rows.push_back(SubmenuRow("settings_framerate_menu", "settings_framerate_screen",
                                       "Framerate", "Adjust frame pacing"));
    out.push_back(PanelSpec{"settings_framerate_panel", "settings_framerate_screen",
        "settings_graphics_screen", MenuPanels(), {
        FpsLimitRow(),
        BoolRow("settings_vsync", "graphics.vsync", "V-Sync", "Prevent screen tearing"),
    }});
  }

  // Gameplay exposes the native HUD control in both versions; Ultimate adds
  // camera, speed, track and scenery controls on the same page.
  out.push_back(PanelSpec{"settings_gameplay_panel", "settings_gameplay_screen", "settings_general_screen",
                          MenuPanels(),
                          {
                              SelectRow("settings_camera", "gameplay.camera_angle", "Camera Angle",
                                        "",
                                        Choices({"default", "Default", "high", "High", "low",
                                                 "Low"}),
                                        true),
                              SelectRow("settings_speed", "gameplay.game_speed", "Game Speed",
                                        "",
                                        Choices({"100", "100%", "105", "105%", "110", "110%",
                                                 "115", "115%", "120", "120%", "125", "125%",
                                                 "130", "130%", "135", "135%", "140", "140%",
                                                 "145", "145%", "150", "150%"}),
                                        true, "i:"),
                              SubmenuRow("settings_hud", "settings_hud_screen", "HUD",
                                         "Choose which gameplay HUD elements to display"),
                              SubmenuRow("settings_tracks_menu", "settings_tracks_screen",
                                         "Tracks & Gems",
                                         "Set note timing and appearance"),
                              SubmenuRow("settings_plots", "settings_plots_screen",
                                         "Scenery",
                                         "Choose scenery behind the track", true),
                          }});

  out.push_back(PanelSpec{"settings_tracks_panel", "settings_tracks_screen",
                          "settings_gameplay_screen", MenuPanels(),
                          {
                              SubmenuRow("settings_note_precision", "settings_note_precision_screen",
                                         "Note Precision", "Adjust how forgiving note hits are"),
                              BoolRow("settings_wiggles", "gameplay.disable_random_wiggles",
                                      "Stop Track Wiggles",
                                      "Stop random track and note wobble",
                                      true),
                              SelectRow("settings_gems", "gameplay.gems", "Gems",
                                        "Choose note style",
                                        Choices({"default", "Default", "freq", "Freq", "amp2003",
                                                 "Amp 2003", "amp2016", "Amp 2016", "monkey",
                                                 "Monkey", "ulti", "Ulti", "x", "X", "bolt",
                                                 "Bolt"}),
                                        true),
                          }});
  PanelSpec note_precision{"settings_note_precision_panel", "settings_note_precision_screen",
                           "settings_tracks_screen", MenuPanels(), {
      ChooseRow("settings_note_precision_loose", "gameplay.note_precision", "loose",
                "Loose", "Allow earlier or later hits"),
      ChooseRow("settings_note_precision_default", "gameplay.note_precision", "default",
                "Default", "Use standard note timing"),
      ChooseRow("settings_note_precision_precise", "gameplay.note_precision", "precise",
                "Precise", "Require tighter timing"),
  }};
  for (Row& row : note_precision.rows) row.mark_selected = true;
  out.push_back(std::move(note_precision));

  // 4b. Plots & Skyboxes. Force Plot and Force Skybox are the payload's *boolean-with-submenu*
  // pair: each row toggles and opens a panel of choices. This build draws one select over the
  // payload's own tokens (plan §3.4), so the tokens below are placeholders that the boot replaces
  // with the inventory of the installed payload (`settings_payload.cpp`), while the token ⇄ position
  // translation lives with the adapter (`ultimate_adapter.h`'s `RowBinding::position_value`).
  // Never draw these two as booleans: a boolean cannot name a plot, and the commit could not spell
  // it - which is the installed-copy dead end the plan's P7 records.
  out.push_back(PanelSpec{"settings_plots_panel", "settings_plots_screen",
                          "settings_gameplay_screen", MenuPanels(),
                          {
                              BoolRow("settings_disable_plots", "gameplay.disable_plots",
                                      "Disable Plots",
                                      "Remove scenery behind the tracks, which can greatly improve performance", true),
                              SelectRow("settings_force_plot", "gameplay.forceplot", "Force Plot",
                                        "Override the song scenery",
                                        Choices({"off", "Off", "plot_a", "Plot A", "plot_b",
                                                 "Plot B"}),
                                        true),
                              SelectRow("settings_force_skybox", "gameplay.which_skybox",
                                        "Force Skybox",
                                        "Force a sky, or remove it entirely",
                                        Choices({"default", "Default", "none", "No Skybox",
                                                 "custom", "Custom"}),
                                        true),
                          }});

  // Interface: shortcut and library-tab visibility, with a separate page for prompts and labels.
  out.push_back(PanelSpec{"settings_interface_panel", "settings_interface_screen", "settings_general_screen", MenuPanels(), {
      SubmenuRow("settings_main_menu", "settings_main_menu_screen", "Main Menu", "Choose which main menu options to show"),
      SubmenuRow("settings_pause_menu", "settings_pause_menu_screen", "Pause Menu", "Customize the pause menu"),
      SubmenuRow("settings_music_library_store", "settings_music_library_store_screen", "Music Library & Store", "Library visibility and headers"),
      SubmenuRow("settings_labels_menu", "settings_labels_screen", "Settings Labels", "Choose whether and how to show captions like this one"),
      BoolRow("settings_offline", "interface.hide_offline_prompts", "Skip Offline Prompts", "Skip repeated offline mode warnings at startup"),
      BoolRow("settings_scrollbar_shortcuts", "interface.scrollbar_shortcuts", "Scrollbar Shortcuts",
              "Preview and jump to song groups when dragging the scrollbar")
  }});

  out.push_back(PanelSpec{"settings_labels_panel", "settings_labels_screen",
                          "settings_interface_screen", MenuPanels(), {
      ElementVisibilityRow("settings_labels", "interface.settings_labels", "Captions",
                           "Show captions like this one that describe settings"),
      SelectRow("settings_label_size", "interface.settings_label_size", "Size",
                "Choose the size of these captions",
                Choices({"normal", "Small", "big", "Normal", "biggest", "Big"}))
  }});

  out.push_back(PanelSpec{"settings_music_library_store_panel", "settings_music_library_store_screen",
                          "settings_interface_screen", MenuPanels(),
                          {
                              ElementVisibilityRow("settings_show_messages", "interface.show_messages", "Messages",
                                      "In-game messages about the project status"),
                              ElementVisibilityRow("settings_show_recommendations", "interface.show_recommendations",
                                      "Recommendations",
                                      "Song suggestions that used to include official store items. Partially defunct"),
                              ElementVisibilityRow("settings_show_currency", "interface.show_currency",
                                      "Coins & Blitz Cred",
                                      "Currency from the game's online features. Defunct"),
                          }});

  // 5a. HUD: one master visibility control and three groups by gameplay context.
  // Individual controls keep their provider semantics and original spelling (`show_steak`).
  out.push_back(PanelSpec{"settings_hud_panel", "settings_hud_screen",
                          "settings_gameplay_screen", MenuPanels(),
                          {
                              VisibilityRow("settings_hud_hide", "interface.hide_hud",
                                            "All HUD Elements",
                                            "Master toggle for hiding the entire gameplay HUD", true),
                              SubmenuRow("settings_hud_score", "settings_hud_score_screen",
                                         "Score Goals",
                                         "HUD elements about your score and stars"),
                              SubmenuRow("settings_hud_song", "settings_hud_song_screen",
                                         "Song Progress",
                                         "HUD elements that show how much time is left in the song", true),
                              SubmenuRow("settings_hud_feedback", "settings_hud_feedback_screen",
                                         "Player Feedback",
                                         "HUD elements about note streaks and input", true),
                          }});
  out.push_back(PanelSpec{"settings_hud_score_panel", "settings_hud_score_screen",
                          "settings_hud_screen", MenuPanels(),
                          {
                              ElementVisibilityRow("settings_hud_comparison", "interface.show_run_comparison",
                                                   "Run Comparison",
                                                   "Compare your current run with your previous score in real time"),
                              ElementVisibilityRow("settings_hud_gold", "interface.goldprogress",
                                                   "Gold Star Progress",
                                                   "Show how close you are to earning gold stars", true),
                              ElementVisibilityRow("settings_hud_pb", "interface.show_pb",
                                                   "Personal Best",
                                                   "", true),
                          }});
  out.push_back(PanelSpec{"settings_hud_song_panel", "settings_hud_song_screen",
                          "settings_hud_screen", MenuPanels(),
                          {
                              ElementVisibilityRow("settings_hud_progress", "interface.progressbar",
                                                   "Song Progress Bar",
                                                   "A long bar that fills as the song plays", true),
                              ElementVisibilityRow("settings_hud_timer", "interface.show_timer",
                                                   "Timer", "A small \"MM:SS / MM:SS\" label that shows song progress", true),
                          }});
  out.push_back(PanelSpec{"settings_hud_feedback_panel", "settings_hud_feedback_screen",
                          "settings_hud_screen", MenuPanels(),
                          {
                              ElementVisibilityRow("settings_hud_streak", "interface.show_steak",
                                                   "Note Streak", "Show how many notes you've hit in a row", true),
                              ElementVisibilityRow("settings_hud_input", "interface.input_viewer",
                                                   "Input Viewer", "Show live controller inputs", true),
                          }});

  // Stable shortcut pages also list entries that are hidden or unavailable this boot.
  out.push_back(PanelSpec{"settings_main_menu_panel", "settings_main_menu_screen", "settings_interface_screen", MenuPanels(), {
      ElementVisibilityRow("settings_dlc_refresh", "general.refresh_music_library", "Refresh Songs", "Rescan your DLC from the main menu without backing out"),
      VisibilityRow("settings_mm_download_content", "interface.hide_download_content", "Download Content", "Legacy Rock Band Blitz store. Defunct"),
      VisibilityRow("settings_mm_leaderboard", "interface.hidden_main_menu.splash_leaderboard", "Leaderboards", "Legacy Rock Band Blitz leaderboards. Defunct"),
      VisibilityRow("settings_mm_achievements", "interface.hidden_main_menu.splash_achievements", "Achievements", "A panel with all available achievements"),
      VisibilityRow("settings_mm_exit", "interface.hide_exit_game", "Exit Game", ""),
      VisibilityRow("settings_mm_upgrade", "interface.hidden_main_menu.splash_upgrade", "Unlock Full Game", "Legacy prompt to buy the full game. Defunct")
  }});

  out.push_back(PanelSpec{"settings_pause_menu_panel", "settings_pause_menu_screen",
                         "settings_interface_screen", MenuPanels(), {
      VisibilityRow("settings_pm_achievements", "interface.hide_pause_achievements", "Achievements",
                    "View earned achievements"),
      BoolRow("settings_pm_quick_restart", "interface.quick_restart", "Quick Restart",
              "Keep your power-ups"),
      VisibilityRow("settings_pm_exit", "interface.hide_pause_exit_game", "Exit Game",
                    "Close the game"),
  }});

  out.push_back(PanelSpec{"settings_menu_music_panel", "settings_menu_music_screen", "av_options_screen", MenuPanels(), {
      BoolRow("settings_dlc_menu_songs", "general.dlc_menu_songs", "Library Music", "Play music from your library in menus"),
      ElementVisibilityRow("settings_music_player", "interface.music_player", "Music Player", "See and switch the current song when library music is enabled"),
      BoolRow("settings_music_navigation", "interface.background_music_navigation", "Menu Music Navigation", "Switch or pause library or default music with your controller or keyboard"),
      ElementVisibilityRow("settings_play_current", "general.play_current_song", "Play Current Song", "Jump straight to the currently playing background song in your library")
  }});

  // The confirmation scene is copied from the installation under our own name, as with the menu.
  Row close = InfoRow("settings_close", "Close", "Close this message");
  close.kind = Kind::kClose;
  Row unhide_cancel = InfoRow("settings_unhide_songs_cancel", "Cancel", "");
  unhide_cancel.kind = Kind::kClose;
  Row unhide_confirm = InfoRow("settings_unhide_songs_confirm", "Unhide All", "");
  unhide_confirm.kind = Kind::kAction;
  unhide_confirm.setting = kUnhideSongsAction;
  out.push_back(PanelSpec{"settings_unhide_songs_confirm_panel", kUnhideSongsConfirmScreen,
                         kHiddenSongsScreen, MenuPanels(), {unhide_cancel, unhide_confirm},
                         "../pause/settings_confirmation.milo", kUnhideSongsMessage});
  if (!g_configuration.mobile_video_modes &&
      !g_configuration.hidden.contains("graphics.interface_render_scale")) {
    Row cancel = InfoRow("settings_render_scale_cancel", "Cancel", "");
    cancel.kind = Kind::kClose;
    Row apply = InfoRow("settings_render_scale_confirm", "Continue", "");
    apply.kind = Kind::kRenderScaleConfirm;
    out.push_back(PanelSpec{"settings_render_scale_warning_panel", kRenderScaleWarningScreen,
        g_configuration.render_scales_in_display ? "settings_display_screen" : "settings_scale_screen",
        MenuPanels(), {std::move(cancel), std::move(apply)},
        "../pause/settings_confirmation.milo", "settings_render_scale_warning"});
  }
  Row ignore = InfoRow("settings_ignore_restart", "Ignore and Continue",
                       "Apply saved changes on a later restart");
  ignore.kind = Kind::kClose;
  std::vector<Row> restart_rows{std::move(ignore)};
  if (!g_configuration.manual_restart) {
    Row restart = InfoRow("settings_restart_now", "Restart now", "Restart to apply saved changes");
    restart.kind = Kind::kRestart;
    restart_rows.push_back(std::move(restart));
  }
  out.push_back(PanelSpec{"settings_restart_panel", "settings_restart_screen", kRootScreen,
                         MenuPanels(), std::move(restart_rows), "../pause/settings_confirmation.milo",
                         "settings_restart_message"});
  Row restore_cancel = InfoRow("settings_restore_cancel", "Cancel", "");
  restore_cancel.kind = Kind::kClose;
  out.push_back(PanelSpec{"settings_restore_defaults_panel", "settings_restore_defaults_screen",
                          "settings_general_screen", MenuPanels(), {
      SubmenuRow("settings_restore_recommended", "settings_restore_recommended_screen", "Recommended Settings", "Restore your settings to the defaults"),
      SubmenuRow("settings_restore_vanilla", "settings_restore_vanilla_screen", "Vanilla Settings", "Use settings that give you the closest experience to vanilla Rock Band Blitz")
  }});
  for (const char* profile : {"recommended", "vanilla"}) {
    const std::string base = std::string("settings_restore_") + profile;
    Row apply = InfoRow((base + "_confirm").c_str(), "Apply Settings", "");
    apply.kind = Kind::kRestoreDefaultsApply;
    apply.setting = base;
    out.push_back(PanelSpec{base + "_panel", base + "_screen", "settings_restore_defaults_screen",
                            MenuPanels(), {restore_cancel, apply}, "../pause/settings_confirmation.milo", base + "_message"});
  }
  Row display_revert = InfoRow("settings_display_revert", "Revert",
                               "Restore the previous window mode");
  display_revert.kind = Kind::kDisplayRevert;
  Row display_keep = InfoRow("settings_display_keep", "Keep",
                             "Save this window mode");
  display_keep.kind = Kind::kDisplayKeep;
  out.push_back(PanelSpec{"settings_display_confirm_panel", "settings_display_confirm_screen",
                          "settings_display_screen", MenuPanels(), {display_revert, display_keep},
                          "../pause/settings_confirmation.milo", "settings_display_confirm_message"});
  out.push_back(PanelSpec{"settings_save_error_panel", "settings_save_error_screen", kRootScreen,
                         MenuPanels(), {close}, "../pause/settings_confirmation.milo",
                         "settings_save_error_message",
                         {// The default text is the I/O one, which is what the not-writable token says.
                          {"provider", "settings_save_error_provider"},
                          {"conflict", "settings_save_error_conflict"},
                          {"other", "settings_save_error_other"}}});
  Row achievements = InfoRow("settings_earn_achievements", "Unlock",
                             "Grant online awards permanently");
  achievements.kind = Kind::kAchievements;
  out.push_back(PanelSpec{"settings_achievements_confirm_panel", "settings_achievements_confirm_screen", "settings_achievements_screen",
                         MenuPanels(), {close, achievements}, "../pause/settings_confirmation.milo",
                         "settings_achievements_message"});

  Row linked_cancel = InfoRow("settings_linked_cancel", "Cancel", "Keep the current settings");
  linked_cancel.kind = Kind::kLinkedCancel;
  Row linked_confirm = InfoRow("settings_linked_confirm", "Confirm", "Save this and related settings");
  linked_confirm.kind = Kind::kLinkedConfirm;
  PanelSpec linked{"settings_linked_panel", "settings_linked_screen", kRootScreen,
                   MenuPanels(), {linked_cancel, linked_confirm},
                   "../pause/settings_confirmation.milo", "settings_linked_message"};
  linked.message_query = "linked.prompt";
  for (const auto& prompt : settings::dependencies::Prompts())
    linked.message_by_reason.emplace_back(prompt.key, "settings_linked_" + SymbolToken(prompt.key));
  out.push_back(std::move(linked));

  for (auto& panel : out) {
    std::erase_if(panel.rows, [locale](Row& row) {
#if defined(RB_BLITZ_IOS)
      // Overscan belongs to the retail guest, so it has no native schema descriptor to hide.
      if (row.setting == "guest.overscan") return true;
#endif
      if (g_configuration.hidden.contains(row.setting)) return true;
      if (row.setting == "general.unlock_powerups" && !g_configuration.offline_powerups_eligible)
        return true;
      if (row.symbol == kScaleModeRow &&
          g_configuration.hidden.contains("graphics.interface_render_scale")) return true;
      if (const auto available = g_configuration.availability.find(row.setting);
          available != g_configuration.availability.end()) {
        row.description = std::string(localization::Text(locale, "recomp.settings.state.unavailable")) +
                          std::string(localization::Text(locale, "recomp.settings.value_separator")) +
                          available->second;
      }
      if (row.setting == "interface.hidden_main_menu.splash_upgrade" && !g_configuration.trial_mode) {
        row.kind = Kind::kInfo;
        row.label = "Unlock Full Game";
        row.display_state = "unavailable";
      }
      if (row.setting == "interface.hide_download_content" && g_configuration.trial_mode) {
        row.kind = Kind::kInfo;
        row.label = "Download Content";
        row.display_state = "unavailable";
      }
      if (row.setting == "general.unlock_online_achievements") {
        row.kind = Kind::kSubmenu;
        row.screen = "settings_achievements_confirm_screen";
      }
      const auto choices = g_configuration.choices.find(row.setting);
      if (row.forced_resolution_aspect.has_value()) {
        row.choices.clear();
        for (const auto& [token, label] :
             g_configuration.desktop_resolution_choices[*row.forced_resolution_aspect])
          row.choices.push_back({token, label});
      } else if (choices != g_configuration.choices.end()) {
        if (row.kind == Kind::kSelect) {
          row.choices.clear();
          for (const auto& [token, label] : choices->second) row.choices.push_back({token, label});
          if (row.choices.empty()) {
            row.kind = Kind::kInfo;
            row.display_state = "unavailable";
          } else if (row.setting == kRendererRowSetting && row.choices.size() < 2) {
            // Owner decision, 2026-10-14: the Renderer row is drawn only when there is a backend to
            // choose between. One entry means a plugin built with a single backend or a machine
            // without a Vulkan loader - there is nothing to pick, and "Renderer: Unavailable" would
            // read as a failure rather than as "this is the only way it can render". The boot still
            // says what was offered (`settings_menu: Renderer offers N: ...`,
            // src/hooks/settings_payload.cpp), so a packaging fault that ships a one-backend plugin
            // is still visible in the log even though the row is gone.
            return true;
          }
        } else if (row.kind == Kind::kChoose) {
          return std::none_of(choices->second.begin(), choices->second.end(),
                             [&](const auto& c) { return c.first == row.choices.front().token; });
        }
      }
      const auto disabled = g_configuration.disabled.find(row.setting);
      if (disabled != g_configuration.disabled.end()) {
        row.kind = Kind::kInfo;
        if (disabled->second == "External") {
          row.display_state = "external";
        } else {
          row.label += ": " + disabled->second;
        }
      }
      return false;
    });
  }
  // Release policies can remove every row in a group (Display on iOS, for example).
  // Prune links to empty authored groups, including parents emptied by that pruning.
  bool removed_group;
  do {
    removed_group = false;
    for (auto& panel : out) {
      const auto count = std::erase_if(panel.rows, [&](const auto& row) {
        if (row.kind != Kind::kSubmenu) return false;
        const auto target = std::find_if(out.begin(), out.end(), [&](const auto& candidate) {
          return candidate.screen == row.screen;
        });
        return target != out.end() && target->rows.empty();
      });
      removed_group = removed_group || count != 0;
    }
  } while (removed_group);
  // Background Music Play is always discoverable. The navigation switch gates
  // runtime commands (P2), not the row/page or its in-song twin.
  for (PanelSpec& panel : out) {
    const std::string key = "settings_title_" + SymbolToken(panel.name);
    if (panel.title.empty())
      panel.title = localization::Find(locale, "recomp.settings.guest." + key);
    if (!panel.title.empty()) panel.title_key = key;
  }
  // Installed layout catalogs can grow beyond one page. Reserve the sixth row for
  // navigation so even user-provided catalogs respect the six-entry limit.
  std::vector<PanelSpec> continuations;
  for (auto& panel : out) {
    if (panel.rows.size() <= 6) continue;
    auto remaining = std::move(panel.rows);
    const std::string stem = panel.name.substr(0, panel.name.size() - 6);
    std::string previous = panel.screen;
    for (size_t offset = 0, page = 0; offset < remaining.size(); ++page) {
      const bool more = remaining.size() - offset > 6;
      const size_t count = more ? 5 : remaining.size() - offset;
      PanelSpec part = panel;
      if (page) {
        part.name = stem + "_page_" + std::to_string(page + 1) + "_panel";
        part.screen = stem + "_page_" + std::to_string(page + 1) + "_screen";
        part.back = previous;
      }
      part.rows.assign(remaining.begin() + offset, remaining.begin() + offset + count);
      offset += count;
      if (more) {
        const std::string next = stem + "_page_" + std::to_string(page + 2);
        const char* caption = panel.screen.starts_with("settings_layout_")
            ? "" : "Show more options in this category";
        part.rows.push_back(SubmenuRow((next + "_next").c_str(), (next + "_screen").c_str(),
                                      "More...", caption));
      }
      previous = part.screen;
      if (page == 0) panel.rows = std::move(part.rows);
      else continuations.push_back(std::move(part));
    }
  }
  out.insert(out.end(), std::make_move_iterator(continuations.begin()),
             std::make_move_iterator(continuations.end()));
  return out;
}

// ------------------------------------------------------------------------------------------------
// The in-song context
// ------------------------------------------------------------------------------------------------
// Retail's own convention, read out of the shipped records rather than invented:
//
//   av_options_screen       {panels shell_music_panel menu_cache_panel background_night_panel av_options_panel}
//   av_options_pause_screen {panels game_panel pause_panel background_night_panel av_options_panel}
//   pause_credits_screen    {panels game_panel pause_panel game_fade_out_panel background_night_panel credits_panel}
//   controller_config_pause_screen  {panels game_panel pause_panel game_fade_out_panel
//                                            background_night_panel controller_config_panel}
//
// So an in-song page keeps the running game, the pause panel and the night background on screen,
// and its back target is `game_screen`. One panel is *shared* between the two contexts when its
// bodies never name a destination (`av_options_panel` leaves through
// `{ui goto_screen {{ui current_screen} get back_screen}}`, which is context-free). Ours name
// destinations, because a submenu has to, so each panel gets an in-song twin whose bodies point at
// the in-song twins below it.
//
// `PauseScreen` / `PausePanel` are public (they are declared in the header) and defined with the
// rest of the public surface below.

// Where a row's destination lives in the in-song context. Ours have twins by construction; a retail
// screen's twin is the one retail already ships, and the four that exist are named here.
// `cal_welcome_screen` is deliberately absent: retail's own in-song calibration route goes through
// `pause_confirm_quit_song_screen` and is driven by retail's own case, which the merge leaves alone.
std::vector<PanelSpec> InSongPanels() {
  std::vector<PanelSpec> out = AllPanels();
  for (PanelSpec& panel : out) {
    panel.name = PausePanel(panel.name);
    panel.screen = PauseScreen(panel.screen);
    // "splash_screen" is the main-menu context's way out; every other back target of ours is a
    // page of ours and has an in-song twin. A *retail* screen keeps its name: the store screen is
    // only ever entered from the main menu, so a `store_menu_pause_screen` would be a name no
    // record declares (measured by `TestEveryDestinationExists` when the rule did suffix it).
    if (panel.back == "splash_screen") {
      panel.back = "game_screen";
    } else if (panel.back == "av_options_screen") {
      panel.back = "av_options_pause_screen";
    } else if (panel.back.rfind("settings_", 0) == 0) {
      panel.back = PauseScreen(panel.back);
    }
    panel.scene = panel.scene == "../av_options/settings_scale.milo"
        ? "../av_options/settings_scale_pause.milo" : panel.message.empty()
        ? kPauseSceneName
        : "../pause/settings_confirmation_pause.milo";
    panel.panels = PausePanels();
    for (Row& row : panel.rows) {
      if (row.screen == "cal_welcome_screen") row.kind = Kind::kCalibration;
      row.screen = InSongDestination(row.screen);
    }
  }
  return out;
}

// The five symbols retail's `pause_panel`'s `{enter}` fills its inline list with, in retail's order.
// The merge refuses a record that no longer holds exactly these, so a changed retail record is
// reported rather than half-rewritten.
std::vector<std::string> RetailPauseRows() {
  return {"pause_tutorial", "pause_controls", "calibration", "audio_video_options", "credits"};
}

// `{do {options.lst set_data (a b c)} {options.lst set_selected 0}}` - the pair `FillStatements`
// emits above, wrapped in one command so it can be an `if_else` branch (each branch is a single
// command). The selection statement is not optional, and P5b-r2 measured that this is what the
// inline pause list needs as much as our own panels do: a list keeps its *selected* symbol across a
// `set_data`, so a fill that does not place the selection leaves the list dispatching a row that is
// no longer in it - the press then matches no case in the panel's switch and the pause menu closes
// instead of opening the row (measured: no case marker fired, no page entered).
Node FillList(const std::vector<std::string>& rows) {
  std::vector<Node> symbols;
  for (const std::string& row : rows) {
    symbols.push_back(Sym(row));
  }
  return Cmd({Sym("do"), Cmd({Sym(kListName), Sym("set_data"), Arr(std::move(symbols))}),
              Cmd({Sym(kListName), Sym("set_selected"), Node::Int(0)})});
}

// ------------------------------------------------------------------------------------------------
// The generator
// ------------------------------------------------------------------------------------------------

// A stable, symbol-safe spelling of a choice token, so `graphics.resolution`'s `1920x1080` names a
// row symbol the locale can key on. Only the characters DTA identifiers already use are kept.
std::string SymbolToken(const std::string_view token) {
  std::string out;
  for (const char c : token) {
    out.push_back((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') ||
                          c == '_' || c == '-'
                      ? c
                      : '_');
  }
  return out;
}

// The symbols this row can contribute to its list, in the order they appear in the literal array.
// A boolean contributes its pair *adjacent*, so that dropping one leaves the other in the row's
// position.
std::vector<std::string> RowSymbols(const Row& row) {
  if (row.mark_selected) return {row.symbol + "_selected", row.symbol};
  switch (row.kind) {
    case Kind::kBool:
    case Kind::kStateAction:
      return {row.symbol + "_on", row.symbol + "_off"};
    case Kind::kSelect: {
      std::vector<std::string> out;
      for (const Choice& choice : row.choices) {
        out.push_back(row.symbol + "_" + SymbolToken(choice.token));
      }
      return out;
    }
    default:
      return {row.symbol};
  }
}

// The wire spelling of one choice: `t:<token>` for an enum, a resolution or a provider symbol,
// `i:<n>` for a count.
std::string WireValue(const Row& row, const std::string_view token) {
  return std::string(row.prefix) + std::string(token);
}

std::string ChoiceQuery(const Row& row, const Choice& choice) {
  return Path("snapshot", row.setting, WireValue(row, choice.token));
}

std::string ChoiceSet(const Row& row, const Choice& choice) {
  return Path("set", row.setting == "controller.scheme" ? "controller.layout_choice" : row.setting,
              WireValue(row, choice.token));
}

// `is this setting currently true?` - the read half of a boolean row.
std::string QueryPath(const Row& row) {
  return Path("snapshot", row.setting, "b:1");
}

// `set this setting to <value>` - the write half.
std::string SetPath(const Row& row, const std::string_view value) {
  return Path("set", row.setting, value);
}

// `{remove_elem rows <symbol>}` - the only array primitive this surface uses (both retail panels
// that build a row list use it).
Node Drop(const std::string_view symbol) {
  return Cmd({Sym("remove_elem"), Var("rows"), Sym(symbol)});
}

Node DropAll(const std::vector<std::string>& symbols) {
  std::vector<Node> kids = {Sym("do")};
  for (const std::string& symbol : symbols) {
    kids.push_back(Drop(symbol));
  }
  return Cmd(std::move(kids));
}

// The trial command is owned by the page that contains the selected provider row. The selected
// symbol still names the edited row immediately after commit, before populate_menu changes the
// list. The pause page admits only rows whose provider consumer is read after resume.
bool HasUltimateBinding(const PanelSpec& panel) {
  return std::any_of(panel.rows.begin(), panel.rows.end(), [](const Row& row) {
    const auto* binding = settings::ultimate_adapter::BindingForToken(row.setting);
    return binding != nullptr &&
           (!g_emitting_pause || settings::ultimate_runtime::CanTrialDuringSong(*binding));
  });
}

Node UltimateTrialMember(const PanelSpec& panel) {
  std::vector<Node> cases = {Sym("switch"), Cmd({Sym(kList), Sym("selected_sym")})};
  for (const Row& row : panel.rows) {
    const auto* binding = settings::ultimate_adapter::BindingForToken(row.setting);
    if (binding == nullptr ||
        (g_emitting_pause && !settings::ultimate_runtime::CanTrialDuringSong(*binding))) continue;
    for (const std::string& symbol : RowSymbols(row)) {
      cases.push_back(Arr({Sym(symbol), settings::ultimate_runtime::GuestAssignmentFor(*binding)}));
    }
  }
  return Arr({Sym("apply_ultimate_value"),
              Cmd({Sym("if"), Cmd({Sym("file_exists"), Str(kUltimateTrialQuery)}),
                   Cmd(std::move(cases))})});
}

Node UltimateTrialSuccess(const Row& row, bool suppress_help) {
  const auto keep_selection = Cmd({Sym("set"), Var("rbbz_settings_index"),
                                   Cmd({Sym(kList), Sym("selected_pos")})});
  const auto help = HelpWrite(suppress_help ? std::string_view{} : row.symbol);
  const auto* binding = settings::ultimate_adapter::BindingForToken(row.setting);
  namespace ultimate = settings::ultimate_runtime;
  if (binding && ultimate::IsHudBinding(*binding)) {
    const auto receipt = Cmd({Sym("file_exists"), Str(ultimate::HudAppliedPath(binding->token))});
    const auto refresh = g_emitting_pause
        ? Cmd({Sym("if"), Cmd({Sym("game_screen"), Sym(ultimate::kHudRefreshMethod)}), receipt})
        : receipt;
    auto assignment = ultimate::GuestAssignmentFor(*binding);
    Node old = std::move(assignment.kids[2]);
    assignment.kids[2] = Cmd({Sym("do"), std::move(old), refresh});
    const auto fallback = (!g_emitting_pause || ultimate::CanTrialDuringSong(*binding))
        ? Cmd({Var("this"), Sym("apply_ultimate_value")}) : Node::Int(0);
    return Cmd({Sym("do"),
                Cmd({Sym("if_else"), Cmd({Sym("file_exists"), Str(ultimate::kHudRouteQuery)}),
                     std::move(assignment), fallback}),
                keep_selection, Cmd({Var("this"), Sym("populate_menu")}), help});
  }
  if (binding == nullptr ||
      (g_emitting_pause && !settings::ultimate_runtime::CanTrialDuringSong(*binding))) {
    return Cmd({Sym("do"), keep_selection, Cmd({Var("this"), Sym("populate_menu")}),
                help});
  }
  return Cmd({Sym("do"), Cmd({Var("this"), Sym("apply_ultimate_value")}),
              keep_selection, Cmd({Var("this"), Sym("populate_menu")}), help});
}

// `populate_menu`: build the row array, drop what does not apply, then fill the list.
//
//   `{var rows {array (<every symbol>)} }`   - the literal array holds both spellings of every
//                                              boolean, adjacent, plus every choice of every
//                                              select;
//   `{if {! <gate>} {do {remove_elem ...}}}` - a provider-hidden row (and its whole screen) goes;
//   `{if_else <query> <drop off> <drop on>}` - a boolean keeps the spelling that matches;
//   `{if {! <choice query>} <drop choice>}`  - a select drops every choice that is not current,
//   `{if <choice query> <drop first>}`         and the first choice is the default that stays when
//                                              the store holds no value yet.
// These pages have a fixed row order and receive their text at every population. All consumers
// of their selection use the same index; runtime text is never used as an action identifier.
bool LiveBindingRows(const PanelSpec& panel) {
  return std::any_of(panel.rows.begin(), panel.rows.end(), [](const Row& row) {
    return row.kind == Kind::kBindingSubmenu && profile::ParseInputRowToken(row.setting).valid();
  });
}

bool HasLanguageSelector(const PanelSpec& panel) {
  return std::ranges::any_of(panel.rows, [](const Row& row) {
    return row.setting == "general.language";
  });
}

Node SetPageTitle(const PanelSpec& panel) {
  return Cmd({Sym("header.lbl"), Sym("set"), Sym("text_token"), Sym(panel.title_key)});
}

Node FilterBooleanRow(const Row& row) {
  const auto query = row.inverted ? Path("snapshot", row.setting, "b:0") : QueryPath(row);
  const auto enabled = row.setting == "guest.overscan"
      ? Cmd({Sym("console_data"), Sym("get_overscan_enabled")})
      : Cmd({Sym("file_exists"), Str(query)});
  return Cmd({Sym("if_else"), enabled, Drop(row.symbol + "_off"), Drop(row.symbol + "_on")});
}

Node PopulateMenu(const PanelSpec& panel) {
  std::vector<Node> body;

  if (LiveBindingRows(panel)) {
    body.push_back(
        Arr({Var("rows"), Cmd({Sym("read_file"), Str("rbbz-settings/text/" + panel.name)})}));
    if (HasLanguageSelector(panel)) body.push_back(SetPageTitle(panel));
    for (Node& statement : FillStatements()) body.push_back(std::move(statement));
    body.insert(body.begin(), Sym("do"));
    return Arr({Sym("populate_menu"), Cmd(std::move(body))});
  }

  std::vector<Node> literal;
  for (const Row& row : panel.rows) {
    for (const std::string& symbol : RowSymbols(row)) {
      literal.push_back(Sym(symbol));
    }
  }
  // `{var rows {array (...)}}` - and the tag matters. This compiler encodes a **declaration** as an
  // *array* whose first child is the var (`<array>[var rows]<command>{array ...}`), while a
  // `<command>` whose first child is a var is an *expression* that reads one (that is what
  // `{this populate_menu}` is). Emitting the declaration as a command compiles, parses, recompiles
  // byte for byte, and then crashes the guest on entry with `read of guest 0x00000008` - measured.
  // `TestDoTakesStatementsDirectly` pins the shape.
  body.push_back(Arr({Var("rows"), Cmd({Sym("array"), Arr(std::move(literal))})}));
  if (HasResolutionBasisChoices(panel)) {
    // The guest's `do` binds local declarations before its runnable statements.
    const auto forced = Var("resolution_basis");
    body.push_back(Arr({forced, Cmd({Sym("file_exists"), Str(kForcedResolutionProfileQuery)})}));
    body.push_back(Cmd({Var("this"), Sym("set"), Sym(kResolutionBasisProperty), forced}));
    for (const Row& row : panel.rows) {
      if (!row.forced_resolution_aspect.has_value()) continue;
      const auto hide = *row.forced_resolution_aspect ? Cmd({Sym("!"), forced}) : forced;
      body.push_back(Cmd({Sym("if"), hide, DropAll(RowSymbols(row))}));
    }
  }

  // The guest binds only the leading local declarations of a do block.
  if (HasLanguageSelector(panel)) body.push_back(SetPageTitle(panel));

  std::vector<std::string> hidden;
  std::vector<std::string> manual_layout_rows;
  for (const Row& row : panel.rows) {
    if (panel.name.starts_with("settings_controller_layout_") && row.kind == Kind::kSubmenu)
      manual_layout_rows.push_back(row.symbol);
    if (row.setting == kInvertFaceButtons) {
      const auto symbols = RowSymbols(row);
      manual_layout_rows.insert(manual_layout_rows.end(), symbols.begin(), symbols.end());
    }
    if (!row.provider_only) {
      continue;
    }
    for (const std::string& symbol : RowSymbols(row)) {
      hidden.push_back(symbol);
    }
  }
  if (!hidden.empty()) {
    body.push_back(Cmd({Sym("if"), Cmd({Sym("!"), Cmd({Sym("file_exists"), Str(kProviderQuery)})}),
                        DropAll(hidden)}));
  }
  if (!manual_layout_rows.empty()) {
    body.push_back(Cmd({Sym("if"), Cmd({Sym("!"), Cmd({Sym("file_exists"),
                        Str(Path("snapshot", kControllerLayoutMode, "t:manual"))})}),
                        DropAll(manual_layout_rows)}));
  }

  for (const Row& row : panel.rows) {
    if (row.kind == Kind::kBool || row.kind == Kind::kStateAction) {
      body.push_back(FilterBooleanRow(row));
    } else if (row.kind == Kind::kSelect) {
      if (row.symbol == "settings_fps_limit" || row.symbol == "settings_performance_overlay" ||
          row.symbol == kDynamicResolutionRow || row.symbol == "settings_video_mode") {
        const auto symbols = RowSymbols(row);
        if (symbols.size() <= 1) continue;
        const auto keep = [&](size_t index) {
          auto others = symbols;
          others.erase(others.begin() + index);
          return DropAll(others);
        };
        // Keep exactly one row even if the settings snapshot changes while
        // the guest queries the choices. Read each choice at most once.
        auto select = keep(0);
        for (size_t i = symbols.size() - 1; i > 0; --i)
          select = Cmd({Sym("if_else"), Cmd({Sym("file_exists"), Str(ChoiceQuery(row, row.choices[i]))}),
                        keep(i), std::move(select)});
        body.push_back(std::move(select));
        continue;
      }
      for (size_t i = 1; i < row.choices.size(); ++i) {
        body.push_back(Cmd({Sym("if"), Cmd({Sym("!"), Cmd({Sym("file_exists"),
                                                           Str(ChoiceQuery(row, row.choices[i]))})}),
                            Drop(row.symbol + "_" + SymbolToken(row.choices[i].token))}));
      }
      for (size_t i = 1; i < row.choices.size(); ++i) {
        body.push_back(Cmd({Sym("if"), Cmd({Sym("file_exists"), Str(ChoiceQuery(row, row.choices[i]))}),
                            Drop(row.symbol + "_" + SymbolToken(row.choices[0].token))}));
      }
    } else if (row.mark_selected) {
      body.push_back(Cmd({Sym("if_else"),
                          Cmd({Sym("file_exists"), Str(ChoiceQuery(row, row.choices.front()))}),
                          Drop(row.symbol), Drop(row.symbol + "_selected")}));
    }
  }
  for (Node& statement : FillStatements()) {
    body.push_back(std::move(statement));
  }
  // The statements have to be `do`'s *direct* children - `{do <stmt> <stmt> ...}`. Handing `do` a
  // single array of statements instead compiles and parses, and then silently does nothing, which
  // is exactly how a screen can open with an empty list (measured: the merged root drew its title
  // and no rows at all). `TestEveryDoHasStatements` pins it.
  std::vector<Node> sequence = {Sym("do")};
  for (Node& statement : body) {
    sequence.push_back(std::move(statement));
  }
  return Arr({Sym("populate_menu"), Cmd(std::move(sequence))});
}

// `{<list>.lst set_data {var rows}}` is in FillStatements; this builds the whole `{do ...}`.

// The `select_row` case for one row: what Confirm (or Start) does on it.
//
// A commit that needs a restart does **not** open the restart screen here (owner decision,
// 2026-10-13): the change is already durable, and the prompt is asked once, when the player leaves
// the merged root (see `ButtonCases`). A commit that *failed* still reports itself, because a
// setting that did not save must not look saved.
Node CommitResult(const bool pause, Node success) {
  const auto destination = [&](const char* name) { return pause ? PauseScreen(name) : std::string(name); };
  return Cmd({Sym("if_else"), Cmd({Sym("file_exists"), Str(Path("snapshot", "commit.ok", "b:1"))}),
              std::move(success), EnterScreen(destination("settings_save_error_screen"))});
}

Node PreviewDisplayChoice(const Choice& choice, const bool pause) {
  const std::string destination = pause ? PauseScreen("settings_display_confirm_screen")
                                        : "settings_display_confirm_screen";
  return Cmd({Sym("do"), Write(Path("invoke", "display.preview." + choice.token, "-")),
              Cmd({Sym("if_else"),
                   Cmd({Sym("file_exists"), Str(Path("snapshot", "display.preview_active", "b:1"))}),
                   EnterScreen(destination),
                   Cmd({Sym("pause.lbl"), Sym("set_token_fmt"),
                        Sym("settings_display_preview_error")})})});
}

// Linked edits are previews until the player confirms. Ordinary settings keep their usual
// immediate commit. The native Audio page uses this same route as generated settings pages.
Node ChangeSetting(const std::string_view setting, const std::string_view value,
                   const bool pause, Node success) {
  const bool linked = settings::dependencies::Contains(setting);
  const auto commit_request = setting == "general.unlock_all"
      ? Cmd({Sym("if_else"), Cmd({Sym("is_online")}),
             Write(settings::ultimate_runtime::kUnlockAllCommitOnline),
             Write(settings::ultimate_runtime::kUnlockAllCommitOffline)})
      : Write(Path("commit", "-", "-"));
  const Node commit = Cmd({Sym("do"), commit_request, CommitResult(pause, std::move(success))});
  return Cmd({Sym("do"), Write(Path("set", linked ? "linked." + std::string(setting) : std::string(setting), value)),
      linked ? Cmd({Sym("if_else"),
                    Cmd({Sym("file_exists"), Str(Path("snapshot", "linked.pending", "b:1"))}),
                    EnterScreen(pause ? PauseScreen("settings_linked_screen") : "settings_linked_screen"),
                    commit}) : commit});
}

std::string ScaleApplicationQuery(std::string_view field, std::string_view setting,
                                  std::string_view value) {
  return Path("snapshot", "application." + std::string(field) + "." + std::string(setting), value);
}

std::string ScaleRiskQuery(const Row& row, const Choice& choice) {
  return Path("snapshot", "render_scale.risk." + row.setting, WireValue(row, choice.token));
}

std::string ScaleWarningAcknowledged(std::string_view row) {
  return "rbbz_scale_ack_" + std::string(row);
}

bool IsScaleProfileRow(const Row& row) {
  return row.symbol == kInterfaceScale || row.symbol == kGameplayScale;
}

uint32_t ScaleWarningCategory(std::string_view row) {
  if (row == kInterfaceScale) return 1;
  if (row == kGameplayScale) return 2;
  return 3;
}

Node AcknowledgeScaleWarning() {
  std::vector<Node> cases{Sym("switch"), Var(kRenderScaleWarningRow)};
  for (const auto* row : {kInterfaceScale, kGameplayScale, kScaleModeRow}) {
    cases.push_back(Arr({Node::Int(ScaleWarningCategory(row)),
                         Cmd({Sym("set"), Var(ScaleWarningAcknowledged(row)), Sym("TRUE")})}));
  }
  return Cmd(std::move(cases));
}

// The index of the choice a select row's symbol stands for. A select contributes one symbol per
// choice (`<row>_<token>`), so the symbol is the whole identity a press carries back to us.
size_t ChoiceIndexForSymbol(const Row& row, const std::string_view symbol) {
  for (size_t i = 0; i < row.choices.size(); ++i) {
    if (symbol == row.symbol + "_" + SymbolToken(row.choices[i].token)) {
      return i;
    }
  }
  return 0;
}

Node RowCase(const Row& row, const std::string_view symbol, bool suppress_help) {
  switch (row.kind) {
    case Kind::kBool: {
      if (row.setting == "guest.overscan") {
        return Arr({Sym(symbol),
                    Cmd({Sym("console_data"), Sym("set_overscan_enabled"),
                         Cmd({Sym("!"), Cmd({Sym("console_data"), Sym("get_overscan_enabled")})})}),
                    Cmd({Var("this"), Sym("populate_menu")})});
      }
      const bool is_on = symbol == std::string(row.symbol) + "_on";
      // A normal row writes the opposite of what it showed; an inverted one (`Depth of Field`)
      // shows `On` while its setting is *false*, so it writes the opposite of that.
      const bool write_on_value = is_on != row.inverted;
      return Arr({Sym(symbol), ChangeSetting(row.setting, write_on_value ? "b:0" : "b:1",
                  g_emitting_pause, UltimateTrialSuccess(row, suppress_help))});
    }
    case Kind::kSelect: {
      // Confirm advances to the **next** choice and wraps at the last one: a horizontal selector
      // steps with A, which is the interaction the owner asked for after using the staged version.
      const size_t index = ChoiceIndexForSymbol(row, symbol);
      const size_t next = (index + 1) % row.choices.size();
      if (row.setting == "graphics.display")
        return Arr({Sym(symbol), PreviewDisplayChoice(row.choices[next], g_emitting_pause)});
      if (row.symbol == kDynamicResolutionRow)
        return Arr({Sym(symbol), Cmd({Sym("if"), Cmd({Sym("file_exists"), Str(kDesktopAdaptiveQuery)}),
            Cmd({Sym("do"), Write(ChoiceSet(row, row.choices[next])), Write(Path("commit", "-", "-")),
                 CommitResult(g_emitting_pause, UltimateTrialSuccess(row, suppress_help))})})});
      return Arr({Sym(symbol), Write(ChoiceSet(row, row.choices[next])),
                  Write(Path("commit", "-", "-")),
                  CommitResult(g_emitting_pause, UltimateTrialSuccess(row, suppress_help))});
    }
    case Kind::kSubmenu:
      return Arr({Sym(symbol), EnterScreen(row.screen)});
    case Kind::kBindingSubmenu:
      // The index identifies this binding independently of its current input text.
      return Arr({Sym(symbol), EnterScreen(row.screen)});
    case Kind::kStateAction: {
      if (symbol != std::string(row.symbol) + "_on") {
        return Arr({Sym(symbol), Cmd({Var("this"), Sym("populate_menu")})});
      }
      if (!row.screen.empty()) return Arr({Sym(symbol), EnterScreen(row.screen)});
      return Arr({Sym(symbol), Write(row.path), Write(Path("commit", "-", "-")),
                  CommitResult(g_emitting_pause, Cmd({Var("this"), Sym("populate_menu")}))});
    }
    case Kind::kPathAction:
      // D9: one symbol, always the label - the press writes and commits, then the list redraws so
      // the rows that reset restore their own states in place.
      if (!row.secondary_path.empty()) {
        return Arr({Sym(symbol), Write(row.path), Write(row.secondary_path),
                    Write(Path("commit", "-", "-")),
                    CommitResult(g_emitting_pause, Cmd({Var("this"), Sym("populate_menu")}))});
      }
      return Arr({Sym(symbol), Write(row.path), Write(Path("commit", "-", "-")),
                  CommitResult(g_emitting_pause, Cmd({Var("this"), Sym("populate_menu")}))});
    case Kind::kCapture:
      return Arr({Sym(symbol), Write(row.path), EnterScreen(row.screen)});
    case Kind::kChoose:
      if (row.setting == "controller.scheme")
        return Arr({Sym(symbol), Write(ChoiceSet(row, row.choices.front())),
                    Cmd({Sym("if_else"),
                         Cmd({Sym("file_exists"), Str(Path("snapshot", "controller.face_order_pending", "b:1"))}),
                         EnterScreen(g_emitting_pause ? PauseScreen(kFaceOrderScreen) : kFaceOrderScreen),
                         Cmd({Sym("do"), Write(Path("commit", "-", "-")),
                              CommitResult(g_emitting_pause, Leave())})})});
      if (row.mark_selected && symbol == row.symbol + "_selected")
        return Arr({Sym(symbol), Leave()});
      return Arr({Sym(symbol), Write(ChoiceSet(row, row.choices.front())),
                  Write(Path("commit", "-", "-")), CommitResult(g_emitting_pause, Leave())});
    case Kind::kAction:
      if (row.setting == kUnhideSongsAction)
        return Arr({Sym(symbol), Write(Path("invoke", row.setting, "-")),
                    Cmd({Sym("if_else"), Cmd({Sym("file_exists"),
                         Str(Path("snapshot", "song_management.unhide_ok", "b:1"))}),
                         Leave(), Cmd({Sym("do"), Write("rbbz-notice/unhide-songs"), Leave()})})});
      return Arr({Sym(symbol), Write(Path("invoke", row.setting, "-"))});
    case Kind::kInfo:
      return Arr({Sym(symbol), Cmd({Var("this"), Sym("populate_menu")})});
    case Kind::kRoute:
      return Arr({Sym(symbol), EnterRetail(row.screen, row.member)});
    case Kind::kClose:
      return Arr({Sym(symbol), Leave()});
    case Kind::kLinkedCancel:
      return Arr({Sym(symbol), Write(Path("invoke", "linked.cancel", "-")), Leave()});
    case Kind::kDisplayRevert:
      return Arr({Sym(symbol), Write(Path("invoke", "display.revert", "-")), Leave()});
    case Kind::kDisplayKeep:
      return Arr({Sym(symbol), Write(Path("invoke", "display.keep", "-")),
                  Cmd({Sym("if_else"),
                       Cmd({Sym("file_exists"), Str(Path("snapshot", "display.keep_ok", "b:1"))}),
                       Leave(),
                       Cmd({Sym("pause.lbl"), Sym("set_token_fmt"),
                            Sym("settings_display_keep_error")})})});
    case Kind::kLinkedConfirm:
      return Arr({Sym(symbol), Write(Path("invoke", "linked.confirm", "-")),
                  Write(Path("commit", "-", "-")), CommitResult(g_emitting_pause, Leave())});
    case Kind::kRestoreDefaultsApply:
      return Arr({Sym(symbol), Write(Path("invoke", row.setting == "settings_restore_vanilla" ? "settings.restore_vanilla" : "settings.restore_recommended", "-")),
                  Write(Path("commit", "-", "-")), CommitResult(g_emitting_pause, Leave())});
    case Kind::kControllerCaptureConfirm:
      return Arr({Sym(symbol), Write(Path("invoke", "controller.capture_confirm", "-")),
                  CommitResult(g_emitting_pause, Leave())});
    case Kind::kFaceOrderChoice:
      return Arr({Sym(symbol), Write(row.path), Write(Path("commit", "-", "-")),
                  CommitResult(g_emitting_pause, Leave())});
    case Kind::kControllerCaptureCancel:
      return Arr({Sym(symbol), Write(Path("invoke", "controller.capture_cancel", "-")), Leave()});
    case Kind::kRenderScaleConfirm:
      return Arr({Sym(symbol), Cmd({Sym("write_file"), Var(kRenderScaleWarningPath), Node::Int(0)}),
                  Write(Path("commit", "-", "-")), CommitResult(g_emitting_pause,
                      Cmd({Sym("do"), AcknowledgeScaleWarning(), Leave()}))});
    case Kind::kRestart:
      return Arr({Sym(symbol), Write(Path("restart", "-", "-")),
          Cmd({Sym("if"), Cmd({Sym("!"), Cmd({Sym("file_exists"), Str(Path("snapshot", "restart.ok", "b:1"))})}),
               Cmd({Sym("pause.lbl"), Sym("set_token_fmt"), Sym("settings_restart_error")})})});
    case Kind::kCalibration:
      // The in-song calibration route hands the game to retail's own confirm/quit flow, which
      // hosts none of our panels; the caption ends with the row that opened it.
      return Arr({Sym(symbol), HelpWrite(""),
          Cmd({Sym("pause_confirm_quit_song_screen"), Sym("set"),
          Sym("next_screen"), Sym("cal_welcome_screen")}),
          Cmd({Sym("options_screen"), Sym("set"), Sym("back_screen"), Sym("splash_screen")}),
          Cmd({Sym("ui"), Sym("goto_screen"), Sym("pause_confirm_quit_song_screen")})});
    case Kind::kAchievements:
      // Let the provider and achievement manager handle repeat grants after each confirmation.
      return Arr({Sym(symbol),
                  Cmd({Sym("foreach"), Var("acc"),
                       Arr({Sym("acc_high_cred"), Sym("acc_higher_cred"),
                            Sym("acc_total_coins_spent"), Sym("acc_create_challenge")}),
                       Cmd({Sym("acc_mgr"), Sym("earn_accomplishment"), Var("acc")})}),
                  Leave()});
  }
  return Arr({Sym(symbol)});
}

// Every case the row table needs, in row order.
bool SuppressesHelp(const PanelSpec& panel);

std::vector<Node> RowCases(const PanelSpec& panel) {
  std::vector<Node> cases;
  const bool suppress_help = SuppressesHelp(panel);
  if (LiveBindingRows(panel)) {
    for (size_t i = 0; i < panel.rows.size(); ++i) {
      Node item = RowCase(panel.rows[i], panel.rows[i].symbol, suppress_help);
      item.kids[0] = Node::Int(static_cast<int>(i));
      cases.push_back(std::move(item));
    }
    return cases;
  }
  for (const Row& row : panel.rows) {
    for (const std::string& symbol : RowSymbols(row)) {
      cases.push_back(RowCase(row, symbol, suppress_help));
    }
  }
  return cases;
}

// `{switch {options.lst selected_sym} <cases...>}` inside a `select_row` method.
Node SelectRowCases(const PanelSpec& panel) {
  std::vector<Node> kids = {
      Sym("switch"),
      Cmd({Sym(kList), Sym(LiveBindingRows(panel) ? "selected_pos" : "selected_sym")})};
  for (Node& item : RowCases(panel)) {
    kids.push_back(std::move(item));
  }
  return Arr({Sym("select_row"), Cmd(std::move(kids))});
}

// `{SCROLL_MSG {switch {options.lst selected_sym} <row> <help write> ...}}` - the caption of the
// row a selection scroll has just reached.
//
// **Why this member exists (measured 2026-10-19).** The native mouse hover changes the selected
// row by calling `UIList::SetSelected` and then `ScrollStart`/`ScrollComplete` directly
// (src/input/native_menu.cpp), so the panel's `move_up` / `move_down` methods - the only place a
// caption used to be published - never run, and the overlay kept showing the row the pointer had
// left. `SCROLL_MSG` is the engine's own notification for that scroll: retail's
// `powerup_select_panel` updates its description from exactly this message and `selected_sym`
// (decoded in out/_swap/powerup_select.tree.txt), and `ScrollStart` is what the host's hover
// already calls. The caption therefore has one source for controller, keyboard and mouse selection
// alike, and a mouse move can never lag it.
//
// A page that suppresses captions (the confirmation/error panels, see `SuppressesHelp`) gets no
// member at all, so a scroll there cannot put a description over its own message.
std::vector<Node> ScrollHelpCases(const PanelSpec& panel) {
  std::vector<Node> kids = {
      Sym("switch"),
      Cmd({Sym(kList), Sym(LiveBindingRows(panel) ? "selected_pos" : "selected_sym")})};
  if (LiveBindingRows(panel)) {
    for (size_t i = 0; i < panel.rows.size(); ++i)
      kids.push_back(Arr({Node::Int(static_cast<int>(i)), HelpWrite(panel.rows[i].symbol)}));
    return kids;
  }
  for (const Row& row : panel.rows) {
    for (const std::string& symbol : RowSymbols(row)) {
      kids.push_back(Arr({Sym(symbol), HelpWrite(row.symbol)}));
    }
  }
  return kids;
}

// Left/Right on a select row walk its choices, and nowhere else: a nested switch on the selected
// symbol keeps the arrows from doing anything on a row that has no direction. Like Confirm, each
// press commits: the arrow is the other way to make the same one-step change, so it must be as
// durable as A is.
std::vector<Node> DirectionCases(const PanelSpec& panel, const bool forward) {
  std::vector<Node> cases;
  const bool suppress_help = SuppressesHelp(panel);
  for (const Row& row : panel.rows) {
    if (row.kind != Kind::kSelect) {
      continue;
    }
    for (size_t i = 0; i < row.choices.size(); ++i) {
      const size_t target =
          forward ? (i + 1) % row.choices.size()
                  : (i + row.choices.size() - 1) % row.choices.size();
      auto change = row.setting == "graphics.display"
          ? PreviewDisplayChoice(row.choices[target], g_emitting_pause)
          : Cmd({Sym("do"), Write(ChoiceSet(row, row.choices[target])),
                 Write(Path("commit", "-", "-")),
                 CommitResult(g_emitting_pause, UltimateTrialSuccess(row, suppress_help))});
      if (row.symbol == kDynamicResolutionRow)
        change = Cmd({Sym("if"), Cmd({Sym("file_exists"), Str(kDesktopAdaptiveQuery)}), std::move(change)});
      cases.push_back(Arr({Sym(row.symbol + "_" + SymbolToken(row.choices[i].token)), std::move(change)}));
    }
  }
  return cases;
}

// ------------------------------------------------------------------------------------------------
// Navigation
// ------------------------------------------------------------------------------------------------
//
// The panel drives its own list position rather than leaving it to the engine's focus chain, and
// that is a measured decision, not a preference. On this surface the direction keys reach the
// *panel* (Confirm provably does - it opens the focused row's screen), the list never becomes the
// focus component, and the highlight stays on row 0 through every press: adding retail's
// `{this update_focus {get_focus}}` to `enter` does not change it (it makes it worse - the freshly
// loaded scene has no focus component to hand the list), and neither does creating the panels the
// way retail creates `options_panel`, with `{<panel> load}` in `ui/gen/ui.dtb`'s init.
//
// So `move_up` / `move_down` walk the list with the one primitive that provably moves the drawn
// selection: `{<list>.lst set_selected <index>}` - the same call `populate_menu` uses to place the
// selection, and the reason the first row is drawn highlighted. Each method is a switch on the
// selected symbol, or selected position for live binding rows, with one table per provider
// state, because a base install draws five rows where an Ultimate install draws six.

// One cell of the drawn list: a row, every symbol that can occupy it, and its index.
struct Cell {
  const Row* row = nullptr;
  std::vector<std::string> symbols;
  size_t index = 0;
};

std::vector<Cell> Cells(const PanelSpec& panel, const bool provider_active,
                        std::optional<bool> forced_aspect = {}) {
  std::vector<Cell> cells;
  for (const Row& row : panel.rows) {
    if (row.provider_only && !provider_active) {
      continue;
    }
    if (forced_aspect && row.forced_resolution_aspect && forced_aspect != row.forced_resolution_aspect)
      continue;
    Cell cell;
    cell.row = &row;
    cell.symbols = RowSymbols(row);
    cell.index = cells.size();
    cells.push_back(std::move(cell));
  }
  return cells;
}

// `{<list>.lst set_selected <index>}`
Node SelectIndex(const size_t index) {
  return Cmd({Sym("do"),
    Cmd({Sym("set"), Var("rbbz_settings_index"), Node::Int(static_cast<int>(index))}),
    Cmd({Sym(kList), Sym("set_selected"), Var("rbbz_settings_index")})});
}

Node DirectionTable(const std::vector<Cell>& cells, const bool forward, const bool suppress_help,
                    const bool live) {
  std::vector<Node> kids = {Sym("switch"),
                            Cmd({Sym(kList), Sym(live ? "selected_pos" : "selected_sym")})};
  for (size_t i = 0; i < cells.size(); ++i) {
    // Clamp at both ends rather than wrap: a wrap needs the user to notice they have left the
    // bottom, and the first row is where `populate_menu` places the selection.
    if (forward ? i + 1 >= cells.size() : i == 0) {
      continue;
    }
    const size_t target = forward ? i + 1 : i - 1;
    // The move also publishes the caption of the row being moved *to*. The target row's canonical
    // symbol is a compile-time fact of this table - no guest query is needed - and the write rides
    // behind the selection so the caption can never name a row the highlight is not on.
    //
    // A suppressed page (a confirmation: see `SuppressesHelp`) publishes the *hide* instead, so the
    // move announces nothing while still placing the selection.
    const std::string target_symbol = suppress_help ? std::string() : cells[target].row->symbol;
    if (live) {
      kids.push_back(Arr({Node::Int(static_cast<int>(i)),
                          Cmd({Sym("do"), SelectIndex(target), HelpWrite(target_symbol)})}));
      continue;
    }
    for (const std::string& symbol : cells[i].symbols) {
      kids.push_back(Arr({Sym(symbol), Cmd({Sym("do"), SelectIndex(target),
                                            HelpWrite(target_symbol)})}));
    }
  }
  return Cmd(std::move(kids));
}

// True when a page carries no explanatory caption at all.
//
// The rule is the panel's own message token, and it is exactly the informational/confirmation
// surfaces (owner request, 2026-10-14): a panel with a `pause.lbl set_token_fmt <token>` body is
// the restart confirmation, the save-error report, or the achievements confirmation - each of which
// draws a *real* message and a handful of buttons, and each of which would otherwise show a stale
// row description over its own text. Controls, bindings, and controller layout pages
// also suppress captions so their controls and native instructions stand on their own.
bool SuppressesHelp(const PanelSpec& panel) {
  const std::string_view name = panel.name;
  return !panel.message.empty() ||
         name.starts_with("settings_controls_") ||
         name.starts_with("settings_controller_layout_") ||
         name.starts_with("settings_layout_") ||
         name.starts_with("settings_interface_mapping_") ||
         name.starts_with("settings_interface_navigation_") ||
         name.starts_with("settings_interface_music_library_") ||
         name.starts_with("settings_interface_music_play_") ||
         name.starts_with("settings_gameplay_mapping_") ||
         name.starts_with("settings_keyboard_mouse_") ||
         name.starts_with("settings_bind_general_") ||
         name.starts_with("settings_bind_music_") ||
         name.starts_with("settings_bind_keyboard_mouse_") ||
         name.starts_with("settings_listen_");
}

// The caption an entry publishes: the row the highlight is about to sit on, which is the first
// *visible* row of the page - and which rows are visible depends on the provider gate, because a
// page may begin with provider-only rows (Interface does). The two gate worlds each get their
// write; where they agree (most pages) a single statement is emitted instead. A suppressed page
// publishes the hide in both worlds.
Node EnterHelpWrite(const PanelSpec& panel) {
  if (SuppressesHelp(panel)) {
    return HelpWrite("");
  }
  const std::vector<Cell> base = Cells(panel, false);
  const std::vector<Cell> all = Cells(panel, true);
  const std::string symbol = base.empty() ? "" : base.front().row->symbol;
  const std::string provider_symbol = all.empty() ? "" : all.front().row->symbol;
  if (symbol == provider_symbol) {
    return HelpWrite(symbol);
  }
  return Cmd({Sym("if_else"), Cmd({Sym("file_exists"), Str(kProviderQuery)}),
              HelpWrite(provider_symbol), HelpWrite(symbol)});
}

// `{move_down {if_else <gate> <six-row table> <five-row table>}}`
Node MoveMember(const PanelSpec& panel, const char* name, const bool forward) {
  const bool suppress_help = SuppressesHelp(panel);
  const bool has_provider_row = [&panel] {
    for (const Row& row : panel.rows) {
      if (row.provider_only) {
        return true;
      }
    }
    return false;
  }();
  Node body = DirectionTable(Cells(panel, false), forward, suppress_help, LiveBindingRows(panel));
  if (HasResolutionBasisChoices(panel)) {
    const auto rendered_basis = Cmd({Var("this"), Sym("get"), Sym(kResolutionBasisProperty)});
    body = Cmd({Sym("if_else"), rendered_basis,
                DirectionTable(Cells(panel, false, true), forward, suppress_help, false),
                DirectionTable(Cells(panel, false, false), forward, suppress_help, false)});
  } else if (has_provider_row) {
    body = Cmd({Sym("if_else"), Cmd({Sym("file_exists"), Str(kProviderQuery)}),
                DirectionTable(Cells(panel, true), forward, suppress_help, LiveBindingRows(panel)),
                std::move(body)});
  }
  return Arr({Sym(name), Cmd({Sym("if"), Cmd({Sym("!"), Var("rbbz_settings_editing")}), std::move(body)})});
}

// The Audio scene owns the buttons, focus and bottom wheel. The automatic
// rows show the running profiles, while the Manual wheels edit saved values.
Node ScalePanelDefinition(const PanelSpec& panel) {
  constexpr auto slider = "track_sound_slider.sld";
  constexpr auto list = "checkbox.lst";
  constexpr auto position = "rbbz_scale_step";
  Node unhandled = Node::Int(0); unhandled.tag = 0x06;
  const auto list_focus = Cmd({Var("this"), Sym("set_focus"), Str(list)});
  const auto focus_name = Cmd({Var("this"), Sym("focus_name")});
  const auto on_list = Cmd({Sym("=="), focus_name, Sym(list)});
  const auto on_wheel = Cmd({Sym("=="), focus_name, Sym(slider)});
  const auto choice = Cmd({Sym(list), Sym("selected_sym")});
  const auto hide_wheel = Cmd({Sym("do"),
      Cmd({Sym(slider), Sym("set_showing"), Sym("FALSE")}),
      Cmd({Sym("scale_value.lbl"), Sym("set_showing"), Sym("FALSE")})});
  const auto open_wheel = Cmd({Sym("do"), Cmd({Var("this"), Sym("preview_scale")}),
      Cmd({Sym(slider), Sym("set_showing"), Sym("TRUE")}),
      Cmd({Sym("scale_value.lbl"), Sym("set_showing"), Sym("TRUE")}),
      Cmd({Var("this"), Sym("set_focus"), Str(slider)})});
  const auto exists = [](std::string_view path) { return Cmd({Sym("file_exists"), Str(path)}); };
  const auto set = [](std::string_view var, Node value) {
    return Cmd({Sym("set"), Var(var), std::move(value)});
  };
  const auto automatic = Cmd({Sym("||"),
      exists(Path("snapshot", kRenderScaleMode, "t:quality")),
      exists(Path("snapshot", kRenderScaleMode, "t:performance"))});
  const auto mode = std::find_if(panel.rows.begin(), panel.rows.end(), [](const Row& row) {
    return row.setting == kRenderScaleMode && row.kind == Kind::kSelect && !row.choices.empty();
  });
  const bool has_mode = mode != panel.rows.end();
  const auto needs_warning = [&](const Row& row, const Choice& candidate) {
    return Cmd({Sym("&&"), Cmd({Sym("!"), Var(ScaleWarningAcknowledged(row.symbol))}),
                exists(ScaleRiskQuery(row, candidate))});
  };
  const auto warn = [&](const Row& row, const Choice& candidate, size_t index) {
    return Cmd({Sym("do"), set(kRenderScaleWarningPath, Str(ChoiceSet(row, candidate))),
                set(kRenderScaleWarningRow, Node::Int(ScaleWarningCategory(row.symbol))),
                set(kRenderScaleReturnRow, Node::Int(index)),
                EnterScreen(g_emitting_pause ? PauseScreen(kRenderScaleWarningScreen)
                                            : kRenderScaleWarningScreen)});
  };
  const auto populate = Cmd({Var("this"), Sym("populate_scale")});
  std::vector<Node> literal;
  std::vector<Node> fill{Sym("do")};
  std::vector<Node> preview{Sym("switch"), choice};
  std::vector<Node> select{Sym("switch"), choice};
  std::vector<Node> left{Sym("switch"), choice};
  std::vector<Node> right{Sym("switch"), choice};
  std::vector<Node> save_profiles{Sym("switch"), Var("rbbz_scale_active")};
  const auto retain_running_choices = [&](const Row& row, const std::vector<std::string>& symbols,
                                          const Node& enabled) {
    std::vector<Node> keep{Sym("do")};
    const auto& fallback = symbols.back();
    for (size_t step = 0; step < row.choices.size(); ++step) {
      const auto query = exists(ScaleApplicationQuery("running", row.setting,
                                  WireValue(row, row.choices[step].token)));
      keep.push_back(Cmd({Sym("if_else"), query, Drop(fallback), Drop(symbols[step])}));
    }
    for (const auto& symbol : symbols) literal.push_back(Sym(symbol));
    fill.push_back(Cmd({Sym("if_else"), enabled, Cmd(std::move(keep)), DropAll(symbols)}));
  };
  if (has_mode) {
    // The fallback is Manual for an older settings snapshot.
    for (const auto& symbol : RowSymbols(*mode)) literal.push_back(Sym(symbol));
    for (size_t index = 0; index < mode->choices.size(); ++index) {
      const auto& current = mode->choices[index];
      const std::string symbol = mode->symbol + "_" + SymbolToken(current.token);
      if (current.token != "manual")
        fill.push_back(Cmd({Sym("if_else"), exists(ChoiceQuery(*mode, current)),
                           Drop(mode->symbol + "_manual"), Drop(symbol)}));
      preview.push_back(Arr({Sym(symbol), Cmd({Sym("do"), hide_wheel, HelpWrite(mode->symbol)})}));
      const auto change = [&](const Choice& target) {
        auto commit = ChangeSetting(mode->setting, WireValue(*mode, target.token), g_emitting_pause, populate);
        if (target.token != "manual") return commit;
        return Cmd({Sym("if_else"), needs_warning(*mode, target),
                    warn(*mode, target, 0), std::move(commit)});
      };
      const auto next = change(mode->choices[(index + 1) % mode->choices.size()]);
      left.push_back(Arr({Sym(symbol), change(mode->choices[(index + mode->choices.size() - 1) %
                                                            mode->choices.size()])}));
      right.push_back(Arr({Sym(symbol), next}));
      select.push_back(Arr({Sym(symbol), next}));
    }
  }
  for (size_t index = 0; index < panel.rows.size(); ++index) {
    const auto& row = panel.rows[index];
    if (row.setting == kRenderScaleMode) continue;
    if (!IsScaleProfileRow(row) || row.kind != Kind::kSelect || row.choices.empty()) {
      for (const auto& symbol : RowSymbols(row)) {
        literal.push_back(Sym(symbol));
        preview.push_back(Arr({Sym(symbol), Cmd({Sym("do"), hide_wheel, HelpWrite(row.symbol)})}));
        select.push_back(RowCase(row, symbol, SuppressesHelp(panel)));
      }
      if (row.kind == Kind::kBool) fill.push_back(FilterBooleanRow(row));
      continue;
    }
    literal.push_back(Sym(row.symbol));
    if (has_mode) {
      fill.push_back(Cmd({Sym("if"), automatic, Drop(row.symbol)}));
      auto symbols = RowSymbols(row);
      symbols.push_back(row.symbol + "_pending");
      retain_running_choices(row, symbols, automatic);
      for (const auto& symbol : symbols)
        preview.push_back(Arr({Sym(symbol), Cmd({Sym("do"), hide_wheel, HelpWrite("")})}));
    }
    const auto display = [&](size_t step) {
      return Cmd({Sym("do"), set(position, Node::Int(step)),
          Cmd({Sym("scale_value.lbl"), Sym("set_token_fmt"),
               Sym(row.symbol + "_" + SymbolToken(row.choices[step].token))})});
    };
    const size_t last = row.choices.size() - 1;
    std::vector<Node> load{Sym("do"),
        Cmd({Sym("set"), Var("rbbz_scale_active"), Node::Int(index)}),
        Cmd({Sym(slider), Sym("set_num_steps"), Node::Int(row.choices.size())}),
        Cmd({Sym(slider), Sym("set_current"), Node::Int(last)}), display(last), HelpWrite(row.symbol)};
    std::vector<Node> save{Sym("switch"), Cmd({Sym(slider), Sym("current")})};
    for (size_t step = 0; step < row.choices.size(); ++step) {
      load.push_back(Cmd({Sym("if"), Cmd({Sym("file_exists"), Str(ChoiceQuery(row, row.choices[step]))}),
          Cmd({Sym("do"), Cmd({Sym(slider), Sym("set_current"), Node::Int(step)}), display(step)})}));
      auto commit = ChangeSetting(row.setting, WireValue(row, row.choices[step].token),
                                  g_emitting_pause, display(step));
      commit = Cmd({Sym("if_else"), needs_warning(row, row.choices[step]),
                    Cmd({Sym("do"), Cmd({Sym(slider), Sym("set_current"), Var(position)}),
                         warn(row, row.choices[step], index)}), std::move(commit)});
      save.push_back(Arr({Node::Int(step), std::move(commit)}));
    }
    preview.push_back(Arr({Sym(row.symbol), Cmd(std::move(load))}));
    select.push_back(Arr({Sym(row.symbol), open_wheel}));
    save_profiles.push_back(Arr({Node::Int(index), Cmd(std::move(save))}));
  }
  if (has_mode) {
    literal.push_back(Sym(kRenderScaleRecommended));
    fill.push_back(Cmd({Sym("if"),
        Cmd({Sym("||"), Cmd({Sym("!"), automatic}), exists(kRenderScaleAdaptiveQuery)}),
        Drop(kRenderScaleRecommended)}));
    preview.push_back(Arr({Sym(kRenderScaleRecommended), Cmd({Sym("do"), hide_wheel, HelpWrite("")})}));
  }
  fill.insert(fill.begin() + 1, Arr({Var("rows"), Cmd({Sym("array"), Arr(std::move(literal))})}));
  fill.push_back(Cmd({Sym(list), Sym("set_data"), Var("rows")}));
  fill.push_back(Cmd({Sym(list), Sym("set_selected"), Var(kRenderScaleReturnRow)}));
  fill.push_back(set(kRenderScaleReturnRow, Node::Int(0)));
  fill.push_back(Cmd({Var("this"), Sym("preview_scale")}));
  const auto refresh = Cmd({Sym("do"),
      set(kRenderScaleReturnRow, Cmd({Sym(list), Sym("selected_pos")})), populate});
  const auto close = Cmd({Sym("do"), list_focus, refresh});
  const auto confirm = Cmd({Sym("if_else"), on_list,
                            Cmd({Var("this"), Sym("select_row")}), close});
  const auto cancel = Cmd({Sym("if_else"), on_list, Leave(), close});
  std::vector<Node> buttons{Sym("switch"), Var("action"),
      Arr({Sym("kAction_Confirm"), confirm}), Arr({Sym("kAction_Start"), confirm}),
      Arr({Sym("kAction_Cancel"), cancel}), Arr({Sym("kAction_ViewModify"), cancel})};
  if (has_mode) {
    // The slider still receives native left/right while it has focus.
    left.push_back(unhandled);
    right.push_back(unhandled);
    buttons.push_back(Arr({Sym("kAction_Left"),
                           Cmd({Sym("if_else"), on_list, Cmd(std::move(left)), unhandled})}));
    buttons.push_back(Arr({Sym("kAction_Right"),
                           Cmd({Sym("if_else"), on_list, Cmd(std::move(right)), unhandled})}));
  }
  buttons.push_back(unhandled);
  return Cmd({Sym("new"), Sym("UIPanel"), Sym(panel.name), Arr({Sym("file"), Str(panel.scene)}),
      Arr({Sym("focus"), Sym(list)}), GetFocusMember(),
      Arr({Sym("populate_scale"), Cmd(std::move(fill))}),
      Arr({Sym("populate_menu"), refresh}),
      Arr({Sym("preview_scale"), Cmd(std::move(preview))}),
      Arr({Sym("select_row"), Cmd(std::move(select))}),
      Arr({Sym("enter"), Cmd({Sym("shell_sfx"), Sym("set_interceptor"), Var("this")}),
          Cmd({Sym("header.lbl"), Sym("set"), Sym("text_token"), Sym(panel.title_key)}),
          Cmd({Sym(list), Sym("set_showing"), Sym("TRUE")}),
          Cmd({Sym("sound_effects_slider.sld"), Sym("set_showing"), Sym("FALSE")}),
          hide_wheel, populate, list_focus}),
      Arr({Sym("SCROLL_MSG"), Cmd({Sym("if"), on_list,
          Cmd({Var("this"), Sym("preview_scale")})})}),
      Arr({Sym("poll"), Cmd({Sym("if"), Cmd({Sym("&&"), on_wheel,
          Cmd({Sym("!="), Var(position), Cmd({Sym(slider), Sym("current")})})}),
          Cmd(std::move(save_profiles))})}),
      Arr({Sym("exit"), HelpWrite(""), Cmd({Sym("shell_sfx"), Sym("clear_interceptor")})}),
      Arr({Sym("BUTTON_DOWN_MSG"), Cmd(std::move(buttons))})});
}

Node PanelDefinition(const PanelSpec& panel) {
  g_emitting_pause = panel.scene == kPauseSceneName ||
                     panel.scene == "../pause/settings_confirmation_pause.milo" ||
                     panel.scene == "../av_options/settings_scale_pause.milo";
  if (!panel.rows.empty() && (panel.scene == "../av_options/settings_scale.milo" ||
      panel.scene == "../av_options/settings_scale_pause.milo")) return ScalePanelDefinition(panel);
  Node enter = EnterExit();
  if (!panel.message.empty())
    enter.kids.push_back(Cmd({Sym("pause.lbl"), Sym("set_token_fmt"), Sym(panel.message)}));
  if (panel.message == kUnhideSongsMessage)
    enter.kids.back().kids.push_back(Cmd({Sym("read_file"), Str("rbbz-settings/song-management/hidden-count")}));
  // A reason-specific message is asked for once per entry: the queries are one-bit reads on the
  // same channel the rows already use, and the panel's own default stays in place when none of
  // them matches (an older host, or a failure the panel was not told about).
  for (const auto& [reason, token] : panel.message_by_reason) {
    enter.kids.push_back(Cmd(
        {Sym("if"), Cmd({Sym("file_exists"), Str(Path("snapshot", panel.message_query,
                                                       "t:" + reason))}),
         Cmd({Sym("pause.lbl"), Sym("set_token_fmt"), Sym(token)})}));
  }
  // The page's own title. The scene's `header.lbl` is a UILabel, so it is editable text (and a
  // locale token), not a baked-in texture: every page of ours renames it as it is entered. Retail's
  // own pages keep their own title, and the confirmation scene has no header label of ours.
  if (!panel.title_key.empty() && !HasLanguageSelector(panel))
    enter.kids.push_back(SetPageTitle(panel));
  // The open-time caption (owner request, 2026-10-13): entering a page places the highlight on its
  // first visible row, so the overlay is told which row that is. Emitted here rather than inside
  // populate_menu because a commit re-runs populate and must not drag the caption back to row 0.
  enter.kids.push_back(EnterHelpWrite(panel));
  if (panel.name.starts_with("settings_bind_keyboard_mouse_") &&
      panel.name.ends_with("_panel")) {
    enter.kids.push_back(Cmd({Sym("if"),
        Cmd({Sym("file_exists"), Str(Path("snapshot", "controller.capture_pending", "b:1"))}),
        EnterScreen(g_emitting_pause ? PauseScreen("settings_controller_capture_warning_screen")
                                      : "settings_controller_capture_warning_screen")}));
  }
  // The exit member, shared by every panel.
  Node exit_member =
      Arr({Sym("exit"), Cmd({Sym("shell_sfx"), Sym("clear_interceptor")})});
  if (panel.message_query == "linked.prompt")
    exit_member.kids.push_back(Write(Path("invoke", "linked.cancel", "-")));
  if (panel.message_query == "controller.face_order_prompt")
    exit_member.kids.push_back(Write(Path("invoke", "controller.face_order_cancel", "-")));
  if (panel.name == "settings_display_confirm_panel" ||
      panel.name == "settings_display_confirm_pause_panel")
    exit_member.kids.push_back(Write(Path("invoke", "display.revert", "-")));
  if (panel.name == "settings_controller_capture_warning_panel" ||
      panel.name == "settings_controller_capture_warning_pause_panel")
    exit_member.kids.push_back(Write(Path("invoke", "controller.capture_cancel", "-")));
  if (panel.message == "settings_render_scale_warning")
    exit_member.kids.push_back(Cmd({Sym("set"), Var(kRenderScaleWarningPath), Str("")}));
  std::vector<Node> extras;
  extras.push_back(Arr({Sym("kAction_Up"), Cmd({Var("this"), Sym("move_up")})}));
  extras.push_back(Arr({Sym("kAction_Down"), Cmd({Var("this"), Sym("move_down")})}));
  std::vector<Node> left = DirectionCases(panel, false);
  if (LiveBindingRows(panel)) {
    for (const auto& [action, step] : {std::pair{"kAction_Left", "prev"},
                                      std::pair{"kAction_Right", "next"}}) {
      std::vector<Node> cases = {Sym("switch"), Cmd({Sym(kList), Sym("selected_pos")})};
      for (size_t i = 0; i < panel.rows.size(); ++i) {
        cases.push_back(Arr({Node::Int(static_cast<int>(i)),
                             Cmd({Sym("do"),
                                  Write("rbbz-settings/icon-page/" + panel.name + "/" +
                                        std::to_string(i) + "/" + step),
                                  Cmd({Var("this"), Sym("populate_menu")})})}));
      }
      extras.push_back(Arr({Sym(action), Cmd(std::move(cases))}));
    }
  } else if (!left.empty()) {
    std::vector<Node> kids = {Sym("switch"), Cmd({Sym(kList), Sym("selected_sym")})};
    for (Node& item : left) {
      kids.push_back(std::move(item));
    }
    extras.push_back(Arr({Sym("kAction_Left"), Cmd(std::move(kids))}));
    std::vector<Node> right = DirectionCases(panel, true);
    std::vector<Node> rkids = {Sym("switch"), Cmd({Sym(kList), Sym("selected_sym")})};
    for (Node& item : right) {
      rkids.push_back(std::move(item));
    }
    extras.push_back(Arr({Sym("kAction_Right"), Cmd(std::move(rkids))}));
  }

  const bool pause = g_emitting_pause;  // captured before the table is built
  const bool root = panel.screen == kRootScreen || panel.screen == kRootPauseScreen;
  std::vector<Node> members = {
      PopulateMenu(panel),
      // The panel's own navigation, and why it is not the engine's: see above.
      MoveMember(panel, "move_up", false),
      MoveMember(panel, "move_down", true),
      std::move(enter),
      GetFocusMember(),
      std::move(exit_member),
      Arr({Sym("on_select_msg"), Cmd({Sym("shell_sfx"), Sym("play_select")})}),
  };
  if (HasResolutionBasisChoices(panel)) {
    members.emplace_back(Arr({Sym(kResolutionBasisProperty), Node::Int(0)}));
    members.emplace_back(Arr({Sym("poll"), Cmd({Sym("if"),
        Cmd({Sym("!="), Cmd({Var("this"), Sym("get"), Sym(kResolutionBasisProperty)}),
                        Cmd({Sym("file_exists"), Str(kForcedResolutionProfileQuery)})}),
        Cmd({Var("this"), Sym("populate_menu")})})}));
  }
  if (panel.name == "settings_display_confirm_panel" ||
      panel.name == "settings_display_confirm_pause_panel") {
    // The host timer can revert without a button press. Leave the guest's
    // confirmation page as soon as the preview is no longer active.
    members.push_back(Arr({Sym("poll"),
        Cmd({Sym("if"),
             Cmd({Sym("!"), Cmd({Sym("file_exists"),
                                  Str(Path("snapshot", "display.preview_active", "b:1"))})}),
             Leave()})}));
  }
  if (HasUltimateBinding(panel)) {
    members.push_back(UltimateTrialMember(panel));
  }
  if (!SuppressesHelp(panel)) {
    members.push_back(Arr({Sym("SCROLL_MSG"), Cmd(ScrollHelpCases(panel))}));
  }
  members.push_back(SelectRowCases(panel));
  members.push_back(Arr({Sym("BUTTON_DOWN_MSG"), ButtonTable(std::move(extras), root, pause)}));
  return Panel(panel.name, panel.scene, std::move(members));
}

Node ScreenDefinition(const PanelSpec& panel) {
  std::vector<std::string_view> panels;
  for (const std::string& name : panel.panels) {
    panels.push_back(name);
  }
  panels.push_back(panel.name);
  Node screen = Screen(panel.screen, panels, panel.name, panel.back);
  if (std::find(panels.begin(), panels.end(), "background_night_panel") != panels.end()) {
    // Use the pause settings backdrop in both contexts, including when returning from a guest page.
    screen.kids.push_back(Arr({Sym("enter"),
        Cmd({Cmd({Sym("background_night_panel"), Sym("find"), Sym("spotlights.grp")}),
             Sym("set_showing"), Sym("FALSE")})}));
  }
  return screen;
}

// (The P1 prototype's `SubPanel`/`CompoundPanel` are gone: the four row kinds are generated from
// the table above, so a screen no longer needs a function of its own.)

// ------------------------------------------------------------------------------------------------
// The edits
// ------------------------------------------------------------------------------------------------

bool IsSymbol(const Node& node, const std::string_view name) {
  return node.tag == dtb::kSymbol && node.text == name;
}

bool IsBlock(const Node& node) {
  return node.tag == dtb::kArray || node.tag == dtb::kCommand || node.tag == dtb::kProperty;
}

// Depth-first search over block children. Returns the first node satisfying `match`, and the
// parent and index so an edit can splice beside it.
struct Hit {
  Node* parent = nullptr;
  size_t index = 0;
  bool found = false;
};

template <typename Match>
void FindBlock(Node* node, Match match, Hit* hit) {
  if (hit->found || node == nullptr || !IsBlock(*node)) {
    return;
  }
  for (size_t i = 0; i < node->kids.size() && !hit->found; ++i) {
    if (match(node->kids[i])) {
      hit->parent = node;
      hit->index = i;
      hit->found = true;
      return;
    }
    FindBlock(&node->kids[i], match, hit);
  }
}

// The same search across a whole file: the first match in document order. A retail definition is
// many roots (ui/gen/ui.dtb has twelve, and the `{init ...}` block is the sixth), so a search that
// only looked at root 0 would find nothing and refuse.
template <typename Match>
void FindInRoots(std::vector<Node>* nodes, Match match, Hit* hit) {
  if (nodes == nullptr) {
    return;
  }
  for (Node& root : *nodes) {
    FindBlock(&root, match, hit);
    if (hit->found) {
      return;
    }
  }
}

// A row *case* is an array whose first element is the row symbol and whose remaining elements are
// the statements that run - `[splash_options {options_screen set back_screen splash_screen}
// {ui goto_screen options_screen}]`. The discriminator against a row *list* (an array of symbols,
// such as the main menu's option array, any of which could be first) is that a case's tail is made
// of blocks; and against a nested row table by the switch check below.
bool IsRowCase(const Node& node) {
  if (node.tag != dtb::kArray || node.kids.size() < 2 || node.kids[0].tag != dtb::kSymbol) {
    return false;
  }
  for (size_t i = 1; i < node.kids.size(); ++i) {
    if (!IsBlock(node.kids[i])) {
      return false;
    }
  }
  return true;
}

// `{switch ...}` - the command a row case has to sit directly inside.
bool IsSwitchCommand(const Node& node) {
  return node.tag == dtb::kCommand && !node.kids.empty() && IsSymbol(node.kids[0], "switch");
}

// `{<panel> load}`
bool IsPanelLoad(const Node& node, const std::string_view panel) {
  return node.tag == dtb::kCommand && node.kids.size() == 2 && IsSymbol(node.kids[0], panel) &&
         IsSymbol(node.kids[1], "load");
}

// `{set {var first_screen} ...}` - the statement that ends the retail init block.
bool IsFirstScreenSet(const Node& node) {
  return node.tag == dtb::kCommand && node.kids.size() >= 2 && IsSymbol(node.kids[0], "set") &&
         node.kids[1].tag == dtb::kVar && node.kids[1].text == "first_screen";
}

}  // namespace

void ConfigureMenu(MenuConfiguration configuration) { g_configuration = std::move(configuration); }

// Every request the surface can send or ask, derived from the same table the definition is built
// from, so a row cannot exist without its path being known - and so the test that parses each path
// with the bridge's grammar covers the whole surface rather than the one row someone remembered.
std::vector<std::string> RequestPaths() {
  std::vector<std::string> out;
  auto add = [&out](const std::string& path) {
    if (std::find(out.begin(), out.end(), path) == out.end()) {
      out.push_back(path);
    }
  };
  add(kProviderQuery);
  add(Path("commit", "-", "-"));
  if (!g_configuration.manual_restart) {
    add(Path("restart", "-", "-"));
    add(Path("snapshot", "restart.ok", "b:1"));
  }
  add(Path("snapshot", "linked.pending", "b:1"));
  add(Path("snapshot", "controller.face_order_pending", "b:1"));
  add(Path("invoke", "controller.face_order_cancel", "-"));
  add(Path("invoke", "linked.confirm", "-"));
  add(Path("invoke", "settings.restore_recommended", "-"));
  add(Path("invoke", "settings.restore_vanilla", "-"));
  add(Path("invoke", "linked.cancel", "-"));
  for (const char* mode : {"windowed", "borderless", "fullscreen"})
    add(Path("invoke", std::string("display.preview.") + mode, "-"));
  add(Path("invoke", "display.keep", "-"));
  add(Path("invoke", "display.revert", "-"));
  add(Path("snapshot", "display.preview_active", "b:1"));
  add(Path("snapshot", "display.keep_ok", "b:1"));
  for (const auto& feature : settings::dependencies::kFeatures)
    for (const char* value : {"b:0", "b:1"})
      add(Path("set", "linked." + std::string(feature.token), value));
  for (const char* token : {"general.dlc_menu_songs", "interface.background_music_navigation"}) {
    for (const char* value : {"b:0", "b:1"}) {
      add(Path("snapshot", token, value));
      add(Path("set", token, value));
    }
  }
  // The caption events: the hide, plus every row's canonical symbol (see HelpWrite). Both the
  // hide and the per-row writes are what the DTA emits, so the test below covers the whole
  // surface's caption traffic with the same grammar the boot will use.
  add(Path("help", "-", "-"));
  for (const auto& symbol : HelpSymbols()) add(Path("help", symbol, "-"));
  // The restart prompt's state: true once this session has committed a change that needs one. Asked
  // by the merged root's Cancel, which is the only place the prompt belongs.
  for (const auto* token : {"commit.ok", "restart.pending", "controller.capture_pending"})
    add(Path("snapshot", token, "b:1"));
  add(Path("snapshot", "song_management.unhide_ok", "b:1"));
  // And why a save failed, for the one page whose job is to say so. Derived from the panels that
  // declare a reason rather than listed by hand, so a new reason cannot be added without its probe
  // (the table is what the test parses with the bridge's grammar).
  for (const PanelSpec& panel : AllPanels()) {
    for (const auto& [reason, message] : panel.message_by_reason) {
      (void)message;
      add(Path("snapshot", panel.message_query, "t:" + reason));
    }
  }
  for (const PanelSpec& panel : AllPanels()) {
    const bool adaptive_scale = std::any_of(panel.rows.begin(), panel.rows.end(), [](const Row& row) {
      return row.symbol == kScaleModeRow && row.kind == Kind::kSelect;
    });
    for (const Row& row : panel.rows) {
      if (row.symbol == kDynamicResolutionRow) add(kDesktopAdaptiveQuery);
      if (adaptive_scale && row.setting == kRenderScaleMode) {
        add(kRenderScaleAdaptiveQuery);
        for (const auto& choice : row.choices)
          if (choice.token == "manual") add(ScaleRiskQuery(row, choice));
      }
      if (IsScaleProfileRow(row) && row.kind == Kind::kSelect) {
        for (const auto& choice : row.choices) {
          if (adaptive_scale)
            add(ScaleApplicationQuery("running", row.setting, WireValue(row, choice.token)));
          add(ScaleRiskQuery(row, choice));
        }
      }
      // A capture or path-action row carries its write in `path`, not in `setting`; the branches
      // below are the rows of this surface with no setting at all.
      if (row.setting == "guest.overscan" ||
          (row.setting.empty() && row.kind != Kind::kCapture && row.kind != Kind::kPathAction &&
           row.kind != Kind::kControllerCaptureConfirm &&
           row.kind != Kind::kFaceOrderChoice &&
           row.kind != Kind::kControllerCaptureCancel)) {
        continue;
      }
      switch (row.kind) {
        case Kind::kBool:
          add(QueryPath(row));
          if (row.inverted) add(Path("snapshot", row.setting, "b:0"));
          add(SetPath(row, "b:1"));
          add(SetPath(row, "b:0"));
          if (!row.path.empty()) add(row.path);
          break;
        case Kind::kStateAction:
          add(QueryPath(row));
          if (!row.path.empty()) add(row.path);
          break;
        case Kind::kCapture:
        case Kind::kPathAction:
        case Kind::kFaceOrderChoice:
          add(row.path);
          if (!row.secondary_path.empty()) add(row.secondary_path);
          break;
        case Kind::kSelect:
          for (const Choice& choice : row.choices) {
            add(ChoiceQuery(row, choice));
            add(ChoiceSet(row, choice));
          }
          break;
        case Kind::kChoose:
          if (row.mark_selected) add(ChoiceQuery(row, row.choices.front()));
          add(ChoiceSet(row, row.choices.front()));
          break;
        case Kind::kAction:
          add(Path("invoke", row.setting, "-"));
          break;
        case Kind::kControllerCaptureConfirm:
          add(Path("invoke", "controller.capture_confirm", "-"));
          break;
        case Kind::kControllerCaptureCancel:
          add(Path("invoke", "controller.capture_cancel", "-"));
          break;
        default:
          break;
      }
    }
  }
  return out;
}

std::string HelpTextFor(std::string_view symbol) {
  constexpr std::string_view kNextSongSuffix = "_next_song";
  const bool next_song = symbol.ends_with(kNextSongSuffix);
  std::string_view timing;
  if (next_song) {
    symbol.remove_suffix(kNextSongSuffix.size());
    timing = localization::Text("recomp.settings.timing.next_song");
  } else if (symbol == "settings_hud_pb_next_selection") {
    symbol = "settings_hud_pb";
    timing = localization::Text("recomp.settings.timing.next_selection");
  } else if (symbol == "pause_controls") {
    symbol = "controls";
  } else if (symbol == "pause_tutorial") {
    symbol = "tutorial";
  }
  if (symbol.empty()) return {};
  if (g_configuration.mobile_video_modes) {
    for (const auto& mode : kVideoModeCaptions) {
      if (symbol != mode.symbol) continue;
      const auto key = std::string("recomp.settings.caption.") + mode.symbol;
      const auto translated = localization::Find(localization::ActiveLocale(), key);
      return std::string(translated.empty() ? std::string_view(mode.description) : translated);
    }
  }

  for (const PanelSpec& panel : AllPanels()) {
    for (const Row& row : panel.rows) {
      if (row.symbol != symbol) continue;
      if (next_song && settings::ultimate_runtime::NextSongHelpSetting(symbol) ==
                           settings::SettingId::kUnknown) return {};
      auto key = "recomp.settings.caption." + row.LocaleSymbol();
      if (row.setting == "general.language" && g_configuration.disabled.contains(row.setting)) {
        key = "recomp.settings.caption.language_override";
      } else if (row.symbol == "settings_fps_limit" && g_configuration.mobile_video_modes) {
        key = "recomp.settings.caption.settings_mobile_fps_limit";
      } else if (row.symbol == "settings_display_menu" && !ShowsOrientationMenu()) {
        key = "recomp.settings.caption.settings_window_display_options";
      }
      const auto translated = g_configuration.availability.contains(row.setting)
                                  ? std::string_view{}
                                  : localization::Find(localization::ActiveLocale(), key);
      const std::string_view description = translated.empty() ? std::string_view(row.description)
                                                               : translated;
      if (timing.empty()) return std::string(description);
      if (description.empty() || description.size() + timing.size() + 3 > 96)
        return std::string(timing);
      return std::string(description) + " - " + std::string(timing);
    }
  }
  return {};
}

std::vector<std::string> HelpSymbols() {
  std::vector<std::string> out;
  if (g_configuration.mobile_video_modes) {
    for (const auto& mode : kVideoModeCaptions) out.emplace_back(mode.symbol);
  }
  for (const PanelSpec& panel : AllPanels()) {
    for (const Row& row : panel.rows) {
      if (std::find(out.begin(), out.end(), row.symbol) == out.end()) {
        out.push_back(row.symbol);
      }
    }
  }
  return out;
}

std::vector<std::string> ScreenBindingRows(const std::string_view screen) {
  if (screen.empty()) {
    return {};
  }
  // The page tree is fixed for the process and a binding row never depends on the boot's
  // configuration (the one configuration-dependent row, Play Current Song, is not a binding), so
  // the identity mapping is built once. Pages without binding rows have no entry.
  static const std::map<std::string, std::vector<std::string>> kPages = [] {
    std::map<std::string, std::vector<std::string>> pages;
    for (const std::vector<PanelSpec>& context : {AllPanels(), InSongPanels()}) {
      for (const PanelSpec& panel : context) {
        std::vector<std::string> rows;
        bool any = false;
        for (const Row& row : panel.rows) {
          std::string token;
          if (row.kind == Kind::kBindingSubmenu &&
              profile::ParseInputRowToken(row.setting).valid()) {
            token = row.setting;
            any = true;
          }
          rows.push_back(std::move(token));
        }
        if (any) {
          pages.emplace(panel.screen, std::move(rows));
        }
      }
    }
    return pages;
  }();
  const auto found = kPages.find(std::string(screen));
  return found == kPages.end() ? std::vector<std::string>{} : found->second;
}

std::string PauseScreen(std::string_view screen) {
  constexpr std::string_view kSuffix = "_screen";
  if (screen.size() > kSuffix.size() &&
      screen.substr(screen.size() - kSuffix.size()) == kSuffix) {
    return std::string(screen.substr(0, screen.size() - kSuffix.size())) + "_pause_screen";
  }
  return std::string(screen);
}

std::string PausePanel(std::string_view panel) {
  constexpr std::string_view kSuffix = "_panel";
  if (panel.size() > kSuffix.size() && panel.substr(panel.size() - kSuffix.size()) == kSuffix) {
    return std::string(panel.substr(0, panel.size() - kSuffix.size())) + "_pause_panel";
  }
  return std::string(panel);
}

std::string InSongDestination(std::string_view screen) {
  if (screen.empty()) {
    return {};
  }
  if (screen == "tutorials_screen") {
    return "tutorials_pause_screen";
  }
  if (screen == "credits_screen") {
    return "pause_credits_screen";
  }
  if (screen == "av_options_screen") {
    return "av_options_pause_screen";
  }
  if (screen == "controller_config_screen") {
    return "controller_config_pause_screen";
  }
  if (screen == "cal_welcome_screen") {
    return std::string(screen);
  }
  return PauseScreen(screen);
}

std::vector<dtb::Node> DefinitionRoots() {
  std::vector<dtb::Node> roots;
  // Both contexts, main menu first: a page and then its in-song twin, so the pair sits together in
  // the record a reader dumps.
  for (const std::vector<PanelSpec>& context : {AllPanels(), InSongPanels()}) {
    for (const PanelSpec& panel : context) {
      roots.push_back(PanelDefinition(panel));
      roots.push_back(ScreenDefinition(panel));
    }
  }
  return roots;
}

std::vector<dtb::Node> EarlyDefinitionRoots() {
  std::vector<dtb::Node> roots;
  for (const PanelSpec& panel : AllPanels()) {
    roots.push_back(PanelDefinition(panel));
    roots.push_back(ScreenDefinition(panel));
  }
  for (const PanelSpec& panel : InSongPanels()) {
    roots.push_back(PanelDefinition(panel));
  }
  return roots;
}

void AddMobileSceneLayout(dtb::Node& panel, const input_font::MobileSceneLayout& layout) {
  if (layout.empty()) return;
  const auto number = [](float value) {
    Node node;
    node.tag = dtb::kFloat;
    node.scalar = std::bit_cast<uint32_t>(value);
    return node;
  };
  const auto property = [](std::string_view name) { return Node::Property({Sym(name)}); };
  const auto read = [](std::string_view field) {
    return Cmd({Sym("read_file"), Str("rbbz-mobile-layout/" + std::string(field))});
  };
  const auto put = [](std::string_view name, Node value) {
    return Cmd({Var("this"), Sym("set"), Sym(name), std::move(value)});
  };
  const auto switch_to = [&](bool portrait) {
    std::vector<Node> commands{Sym("do")};
    for (const auto& item : layout) {
      const auto target = item.name.empty() ? Cmd({Var("this"), Sym("loaded_dir")}) : Sym(item.name);
      const auto set = [&](Node field, Node value) {
        return Cmd({target, Sym("set"), std::move(field), std::move(value)});
      };
      if (const auto& pose = portrait ? item.portrait_pose : item.wide_pose) {
        const auto vector = [&](std::string_view field, const std::array<float, 3>& value) {
          return Cmd({target, Sym(field), number(value[0]), number(value[1]), number(value[2])});
        };
        if (!item.name.empty()) commands.push_back(vector("set_local_scale", pose->scale));
        commands.push_back(vector("set_local_pos", pose->position));
      }
      if (const auto& text = portrait ? item.portrait_text : item.wide_text) {
        commands.push_back(set(Sym("width"), number(text->width)));
        commands.push_back(set(Sym("height"), number(text->height)));
        commands.push_back(set(Sym("alignment"), Node::Int(text->alignment)));
        commands.push_back(set(Sym("fit_type"), Node::Int(text->fit)));
        commands.push_back(set(Arr({Sym("styles"), Node::Int(0), Sym("text_size")}), number(text->size)));
      }
      const auto& style = portrait ? item.portrait_list : item.wide_list;
      if (!style.empty()) {
        const auto field = Sym("list_resource");
        const auto previous_selection = Var("rbbz_layout_selection");
        const auto selected_now = Cmd({target, Sym("selected_pos")});
        std::vector<Node> change{Sym("do"), Arr({previous_selection, selected_now}),
                                 Write("rbbz-mobile-layout/lists/capture")};
        if (const auto rows = portrait ? item.portrait_rows : item.wide_rows; rows > 0)
          change.push_back(set(Sym("display_num"), Node::Int(rows)));
        change.push_back(set(field, Sym(style)));
        change.push_back(Cmd({target, Sym("refresh")}));
        change.push_back(Cmd({Sym("if"), Cmd({Sym("&&"),
            Cmd({Sym(">="), previous_selection, Node::Int(0)}),
            Cmd({Sym("!="), previous_selection, selected_now})}),
            Cmd({target, Sym("set_selected"), previous_selection})}));
        change.push_back(Write("rbbz-mobile-layout/lists/restore"));
        commands.push_back(Cmd({Sym("unless"), Cmd({Sym("=="), Cmd({target, Sym("get"), field}),
                                                    Sym(style)}), Cmd(std::move(change))}));
      }
      if (const auto scroll_time = portrait ? item.portrait_scroll_time : item.wide_scroll_time)
        commands.push_back(set(Sym("scroll_time"), number(*scroll_time)));
      if (const auto showing = portrait ? item.portrait_showing : item.wide_showing)
        commands.push_back(Cmd({target, Sym("set_showing"), Sym(*showing ? "TRUE" : "FALSE")}));
    }
    return Cmd(std::move(commands));
  };
  const auto append = [&](std::string_view method, std::vector<Node> statements) {
    const auto found = std::find_if(panel.kids.begin(), panel.kids.end(), [&](const Node& child) {
      return child.tag == dtb::kArray && !child.kids.empty() && child.kids.front().text == method;
    });
    if (found == panel.kids.end()) {
      statements.insert(statements.begin(), Sym(method));
      panel.kids.push_back(Arr(std::move(statements)));
    } else {
      found->kids.insert(found->kids.end(), std::make_move_iterator(statements.begin()),
                         std::make_move_iterator(statements.end()));
    }
  };
  constexpr std::string_view revision = "rbbz_scene_layout_revision";
  constexpr std::string_view mode = "rbbz_scene_layout_portrait";
  constexpr std::string_view update_method = "rbbz_update_scene_layout";
  const auto version = Var("rbbz_layout_version");
  const auto next = Var("rbbz_layout_portrait");
  const auto update = Cmd({Var("this"), Sym(update_method)});
  std::vector<Node> retain_styles;
  for (const auto& item : layout) {
    if (item.wide_list.empty()) continue;
    const auto held = Sym("rbbz_retained_" + item.name);
    // The original list directory stays resident while some controls reference
    // the compact style. Its owner releases it with the native panel.
    retain_styles.push_back(Cmd({Sym("new"), Sym("UIList"), held}));
    retain_styles.push_back(Cmd({held, Sym("copy"), Sym(item.name), Node::Int(0)}));
    retain_styles.push_back(Cmd({held, Sym("set_showing"), Sym("FALSE")}));
  }
  if (!retain_styles.empty()) append("finish_load", std::move(retain_styles));
  append("enter", {put(revision, Node::Int(uint32_t(-1))),
                   put(mode, Node::Int(uint32_t(-1))), update});
  append("poll", {update});
  panel.kids.push_back(Arr({Sym(revision), Node::Int(uint32_t(-1))}));
  panel.kids.push_back(Arr({Sym(mode), Node::Int(uint32_t(-1))}));
  panel.kids.push_back(Arr({Sym(update_method), Cmd({Sym("do"),
      Arr({version, read("revision")}),
      Cmd({Sym("unless"), Cmd({Sym("=="), version, property(revision)}),
           Cmd({Sym("do"), Arr({next, read("portrait")}),
                Cmd({Sym("unless"), Cmd({Sym("=="), next, property(mode)}),
                     Cmd({Sym("do"), Cmd({Sym("if_else"), next, switch_to(true), switch_to(false)}),
                          put(mode, next)})}), put(revision, version)})})})}));
}

std::vector<dtb::Node> MessagesUpdateRoots() {
  // Plan D7/M4: reuse the title's confirmation scene, list and input routing.
  // The host supplies the active feed's sentence when this screen is entered,
  // so a fetched feed can supersede the bundled version after payload creation.
  PanelSpec panel{"messages_update_panel", "messages_update_screen", "inbox_screen",
                  {"background_panel", "shell_music_panel", "menu_cache_panel",
                   "inbox_panel", "error_popup_panel"},
                  {InfoRow("messages_update_open", "Open releases",
                           "Closes the game and opens the releases page."),
                   InfoRow("messages_update_later", "Later", "Return to Messages.")},
                  "../pause/settings_confirmation.milo", "messages_update_message"};
  const auto is_symbol = [](const Node& node, std::string_view name) {
    return node.tag == dtb::kSymbol && node.text == name;
  };
  Node definition = PanelDefinition(panel);
  for (Node& member : definition.kids) {
    if (member.tag != dtb::kArray || member.kids.empty()) continue;
    if (is_symbol(member.kids[0], "enter")) {
      member.kids.push_back(Cmd({Sym("set"), Var("rbbz_messages_update_error_shown"),
                                 Node::Int(0)}));
      for (Node& statement : member.kids) {
        if (statement.tag == dtb::kCommand && statement.kids.size() == 3 &&
            is_symbol(statement.kids[0], "pause.lbl") &&
            is_symbol(statement.kids[1], "set_token_fmt") &&
            is_symbol(statement.kids[2], "messages_update_message")) {
          statement.kids[2] = Cmd({Sym("read_file"),
                                   Str("rbbz-messages/update/message")});
        }
      }
    } else if (is_symbol(member.kids[0], "select_row") && member.kids.size() == 2 &&
               member.kids[1].tag == dtb::kCommand) {
      for (Node& item : member.kids[1].kids) {
        if (item.tag != dtb::kArray || item.kids.empty()) continue;
        if (is_symbol(item.kids[0], "messages_update_open")) {
          item.kids = {Sym("messages_update_open"),
              Cmd({Sym("set"), Var("rbbz_messages_update_error_shown"), Node::Int(0)}),
              Cmd({Sym("pause.lbl"), Sym("set_token_fmt"),
                   Cmd({Sym("read_file"), Str("rbbz-messages/update/message")})}),
              Write("rbbz-messages/update/open-releases/0"),
          };
        } else if (is_symbol(item.kids[0], "messages_update_later")) {
          item.kids = {Sym("messages_update_later"), Leave()};
        }
      }
    }
  }
  // Browser opening runs on a host worker; the answer can arrive after the
  // button handler returns. Poll the guest's own label until the failure lands.
  definition.kids.push_back(Arr({Sym("poll"),
      Cmd({Sym("if"),
           Cmd({Sym("&&"),
                Cmd({Sym("!"), Var("rbbz_messages_update_error_shown")}),
                Cmd({Sym("file_exists"), Str("rbbz-messages/update/open-failed")})}),
           Cmd({Sym("do"),
                Cmd({Sym("pause.lbl"), Sym("set_token_fmt"),
                     Sym("messages_update_open_failed")}),
                Cmd({Sym("set"), Var("rbbz_messages_update_error_shown"),
                     Node::Int(1)})})})}));
  return {std::move(definition), ScreenDefinition(panel)};
}

std::vector<dtb::Node> DownloadRefreshRoots() {
  PanelSpec panel{kDownloadRefreshPanel, kDownloadRefreshScreen, "splash_screen",
                  MenuPanels(),
                  {InfoRow("rbbz_store_download_ignore", "", ""),
                   InfoRow("rbbz_store_download_refresh", "", "")},
                  "../pause/settings_confirmation.milo", "rbbz_store_download_refresh_prompt"};
  const Node prompt = Sym(kDownloadRefreshScreen);
  const Node target = Cmd({prompt, Sym("get"), Sym("back_screen")});
  const Node discover = Cmd({Sym("do"),
      Cmd({prompt, Sym("set"), Sym("discovery_return"), target}),
      Cmd({Sym("write_file"), Str("rbbz-store/discovery/begin"), Node::Int(0)}),
      Cmd({Sym("ui"), Sym("goto_screen"), Sym("server_connect_screen")})});
  Node definition = PanelDefinition(panel);
  for (Node& member : definition.kids) {
    if (member.tag == dtb::kArray && !member.kids.empty() && IsSymbol(member.kids[0], "select_row")) {
      member = Arr({Sym("select_row"),
          Cmd({Sym("switch"), Cmd({Sym(kList), Sym("selected_sym")}),
               Arr({Sym("rbbz_store_download_ignore"), Leave()}),
               Arr({Sym("rbbz_store_download_refresh"), discover})})});
    }
  }
  Node screen = ScreenDefinition(panel);
  screen.kids.push_back(Arr({Sym("discovery_return"), Node::Int(0)}));
  screen.kids.push_back(Arr({Sym("open"), Arr({Var("download_target")}),
      Cmd({prompt, Sym("set"), Sym("back_screen"), Var("download_target")}),
      Cmd({Sym("ui"), Sym("goto_screen"), prompt})}));
  screen.kids.push_back(Arr({Sym("finish"), Cmd({Sym("do"),
      Arr({Var("download_target"), Cmd({prompt, Sym("get"), Sym("discovery_return")})}),
      Cmd({prompt, Sym("set"), Sym("discovery_return"), Node::Int(0)}),
      Cmd({Sym("ui"), Sym("goto_screen"), Var("download_target")})})}));
  return {std::move(definition), std::move(screen)};
}

bool AddDeferredScreens(std::vector<dtb::Node>* nodes, std::string* reason) {
  Hit anchor;
  FindInRoots(nodes, IsFirstScreenSet, &anchor);
  if (!anchor.found || anchor.parent == nullptr) {
    if (reason) *reason = "no first_screen assignment after UI initialization";
    return false;
  }
  std::vector<Node> screens;
  for (const PanelSpec& panel : InSongPanels()) {
    screens.push_back(ScreenDefinition(panel));
  }
  for (const auto& [variable, value] : g_configuration.boot_booleans)
    screens.push_back(Cmd({Sym("set"), Var(variable), Node::Int(value ? 1 : 0)}));
  anchor.parent->kids.insert(anchor.parent->kids.begin() + anchor.index,
                             screens.begin(), screens.end());
  return true;
}

std::vector<std::string> PanelNames() {
  std::vector<std::string> out;
  for (const std::vector<PanelSpec>& context : {AllPanels(), InSongPanels()}) {
    for (const PanelSpec& panel : context) {
      out.push_back(panel.name);
    }
  }
  return out;
}

std::string PanelScene(std::string_view name) {
  if (name == "messages_update_panel" || name == kDownloadRefreshPanel)
    return "../pause/settings_confirmation.milo";
  if (!name.starts_with("settings_")) return {};
  for (const auto& context : {AllPanels(), InSongPanels()})
    for (const auto& panel : context)
      if (panel.name == name) return panel.scene;
  return {};
}

std::vector<std::string> ScreenNames() {
  std::vector<std::string> out;
  for (const std::vector<PanelSpec>& context : {AllPanels(), InSongPanels()}) {
    for (const PanelSpec& panel : context) {
      out.push_back(panel.screen);
    }
  }
  return out;
}

std::vector<std::string> PanelRowSymbols(std::string_view panel) {
  std::vector<std::string> out;
  for (const auto& context : {AllPanels(), InSongPanels()}) {
    for (const PanelSpec& candidate : context) {
      if (candidate.name != panel) continue;
      for (const Row& row : candidate.rows) out.push_back(row.symbol);
      return out;
    }
  }
  return out;
}

std::vector<std::string> BindingPanelNames() {
  std::vector<std::string> names;
  for (const auto& context : {AllPanels(), InSongPanels()})
    for (const PanelSpec& panel : context)
      if (LiveBindingRows(panel)) names.push_back(panel.name);
  return names;
}

std::vector<std::string> PanelBindingText(const std::string_view name,
                                          const input::EffectiveInput& snapshot) {
  static const std::map<std::string, std::vector<Row>> pages = [] {
    std::map<std::string, std::vector<Row>> result;
    for (const auto& context : {AllPanels(), InSongPanels()})
      for (const PanelSpec& panel : context)
        if (LiveBindingRows(panel)) result.emplace(panel.name, panel.rows);
    return result;
  }();
  const auto found = pages.find(std::string(name));
  if (found == pages.end()) return {};
  std::vector<std::string> lines;
  for (const Row& row : found->second) {
    const auto token = profile::ParseInputRowToken(row.setting);
    const std::vector<profile::remap::Source>* sources = nullptr;
    switch (token.kind) {
      case profile::InputRowKind::kMusicBinding:
        sources = snapshot.music.Effective(token.name);
        break;
      case profile::InputRowKind::kGeneralBinding:
        sources = snapshot.general.Effective(*profile::remap::ParseTarget(token.name),
                                             snapshot.invert_face_buttons);
        break;
      case profile::InputRowKind::kControllerBinding:
        sources = snapshot.controller.Effective(*profile::gameplay_remap::ParseAction(token.name));
        break;
      case profile::InputRowKind::kKeyboardMouseBinding:
        sources =
            snapshot.keyboard_mouse.Effective(*profile::gameplay_remap::ParseAction(token.name));
        break;
      default:
        // Keep ordinary rows as locale symbols so installed translations still apply.
        lines.push_back(row.symbol);
        continue;
    }
    lines.push_back(profile::BindingRowText(token, sources));
  }
  return lines;
}

std::vector<std::string> PauseRootRows(const bool provider_active) {
  // Derive the observer/legacy inline-list order from the authored root so its
  // captions cannot drift when the feature tree changes. Native pause symbols
  // retain the spelling used by retail's switch.
  std::vector<std::string> rows;
  const auto panels = AllPanels();
  for (const Row& row : panels.front().rows) {
    if (row.provider_only && !provider_active) continue;
    rows.push_back(row.symbol == "controls" ? "pause_controls"
        : row.symbol == "tutorial" ? "pause_tutorial" : row.symbol);
  }
  return rows;
}

std::vector<dtb::Node> MainMenuRouteBody() {
  return {Cmd({Sym(kRootScreen), Sym("set"), Sym("back_screen"), Sym("splash_screen")}),
          Cmd({Sym("ui"), Sym("goto_screen"), Sym(kRootScreen)})};
}

std::vector<dtb::Node> PauseRouteBody() {
  // Retail's own in-song behaviour, and the measured reason it is the one that ships: the pause
  // menu's HELP & OPTIONS row *switches the focus* to the pause panel's inline `options.lst`
  // (`{this update_focus options.lst}`). Four bodies that leave the pause list instead were tried
  // and all four fault the guest with `read of guest 0x00000024` on the pad's Confirm:
  // `{transition_to settings_pause_screen}` (retail's own primitive from that panel),
  // `{ui goto_screen settings_pause_screen}`, the focus switch followed by the jump in the same
  // frame, and the same with a retail panel in the destination screen. A control boot with this
  // record left pristine runs the in-song route clean, so the fault is the *row*, not our panel or
  // our screen.
  //
  // What that measurement does **not** say - and what P5b-r2 measured separately - is that the
  // switch those five rows are dispatched in cannot jump: retail's own `pause_controls` and `credits`
  // cases in that same switch jump to in-song screens and work. So the merge lives where retail's
  // own in-song options page lives: in `options.lst`'s contents (`MergePauseListRows`) and in the
  // cases that dispatch them (`AddPauseSwitchCase`). This row stays retail's statement.
  return {Cmd({Var("this"), Sym("update_focus"), Sym(kList)})};
}

bool RerouteRow(std::vector<dtb::Node>* nodes, const std::string_view row,
                const std::vector<dtb::Node>& body, std::string* reason) {
  auto refuse = [reason](const char* why) {
    if (reason != nullptr) *reason = why;
    return false;
  };
  if (nodes == nullptr || row.empty() || body.empty()) {
    return refuse("nothing to route");
  }
  Hit hit;
  FindInRoots(
      nodes, [&](const Node& node) { return IsRowCase(node) && IsSymbol(node.kids[0], row); },
      &hit);
  if (!hit.found || hit.parent == nullptr || !IsSwitchCommand(*hit.parent)) {
    return refuse("no {switch ...} case dispatching that row");
  }
  Node& kase = hit.parent->kids[hit.index];
  kase.kids.resize(1);  // keep the row symbol, drop whatever body the shipped case had
  for (const Node& statement : body) {
    kase.kids.push_back(statement);
  }
  if (reason != nullptr) reason->clear();
  return true;
}

// The main menu's option array: Play and Help & Options survive mobile exit hiding.
// Transcribed from `menu_options::FindOptionArray` (which owns the same idea for the live edit); it
// is repeated rather than shared because this module must not depend on that one's file logic.
bool IsMenuOptionArray(const Node& node) {
  if (node.tag != dtb::kArray) {
    return false;
  }
  bool first = false;
  bool last = false;
  for (const Node& kid : node.kids) {
    first = first || (kid.tag == dtb::kSymbol && kid.text == "splash_start");
    last = last || (kid.tag == dtb::kSymbol &&
                    (kid.text == "splash_exit" || kid.text == "splash_options"));
  }
  return first && last;
}

// Erases `row` from every menu option array under `node`. True when something was removed.
bool RemoveFromOptionArrays(Node* node, const std::string_view row) {
  bool removed = false;
  if (node == nullptr) {
    return false;
  }
  if (IsMenuOptionArray(*node)) {
    const auto before = node->kids.size();
    std::erase_if(node->kids, [&](const Node& kid) {
      return kid.tag == dtb::kSymbol && kid.text == row;
    });
    removed = removed || node->kids.size() != before;
  }
  for (Node& kid : node->kids) {
    removed = RemoveFromOptionArrays(&kid, row) || removed;
  }
  return removed;
}

bool RemoveRow(std::vector<dtb::Node>* nodes, const std::string_view row, std::string* reason) {
  auto refuse = [reason](const char* why) {
    if (reason != nullptr) *reason = why;
    return false;
  };
  if (nodes == nullptr || row.empty()) {
    return refuse("nothing to remove");
  }
  bool removed = false;
  Hit hit;
  FindInRoots(
      nodes, [&](const Node& node) { return IsRowCase(node) && IsSymbol(node.kids[0], row); },
      &hit);
  if (hit.found && hit.parent != nullptr && IsSwitchCommand(*hit.parent)) {
    hit.parent->kids.erase(hit.parent->kids.begin() + static_cast<ptrdiff_t>(hit.index));
    removed = true;
  }
  for (Node& root : *nodes) {
    removed = RemoveFromOptionArrays(&root, row) || removed;
  }
  if (!removed) {
    return refuse("the row is in neither a case table nor a menu option list");
  }
  if (reason != nullptr) reason->clear();
  return true;
}

// The P1 prototype's two edits (`AddPanelLoad` into ui/gen/ui.dtb, `AddMainMenuRow` into the splash
// option array) are gone with the Advanced Settings row they served: the merge re-points the retail
// `splash_options` / `pause_options` rows (RerouteRow above) instead, so a payload generated from the
// retail records has no trace of `advanced_settings`. The one row this package *adds* is the Play
// Current Song entry (`AddPlayCurrentSongRow`), which is a feature of the menu rather than a way in
// to the settings surface.

std::vector<dtb::Node> InSongRowBody(const std::string_view screen) {
  return {EnterScreen(InSongDestination(screen))};
}

bool MergePauseListRows(std::vector<dtb::Node>* nodes, std::string* reason) {
  auto refuse = [reason](const char* why) {
    if (reason != nullptr) *reason = why;
    return false;
  };
  if (nodes == nullptr) {
    return refuse("nothing to edit");
  }
  Hit hit;
  FindInRoots(
      nodes,
      [](const Node& node) {
        return node.tag == dtb::kCommand && node.kids.size() == 3 &&
               IsSymbol(node.kids[0], kListName) && IsSymbol(node.kids[1], "set_data");
      },
      &hit);
  if (!hit.found || hit.parent == nullptr || !IsBlock(*hit.parent)) {
    return refuse("no {options.lst set_data ...} statement to merge into");
  }
  const Node& statement = hit.parent->kids[hit.index];
  const Node& array = statement.kids[2];
  const std::vector<std::string> retail = RetailPauseRows();
  if (array.tag != dtb::kArray || array.kids.size() != retail.size()) {
    return refuse("the inline list is no longer filled with retail's five rows");
  }
  for (size_t i = 0; i < retail.size(); ++i) {
    if (!IsSymbol(array.kids[i], retail[i])) {
      return refuse("the inline list is no longer filled with retail's five rows");
    }
  }
  // The fill becomes a pair, chosen by the provider gate: the six-row list where an Ultimate payload
  // is active, the five-row one where it is not. `if_else` rather than two statements, because only
  // one of them may run.
  const Node gate =
      Cmd({Sym("if_else"), Cmd({Sym("file_exists"), Str(kProviderQuery)}), FillList(PauseRootRows(true)),
           FillList(PauseRootRows(false))});
  hit.parent->kids[hit.index] = gate;
  if (reason != nullptr) reason->clear();
  return true;
}

bool AddPauseSwitchCase(std::vector<dtb::Node>* nodes, const std::string_view row,
                        const std::vector<dtb::Node>& body, std::string* reason) {
  auto refuse = [reason](const char* why) {
    if (reason != nullptr) *reason = why;
    return false;
  };
  if (nodes == nullptr || row.empty() || body.empty()) {
    return refuse("nothing to add");
  }
  // The switch that dispatches the inline list: the one carrying retail's own `pause_controls` case.
  // That symbol is a row of `options.lst` only, so it identifies the table without depending on the
  // switch's position in the file.
  Hit hit;
  FindInRoots(
      nodes,
      [](const Node& node) {
        if (node.tag != dtb::kCommand || node.kids.size() < 2 ||
            !IsSymbol(node.kids[0], "switch")) {
          return false;
        }
        for (size_t i = 1; i < node.kids.size(); ++i) {
          if (IsRowCase(node.kids[i]) && IsSymbol(node.kids[i].kids[0], "pause_controls")) {
            return true;
          }
        }
        return false;
      },
      &hit);
  if (!hit.found || hit.parent == nullptr) {
    return refuse("no {switch ...} dispatching the pause panel's inline list");
  }
  Node& table = hit.parent->kids[hit.index];
  // A switch takes its first matching case, so a second case for the same row would be dead code
  // that looks alive in a dump. Refuse instead.
  for (const Node& child : table.kids) {
    if (IsRowCase(child) && IsSymbol(child.kids[0], row)) {
      return refuse("the switch already dispatches that row; use RerouteRow to replace it");
    }
  }
  std::vector<Node> kase = {Sym(row)};
  for (const Node& statement : body) {
    kase.push_back(statement);
  }
  table.kids.push_back(Arr(std::move(kase)));
  if (reason != nullptr) reason->clear();
  return true;
}

// The same operation on the main menu's switch, found by the case every splash record dispatches:
// `splash_start`. Appended, never inserted before a retail case (a switch takes its first match),
// and refused when the row already has a case.
bool AddMainMenuSwitchCase(std::vector<dtb::Node>* nodes, const std::string_view row,
                           const std::vector<dtb::Node>& body, std::string* reason) {
  auto refuse = [reason](const char* why) {
    if (reason != nullptr) *reason = why;
    return false;
  };
  if (nodes == nullptr || row.empty() || body.empty()) {
    return refuse("nothing to add");
  }
  Hit hit;
  FindInRoots(
      nodes,
      [](const Node& node) {
        if (node.tag != dtb::kCommand || node.kids.size() < 2 ||
            !IsSymbol(node.kids[0], "switch")) {
          return false;
        }
        for (size_t i = 1; i < node.kids.size(); ++i) {
          if (IsRowCase(node.kids[i]) && IsSymbol(node.kids[i].kids[0], "splash_start")) {
            return true;
          }
        }
        return false;
      },
      &hit);
  if (!hit.found || hit.parent == nullptr) {
    return refuse("no {switch ...} dispatching the main menu's option list");
  }
  Node& table = hit.parent->kids[hit.index];
  for (const Node& child : table.kids) {
    if (IsRowCase(child) && IsSymbol(child.kids[0], row)) {
      return refuse("the switch already dispatches that row; use RerouteRow to replace it");
    }
  }
  std::vector<Node> kase = {Sym(row)};
  for (const Node& statement : body) {
    kase.push_back(statement);
  }
  table.kids.push_back(Arr(std::move(kase)));
  if (reason != nullptr) reason->clear();
  return true;
}

// Inserts a symbol into the main menu's option array, directly after `after_row`. The array is the
// one `IsMenuOptionArray` recognises (it holds both `splash_start` and `splash_options`), which is the
// same identification the live edit uses (`menu_options::FindOptionArray`); the insertion is refused
// when the row is already an element, so a second pass cannot duplicate it.
bool InsertMenuRow(std::vector<dtb::Node>* nodes, const std::string_view after_row,
                   const std::string_view row, std::string* reason) {
  auto refuse = [reason](const char* why) {
    if (reason != nullptr) *reason = why;
    return false;
  };
  if (nodes == nullptr || after_row.empty() || row.empty()) {
    return refuse("nothing to insert");
  }
  Hit hit;
  FindInRoots(nodes, [](const Node& node) { return IsMenuOptionArray(node); }, &hit);
  if (!hit.found || hit.parent == nullptr) {
    return refuse("no main menu option array to insert into");
  }
  Node& array = hit.parent->kids[hit.index];
  size_t anchor = array.kids.size();
  for (size_t i = 0; i < array.kids.size(); ++i) {
    if (IsSymbol(array.kids[i], row)) {
      return refuse("the option array already carries that row");
    }
    if (IsSymbol(array.kids[i], after_row)) {
      anchor = i;
    }
  }
  if (anchor == array.kids.size()) {
    return refuse("the option array does not carry the row to insert after");
  }
  array.kids.insert(array.kids.begin() + static_cast<ptrdiff_t>(anchor) + 1, Sym(row));
  if (reason != nullptr) reason->clear();
  return true;
}

// A "before another row" insertion was tried for the store entry and removed again: it produced a
// row whose label drew and whose navigation the list skipped (measured 2026-10-20; see
// AddRhythmVerseRow). The position that works is the retail store row's own, after `splash_dlc`.

// ------------------------------------------------------------------------------------------------
// The owner's main-menu order (2026-10-23)
// ------------------------------------------------------------------------------------------------
//
// Play, Play Current Song, RhythmVerse, Refresh Songs, then retail's rows, then Exit Game - which is
// always last, so a player reaching for it never reads past the rows this project added. The rows
// are re-ordered *in place*: the array's own elements are permuted among the positions they already
// occupy, and every directive keeps its slot, because a conditional is not a row and moving one
// would move whatever else it guards.
constexpr char kMainMenuStartRow[] = "splash_start";
constexpr char kMainMenuExitRow[] = "splash_exit";
// `splash_dlc` is `menu_options::kDlcRowKey` - R7's refresh row. The literal is repeated here
// because this module does not include that header; settings_screen_tests pins the two spellings.
constexpr char kMainMenuRefreshRow[] = "splash_dlc";

constexpr const char* kMainMenuOrder[] = {
    kMainMenuStartRow,     kPlayCurrentRow,       kRhythmVerseRow,
    kMainMenuRefreshRow,   kDownloadContentRow,   "splash_leaderboard",
    "splash_achievements", kMainMenuRow,           "splash_upgrade",
};
// A row the table above does not name keeps its relative order in this rank: after every named
// row, before Exit Game. An unknown row is therefore neither dropped nor promoted.
constexpr size_t kUnnamedRowRank = std::size(kMainMenuOrder);
constexpr size_t kExitRowRank = kUnnamedRowRank + 1;

size_t MainMenuRank(std::string_view row) {
  for (size_t i = 0; i < std::size(kMainMenuOrder); ++i) {
    if (row == kMainMenuOrder[i]) {
      return i;
    }
  }
  return row == kMainMenuExitRow ? kExitRowRank : kUnnamedRowRank;
}

// `#ifndef` (tag 0x23): the other directive that opens a conditional block. `ui/dtb_author.h` names
// `kIfdef` and `kEndif` only; a block is treated the same whichever directive opens it.
constexpr uint32_t kMenuIfndef = 0x23;

// The `#ifdef`/`#ifndef` block that holds `row` and nothing else, when the array has one: retail's
// record parks `splash_exit` inside `#ifdef HX_XBOX ... #endif` (the payload's lists it as an
// element of its own). `begin` is the directive, `end` its matching `#endif`.
bool ParkedRowBlock(const Node& array, std::string_view row, size_t* begin, size_t* end) {
  for (size_t i = 0; i < array.kids.size(); ++i) {
    if (array.kids[i].tag != dtb::kIfdef && array.kids[i].tag != kMenuIfndef) {
      continue;
    }
    int depth = 0;
    bool holds_row = false;
    bool holds_other = false;
    size_t close = array.kids.size();
    for (size_t j = i; j < array.kids.size(); ++j) {
      const Node& kid = array.kids[j];
      if (kid.tag == dtb::kIfdef || kid.tag == kMenuIfndef) {
        ++depth;
        holds_other = holds_other || j != i;  // a nested conditional is structure, not a row
      } else if (kid.tag == dtb::kEndif) {
        if (--depth == 0) {
          close = j;
          break;
        }
      } else if (IsSymbol(kid, row)) {
        holds_row = true;
      } else {
        holds_other = true;
      }
    }
    if (close == array.kids.size()) {
      continue;  // not closed inside the array: not a block this edit may move
    }
    if (holds_row && !holds_other) {
      *begin = i;
      *end = close;
      return true;
    }
  }
  return false;
}

// The main menu's option array in either shipped shape. A direct `splash_start` element is what no
// other array carries; Help & Options remains present when mobile hides Exit Game.
bool IsMainMenuArray(const Node& node) {
  if (node.tag != dtb::kArray) {
    return false;
  }
  bool start = false;
  for (const Node& kid : node.kids) {
    if (IsSymbol(kid, kMainMenuStartRow)) {
      start = true;
    }
  }
  if (!start) {
    return false;
  }
  size_t begin = 0;
  size_t end = 0;
  for (const Node& kid : node.kids) {
    if (IsSymbol(kid, kMainMenuExitRow) || IsSymbol(kid, "splash_options")) {
      return true;
    }
  }
  return ParkedRowBlock(node, kMainMenuExitRow, &begin, &end) ||
         ParkedRowBlock(node, "splash_options", &begin, &end);
}

// ------------------------------------------------------------------------------------------------
// The "Play Current Song" entry (owner feature, 2026-10-14)
// ------------------------------------------------------------------------------------------------
// The host identifies the advancing stream through file_exists probes. The song key
// MUST be a Symbol: SongMgr's native handler does not convert a String payload.
// Metadata is validated, made current on the song panel, mounted and passed through
// the title's song_chosen handler, preserving the retail/Ultimate flow. Missing audio
// or metadata gets an explicit message instead of a silent no-op or null dereference.
// See docs/engine/main-menu.md section 7.2 for the runtime evidence.
namespace {
constexpr char kPlaySongVar[] = "rbbz_play_song";
constexpr char kPlayIdVar[] = "rbbz_play_id";
constexpr char kPlayDataVar[] = "rbbz_play_data";

Node SetVar(const std::string_view name, Node value) {
  return Cmd({Sym("set"), Var(name), std::move(value)});
}

std::vector<Node> PlayCurrentSongBody(bool ultimate_provider) {
  // SongMgr::Handle at 0x8244938C reads a Symbol payload (0x823F94A0), not a
  // string. A string's DataArray pointer was being looked up as a symbol, returning
  // zero even for songs already in the library. Preserve the package's spelling.
  // The pool grows after boot. Read the captured selection as a native Symbol
  // instead of baking a list that would omit every background-prepared song.
  std::vector<Node> statements{
      Cmd({Sym("file_exists"), Str("rbbz-play/begin")}),
      SetVar(kPlaySongVar, Cmd({Sym("read_file"), Str("rbbz-play/song")}))};
  const auto unavailable = [](const char* reason) {
    return Cmd({Sym("do"),
        Cmd({Sym("file_exists"), Str(std::string("rbbz-play/result/") + reason)}),
        Write("rbbz-notice/play-current")});
  };
  std::vector<Node> choose_body{Sym("do"),
      Cmd({Sym("file_exists"), Str("rbbz-play/result/resolved")}),
      // The metadata also becomes the panel's current song, so returning to the library
      // and the power-up flow agree with the song handed to the loading screen.
      Cmd({Sym("song_select_panel"), Sym("set_current_song"), Var(kPlayDataVar)})};
  if (ultimate_provider) {
    // set_current_song only updates the native panel. Ultimate normally sets these
    // globals in update_current_song (or SELECT_MSG's random-song branch). The
    // shortcut bypasses both, so a previous selection's $pb used to leak into
    // an unplayed song's HUD. Use the resolved metadata, never the list cursor.
    for (const auto& [variable, method] :
         {std::pair{"cur_song_name", "title"}, {"cur_song_artist", "artist"},
          {"cur_song_short_name", "short_name"}, {"cur_song_id", "id"}}) {
      choose_body.push_back(SetVar(variable, Cmd({Var(kPlayDataVar), Sym(method)})));
    }
    choose_body.push_back(SetVar("pb", Sym("FALSE")));
    choose_body.push_back(Cmd({Sym("do"),
        Arr({Var("rbbz_play_score"),
             Cmd({Sym("find"), Var("scoresArray"), Var("cur_song_id")})}),
        Cmd({Sym("if"), Cmd({Sym("&&"), Var("show_pb"), Var("rbbz_play_score"),
            Cmd({Sym("!"), Cmd({Sym("user_mgr"), Sym("is_participating_user_online")})})}),
            SetVar("pb", Cmd({Sym("elem"), Var("rbbz_play_score"), Node::Int(1)}))})}));
  }
  choose_body.insert(choose_body.end(), {
      Cmd({Sym("loading_screen"), Sym("set_song"), Var(kPlayDataVar)}),
      Cmd({Sym("song_select_panel"), Sym("mount_current_content"), Var(kPlayIdVar)}),
      Cmd({Sym("song_select_screen"), Sym("song_chosen"),
           Cmd({Sym("user_mgr"), Sym("get_participating_user")})})});
  const Node choose = Cmd(std::move(choose_body));
  statements.push_back(Cmd({Sym("if_else"), Cmd({Sym("!="), Var(kPlaySongVar), Sym("")}),
      Cmd({Sym("do"),
           SetVar(kPlayIdVar,
                  Cmd({Sym("song_mgr"), Sym("get_song_id_from_short_name"), Var(kPlaySongVar)})),
           Cmd({Sym("if_else"), Cmd({Sym("!="), Var(kPlayIdVar), Node::Int(0)}),
                Cmd({Sym("do"),
                     SetVar(kPlayDataVar, Cmd({Sym("song_mgr"), Sym("data"), Var(kPlayIdVar)})),
                     Cmd({Sym("if_else"), Var(kPlayDataVar), choose, unavailable("missing-data")})}),
                unavailable("missing-name")})}),
      unavailable("no-track")}));
  return statements;
}
}  // namespace

bool AddPlayCurrentSongRow(std::vector<dtb::Node>* nodes, std::string* reason,
                           bool ultimate_provider) {
  auto refuse = [reason](const char* why) {
    if (reason != nullptr) *reason = why;
    return false;
  };
  if (nodes == nullptr) {
    return refuse("nothing to edit");
  }
  if (!g_configuration.play_current_song && !g_configuration.menu_refresh_trial) {
    return refuse("the Play Current Song setting is off");
  }
  if (g_configuration.menu_music_songs.empty() && !g_configuration.menu_refresh_trial) {
    return refuse("the boot has no DLC menu-music song to play");
  }
  // The row first - a refusal there leaves the record untouched - and then the case that
  // dispatches it. A caller that treats any refusal as fatal (settings/menu_payload.cpp does)
  // therefore never ships a row without its case.
  if (!InsertMenuRow(nodes, "splash_start", kPlayCurrentRow, reason)) {
    return false;
  }
  return AddMainMenuSwitchCase(nodes, kPlayCurrentRow,
                               PlayCurrentSongBody(ultimate_provider), reason);
}

bool AddDownloadContentRow(std::vector<dtb::Node>* nodes, std::string* reason) {
  auto refuse = [reason](const char* why) {
    if (reason != nullptr) *reason = why;
    return false;
  };
  if (nodes == nullptr) {
    return refuse("nothing to edit");
  }
  if (!g_configuration.download_content_row && !g_configuration.menu_refresh_trial) {
    return refuse("the Download Content row is off");
  }
  // The shipped action, exactly as the retail record carries it. The option array also lists
  // `splash_dlc` as a bare symbol, so the case is told apart by its second element being a
  // statement rather than another row name.
  Hit hit;
  FindInRoots(
      nodes,
      [](const Node& node) {
        if (node.tag != dtb::kArray || node.kids.size() < 2 ||
            node.kids[0].tag != dtb::kSymbol || node.kids[0].text != "splash_dlc") {
          return false;
        }
        const auto tag = node.kids[1].tag;
        return tag == dtb::kCommand || tag == dtb::kArray || tag == dtb::kProperty;
      },
      &hit);
  if (!hit.found || hit.parent == nullptr) {
    return refuse("the splash record carries no downloadable-content case to restore");
  }
  // Copy before the tree is edited: InsertMenuRow reallocates the option array.
  const Node shipped = hit.parent->kids[hit.index];
  std::vector<Node> body(shipped.kids.begin() + 1, shipped.kids.end());
  if (body.empty()) {
    return refuse("the downloadable-content case carries no action");
  }
  // The row first - a refusal there leaves the record untouched - and then its case. RerouteRow
  // (called by menu_payload after this) can then take `splash_dlc` over for R7 without the retail
  // action being lost.
  if (!InsertMenuRow(nodes, "splash_dlc", kDownloadContentRow, reason)) {
    return false;
  }
  return AddMainMenuSwitchCase(nodes, kDownloadContentRow, body, reason);
}

bool AddRhythmVerseRow(std::vector<dtb::Node>* nodes, std::string* reason) {
  auto refuse = [reason](const char* why) {
    if (reason != nullptr) *reason = why;
    return false;
  };
  if (nodes == nullptr) {
    return refuse("nothing to edit");
  }
  if (!g_configuration.rhythmverse_row) {
    return refuse("the RhythmVerse store records are unavailable");
  }
  // The retail array lists `splash_dlc` last, after `splash_exit`; the store entry is appended in
  // that same place, and it is the only position measured to be *selectable*: inserted before
  // `splash_exit` instead, the row drew its label and the list skipped it while navigating
  // (measured 2026-10-20, both a 3-down and a 4-down route landed on EXIT GAME while the highlight
  // shot showed the row on screen). With R5's hidden rows baked into this record (HideMenuRows),
  // the entry is also on the visible page - the seventh row that was off it is what put it there.
  // Where the row is drawn is `OrderMainMenuRows`'s business: it permutes the array after every
  // insertion, so the row can sit third while being inserted at the one position measured to
  // navigate.
  const char* anchor = "splash_dlc";
  Hit hit;
  FindInRoots(nodes, [](const Node& node) { return IsSymbol(node, kDownloadContentRow); }, &hit);
  if (hit.found) {
    anchor = kDownloadContentRow;
  }
  if (!InsertMenuRow(nodes, anchor, kRhythmVerseRow, reason)) {
    return false;
  }
  // The store without Xbox LIVE: the retail gate is `is_participating_user_online`, and this row
  // deliberately asks the host instead. The one condition is the store's own master switch, read
  // live at press time so switching it off stops the press without a restart. P9-11 retired the
  // diagnostic destination this case used to take (`store_search_diagnostic` into the authored key
  // pages): the search is typed on the title's own keyboard inside the store now, so the row always
  // opens the store.
  // P9-10: a press whose catalogue holds nothing because the site could not be reached says so
  // instead of opening a store with an empty list, and asks for a fresh walk. The retry write
  // comes first and the popup last, so nothing re-focuses after the panel takes the focus; both
  // are the channel's established shapes (`{write_file <path> 0}`, and `error_popup_panel
  // show_popup <token> <return panel>`, which retail's own `splash_dlc` case uses on this screen).
  // The row and the tabs are never hidden on a failure (owner scope, 2026-10-22): the press says
  // what happened and tries again.
  const Node retry_write =
      Cmd({Sym("write_file"), Str(store::kCatalogueRetryCommand), Node::Int(0)});
  const Node failure_popup = Cmd({Sym("error_popup_panel"), Sym("show_popup"),
                                  Sym(kStoreUnreachableKey), Sym("splash_panel")});
  const Node unreachable = Cmd({Sym("do"), retry_write, failure_popup});
  const Node store_entry = Cmd({Sym("ui"), Sym("goto_screen"), Sym("store_menu_screen")});
  const std::vector<Node> body{
      Cmd({Sym("if"), Cmd({Sym("file_exists"), Str(store::kStoreEnabledQuery)}),
           Cmd({Sym("if_else"), Cmd({Sym("file_exists"), Str(store::kCatalogueFailedQuery)}),
                unreachable, store_entry})})};
  return AddMainMenuSwitchCase(nodes, kRhythmVerseRow, body, reason);
}

// Removes the named rows from every main-menu option array - the same decision
// `menu_filter::HideRows` makes in the retail bytes, applied to the record this payload generates.
// It has to be here as well as there: the in-flight edit is refused for the splash record when it
// spans two ark reads and the guest has already copied the first half (measured 2026-10-20: the
// boot warned that an edit at ark offset 16041952 reached into 14368 bytes it did not carry and
// "was not delivered"), and with that edit missing the menu still draws the rows the player hid -
// which is what pushed P1's seventh row off the visible page.
bool HideMenuRows(std::vector<dtb::Node>* nodes, const std::vector<std::string>& rows,
                  std::string* reason) {
  auto refuse = [reason](std::string why) {
    if (reason != nullptr) *reason = std::move(why);
    return false;
  };
  if (nodes == nullptr) {
    return refuse("nothing to edit");
  }
  if (rows.empty()) {
    if (reason != nullptr) reason->clear();
    return true;
  }
  size_t removed = 0;
  for (const std::string& row : rows) {
    if (row.empty()) {
      continue;
    }
    for (dtb::Node& root : *nodes) {
      if (RemoveFromOptionArrays(&root, row)) {
        ++removed;
        break;
      }
    }
  }
  if (removed == 0) {
    return refuse("none of the named rows are in the option list");
  }
  if (reason != nullptr) reason->clear();
  return true;
}

// The owner's order, applied to whichever splash record the boot reads - the payload's copy or
// retail's own - so the menu reads the same on both targets.
//
// A *slot* of the array is one row element, or one whole `#ifdef ... #endif` block whose contents
// are nothing but row symbols (retail parks `splash_exit` in one; both records park
// `splash_achievements` in one). Slots are permuted among the index ranges they already occupy, by
// `MainMenuRank`, and a block travels with its directives - so the conditional stack can never end
// up unbalanced, which the title's loader does not survive (docs/engine/main-menu.md §3). Anything
// that is not a row slot - a directive without an owner, a block carrying non-row content - keeps
// its place, and Exit Game's rank is last in every shape.
struct MenuRowSlot {
  size_t begin = 0;  // the slot's first index in the array
  size_t end = 0;    // its last index (`begin` for a single symbol)
  size_t rank = 0;   // the best (lowest) rank of the rows it carries
};

bool OrderMainMenuRows(std::vector<dtb::Node>* nodes, std::string* reason) {
  auto refuse = [reason](const char* why) {
    if (reason != nullptr) *reason = why;
    return false;
  };
  if (nodes == nullptr) {
    return refuse("nothing to edit");
  }
  Hit hit;
  FindInRoots(nodes, [](const Node& node) { return IsMainMenuArray(node); }, &hit);
  if (!hit.found || hit.parent == nullptr) {
    return refuse("no main menu option array to order");
  }
  Node& array = hit.parent->kids[hit.index];

  std::vector<MenuRowSlot> slots;
  for (size_t i = 0; i < array.kids.size();) {
    const Node& kid = array.kids[i];
    if (kid.tag == dtb::kIfdef || kid.tag == kMenuIfndef) {
      // The matching `#endif`, counting nested conditionals.
      int depth = 0;
      size_t close = array.kids.size();
      bool rows_only = true;
      size_t rank = kExitRowRank + 1;
      for (size_t j = i; j < array.kids.size(); ++j) {
        const Node& inner = array.kids[j];
        if (inner.tag == dtb::kIfdef || inner.tag == kMenuIfndef) {
          ++depth;
          if (j != i) rows_only = false;  // a nested conditional is structure, not a row
        } else if (inner.tag == dtb::kEndif) {
          if (--depth == 0) {
            close = j;
            break;
          }
        } else if (inner.tag == dtb::kSymbol) {
          rank = std::min(rank, MainMenuRank(inner.text));
        } else {
          rows_only = false;  // a scalar or a block: not a row, so the block is not a slot
        }
      }
      if (close != array.kids.size() && rows_only && rank <= kExitRowRank) {
        slots.push_back({i, close, rank});
      }
      i = close == array.kids.size() ? i + 1 : close + 1;
      continue;
    }
    if (kid.tag == dtb::kSymbol) {
      slots.push_back({i, i, MainMenuRank(kid.text)});
    }
    ++i;
  }
  if (slots.empty()) {
    return refuse("the option array carries no rows");
  }

  // The permutation: slot indices in `slots`, ordered by rank, ties keeping the shipped order.
  std::vector<size_t> order(slots.size());
  for (size_t i = 0; i < order.size(); ++i) {
    order[i] = i;
  }
  std::stable_sort(order.begin(), order.end(),
                   [&slots](size_t left, size_t right) { return slots[left].rank < slots[right].rank; });

  // Rebuild the array in place: at each slot's own range, write the next slot's nodes.
  std::vector<Node> rebuilt;
  rebuilt.reserve(array.kids.size());
  size_t next = 0;
  for (size_t i = 0; i < array.kids.size();) {
    size_t slot = slots.size();
    for (size_t s = 0; s < slots.size(); ++s) {
      if (slots[s].begin == i) {
        slot = s;
        break;
      }
    }
    if (slot == slots.size()) {
      rebuilt.push_back(std::move(array.kids[i]));
      ++i;
      continue;
    }
    const MenuRowSlot& source = slots[order[next++]];
    for (size_t j = source.begin; j <= source.end; ++j) {
      rebuilt.push_back(std::move(array.kids[j]));
    }
    i = slots[slot].end + 1;
  }
  array.kids = std::move(rebuilt);
  if (reason != nullptr) reason->clear();
  return true;
}

const MenuConfiguration& CurrentMenuConfiguration() { return g_configuration; }

bool UsesRenderScaleWheel(std::string_view panel) {
  return !g_configuration.mobile_video_modes &&
      (panel == "settings_scale_panel" || panel == "settings_scale_pause_panel" ||
      (g_configuration.render_scales_in_display &&
       (panel == "settings_display_panel" || panel == "settings_display_pause_panel")));
}
bool AddLocaleEntry(std::vector<dtb::Node>* nodes, const std::string_view key,
                    const std::string_view text, std::string* reason) {
  auto refuse = [reason](const char* why) {
    if (reason != nullptr) *reason = why;
    return false;
  };
  if (nodes == nullptr || key.empty() || text.empty()) {
    return refuse("nothing to add");
  }
  for (const Node& root : *nodes) {
    if (root.tag != dtb::kArray || root.kids.empty()) {
      continue;
    }
    if (IsSymbol(root.kids[0], key)) {
      return refuse("the locale already has that key");
    }
  }
  nodes->push_back(Arr({Sym(key), Str(text)}));
  if (reason != nullptr) reason->clear();
  return true;
}

bool ReplaceLocaleEntry(std::vector<dtb::Node>* nodes, const std::string_view key,
                        const std::string_view from, const std::string_view to,
                        std::string* reason) {
  auto refuse = [reason](const char* why) {
    if (reason != nullptr) *reason = why;
    return false;
  };
  if (nodes == nullptr || key.empty() || from.empty() || to.empty()) {
    return refuse("nothing to replace");
  }
  for (Node& root : *nodes) {
    if (root.tag != dtb::kArray || root.kids.size() < 2) {
      continue;
    }
    if (!IsSymbol(root.kids[0], key) || root.kids[1].tag != dtb::kString) {
      continue;
    }
    if (root.kids[1].text == to) {
      // Already rewritten - an idempotent second pass, not an error.
      if (reason != nullptr) reason->clear();
      return true;
    }
    if (root.kids[1].text != from) {
      // A locale that carries a different label for the key (a translation, or a title whose
      // string changed) is left exactly as it ships.
      if (reason != nullptr) *reason = "the entry carries a different label";
      return true;
    }
    root.kids[1].text = to;
    if (reason != nullptr) reason->clear();
    return true;
  }
  // The key is absent here (a locale that does not carry it): nothing to do.
  if (reason != nullptr) *reason = "the locale has no such entry";
  return true;
}

// Every locale entry the surface adds, again derived from the table. A row with an empty label is a
// retail row symbol whose text the installed locale already carries, so nothing is added for it.
std::vector<std::pair<std::string, std::string>> Labels(std::string_view locale) {
  std::vector<std::pair<std::string, std::string>> out;

  out.emplace_back("settings_menu_music", "Background Music");
  out.emplace_back("settings_linked_message", "This change also changes linked settings. Continue?");
  out.emplace_back("settings_face_order_switch", "Swap menu A/B and X/Y to match Switch?");
  out.emplace_back("settings_face_order_standard", "Restore standard A/B and X/Y in menus?");
  out.emplace_back("settings_controller_capture_warning_message",
                   "Custom controller binds turn off presets. Set each controller action yourself. Continue?");
  for (const auto& prompt : settings::dependencies::Prompts())
    out.emplace_back("settings_linked_" + SymbolToken(prompt.key),
                     localization::Text(locale, prompt.catalog_key));
  out.emplace_back("settings_restart_message", "Settings saved. Restart the game to apply these changes.");
  if (!g_configuration.manual_restart) {
    out.emplace_back("settings_restart_error", "The game could not restart. Close this message and start the game again to apply your saved changes.");
  }
  out.emplace_back("settings_restore_recommended_message", "Apply Recommended Settings and reset controls? Scores and earned achievements are kept.");
  out.emplace_back("settings_restore_vanilla_message", "Apply Vanilla Settings and reset controls? Scores and earned achievements are kept.");
  out.emplace_back("settings_display_confirm_message", "Keep this window mode? It will revert in 15 seconds.");
  out.emplace_back("settings_render_scale_warning",
                   "Blitz may crash with this render scale on this device. Continue?");
  out.emplace_back(kRenderScaleRecommended, "Fixed tiers");
  out.emplace_back("settings_display_preview_error", "The window mode could not be previewed. Try again.");
  out.emplace_back("settings_display_keep_error", "The window mode was not saved. Check the display and try again, or Revert.");
  out.emplace_back("settings_save_error_message", "Settings could not be saved. Check that the settings folder is writable, then try again.");
  out.emplace_back("settings_save_error_provider", "Saved, but the Ultimate mod's own settings file could not be written. Close this message and try again.");
  out.emplace_back("settings_save_error_conflict", "Something else changed the settings file. Close this message and try again.");
  out.emplace_back("settings_save_error_other", "Settings could not be saved. Close this message and try again; if it keeps failing, restart the game.");
  out.emplace_back("settings_achievements_message", "Unlock the four online achievements? This cannot be undone.");
  out.emplace_back(kUnhideSongsMessage,
      "Unhide all %i hidden songs? Songs hidden after a loading failure may fail again.");
  auto add = [&out](const std::string& key, const std::string& text) {
    for (const auto& item : out) {
      if (item.first == key) {
        return;
      }
    }
    out.emplace_back(key, text);
  };
  const auto translate = [locale](std::string_view family, std::string_view symbol,
                                  const std::string& original) {
    const auto translated = localization::Find(locale,
        "recomp.settings." + std::string(family) + "." + std::string(symbol));
    return translated.empty() ? original : std::string(translated);
  };
  const std::string separator(localization::Text(locale, "recomp.settings.value_separator"));
  for (const PanelSpec& panel : AllPanels(locale)) {
    for (const Row& row : panel.rows) {
      if (row.label.empty()) {
        continue;
      }
      const bool scale_on_display = g_configuration.render_scales_in_display &&
                                    (row.symbol == kInterfaceScale || row.symbol == kGameplayScale);
      const std::string label = translate("label", scale_on_display ? row.symbol + "_inline"
                                                                    : row.LocaleSymbol(), row.label);
      if (row.kind == Kind::kBool) {
        const bool visibility = row.visibility != Row::Visibility::kToggle;
        const bool shows_when_on = row.visibility == Row::Visibility::kShowWhenOn;
        const auto state_label = [&](bool on) {
          const auto key = visibility
              ? (on == shows_when_on ? "recomp.settings.state.visible" : "recomp.settings.state.hidden")
              : (on ? "recomp.settings.state.on" : "recomp.settings.state.off");
          return label + separator + std::string(localization::Text(locale, key));
        };
        add(row.symbol + "_on", state_label(true));
        add(row.symbol + "_off", state_label(false));
      } else if (row.kind == Kind::kBindingSubmenu) {
        // Live binding rows are interned page-entry text, with no boot-time locale pair.
        continue;
      } else if (row.kind == Kind::kStateAction) {
        add(row.symbol + "_on", label);
        add(row.symbol + "_off", row.off_label.empty() ? label : row.off_label);
      } else if (row.kind == Kind::kSelect) {
        if (row.setting == "graphics.interface_render_scale" ||
            row.setting == "graphics.gameplay_render_scale") {
          add(row.symbol, label);
          add(row.symbol + "_pending",
              label + separator + std::string(localization::Text(locale, "recomp.settings.state.pending")));
        }
        for (const Choice& choice : row.choices) {
          const auto symbol = row.symbol + "_" + SymbolToken(choice.token);
          const bool auto_resolution = g_configuration.desktop_dynamic_resolution &&
              choice.token == "native" &&
              (row.setting == "graphics.interface_resolution" || row.setting == "graphics.gameplay_resolution");
          add(symbol, label + separator + translate("choice", symbol, auto_resolution ? "Auto" : choice.label));
        }
      } else if (row.mark_selected) {
        add(row.symbol + "_selected", "* " + label);
        add(row.symbol, label);
      } else {
        add(row.symbol, row.display_state.empty() ? label : label + separator +
            std::string(localization::Text(locale, "recomp.settings.state." + row.display_state)));
      }
    }
  }
  // The retail Audio page is reached through our route row rather than declared by a PanelSpec, so
  // its title is the one page title that is not derived from the table above.
  add("settings_title_audio", "AUDIO");
  // Every page title, derived from the same table: the key is stable per page name and the in-song
  // twin shares it, because both contexts draw the same words.
  for (const PanelSpec& panel : AllPanels(locale)) {
    if (!panel.title_key.empty()) {
      add(panel.title_key, locale == "eng" ? UpperAscii(panel.title) : panel.title);
    }
  }
  // The Play Current Song entry is not a row of this surface, so its label is not derived from the
  // table above: the main menu draws the text of the symbol `kPlayCurrentRow`, which is a locale key
  // of its own. The menu-return route builds the row even when it starts hidden,
  // so its label must already be in the locale before the first live reveal.
  if (g_configuration.menu_refresh_trial ||
      (g_configuration.play_current_song && !g_configuration.menu_music_songs.empty())) {
    add(kPlayCurrentRow, std::string(localization::Text(locale, "recomp.menu.play_current_song")));
  }
  // The restored Download Content entry (owner request, 2026-10-20) is the same kind of key: added
  // whenever the boot builds the row, including the initially hidden menu-return inventory.
  if (g_configuration.download_content_row || g_configuration.menu_refresh_trial) {
    add(kDownloadContentRow, kDownloadContentLabel);
  }
  // Supply the label for the canonical shortcut even if it starts hidden.
  if (g_configuration.rhythmverse_row) {
    add(kRhythmVerseRow, kRhythmVerseLabel);
  }
  for (auto& [symbol, label] : out) {
    if (const auto translated = localization::Find(locale, "recomp.settings.guest." + symbol);
        !translated.empty()) {
      label = translated;
    }
  }
  return out;
}

// Inserts `{<panel> load}` into `ui/gen/ui.dtb`'s `{init ...}` block, immediately before the
// `{set {var first_screen} ...}` statement that ends it. This is how retail creates the panels it
// declares: `ui/gen/ui.dtb` loads `options_panel`, `pause_panel` and ~23 others *before* the first
// screen is shown, which is what gives each of them its `{file}` scene and its `{focus}` component.
// A panel that is only ever named inside a screen's `{panels ...}` list still draws (its rows come
// up), but its focus component is not established and the list never takes the direction keys.
// Idempotent, and refuses rather than guessing when the init block cannot be found.
bool AddPanelLoad(std::vector<dtb::Node>* nodes, std::string_view panel_name, std::string* reason) {
  auto refuse = [reason](const char* why) {
    if (reason != nullptr) *reason = why;
    return false;
  };
  if (nodes == nullptr || panel_name.empty()) {
    return refuse("nothing to edit");
  }
  Hit existing;
  FindInRoots(nodes, [&](const Node& node) { return IsPanelLoad(node, panel_name); }, &existing);
  if (existing.found) {
    if (reason != nullptr) reason->clear();
    return true;
  }
  // The insertion point is the statement that ends the init block, so the panel exists - and its
  // `{file}`/`{focus}` members are processed - before `first_screen` is shown.
  Hit anchor;
  FindInRoots(nodes, IsFirstScreenSet, &anchor);
  // The retail block is an **array** (`<array>[symbol init][include init.dta]<command> ...`), not a
  // command; the check is therefore "a block whose first child is the init symbol" rather than a
  // tag test, so either spelling is accepted and anything else is refused.
  if (!anchor.found || anchor.parent == nullptr || anchor.parent->kids.empty() ||
      !IsSymbol(anchor.parent->kids[0], "init")) {
    return refuse("no {init ...} block ending in {set {var first_screen} ...} to insert into");
  }
  anchor.parent->kids.insert(anchor.parent->kids.begin() + static_cast<ptrdiff_t>(anchor.index),
                             Cmd({Sym(panel_name), Sym("load")}));
  if (reason != nullptr) reason->clear();
  return true;
}

bool ReorganizeAudioPage(std::vector<Node>* nodes, std::string* reason) {
  if (nodes == nullptr) {
    if (reason) *reason = "no audio record";
    return false;
  }
  auto staged = *nodes;
  Hit list;
  FindInRoots(&staged, [](const Node& node) {
    return node.tag == dtb::kCommand && node.kids.size() >= 3 &&
           IsSymbol(node.kids[0], "checkbox.lst") && IsSymbol(node.kids[1], "set_data") &&
           node.kids[2].tag == dtb::kArray;
  }, &list);
  Hit selection;
  FindInRoots(&staged, [](const Node& node) {
    return IsSwitchCommand(node) && node.kids.size() >= 2 &&
           node.kids[1].tag == dtb::kCommand && node.kids[1].kids.size() == 2 &&
           IsSymbol(node.kids[1].kids[0], "checkbox.lst") &&
           IsSymbol(node.kids[1].kids[1], "selected_sym");
  }, &selection);
  if (!list.found || !selection.found) {
    if (reason) *reason = "unsupported native audio list or selection handler";
    return false;
  }
  Node& rows = list.parent->kids[list.index].kids[2];
  if (rows.kids.size() != 4 || rows.kids.front().tag != dtb::kArray ||
      rows.kids.front().kids.empty() || !IsSymbol(rows.kids.front().kids.front(), "av_overscan")) {
    if (reason) *reason = "unsupported native audio rows";
    return false;
  }

  // Both Audio screens share the native panel. Each screen opens the music
  // page with the scene and Back route for its own context.
  for (const bool pause : {false, true}) {
    const std::string_view audio = pause ? "av_options_pause_screen" : "av_options_screen";
    auto screen = std::find_if(staged.begin(), staged.end(), [&](const Node& node) {
      return node.tag == dtb::kCommand && node.kids.size() >= 3 &&
             IsSymbol(node.kids[0], "new") && IsSymbol(node.kids[1], "UIScreen") &&
             IsSymbol(node.kids[2], audio);
    });
    if (screen == staged.end()) {
      if (reason) *reason = "missing native Audio screen: " + std::string(audio);
      return false;
    }
    screen->kids.push_back(Arr({Sym("open_background_music"),
        EnterScreen(pause ? "settings_menu_music_pause_screen" : "settings_menu_music_screen")}));
  }

  rows.kids.erase(rows.kids.begin());
  rows.kids.push_back(Sym("settings_menu_music"));

  Node& cases = selection.parent->kids[selection.index];
  std::erase_if(cases.kids, [](const Node& node) {
    return node.tag == dtb::kArray && !node.kids.empty() && IsSymbol(node.kids[0], "av_overscan");
  });
  cases.kids.push_back(Arr({Sym("settings_menu_music"),
      Cmd({Cmd({Sym("ui"), Sym("current_screen")}), Sym("open_background_music")})}));
  if (!AppendPanelEnterStatements(&staged, "av_options_panel",
          {Cmd({Sym("header.lbl"), Sym("set"), Sym("text_token"), Sym("settings_title_audio")})},
          reason)) return false;
  *nodes = std::move(staged);
  if (reason) reason->clear();
  return true;
}

// P4's earlier measurement entry (a `{ui goto_screen <search>}` appended to the *retail store
// screen's* `{enter}`) is retired, and so is the diagnostic that replaced it: P9-11 puts the search
// on the title's own keyboard inside the store, and the store's Search row is its only entry.

bool AppendPanelEnterStatements(std::vector<dtb::Node>* nodes, std::string_view panel_name,
                                const std::vector<dtb::Node>& statements, std::string* reason) {
  auto refuse = [reason](const char* why) {
    if (reason != nullptr) *reason = why;
    return false;
  };
  if (nodes == nullptr || panel_name.empty()) {
    return refuse("nothing to edit");
  }
  if (statements.empty()) {
    return refuse("no statements to append");
  }
  // The definition is usually a root, and `FindBlock` starts at a node's *children*, so test
  // the root itself before searching inside it. (A root that is the definition command is the
  // normal case for `av_options.dtb`; searching only children made this edit refuse every real
  // record.) Both kinds are accepted: a UIPanel (the retail Audio page) and a UIScreen (the
  // retail store screen, whose `enter` is where the search measurement hooks in).
  const auto is_panel = [&](const Node& node) {
    return node.tag == dtb::kCommand && node.kids.size() >= 3 &&
           IsSymbol(node.kids[0], "new") &&
           (IsSymbol(node.kids[1], "UIPanel") || IsSymbol(node.kids[1], "UIScreen")) &&
           IsSymbol(node.kids[2], panel_name);
  };
  Node* definition = nullptr;
  for (Node& root : *nodes) {
    if (is_panel(root)) {
      definition = &root;
      break;
    }
    Hit hit;
    FindBlock(&root, is_panel, &hit);
    if (hit.found && hit.parent != nullptr && hit.index < hit.parent->kids.size()) {
      definition = &hit.parent->kids[hit.index];
      break;
    }
  }
  if (definition == nullptr) {
    return refuse("no {new UIPanel|UIScreen <name> ...} definition for that panel");
  }
  Node* enter = nullptr;
  for (Node& member : definition->kids) {
    if ((member.tag == dtb::kArray || member.tag == dtb::kCommand) && !member.kids.empty() &&
        IsSymbol(member.kids[0], "enter")) {
      enter = &member;
      break;
    }
  }
  if (enter == nullptr) {
    return refuse("the panel has no {enter ...} member to append to");
  }
  for (const Node& statement : statements) {
    enter->kids.push_back(statement);
  }
  if (reason != nullptr) reason->clear();
  return true;
}

}  // namespace rb_blitz::ui::screen
