// SPDX-License-Identifier: GPL-2.0-only
// rb_blitz - ReXGlue Recompiled Project
//
// Unit tests for src/ui/settings_screen.{h,cpp} - P5b's **merged Help & Options** surface: the
// whole authored tree, the two retail rows it re-points, the labels it needs and the requests it
// sends (docs/settings/plan.md §3 and §5.2, and the P5b package prompt).
//
// What is pinned here, none of which needs a boot:
//
//   * the definition compiles, parses back and recompiles byte for byte - the property that makes
//     it safe to serve twice and to compare;
//   * the tree's *shape*: one root panel hosted by two screens, the six root rows in the plan's
//     order with the retail three at their retail positions, the provider-only rows that a base
//     install must not show, and every screen's back target;
//   * the list-ownership property this package exists for: no panel names retail's
//     `options_menu.milo`, so no panel of ours can share retail's `options.lst` object;
//   * every request path the definition writes parses in the bridge's own text grammar
//     (src/hooks/settings_bridge.h) - the seam between the two modules, where a grammar change has
//     to break a *test* and not a boot;
//   * the retail-row edits: each replaces the case body it is aimed at, keeps the row symbol, and
//     refuses - without touching the tree - when the case is not there;
//   * the labels: unique, non-empty, and never the retired `advanced_settings` row's;
//   * every `set_data` is paired with a `set_selected`, and every panel's button table is a single
//     `{switch action ...}` with its cases as direct children (both bugs P1 measured).
//
// The fixtures are synthetic and built here, in the retail shapes the edits are aimed at - a
// `{switch {start.lst selected_sym} [splash_options ...] ...}` row table for the main menu, and a
// `{switch {get_focus selected_sym} [pause_options ...] ...}` one for the pause panel - so no
// retail content is needed to run this.
//
// SDK-free on purpose. Non-test argv modes write files a boot can be pointed at:
//
//   rb_blitz_settings_screen_tests emit-def    <out.dtb>
//   rb_blitz_settings_screen_tests emit-append <in.dtb> <out.dtb>
//   rb_blitz_settings_screen_tests emit-splash <in.dtb> <out.dtb>
//   rb_blitz_settings_screen_tests emit-pause  <in.dtb> <out.dtb>
//   rb_blitz_settings_screen_tests emit-locale <in.dtb> <out.dtb> [menu-row-text]
//
// They only ever *read* an input, and they write only the path the caller names.

#include "check.h"
#include "input/effective_input.h"

#include "hooks/settings_bridge.h"
#include "localization/catalog.h"
#include "profile/gameplay_remap.h"
#include "profile/input_rows.h"
#include "profile/remap.h"
#include "settings/schema.h"
#include "settings/ultimate_runtime.h"
#include "store/store_settings.h"
#include "ui/dtb_author.h"
#include "ui/help_topics.h"
#include "ui/help_layout.h"
#include "ui/settings_screen.h"
#include "ui/input_font_scene.h"

#include <algorithm>
#include <charconv>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

namespace {

using namespace rb_blitz::ui;
using namespace rb_blitz::ui::screen;
using namespace rb_blitz::test;

using dtb::Node;

constexpr size_t kExpectedPagesPerContext = 78;
constexpr size_t kExpectedPages = 2 * kExpectedPagesPerContext;
constexpr size_t kExpectedListPages = kExpectedPages - 2;  // one native Audio-style scale page per context

bool SuppressesSettingsCaption(const std::string_view name) {
  return name.starts_with("settings_restart") ||
         name.starts_with("settings_restore_recommended") ||
         name.starts_with("settings_restore_vanilla") ||
         name.starts_with("settings_display_confirm") ||
         name.starts_with("settings_render_scale_warning") ||
         name.starts_with("settings_save_error") ||
         name.starts_with("settings_unhide_songs_") ||
         name.starts_with("settings_achievements_confirm") ||
         name.starts_with("settings_face_order_") ||
         name.starts_with("settings_linked") ||
         name.starts_with("settings_controller_capture_warning") ||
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

Node Sym(const char* name) { return dtb::Node::Symbol(name); }
Node Var(const char* name) { return dtb::Node::Var(name); }
Node Str(const char* text) { return dtb::Node::String(text); }
Node Arr(std::vector<dtb::Node> kids) { return dtb::Node::Array(std::move(kids)); }
Node Cmd(std::vector<dtb::Node> kids) { return dtb::Node::Command(std::move(kids)); }

// The retail init block's shape: an **array** whose first child is the `init` symbol and whose
// tail is `{set {var first_screen} <name>}`. Transcribed from ui/gen/ui.dtb, which is an array -
// and, like that file, it sits in a **later root** than the first, so a search that only looked at
// root 0 is caught here rather than by a boot.
std::vector<dtb::Node> InitFixture() {
  return {
      Arr({Sym("cancel_transition_notify"), Sym("TRUE")}),
      Arr({Sym("init"), Cmd({Sym("app_label_register")}), Cmd({Sym("pause_panel"), Sym("load")}),
           Cmd({Sym("set"), Var("first_screen"), Sym("splash_screen")}),
           Cmd({Sym("ui"), Sym("my_init")}),
           Cmd({Sym("ui"), Sym("goto_screen"), Var("first_screen")})}),
      Arr({Sym("max_push_depth"), dtb::Node::Int(2)}),
  };
}

// The retail main menu's panel, with `splash_options` routing to the retail options screen - the
// shipped shape P5b re-points, transcribed from ui/splash/gen/splash.dtb (the row table, its two
// neighbours and the option array). Note that the *rows* live in an array of bare symbols while the
// *cases* are arrays whose tail is made of commands: that difference is what RerouteRow's matcher
// has to tell apart, and this fixture is what catches it.
std::vector<dtb::Node> SplashFixture() {
  const std::vector<dtb::Node> rows = {
      Sym("splash_start"), Sym("splash_leaderboard"), Sym("splash_achievements"),
      Sym("splash_options"), Sym("splash_upgrade"), Sym("splash_dlc"), Sym("splash_exit")};
  const Node enter = Cmd({Sym("do"), Cmd({Var("options_array"), Cmd({Sym("array"), Arr(rows)})}),
                          Cmd({Sym("start.lst"), Sym("set_data"), Var("options_array")})});
  const Node start_case = Arr({Sym("splash_start"), Cmd({Var("this"), Sym("goto_main_hub")})});
  const Node options_case =
      Arr({Sym("splash_options"),
           Cmd({Sym("options_screen"), Sym("set"), Sym("back_screen"), Sym("splash_screen")}),
           Cmd({Sym("ui"), Sym("goto_screen"), Sym("options_screen")})});
  const Node exit_case = Arr(
      {Sym("splash_exit"), Cmd({Sym("ui"), Sym("goto_screen"), Sym("confirm_exit_game_screen")})});
  const Node table =
      Cmd({Sym("switch"), Cmd({Sym("start.lst"), Sym("selected_sym")}), start_case, options_case,
           exit_case});
  return {
      Cmd({Sym("new"), Sym("UIPanel"), Sym("splash_panel"), Arr({Sym("file"), Str("splash.milo")}),
           Arr({Sym("enter"), enter}), Arr({Sym("SELECT_MSG"), table})}),
  };
}

// The in-song pause panel, with `pause_options` switching the *focus* to the panel's own inline
// options list instead of going anywhere - transcribed from ui/pause/gen/pause.dtb, whose row
// table is keyed on `{get_focus selected_sym}` rather than on a list. That is a second switch
// *value* shape RerouteRow has to accept.
std::vector<dtb::Node> PauseFixture() {
  const Node value = Cmd({dtb::Node::Property({Sym("get_focus")}), Sym("selected_sym")});
  const Node resume_case = Arr({Sym("pause_resume"), Cmd({Var("this"), Sym("resume")})});
  const Node options_case =
      Arr({Sym("pause_options"), Cmd({Var("this"), Sym("update_focus"), Sym("options.lst")})});
  const Node back_case = Arr(
      {Sym("pause_options_back"), Cmd({Var("this"), Sym("update_focus"), Sym("pause.lst")})});
  // Retail's own cases for the rows of the inline list. `pause_controls` is the anchor the merge
  // uses to find that table (it is a row of `options.lst` and of nothing else).
  const Node tutorial_case =
      Arr({Sym("pause_tutorial"), Cmd({Sym("ui"), Sym("goto_screen"), Sym("tutorials_pause_screen")})});
  const Node controls_case = Arr(
      {Sym("pause_controls"), Cmd({Sym("ui"), Sym("goto_screen"), Sym("controller_config_pause_screen")})});
  const Node credits_case =
      Arr({Sym("credits"), Cmd({Sym("ui"), Sym("goto_screen"), Sym("pause_credits_screen")})});
  const Node audio_video_case =
      Arr({Sym("audio_video_options"), Cmd({Sym("transition_to"), Sym("av_options_pause_screen")})});
  const Node table =
      Cmd({Sym("switch"), value, resume_case, options_case, back_case, tutorial_case, controls_case,
           audio_video_case, credits_case});
  // `{enter {do {this populate_menu} {options.lst set_data (retail's five)} {this update_focus
  // {get_focus}}}}` - retail's own enter, transcribed from the shipped pause record.
  const Node fill = Cmd({Sym("options.lst"), Sym("set_data"),
                         Arr({Sym("pause_tutorial"), Sym("pause_controls"), Sym("calibration"),
                              Sym("audio_video_options"), Sym("credits")})});
  const Node enter = Arr({Sym("enter"), Cmd({Sym("do"), Cmd({Var("this"), Sym("populate_menu")}),
                                             fill,
                                             Cmd({Var("this"), Sym("update_focus"),
                                                  dtb::Node::Property({Sym("get_focus")})})})});
  return {
      Cmd({Sym("new"), Sym("UIPanel"), Sym("pause_panel"), Arr({Sym("file"), Str("pause.milo")}),
           Arr({Sym("focus"), Sym("pause.lst")}), enter, Arr({Sym("SELECT_MSG"), table})}),
  };
}

// Every symbol anywhere under a node.
void CollectSymbols(const dtb::Node& node, std::vector<std::string>* out) {
  if (node.tag == dtb::kSymbol) {
    out->push_back(node.text);
  }
  for (const dtb::Node& kid : node.kids) {
    CollectSymbols(kid, out);
  }
}

bool HasSymbol(const dtb::Node& root, const std::string& name) {
  std::vector<std::string> symbols;
  CollectSymbols(root, &symbols);
  for (const std::string& symbol : symbols) {
    if (symbol == name) {
      return true;
    }
  }
  return false;
}

// Every text leaf (a symbol and a string are both leaves a definition can name an asset with).
void CollectText(const dtb::Node& node, std::vector<std::string>* out) {
  if (node.tag == dtb::kSymbol || node.tag == dtb::kString) {
    out->push_back(node.text);
  }
  for (const dtb::Node& kid : node.kids) {
    CollectText(kid, out);
  }
}

bool HasText(const dtb::Node& root, const std::string& name) {
  std::vector<std::string> texts;
  CollectText(root, &texts);
  return std::find(texts.begin(), texts.end(), name) != texts.end();
}

bool HasVariable(const dtb::Node& root, std::string_view name) {
  if (root.tag == dtb::kVar && root.text == name) return true;
  return std::any_of(root.kids.begin(), root.kids.end(), [&](const auto& child) {
    return HasVariable(child, name);
  });
}

// Audio-style scale panels use their native checkbox list and shared wheel.
// Generic options.lst navigation invariants apply to the other settings scenes.
bool IsScalePanel(const dtb::Node& root) {
  return HasText(root, "../av_options/settings_scale.milo") ||
         HasText(root, "../av_options/settings_scale_pause.milo");
}

// True when some leaf *ends with* `suffix`. The context twin's name is a suffix of a longer leaf, so
// an exact-match walk cannot see it.
bool HasTextSuffix(const dtb::Node& root, const std::string& suffix) {
  std::vector<std::string> texts;
  CollectText(root, &texts);
  for (const std::string& text : texts) {
    if (text.size() >= suffix.size() &&
        text.compare(text.size() - suffix.size(), suffix.size(), suffix) == 0) {
      return true;
    }
  }
  return false;
}

// Every array node under a file, in document order.
void CollectArrays(const std::vector<dtb::Node>& nodes, std::vector<const dtb::Node*>* out) {
  for (const dtb::Node& root : nodes) {
    std::vector<const dtb::Node*> stack{&root};
    while (!stack.empty()) {
      const dtb::Node* node = stack.back();
      stack.pop_back();
      if (node->tag == dtb::kArray) {
        out->push_back(node);
      }
      for (const dtb::Node& kid : node->kids) {
        stack.push_back(&kid);
      }
    }
  }
}

// Every word inside the `[<row> <body...>]` case that dispatches `row`, so a test can assert what a
// *case* does without the rest of the record's vocabulary getting in the way.
std::vector<std::string> CaseWords(const std::vector<dtb::Node>& nodes, const std::string& row) {
  std::vector<std::string> out;
  std::vector<const dtb::Node*> found;
  CollectArrays(nodes, &found);
  for (const dtb::Node* node : found) {
    if (node->kids.size() < 2 || node->kids[0].tag != dtb::kSymbol ||
        node->kids[0].text != row) {
      continue;
    }
    if (node->kids[1].tag != dtb::kArray && node->kids[1].tag != dtb::kCommand &&
        node->kids[1].tag != dtb::kProperty) {
      continue;  // a row *list* holds bare symbols, not statements
    }
    CollectText(*node, &out);
  }
  return out;
}

// Every `{<receiver> <method> <args...>}` call node under a tree - the method being the second
// child, which is the shape the definitions in this module write.
void FindCalls(const dtb::Node& node, const std::string& method,
               std::vector<const dtb::Node*>* out) {
  if (node.tag == dtb::kCommand && node.kids.size() >= 2 && node.kids[1].tag == dtb::kSymbol &&
      node.kids[1].text == method) {
    out->push_back(&node);
  }
  for (const dtb::Node& kid : node.kids) {
    FindCalls(kid, method, out);
  }
}

// Every `{switch <var X> ...}` command - a case table keyed on a variable.
void CollectSwitchesOn(const dtb::Node& node, const std::string& variable,
                       std::vector<const dtb::Node*>* out) {
  if (node.tag == dtb::kCommand && node.kids.size() >= 2 && node.kids[0].tag == dtb::kSymbol &&
      node.kids[0].text == "switch" && node.kids[1].tag == dtb::kVar &&
      node.kids[1].text == variable) {
    out->push_back(&node);
  }
  for (const dtb::Node& kid : node.kids) {
    CollectSwitchesOn(kid, variable, out);
  }
}

std::vector<std::string> Words(const dtb::Node& node) {
  std::vector<std::string> out;
  CollectText(node, &out);
  return out;
}

// Every word inside the `[<case> ...]` array of one specific switch table - unlike CaseWords,
// which merges every array in a tree that happens to start with the row symbol (a row table and
// its direction tables share their case symbols).
std::vector<std::string> SwitchCaseWords(const dtb::Node& table, const std::string& row) {
  std::vector<std::string> out;
  for (const dtb::Node& kid : table.kids) {
    if (kid.tag == dtb::kArray && !kid.kids.empty() && kid.kids[0].tag == dtb::kSymbol &&
        kid.kids[0].text == row) {
      CollectText(kid, &out);
    }
  }
  return out;
}

// The `{switch <var action> ...}` table of a panel definition (nullptr on a screen or a table-less
// panel). Matches every context: the main-menu page and its in-song twin.
dtb::Node* FindButtonTable(dtb::Node* root) {
  if (root->tag == dtb::kCommand && root->kids.size() >= 3 && root->kids[0].tag == dtb::kSymbol &&
      root->kids[0].text == "switch" && root->kids[1].tag == dtb::kVar &&
      root->kids[1].text == "action") {
    return root;
  }
  for (dtb::Node& kid : root->kids) {
    if (kid.tag != dtb::kArray && kid.tag != dtb::kCommand && kid.tag != dtb::kProperty) continue;
    if (dtb::Node* hit = FindButtonTable(&kid)) return hit;
  }
  return nullptr;
}

// Every `{switch {<list> selected_sym} ...}` command - the row table.
void CollectRowTables(const dtb::Node& node, std::vector<const dtb::Node*>* out) {
  if (node.tag == dtb::kCommand && node.kids.size() >= 2 && node.kids[0].tag == dtb::kSymbol &&
      node.kids[0].text == "switch" && node.kids[1].tag == dtb::kCommand) {
    const std::vector<std::string> words = Words(node.kids[1]);
    if (std::find(words.begin(), words.end(), "selected_sym") != words.end() ||
        std::find(words.begin(), words.end(), "selected_pos") != words.end()) {
      out->push_back(&node);
    }
  }
  for (const dtb::Node& kid : node.kids) {
    CollectRowTables(kid, out);
  }
}

// A `{<receiver> <method> ...}` call node - the shape this module's definitions write.
bool IsCall(const dtb::Node& node, const std::string_view method) {
  return node.tag == dtb::kCommand && node.kids.size() >= 2 && node.kids[1].tag == dtb::kSymbol &&
         node.kids[1].text == method;
}

// Every `{<name> ...}` member array: a panel's `populate_menu`, `select_row`, `move_up`, `move_down`.
void CollectMembers(const dtb::Node& node, const std::string_view name,
                    std::vector<const dtb::Node*>* out) {
  if (node.tag == dtb::kArray && !node.kids.empty() && node.kids[0].tag == dtb::kSymbol &&
      node.kids[0].text == name) {
    out->push_back(&node);
  }
  for (const dtb::Node& kid : node.kids) {
    CollectMembers(kid, name, out);
  }
}

// The direct statements of a member's `{do <stmt> ...}` - a `populate_menu` body, whose statements
// have to be the `do`'s own children rather than one array of statements.
std::vector<const dtb::Node*> DoStatements(const dtb::Node& member) {
  std::vector<const dtb::Node*> out;
  for (const dtb::Node& kid : member.kids) {
    if (kid.tag != dtb::kCommand || kid.kids.empty() || kid.kids[0].tag != dtb::kSymbol ||
        kid.kids[0].text != "do") {
      continue;
    }
    for (size_t i = 1; i < kid.kids.size(); ++i) {
      out.push_back(&kid.kids[i]);
    }
  }
  return out;
}

bool HasLowercase(const std::string& text) {
  for (const char c : text) {
    if (c >= 'a' && c <= 'z') {
      return true;
    }
  }
  return false;
}

bool HasWord(const dtb::Node& node, const std::string_view word) {
  const std::vector<std::string> words = Words(node);
  return std::find(words.begin(), words.end(), word) != words.end();
}

// Every `{do <stmt> ...}` command.
void CollectDoCommands(const dtb::Node& node, std::vector<const dtb::Node*>* out) {
  if (node.tag == dtb::kCommand && !node.kids.empty() && node.kids[0].tag == dtb::kSymbol &&
      node.kids[0].text == "do") {
    out->push_back(&node);
  }
  for (const dtb::Node& kid : node.kids) {
    CollectDoCommands(kid, out);
  }
}

// Every `{var <name> <value>}` declaration: an *array* whose first child is the var.
void CollectDeclarations(const dtb::Node& node, std::vector<const dtb::Node*>* out) {
  if (node.tag == dtb::kArray && !node.kids.empty() && node.kids[0].tag == dtb::kVar) {
    out->push_back(&node);
  }
  for (const dtb::Node& kid : node.kids) {
    CollectDeclarations(kid, out);
  }
}

std::vector<dtb::Node> Reparse(const std::vector<dtb::Node>& nodes, std::string* error) {
  const std::vector<uint8_t> file = dtb::Compile(nodes, dtb::RootHeader{0x52425A31, 1, 0});
  std::vector<dtb::Node> parsed;
  dtb::RootHeader header;
  if (!dtb::Parse(file.data(), file.size(), &parsed, &header, error)) {
    return {};
  }
  return parsed;
}

void TestDefinitionRoundTrip() {
  BeginCase("the authored definition compiles, parses back and recompiles identically");

  const std::vector<dtb::Node> authored = DefinitionRoots();
  // One panel and one screen per page, in each of the two contexts (2 roots per page, then the
  // same again for the in-song twins). The two contexts are a pair of declarations each, not one
  // shared tree: a panel whose bodies name a destination (a submenu must) cannot be hosted by two
  // contexts, because the destination differs between them (P5b-r2). P7's Controls tree, as
  // rebalanced by P3/P4 of the interface/gameplay restructure plan: the root, input types, Interface
  // Mapping and its two groups and nine children, Gameplay Mapping and its two pages, the two
  // action tables (three groups each plus a plain Reset All), the six groups and their 12 children,
  // and the listening dialog.
  CHECK_EQ(authored.size(), 2u * PanelNames().size());

  std::string error;
  const std::vector<dtb::Node> parsed = Reparse(authored, &error);
  CHECK_TRUE(parsed.size() == authored.size());
  if (parsed.size() != authored.size()) {
    std::printf("         parse refused: %s\n", error.c_str());
    return;
  }

  const std::vector<uint8_t> first = dtb::Compile(authored, dtb::RootHeader{0x52425A31, 1, 0});
  const std::vector<uint8_t> again = dtb::Compile(parsed, dtb::RootHeader{0x52425A31, 1, 0});
  CHECK_EQ(again.size(), first.size());
  CHECK_MEM_EQ(again.data(), first.data(), first.size());
}

void TestMergedRootShape() {
  BeginCase("the merged root carries the six feature-focused entries in their approved order");

  const std::vector<std::string> panels = PanelNames();
  CHECK_EQ(panels.size(), kExpectedPages);
  CHECK_TRUE(panels.front() == kRootPanel);

  const std::vector<std::string> screens = ScreenNames();
  CHECK_EQ(screens.size(), kExpectedPages);
  CHECK_TRUE(screens.front() == kRootScreen);
  // The contexts pair up one for one, in declaration order: the i-th screen's in-song twin is the
  // (i + half)-th. That is what makes `InSongDestination` total - every page a row can name has a twin
  // to send it to - and it is also the reason the pair sits adjacent in the record.
  CHECK_EQ(screens.size(), panels.size());
  for (size_t i = 0; i + panels.size() / 2 < screens.size(); ++i) {
    CHECK_TRUE(PauseScreen(screens[i]) == screens[i + panels.size() / 2]);
    CHECK_TRUE(PausePanel(panels[i]) == panels[i + panels.size() / 2]);
  }

  // The root's rows follow the current Help & Options order in both menu contexts.
  const std::vector<std::string> words = Words(DefinitionRoots().front());
  auto at = [&words](const std::string& prefix) {
    for (size_t i = 0; i < words.size(); ++i) {
      if (words[i].rfind(prefix, 0) == 0) {
        return i;
      }
    }
    return words.size();
  };
  const char* order[] = {"settings_general", "calibration", "controls", "audio_video_options", "tutorial", "credits"};
  for (size_t i = 0; i + 1 < 6; ++i) {
    CHECK_TRUE(at(order[i]) < words.size());
    CHECK_TRUE(at(order[i]) < at(order[i + 1]));
  }

  // Gameplay is the provider-only row: the gate query in this panel is what drops it, which is how
  // a base install shows five root rows and an Ultimate install six.
  CHECK_FALSE(HasText(DefinitionRoots().front(), kProviderQuery));
  CHECK_FALSE(HasText(DefinitionRoots().front(), "settings_gameplay"));
  CHECK_FALSE(HasText(DefinitionRoots().front(), "settings_gameplay_on"));
  for (const auto& panel : PanelNames()) CHECK_TRUE(PanelRowSymbols(panel).size() <= 6u);
  MenuConfiguration many_layouts;
  for (int i = 0; i < 20; ++i)
    many_layouts.choices["controller.scheme"].emplace_back("xbox-custom-" + std::to_string(i),
                                                        "Custom " + std::to_string(i));
  ConfigureMenu(many_layouts);
  size_t choices = 0;
  for (const auto& panel : PanelNames()) {
    const auto rows = PanelRowSymbols(panel);
    CHECK_TRUE(rows.size() <= 6u);
    for (const auto& row : rows) if (row.starts_with("settings_layout_choice_xbox-custom-")) ++choices;
  }
  CHECK_EQ(choices, 40u); // all twenty choices in each context
  ConfigureMenu({});

}

void TestListOwnership() {
  BeginCase("no panel names retail's options scene, so the merged list cannot be shared");

  // The defect this package fixes. P1's panel used `{file options_menu.milo}` - the same scene
  // retail's `options_panel` loads - and the engine's per-path dir loader therefore handed both
  // panels the *same* `options.lst` object, so they overwrote each other's rows and selection and
  // Back landed on the retail list's last row (bridge findings §12.3b). Every panel of the merged
  // surface has to name a project-owned scene instead.
  //
  // And *each context* has to name a different one. The engine caches a loaded dir by path, so two
  // distinct panels naming one scene are handed one dir and one list object; retail avoids the
  // question by hosting a single panel object in both contexts, which ours cannot do because a row
  // body names its destination and the destinations differ (measured: entering an in-song page whose
  // panel named the main-menu scene faulted the guest with `read of guest 0x00000024`, before the
  // panel's own `{enter}` ran - bridge findings §12.4).
  size_t main_menu = 0;
  size_t in_song = 0;
  for (const dtb::Node& root : DefinitionRoots()) {
    const std::vector<std::string> words = Words(root);
    if (std::find(words.begin(), words.end(), "UIPanel") == words.end()) {
      continue;  // a screen, not a panel
    }
    const bool scale = HasText(root, "../av_options/settings_scale.milo") ||
                       HasText(root, "../av_options/settings_scale_pause.milo");
    CHECK_TRUE(HasText(root, scale ? "sound_effects_slider.sld" : kListName));
    CHECK_FALSE(HasText(root, "options_menu.milo"));
    const bool pause = HasText(root, kPauseSceneName) ||
                       HasText(root, "../pause/settings_confirmation_pause.milo") ||
                       HasText(root, "../av_options/settings_scale_pause.milo");
    CHECK_TRUE(pause || HasText(root, kSceneName) ||
               HasText(root, "../pause/settings_confirmation.milo") || scale);
    (pause ? in_song : main_menu) += 1;
  }
  CHECK_EQ(main_menu, kExpectedPagesPerContext);
  CHECK_EQ(in_song, kExpectedPagesPerContext);

  // The copies have to live **beside** the retail scene, because that scene refers to its neighbours
  // by relative path (`neon_lights.milo`, `../resource/lists/list_options_main.milo`), and those
  // resolve against the scene's own directory.
  const std::string scene = kSceneRecord;
  const std::string source = kSceneSourceRecord;
  CHECK_TRUE(scene.substr(0, scene.rfind('/')) == source.substr(0, source.rfind('/')));
  CHECK_TRUE(scene != source);
  const std::string pause_scene = kPauseSceneRecord;
  CHECK_TRUE(pause_scene.substr(0, pause_scene.rfind('/')) ==
             source.substr(0, source.rfind('/')));
  CHECK_TRUE(pause_scene != scene);
}

void TestScreenBackTargets() {
  BeginCase("each screen declares a back target and every page is hosted in both contexts");

  const std::vector<dtb::Node> roots = DefinitionRoots();
  for (const dtb::Node& root : roots) {
    const std::vector<std::string> words = Words(root);
    if (std::find(words.begin(), words.end(), "UIScreen") == words.end()) {
      continue;  // a panel
    }
    CHECK_TRUE(HasText(root, "back_screen"));
  }

  // Every in-song screen keeps the running game and the pause panel on screen - retail's own
  // `av_options_pause_screen` / `pause_credits_screen` shape. That is not cosmetic: the in-song
  // state machine reads a list on the pause panel, so a page that dropped it would leave that
  // machine with nothing to read. Only the *root's* twin returns to `game_screen`; a child's Back is
  // pointed at whoever sent it (`EnterScreen`), which is why its declaration's own back target is
  // the parent's twin.
  int in_song = 0;
  int root_twins = 0;
  const std::vector<std::string> screens = ScreenNames();
  const size_t half = screens.size() / 2;
  const std::vector<std::string> in_song_names(
      screens.begin() + static_cast<std::ptrdiff_t>(half), screens.end());
  for (const dtb::Node& root : roots) {
    const std::vector<std::string> words = Words(root);
    if (std::find(words.begin(), words.end(), "UIScreen") == words.end()) {
      continue;
    }
    if (root.kids.size() < 3 || root.kids[2].tag != dtb::kSymbol ||
        std::find(in_song_names.begin(), in_song_names.end(), root.kids[2].text) ==
            in_song_names.end()) {
      continue;
    }
    ++in_song;
    CHECK_TRUE(HasText(root, "game_panel"));
    CHECK_TRUE(HasText(root, "pause_panel"));
    CHECK_TRUE(HasText(root, "background_night_panel"));
    // `{new UIScreen <name> ...}` - the name is the third child, so the root's twin is exact and a
    // screen that merely *names* it (as a back target) is not mistaken for it.
    if (root.kids.size() >= 3 && root.kids[2].tag == dtb::kSymbol &&
        root.kids[2].text == kRootPauseScreen) {
      ++root_twins;
      CHECK_TRUE(HasText(root, "game_screen"));
    }
  }
  CHECK_EQ(in_song, kExpectedPagesPerContext);  // one per page, the root included
  CHECK_EQ(root_twins, 1);
}

void TestScreenBackgroundLights() {
  BeginCase("both settings routes use the pause backdrop");

  size_t menu_screens = 0;
  size_t pause_screens = 0;
  for (const auto& root : DefinitionRoots()) {
    if (root.kids.size() < 3 || root.kids[1].text != "UIScreen" ||
        !HasText(root, "background_night_panel")) continue;
    const bool pause = HasText(root, "game_panel");
    (pause ? pause_screens : menu_screens)++;
    std::vector<const dtb::Node*> entries;
    CollectMembers(root, "enter", &entries);
    CHECK_EQ(entries.size(), 1u);
    if (entries.size() != 1) continue;
    std::vector<const dtb::Node*> calls;
    FindCalls(*entries.front(), "set_showing", &calls);
    CHECK_EQ(calls.size(), 1u);
    if (calls.size() != 1) continue;
    const auto& call = *calls.front();
    CHECK_EQ(call.kids.size(), 3u);
    if (call.kids.size() != 3) continue;
    const auto& receiver = call.kids[0];
    CHECK_EQ(receiver.tag, dtb::kCommand);
    CHECK_EQ(receiver.kids.size(), 3u);
    if (receiver.kids.size() != 3) continue;
    CHECK_TRUE(receiver.kids[0].text == "background_night_panel");
    CHECK_TRUE(receiver.kids[1].text == "find");
    CHECK_TRUE(receiver.kids[2].text == "spotlights.grp");
    CHECK_EQ(call.kids[2].tag, dtb::kSymbol);
    CHECK_TRUE(call.kids[2].text == "FALSE");
  }
  CHECK_EQ(menu_screens, kExpectedPagesPerContext);
  CHECK_EQ(pause_screens, kExpectedPagesPerContext);
}

void TestRequestPathsParse() {
  BeginCase("every request the definition sends parses in the bridge's own grammar");

  using rb_blitz::settings::bridge::EncodeTextRequest;
  using rb_blitz::settings::bridge::Op;
  using rb_blitz::settings::bridge::ParseTextRequest;
  using rb_blitz::settings::bridge::Request;
  using rb_blitz::settings::bridge::ValueKind;

  const std::vector<std::string> paths = RequestPaths();
  CHECK_TRUE(paths.size() > 40u);

  for (const std::string& path : paths) {
    Request request;
    std::string error;
    const bool ok = ParseTextRequest(path, &request, &error);
    CHECK_TRUE(ok);
    if (!ok) {
      std::printf("         %s refused: %s\n", path.c_str(), error.c_str());
      continue;
    }
    // A commit carries no setting and no value; every other request addresses one - except the
    // caption event, whose setting is empty precisely when it says "no row" (the hide), and the
    // requests that name a whole surface rather than one row (a cancelled capture, a reset-all).
    if (request.op == Op::kCommit || request.op == Op::kRequestRestart ||
        request.op == Op::kCancelEdit || request.op == Op::kHelp ||
        request.op == Op::kCaptureCancel) {
      CHECK_TRUE(request.value.kind == ValueKind::kNone);
      if (request.op != Op::kHelp) {
        CHECK_TRUE(request.setting.empty());
      }
    } else {
      CHECK_TRUE(!request.setting.empty());
    }
    // The round trip back to text is the same path, so what the boot log prints is what the guest
    // wrote and can be pasted back into a test.
    CHECK_TRUE(EncodeTextRequest(request) == path);
  }

  // Both halves of the channel are represented: the gate query the provider row is dropped on, the
  // commit that ends an edit, a snapshot read, a write and the one-shot action.
  auto has_op = [&paths](const Op op) {
    for (const std::string& path : paths) {
      Request request;
      std::string error;
      if (ParseTextRequest(path, &request, &error) && request.op == op) {
        return true;
      }
    }
    return false;
  };
  CHECK_TRUE(has_op(Op::kSnapshot));
  CHECK_TRUE(has_op(Op::kSet));
  CHECK_TRUE(has_op(Op::kCommit));
  // Achievements still use the guest API; Invoke confirms or cancels linked edits.
  CHECK_TRUE(has_op(Op::kInvoke));
  for (const auto& path : RequestPaths()) {
    Request request;
    std::string why;
    if (ParseTextRequest(path, &request, &why) && request.op == Op::kInvoke)
      CHECK_TRUE(request.setting == "linked.confirm" || request.setting == "linked.cancel" ||
                 request.setting == "settings.restore_recommended" ||
                 request.setting == "settings.restore_vanilla" ||
                 request.setting == "display.keep" || request.setting == "display.revert" ||
                 request.setting.starts_with("display.preview.") ||
                 request.setting == "interface.unhide_all_songs" ||
                 request.setting == "controller.capture_confirm" ||
                 request.setting == "controller.capture_cancel" ||
                 request.setting == "controller.face_order_resolve" ||
                 request.setting == "controller.face_order_cancel");
  }
  std::vector<std::string> declared;
  for (const auto& root : DefinitionRoots()) {
    if (root.kids.size() < 3 || root.kids[0].text != "new") continue;
    CHECK_TRUE(std::find(declared.begin(), declared.end(), root.kids[2].text) == declared.end());
    declared.push_back(root.kids[2].text);
  }
  CHECK_TRUE(std::find(paths.begin(), paths.end(), std::string(kProviderQuery)) != paths.end());

  // And every `rbbz-settings/` literal the definition actually spells is in that table, so the
  // table cannot drift from the tree it describes.
  std::vector<std::string> literals;
  for (const dtb::Node& root : DefinitionRoots()) {
    CollectText(root, &literals);
  }
  int checked = 0;
  for (const std::string& literal : literals) {
    if (literal.rfind("rbbz-settings/", 0) != 0) {
      continue;
    }
    if (literal.starts_with("rbbz-settings/text/")) {
      CHECK_FALSE(PanelBindingText(literal.substr(19), rb_blitz::input::EffectiveInput{}).empty());
      continue;
    }
    if (literal.starts_with("rbbz-settings/icon-page/")) {
      constexpr std::string_view prefix = "rbbz-settings/icon-page/";
      const std::string_view suffix(literal.data() + prefix.size(), literal.size() - prefix.size());
      const size_t panel_end = suffix.find('/');
      const size_t row_end = suffix.find('/', panel_end + 1);
      CHECK_TRUE(panel_end != std::string_view::npos && row_end != std::string_view::npos);
      if (panel_end == std::string_view::npos || row_end == std::string_view::npos) continue;
      const auto panel = suffix.substr(0, panel_end);
      const auto index = suffix.substr(panel_end + 1, row_end - panel_end - 1);
      size_t row = 0;
      const auto parsed = std::from_chars(index.data(), index.data() + index.size(), row);
      CHECK_TRUE(parsed.ec == std::errc{} && parsed.ptr == index.data() + index.size());
      CHECK_TRUE(row < PanelRowSymbols(panel).size());
      CHECK_TRUE(suffix.substr(row_end + 1) == "next" ||
                 suffix.substr(row_end + 1) == "prev");
      continue;
    }
    if (literal.starts_with("rbbz-settings/ultimate/")) {
      // These typed hook resources are not text requests parsed by the bridge dispatcher.
      CHECK_TRUE(literal == "rbbz-settings/ultimate/trial-enabled" ||
                 rb_blitz::settings::ultimate_runtime::BindingForValuePath(literal) != nullptr);
      continue;
    }
    if (literal == "rbbz-settings/song-management/hidden-count") continue;
    ++checked;
    if (std::find(paths.begin(), paths.end(), literal) == paths.end()) {
      std::printf("         missing request path: %s\n", literal.c_str());
    }
    CHECK_TRUE(std::find(paths.begin(), paths.end(), literal) != paths.end());
  }
  CHECK_TRUE(checked > 40);
}

void TestPanelLoadEdit() {
  BeginCase("the panel load lands inside {init ...} before first_screen, and is idempotent");

  // Retail creates the panels it declares this way (`{options_panel load}` and ~24 siblings in
  // ui/gen/ui.dtb). A panel that is only named inside a screen's `{panels ...}` list still draws
  // its rows, but its focus component is never established, so the list does not take the
  // direction keys - measured on the merged root, whose highlight stayed on row 0 through every
  // press until the load was added.
  std::vector<dtb::Node> nodes = InitFixture();
  std::string reason;
  CHECK_TRUE(AddPanelLoad(&nodes, kRootPanel, &reason));
  CHECK_TRUE(reason.empty());

  std::vector<std::string> symbols;
  CollectSymbols(nodes[1], &symbols);
  size_t load_at = symbols.size();
  size_t first_at = symbols.size();
  for (size_t i = 0; i < symbols.size(); ++i) {
    if (symbols[i] == kRootPanel && load_at == symbols.size()) load_at = i;
    if (symbols[i] == "first_screen" && first_at == symbols.size()) first_at = i;
  }
  CHECK_TRUE(load_at < first_at);

  // Idempotent: a second call adds nothing.
  const size_t before = symbols.size();
  CHECK_TRUE(AddPanelLoad(&nodes, kRootPanel, &reason));
  std::vector<std::string> again;
  CollectSymbols(nodes[1], &again);
  CHECK_EQ(again.size(), before);

  // And the edited tree still compiles and reparses.
  std::string error;
  CHECK_TRUE(Reparse(nodes, &error).size() == nodes.size());

  // Refuses, and changes nothing, without its anchor.
  std::vector<dtb::Node> bare = {Arr({Sym("max_push_depth"), dtb::Node::Int(2)})};
  reason.clear();
  CHECK_FALSE(AddPanelLoad(&bare, kRootPanel, &reason));
  CHECK_TRUE(!reason.empty());
  CHECK_EQ(bare.size(), 1u);
}

void TestPanelEnterAppend() {
  BeginCase("a retail panel's enter is appended to last, and a missing panel is refused");

  // The retail Audio page's own enter is `{enter {do {this populate_menu} ...}}`: a block whose
  // first child is the `enter` symbol. The edit appends after that child because the panel's own
  // enter is what fills the scene; the appended statements need the loaded objects.
  std::vector<dtb::Node> nodes = {Cmd(
      {Sym("new"), Sym("UIPanel"), Sym("av_options_panel"),
       Arr({Sym("file"), Str("av_options.milo")}),
       Arr({Sym("enter"), Cmd({Sym("do"), Cmd({Var("this"), Sym("populate_menu")})})})})};
  std::string reason;
  const std::vector<dtb::Node> statements = {
      Cmd({Sym("header.lbl"), Sym("set"), Sym("text_token"), Sym("settings_title_audio")})};
  CHECK_TRUE(AppendPanelEnterStatements(&nodes, "av_options_panel", statements, &reason));
  CHECK_TRUE(reason.empty());

  dtb::Node* enter = nullptr;
  for (dtb::Node& member : nodes[0].kids) {
    if (member.tag == dtb::kArray && !member.kids.empty() && HasText(member.kids[0], "enter")) {
      enter = &member;
      break;
    }
  }
  CHECK_TRUE(enter != nullptr);
  if (enter != nullptr) {
    CHECK_EQ(enter->kids.size(), 3u);
    CHECK_TRUE(HasText(enter->kids[1], "populate_menu"));
    CHECK_TRUE(HasText(enter->kids[2], "header.lbl"));
  }

  // The edited tree still compiles and reparses.
  std::string error;
  CHECK_TRUE(Reparse(nodes, &error).size() == nodes.size());

  // Refuses, and changes nothing, when the panel is absent or its `enter` member is missing.
  std::vector<dtb::Node> other = {Cmd({Sym("new"), Sym("UIPanel"), Sym("other_panel"),
                                       Arr({Sym("file"), Str("other.milo")})})};
  reason.clear();
  CHECK_FALSE(AppendPanelEnterStatements(&other, "av_options_panel", statements, &reason));
  CHECK_TRUE(!reason.empty());
  CHECK_EQ(other.size(), 1u);
  CHECK_EQ(other[0].kids.size(), 4u);

  std::vector<dtb::Node> no_enter = {Cmd({Sym("new"), Sym("UIPanel"), Sym("av_options_panel"),
                                          Arr({Sym("file"), Str("av_options.milo")})})};
  reason.clear();
  CHECK_FALSE(AppendPanelEnterStatements(&no_enter, "av_options_panel", statements, &reason));
  CHECK_TRUE(!reason.empty());
  CHECK_EQ(no_enter[0].kids.size(), 4u);
}

void TestNativeAudioOrganization() {
  BeginCase("Audio keeps its native controls and opens Background Music in both contexts");
  const auto overscan = Arr({Sym("av_overscan"), Sym("enabled_token")});
  const auto slider = Cmd({Sym("track_sound_slider.sld"), Sym("set_showing"), Sym("TRUE")});
  std::vector<Node> roots = {Cmd({Sym("new"), Sym("UIPanel"), Sym("av_options_panel"),
      Arr({Sym("enter"), Cmd({Var("this"), Sym("enter_audio_video")})}),
      Arr({Sym("enter_audio_video"), Cmd({Sym("checkbox.lst"), Sym("set_data"),
          Arr({overscan, Sym("av_active_track_volume"), Sym("av_sound_volume"),
               Arr({Sym("av_bass_boost"), Sym("enabled_token")})}),
          Node::Int(0), Sym("FALSE"), Sym("TRUE")})}),
      Arr({Sym("SELECT_MSG"), Cmd({Sym("switch"), Cmd({Sym("checkbox.lst"), Sym("selected_sym")}),
          Arr({Sym("av_overscan"), Cmd({Sym("console_data"), Sym("set_overscan_enabled"), Sym("TRUE")})}),
          Arr({Sym("av_active_track_volume"), slider}),
          Arr({Sym("av_sound_volume"), Cmd({Sym("native_sound_slider")})}),
          Arr({Sym("av_bass_boost"), Cmd({Sym("native_bass_save")})})})}),
      Arr({Sym("BUTTON_DOWN_MSG"), Cmd({Sym("native_slider_confirm_cancel_and_save")})})}),
      Cmd({Sym("new"), Sym("UIScreen"), Sym("av_options_screen")}),
      Cmd({Sym("new"), Sym("UIScreen"), Sym("av_options_pause_screen")})};
  std::string why;
  CHECK_TRUE(ReorganizeAudioPage(&roots, &why));
  CHECK_TRUE(why.empty());
  CHECK_FALSE(HasSymbol(roots[0], "av_overscan"));
  CHECK_TRUE(HasSymbol(roots[0], "native_slider_confirm_cancel_and_save"));
  CHECK_TRUE(HasSymbol(roots[0], "native_sound_slider"));
  CHECK_TRUE(HasSymbol(roots[0], "native_bass_save"));
  CHECK_TRUE(HasSymbol(roots[0], "settings_title_audio"));
  const auto audio_rows = Words(roots[0]);
  const auto row_list = std::ranges::search(audio_rows,
      std::vector<std::string>{"av_active_track_volume", "av_sound_volume",
                               "av_bass_boost", "enabled_token", "settings_menu_music"});
  CHECK_FALSE(row_list.empty());
  CHECK_TRUE(CaseWords(roots, "settings_menu_music") ==
             std::vector<std::string>({"settings_menu_music", "ui", "current_screen",
                                       "open_background_music"}));
  CHECK_FALSE(HasSymbol(roots[0], "settings_menu_music_screen"));
  CHECK_FALSE(HasSymbol(roots[0], "settings_menu_music_pause_screen"));
  CHECK_TRUE(HasSymbol(roots[1], "settings_menu_music_screen"));
  CHECK_FALSE(HasSymbol(roots[1], "settings_menu_music_pause_screen"));
  CHECK_TRUE(HasSymbol(roots[2], "settings_menu_music_pause_screen"));
  CHECK_FALSE(HasSymbol(roots[2], "settings_menu_music_screen"));
  CHECK_TRUE(PanelRowSymbols("settings_menu_music_panel") ==
      std::vector<std::string>({"settings_dlc_menu_songs", "settings_music_player", "settings_music_navigation", "settings_play_current"}));
  const auto definitions = DefinitionRoots();
  CHECK_TRUE(HasSymbol(definitions.front(), "settings_av_screen"));
  std::vector<std::string> strings;
  for (const auto& root : definitions) CollectText(root, &strings);
  CHECK_TRUE(std::find(strings.begin(), strings.end(), "rbbz-settings/set/linked.general.dlc_menu_songs/b:0") != strings.end());
  CHECK_TRUE(std::find(strings.begin(), strings.end(), "rbbz-settings/set/linked.interface.background_music_navigation/b:1") != strings.end());
  CHECK_EQ(Reparse(roots, &why).size(), 3u);
  const auto before = dtb::Compile(roots);
  CHECK_FALSE(ReorganizeAudioPage(&roots, &why));
  CHECK_TRUE(dtb::Compile(roots) == before);
}

void TestSplashReroute() {
  BeginCase("the main-menu row is re-pointed at the merged root, keeping its symbol");

  std::vector<dtb::Node> nodes = SplashFixture();
  std::string reason;
  CHECK_TRUE(RerouteRow(&nodes, kMainMenuRow, MainMenuRouteBody(), &reason));
  CHECK_TRUE(reason.empty());

  const std::vector<std::string> words = Words(nodes[0]);
  CHECK_TRUE(std::find(words.begin(), words.end(), kMainMenuRow) != words.end());
  CHECK_TRUE(std::find(words.begin(), words.end(), kRootScreen) != words.end());
  CHECK_TRUE(std::find(words.begin(), words.end(), "splash_screen") != words.end());
  // The retail destination is gone, and the rows that were not re-pointed are untouched.
  CHECK_TRUE(std::find(words.begin(), words.end(), "options_screen") == words.end());
  CHECK_TRUE(std::find(words.begin(), words.end(), "splash_start") != words.end());
  CHECK_TRUE(std::find(words.begin(), words.end(), "splash_exit") != words.end());

  // The row *list* still holds the symbol, because the merge keeps the retail row and only changes
  // where the row goes. That is the whole difference from P1/P5's added Advanced Settings row,
  // which needed a new array element, a new case and a new locale key.
  std::vector<std::string> symbols;
  CollectSymbols(nodes[0], &symbols);
  CHECK_TRUE(std::find(symbols.begin(), symbols.end(), std::string(kMainMenuRow)) !=
             symbols.end());

  std::string error;
  CHECK_TRUE(Reparse(nodes, &error).size() == nodes.size());
}

// The main menu's option array, found the way the authoring edit finds it: an array holding the
// first and the last retail row symbol.
const dtb::Node* FindOptionArray(const dtb::Node& node) {
  if (node.tag == dtb::kArray && node.kids.size() >= 2 && node.kids[0].tag == dtb::kSymbol &&
      node.kids[0].text == "splash_start" && node.kids.back().text == "splash_exit") {
    return &node;
  }
  for (const dtb::Node& kid : node.kids) {
    if (const dtb::Node* hit = FindOptionArray(kid)) {
      return hit;
    }
  }
  return nullptr;
}

void TestPlayCurrentSongRow() {
  BeginCase("the Play Current Song entry lands second, carries the probes the host answers, and "
            "needs a configured boot");

  // A boot that did not configure the feature builds no row: the edit refuses, and the record is
  // untouched - which is exactly what "the setting is off" and "no DLC song is playing" mean.
  std::vector<dtb::Node> none = SplashFixture();
  std::string reason;
  CHECK_FALSE(AddPlayCurrentSongRow(&none, &reason));
  CHECK_TRUE(!reason.empty());
  CHECK_TRUE(!HasSymbol(none[0], kPlayCurrentRow));

  // The boot configuration: the setting on with a two-song pool (the pool is what the payload
  // bakes, so the builder cannot be called without one).
  MenuConfiguration configuration;
  configuration.play_current_song = true;
  configuration.menu_music_songs = {"16candles", "lycanthrope"};
  ConfigureMenu(configuration);

  std::vector<dtb::Node> nodes = SplashFixture();
  CHECK_TRUE(AddPlayCurrentSongRow(&nodes, &reason));
  CHECK_TRUE(reason.empty());

  // The option array: our symbol directly after `splash_start` - the menu's second entry - with every
  // retail row still present and in its retail order.
  const dtb::Node* array = FindOptionArray(nodes[0]);
  CHECK_TRUE(array != nullptr);
  if (array != nullptr) {
    CHECK_EQ(array->kids.size(), 8u);
    CHECK_TRUE(array->kids[0].text == "splash_start");
    CHECK_TRUE(array->kids[1].text == kPlayCurrentRow);
    CHECK_TRUE(array->kids[2].text == "splash_leaderboard");
    CHECK_TRUE(array->kids.back().text == "splash_exit");
  }

  // Resolve the captured song dynamically, including songs prepared after this
  // record was authored. Keep SongMgr's native lookup/mount/chosen flow.
  const std::vector<std::string> body = CaseWords(nodes, kPlayCurrentRow);
  for (const char* word : {"file_exists", "read_file", "rbbz-play/song",
                           "rbbz-play/begin", "rbbz-play/result/resolved",
                           "rbbz-play/result/no-track", "rbbz-play/result/missing-name",
                           "rbbz-play/result/missing-data",
                           "get_song_id_from_short_name", "set_song", "mount_current_content",
                           "set_current_song", "song_chosen", "rbbz-notice/play-current"}) {
    CHECK_TRUE(std::find(body.begin(), body.end(), word) != body.end());
  }
  for (const char* stale : {"16candles", "lycanthrope", "rbbz-play/current/0",
                            "powerup_select_screen"}) {
    CHECK_TRUE(std::find(body.begin(), body.end(), stale) == body.end());
  }
  CHECK_TRUE(std::find(body.begin(), body.end(), kRootScreen) == body.end());

  // The native setter does not refresh Ultimate's script globals. In particular,
  // an unplayed song must clear a previous selection's comparison before loading.
  CHECK_TRUE(std::find(body.begin(), body.end(), "scoresArray") == body.end());
  std::vector<dtb::Node> ultimate = SplashFixture();
  CHECK_TRUE(AddPlayCurrentSongRow(&ultimate, &reason, true));
  const auto find_choose = [](const auto& self, const Node& node) -> const Node* {
    if (node.tag == dtb::kCommand && !node.kids.empty() && node.kids[0].text == "do") {
      for (const Node& child : node.kids)
        if (child.tag == dtb::kCommand && child.kids.size() >= 2 &&
            child.kids[1].text == "song_chosen") return &node;
    }
    for (const Node& child : node.kids)
      if (const Node* found = self(self, child)) return found;
    return nullptr;
  };
  const Node* choose = find_choose(find_choose, ultimate[0]);
  CHECK_TRUE(choose != nullptr);
  if (choose && choose->kids.size() == 12) {
    // Metadata and the score lookup must agree on the resolved song, with no
    // dependence on the library cursor (which the shortcut never navigates).
    const Node& id = choose->kids[6];
    CHECK_TRUE(id.kids[0].text == "set" && id.kids[1].text == "cur_song_id");
    CHECK_TRUE(id.kids[2].kids[0].text == "rbbz_play_data");
    CHECK_TRUE(id.kids[2].kids[1].text == "id");
    const Node& reset = choose->kids[7];
    CHECK_TRUE(reset.kids[0].text == "set" && reset.kids[1].text == "pb");
    CHECK_TRUE(reset.kids[2].text == "FALSE");
    const Node& score = choose->kids[8].kids[1].kids[1];
    CHECK_TRUE(score.kids[0].text == "find");
    CHECK_TRUE(score.kids[1].text == "scoresArray");
    CHECK_TRUE(score.kids[2].text == "cur_song_id");
    const Node& condition = choose->kids[8].kids[2].kids[1];
    CHECK_TRUE(condition.kids[0].text == "&&");
    CHECK_TRUE(condition.kids[1].text == "show_pb");
    CHECK_TRUE(condition.kids[2].text == "rbbz_play_score");
    CHECK_TRUE(condition.kids[3].kids[0].text == "!");
    CHECK_TRUE(condition.kids[3].kids[1].kids[1].text == "is_participating_user_online");
    CHECK_TRUE(choose->kids[9].kids[1].text == "set_song");
  } else {
    CHECK_TRUE(false);
  }
  std::string ultimate_error;
  CHECK_TRUE(Reparse(ultimate, &ultimate_error).size() == ultimate.size());

  // The label exists exactly while the row does (the menu draws the symbol's locale text).
  bool labelled = false;
  for (const auto& label : Labels()) {
    if (label.first == kPlayCurrentRow) {
      labelled = true;
      CHECK_TRUE(label.second == kPlayCurrentLabel);
    }
  }
  CHECK_TRUE(labelled);

  // A second pass refuses (the array already carries the row), and the record still compiles and
  // reparses - the property that makes it safe to serve.
  std::string again;
  CHECK_FALSE(AddPlayCurrentSongRow(&nodes, &again));
  CHECK_TRUE(!again.empty());
  std::string error;
  CHECK_TRUE(Reparse(nodes, &error).size() == nodes.size());

  // The rows the recent owner requests add to the Downloadable Content page owe the line budget
  // measured for this surface (a drawn line is `<label>: <value>`; over 28 characters the value is
  // not drawn). `settings_dlc_refresh` is the refresh entry's own switch (owner request,
  // 2026-10-15, renamed `Refresh Songs` 2026-10-22) - "Refresh Songs: Visible" is 17 characters, and
  // its label alone 13.
  for (const auto& label : Labels()) {
    if (label.first == "settings_dlc_menu_songs_on" ||
        label.first == "settings_play_current_on" ||
        label.first == "settings_dlc_refresh_on" ||
        label.first == "settings_dlc_refresh_off") {
      CHECK_TRUE(label.second.size() <= 28u);
    }
    if (label.first == "settings_dlc_refresh_on") {
      CHECK_TRUE(label.second == "Refresh Songs: Visible");
    }
  }
  CHECK_TRUE(std::string(kPlayCurrentLabel).size() <= 22u);

  // Back to the shipped configuration: the tests after this one must see the surface without the
  // feature (the configuration is process-wide, and a leftover would leak into their label and
  // orphan checks).
  ConfigureMenu(MenuConfiguration{});
  for (const auto& label : Labels()) {
    CHECK_TRUE(label.first != kPlayCurrentRow);
  }
  configuration.play_current_song = false;
  configuration.menu_refresh_trial = true;
  configuration.menu_music_songs.clear();
  ConfigureMenu(configuration);
  CHECK_TRUE(AddPlayCurrentSongRow(&none, &reason));
  const auto trial_labels = Labels();
  CHECK_TRUE(std::any_of(trial_labels.begin(), trial_labels.end(), [](const auto& label) {
    return label.first == kPlayCurrentRow && label.second == kPlayCurrentLabel;
  }));
  ConfigureMenu(MenuConfiguration{});
}

void TestDownloadContentRow() {
  BeginCase("the restored Download Content row clones the shipped action and stays off by default");

  // A splash record carrying the shipped `splash_dlc` case, which SplashFixture deliberately does
  // not (it is the refresh row's host, and the fixture stays minimal).
  const auto fixture = [] {
    const std::vector<dtb::Node> rows = {Sym("splash_start"), Sym("splash_dlc"),
                                         Sym("splash_exit")};
    const Node enter =
        Cmd({Sym("do"), Cmd({Var("options_array"), Cmd({Sym("array"), Arr(rows)})}),
             Cmd({Sym("start.lst"), Sym("set_data"), Var("options_array")})});
    const Node start_case = Arr({Sym("splash_start"), Cmd({Var("this"), Sym("goto_main_hub")})});
    const Node dlc_case = Arr({Sym("splash_dlc"), Cmd({Sym("if_else"), Sym("online"),
                                                       Sym("store"), Sym("popup")})});
    const Node exit_case = Arr(
        {Sym("splash_exit"), Cmd({Sym("ui"), Sym("goto_screen"), Sym("confirm_exit_game_screen")})});
    const Node table = Cmd({Sym("switch"), Cmd({Sym("start.lst"), Sym("selected_sym")}),
                           start_case, dlc_case, exit_case});
    return std::vector<dtb::Node>{Cmd({Sym("new"), Sym("UIPanel"), Sym("splash_panel"),
                                      Arr({Sym("file"), Str("splash.milo")}),
                                      Arr({Sym("enter"), enter}),
                                      Arr({Sym("SELECT_MSG"), table})})};
  };

  // The visibility switch's compiled default is hidden, so an untouched boot refuses the edit.
  std::vector<dtb::Node> off = fixture();
  std::string reason;
  CHECK_FALSE(AddDownloadContentRow(&off, &reason));
  CHECK_TRUE(!reason.empty());
  CHECK_TRUE(!HasSymbol(off[0], kDownloadContentRow));

  MenuConfiguration configuration;
  configuration.download_content_row = true;
  ConfigureMenu(configuration);

  std::vector<dtb::Node> nodes = fixture();
  CHECK_TRUE(AddDownloadContentRow(&nodes, &reason));
  CHECK_TRUE(reason.empty());

  // The option array: the restored row directly after the retail row it is cloned from, with the
  // rest of retail's order untouched.
  const dtb::Node* array = FindOptionArray(nodes[0]);
  CHECK_TRUE(array != nullptr);
  if (array != nullptr) {
    CHECK_EQ(array->kids.size(), 4u);
    CHECK_TRUE(array->kids[0].text == "splash_start");
    CHECK_TRUE(array->kids[1].text == "splash_dlc");
    CHECK_TRUE(array->kids[2].text == kDownloadContentRow);
    CHECK_TRUE(array->kids.back().text == "splash_exit");
  }

  // The case is the shipped action verbatim: the store branch, not the refresh sentinel.
  const std::vector<std::string> body = CaseWords(nodes, kDownloadContentRow);
  for (const char* word : {"if_else", "online", "store", "popup"}) {
    CHECK_TRUE(std::find(body.begin(), body.end(), word) != body.end());
  }
  CHECK_TRUE(std::find(body.begin(), body.end(), "rbbz_dlc_refresh") == body.end());

  // The label exists exactly while the row does.
  bool labelled = false;
  for (const auto& label : Labels()) {
    if (label.first == kDownloadContentRow) {
      labelled = true;
      CHECK_TRUE(label.second == kDownloadContentLabel);
    }
  }
  CHECK_TRUE(labelled);

  // A second pass refuses, and the record still compiles and reparses.
  std::string again;
  CHECK_FALSE(AddDownloadContentRow(&nodes, &again));
  CHECK_TRUE(!again.empty());
  std::string error;
  CHECK_TRUE(Reparse(nodes, &error).size() == nodes.size());

  ConfigureMenu(MenuConfiguration{});
  for (const auto& label : Labels()) {
    CHECK_TRUE(label.first != kDownloadContentRow);
  }
  configuration.download_content_row = false;
  configuration.menu_refresh_trial = true;
  ConfigureMenu(configuration);
  auto hidden_at_boot = fixture();
  CHECK_TRUE(AddDownloadContentRow(&hidden_at_boot, &reason));
  const auto trial_labels = Labels();
  CHECK_TRUE(std::any_of(trial_labels.begin(), trial_labels.end(), [](const auto& label) {
    return label.first == kDownloadContentRow && label.second == kDownloadContentLabel;
  }));
  ConfigureMenu(MenuConfiguration{});
}

std::vector<std::string> PageRows(const std::string& panel_name);
void TestDownloadContentVisibilityAndNoDlc() {
  BeginCase("shortcut settings remain reachable when shortcuts are hidden or unavailable");
  MenuConfiguration configuration;
  configuration.has_dlc_library = false;
  configuration.refresh_row_on = false;
  configuration.rhythmverse_row = false;
  configuration.availability["general.play_current_song"] = "no playable DLC songs found";
  ConfigureMenu(configuration);
  const std::vector<std::string> shortcuts = {"settings_dlc_refresh", "settings_mm_download_content", "settings_mm_leaderboard", "settings_mm_achievements", "settings_mm_exit", "settings_mm_upgrade"};
  CHECK_TRUE(PanelRowSymbols("settings_main_menu_panel") == shortcuts);
  CHECK_TRUE(PageRows(PausePanel("settings_main_menu_panel")) == shortcuts);
  CHECK_TRUE(PanelRowSymbols("settings_main_menu_extra_panel").empty());
  CHECK_TRUE(PanelRowSymbols("settings_main_menu_base_panel").empty());
  CHECK_TRUE(HelpTextFor("settings_play_current").find("no playable DLC songs") != std::string::npos);
  bool upgrade_unavailable = false;
  bool refresh_visible = false;
  for (const auto& [key, label] : Labels()) {
    if (key == "settings_mm_upgrade") upgrade_unavailable = label == "Unlock Full Game: Unavailable";
    if (key == "settings_dlc_refresh_on") refresh_visible = label == "Refresh Songs: Visible";
  }
  CHECK_TRUE(upgrade_unavailable);
  CHECK_TRUE(refresh_visible);
  configuration.trial_mode = true;
  ConfigureMenu(configuration);
  bool download_unavailable = false;
  bool upgrade_visible = false;
  for (const auto& [key, label] : Labels()) {
    if (key == "settings_mm_download_content") download_unavailable = label == "Download Content: Unavailable";
    if (key == "settings_mm_upgrade_off") upgrade_visible = label == "Unlock Full Game: Visible";
  }
  CHECK_TRUE(download_unavailable);
  CHECK_TRUE(upgrade_visible);
  ConfigureMenu({});
}

void TestPauseReroute() {
  BeginCase("the in-song pause row keeps retail's own focus switch, and the record is left alone");

  std::vector<dtb::Node> nodes = PauseFixture();
  std::string reason;
  CHECK_TRUE(RerouteRow(&nodes, kPauseMenuRow, PauseRouteBody(), &reason));
  CHECK_TRUE(reason.empty());

  const std::vector<std::string> words = Words(nodes[0]);
  CHECK_TRUE(std::find(words.begin(), words.end(), kPauseMenuRow) != words.end());
  // Retail's own in-song behaviour, restored verbatim: hand the focus to the pause panel's inline
  // list. Measured: every body that leaves the pause list instead - `{transition_to ...}`, on the
  // panel's own primitive, and `{ui goto_screen ...}`, the main menu's - faults the guest with
  // `read of guest 0x00000024` on Confirm, and so does retail's switch plus the jump in one frame.
  // The switch's *other* cases do jump (retail's own `pause_controls` / `credits` rows), which is
  // what the merge uses; this row is the one that must not.
  const std::vector<std::string> body = CaseWords(nodes, kPauseMenuRow);
  CHECK_TRUE(std::find(body.begin(), body.end(), "options.lst") != body.end());
  CHECK_TRUE(std::find(body.begin(), body.end(), "update_focus") != body.end());
  CHECK_TRUE(std::find(body.begin(), body.end(), "goto_screen") == body.end());
  CHECK_TRUE(std::find(body.begin(), body.end(), "transition_to") == body.end());
  CHECK_TRUE(std::find(body.begin(), body.end(), kRootPauseScreen) == body.end());
  // The panel's own Back row for the inline list is untouched, which is what makes the retail in-song
  // page still usable while the merge of that list's contents is pending.
  CHECK_TRUE(std::find(words.begin(), words.end(), "pause_options_back") != words.end());

  std::string error;
  CHECK_TRUE(Reparse(nodes, &error).size() == nodes.size());
}

void TestInSongContext() {
  BeginCase("every page has an in-song twin, and the in-song list is the merged root's own rows");

  // The name mapping is the whole mechanism: a page reached from inside a song is a different screen
  // (same panel *definition*, in-song name) because its bodies must point at the in-song twins below
  // it. Retail does the same thing by hand (`av_options_pause_screen`, `pause_credits_screen`).
  CHECK_TRUE(PauseScreen("settings_general_screen") == "settings_general_pause_screen");
  CHECK_TRUE(PauseScreen("settings_screen") == kRootPauseScreen);
  CHECK_TRUE(PausePanel("settings_panel") == "settings_pause_panel");
  CHECK_TRUE(PausePanel("settings_general_panel") == "settings_general_pause_panel");

  // Retail's own in-song twins are named by retail, not by the suffix rule.
  CHECK_TRUE(InSongDestination("controller_config_screen") == "controller_config_pause_screen");
  CHECK_TRUE(InSongDestination("av_options_screen") == "av_options_pause_screen");
  CHECK_TRUE(InSongDestination("credits_screen") == "pause_credits_screen");
  CHECK_TRUE(InSongDestination("tutorials_screen") == "tutorials_pause_screen");

  // The in-song rows: the *same* symbols the main-menu root uses, except the Controls row, which
  // retail's pause switch spells `pause_controls` (requesting that spelling is what reuses retail's
  // own case instead of adding a second body for the same page).
  const std::vector<std::string> six = PauseRootRows(true);
  const std::vector<std::string> five = PauseRootRows(false);
  CHECK_EQ(six.size(), 6u);
  CHECK_EQ(five.size(), 6u);
  CHECK_TRUE(six == std::vector<std::string>({"settings_general", "calibration", "pause_controls", "audio_video_options", "pause_tutorial", "credits"}));
  CHECK_TRUE(five == six);

  // A row of ours in song jumps to its twin and points that twin's Back at whoever sent us.
  const dtb::Node body = Cmd({InSongRowBody("settings_general_screen")});
  CHECK_TRUE(HasText(body, "settings_general_pause_screen"));
  CHECK_FALSE(HasText(body, "settings_general_screen"));  // never the main-menu screen
  CHECK_TRUE(HasText(body, "back_screen"));
  CHECK_TRUE(HasText(body, "current_screen"));

  // Two invariants that together say the in-song context is closed: every main-menu screen has a
  // twin to land on, and no in-song panel names a main-menu destination (which is what would send a
  // page in a song back out to the main-menu tree).
  const std::vector<std::string> screens = ScreenNames();
  const size_t half = screens.size() / 2;
  std::vector<std::string> menu_screens;
  for (size_t i = 0; i < half; ++i) {
    menu_screens.push_back(screens[i]);
    CHECK_TRUE(std::find(screens.begin(), screens.end(), PauseScreen(screens[i])) !=
               screens.end());
  }
  CHECK_EQ(menu_screens.size(), kExpectedPagesPerContext);
  std::vector<std::string> in_song_panels_names = PanelNames();
  in_song_panels_names.erase(in_song_panels_names.begin(),
                             in_song_panels_names.begin() + static_cast<std::ptrdiff_t>(half));
  int in_song_panels = 0;
  for (const dtb::Node& root : DefinitionRoots()) {
    const std::vector<std::string> words = Words(root);
    if (std::find(words.begin(), words.end(), "UIPanel") == words.end()) {
      continue;
    }
    const std::string& name = root.kids[2].text;
    if (std::find(in_song_panels_names.begin(), in_song_panels_names.end(), name) ==
        in_song_panels_names.end()) {
      continue;
    }
    ++in_song_panels;
    for (const std::string& screen : menu_screens) {
      CHECK_FALSE(HasText(root, screen));
    }
  }
  CHECK_EQ(in_song_panels, kExpectedPagesPerContext);

  // The two contexts' panel sets are retail's own, and the difference between them is
  // load-bearing - measured, not stylistic. Retail's in-song page screens that are entered with a
  // plain `{ui goto_screen ...}` (`controller_config_pause_screen`, `pause_credits_screen`) all
  // declare `game_fade_out_panel`, and the one in-song page without it is entered with
  // `{transition_to ...}` (`av_options_pause_screen`). A screen of ours without the fade panel,
  // reached by a plain goto from the pause menu's inline list, faults the guest with
  // `read of guest 0x00000024` during the switch (P5b-r2, `out/_swap/p5b/r2long.log`), and the same
  // screen with it enters cleanly. The main-menu twin must *not* carry it: that is the main-menu set.
  bool seen_in_song_screen = false;
  bool seen_menu_screen = false;
  for (const dtb::Node& root : DefinitionRoots()) {
    if (!HasText(root, "UIScreen")) {
      continue;
    }
    const bool in_song = HasText(root, "settings_general_pause_screen");
    const bool menu = HasText(root, "settings_general_screen");
    if (!in_song && !menu) {
      continue;
    }
    if (in_song) {
      seen_in_song_screen = true;
      CHECK_TRUE(HasText(root, "game_panel"));
      CHECK_TRUE(HasText(root, "pause_panel"));
      CHECK_TRUE(HasText(root, "game_fade_out_panel"));
      CHECK_TRUE(HasText(root, "background_night_panel"));
    } else {
      seen_menu_screen = true;
      CHECK_FALSE(HasText(root, "game_fade_out_panel"));
      CHECK_FALSE(HasText(root, "pause_panel"));
    }
  }
  CHECK_TRUE(seen_in_song_screen);
  CHECK_TRUE(seen_menu_screen);
}

void TestPauseMergeEdits() {
  BeginCase("the in-song list is merged, and only a record that still holds retail's five is");

  // A record without the fill (or without the switch) is refused rather than half-rewritten: the
  // shipped pause record is retail's, and a merge that guessed would break the one in-song page that
  // currently works.
  {
    std::vector<dtb::Node> bare = {Cmd({Sym("new"), Sym("UIPanel"), Sym("pause_panel"),
                                        Arr({Sym("file"), Str("pause.milo")})})};
    std::string reason;
    CHECK_FALSE(MergePauseListRows(&bare, &reason));
    CHECK_TRUE(!reason.empty());
    CHECK_FALSE(AddPauseSwitchCase(&bare, "settings_general", MainMenuRouteBody(), &reason));
    CHECK_TRUE(!reason.empty());
  }

  std::vector<dtb::Node> nodes = PauseFixture();
  std::string reason;

  // The fill becomes a gate-aware pair: the six-row list where the provider is active, the five-row
  // one where it is not.
  CHECK_TRUE(MergePauseListRows(&nodes, &reason));
  CHECK_TRUE(reason.empty());
  const std::vector<std::string> words = Words(nodes[0]);
  CHECK_TRUE(std::find(words.begin(), words.end(), "if_else") != words.end());
  CHECK_TRUE(std::find(words.begin(), words.end(), "file_exists") != words.end());
  CHECK_TRUE(std::find(words.begin(), words.end(), kProviderQuery) != words.end());
  CHECK_TRUE(std::find(words.begin(), words.end(), "settings_general") != words.end());
  CHECK_TRUE(std::find(words.begin(), words.end(), "settings_gameplay") == words.end());  // nested under Game
  CHECK_TRUE(std::find(words.begin(), words.end(), "pause_controls") != words.end());
  // Retail's five are still named (both branches carry the ones that survive), and the rows retail
  // had but the merge moves under General are gone from the *list*.
  CHECK_TRUE(std::find(words.begin(), words.end(), "pause_tutorial") != words.end());
  CHECK_TRUE(std::find(words.begin(), words.end(), "credits") != words.end());

  // Running it twice refuses: the record no longer holds retail's five-symbol fill, which is the
  // guard that keeps a second pass from eating the first one's work.
  CHECK_FALSE(MergePauseListRows(&nodes, &reason));
  CHECK_TRUE(!reason.empty());

  // The cases our two rows need. Each is appended to the switch that already dispatches retail's
  // rows, so it runs in the pause panel's own context - the context retail's `pause_controls` and
  // `credits` cases jump from, which is the one that works.
  const char* rows[] = {"settings_general", "settings_gameplay"};
  const char* screens[] = {"settings_general_screen", "settings_gameplay_screen"};
  for (size_t i = 0; i < 2; ++i) {
    CHECK_TRUE(AddPauseSwitchCase(&nodes, rows[i], InSongRowBody(screens[i]), &reason));
    CHECK_TRUE(reason.empty());
  }
  // A second case for the same row would be dead code a dump cannot tell from a live one, so it is
  // refused instead.
  CHECK_FALSE(AddPauseSwitchCase(&nodes, "settings_general", InSongRowBody("settings_general_screen"),
                                 &reason));
  CHECK_TRUE(!reason.empty());
  // Re-pointing a row retail already dispatches is RerouteRow's job, and that is how the Audio/Video
  // row moves from retail's page to the merged one.
  CHECK_TRUE(RerouteRow(&nodes, "audio_video_options",
                        InSongRowBody("settings_av_screen"), &reason));

  const std::vector<std::string> after = Words(nodes[0]);
  for (const char* screen : screens) {
    // A row of ours lands on the twin, never on the main-menu screen of the same page.
    CHECK_TRUE(std::find(after.begin(), after.end(), PauseScreen(screen)) != after.end());
    CHECK_FALSE(std::find(after.begin(), after.end(), screen) != after.end());
  }
  CHECK_TRUE(std::find(after.begin(), after.end(), "settings_av_pause_screen") != after.end());

  std::string error;
  CHECK_TRUE(Reparse(nodes, &error).size() == nodes.size());
}

void TestRerouteRefusesWithoutTheCase() {
  BeginCase("a re-route with no such case refuses, and changes nothing");

  std::vector<dtb::Node> nodes = SplashFixture();
  const size_t before = nodes.size();
  std::string reason;
  CHECK_FALSE(RerouteRow(&nodes, "no_such_row", MainMenuRouteBody(), &reason));
  CHECK_TRUE(!reason.empty());
  CHECK_EQ(nodes.size(), before);

  // A row *list* is not a case table: the option array holds bare symbols, so a symbol that appears
  // only there must not be matched. `splash_achievements` is in the array and has no case, and a
  // matcher that keyed on "first child of an array" would take it.
  CHECK_FALSE(RerouteRow(&nodes, "splash_achievements", MainMenuRouteBody(), &reason));
  CHECK_TRUE(!reason.empty());
}

void TestDoTakesStatementsDirectly() {
  BeginCase("every {do ...} takes runnable statements, and declarations use the array tag");

  // Two bugs of the same family, both measured in a real boot, both invisible to a structure-only
  // test because they *compile, parse and recompile byte for byte*:
  //
  //   1. `{do (stmt stmt ...)}` - a `do` whose single argument is an array of statements - does
  //      nothing at all. The merged root drew its title and no rows, because `populate_menu`'s
  //      `set_data` never ran.
  //   2. `{var rows <value>}` emitted as a *command* crashes the guest on entry with
  //      `read of guest 0x00000008`. This compiler encodes a declaration as an **array** whose
  //      first child is the var; a command whose first child is a var is an expression that *reads*
  //      one (that is what `{this populate_menu}` is).
  int dos = 0;
  for (const dtb::Node& root : DefinitionRoots()) {
    std::vector<const dtb::Node*> found;
    CollectDoCommands(root, &found);
    for (const dtb::Node* node : found) {
      ++dos;
      CHECK_TRUE(node->kids.size() >= 2);  // `{do}` with nothing to run is always a mistake
      bool started_statements = false;
      for (size_t i = 1; i < node->kids.size(); ++i) {
        const dtb::Node& kid = node->kids[i];
        const bool declaration =
            kid.tag == dtb::kArray && !kid.kids.empty() && kid.kids[0].tag == dtb::kVar;
        CHECK_TRUE(kid.tag == dtb::kCommand || declaration);
        // Declarations after executable statements are ignored by the guest interpreter.
        CHECK_FALSE(declaration && started_statements);
        if (!declaration) started_statements = true;
      }
    }
  }
  CHECK_TRUE(dos > 20);  // one per panel's populate_menu, plus the navigation statements

  // And the declaration that `populate_menu` builds its row list with is that array form: one
  // declaration (`rows`) per panel. The count is printed before it is indexed: an unguarded
  // `front()` on a vector that stays empty is how this check used to crash the harness instead of
  // failing it.
  const std::vector<dtb::Node> roots = DefinitionRoots();
  std::vector<const dtb::Node*> declarations;
  if (!roots.empty()) {
    CollectDeclarations(roots.front(), &declarations);
  }
  std::printf("[ INFO ] first root: %zu root(s), %zu declaration(s)\n", roots.size(),
              declarations.size());
  CHECK_EQ(declarations.size(), 1u);
  if (!declarations.empty()) {
    CHECK_TRUE(declarations.front()->kids[0].text == "rows");
  }
}

void TestLocaleEntry() {
  BeginCase("a label is appended once, a duplicate key is refused, and the retired row is absent");

  std::vector<dtb::Node> nodes = {Arr({Sym("splash_start"), Str("Start")})};
  std::string reason;
  CHECK_TRUE(AddLocaleEntry(&nodes, kRootPanel, "HELP & OPTIONS", &reason));
  CHECK_TRUE(reason.empty());
  CHECK_EQ(nodes.size(), 2u);
  CHECK_TRUE(nodes[1].kids[0].text == kRootPanel);
  CHECK_TRUE(nodes[1].kids[1].text == "HELP & OPTIONS");
  // The shape every locale file in this title uses: exactly two elements.
  CHECK_EQ(nodes[1].kids.size(), 2u);

  CHECK_FALSE(AddLocaleEntry(&nodes, "splash_start", "Other", &reason));
  CHECK_TRUE(!reason.empty());
  CHECK_EQ(nodes.size(), 2u);

  // P1/P5's added row is retired by the merge, and retiring it means its locale entry is not
  // written either: the payload is generated from the retail records, which never carried it.
  for (const auto& label : Labels()) {
    CHECK_TRUE(label.first != kRetiredRow);
  }

  std::string error;
  CHECK_TRUE(Reparse(nodes, &error).size() == nodes.size());
}

void TestEveryFillPlacesTheSelection() {
  BeginCase("every fill places the selection, and only the arrows move it afterwards");

  // The bug this pins, measured in a real boot: the first row was highlighted and Confirm ran the
  // *second* row's action, because a list keeps its selected symbol across a `set_data`. Retail
  // pairs the two everywhere it fills a list, and so does this definition: the placement is the
  // statement *directly after* the fill, in the same `populate_menu` body.
  //
  // The number of `set_selected` calls is deliberately not pinned to one per panel. The navigation
  // tables move the selection as well - one table per direction, one per provider state - and those
  // are the *only* other place a placement may appear. A row action or an arrow that wants a
  // different row re-runs `populate_menu` instead of placing an index itself, which is what keeps
  // the drawing and the selection from drifting apart again.
  const std::vector<dtb::Node> roots = DefinitionRoots();
  int fills = 0;
  int placements = 0;
  int moving = 0;
  for (const dtb::Node& root : roots) {
    if (IsScalePanel(root)) continue;
    std::vector<const dtb::Node*> menus;
    CollectMembers(root, "populate_menu", &menus);
    if (menus.empty()) {
      continue;  // a screen, not a panel
    }
    CHECK_EQ(menus.size(), 1u);  // one fill per panel
    const std::vector<const dtb::Node*> statements = DoStatements(*menus.front());
    for (size_t i = 0; i < statements.size(); ++i) {
      if (!IsCall(*statements[i], "set_data")) {
        continue;
      }
      ++fills;
      const bool placed = i + 1 < statements.size() &&
                          IsCall(*statements[i + 1], "set_selected") &&
                          statements[i + 1]->kids.size() == 3u &&
                          statements[i + 1]->kids[2].tag == dtb::kVar &&
                          statements[i + 1]->kids[2].text == "rbbz_settings_index";
      CHECK_TRUE(placed);  // edits preserve the focused row when its label changes
    }

    std::vector<const dtb::Node*> calls;
    FindCalls(root, "set_selected", &calls);
    placements += static_cast<int>(calls.size());
    for (const char* name : {"move_up", "move_down"}) {
      std::vector<const dtb::Node*> members;
      CollectMembers(root, name, &members);
      CHECK_EQ(members.size(), 1u);
      for (const dtb::Node* member : members) {
        std::vector<const dtb::Node*> inside;
        FindCalls(*member, "set_selected", &inside);
        moving += static_cast<int>(inside.size());
      }
    }
  }
  CHECK_EQ(fills, kExpectedListPages);                   // every panel, in both contexts
  CHECK_EQ(placements, fills + moving);  // fills place it; the arrows are the only other movers

  // Every placement is on our own list, with an integer index.
  for (const dtb::Node& root : roots) {
    if (IsScalePanel(root)) continue;
    std::vector<const dtb::Node*> calls;
    FindCalls(root, "set_selected", &calls);
    for (const dtb::Node* call : calls) {
      CHECK_EQ(call->kids.size(), 3u);
      CHECK_TRUE(call->kids[0].text == "options.lst");
      CHECK_TRUE(call->kids[2].tag == dtb::kVar);
    }
  }
}

// `{new UIScreen <name> {panels <panel>...} {focus <panel>} {back_screen <screen>}}` - the three
// facts a screen declares, read positionally rather than by searching the root for text, so a screen
// that merely *names* a symbol is never mistaken for the declaration that owns it.
struct ScreenFacts {
  std::string name;
  std::vector<std::string> panels;
  std::string focus;
  std::string back;
};

bool ReadScreenFacts(const dtb::Node& root, ScreenFacts* out) {
  if (root.tag != dtb::kCommand || root.kids.size() < 3 || root.kids[0].tag != dtb::kSymbol ||
      root.kids[0].text != "new" || root.kids[1].text != "UIScreen") {
    return false;
  }
  out->name = root.kids[2].text;
  for (size_t i = 3; i < root.kids.size(); ++i) {
    const dtb::Node& member = root.kids[i];
    if (member.tag != dtb::kArray || member.kids.size() < 2 || member.kids[0].tag != dtb::kSymbol) {
      continue;
    }
    if (member.kids[0].text == "panels") {
      out->panels.clear();
      for (size_t k = 1; k < member.kids.size(); ++k) {
        out->panels.push_back(member.kids[k].text);
      }
    } else if (member.kids[0].text == "focus") {
      out->focus = member.kids[1].text;
    } else if (member.kids[0].text == "back_screen") {
      out->back = member.kids[1].text;
    }
  }
  return true;
}

// Every `{ui goto_screen <name>}` in an authored tree. The context-free form retail's own shared
// panels use - `{ui goto_screen {{ui current_screen} get back_screen}}` - carries a command in that
// position rather than a symbol, so it is deliberately not collected: it resolves at run time.
void CollectScreenTargets(const dtb::Node& node, std::vector<std::string>* out) {
  if (node.tag == dtb::kCommand && node.kids.size() >= 3 && node.kids[0].tag == dtb::kSymbol &&
      node.kids[0].text == "ui" && node.kids[1].text == "goto_screen" &&
      node.kids[2].tag == dtb::kSymbol) {
    out->push_back(node.kids[2].text);
  }
  for (const dtb::Node& kid : node.kids) {
    CollectScreenTargets(kid, out);
  }
}

void TestEveryDestinationExists() {
  BeginCase("every panel and destination an authored tree names is one this payload provides");

  // What the *installed* records own: retail's own pages (including the four in-song twins a merged
  // row can be sent to, and the screens the pause state machine drives) and the retail panels our
  // screens share with it. Nothing here is ours, so a name outside both lists is a name no
  // declaration provides - which is the shape of a screen or panel that dereferences as null.
  const std::vector<std::string> retail_screens = {
      "game_screen",
      "splash_screen",
      "options_screen",
      "credits_screen",
      "tutorials_screen",
      "av_options_screen",
      "controller_config_screen",
      "cal_welcome_screen",
      "pause_credits_screen",
      "tutorials_pause_screen",
      "av_options_pause_screen",
      "controller_config_pause_screen",
      "pause_confirm_quit_song_screen",
      "confirm_exit_game_screen",
      // RhythmVerse plan P4: the authored search keys declare the retail store screen as their
      // static back target, because the store is the surface that opens them.
      "store_menu_screen"};
  const std::vector<std::string> retail_panels = {"game_panel",
                                                  "pause_panel",
                                                  "game_fade_out_panel",
                                                  "background_night_panel",
                                                  "shell_music_panel",
                                                  "menu_cache_panel",
                                                  "options_panel",
                                                  "av_options_panel",
                                                  "controller_config_panel",
                                                  "credits_panel"};

  auto known = [](const std::vector<std::string>& names, const std::string& name) {
    return std::find(names.begin(), names.end(), name) != names.end();
  };
  const std::vector<std::string> our_screens = ScreenNames();
  const std::vector<std::string> our_panels = PanelNames();
  auto screen_known = [&](const std::string& name) {
    return known(our_screens, name) || known(retail_screens, name);
  };
  auto panel_known = [&](const std::string& name) {
    return known(our_panels, name) || known(retail_panels, name);
  };

  int screens = 0;
  int targets = 0;
  for (const dtb::Node& root : DefinitionRoots()) {
    ScreenFacts facts;
    if (ReadScreenFacts(root, &facts)) {
      ++screens;
      // A screen's focus is one of the panels it hosts, and every panel it hosts has a declaration.
      if (!known(facts.panels, facts.focus)) {
        std::printf("         %s focuses %s, which it does not host\n", facts.name.c_str(),
                    facts.focus.c_str());
        CHECK_TRUE(false);
      }
      for (const std::string& panel : facts.panels) {
        if (!panel_known(panel)) {
          std::printf("         %s hosts unknown panel %s\n", facts.name.c_str(), panel.c_str());
          CHECK_TRUE(false);
        }
      }
      if (!screen_known(facts.back)) {
        std::printf("         %s returns to unknown screen %s\n", facts.name.c_str(),
                    facts.back.c_str());
        CHECK_TRUE(false);
      }
      continue;
    }
    std::vector<std::string> gotos;
    CollectScreenTargets(root, &gotos);
    for (const std::string& target : gotos) {
      ++targets;
      if (!screen_known(target)) {
        std::printf("         a row body jumps to unknown screen %s\n", target.c_str());
        CHECK_TRUE(false);
      }
    }
  }
  CHECK_EQ(screens, ScreenNames().size());
  // Every row that enters a screen of ours contributes one `{ui goto_screen <name>}`; the count is
  // reported rather than guessed at, because a change of row kind moves it.
  std::printf("         %d screen(s), %d goto_screen target(s), all known\n", screens, targets);
  CHECK_TRUE(targets > 20);
}

void TestButtonTableIsOneSwitch() {
  BeginCase("each button table is a single switch with its cases as direct children");

  // The bug this pins, measured in a real boot: a helper that returned a whole `{switch action ...}`
  // was spliced in as a *child* of the panel's switch, nesting one inside the other so its cases
  // were never evaluated - Start and Cancel did nothing at all, and a dump still looked plausible
  // because the outer switch was well formed.
  int tables = 0;
  for (const dtb::Node& root : DefinitionRoots()) {
    std::vector<const dtb::Node*> switches;
    CollectSwitchesOn(root, "action", &switches);
    if (switches.empty()) {
      continue;  // a screen, not a panel
    }
    CHECK_EQ(switches.size(), 1u);  // exactly one table per panel, never a nested second one
    ++tables;
    const dtb::Node& table = *switches.front();
    int starts = 0;
    int cancels = 0;
    int confirms = 0;
    for (const dtb::Node& kid : table.kids) {
      if (kid.tag != dtb::kArray || kid.kids.empty() || kid.kids[0].tag != dtb::kSymbol) {
        continue;
      }
      if (kid.kids[0].text == "kAction_Start") ++starts;
      if (kid.kids[0].text == "kAction_Cancel") ++cancels;
      if (kid.kids[0].text == "kAction_Confirm") ++confirms;
    }
    CHECK_EQ(starts, 1);     // a direct child of the table, so it can actually be selected
    CHECK_EQ(cancels, 1);
    // Measured (armS): the pad's A arrives as `kAction_Confirm`, so a table without this case drops
    // every press on a row - the failure that made A look inert. Both it and Start must reach the
    // row table, and they must reach it *directly*: forwarding to `{handle {this button_down ...}}`
    // the way retail forwards Start crashed the boot with `read of guest 0x0000000F`, because the
    // message variables that form passes are not in scope here.
    CHECK_EQ(confirms, 1);
    int selects = 0;
    for (const std::string& word : Words(*switches.front())) {
      if (word == "select_row") ++selects;
    }
    CHECK_TRUE(selects >= 2 || IsScalePanel(root));  // Confirm and Start both call it
  }
  CHECK_EQ(tables, kExpectedPages);  // every panel, in both contexts

  // And the row table itself exists once per panel, keyed on the list's selected symbol.
  int row_tables = 0;
  for (const dtb::Node& root : DefinitionRoots()) {
    if (IsScalePanel(root)) continue;
    std::vector<const dtb::Node*> members;
    CollectMembers(root, "select_row", &members);
    if (members.empty()) {
      continue;  // a screen, not a panel
    }
    CHECK_EQ(members.size(), 1u);  // exactly one row table per panel
    ++row_tables;

    std::vector<const dtb::Node*> own;
    CollectRowTables(*members.front(), &own);
    CHECK_EQ(own.size(), 1u);  // the table itself, keyed on the selected symbol

    // Every other switch on the same symbol is a navigation table. They may only live in
    // `move_up` / `move_down` - one per direction, one per provider state - or in the panel's own
    // Left/Right cases; a panel whose rows have no direction must carry none at all, or the arrows
    // would act on a row with nothing to move through. The `SCROLL_MSG` table (2026-10-19) is the
    // third allowed home: it is the handler that publishes the caption when a selection scrolls,
    // including the host's mouse hover, and a suppressed page carries none.
    std::vector<const dtb::Node*> all;
    CollectRowTables(root, &all);
    int in_moves = 0;
    for (const char* name : {"move_up", "move_down"}) {
      std::vector<const dtb::Node*> moves;
      CollectMembers(root, name, &moves);
      for (const dtb::Node* move : moves) {
        std::vector<const dtb::Node*> inside;
        CollectRowTables(*move, &inside);
        in_moves += static_cast<int>(inside.size());
      }
    }
    std::vector<const dtb::Node*> scroll_members;
    CollectMembers(root, "SCROLL_MSG", &scroll_members);
    int in_scroll = 0;
    for (const dtb::Node* scroll : scroll_members) {
      std::vector<const dtb::Node*> inside;
      CollectRowTables(*scroll, &inside);
      in_scroll += static_cast<int>(inside.size());
    }
    std::vector<const dtb::Node*> ultimate_members;
    CollectMembers(root, "apply_ultimate_value", &ultimate_members);
    int in_ultimate = 0;
    for (const dtb::Node* member : ultimate_members) {
      std::vector<const dtb::Node*> inside;
      CollectRowTables(*member, &inside);
      in_ultimate += static_cast<int>(inside.size());
    }
    const std::string panel_name =
        (root.kids.size() >= 3 && root.kids[2].tag == dtb::kSymbol) ? root.kids[2].text : "";
    const bool suppressed = SuppressesSettingsCaption(panel_name);
    CHECK_EQ(in_scroll, suppressed ? 0 : 1);
    const size_t extra =
        all.size() - 1u - static_cast<size_t>(in_moves) - static_cast<size_t>(in_scroll) -
        static_cast<size_t>(in_ultimate);
    CHECK_EQ(extra, HasWord(root, "kAction_Left") ? 2u : 0u);  // the two arrow tables, or none
  }
  CHECK_EQ(row_tables, kExpectedListPages);  // one row table per panel, in both contexts
}

void TestSelectAdvancesAndWraps() {
  BeginCase("a select row advances on Confirm and wraps at the last choice");

  // Owner decision, 2026-10-13: A on a horizontal selector steps to the next option and wraps at
  // the end, instead of staging the row and waiting for a second press. The Display row is a
  // three-choice select, so both the step and the wrap are visible in one page per context.
  const std::vector<dtb::Node> roots = DefinitionRoots();
  int pages = 0;
  for (const dtb::Node& root : roots) {
    if (root.tag != dtb::kCommand || root.kids.size() < 3 ||
        root.kids[2].text != "settings_display_panel" &&
            root.kids[2].text != "settings_display_pause_panel") {
      continue;
    }
    ++pages;
    std::vector<const dtb::Node*> members;
    CollectMembers(root, "select_row", &members);
    CHECK_EQ(members.size(), 1u);
    if (members.empty()) continue;
    std::vector<const dtb::Node*> tables;
    CollectRowTables(*members.front(), &tables);
    CHECK_EQ(tables.size(), 1u);
    if (tables.empty()) continue;
    const dtb::Node& table = *tables.front();

    const char* step[] = {
        "settings_display_windowed", "settings_display_borderless",
        "settings_display_fullscreen",
    };
    const char* next[] = {
        "rbbz-settings/invoke/display.preview.borderless/-",
        "rbbz-settings/invoke/display.preview.fullscreen/-",
        "rbbz-settings/invoke/display.preview.windowed/-",  // wrap
    };
    const char* previous[] = {
        "rbbz-settings/invoke/display.preview.fullscreen/-",  // wrap
        "rbbz-settings/invoke/display.preview.windowed/-",
        "rbbz-settings/invoke/display.preview.borderless/-",
    };
    const auto previewPaths = [](const std::vector<std::string>& words) {
      std::vector<std::string> paths;
      for (const std::string& word : words) {
        if (word.starts_with("rbbz-settings/invoke/display.preview.")) paths.push_back(word);
      }
      return paths;
    };
    for (size_t i = 0; i < 3; ++i) {
      const std::vector<std::string> words = SwitchCaseWords(table, step[i]);
      CHECK_TRUE(!words.empty());
      CHECK_TRUE(previewPaths(words) == std::vector<std::string>{next[i]});
      CHECK_TRUE(std::find(words.begin(), words.end(),
                           "rbbz-settings/snapshot/display.preview_active/b:1") != words.end());
      CHECK_TRUE(std::find(words.begin(), words.end(), "settings_display_confirm_screen") != words.end() ||
                 std::find(words.begin(), words.end(), "settings_display_confirm_pause_screen") != words.end());
      // The staged-edit machine this replaces is gone.
      CHECK_TRUE(std::find(words.begin(), words.end(), "rbbz_settings_editing") == words.end());
      CHECK_TRUE(std::find(words.begin(), words.end(), "rbbz-settings/cancel/-/-") == words.end());
    }

    // The arrows must take opposite steps. A keyboard A can also send Confirm,
    // so inspect the generated action tables instead of inferring direction from that key.
    dtb::Node& mutable_root = const_cast<dtb::Node&>(root);
    dtb::Node* buttons = FindButtonTable(&mutable_root);
    CHECK_TRUE(buttons != nullptr);
    if (buttons != nullptr) {
      for (const auto& [action, targets] : {
               std::pair{"kAction_Left", previous},
               std::pair{"kAction_Right", next},
           }) {
        const dtb::Node* direction = nullptr;
        for (const dtb::Node& candidate : buttons->kids) {
          if (candidate.tag == dtb::kArray && candidate.kids.size() >= 2 &&
              candidate.kids[0].text == action) {
            direction = &candidate.kids[1];
            break;
          }
        }
        CHECK_TRUE(direction != nullptr);
        if (direction == nullptr) continue;
        CHECK_TRUE(direction->tag == dtb::kCommand && !direction->kids.empty() &&
                   direction->kids[0].text == "switch");
        for (size_t i = 0; i < 3; ++i) {
          const std::vector<std::string> words = SwitchCaseWords(*direction, step[i]);
          CHECK_TRUE(previewPaths(words) == std::vector<std::string>{targets[i]});
        }
      }
    }
  }
  CHECK_EQ(pages, 2);  // both contexts
}

void TestDisplayConfirmation() {
  BeginCase("Window Mode preview opens a guest Keep/Revert page in both contexts");
  const std::vector<std::string> expected = {"settings_display_revert", "settings_display_keep"};
  CHECK_TRUE(PanelRowSymbols("settings_display_confirm_panel") == expected);
  CHECK_TRUE(PanelRowSymbols("settings_display_confirm_pause_panel") == expected);
  int panels = 0;
  for (const dtb::Node& root : DefinitionRoots()) {
    if (root.kids.size() < 3 ||
        (root.kids[2].text != "settings_display_confirm_panel" &&
         root.kids[2].text != "settings_display_confirm_pause_panel")) continue;
    ++panels;
    const std::vector<std::string> words = Words(root);
    CHECK_TRUE(std::find(words.begin(), words.end(),
                         "rbbz-settings/invoke/display.keep/-") != words.end());
    CHECK_TRUE(std::find(words.begin(), words.end(),
                         "rbbz-settings/invoke/display.revert/-") != words.end());
    CHECK_TRUE(std::find(words.begin(), words.end(),
                         "rbbz-settings/snapshot/display.keep_ok/b:1") != words.end());
    // A host-side timeout can end the preview without a button press. The
    // guest page must observe that state and leave instead of staying stale.
    std::vector<const dtb::Node*> polls;
    CollectMembers(root, "poll", &polls);
    CHECK_EQ(polls.size(), 1u);
    if (!polls.empty()) {
      const auto poll_words = Words(*polls.front());
      CHECK_TRUE(std::find(poll_words.begin(), poll_words.end(),
                           "rbbz-settings/snapshot/display.preview_active/b:1") !=
                 poll_words.end());
    }
  }
  CHECK_EQ(panels, 2);
}

void TestRestartPromptOnlyOnLeave() {
  BeginCase("the restart prompt is the merged root's Cancel, not each commit");

  // Owner decision, 2026-10-13: changing a row commits it silently; the prompt is asked once, when
  // the player leaves Help & Options. So the root panels' Cancel asks `restart.pending`, every
  // other panel just leaves, and no row case mentions the per-commit `restart_required` any more.
  const std::vector<dtb::Node> roots = DefinitionRoots();
  int panels = 0;
  int root_cancels = 0;
  int other_cancels = 0;
  for (const dtb::Node& root : roots) {
    if (IsScalePanel(root)) continue;
    std::vector<const dtb::Node*> members;
    CollectMembers(root, "select_row", &members);
    if (members.empty()) continue;  // a screen, not a panel
    ++panels;
    const bool is_root = root.kids[2].text == kRootPanel || root.kids[2].text == "settings_pause_panel";
    dtb::Node& mutable_root = const_cast<dtb::Node&>(root);
    dtb::Node* buttons = FindButtonTable(&mutable_root);
    CHECK_TRUE(buttons != nullptr);
    if (buttons != nullptr) {
      const std::vector<std::string> cancel = SwitchCaseWords(*buttons, "kAction_Cancel");
      CHECK_TRUE(!cancel.empty());
      const bool asks =
          std::find(cancel.begin(), cancel.end(), "rbbz-settings/snapshot/restart.pending/b:1") !=
          cancel.end();
      CHECK_EQ(asks, is_root);
      CHECK_TRUE(std::find(cancel.begin(), cancel.end(), "shell_sfx") != cancel.end());
      (is_root ? root_cancels : other_cancels) += 1;
    }

    // Nothing anywhere in the panel still reads the per-commit flag.
    CHECK_FALSE(HasText(root, "commit.restart_required"));
    CHECK_FALSE(HasText(root, "rbbz-settings/cancel/-/-"));
  }
  // P9-11 retired the ten authored search-key pages (one root, the letters index, five character
  // groups, two number groups and More Keys) in both contexts: the store's Search row opens the
  // title's own keyboard now. 142 - 2 * 10.
  CHECK_EQ(panels, kExpectedListPages);
  CHECK_EQ(root_cancels, 2);
  CHECK_EQ(other_cancels, panels - root_cancels);
}

// A `{<receiver> set <member> <value>}` call, with the value node kept so a test can say what the
// assignment *is* rather than only that the member is mentioned somewhere.
struct SetCall {
  std::string receiver;
  std::string member;
  const dtb::Node* value = nullptr;
};

void CollectSetCalls(const dtb::Node& node, std::vector<SetCall>* out) {
  if (IsCall(node, "set") && node.kids.size() >= 4 && node.kids[0].tag == dtb::kSymbol &&
      node.kids[2].tag == dtb::kSymbol) {
    out->push_back(SetCall{node.kids[0].text, node.kids[2].text, &node.kids[3]});
  }
  for (const dtb::Node& kid : node.kids) {
    CollectSetCalls(kid, out);
  }
}

void TestRestartPromptLeavesTheSurface() {
  BeginCase("dismissing the restart confirmation completes the leave it interrupted");

  CHECK_TRUE(PanelRowSymbols("settings_restart_panel") ==
             std::vector<std::string>({"settings_ignore_restart", "settings_restart_now"}));
  CHECK_TRUE(PanelRowSymbols(PausePanel("settings_restart_panel")) ==
             PanelRowSymbols("settings_restart_panel"));
  for (const auto& [key, label] : Labels()) {
    if (key == "settings_ignore_restart") CHECK_TRUE(label == "Ignore and Continue");
  }

  // The reproduced defect (2026-10-14, `out/_swap/p3/repro3-close/`): the confirmation was entered
  // with the generic `EnterScreen`, whose `{<screen> set back_screen {ui current_screen}}` pointed
  // the confirmation back at the *merged root*. Its Close therefore landed on the root again, the
  // next Cancel asked `restart.pending` again, and Help & Options could not be left at all - the
  // owner's "navigation becomes stuck around a saving message". The prompt belongs to the act of
  // leaving, so the confirmation has to inherit the target the root was about to use.
  const std::vector<dtb::Node> roots = DefinitionRoots();
  int root_panels = 0;
  int inherited = 0;
  for (const dtb::Node& root : roots) {
    std::vector<const dtb::Node*> members;
    CollectMembers(root, "select_row", &members);
    if (members.empty()) continue;  // a screen, not a panel
    const std::string panel_name = root.kids[2].text;
    const bool is_root = panel_name == kRootPanel || panel_name == "settings_pause_panel";
    if (!is_root) continue;
    ++root_panels;

    // Whichever confirmation this context uses - the root panel's own scene twin decides the name.
    const bool pause = HasText(root, kPauseSceneName);
    const std::string confirm = pause ? PauseScreen("settings_restart_screen")
                                      : std::string("settings_restart_screen");
    const std::string root_screen = pause ? kRootPauseScreen : kRootScreen;

    std::vector<SetCall> sets;
    CollectSetCalls(root, &sets);
    bool found = false;
    for (const SetCall& call : sets) {
      if (call.receiver != confirm || call.member != "back_screen" || call.value == nullptr) continue;
      // The value has to be `{{ui current_screen} get back_screen}`, i.e. the *root's* own leave
      // target, not a symbol naming the root.
      const std::vector<std::string> words = Words(*call.value);
      const bool reads_current_screen =
          call.value->tag == dtb::kCommand && !call.value->kids.empty() &&
          call.value->kids[0].tag == dtb::kCommand && !call.value->kids[0].kids.empty() &&
          call.value->kids[0].kids[0].tag == dtb::kSymbol &&
          call.value->kids[0].kids[0].text == "ui" &&
          call.value->kids[0].kids.size() > 1 && call.value->kids[0].kids[1].tag == dtb::kSymbol &&
          call.value->kids[0].kids[1].text == "current_screen";
      CHECK_TRUE(reads_current_screen);
      CHECK_TRUE(std::find(words.begin(), words.end(), "back_screen") != words.end());
      found = true;
    }
    if (found) ++inherited;

    // And the defect's own signature is gone: nothing anywhere points a restart confirmation at the
    // merged root.
    for (const SetCall& call : sets) {
      if (call.receiver.rfind("settings_restart", 0) != 0 || call.member != "back_screen") continue;
      const std::vector<std::string> words = Words(*call.value);
      CHECK_FALSE(std::find(words.begin(), words.end(), root_screen) != words.end());
    }
  }
  CHECK_EQ(root_panels, 2);  // the main-menu root and its in-song twin
  CHECK_EQ(inherited, 2);
}

void TestManualRestartPrompt() {
  BeginCase("iOS settings keep the restart message with one Ignore and Continue action");
  MenuConfiguration configuration;
  configuration.manual_restart = true;
  ConfigureMenu(configuration);

  const auto labels = Labels();
  const std::map<std::string, std::string> locale(labels.begin(), labels.end());
  CHECK_TRUE(locale.at("settings_restart_message") ==
             "Settings saved. Restart the game to apply these changes.");
  CHECK_TRUE(locale.at("settings_ignore_restart") == "Ignore and Continue");
  CHECK_FALSE(locale.contains("settings_restart_now"));
  const auto paths = RequestPaths();
  CHECK_TRUE(std::find(paths.begin(), paths.end(), "rbbz-settings/snapshot/restart.pending/b:1") != paths.end());
  CHECK_TRUE(std::find(paths.begin(), paths.end(), "rbbz-settings/restart/-/-") == paths.end());

  int prompts = 0;
  for (auto& root : DefinitionRoots()) {
    CHECK_FALSE(HasText(root, "rbbz-settings/restart/-/-"));
    if (root.kids.size() < 3) continue;
    const auto& panel = root.kids[2].text;
    if (panel != "settings_restart_panel" && panel != PausePanel("settings_restart_panel")) continue;
    ++prompts;
    CHECK_TRUE(PanelRowSymbols(panel) == std::vector<std::string>({"settings_ignore_restart"}));
    CHECK_TRUE(HasText(root, "settings_restart_message"));
    std::vector<const dtb::Node*> rows;
    CollectRowTables(root, &rows);
    bool continues = false;
    for (const auto* table : rows) {
      const auto words = SwitchCaseWords(*table, "settings_ignore_restart");
      if (std::find(words.begin(), words.end(), "goto_screen") != words.end()) {
        CHECK_TRUE(std::find(words.begin(), words.end(), "back_screen") != words.end());
        continues = true;
      }
    }
    CHECK_TRUE(continues);
    const auto* buttons = FindButtonTable(&root);
    CHECK_TRUE(buttons != nullptr);
    if (buttons) {
      const auto back = SwitchCaseWords(*buttons, "kAction_Cancel");
      CHECK_TRUE(std::find(back.begin(), back.end(), "back_screen") != back.end());
    }
  }
  CHECK_EQ(prompts, 2);
  ConfigureMenu({});
}

void TestInvertedBoolRow() {
  BeginCase("an inverted boolean reads On for a false setting and writes the flip");

  // `Depth of Field: On` is the provider's `disable_dof == false` (owner decision, 2026-10-13).
  // The symbol pair keeps its usual meaning, so the *query* and the *write* are the flipped ones.
  const std::vector<dtb::Node> roots = DefinitionRoots();
  int pages = 0;
  for (const dtb::Node& root : roots) {
    if (root.tag != dtb::kCommand || root.kids.size() < 3 ||
        root.kids[2].text != "settings_graphics_panel" &&
            root.kids[2].text != "settings_graphics_pause_panel") {
      continue;
    }
    ++pages;
    std::vector<const dtb::Node*> menus;
    CollectMembers(root, "populate_menu", &menus);
    CHECK_EQ(menus.size(), 1u);
    if (!menus.empty()) {
      const std::vector<std::string> words = Words(*menus.front());
      const auto has = [&words](const char* text) {
        return std::find(words.begin(), words.end(), text) != words.end();
      };
      CHECK_TRUE(has("rbbz-settings/snapshot/gameplay.disable_dof/b:0"));
      CHECK_FALSE(has("rbbz-settings/snapshot/gameplay.disable_dof/b:1"));
    }
    std::vector<const dtb::Node*> members;
    CollectMembers(root, "select_row", &members);
    if (members.empty()) continue;
    std::vector<const dtb::Node*> tables;
    CollectRowTables(*members.front(), &tables);
    if (tables.empty()) continue;
    const std::vector<std::string> on = SwitchCaseWords(*tables.front(), "settings_dof_on");
    const std::vector<std::string> off = SwitchCaseWords(*tables.front(), "settings_dof_off");
    CHECK_TRUE(std::find(on.begin(), on.end(), "rbbz-settings/set/gameplay.disable_dof/b:1") !=
               on.end());
    CHECK_TRUE(std::find(off.begin(), off.end(), "rbbz-settings/set/gameplay.disable_dof/b:0") !=
               off.end());
  }
  CHECK_EQ(pages, 2);
}

// Adds the provider's row to a splash fixture: the case into the row switch, the symbol into the
// literal option array. Recursive, because the array command sits inside the `{do ...}` of `enter`.
void AddProviderRowToFixture(dtb::Node* node, bool* case_added, bool* row_added) {
  if (node->tag == dtb::kCommand && node->kids.size() >= 2 && node->kids[0].tag == dtb::kSymbol) {
    if (node->kids[0].text == "switch") {
      node->kids.push_back(Arr({Sym(kProviderMenuRow),
                                Cmd({Sym("ui"), Sym("goto_screen"), Sym("mod_settings_screen")})}));
      *case_added = true;
    } else if (node->kids[0].text == "array" && node->kids[1].tag == dtb::kArray) {
      node->kids[1].kids.push_back(Sym(kProviderMenuRow));
      *row_added = true;
    }
  }
  for (dtb::Node& kid : node->kids) {
    AddProviderRowToFixture(&kid, case_added, row_added);
  }
}

void TestHideMobileExit() {
  BeginCase("hiding Exit Game preserves menu editing, ordering and the settings route");
  auto nodes = SplashFixture();
  std::string why;
  CHECK_TRUE(HideMenuRows(&nodes, {"splash_exit", "splash_leaderboard"}, &why));
  CHECK_TRUE(OrderMainMenuRows(&nodes, &why));
  CHECK_TRUE(RerouteRow(&nodes, kMainMenuRow, MainMenuRouteBody(), &why));
  // A second edit still finds the option list after Exit Game is absent.
  CHECK_TRUE(HideMenuRows(&nodes, {"splash_achievements"}, &why));
  std::string error;
  CHECK_TRUE(Reparse(nodes, &error).size() == nodes.size());
  const auto paths = RequestPaths();
  CHECK_TRUE(std::find(paths.begin(), paths.end(),
      "rbbz-settings/set/controller.touch_lane_swipe/t:normal") != paths.end());
  CHECK_TRUE(std::find(paths.begin(), paths.end(),
      "rbbz-settings/set/controller.touch_lane_swipe/t:inverted") != paths.end());
  for (const auto* mode : {"tilt", "shake", "none"})
    CHECK_TRUE(std::find(paths.begin(), paths.end(),
        std::string("rbbz-settings/set/controller.touch_motion_deploy/t:") + mode) != paths.end());
}

void TestProviderRowRemoval() {
  BeginCase("the provider's own menu row is removed from its case table and option list");

  // The fixture's switch and option array, given the row a provider's splash record carries.
  std::vector<dtb::Node> nodes = SplashFixture();
  bool case_added = false;
  bool row_added = false;
  AddProviderRowToFixture(&nodes[0], &case_added, &row_added);
  CHECK_TRUE(case_added);
  CHECK_TRUE(row_added);

  std::string reason;
  CHECK_TRUE(RemoveRow(&nodes, kProviderMenuRow, &reason));
  CHECK_TRUE(reason.empty());
  CHECK_FALSE(HasText(nodes[0], kProviderMenuRow));
  // The rows that were not removed are untouched.
  CHECK_TRUE(HasText(nodes[0], "splash_options"));
  CHECK_TRUE(HasText(nodes[0], "splash_exit"));

  std::string error;
  CHECK_TRUE(Reparse(nodes, &error).size() == nodes.size());

  // A second removal refuses: there is nothing left to remove.
  CHECK_FALSE(RemoveRow(&nodes, kProviderMenuRow, &reason));
  CHECK_TRUE(!reason.empty());
  CHECK_FALSE(RemoveRow(&nodes, "no_such_row", &reason));
}

void TestLocaleFormatReplacement() {
  BeginCase("a guarded locale format update preserves unrelated entries");
  constexpr char key[] = "inline_help_fmt";
  constexpr char original[] = "<alt>%s</alt> %s";
  constexpr char replacement[] = "<alt1>%s</alt1> %s";
  std::vector<dtb::Node> nodes = {Arr({Sym(key), Str(original)}),
                                  Arr({Sym("other"), Str("Keep")})};
  std::string why;
  CHECK_TRUE(ReplaceLocaleEntry(&nodes, key, original, replacement, &why));
  CHECK_TRUE(why.empty());
  CHECK_TRUE(nodes[0].kids[1].text == replacement);
  CHECK_TRUE(nodes[1].kids[1].text == "Keep");

  CHECK_TRUE(ReplaceLocaleEntry(&nodes, key, original, replacement, &why));
  CHECK_TRUE(why.empty());
  CHECK_TRUE(ReplaceLocaleEntry(&nodes, "missing", original, replacement, &why));
  CHECK_TRUE(!why.empty());
  CHECK_EQ(nodes.size(), 2u);

  std::vector<dtb::Node> translated = {Arr({Sym(key), Str("%s - %s")})};
  CHECK_TRUE(ReplaceLocaleEntry(&translated, key, original, replacement, &why));
  CHECK_TRUE(!why.empty());
  CHECK_TRUE(translated[0].kids[1].text == "%s - %s");
}

// The save-error page has to say what failed. Boots measured on an installed copy (2026-10-14) put
// the "check that the settings folder is writable" text on a failure that was nothing of the kind,
// which sent the player looking in the wrong place - so the panel asks the channel which reason it
// was and swaps its message. The probes are pinned here because dropping one would silently restore
// the wrong text, and so are the locale entries the tokens resolve to.
void TestSaveErrorSaysWhy() {
  BeginCase("the save-error page asks why the save failed and says so");

  const std::vector<std::pair<std::string, std::string>> wanted = {
      {"provider", "settings_save_error_provider"},
      {"conflict", "settings_save_error_conflict"},
      {"other", "settings_save_error_other"}};

  std::vector<std::string> texts;
  bool found = false;
  for (const dtb::Node& root : DefinitionRoots()) {
    if (root.tag != dtb::kCommand || root.kids.size() < 3 || root.kids[0].text != "new" ||
        root.kids[2].tag != dtb::kSymbol || root.kids[2].text != "settings_save_error_panel") {
      continue;
    }
    found = true;
    CollectText(root, &texts);
  }
  CHECK_TRUE(found);

  auto has_text = [&texts](const std::string& needle) {
    return std::find(texts.begin(), texts.end(), needle) != texts.end();
  };
  // The default is the not-writable text; each other reason overrides it.
  CHECK_TRUE(has_text("settings_save_error_message"));
  for (const auto& [reason, message] : wanted) {
    CHECK_TRUE(has_text(message));
    CHECK_TRUE(has_text(std::string("rbbz-settings/snapshot/commit.failed/t:") + reason));
  }
  // Every message the panel can draw exists in the locale the surface adds, or the page would draw
  // a bare symbol instead of a sentence.
  for (const char* key : {"settings_save_error_message", "settings_save_error_provider",
                          "settings_save_error_conflict", "settings_save_error_other"}) {
    bool defined = false;
    for (const auto& label : Labels()) {
      if (label.first == key && !label.second.empty()) {
        defined = true;
      }
    }
    CHECK_TRUE(defined);
  }
}

void TestSettingsLocaleLabels() {
  BeginCase("settings reuse full locale names for rows, states and titles");
  MenuConfiguration configuration;
  configuration.download_content_row = true;
  for (const bool trial : {false, true}) {
    configuration.trial_mode = trial;
    ConfigureMenu(configuration);
    const auto labels = Labels();
    const auto label = [&](std::string_view key) {
      for (const auto& entry : labels) if (entry.first == key) return entry.second;
      return std::string();
    };
    CHECK_TRUE(label("settings_title_settings_rhythmverse_filter_panel") == "RHYTHMVERSE FILTERS");
    CHECK_TRUE(label("settings_title_settings_controller_layout_panel") == "CONTROLLER LAYOUT");
    CHECK_TRUE(label("settings_achievements") == "Achievements & Unlocks");
    CHECK_TRUE(label("settings_unlock_online") == "Unlock Online Achievements");
    CHECK_TRUE(label("settings_mm_rhythmverse_off") == "Main Menu Shortcut: Visible");
    CHECK_TRUE(label("settings_hud_progress_on") == "Song Progress Bar: Visible");
    CHECK_TRUE(label("settings_dlc_threads_4") == "DLC Loading Threads: 4");
    CHECK_TRUE(label(kDownloadContentRow) == kDownloadContentLabel);
    CHECK_TRUE(label(trial ? "settings_mm_download_content" : "settings_mm_download_content_off") ==
               (trial ? "Download Content: Unavailable" : "Download Content: Visible"));
    CHECK_TRUE(label(trial ? "settings_mm_upgrade_off" : "settings_mm_upgrade") ==
               (trial ? "Unlock Full Game: Visible" : "Unlock Full Game: Unavailable"));
  }
  ConfigureMenu({});
}

void TestLabels() {
  BeginCase("the surface's labels are complete, unique and printable");

  const std::vector<std::pair<std::string, std::string>> labels = Labels();
  CHECK_TRUE(labels.size() >= 70u);
  for (size_t i = 0; i < labels.size(); ++i) {
    CHECK_TRUE(!labels[i].first.empty());
    CHECK_TRUE(!labels[i].second.empty());
    // A locale key is a symbol the list can draw: no spaces, and none of the retired row's.
    CHECK_TRUE(labels[i].first.find(' ') == std::string::npos);
    CHECK_TRUE(labels[i].first != kRetiredRow);
    for (size_t j = i + 1; j < labels.size(); ++j) {
      CHECK_FALSE(labels[i].first == labels[j].first);
    }
  }

  std::vector<std::string> symbols;
  for (const dtb::Node& root : DefinitionRoots()) {
    CollectSymbols(root, &symbols);
  }

  // Ordinary rows on live pages are locale symbols supplied by the text channel.
  for (const auto& root : DefinitionRoots()) {
    if (root.kids.size() < 3 || root.kids[1].text != "UIPanel") continue;
    for (const auto& line : PanelBindingText(root.kids[2].text, rb_blitz::input::EffectiveInput{}))
      symbols.push_back(line);
  }

  // The spelling, measured in a capture: our own rows drew "GENERAL" and "GAMEPLAY" beside retail's
  // "Controls" and "Calibration", because a label of ours was typed in the main menu's capitals
  // while the retail rows beside it come from the options *page* locale strings. Every row label of
  // ours must therefore carry lowercase - with two deliberate exceptions: the Main Menu mirror, which
  // lists the menu's own rows and so mirrors the menu's own spelling ("PLAY", "EXIT GAME"), and the
  // acronyms, which are the game's own words for these things ("HUD", "FXAA").
  int checked = 0;
  for (const auto& label : labels) {
    // The page titles are the scene's own display text and are deliberately uppercase, like the
    // retail header they replace; the Main Menu mirror and the acronyms are the other exceptions.
    if (label.first.rfind("settings_mm_", 0) == 0 ||
        label.first.rfind("settings_title_", 0) == 0 || label.second == "HUD" ||
        label.second == "FXAA" || label.second == "Library") {
      continue;
    }
    ++checked;
    if (!HasLowercase(label.second)) {
      std::printf("         label in the menu's capitals: %s = %s\n", label.first.c_str(),
                  label.second.c_str());
    }
    CHECK_TRUE(HasLowercase(label.second));
  }
  CHECK_TRUE(checked > 60);

  // The boolean state suffix is the lowercase "On"/"Off" spelling (owner decision, 2026-10-13),
  // not the main menu's capitals - checked on the row the owner named as well as in general.
  for (const auto& label : labels) {
    CHECK_TRUE(label.second.rfind(": ON") == std::string::npos);
    CHECK_TRUE(label.second.rfind(": OFF") == std::string::npos);
    // Include the displayed value in the option-name budget.
    if (label.first.starts_with("settings_filtering_") ||
        label.first.starts_with("settings_wiggles_")) {
      CHECK_TRUE(label.second.size() <= 28u);
    }
  }
  bool dof_on = false;
  for (const auto& label : labels) {
    if (label.first == "settings_dof_on") {
      dof_on = true;
      CHECK_TRUE(label.second == "Depth of Field: On");
    }
    if (label.first == "settings_dof_off") {
      CHECK_TRUE(label.second == "Depth of Field: Off");
    }
  }
  CHECK_TRUE(dof_on);

  // No orphan label: everything the table produces is drawn by some row. The one exception is
  // `settings_title_audio`, which is written into retail's `av_options.dtb` (the Audio route) and
  // therefore never appears in our own definition tree.
  for (const auto& label : labels) {
    if (label.first == "settings_title_audio" || label.first == "settings_menu_music" || label.first == "settings_dlc_menu_songs" ||
        label.first == "settings_music_navigation" || label.first.starts_with("settings_background_")) {
      continue;
    }
    CHECK_TRUE(std::find(symbols.begin(), symbols.end(), label.first) != symbols.end());
  }

  // And no unlabelled row: every `settings_*` symbol that is not a panel or a screen name is a row
  // symbol, and a row symbol the locale has no text for draws as the bare symbol.
  const std::vector<std::string> panels = PanelNames();
  const std::vector<std::string> screens = ScreenNames();
  for (const std::string& symbol : symbols) {
    if (symbol.rfind("settings_", 0) != 0) {
      continue;
    }
    if (std::find(panels.begin(), panels.end(), symbol) != panels.end() ||
        std::find(screens.begin(), screens.end(), symbol) != screens.end()) {
      continue;
    }
    bool labelled = false;
    for (const auto& label : labels) {
      if (label.first == symbol) {
        labelled = true;
        break;
      }
    }
    if (!labelled) {
      std::printf("         row symbol with no label: %s\n", symbol.c_str());
    }
    CHECK_TRUE(labelled);
  }
}

// ------------------------------------------------------------------------------------------------
// The write modes a boot is pointed at
// ------------------------------------------------------------------------------------------------

bool WriteFile(const char* path, const std::vector<uint8_t>& bytes) {
  std::ofstream handle(path, std::ios::binary);
  if (!handle) {
    std::printf("cannot write %s\n", path);
    return false;
  }
  handle.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
  return true;
}

bool ReadFile(const char* path, std::vector<uint8_t>* bytes) {
  std::ifstream handle(path, std::ios::binary);
  if (!handle) {
    std::printf("cannot read %s\n", path);
    return false;
  }
  bytes->assign(std::istreambuf_iterator<char>(handle), std::istreambuf_iterator<char>());
  return true;
}

// The P1-c bisection's experiment fixtures (`BareRoots`, `ScreenShareRoots`, `OtherSceneRoots`,
// `ActionProbeRoots`, `BareFileRoots`, `RetailRowsRoots`, `ScreenRetailRoots`) are gone: P5
// answered the questions they were built to ask, and nothing in the merged surface serves them.
// The evidence they produced lives in docs/settings/architecture.md (part 1, the bridge) §12.

// TEMPORARY INSTRUMENT (P5b-r2 diagnosis, removed once the fault is located): a guest-side print.
// The bridge answers a `snapshot` read by logging one line per query, so a statement this harmless -
// `{if_else {file_exists rbbz-settings/snapshot/<marker>/b:1} 0 0}` - reaches the host's log without
// touching the UI, the store, or any variable of the guest's. Set `RBBZ_PAUSE_PROBE=1` to arm the
// emit with markers around each step of the in-song row body and of the in-song panel's `{enter}`.
dtb::Node ProbeMark(const char* marker) {
  const std::string path = std::string("rbbz-settings/snapshot/") + marker + "/b:1";
  return Cmd({Sym("if_else"), Cmd({Sym("file_exists"), Str(path.c_str())}), dtb::Node::Int(0),
              dtb::Node::Int(0)});
}

bool IsBlockNode(const dtb::Node& node) {
  return node.tag == dtb::kArray || node.tag == dtb::kCommand || node.tag == dtb::kProperty;
}

// TEMPORARY INSTRUMENT (P5b-r2, probe 6): a screen that differs from one of ours in exactly one
// dimension - the panel set, or which panel (and therefore scene) it hosts - so a single boot that
// enters both answers which dimension the `read of guest 0x00000024` lives in.
dtb::Node ProbeScreen(const char* name, const std::vector<const char*>& panels, const char* focus,
                      const char* back) {
  std::vector<dtb::Node> list = {Sym("panels")};
  for (const char* panel : panels) {
    list.push_back(Sym(panel));
  }
  return Cmd({Sym("new"), Sym("UIScreen"), Sym(name), Arr(std::move(list)),
              Arr({Sym("focus"), Sym(focus)}), Arr({Sym("back_screen"), Sym(back)})});
}

// `<panel>`'s `{enter ...}` array, wherever it sits in the tree - the block a screen entry runs.
dtb::Node* FindEnterBlock(dtb::Node* node, const char* panel) {
  if (node->tag == dtb::kCommand && node->kids.size() > 2 && node->kids[0].tag == dtb::kSymbol &&
      node->kids[0].text == "new" && node->kids[2].text == panel) {
    for (dtb::Node& kid : node->kids) {
      if (kid.tag == dtb::kArray && !kid.kids.empty() && kid.kids[0].tag == dtb::kSymbol &&
          kid.kids[0].text == "enter") {
        return &kid;
      }
    }
  }
  for (dtb::Node& kid : node->kids) {
    if (!IsBlockNode(kid)) continue;
    if (dtb::Node* hit = FindEnterBlock(&kid, panel)) return hit;
  }
  return nullptr;
}

// TEMPORARY INSTRUMENT (P5b-r2, `RBBZ_PAUSE_DEFS=1`): ride the surface's two contexts in the two
// retail records that belong to them - the main-menu pairs in the menu record, the in-song twins in
// the pause record - instead of appending all of them to the menu record. The probe exists because a
// screen's `{panels ...}` list looks like it resolves only the names its declaring record's context
// can see: from the menu record, `background_night_panel` / `shell_music_panel` / `menu_cache_panel`
// resolve and the in-song panels fault the guest with `read of guest 0x00000024`, while retail's own
// in-song screens - declared in their own in-song records - name those very panels and work.
bool SplitDefinitions() {
  const char* value = std::getenv("RBBZ_PAUSE_DEFS");
  return value != nullptr && std::strcmp(value, "1") == 0;
}

// `DefinitionRoots()` is the main-menu pairs first and the in-song twins after them, so the split is
// a half. Both halves are asserted by `TestEveryDestinationExists` and `TestInSongContext`.
std::vector<dtb::Node> MenuRootsOnly() {
  const std::vector<dtb::Node> roots = DefinitionRoots();
  return std::vector<dtb::Node>(roots.begin(), roots.begin() + roots.size() / 2);
}

std::vector<dtb::Node> InSongRootsOnly() {
  const std::vector<dtb::Node> roots = DefinitionRoots();
  return std::vector<dtb::Node>(roots.begin() + roots.size() / 2, roots.end());
}

void TestAudioRoute() {
  BeginCase("Audio navigation uses the scene's authored list position");
  const std::vector<dtb::Node> nodes = DefinitionRoots();
  const std::vector<std::string> body = CaseWords(nodes, "settings_audio");
  CHECK_TRUE(std::find(body.begin(), body.end(), "av_options_screen") != body.end());
  CHECK_TRUE(std::find(body.begin(), body.end(), "av_options_pause_screen") != body.end());
  CHECK_TRUE(std::find(body.begin(), body.end(), "back_screen") != body.end());
  CHECK_TRUE(std::find(body.begin(), body.end(), "get_local_pos") == body.end());
}

// Appends the definition's roots to a **retail** record. This is the measured delivery site
// (docs/settings/architecture.md (part 1, the bridge) §12.3): the same panel declarations open when
// they ride inside a retail record and crash the guest with `write of guest 0x00000200` when they
// live in a record of our own reached by `[include]`.
int EmitAppend(const char* in_path, const char* out_path) {
  std::vector<uint8_t> bytes;
  if (!ReadFile(in_path, &bytes)) return 1;
  std::vector<dtb::Node> nodes;
  dtb::RootHeader header;
  std::string error;
  if (!dtb::Parse(bytes.data(), bytes.size(), &nodes, &header, &error)) {
    std::printf("cannot parse %s: %s\n", in_path, error.c_str());
    return 1;
  }
  const size_t before = nodes.size();
  const std::vector<dtb::Node> appended = SplitDefinitions() ? MenuRootsOnly() : EarlyDefinitionRoots();
  for (const dtb::Node& root : appended) {
    nodes.push_back(root);
  }
  if (std::getenv("RBBZ_PAUSE_PROBE") != nullptr &&
      std::strcmp(std::getenv("RBBZ_PAUSE_PROBE"), "6") == 0) {
    // Variant A: our in-song root panel - so its scene is the in-song copy - hosted by the
    // **main-menu** panel set, which arm 2 measured to enter in song.
    nodes.push_back(ProbeScreen("probe_menuset_screen",
                                {"background_night_panel", "shell_music_panel", "menu_cache_panel",
                                 "settings_pause_panel"},
                                "settings_pause_panel", "game_screen"));
    // Variant B: our **main-menu** root panel - the scene that already works in song - hosted by the
    // in-song panel set.
    nodes.push_back(ProbeScreen("probe_samescene_screen",
                                {"game_panel", "pause_panel", "game_fade_out_panel",
                                 "background_night_panel", "settings_panel"},
                                "settings_panel", "game_screen"));
    std::printf("emit-append: PROBE6 armed (two variant screens appended)\n");
  }
  if (std::getenv("RBBZ_PAUSE_PROBE") != nullptr &&
      std::strcmp(std::getenv("RBBZ_PAUSE_PROBE"), "7") == 0) {
    // Probe 7, one panel at a time. `ui/gen/ui.dtb`'s own init loads `game_fade_out_panel`,
    // `pause_panel` and `background_night_panel` at boot - and **not** `game_panel`, which arrives
    // with `game.dtb` when a song starts. Each variant drops exactly one of them from the in-song
    // panel set, so one boot that survives names the panel our screen cannot host.
    nodes.push_back(ProbeScreen("probe_nogame_screen",
                                {"pause_panel", "game_fade_out_panel", "background_night_panel",
                                 "settings_pause_panel"},
                                "settings_pause_panel", "game_screen"));
    nodes.push_back(ProbeScreen("probe_nopause_screen",
                                {"game_panel", "game_fade_out_panel", "background_night_panel",
                                 "settings_pause_panel"},
                                "settings_pause_panel", "game_screen"));
    std::printf("emit-append: PROBE7 armed (two panel-set variants appended)\n");
  }
  if (std::getenv("RBBZ_PAUSE_PROBE") != nullptr) {
    // TEMPORARY INSTRUMENT (see `ProbeMark`): mark every step of the in-song panel's own `{enter}`
    // body, so a boot that dies on the way to it says whether the screen's construction reached our
    // panel at all, whether `{this populate_menu}` ran, and whether `{shell_sfx set_interceptor}`
    // did.
    dtb::Node* enter = nullptr;
    for (size_t i = before; i < nodes.size() && enter == nullptr; ++i) {
      enter = FindEnterBlock(&nodes[i], "settings_general_pause_panel");
    }
    if (enter == nullptr || enter->kids.size() != 3) {
      std::printf("emit-append: cannot instrument the in-song enter block\n");
      return 1;
    }
    std::vector<dtb::Node> marked = {ProbeMark("e1"), enter->kids[1], ProbeMark("e2"),
                                     enter->kids[2], ProbeMark("e3")};
    enter->kids = std::move(marked);
    std::printf("emit-append: PROBE armed (markers e1-e3 in the in-song enter block)\n");
  }
  const std::vector<uint8_t> file = dtb::Compile(nodes, header);
  if (!WriteFile(out_path, file)) return 1;
  std::printf("emit-append: %s -> %s (%zu -> %zu bytes, +%zu roots)\n", in_path, out_path,
              bytes.size(), file.size(), nodes.size() - before);
  return 0;
}

int EmitDef(const char* out_path) {
  const std::vector<dtb::Node> roots = DefinitionRoots();
  const std::vector<uint8_t> file = dtb::Compile(roots, dtb::RootHeader{0x52425A31, 1, 0});
  if (!WriteFile(out_path, file)) return 1;
  std::printf("emit-def: %s (%zu bytes, %zu roots)\n", out_path, file.size(), roots.size());
  return 0;
}

// `{<panel> load}` for every panel of the surface, into a retail ui/gen/ui.dtb - the way retail
// creates the panels it declares, before the first screen is shown.
int EmitUi(const char* in_path, const char* out_path) {
  std::vector<uint8_t> bytes;
  if (!ReadFile(in_path, &bytes)) return 1;
  std::vector<dtb::Node> nodes;
  dtb::RootHeader header;
  std::string error;
  if (!dtb::Parse(bytes.data(), bytes.size(), &nodes, &header, &error)) {
    std::printf("cannot parse %s: %s\n", in_path, error.c_str());
    return 1;
  }
  size_t added = 0;
  if (!AddDeferredScreens(&nodes, &error)) {
    std::printf("emit-ui: %s\n", error.c_str());
    return 1;
  }
  for (const std::string& panel : PanelNames()) {
    std::string why;
    if (AddPanelLoad(&nodes, panel, &why)) {
      ++added;
    } else {
      std::printf("emit-ui refused for %s: %s\n", panel.c_str(), why.c_str());
      return 1;
    }
  }
  const std::vector<uint8_t> file = dtb::Compile(nodes, header);
  if (!WriteFile(out_path, file)) return 1;
  std::printf("emit-ui: %s -> %s (%zu -> %zu bytes, %zu load(s))\n", in_path, out_path,
              bytes.size(), file.size(), added);
  return 0;
}

// The two re-points, on whichever retail record the caller passes: `emit-splash` for
// ui/splash/gen/splash.dtb, `emit-pause` for ui/pause/gen/pause.dtb.
int EmitReroute(const char* command, const char* in_path, const char* out_path) {
  std::vector<uint8_t> bytes;
  if (!ReadFile(in_path, &bytes)) return 1;
  std::vector<dtb::Node> nodes;
  dtb::RootHeader header;
  std::string error;
  if (!dtb::Parse(bytes.data(), bytes.size(), &nodes, &header, &error)) {
    std::printf("cannot parse %s: %s\n", in_path, error.c_str());
    return 1;
  }
  const bool pause = std::strcmp(command, "emit-pause") == 0;
  bool ok = false;
  const char* probe_env = std::getenv("RBBZ_PAUSE_PROBE");
  if (pause && SplitDefinitions()) {
    // The in-song twins ride in the record the in-song context loads (`RBBZ_PAUSE_DEFS=1`).
    const std::vector<dtb::Node> song = InSongRootsOnly();
    for (const dtb::Node& root : song) {
      nodes.push_back(root);
    }
    std::printf("emit-pause: appended %zu in-song root(s) to the pause record\n", song.size());
  }
  if (pause && probe_env != nullptr && std::strcmp(probe_env, "7") == 0) {
    // Probe 7: row 1 enters the variant that drops `game_panel`, row 5 the one that drops
    // `pause_panel`. The dispatch is the shipped merge, so only the destination differs.
    ok = RerouteRow(&nodes, kPauseMenuRow, PauseRouteBody(), &error) &&
         MergePauseListRows(&nodes, &error) &&
         AddPauseSwitchCase(&nodes, "settings_general",
                            {Cmd({Sym("ui"), Sym("goto_screen"), Sym("probe_nogame_screen")})},
                            &error) &&
         AddPauseSwitchCase(&nodes, "settings_interface",
                            {Cmd({Sym("ui"), Sym("goto_screen"), Sym("probe_nopause_screen")})},
                            &error);
    std::printf("emit-pause: PROBE7 armed (row 1 -> no game_panel, row 5 -> no pause_panel)\n");
  } else if (pause && probe_env != nullptr && std::strcmp(probe_env, "6") == 0) {
    // Probe 6, the twin laboratory. Retail's own row gesture is kept - the merge and the cases, which
    // is the same dispatch the shipped design uses - so only the destination differs. Row 1 of the
    // merged list enters **variant B** (`settings_panel`, the panel whose scene already works in
    // song, hosted by the in-song panel set) and row 5 enters **variant A** (our in-song panel
    // hosted by the main-menu panel set), the shape a laboratory boot already drew correctly.
    ok = RerouteRow(&nodes, kPauseMenuRow, PauseRouteBody(), &error) &&
         MergePauseListRows(&nodes, &error) &&
         AddPauseSwitchCase(&nodes, "settings_general",
                            {Cmd({Sym("ui"), Sym("goto_screen"), Sym("probe_samescene_screen")})},
                            &error) &&
         AddPauseSwitchCase(&nodes, "settings_interface",
                            {Cmd({Sym("ui"), Sym("goto_screen"), Sym("probe_menuset_screen")})},
                            &error);
    std::printf("emit-pause: PROBE6 armed (row 1 -> same-scene variant, row 5 -> menuset variant)\n");
  } else if (pause && probe_env != nullptr && std::strcmp(probe_env, "5") == 0) {
    // Arm 5, and the one P5b-r2 exists for: **re-point the pause menu's own Help & Options row at our
    // in-song root screen** - the design P5b tried first and abandoned, because every arm that jumped
    // faulted the guest with `read of guest 0x00000024`. That fault is now explained and fixed: the
    // in-song screens were missing `game_fade_out_panel` (see `PausePanels`), which is what a screen
    // entered with a plain `{ui goto_screen}` needs in song. With the panel there, this is one edit
    // instead of a list merge plus three switch cases, and it does not depend on the inline list's
    // dispatch at all.
    ok = RerouteRow(&nodes, kPauseMenuRow, InSongRowBody(kRootScreen), &error);
    std::printf("emit-pause: PROBE5 armed (the pause row jumps straight to our in-song root)\n");
  } else if (pause && probe_env != nullptr && std::strcmp(probe_env, "4") == 0) {
    // Arm 4, the decisive one: the case body's *shape* is held constant (a marker, a jump, a marker)
    // and only the destination changes. Row 1 jumps to a **retail** in-song page
    // (`controller_config_pause_screen` - the screen retail's own `pause_controls` row opens, so it is
    // known to work in song), row 5 jumps to one of ours. `q1` but not `q2` means the jump never
    // returned; both mean the case ran and the jump was taken; neither means the inline list is not
    // dispatching to this switch at all - which is a different problem from the destination's shape.
    std::vector<dtb::Node> retail_page = {ProbeMark("q1"),
                                          Cmd({Sym("ui"), Sym("goto_screen"),
                                               Sym("controller_config_pause_screen")}),
                                          ProbeMark("q2")};
    std::vector<dtb::Node> our_page = {ProbeMark("s1"),
                                       Cmd({Sym("ui"), Sym("goto_screen"),
                                            Sym("settings_interface_pause_screen")}),
                                       ProbeMark("s2")};
    ok = RerouteRow(&nodes, kPauseMenuRow, PauseRouteBody(), &error) &&
         MergePauseListRows(&nodes, &error) &&
         AddPauseSwitchCase(&nodes, "settings_general", retail_page, &error) &&
         AddPauseSwitchCase(&nodes, "settings_interface", our_page, &error);
    std::printf("emit-pause: PROBE4 armed (markers q1-q2 on a retail page, s1-s2 on ours)\n");
  } else if (pause && probe_env != nullptr) {
    // Arm 3. Arm 2 measured our **main-menu** screen to enter fine from the in-song pause case
    // (`p4b` logged with a plain `{ui goto_screen settings_general_screen}`), so the panel is
    // innocent in-song and the broken half is the `_pause_screen` twin's *definition* - or the
    // `set back_screen` statement that ran before the jump in arm 1. This arm jumps to the twin with
    // no statement before it: a logged `p4b` means the twin is enterable and the `set` was the fault,
    // a missing `p4b` means the twin's own `{panels ...}` / `{back_screen}` is.
    std::vector<dtb::Node> route = {ProbeMark("p4a"),
                                    Cmd({Sym("ui"), Sym("goto_screen"),
                                         Sym("settings_general_pause_screen")}),
                                    ProbeMark("p4b")};
    std::vector<dtb::Node> plain = {ProbeMark("p5a"),
                                    Cmd({Sym("ui"), Sym("goto_screen"), Sym("av_options_pause_screen")}),
                                    ProbeMark("p5b")};
    ok = RerouteRow(&nodes, kPauseMenuRow, PauseRouteBody(), &error) &&
         MergePauseListRows(&nodes, &error) &&
         AddPauseSwitchCase(&nodes, "settings_general", {ProbeMark("p1-reached")}, &error) &&
         AddPauseSwitchCase(&nodes, "settings_gameplay",
                            InSongRowBody("settings_gameplay_screen"), &error) &&
         AddPauseSwitchCase(&nodes, "settings_interface", plain, &error) &&
         RerouteRow(&nodes, "audio_video_options", route, &error);
    std::printf("emit-pause: PROBE3 armed (markers p1, p4a-b, p5a-b)\n");
  } else if (pause) {
    // The in-song merge (P5b-r2), in the order the record's own structure implies: the list's
    // contents, the cases our rows need, and the Audio/Video row re-pointed at the merged page's
    // in-song twin. `pause_options` itself is left as retail's own statement, which is why routing
    // it with `PauseRouteBody()` is a no-op rather than an edit.
    ok = RerouteRow(&nodes, kPauseMenuRow, PauseRouteBody(), &error) &&
         MergePauseListRows(&nodes, &error) &&
         AddPauseSwitchCase(&nodes, "settings_general",
                            InSongRowBody("settings_general_screen"), &error) &&
         AddPauseSwitchCase(&nodes, "settings_gameplay",
                            InSongRowBody("settings_gameplay_screen"), &error) &&
         AddPauseSwitchCase(&nodes, "settings_interface",
                            InSongRowBody("settings_interface_screen"), &error) &&
         RerouteRow(&nodes, "audio_video_options", InSongRowBody("settings_av_screen"), &error);
  } else {
    ok = RerouteRow(&nodes, kMainMenuRow, MainMenuRouteBody(), &error);
  }
  if (!ok) {
    std::printf("%s refused: %s\n", command, error.c_str());
    return 1;
  }
  const std::vector<uint8_t> file = dtb::Compile(nodes, header);
  if (!WriteFile(out_path, file)) return 1;
  std::printf("%s: %s -> %s (%zu -> %zu bytes)\n", command, in_path, out_path, bytes.size(),
              file.size());
  return 0;
}

// Appends every label to a locale file. A key the installed locale already carries is skipped, not
// refused, so the mode is safe to run twice.
int EmitLocale(const char* in_path, const char* out_path) {
  std::vector<uint8_t> bytes;
  if (!ReadFile(in_path, &bytes)) return 1;
  std::vector<dtb::Node> nodes;
  dtb::RootHeader header;
  std::string error;
  if (!dtb::Parse(bytes.data(), bytes.size(), &nodes, &header, &error)) {
    std::printf("cannot parse %s: %s\n", in_path, error.c_str());
    return 1;
  }
  size_t added = 0;
  for (const auto& label : Labels()) {
    std::string why;
    if (AddLocaleEntry(&nodes, label.first, label.second, &why)) {
      ++added;
    } else if (why != "the locale already has that key") {
      std::printf("locale add refused for %s: %s\n", label.first.c_str(), why.c_str());
      return 1;
    }
  }
  const std::vector<uint8_t> file = dtb::Compile(nodes, header);
  if (!WriteFile(out_path, file)) return 1;
  std::printf("emit-locale: %s -> %s (%zu -> %zu bytes, %zu added)\n", in_path, out_path,
              bytes.size(), file.size(), added);
  return 0;
}

// ------------------------------------------------------------------------------------------------
// Reading a definition back as text (P5b-r2 diagnosis, host side)
// ------------------------------------------------------------------------------------------------
// The two contexts' pages differ only in four statements (the panel set, the focus, the back target
// and the row bodies), so the question "what does our twin declare that the main-menu page does not"
// is answerable without a boot - if the definition can be read. `Node::Symbol` keeps the name it was
// given (only `Compile` hashes it), so the authored trees print as readable source.
void PrintNode(const dtb::Node& node, std::string* out) {
  switch (node.tag) {
    case dtb::kCommand:
    case dtb::kArray:
    case dtb::kProperty: {
      const char open = node.tag == dtb::kCommand ? '{' : (node.tag == dtb::kArray ? '(' : '[');
      const char close = node.tag == dtb::kCommand ? '}' : (node.tag == dtb::kArray ? ')' : ']');
      *out += open;
      for (size_t i = 0; i < node.kids.size(); ++i) {
        if (i != 0) *out += ' ';
        PrintNode(node.kids[i], out);
      }
      *out += close;
      return;
    }
    case dtb::kString:
      *out += '"';
      *out += node.text;
      *out += '"';
      return;
    case dtb::kVar:
      *out += '$';
      *out += node.text;
      return;
    case dtb::kInt:
      *out += std::to_string(node.scalar);
      return;
    default:
      *out += node.text.empty() ? ("#" + std::to_string(node.tag)) : node.text;
      return;
  }
}

// Every root whose name holds `needle`, printed one top-level member per line so two contexts can be
// diffed by eye. `{new UIPanel <name> ...}` / `{new UIScreen <name> ...}` - the name is the third
// child, which is why this reads positionally instead of searching for text.
int DumpDef(const char* needle) {
  size_t printed = 0;
  for (const dtb::Node& root : DefinitionRoots()) {
    if (root.tag != dtb::kCommand || root.kids.size() < 3 || root.kids[0].text != "new" ||
        root.kids[2].text.find(needle) == std::string::npos) {
      continue;
    }
    ++printed;
    std::string head;
    for (size_t i = 0; i < 3; ++i) {
      if (i != 0) head += ' ';
      PrintNode(root.kids[i], &head);
    }
    std::printf("%s\n", head.c_str());
    for (size_t i = 3; i < root.kids.size(); ++i) {
      std::string member;
      PrintNode(root.kids[i], &member);
      std::printf("  %s\n", member.c_str());
    }
    std::printf("\n");
  }
  std::printf("dump-def: %zu root(s) matching \"%s\"\n", printed, needle);
  return printed == 0 ? 1 : 0;
}

// The same reading, on a **retail** record: `Parse` decrypts the stream and hands back the nodes, so
// an installed record is as readable as an authored one. One line per root, optionally only the
// roots whose text holds `needle` - which is how "who declares this panel, and in which record" is
// answerable without a boot or a byte search (the compiled stream is encrypted, so names are not
// greppable in the file itself).
int DumpRecord(const char* in_path, const char* needle) {
  std::vector<uint8_t> bytes;
  if (!ReadFile(in_path, &bytes)) return 1;
  std::vector<dtb::Node> nodes;
  dtb::RootHeader header;
  std::string error;
  if (!dtb::Parse(bytes.data(), bytes.size(), &nodes, &header, &error)) {
    std::printf("cannot parse %s: %s\n", in_path, error.c_str());
    return 1;
  }
  size_t printed = 0;
  for (const dtb::Node& root : nodes) {
    std::string text;
    PrintNode(root, &text);
    if (needle != nullptr && text.find(needle) == std::string::npos) {
      continue;
    }
    ++printed;
    std::printf("%s\n", text.c_str());
  }
  std::printf("dump-record: %s (%zu root(s), %zu printed)\n", in_path, nodes.size(), printed);
  return 0;
}

// -------------------------------------------------------------------------------------------------
// The definition publishes selection symbols. Rows without authored captions resolve to empty.
void TestHelpTextLimits() {
  BeginCase("settings captions fit the text budget, including pending timing text");

  std::vector<std::string> symbols = HelpSymbols();
  for (const char* symbol : {
           "settings_hud_pb_next_selection", "settings_hud_hide_next_song",
           "settings_hud_progress_next_song", "settings_hud_timer_next_song",
           "settings_hud_streak_next_song", "settings_hud_input_next_song",
           "settings_camera_next_song", "settings_gems_next_song"}) {
    symbols.emplace_back(symbol);
    CHECK_TRUE(!HelpTextFor(symbol).empty());
  }
  CHECK_TRUE(symbols.size() > 60u);
  std::vector<std::string> seen;
  for (const std::string& symbol : symbols) {
    CHECK_TRUE(std::find(seen.begin(), seen.end(), symbol) == seen.end());
    seen.push_back(symbol);
    const std::string text = HelpTextFor(symbol);
    if (text.size() > kMaxHelpTextChars)
      std::printf("         caption too long: %s (%zu)\n", symbol.c_str(), text.size());
    CHECK_TRUE(text.size() <= kMaxHelpTextChars);
    CHECK_TRUE(!text.ends_with('.') && text.find('!') == std::string::npos);
    for (const unsigned char c : text) {
      CHECK_TRUE(c >= 0x20 && c < 0x7F);
    }
  }

  for (const char* symbol : {"settings_general", "calibration", "controls", "audio_video_options",
                             "tutorial", "credits", "settings_target", "settings_camera",
                             "settings_speed", "settings_hud_pb", "settings_mm_exit",
                             "settings_rhythmverse", "settings_restore_cancel",
                             "settings_restore_recommended_confirm", "settings_restore_vanilla_confirm",
                             "settings_layout_xbox", "settings_layout_playstation",
                             "settings_layout_nintendo", "settings_layout_choice_retail",
                             "settings_layout_empty_playstation", "no_such_row", ""}) {
    CHECK_TRUE(HelpTextFor(symbol).empty());
  }
  CHECK_TRUE(HelpTextFor("settings_layout_others") == "Handhelds and VR");
  CHECK_TRUE(HelpTextFor("settings_gameplay").find("HUD") != std::string::npos);
  CHECK_TRUE(HelpTextFor("settings_vsync").find("tearing") != std::string::npos);
}

// True when `text` is a caption event path, and the symbol it names ("-" for the hide).
bool IsHelpPath(const std::string& text, std::string* symbol) {
  constexpr char kPrefix[] = "rbbz-settings/help/";
  if (text.rfind(kPrefix, 0) != 0) {
    return false;
  }
  const std::string rest = text.substr(sizeof(kPrefix) - 1);
  const size_t slash = rest.find('/');
  if (symbol != nullptr) {
    *symbol = slash == std::string::npos ? std::string() : rest.substr(0, slash);
  }
  return true;
}

void TestHelpEventsInTheDefinition() {
  BeginCase("the definition publishes the selection on entry, every move and every scroll, and the hide "
            "on leave");

  const std::vector<dtb::Node> roots = DefinitionRoots();
  const auto help_symbols = HelpSymbols();
  int panels = 0;
  int enters = 0;
  int moves = 0;
  int scrolls = 0;
  int expected_scrolls = 0;
  int clears = 0;
  for (const dtb::Node& root : roots) {
    if (IsScalePanel(root)) continue;
    std::vector<const dtb::Node*> rows;
    CollectMembers(root, "select_row", &rows);
    if (rows.empty()) {
      continue;  // a screen, not a panel
    }
    ++panels;

    // The confirmation/error pages carry no caption at all (owner request, 2026-10-14): their
    // `enter` publishes the *hide* and their moves announce nothing, because their own message and
    // buttons are the only thing the player should be reading. Their names are the discriminator
    // here so the assertions below can tell the two kinds of page apart.
    const std::string panel_name =
        (root.kids.size() >= 3 && root.kids[2].tag == dtb::kSymbol) ? root.kids[2].text : "";
    const bool suppressed = SuppressesSettingsCaption(panel_name);
    if (!suppressed) ++expected_scrolls;

    // Enter: the first visible row's caption, emitted as an `enter` statement so a commit that
    // re-runs `populate_menu` cannot drag the overlay back to row 0 (the mirror has shown that
    // bug class is real). A page whose first row set depends on the provider gate writes both
    // gate worlds - the one that has a visible row, and (for a page that is entirely
    // provider-only) the empty one, which is the hide - so the test accepts 1 or 2 writes and
    // requires exactly one of them to name a row.
    std::vector<const dtb::Node*> enter_members;
    CollectMembers(root, "enter", &enter_members);
    CHECK_EQ(enter_members.size(), 1u);
    int written = 0;  // any caption event
    int named = 0;    // one that names a row rather than hiding the caption
    for (const dtb::Node* member : enter_members) {
      std::vector<std::string> texts;
      CollectText(*member, &texts);
      for (const std::string& text : texts) {
        std::string symbol;
        if (!IsHelpPath(text, &symbol)) {
          continue;
        }
        ++written;
        if (suppressed) {
          // A confirmation page enters with the hide and nothing else.
          CHECK_TRUE(symbol == "-");
        } else if (symbol == "-") {
          // The gate world with no visible row: an empty page has no first row to describe.
        } else {
          ++named;
          CHECK_TRUE(std::ranges::find(help_symbols, symbol) != help_symbols.end());
        }
      }
    }
    CHECK_TRUE(written >= 1 && written <= 2);
    // Exactly one *visible* row is described, so at least one write names a row - and a page whose
    // first visible row depends on the provider gate emits one name per gate world (two writes,
    // one `if_else`, two names). A suppressed page names none.
    if (suppressed) {
      CHECK_EQ(named, 0);
    } else {
      CHECK_TRUE(named >= 1);
    }
    if (written > 0) {
      ++enters;
    }

    // The scroll notification (measured 2026-10-19). The engine calls `SCROLL_MSG` when a
    // selection scrolls - including the native mouse hover, which calls `UIList::ScrollStart`
    // directly and never runs `move_up`/`move_down`. Retail's `powerup_select_panel` updates its
    // description from exactly this message and `selected_sym` (out/_swap/powerup_select.tree.txt),
    // so every selectable symbol must name its row's caption here too; a suppressed page carries
    // no member at all, which is what keeps a scroll from putting text over its own message.
    std::vector<const dtb::Node*> scroll_members;
    CollectMembers(root, "SCROLL_MSG", &scroll_members);
    if (suppressed) {
      CHECK_TRUE(scroll_members.empty());
    } else {
      CHECK_EQ(scroll_members.size(), 1u);
      std::vector<const dtb::Node*> scroll_tables;
      CollectRowTables(*scroll_members.front(), &scroll_tables);
      CHECK_EQ(scroll_tables.size(), 1u);
      std::vector<const dtb::Node*> row_tables;
      CollectRowTables(*rows.front(), &row_tables);
      CHECK_EQ(row_tables.size(), 1u);
      const auto case_symbols = [](const dtb::Node& table) {
        std::vector<std::string> out;
        for (size_t i = 2; i < table.kids.size(); ++i) {
          const dtb::Node& kase = table.kids[i];
          if (kase.tag == dtb::kArray && !kase.kids.empty() &&
              (kase.kids[0].tag == dtb::kSymbol || kase.kids[0].tag == dtb::kInt)) {
            out.push_back(kase.kids[0].tag == dtb::kInt ? std::to_string(kase.kids[0].scalar)
                                                        : kase.kids[0].text);
          }
        }
        return out;
      };
      const std::vector<std::string> scroll_cases = case_symbols(*scroll_tables.front());
      const std::vector<std::string> select_cases = case_symbols(*row_tables.front());
      CHECK_TRUE(!scroll_cases.empty());
      CHECK_EQ(scroll_cases.size(), select_cases.size());
      for (const std::string& symbol : select_cases) {
        CHECK_TRUE(std::find(scroll_cases.begin(), scroll_cases.end(), symbol) !=
                   scroll_cases.end());
      }
      for (const dtb::Node& kase : scroll_tables.front()->kids) {
        if (kase.tag != dtb::kArray || kase.kids.empty() || kase.kids[0].tag != dtb::kSymbol) {
          continue;
        }
        std::vector<std::string> texts;
        CollectText(kase, &texts);
        int writes = 0;
        for (const std::string& text : texts) {
          std::string symbol;
          if (!IsHelpPath(text, &symbol)) {
            continue;
          }
          ++writes;
          CHECK_TRUE(symbol != "-");
          CHECK_TRUE(std::ranges::find(help_symbols, symbol) != help_symbols.end());
        }
        CHECK_EQ(writes, 1);
      }
      ++scrolls;
    }

    // Move tables: every case that moves the selection also publishes the caption of the row it
    // moves to, in the same statement - so the overlay names the row the highlight just reached.
    for (const char* name : {"move_up", "move_down"}) {
      std::vector<const dtb::Node*> move_members;
      CollectMembers(root, name, &move_members);
      CHECK_EQ(move_members.size(), 1u);
      for (const dtb::Node* member : move_members) {
        std::vector<const dtb::Node*> tables;
        CollectRowTables(*member, &tables);
        for (const dtb::Node* table : tables) {
          for (size_t i = 2; i < table->kids.size(); ++i) {
            const dtb::Node& kase = table->kids[i];
            if (kase.tag != dtb::kArray) {
              continue;
            }
            std::vector<const dtb::Node*> placements;
            FindCalls(kase, "set_selected", &placements);
            if (placements.empty()) {
              continue;  // clamped at an end: the selection does not move, so nothing is said
            }
            ++moves;
            int writes = 0;
            std::vector<std::string> texts;
            CollectText(kase, &texts);
            for (const std::string& text : texts) {
              std::string symbol;
              if (!IsHelpPath(text, &symbol)) {
                continue;
              }
              ++writes;
              // A suppressed page announces nothing; an ordinary page names the row the
              // highlight just reached, so the overlay can never describe the wrong row.
              if (suppressed) {
                CHECK_TRUE(symbol == "-");
              } else {
                CHECK_TRUE(symbol != "-");
                CHECK_TRUE(std::ranges::find(help_symbols, symbol) != help_symbols.end());
              }
            }
            CHECK_EQ(writes, 1);
          }
        }
      }
    }

    // Ways out (Cancel, Close, a one-shot choice) publish the hide before they navigate.
    std::vector<std::string> texts;
    CollectText(root, &texts);
    for (const std::string& text : texts) {
      std::string symbol;
      if (IsHelpPath(text, &symbol) && symbol == "-") {
        ++clears;
      }
    }
  }
  CHECK_EQ(panels, kExpectedListPages);    // every list page, in both contexts
  CHECK_EQ(enters, panels);    // every page tells the overlay where the highlight starts
  CHECK_TRUE(moves > 100);     // the unclamped direction cases, across the surface
  CHECK_EQ(scrolls, expected_scrolls);
  CHECK_TRUE(clears >= panels);
}

void TestHelpTopicsResolve() {
  BeginCase("the retail pages and the in-song pause list resolve to captions");

  using help::CaptionFor;
  using help::IsGuestScreen;
  using help::KnowsScreen;
  using help::TextForSymbol;

  // The retail rows this table owns are short, distinct and grounded in the retail labels.
  for (const char* symbol : {"av_overscan", "av_active_track_volume", "av_sound_volume",
                             "av_bass_boost", "tutorialsong", "tutorialsong3"}) {
    const std::string text = TextForSymbol(symbol);
    CHECK_TRUE(!text.empty());
    if (text.size() > kMaxHelpTextChars) std::printf("         caption too long: %s (%zu)\n", std::string(symbol).c_str(), text.size());
    CHECK_TRUE(text.size() <= kMaxHelpTextChars);
    CHECK_TRUE(!text.ends_with('.') && text.find('!') == std::string::npos);
  }
  CHECK_TRUE(TextForSymbol("no_such_row").empty());

  // The in-song pause list is the merged root's own rows, five or six by the provider gate.
  const std::vector<std::string> six = PauseRootRows(true);
  const std::vector<std::string> five = PauseRootRows(false);
  CHECK_EQ(six.size(), 6u);
  CHECK_EQ(five.size(), 6u);
  for (size_t i = 0; i < six.size(); ++i) {
    CHECK_TRUE(CaptionFor({"game_screen", "options.lst", static_cast<int>(i), true}) ==
               HelpTextFor(six[i]));
  }
  for (size_t i = 0; i < five.size(); ++i) {
    CHECK_TRUE(CaptionFor({"game_screen", "options.lst", static_cast<int>(i), false}) ==
               HelpTextFor(five[i]));
  }
  CHECK_TRUE(CaptionFor({"game_screen", "options.lst", 6, false}).empty());  // five-row world
  CHECK_TRUE(CaptionFor({"game_screen", "pause.lst", 0, true}).empty());   // not a settings list
  CHECK_TRUE(CaptionFor({"game_screen", "", -1, true}).empty());           // nothing focused

  // Audio has four list rows and two sliders with their own focus.
  const char* av_rows[] = {"av_active_track_volume", "av_sound_volume", "av_bass_boost",
                           "settings_menu_music"};
  for (int i = 0; i < 4; ++i) {
    CHECK_TRUE(CaptionFor({"av_options_screen", "checkbox.lst", i, true}) ==
               TextForSymbol(av_rows[i]));
    CHECK_TRUE(CaptionFor({"av_options_pause_screen", "checkbox.lst", i, true}) ==
               TextForSymbol(av_rows[i]));
  }
  CHECK_TRUE(CaptionFor({"av_options_screen", "checkbox.lst", 4, false}).empty());
  CHECK_TRUE(CaptionFor({"av_options_screen", "track_sound_slider.sld", -1, false}) ==
             TextForSymbol("av_active_track_volume"));
  CHECK_TRUE(CaptionFor({"av_options_screen", "sound_effects_slider.sld", -1, false}) ==
             TextForSymbol("av_sound_volume"));

  // How to Play's two rows, and the two pages that are pickers rather than lists.
  CHECK_TRUE(CaptionFor({"tutorials_screen", "options.lst", 0, false}) ==
             TextForSymbol("tutorialsong"));
  CHECK_TRUE(CaptionFor({"tutorials_screen", "options.lst", 1, false}) ==
             TextForSymbol("tutorialsong3"));
  CHECK_TRUE(CaptionFor({"tutorials_screen", "options.lst", 2, false}).empty());
  // Calibration draws its own instructions and prompts.
  CHECK_TRUE(CaptionFor({"cal_welcome_screen", "", -1, false}).empty());
  CHECK_TRUE(HelpTextFor("calibration").empty());
  CHECK_TRUE(CaptionFor({"controller_config_screen", "", -1, false}).empty());
  CHECK_TRUE(CaptionFor({"controller_config_pause_screen", "", -1, false}).empty());
  CHECK_FALSE(KnowsScreen("controller_config_screen"));
  CHECK_FALSE(KnowsScreen("controller_config_pause_screen"));

  // Ownership: the observer manages only its own screens, and the guest's screens are off limits
  // to its clear (the guest's entry event has already published the destination's caption).
  CHECK_TRUE(KnowsScreen("game_screen"));
  CHECK_TRUE(KnowsScreen("av_options_screen"));
  CHECK_TRUE(KnowsScreen("tutorials_pause_screen"));
  CHECK_FALSE(KnowsScreen("cal_welcome_screen"));
  CHECK_FALSE(KnowsScreen(kRootScreen));
  CHECK_FALSE(KnowsScreen("splash_screen"));
  CHECK_TRUE(IsGuestScreen(kRootScreen));
  CHECK_TRUE(IsGuestScreen("settings_hud_pause_screen"));
  CHECK_TRUE(IsGuestScreen("settings_restart_screen"));
  CHECK_FALSE(IsGuestScreen("av_options_screen"));
  CHECK_FALSE(IsGuestScreen("splash_screen"));
  CHECK_FALSE(IsGuestScreen(""));
}

// The informational/confirmation pages: the restart prompt, the save-error report and the
// achievements confirmation, each with an in-song twin. They are the pages whose whole purpose is
// the message they draw, so they carry **no** caption at all (owner request, 2026-10-14) - and the
// count here is deliberate, because "a page stopped publishing captions by accident" is exactly
// what this pins.
void TestConfirmationPagesAreCaptionFree() {
  BeginCase("the restart/save-error/confirmation pages draw no caption in either context");

  int suppressed_seen = 0;
  int panels = 0;
  for (const dtb::Node& root : DefinitionRoots()) {
    if (root.tag != dtb::kCommand || root.kids.size() < 3 || root.kids[0].text != "new" ||
        root.kids[1].text != "UIPanel" || root.kids[2].tag != dtb::kSymbol) {
      continue;
    }
    const std::string name = root.kids[2].text;
    const bool suppressed = SuppressesSettingsCaption(name);

    // Every caption event on a suppressed page must be the *hide*: an `enter` that publishes the
    // first row, or a move that names a row, would put a description over the message.
    std::vector<std::string> texts;
    CollectText(root, &texts);
    int hides = 0;
    for (const std::string& text : texts) {
      std::string symbol;
      if (!IsHelpPath(text, &symbol)) {
        continue;
      }
      if (suppressed) {
        CHECK_TRUE(symbol == "-");
        ++hides;
      }
    }

    // The `enter` statement is where a page announces its first row: on a suppressed page it is
    // the hide, and on an ordinary page it names a row (the page's own caption coverage is the
    // sibling test's job).
    std::vector<const dtb::Node*> enter_members;
    CollectMembers(root, "enter", &enter_members);
    CHECK_EQ(enter_members.size(), 1u);
    if (enter_members.size() != 1u) {
      continue;
    }
    ++panels;
    std::vector<std::string> enter_texts;
    CollectText(*enter_members.front(), &enter_texts);
    int enter_named = 0;
    int enter_hides = 0;
    for (const std::string& text : enter_texts) {
      std::string symbol;
      if (!IsHelpPath(text, &symbol)) {
        continue;
      }
      if (symbol == "-") {
        ++enter_hides;
      } else {
        ++enter_named;
      }
    }
    if (suppressed) {
      ++suppressed_seen;
      CHECK_TRUE(enter_hides >= 1);
      CHECK_EQ(enter_named, 0);
      CHECK_TRUE(hides >= 1);
    } else if (IsScalePanel(root)) {
      CHECK_TRUE(HasText(*enter_members.front(), "populate_scale"));
      std::vector<const dtb::Node*> populations;
      CollectMembers(root, "populate_scale", &populations);
      CHECK_EQ(populations.size(), 1u);
      if (!populations.empty()) CHECK_TRUE(HasText(*populations.front(), "preview_scale"));
      std::vector<const dtb::Node*> previews;
      CollectMembers(root, "preview_scale", &previews);
      CHECK_EQ(previews.size(), 1u);
      if (!previews.empty()) {
        CHECK_TRUE(HasText(*previews.front(), "rbbz-settings/help/settings_interface_scale/-"));
        CHECK_TRUE(HasText(*previews.front(), "rbbz-settings/help/settings_gameplay_scale/-"));
      }
    } else {
      // No ordinary page may have slipped into the suppressed set by losing its caption: every
      // one of them describes a first visible row (one name, or one per provider-gate world).
      CHECK_TRUE(enter_named >= 1);
    }
  }

  CHECK_EQ(panels, kExpectedPages);         // the whole surface, in both contexts
  const auto names = PanelNames();
  CHECK_EQ(suppressed_seen, static_cast<int>(std::count_if(
      names.begin(), names.end(), SuppressesSettingsCaption)));
}

// Gameplay -> HUD: a master control and three groups by gameplay context.
void TestHudShapeAndVisibilityLabels() {
  BeginCase("HUD groups score goals, song progress, and player feedback under a master control");

  const std::vector<dtb::Node> roots = DefinitionRoots();
  const auto has_symbol = [&roots](const char* symbol) {
    for (const dtb::Node& root : roots) {
      if (HasSymbol(root, symbol)) {
        return true;
      }
    }
    return false;
  };
  CHECK_FALSE(has_symbol("settings_hud_elements_screen"));
  for (bool pause : {false, true}) {
    const auto panel = [&](const char* name) { return pause ? PausePanel(name) : std::string(name); };
    CHECK_TRUE(PanelRowSymbols(panel("settings_hud_panel")) ==
        std::vector<std::string>({"settings_hud_hide", "settings_hud_score",
                                  "settings_hud_song", "settings_hud_feedback"}));
    CHECK_TRUE(PanelRowSymbols(panel("settings_hud_score_panel")) ==
        std::vector<std::string>({"settings_hud_comparison", "settings_hud_gold", "settings_hud_pb"}));
    CHECK_TRUE(PanelRowSymbols(panel("settings_hud_song_panel")) ==
        std::vector<std::string>({"settings_hud_progress", "settings_hud_timer"}));
    CHECK_TRUE(PanelRowSymbols(panel("settings_hud_feedback_panel")) ==
        std::vector<std::string>({"settings_hud_streak", "settings_hud_input"}));
  }
  CHECK_TRUE(has_symbol("settings_hud_streak_on"));
  CHECK_TRUE(has_symbol("settings_hud_input_on"));
  CHECK_TRUE(has_symbol("settings_hud_hide_on"));
  CHECK_TRUE(has_symbol("settings_hud_gold_on"));
  CHECK_TRUE(has_symbol("settings_hud_progress_on"));
  CHECK_TRUE(has_symbol("settings_hud_timer_on"));
  CHECK_TRUE(has_symbol("settings_hud_pb_on"));

  const std::vector<std::pair<std::string, std::string>> labels = Labels();
  const auto label_for = [&labels](const std::string& key) {
    for (const auto& item : labels) {
      if (item.first == key) {
        return item.second;
      }
    }
    return std::string();
  };
  // The false state of `hide_hud` is the visible one; the other five are visibility variables that
  // are true when the element is shown.
  CHECK_TRUE(label_for("settings_hud_hide_on") == "All HUD Elements: Hidden");
  CHECK_TRUE(label_for("settings_hud_hide_off") == "All HUD Elements: Visible");
  CHECK_TRUE(label_for("settings_hud_gold_on") == "Gold Star Progress: Visible");
  CHECK_TRUE(label_for("settings_hud_gold_off") == "Gold Star Progress: Hidden");
  CHECK_TRUE(label_for("settings_hud_progress_on") == "Song Progress Bar: Visible");
  CHECK_TRUE(label_for("settings_hud_timer_on") == "Timer: Visible");
  CHECK_TRUE(label_for("settings_hud_pb_on") == "Personal Best: Visible");
  CHECK_TRUE(label_for("settings_hud_streak_on") == "Note Streak: Visible");
  CHECK_TRUE(label_for("settings_hud_input_on") == "Input Viewer: Visible");
  // The Interface page's offline row reads as the action the switch performs (owner rename,
  // 2026-10-23): `hide_offline_prompts` true is the skip, so it draws plain On/Off.
  CHECK_TRUE(label_for("settings_offline_on") == "Skip Offline Prompts: On");
  CHECK_TRUE(label_for("settings_offline_off") == "Skip Offline Prompts: Off");
}

void TestShowHeadersRow() {
  BeginCase("independent Messages / Recommendations rows fit and retain both context Back targets");
  CHECK_TRUE(PanelRowSymbols("settings_interface_panel") ==
      std::vector<std::string>({"settings_main_menu", "settings_pause_menu",
                                "settings_music_library_store", "settings_labels_menu", "settings_offline",
                                "settings_scrollbar_shortcuts"}));
  CHECK_TRUE(PageRows(PausePanel("settings_interface_panel")) == PageRows("settings_interface_panel"));
  const std::vector<std::string> pause_rows{
      "settings_pm_achievements", "settings_pm_quick_restart", "settings_pm_exit"};
  CHECK_TRUE(PanelRowSymbols("settings_pause_menu_panel") == pause_rows);
  CHECK_TRUE(PageRows(PausePanel("settings_pause_menu_panel")) == pause_rows);
  CHECK_TRUE(PanelRowSymbols("settings_prompts_labels_panel").empty());
  CHECK_TRUE(PanelRowSymbols("settings_music_library_store_panel") ==
             std::vector<std::string>({"settings_show_messages", "settings_show_recommendations",
                                       "settings_show_currency"}));
  int backs = 0;
  for (const auto& root : DefinitionRoots()) {
    ScreenFacts facts;
    if (!ReadScreenFacts(root, &facts)) continue;
    for (bool pause : {false, true}) {
      if (facts.name == (pause ? PauseScreen("settings_music_library_store_screen") :
                                std::string("settings_music_library_store_screen"))) {
        CHECK_TRUE(facts.back == (pause ? PauseScreen("settings_interface_screen") :
                                         std::string("settings_interface_screen")));
        ++backs;
      }
    }
  }
  CHECK_EQ(backs, 2);
  int states = 0;
  for (const auto& [key, label] : Labels()) {
    if (key == "settings_show_messages_on" || key == "settings_show_messages_off" ||
        key == "settings_show_recommendations_on" || key == "settings_show_recommendations_off") {
      const bool messages = key.find("recommendations") == std::string::npos;
      CHECK_TRUE(label == std::string(messages ? "Messages: " : "Recommendations: ") +
                            (key.ends_with("_on") ? "Visible" : "Hidden"));
      CHECK_TRUE(label.size() <= 28u);
      ++states;
    }
    CHECK_TRUE(key != "settings_show_headers_on" && key != "settings_show_headers_off");
  }
  CHECK_EQ(states, 4);
  CHECK_TRUE(std::string(HelpTextFor("settings_show_messages")).find("project status") != std::string::npos);
  CHECK_TRUE(HelpTextFor("settings_show_recommendations").ends_with(". Partially defunct"));
  CHECK_TRUE(HelpTextFor("settings_show_currency").ends_with(". Defunct"));
  const auto* currency = rb_blitz::settings::schema::FindRow(rb_blitz::settings::SettingId::kShowCurrency);
  CHECK_TRUE(currency && !currency->descriptor.compiled_default.boolean &&
             currency->storage.section == "interface" && currency->storage.key == "show_currency");
  for (auto id : {rb_blitz::settings::SettingId::kShowMessages,
                  rb_blitz::settings::SettingId::kShowRecommendations}) {
    const auto* row = rb_blitz::settings::schema::FindRow(id);
    CHECK_TRUE(row != nullptr);
    if (row) {
      CHECK_TRUE(row->descriptor.compiled_default.boolean ==
                 (id == rb_blitz::settings::SettingId::kShowMessages));
      CHECK_TRUE(row->storage.section == "interface");
      CHECK_TRUE(row->storage.key == (id == rb_blitz::settings::SettingId::kShowMessages ?
                                      "show_messages" : "show_recommendations"));
    }
  }
}

// General -> Interface -> Help & Options Labels (owner request, 2026-10-14; renamed 2026-10-19):
// a direct On/Off row, defaulting to On, with its two locale spellings. The *schema*, *store*,
// *cvar* and *live apply* halves are pinned by their own suites (`settings_hot_apply`,
// `settings_service`); this is the row half, which lives in this table.
std::vector<std::string> PageRows(const std::string& panel_name);

void TestFeatureTreeAndRestoreProfiles() {
  BeginCase("feature groups have one home and confirmed restore actions in both contexts");
  ConfigureMenu({});
  const auto roots = DefinitionRoots();
  for (const bool pause : {false, true}) {
    const auto panel = [&](const char* name) { return pause ? PausePanel(name) : std::string(name); };
    const auto screen = [&](const char* name) { return pause ? PauseScreen(name) : std::string(name); };
    CHECK_TRUE(PanelRowSymbols(panel("settings_general_panel")) == std::vector<std::string>({
        "settings_launch", "settings_achievements", "settings_gameplay", "settings_interface", "settings_rhythmverse_menu", "settings_restore_defaults"}));
    CHECK_TRUE(PanelRowSymbols(panel("settings_achievements_panel")) == std::vector<std::string>({
        "settings_unlock_all", "settings_unlock_online", "settings_hide_achievements",
        "settings_achievement_size"}));
    CHECK_TRUE(PanelRowSymbols(panel("settings_dlc_panel")).empty());
    CHECK_TRUE(PanelRowSymbols(panel("settings_av_panel")) == std::vector<std::string>({"settings_audio", "settings_video_menu"}));
    CHECK_TRUE(PanelRowSymbols(panel("settings_video_panel")) == std::vector<std::string>({"settings_display_menu", "settings_graphics_menu"}));
    CHECK_TRUE(PanelRowSymbols(panel("settings_restore_defaults_panel")) == std::vector<std::string>({"settings_restore_recommended", "settings_restore_vanilla"}));
    for (const std::string profile : {"recommended", "vanilla"}) {
      const auto base = "settings_restore_" + profile;
      CHECK_TRUE(PanelRowSymbols(panel((base + "_panel").c_str())) == std::vector<std::string>({"settings_restore_cancel", base + "_confirm"}));
      bool found = false;
      for (const auto& root : roots) {
        ScreenFacts facts;
        if (ReadScreenFacts(root, &facts) && facts.name == screen((base + "_screen").c_str())) {
          CHECK_TRUE(facts.back == screen("settings_restore_defaults_screen"));
          found = true;
        }
      }
      CHECK_TRUE(found);
      const auto apply = CaseWords(roots, base + "_confirm");
      const auto action = std::find(apply.begin(), apply.end(), "rbbz-settings/invoke/settings.restore_" + profile + "/-");
      const auto commit = std::find(apply.begin(), apply.end(), "rbbz-settings/commit/-/-");
      CHECK_TRUE(action != apply.end() && commit != apply.end() && action < commit);
      // Native save defaults are explicitly outside these profiles' scope.
      CHECK_TRUE(std::find(apply.begin(), apply.end(), "console_data") == apply.end());
      CHECK_TRUE(std::find(apply.begin(), apply.end(), "save_data") == apply.end());
    }
  }
  const auto cancel = CaseWords(roots, "settings_restore_cancel");
  CHECK_TRUE(std::none_of(cancel.begin(), cancel.end(), [](const auto& word) {
    return word.starts_with("rbbz-settings/invoke/") || word == "rbbz-settings/commit/-/-";
  }));
}

void TestUnlockPowerupsSurface() {
  BeginCase("Unlock Powerups is a native setting in both eligible settings menus");
  MenuConfiguration config;
  config.offline_powerups_eligible = true;
  ConfigureMenu(config);
  const auto roots = DefinitionRoots();
  for (const auto& panel : {std::string("settings_achievements_panel"),
                            PausePanel("settings_achievements_panel")}) {
    const auto rows = PanelRowSymbols(panel);
    const auto setting = std::find(rows.begin(), rows.end(), "settings_unlock_powerups");
    CHECK_TRUE(setting != rows.end() && setting != rows.begin());
    if (setting != rows.end() && setting != rows.begin())
      CHECK_TRUE(*std::prev(setting) == "settings_hide_achievements");
    CHECK_TRUE(rows.size() <= 6u);
    bool generated = false;
    for (const auto& root : roots) {
      if (root.tag != dtb::kCommand || root.kids.size() < 3 || root.kids[2].text != panel)
        continue;
      CHECK_TRUE(HasText(root, "settings_unlock_powerups_on"));
      CHECK_TRUE(HasText(root, "settings_unlock_powerups_off"));
      CHECK_TRUE(HasText(root, "rbbz-settings/set/general.unlock_powerups/b:1"));
      CHECK_TRUE(HasText(root, "rbbz-settings/set/general.unlock_powerups/b:0"));
      for (const std::string_view size : {"small", "normal", "big"}) {
        CHECK_TRUE(HasText(root, "settings_achievement_size_" + std::string(size)));
        CHECK_TRUE(HasText(root, "rbbz-settings/set/general.achievement_size/t:" + std::string(size)));
      }
      generated = true;
    }
    CHECK_TRUE(generated);
  }
  const auto labels = Labels();
  for (const auto* value : {"On", "Off"}) {
    const std::string label = std::string("Unlock Powerups: ") + value;
    const std::string token = std::string("settings_unlock_powerups_") +
                              (std::string_view(value) == "On" ? "on" : "off");
    CHECK_TRUE(std::find(labels.begin(), labels.end(), std::pair{token, label}) != labels.end());
    CHECK_TRUE(label.size() <= 28);
  }
  const auto caption = HelpTextFor("settings_unlock_powerups");
  CHECK_TRUE(caption.find("free") != std::string::npos);
  CHECK_TRUE(caption.find("offline") != std::string::npos);
  CHECK_TRUE(caption.find("restart") == std::string::npos);
  CHECK_TRUE(caption.size() <= kMaxHelpTextChars);
  CHECK_TRUE(std::all_of(caption.begin(), caption.end(), [](unsigned char c) {
    return c >= 0x20 && c < 0x7F;
  }));

  BeginCase("ineligible settings menus omit Unlock Powerups and retain the provider rows");
  ConfigureMenu({});
  for (const auto& panel : {std::string("settings_achievements_panel"),
                            PausePanel("settings_achievements_panel")}) {
    CHECK_TRUE(PanelRowSymbols(panel) == std::vector<std::string>({
        "settings_unlock_all", "settings_unlock_online", "settings_hide_achievements",
        "settings_achievement_size"}));
  }
  const auto ineligible = DefinitionRoots();
  for (const auto& root : ineligible) {
    CHECK_FALSE(HasText(root, "settings_unlock_powerups_on"));
    CHECK_FALSE(HasText(root, "settings_unlock_powerups_off"));
  }
}

void TestLaunchSurface() {
  BeginCase("Startup includes a language selector in both contexts");
  ConfigureMenu({});
  const auto roots = DefinitionRoots();
  for (bool pause : {false, true}) {
    const auto panel = [&](const char* name) { return pause ? PausePanel(name) : std::string(name); };
    const auto screen = [&](const char* name) { return pause ? PauseScreen(name) : std::string(name); };
    const auto general = PageRows(panel("settings_general_panel"));
    CHECK_TRUE(std::find(general.begin(), general.end(), "settings_launch") != general.end());
    CHECK_TRUE(std::find(general.begin(), general.end(), "settings_target") == general.end());
    CHECK_TRUE(std::find(general.begin(), general.end(), "settings_load_guard") == general.end());
    CHECK_TRUE(PanelRowSymbols(panel("settings_launch_panel")) ==
               std::vector<std::string>({"settings_target", "settings_language", "settings_startup",
                                         "settings_dlc_threads", "settings_load_guard"}));
    for (const auto& root : roots) {
      ScreenFacts facts;
      if (!ReadScreenFacts(root, &facts)) continue;
      if (facts.name == screen("settings_launch_screen"))
        CHECK_TRUE(facts.back == screen("settings_general_screen"));
      if (facts.name == screen("settings_target_screen"))
        CHECK_TRUE(facts.back == screen("settings_launch_screen"));
    }
  }
  const auto labels = Labels();
  for (const char* choice : {"Off", "On"}) {
    CHECK_TRUE(std::any_of(labels.begin(), labels.end(), [&](const auto& entry) {
      return entry.second == std::string("Fast Boot: ") + choice;
    }));
  }
  CHECK_TRUE(std::any_of(labels.begin(), labels.end(), [](const auto& entry) {
    return entry.second == "Game Version";
  }));
  CHECK_TRUE(HelpTextFor("settings_startup").find("button press") != std::string::npos);
  const auto active = rb_blitz::localization::ActiveLocale();
  for (const auto locale : rb_blitz::localization::kLocales) {
    rb_blitz::localization::SetActiveLocale(locale);
    const auto localized = Labels(locale);
    const auto label = [&](std::string_view key) {
      const auto entry = std::find_if(localized.begin(), localized.end(),
          [key](const auto& item) { return item.first == key; });
      return entry == localized.end() ? std::string{} : entry->second;
    };
    CHECK_TRUE(label("settings_mm_achievements_off").ends_with(
        rb_blitz::localization::Text(locale, "recomp.settings.state.visible")));
    CHECK_TRUE(label("settings_mm_achievements_on").ends_with(
        rb_blitz::localization::Text(locale, "recomp.settings.state.hidden")));
    CHECK_TRUE(label("settings_pm_quick_restart_on").ends_with(
        rb_blitz::localization::Text(locale, "recomp.settings.state.on")));
    CHECK_TRUE(label("settings_rhythmverse_off").starts_with("RhythmVerse"));
    int choices = 0;
    for (const auto& [symbol, label] : localized) {
      if (!symbol.starts_with("settings_language_")) continue;
      ++choices;
      CHECK_TRUE(!label.empty());
      CHECK_TRUE(label.size() <= 28);
    }
    CHECK_EQ(choices, 7);
    const auto caption = HelpTextFor("settings_language");
    CHECK_TRUE(!caption.empty());
    CHECK_TRUE(caption.size() <= kMaxHelpTextChars);
    CHECK_TRUE(caption.find('\n') == std::string::npos);
    CHECK_TRUE(rb_blitz::localization::LocaleForLanguageId(
                   rb_blitz::localization::LanguageId(locale)) == locale);
  }
  rb_blitz::localization::SetActiveLocale(active);
  CHECK_EQ(rb_blitz::localization::LanguageId("auto"), 0u);
  CHECK_TRUE(rb_blitz::localization::NormalizeLocale("mex") == "esl");
  CHECK_TRUE(rb_blitz::localization::LocaleForLanguageId(2) == "eng");
  CHECK_TRUE(rb_blitz::localization::LocaleForHostTag("pt-BR") == "ptb");
  CHECK_TRUE(rb_blitz::localization::LocaleForHostTag("ja-JP").empty());
}

void TestLoadGuardSurface() {
  BeginCase("load guard is a native selector in both Launch settings contexts");
  for (const auto& panel : {std::string("settings_launch_panel"), PausePanel("settings_launch_panel")}) {
    const auto rows = PageRows(panel);
    CHECK_EQ(std::count_if(rows.begin(), rows.end(), [](const auto& row) {
      return row == "settings_load_guard" || row.starts_with("settings_load_guard_");
    }), 3);
  }
  for (const auto* choice : {"Off", "30s", "60s"}) {
    bool label = false;
    for (const auto& entry : Labels()) if (entry.second == std::string("Song Load Timeout: ") + choice) label = true;
    CHECK_TRUE(label);
  }
}

void TestMusicNavigationSurface() {
  BeginCase("music navigation: live bindings, Add/Replace/Reset pages and both back targets");
  ConfigureMenu({});
  CHECK_EQ(PanelRowSymbols("settings_interface_panel").size(), 6u);
  CHECK_EQ(PanelRowSymbols("settings_interface_mapping_panel").size(), 6u);
  const std::vector<std::string> actions{"settings_bind_music_next", "settings_bind_music_previous", "settings_bind_music_pause"};
  CHECK_TRUE(PanelRowSymbols("settings_interface_music_play_panel") == actions);
  CHECK_TRUE(PageRows(PausePanel("settings_interface_music_play_panel")) == actions);
  const auto roots = DefinitionRoots();
  for (const auto& action : actions) {
    const auto rows = PanelRowSymbols(action + "_panel");
    CHECK_TRUE(rows == std::vector<std::string>({action + "_add", action + "_replace",
                                                action + "_reset"}));
    CHECK_TRUE(PageRows(PausePanel(action + "_panel")) == rows);
  }
  rb_blitz::input::EffectiveInput input;
  const auto text = PanelBindingText("settings_interface_music_play_panel", input);
  CHECK_EQ(text.size(), 3u);
  CHECK_TRUE(text[0] == "Next Track: RB, Media Next");
  CHECK_TRUE(text[1] == "Previous Track: LB, Media Prev");
  CHECK_TRUE(text[2] == "Play/Pause: Start, Media Play");
  const auto request_paths = RequestPaths();
  for (const auto& path : request_paths) CHECK_FALSE(path.starts_with("rbbz-play/"));
  int labels = 0;
  for (const auto& [key, label] : Labels()) {
    if (key == "settings_music_navigation_on") {
      CHECK_TRUE(label == "Menu Music Navigation: On");
      CHECK_TRUE(label.size() <= 28u);
      ++labels;
    }
    if (key == "settings_title_settings_interface_music_play_panel")
      CHECK_TRUE(label == "BACKGROUND MUSIC PLAY");
  }
  CHECK_EQ(labels, 1);
  int screens = 0;
  for (const auto& root : roots) {
    ScreenFacts facts;
    if (!ReadScreenFacts(root, &facts)) continue;
    for (bool pause : {false, true}) {
      if (facts.name == (pause ? PauseScreen("settings_interface_music_play_screen") :
                                std::string("settings_interface_music_play_screen"))) {
        CHECK_TRUE(facts.back == (pause ? PauseScreen("settings_interface_mapping_screen") :
                                         std::string("settings_interface_mapping_screen")));
        ++screens;
      }
    }
  }
  CHECK_EQ(screens, 2);
  MenuConfiguration disabled;
  disabled.background_music_navigation = false;
  ConfigureMenu(disabled);
  // Off must keep the identical tree, including the command page in both contexts.
  CHECK_EQ(PanelNames().size(), kExpectedPages);
  CHECK_EQ(PanelRowSymbols("settings_interface_mapping_panel").size(), 6u);
  CHECK_EQ(PanelRowSymbols("settings_interface_panel").size(), 6u);
  CHECK_TRUE(PanelRowSymbols("settings_interface_music_play_panel") == actions);
  CHECK_TRUE(PageRows(PausePanel("settings_interface_music_play_panel")) == actions);
  const auto before = dtb::Compile(roots);
  const auto after = dtb::Compile(DefinitionRoots());
  CHECK_EQ(after.size(), before.size());
  if (after.size() == before.size()) CHECK_MEM_EQ(after.data(), before.data(), before.size());
  TestEveryDestinationExists();  // off retains valid destinations in both contexts
  ConfigureMenu({});
}

void TestSettingsLabelsRow() {
  BeginCase("Prompts & Labels carries the Setting Descriptions row, with On/Off labels");

  const std::vector<dtb::Node> roots = DefinitionRoots();
  const auto has = [&roots](const char* symbol) {
    for (const dtb::Node& root : roots) {
      if (HasSymbol(root, symbol)) {
        return true;
      }
    }
    return false;
  };
  CHECK_TRUE(has("settings_labels_on"));
  CHECK_TRUE(has("settings_labels_off"));
  // It is a boolean row, not a submenu: the two spellings above are the whole row.
  CHECK_TRUE(has("settings_labels_screen"));
  CHECK_TRUE(PanelRowSymbols("settings_labels_panel") ==
      std::vector<std::string>({"settings_labels", "settings_label_size"}));
  CHECK_TRUE(PanelRowSymbols("settings_labels_pause_panel") ==
             PanelRowSymbols("settings_labels_panel"));

  const std::vector<std::pair<std::string, std::string>> labels = Labels();
  const auto label_for = [&labels](const std::string& key) {
    for (const auto& item : labels) {
      if (item.first == key) {
        return item.second;
      }
    }
    return std::string();
  };
  CHECK_TRUE(label_for("settings_labels_on") == "Captions: Visible");
  CHECK_TRUE(label_for("settings_labels_off") == "Captions: Hidden");

  // The caption the row itself shows explains what the switch does; it must exist like every other
  // row's.
  CHECK_TRUE(!HelpTextFor("settings_labels").empty());

  // The row rides the ordinary boolean request paths (one query, two writes), so the boot's own
  // store applies it exactly like `Cache DLC Library`.
  const std::vector<std::string> paths = RequestPaths();
  const auto has_path = [&paths](const char* path) {
    return std::find(paths.begin(), paths.end(), path) != paths.end();
  };
  CHECK_TRUE(has_path("rbbz-settings/snapshot/interface.settings_labels/b:1"));
  CHECK_TRUE(has_path("rbbz-settings/set/interface.settings_labels/b:1"));
  CHECK_TRUE(has_path("rbbz-settings/set/interface.settings_labels/b:0"));
  for (const char* token : {"normal", "big", "biggest"}) {
    CHECK_TRUE(has_path((std::string("rbbz-settings/set/interface.settings_label_size/t:") + token).c_str()));
  }
  // Size changes stay inside the strip, even at small sizes, high DPI and
  // unusual aspect ratios. The font sizes must remain distinct on normal windows.
  for (const auto [width, height] : {std::pair{640.0f, 360.0f}, {960.0f, 540.0f},
       {1280.0f, 720.0f}, {1920.0f, 1080.0f}, {3840.0f, 2160.0f},
       {1024.0f, 768.0f}, {2560.0f, 1080.0f}, {360.0f, 640.0f}, {240.0f, 135.0f}}) {
    float previous = 0;
    for (const auto* token : {"normal", "big", "biggest"}) {
      const auto layout = rb_blitz::ui::help::LayoutCaption(width, height, token);
      CHECK_TRUE(layout.top >= height * 0.765f);
      CHECK_TRUE(layout.bottom <= height * 0.865f);
      CHECK_TRUE(layout.width <= width);
      CHECK_TRUE(layout.font_size <= layout.TextHeight() + 0.001f);
      CHECK_TRUE(layout.LineCapacity() * layout.font_size <= layout.TextHeight() + 0.001f);
      if (height >= 360) CHECK_TRUE(layout.font_size > previous);
      previous = layout.font_size;
    }
  }
  const auto fits = [](const std::string& text) { return text.size() <= 20; };
  const auto shortened = rb_blitz::ui::help::FitCaption(
      "A long description that cannot fit in this test area.", fits);
  CHECK_TRUE(fits(shortened));
  CHECK_TRUE(shortened.ends_with("..."));
  CHECK_TRUE(shortened == "A long...");
  CHECK_TRUE(rb_blitz::ui::help::FitCaption("Short text.", fits) == "Short text.");
  CHECK_TRUE(rb_blitz::ui::help::FitCaption("Too small.", [](const auto&) { return false; }).empty());
  using rb_blitz::ui::help::CaptionScroll;
  using rb_blitz::ui::help::LayoutCaption;
  const auto portrait = LayoutCaption(280, 608, "biggest");
  CHECK_TRUE(portrait.TextWidth() > LayoutCaption(280, 608, "biggest", false).TextWidth());
  CHECK_TRUE(portrait.LineCapacity() >= 2);
  const auto fit = portrait.LineCapacity();
  CaptionScroll scroll;
  CHECK_EQ(scroll.Offset(portrait, fit, 1, 1), 0);
  CHECK_EQ(scroll.Offset(portrait, fit, 1, 10), 0);

  BeginCase("overflowing captions pause on whole lines and return to their first line");
  const auto offset = [&](double elapsed) { return scroll.Offset(portrait, fit + 3, 1, 20 + elapsed); };
  CHECK_EQ(offset(0), 0);
  CHECK_EQ(offset(2.59), 0);
  CHECK_TRUE(offset(2.75) > 0 && offset(2.75) < 1);
  CHECK_EQ(offset(3.1), 1);
  CHECK_EQ(offset(4.4), 1);
  CHECK_EQ(offset(5.1), 2);
  CHECK_EQ(offset(7.2), 3);
  CHECK_EQ(offset(9.8), 3);
  CHECK_TRUE(offset(10.2) > 0 && offset(10.2) < 3);
  CHECK_EQ(offset(10.6), 0);

  BeginCase("caption scrolling restarts when the caption, layout, or visibility changes");
  CHECK_EQ(offset(14), 1);
  CHECK_EQ(scroll.Offset(portrait, fit + 3, 2, 34), 0);
  CHECK_EQ(scroll.Offset(portrait, fit + 3, 2, 38), 1);
  const auto resized = LayoutCaption(320, 608, "biggest");
  CHECK_EQ(scroll.Offset(resized, fit + 3, 2, 38), 0);
  CHECK_EQ(scroll.Offset(resized, fit + 3, 2, 42), 1);
  scroll.Reset();
  CHECK_EQ(scroll.Offset(resized, fit + 3, 2, 42), 0);
}

void TestAchievementActionWording() {
  BeginCase("the achievement settings row names the grant and its confirmation button says Unlock");

  const std::vector<std::pair<std::string, std::string>> labels = Labels();
  const auto label_for = [&labels](const std::string& key) {
    for (const auto& item : labels) {
      if (item.first == key) {
        return item.second;
      }
    }
    return std::string();
  };
  CHECK_TRUE(label_for("settings_unlock_online") == "Unlock Online Achievements");
  CHECK_TRUE(label_for("settings_earn_achievements") == "Unlock");
  CHECK_TRUE(label_for("settings_hide_achievements_on") == "Achievement Alerts: Hidden");
  CHECK_TRUE(label_for("settings_hide_achievements_off") == "Achievement Alerts: Visible");
  CHECK_TRUE(HelpTextFor("settings_hide_achievements").find("notification") !=
             std::string::npos);

  // The row's own caption still says what the grant does, and no surface spells the old wording.
  CHECK_TRUE(!HelpTextFor("settings_unlock_online").empty());
  for (const auto& item : labels) {
    CHECK_TRUE(item.second.find("Unlock Online Only") == std::string::npos);
  }
}

void TestAchievementGrantAfterConfirmation() {
  BeginCase("the main and pause confirmations can each repeat the four native grants immediately");
  constexpr char kConfirmPanel[] = "settings_achievements_confirm_panel";
  const std::string pause_confirm_panel = PausePanel(kConfirmPanel);
  const std::vector<std::string> confirmation_rows = {"settings_close", "settings_earn_achievements"};
  CHECK_TRUE(PanelRowSymbols(kConfirmPanel) == confirmation_rows);
  CHECK_TRUE(PanelRowSymbols(pause_confirm_panel) == confirmation_rows);

  int confirm_panels = 0;
  for (const auto& root : DefinitionRoots()) {
    std::vector<const dtb::Node*> grants;
    FindCalls(root, "earn_accomplishment", &grants);
    if (root.kids.size() < 3 ||
        (root.kids[2].text != kConfirmPanel && root.kids[2].text != pause_confirm_panel)) {
      CHECK_TRUE(grants.empty());
      continue;
    }
    ++confirm_panels;
    CHECK_EQ(grants.size(), 1u);
    std::vector<const dtb::Node*> actions;
    CollectMembers(root, "settings_earn_achievements", &actions);
    std::erase_if(actions, [](const dtb::Node* member) {
      return !HasText(*member, "earn_accomplishment");
    });
    CHECK_EQ(actions.size(), 1u);
    if (actions.size() != 1 || grants.size() != 1) continue;
    const auto& action = *actions.front();
    CHECK_EQ(action.kids.size(), 3u);
    if (action.kids.size() != 3) continue;
    const auto& loop = action.kids[1];
    CHECK_TRUE(loop.tag == dtb::kCommand && loop.kids.size() == 4);
    if (loop.kids.size() != 4) continue;
    CHECK_TRUE(loop.kids[0].text == "foreach");
    CHECK_TRUE(loop.kids[1].tag == dtb::kVar && loop.kids[1].text == "acc");
    CHECK_TRUE(loop.kids[2].tag == dtb::kArray && Words(loop.kids[2]) ==
        std::vector<std::string>({"acc_high_cred", "acc_higher_cred", "acc_total_coins_spent",
                                  "acc_create_challenge"}));
    CHECK_TRUE(&loop.kids[3] == grants.front());
    CHECK_TRUE(loop.kids[3].kids.size() == 3 && loop.kids[3].kids[0].text == "acc_mgr" &&
               loop.kids[3].kids[2].tag == dtb::kVar && loop.kids[3].kids[2].text == "acc");
    CHECK_TRUE(HasText(action.kids[2], "back_screen"));
  }
  CHECK_EQ(confirm_panels, 2);
}

void TestMobileVideoModeRows() {
  BeginCase("mobile Video and its pause twin offer FPS Limit and Overlay in Display");
  MenuConfiguration mobile;
  mobile.mobile_video_modes = true;
  mobile.hidden = {"graphics.interface_render_scale", "graphics.gameplay_render_scale",
                   "graphics.display", "guest.overscan"};
  ConfigureMenu(std::move(mobile));
  for (const bool pause : {false, true}) {
    const auto panel = [&](const char* name) { return pause ? PausePanel(name) : std::string(name); };
    CHECK_TRUE(PanelRowSymbols(panel("settings_video_panel")) == std::vector<std::string>({
        "settings_video_mode", "settings_display_menu", "settings_graphics_menu"}));
    CHECK_TRUE(PanelRowSymbols(panel("settings_display_panel")) == std::vector<std::string>({
        "settings_fps_limit", "settings_performance_overlay"}));
    const auto graphics = PanelRowSymbols(panel("settings_graphics_panel"));
    CHECK_TRUE(std::find(graphics.begin(), graphics.end(), "settings_framerate_menu") == graphics.end());
    CHECK_TRUE(PanelRowSymbols(panel("settings_framerate_panel")).empty());
    CHECK_TRUE(PanelRowSymbols(panel("settings_scale_panel")).empty());
    CHECK_FALSE(UsesRenderScaleWheel(panel("settings_display_panel")));
  }

  const auto paths = RequestPaths();
  const auto definitions = DefinitionRoots();
  const auto screens = ScreenNames();
  for (const auto& orientation : {std::string("settings_orientation_screen"),
                                  PauseScreen("settings_orientation_screen")})
    CHECK_TRUE(std::find(screens.begin(), screens.end(), orientation) == screens.end());
  CHECK_TRUE(std::none_of(paths.begin(), paths.end(), [](const std::string& path) {
    return path.find("_orientation") != std::string::npos;
  }));
  CHECK_TRUE(HelpTextFor("settings_display_menu") == "Set display options");
  for (const auto& [current, next] : {
           std::pair{"quality", "performance"}, std::pair{"performance", "performance_plus"},
           std::pair{"performance_plus", "quality"}}) {
    const auto path = std::string("rbbz-settings/set/graphics.mobile_render_scale_mode/t:") + next;
    CHECK_TRUE(std::find(paths.begin(), paths.end(), path) != paths.end());
    const auto action = CaseWords(definitions, std::string("settings_video_mode_") + current);
    const auto write = std::find(action.begin(), action.end(), path);
    const auto commit = std::find(write, action.end(), "rbbz-settings/commit/-/-");
    CHECK_TRUE(write != action.end() && commit != action.end());
    const auto caption = std::string("settings_video_mode_") + current;
    const auto help = "rbbz-settings/help/" + caption + "/-";
    CHECK_TRUE(std::find(paths.begin(), paths.end(), help) != paths.end());
    CHECK_TRUE(std::find(commit, action.end(), help) != action.end());
    const auto description = HelpTextFor(caption);
    const std::map<std::string_view, std::string_view> expected{
        {"quality", "30 FPS"}, {"performance", "60 FPS"}, {"performance_plus", "720p"}};
    CHECK_TRUE(description.find(expected.at(current)) != std::string::npos);
    CHECK_TRUE(description.size() <= kMaxHelpTextChars);
  }
  for (const char* position : {"off", "top_right", "top_left", "bottom_right", "bottom_left"}) {
    const auto path = std::string("rbbz-settings/set/graphics.fps_counter/t:") + position;
    CHECK_TRUE(std::find(paths.begin(), paths.end(), path) != paths.end());
  }
  for (const char* limit : {"30", "60", "120", "uncapped"}) {
    const auto path = std::string("rbbz-settings/set/graphics.fps_limit/t:") + limit;
    CHECK_TRUE(std::find(paths.begin(), paths.end(), path) != paths.end());
  }
  CHECK_TRUE(std::none_of(paths.begin(), paths.end(), [](const auto& path) {
    return path == "rbbz-settings/set/graphics.mobile_render_scale_mode/t:manual" ||
           path.starts_with("rbbz-settings/set/graphics.vsync/");
  }));
  for (const auto& [key, label] : Labels("eng")) {
    if (key.starts_with("settings_video_mode_") || key.starts_with("settings_fps_limit_") ||
        key.starts_with("settings_performance_overlay_"))
      CHECK_TRUE(label.size() <= 28);
    if (key == "settings_fps_limit_60") CHECK_TRUE(label == "FPS Limit: 60 FPS");
    if (key == "settings_performance_overlay_top_right") CHECK_TRUE(label == "Overlay: Top Right");
    if (key == "settings_performance_overlay_top_left") CHECK_TRUE(label == "Overlay: Top Left");
    if (key == "settings_performance_overlay_bottom_right") CHECK_TRUE(label == "Overlay: Bottom Right");
    if (key == "settings_performance_overlay_bottom_left") CHECK_TRUE(label == "Overlay: Bottom Left");
  }
  const auto mode_caption = HelpTextFor("settings_video_mode");
  CHECK_TRUE(!mode_caption.empty() && mode_caption.size() <= 96);
  CHECK_TRUE(mode_caption.find("Reopen") == std::string::npos &&
             mode_caption.find("restart") == std::string::npos);
  CHECK_TRUE(HelpTextFor("settings_fps_limit") == "Set the FPS cap in any mode");
  CHECK_TRUE(HelpTextFor("settings_performance_overlay").size() <= 96);
  ConfigureMenu({});
}

void TestDesktopDynamicResolutionRows() {
  BeginCase("desktop Display places Dynamic Resolution after Resolution and shares the Overlay route");
  MenuConfiguration desktop;
  desktop.desktop_dynamic_resolution = true;
  desktop.hidden = {"graphics.interface_render_scale", "graphics.gameplay_render_scale"};
  ConfigureMenu(desktop);
  for (const bool pause : {false, true}) {
    const auto panel = [&](const char* name) { return pause ? PausePanel(name) : std::string(name); };
    const auto display = PanelRowSymbols(panel("settings_display_panel"));
    CHECK_TRUE(display.size() <= 6);
    CHECK_TRUE(display.size() >= 2 && display[0] == "settings_resolution_menu" &&
               display[1] == "settings_dynamic_resolution");
    CHECK_TRUE(std::find(display.begin(), display.end(), "settings_performance_overlay") != display.end());
    const auto framerate = PanelRowSymbols(panel("settings_framerate_panel"));
    CHECK_TRUE(std::find(framerate.begin(), framerate.end(), "settings_performance_overlay") == framerate.end());
    CHECK_TRUE(std::find(framerate.begin(), framerate.end(), "settings_fps_counter") == framerate.end());
  }
  const auto definitions = DefinitionRoots();
  for (const auto& [current, next] : {
           std::pair{"off", "quality"}, std::pair{"quality", "performance"},
           std::pair{"performance", "performance_plus"}, std::pair{"performance_plus", "off"}}) {
    const auto action = CaseWords(definitions, std::string("settings_dynamic_resolution_") + current);
    CHECK_TRUE(std::find(action.begin(), action.end(),
        "rbbz-settings/snapshot/render_scale.desktop_available/b:1") != action.end());
    const auto path = std::string("rbbz-settings/set/graphics.mobile_render_scale_mode/t:") + next;
    CHECK_TRUE(std::find(action.begin(), action.end(), path) != action.end());
  }
  for (const auto& [key, label] : Labels("eng"))
    if (key.starts_with("settings_dynamic_resolution_")) CHECK_TRUE(label.size() <= 28);
  CHECK_TRUE(HelpTextFor("settings_dynamic_resolution").size() <= 96);
  ConfigureMenu({});
}

void TestResolutionProfileRows() {
  namespace settings = rb_blitz::settings;
  BeginCase("the manual orientation submenu and its writes are retired");
  ConfigureMenu({});
  CHECK_TRUE(PanelRowSymbols("settings_orientation_panel").empty());
  CHECK_TRUE(PanelRowSymbols("settings_orientation_pause_panel").empty());
  const auto orientation_paths = RequestPaths();
  CHECK_TRUE(std::none_of(orientation_paths.begin(), orientation_paths.end(), [](const auto& path) {
    return path.find("graphics.interface_orientation") != std::string::npos ||
           path.find("graphics.gameplay_orientation") != std::string::npos;
  }));
  BeginCase("Force 16:9 is an optional desktop resolution preference with a live path");
  CHECK_EQ(static_cast<uint16_t>(settings::SettingId::kForce16By9), 33);
  CHECK_TRUE(settings::SettingIdToken(settings::SettingId::kForce16By9) == "force_16_by_9");
  const auto* force = settings::schema::FindRow(settings::SettingId::kForce16By9);
  CHECK_TRUE(force != nullptr);
  if (force) {
    CHECK_TRUE(force->descriptor.value_kind == settings::ValueKind::kBool);
    CHECK_FALSE(force->descriptor.compiled_default.boolean);
    CHECK_TRUE(force->descriptor.strategy == settings::ApplicationStrategy::kHot);
    CHECK_TRUE(force->group == "resolution_profiles");
  }
  for (const auto platform : {settings::schema::HostPlatform::kWindows,
                              settings::schema::HostPlatform::kLinux,
                              settings::schema::HostPlatform::kMacOS,
                              settings::schema::HostPlatform::kIOS,
                              settings::schema::HostPlatform::kAndroid}) {
    const auto descriptors = settings::schema::BuildDescriptors(
        {}, settings::schema::SettingsForRelease(platform, "test"));
    const auto descriptor = std::find_if(descriptors.begin(), descriptors.end(), [](const auto& d) {
      return d.id == settings::SettingId::kForce16By9;
    });
    CHECK_TRUE(descriptor != descriptors.end());
    if (descriptor == descriptors.end()) continue;
    CHECK_FALSE(descriptor->compiled_default.boolean);
    CHECK_EQ(descriptor->availability == settings::Availability::kHidden,
             settings::schema::IsMobile(platform));
  }
  BeginCase("desktop Resolution and mobile Render Scale have independent context controls");
  for (const bool mobile : {false, true}) {
    MenuConfiguration configuration;
    if (mobile) configuration.hidden.insert("graphics.force_16_by_9");
    else {
      configuration.hidden.insert("graphics.mobile_render_scale_mode");
      configuration.desktop_resolution_choices[0] =
          {{"native", "2560x1080"}, {"2133x900", "2133x900"}, {"1707x720", "1707x720"}};
      configuration.desktop_resolution_choices[1] =
          {{"native", "1920x1080"}, {"1600x900", "1600x900"}, {"1280x720", "1280x720"}};
    }
    for (const auto* scope : {"interface", "gameplay"}) {
      configuration.hidden.insert(std::string("graphics.") + scope +
                                  (mobile ? "_resolution" : "_render_scale"));
      configuration.choices[std::string("graphics.") + scope + "_resolution"] =
          {{"native", "2560x1080"}, {"2133x900", "2133x900"}, {"1707x720", "1707x720"}};
      configuration.choices[std::string("graphics.") + scope + "_render_scale"] =
          {{"720", "0.275 (720p)"}, {"931", "0.355 (931p)"}, {"1143", "0.436 (1143p)"},
           {"1354", "0.516 (1354p)"}, {"1565", "0.597 (1565p)"}, {"1777", "0.678 (1777p)"},
           {"1988", "0.758 (1988p)"}, {"2199", "0.839 (2199p)"}, {"2411", "0.92 (2411p)"},
           {"10", "1.0 (2622p)"}};
    }
    ConfigureMenu(configuration);
    const auto rows = PanelRowSymbols("settings_display_panel");
    CHECK_TRUE(rows.front() == (mobile ? "settings_scale_menu" : "settings_resolution_menu"));
    CHECK_TRUE(std::find(rows.begin(), rows.end(), "settings_aspect_ratio") == rows.end());
    CHECK_TRUE(std::find(rows.begin(), rows.end(), "settings_render_scale") == rows.end());
    CHECK_TRUE(PanelRowSymbols("settings_resolution_panel") == (mobile
        ? std::vector<std::string>{}
        : std::vector<std::string>{"settings_interface_resolution", "settings_gameplay_resolution",
                                   "settings_interface_resolution_16_by_9", "settings_gameplay_resolution_16_by_9",
                                   "settings_force_16_by_9"}));
    const auto paths = RequestPaths();
    for (const auto* value : {"0", "1"}) {
      const auto path = std::string("rbbz-settings/set/graphics.force_16_by_9/b:") + value;
      CHECK_EQ(std::find(paths.begin(), paths.end(), path) != paths.end(), !mobile);
    }
    for (const auto* scope : {"interface", "gameplay"}) {
      const auto setting = std::string("graphics.") + scope + (mobile ? "_render_scale/i:" : "_resolution/t:");
      const auto path = std::string("rbbz-settings/set/") + setting + (mobile ? "720" : "1707x720");
      CHECK_TRUE(std::find(paths.begin(), paths.end(), path) != paths.end());
      if (!mobile) CHECK_TRUE(std::find(paths.begin(), paths.end(),
          std::string("rbbz-settings/set/") + setting + "1280x720") != paths.end());
    }
    if (!mobile) {
      for (const auto& root : DefinitionRoots()) {
        if (root.kids.size() < 3 || (root.kids[2].text != "settings_resolution_panel" &&
                                    root.kids[2].text != "settings_resolution_pause_panel")) continue;
        std::vector<const Node*> populations, moves;
        CollectMembers(root, "populate_menu", &populations);
        CHECK_EQ(populations.size(), 1u);
        if (populations.size() == 1 && populations.front()->kids.size() == 2) {
          const auto& statements = populations.front()->kids[1].kids;
          CHECK_TRUE(statements.size() > 3);
          if (statements.size() > 3) {
            CHECK_EQ(statements[2].tag, dtb::kArray);
            CHECK_TRUE(HasVariable(statements[2], "resolution_basis"));
            CHECK_TRUE(HasText(statements[2], kForcedResolutionProfileQuery));
          }
        }
        CollectMembers(root, "move_down", &moves);
        CHECK_EQ(moves.size(), 1u);
        if (moves.size() == 1) {
          std::vector<const Node*> tables;
          CollectRowTables(*moves.front(), &tables);
          CHECK_EQ(tables.size(), 2u);
          if (tables.size() == 2) {
            for (size_t i = 0; i < tables.size(); ++i) {
              const bool forced = i == 0;
              CHECK_EQ(HasSymbol(*tables[i], "settings_interface_resolution_16_by_9_1280x720"), forced);
              CHECK_EQ(HasSymbol(*tables[i], "settings_interface_resolution_1707x720"), !forced);
              CHECK_TRUE(HasText(*tables[i], "rbbz-settings/help/settings_force_16_by_9/-"));
            }
          }
        }
      }
    }
    if (mobile) {
      CHECK_TRUE(PanelRowSymbols("settings_scale_panel") ==
          (std::vector<std::string>{"settings_scale_mode", "settings_interface_scale",
                                    "settings_gameplay_scale"}));
      for (const char* mode : {"manual", "quality", "performance"}) {
        const auto query = std::string("rbbz-settings/snapshot/graphics.mobile_render_scale_mode/t:") + mode;
        const auto save = std::string("rbbz-settings/set/graphics.mobile_render_scale_mode/t:") + mode;
        CHECK_TRUE(std::find(paths.begin(), paths.end(), query) != paths.end());
        CHECK_TRUE(std::find(paths.begin(), paths.end(), save) != paths.end());
      }
      for (const auto& root : DefinitionRoots()) {
        if (root.kids.size() < 3 || (root.kids[2].text != "settings_scale_panel" &&
                                  root.kids[2].text != "settings_scale_pause_panel")) continue;
        CHECK_TRUE(HasText(root, "sound_effects_slider.sld"));
        CHECK_TRUE(HasText(root, "track_sound_slider.sld"));
        CHECK_TRUE(HasText(root, "scale_value.lbl"));
        CHECK_TRUE(HasText(root, "checkbox.lst"));
        CHECK_TRUE(HasText(root, "preview_scale"));
        CHECK_TRUE(HasText(root, "focus_name"));
        CHECK_TRUE(HasText(root, "set_num_steps"));
        CHECK_FALSE(HasText(root, "options.lst"));
        std::vector<const dtb::Node*> enters;
        CollectMembers(root, "enter", &enters);
        CHECK_EQ(enters.size(), 1u);
        if (!enters.empty()) {
          CHECK_TRUE(HasText(*enters.front(), "populate_scale"));
        }
        std::vector<const dtb::Node*> populations;
        CollectMembers(root, "populate_scale", &populations);
        CHECK_EQ(populations.size(), 1u);
        if (!populations.empty()) {
          std::vector<const dtb::Node*> fills, placements;
          FindCalls(*populations.front(), "set_data", &fills);
          FindCalls(*populations.front(), "set_selected", &placements);
          CHECK_EQ(fills.size(), 1u);
          CHECK_EQ(placements.size(), 1u);
          if (!fills.empty() && fills.front()->kids.size() >= 3) {
            CHECK_TRUE(fills.front()->kids[0].text == "checkbox.lst");
            CHECK_EQ(fills.front()->kids[2].tag, dtb::kVar);
          }
          if (!placements.empty() && placements.front()->kids.size() >= 3) {
            CHECK_TRUE(placements.front()->kids[0].text == "checkbox.lst");
            CHECK_EQ(placements.front()->kids[2].tag, dtb::kVar);
            CHECK_TRUE(placements.front()->kids[2].text == "rbbz_scale_return_row");
          }
          CHECK_TRUE(HasText(*populations.front(), "settings_scale_mode_manual"));
          CHECK_TRUE(HasText(*populations.front(), "settings_scale_mode_quality"));
          CHECK_TRUE(HasText(*populations.front(), "settings_scale_mode_performance"));
          CHECK_TRUE(HasText(*populations.front(), "rbbz-settings/snapshot/application.running.graphics.interface_render_scale/i:720"));
          CHECK_TRUE(HasText(*populations.front(), "rbbz-settings/snapshot/application.running.graphics.gameplay_render_scale/i:720"));
          CHECK_TRUE(HasText(*populations.front(), "rbbz-settings/snapshot/render_scale.adaptive_available/b:1"));
          CHECK_TRUE(HasText(*populations.front(), "settings_scale_recommended"));
          CHECK_FALSE(HasText(*populations.front(), "settings_scale_reopen"));
        }
        std::vector<const dtb::Node*> previews, scrolls;
        CollectMembers(root, "preview_scale", &previews);
        CollectMembers(root, "SCROLL_MSG", &scrolls);
        CHECK_EQ(previews.size(), 1u);
        CHECK_EQ(scrolls.size(), 1u);
        if (!previews.empty()) {
          std::vector<const dtb::Node*> tables;
          CollectRowTables(*previews.front(), &tables);
          CHECK_EQ(tables.size(), 1u);
          if (!tables.empty()) {
            CHECK_TRUE(HasText(*tables.front(), "checkbox.lst"));
            CHECK_TRUE(HasText(*tables.front(), "settings_scale_mode_manual"));
            CHECK_TRUE(HasText(*tables.front(), "settings_interface_scale"));
            CHECK_TRUE(HasText(*tables.front(), "settings_gameplay_scale"));
          }
          CHECK_TRUE(HasText(*previews.front(), "rbbz-settings/help/settings_interface_scale/-"));
          CHECK_TRUE(HasText(*previews.front(), "rbbz-settings/help/settings_gameplay_scale/-"));
        }
        if (!scrolls.empty() && scrolls.front()->kids.size() >= 2) {
          const auto& conditional = scrolls.front()->kids[1];
          CHECK_EQ(conditional.tag, dtb::kCommand);
          CHECK_EQ(conditional.kids.size(), 3u);
          if (conditional.kids.size() == 3u) {
            CHECK_TRUE(conditional.kids[0].text == "if");
            CHECK_TRUE(HasText(conditional.kids[1], "focus_name"));
            CHECK_TRUE(HasText(conditional.kids[1], "checkbox.lst"));
            CHECK_TRUE(HasText(conditional.kids[2], "preview_scale"));
          }
        }
        std::vector<const dtb::Node*> polls;
        CollectMembers(root, "poll", &polls);
        CHECK_EQ(polls.size(), 1u);
        if (polls.empty()) continue;
        const auto& poll = *polls.front();
        CHECK_TRUE(HasText(poll, "!="));
        CHECK_FALSE(HasText(poll, "<"));
        CHECK_TRUE(HasText(poll, "rbbz-settings/commit/-/-"));
        const bool pause = root.kids[2].text == "settings_scale_pause_panel";
        const auto* warning = pause ? "settings_render_scale_warning_pause_screen"
                                    : "settings_render_scale_warning_screen";
        const auto check_risk = [&](const Node& tree, const std::string& candidate,
                                    unsigned expected_branches) {
          const std::string query = "rbbz-settings/snapshot/render_scale.risk." + candidate;
          const std::string save = "rbbz-settings/set/" + candidate;
          CHECK_TRUE(std::find(paths.begin(), paths.end(), query) != paths.end());
          unsigned branches = 0;
          const auto check_branch = [&](const auto& self, const Node& node) -> void {
            if (node.tag == dtb::kCommand && node.kids.size() == 4 &&
                node.kids[0].text == "if_else" && HasText(node.kids[1], query)) {
              ++branches;
              CHECK_TRUE(HasText(node.kids[1], "file_exists"));
              const auto* acknowledgement = candidate.starts_with("graphics.interface_")
                  ? "rbbz_scale_ack_settings_interface_scale"
                  : candidate.starts_with("graphics.gameplay_")
                      ? "rbbz_scale_ack_settings_gameplay_scale" : "rbbz_scale_ack_settings_scale_mode";
              CHECK_TRUE(HasVariable(node.kids[1], acknowledgement));
              CHECK_TRUE(HasText(node.kids[2], warning));
              CHECK_TRUE(HasText(node.kids[2], save));
              CHECK_FALSE(HasText(node.kids[2], "write_file"));
              CHECK_FALSE(HasText(node.kids[2], "rbbz-settings/commit/-/-"));
              CHECK_FALSE(HasText(node.kids[3], warning));
              CHECK_TRUE(HasText(node.kids[3], save));
              CHECK_TRUE(HasText(node.kids[3], "rbbz-settings/commit/-/-"));
            }
            for (const auto& child : node.kids) self(self, child);
          };
          check_branch(check_branch, tree);
          CHECK_EQ(branches, expected_branches);
        };
        for (const auto* scope : {"interface", "gameplay"}) {
          for (const auto* value : {"720", "931", "1143", "1354", "1565", "1777", "1988", "2199", "2411", "10"})
            check_risk(poll, "graphics." + std::string(scope) + "_render_scale/i:" + value, 1);
        }
        check_risk(root, "graphics.mobile_render_scale_mode/t:manual", 3);
        // Successful direct edits update the native label in place.
        int results = 0;
        const auto check_results = [&](const auto& self, const Node& node) -> void {
          if (node.tag == dtb::kCommand && node.kids.size() == 4 &&
              node.kids[0].text == "if_else" &&
              HasText(node.kids[1], "rbbz-settings/snapshot/commit.ok/b:1")) {
            ++results;
            CHECK_FALSE(HasText(node.kids[2], "goto_screen"));
            CHECK_TRUE(HasText(node.kids[2], "set_token_fmt"));
            CHECK_TRUE(HasText(node.kids[3], "goto_screen"));
          }
          for (const auto& child : node.kids) self(self, child);
        };
        check_results(check_results, poll);
        CHECK_EQ(results, 20);
        std::vector<const dtb::Node*> buttons;
        CollectMembers(root, "BUTTON_DOWN_MSG", &buttons);
        CHECK_EQ(buttons.size(), 1u);
        if (!buttons.empty()) {
          CHECK_TRUE(HasText(*buttons.front(), "kAction_Confirm"));
          CHECK_TRUE(HasText(*buttons.front(), "kAction_Cancel"));
          CHECK_TRUE(HasText(*buttons.front(), "focus_name"));
          CHECK_TRUE(HasText(*buttons.front(), "kAction_Left"));
          CHECK_TRUE(HasText(*buttons.front(), "kAction_Right"));
          CHECK_EQ(buttons.front()->kids.size(), 2u);
          if (buttons.front()->kids.size() == 2u) {
            const auto& table = buttons.front()->kids[1];
            for (const auto& entry : table.kids) {
              if (entry.tag != dtb::kArray || entry.kids.size() != 2u ||
                  (entry.kids[0].text != "kAction_Confirm" &&
                   entry.kids[0].text != "kAction_Cancel")) continue;
              const auto& action = entry.kids[1];
              CHECK_EQ(action.tag, dtb::kCommand);
              CHECK_EQ(action.kids.size(), 4u);
              if (action.kids.size() != 4u) continue;
              CHECK_TRUE(action.kids[0].text == "if_else");
              CHECK_TRUE(HasText(action.kids[1], "focus_name"));
              CHECK_TRUE(HasText(action.kids[1], "checkbox.lst"));
              CHECK_TRUE(HasText(action.kids[3], "checkbox.lst"));
              if (entry.kids[0].text == "kAction_Confirm") {
                CHECK_TRUE(HasText(action.kids[2], "select_row"));
              } else {
                CHECK_TRUE(HasText(action.kids[2], "goto_screen"));
              }
            }
          }
        }
      }
      for (const auto* warning : {"settings_render_scale_warning_panel",
                                  "settings_render_scale_warning_pause_panel"}) {
        CHECK_TRUE(PanelRowSymbols(warning) ==
            (std::vector<std::string>{"settings_render_scale_cancel", "settings_render_scale_confirm"}));
      }
      const auto definitions = DefinitionRoots();
      const auto confirm = CaseWords(definitions, "settings_render_scale_confirm");
      const auto cancel = CaseWords(definitions, "settings_render_scale_cancel");
      CHECK_TRUE(std::find(confirm.begin(), confirm.end(), "write_file") != confirm.end());
      CHECK_TRUE(std::find(confirm.begin(), confirm.end(), "rbbz-settings/commit/-/-") != confirm.end());
      CHECK_TRUE(std::find(cancel.begin(), cancel.end(), "rbbz-settings/commit/-/-") == cancel.end());
      std::vector<const Node*> warning_cases;
      CollectArrays(definitions, &warning_cases);
      for (const auto* name : {"settings_render_scale_confirm", "settings_render_scale_cancel"}) {
        for (const auto* profile : {"rbbz_scale_ack_settings_interface_scale",
                                    "rbbz_scale_ack_settings_gameplay_scale"}) {
          const bool acknowledges = std::any_of(warning_cases.begin(), warning_cases.end(),
              [&](const auto* node) {
                return node->kids.size() > 1 && node->kids[0].text == name && HasVariable(*node, profile);
              });
          CHECK_EQ(acknowledges, std::string_view(name) == "settings_render_scale_confirm");
        }
      }
      for (const auto& [key, label] : Labels()) {
        for (const std::string_view prefix : {"settings_scale_mode_", "settings_interface_scale_",
                                              "settings_gameplay_scale_"}) {
          if (key.starts_with(prefix)) CHECK_TRUE(label.size() <= 28);
        }
      }
    }
  }
  BeginCase("Xbox shares the mobile video layout and retains Overscan and V-Sync");
  MenuConfiguration xbox;
  xbox.mobile_video_modes = true;
  xbox.video_vsync = true;
  xbox.manual_restart = true;
  xbox.fixed_video_heights = {{"quality", 1440}, {"performance", 1080}, {"performance_plus", 720}};
  xbox.choices["graphics.mobile_render_scale_mode"] =
      {{"quality", "1440p"}, {"performance", "1080p"}, {"performance_plus", "720p (Safe)"}};
  xbox.hidden = {"graphics.display", "graphics.interface_resolution",
                 "graphics.gameplay_resolution", "graphics.force_16_by_9",
                 "graphics.interface_orientation", "graphics.gameplay_orientation",
                 "graphics.interface_render_scale", "graphics.gameplay_render_scale"};
  ConfigureMenu(std::move(xbox));
  CHECK_TRUE(HelpTextFor("settings_video_mode_quality") == "2560 x 1440");
  CHECK_TRUE(HelpTextFor("settings_video_mode_performance") == "1920 x 1080");
  const auto xbox_labels = Labels();
  CHECK_TRUE(std::any_of(xbox_labels.begin(), xbox_labels.end(), [](const auto& pair) {
    return pair.first == "settings_video_mode_quality" && pair.second == "Resolution: 1440p";
  }));
  for (const bool pause : {false, true}) {
    const auto panel = [&](const char* name) { return pause ? PausePanel(name) : std::string(name); };
    CHECK_TRUE(PanelRowSymbols(panel("settings_video_panel")) == std::vector<std::string>({
        "settings_video_mode", "settings_display_menu", "settings_graphics_menu"}));
    CHECK_TRUE(PanelRowSymbols(panel("settings_display_panel")) == std::vector<std::string>({
        "settings_overscan", "settings_vsync", "settings_fps_limit", "settings_performance_overlay"}));
    CHECK_TRUE(PanelRowSymbols(panel("settings_framerate_panel")).empty());
    CHECK_TRUE(PanelRowSymbols(panel("settings_scale_panel")).empty());
    CHECK_FALSE(UsesRenderScaleWheel(panel("settings_display_panel")));
  }
  const auto paths = RequestPaths();
  for (const auto* path : {"rbbz-settings/set/graphics.fps_limit/t:120",
                           "rbbz-settings/set/graphics.fps_limit/t:uncapped",
                           "rbbz-settings/set/graphics.vsync/b:0",
                           "rbbz-settings/set/graphics.fps_counter/t:top_right"}) {
    CHECK_TRUE(std::find(paths.begin(), paths.end(), path) != paths.end());
  }
  CHECK_TRUE(std::none_of(paths.begin(), paths.end(), [](const auto& path) {
    return path.starts_with("rbbz-settings/set/graphics.interface_render_scale/") ||
           path.starts_with("rbbz-settings/set/graphics.gameplay_render_scale/");
  }));
  ConfigureMenu({});
  CHECK_TRUE(HelpTextFor("settings_force_16_by_9") ==
             "Use 16:9 resolutions");
}

// A backend row lists what this build and this machine can run: the payload fills
// `configuration.choices["graphics.renderer"]` from the capability snapshot, which already drops a
// backend this machine cannot use (src/settings/schema.cpp's `FillChoiceSource`, and the Vulkan
// loader check behind it). With one entry there is nothing to choose, so the row is not drawn at all
// (owner decision, 2026-10-14). The boot log still names the list, which is what keeps a packaging
// fault that ships a one-backend plugin visible once its row is gone.
void TestRendererRowVisibility() {
  BeginCase("the Renderer row exists only when there is a backend to choose");

  // A select row contributes one symbol per choice (`<row>_<token>`), so the row is visible in a
  // definition when one of its choice symbols is.
  const auto has_renderer_row = [] {
    for (const dtb::Node& root : DefinitionRoots()) {
      if (HasSymbol(root, "settings_renderer_d3d12") || HasSymbol(root, "settings_renderer_vulkan")) {
        return true;
      }
    }
    return false;
  };
  const auto video_page_has_its_groups = [] {
    for (const dtb::Node& root : DefinitionRoots()) {
      if (HasSymbol(root, "settings_graphics_menu") && HasSymbol(root, "settings_display_menu")) {
        return true;
      }
    }
    return false;
  };

  // Two backends: the row is drawn, next to the two group rows that are always on the page.
  {
    MenuConfiguration configuration;
    configuration.choices["graphics.renderer"] = {{"d3d12", "D3D12"}, {"vulkan", "Vulkan"}};
    ConfigureMenu(configuration);
    CHECK_TRUE(has_renderer_row());
    CHECK_TRUE(video_page_has_its_groups());
  }

  // A release policy can hide a row even when its capability list has choices.
  {
    MenuConfiguration configuration;
    configuration.choices["graphics.renderer"] = {{"d3d12", "D3D12"}, {"vulkan", "Vulkan"}};
    configuration.hidden.insert("graphics.renderer");
    ConfigureMenu(configuration);
    CHECK_FALSE(has_renderer_row());
    CHECK_TRUE(video_page_has_its_groups());
  }

  // One backend - a plugin built with a single backend, or a machine with no Vulkan loader.
  {
    MenuConfiguration configuration;
    configuration.choices["graphics.renderer"] = {{"d3d12", "D3D12"}};
    ConfigureMenu(configuration);
    CHECK_FALSE(has_renderer_row());
    // Dropping one row must not disturb the page it was on.
    CHECK_TRUE(video_page_has_its_groups());
  }

  // No configured list at all is not a one-backend machine: the schema's static fallback stays, so a
  // boot whose capabilities never arrived still shows the row - and the row exists in the shipped
  // surface by default, which is what the rest of this suite builds against.
  ConfigureMenu(MenuConfiguration{});
  CHECK_TRUE(has_renderer_row());
}

// P1 (interface/gameplay mapping restructure plan): the settings overlay draws a binding row's
// own line from the row's index. That mapping leans on one invariant - a binding page draws one
// symbol per row, so the drawn index is the page-row index - and this case pins it, plus the two
// contexts and the pages that must answer nothing.
// P4 (interface/gameplay mapping restructure plan): Gameplay Mapping is two tables of three groups
// plus a plain `Reset All` (D7/D9), `Controller Presets` is always available (D5), and the Mouse &
// Keyboard page enters its groups directly (D6) - so `Default Presets`, the `Custom Mapping` level
// under Mouse & Keyboard and both Custom switches are gone.

// The rows one of our panels draws, in list order, from the literal array `populate_menu` builds.
// A boolean/state row contributes its `_on`/`_off` pair *adjacent*, so the pair collapses to the
// row's base symbol - which is exactly the row identity the panel's gate queries select between.
std::vector<std::string> PageRows(const std::string& panel_name) {
  std::vector<std::string> out;
  for (const dtb::Node& root : DefinitionRoots()) {
    if (root.tag != dtb::kCommand || root.kids.size() < 3 || root.kids[0].tag != dtb::kSymbol ||
        root.kids[0].text != "new" || root.kids[1].tag != dtb::kSymbol ||
        root.kids[1].text != "UIPanel" || root.kids[2].tag != dtb::kSymbol ||
        root.kids[2].text != panel_name) {
      continue;
    }
    std::vector<const dtb::Node*> members;
    CollectMembers(root, "populate_menu", &members);
    for (const dtb::Node* member : members) {
      for (const dtb::Node* statement : DoStatements(*member)) {
        if (statement->tag != dtb::kArray || statement->kids.size() < 2 ||
            statement->kids[0].tag != dtb::kVar || statement->kids[0].text != "rows") {
          continue;
        }
        const dtb::Node& values = statement->kids[1];
        if (HasWord(values, "read_file")) {
          std::string name = panel_name;
          const auto pause = name.find("_pause_panel");
          if (pause != std::string::npos) name.replace(pause, 12, "_panel");
          return PanelRowSymbols(name);
        }
        if (values.tag != dtb::kCommand || values.kids.size() < 2 ||
            values.kids[1].tag != dtb::kArray) {
          continue;
        }
        for (const dtb::Node& symbol : values.kids[1].kids) {
          if (symbol.tag != dtb::kSymbol) {
            continue;
          }
          std::string name = symbol.text;
          for (const char* suffix : {"_on", "_off", "_selected"}) {
            const std::string tail(suffix);
            if (name.size() > tail.size() &&
                name.compare(name.size() - tail.size(), tail.size(), tail) == 0) {
              name.resize(name.size() - tail.size());
              break;
            }
          }
          if (out.empty() || out.back() != name) {
            out.push_back(std::move(name));
          }
        }
      }
    }
  }
  return out;
}

void TestAntiAliasingSelect() {
  BeginCase("anti-aliasing cycles the available enum values on the Graphics row");
  MenuConfiguration configuration;
  configuration.manual_restart = true;
  configuration.choices["graphics.anti_aliasing"] = {
      {"none", "None"}, {"fxaa", "FXAA"}, {"fxaa_extreme", "FXAA Extreme"}};
  ConfigureMenu(std::move(configuration));
  const auto roots = DefinitionRoots();
  const auto paths = RequestPaths();
  CHECK_TRUE(std::find(paths.begin(), paths.end(),
      "rbbz-settings/snapshot/graphics.anti_aliasing/b:1") == paths.end());
  CHECK_TRUE(std::find(paths.begin(), paths.end(),
      "rbbz-settings/set/graphics.anti_aliasing/t:native") == paths.end());
  for (const auto& [symbol, next, previous] : {
           std::tuple{"settings_aa_none", "fxaa", "fxaa_extreme"},
           std::tuple{"settings_aa_fxaa", "fxaa_extreme", "none"},
           std::tuple{"settings_aa_fxaa_extreme", "none", "fxaa"}}) {
    const auto cases = CaseWords(roots, symbol);
    for (const char* value : {next, previous}) {
      CHECK_TRUE(std::find(cases.begin(), cases.end(),
          std::string("rbbz-settings/set/graphics.anti_aliasing/t:") + value) != cases.end());
    }
    CHECK_TRUE(std::find(cases.begin(), cases.end(), "rbbz-settings/commit/-/-") != cases.end());
  }
  const auto screens = ScreenNames();
  CHECK_TRUE(std::find(screens.begin(), screens.end(), "settings_aa_screen") == screens.end());
  for (const auto locale : rb_blitz::localization::kLocales) {
    const auto labels = Labels(locale);
    for (const char* symbol : {"settings_aa_none", "settings_aa_fxaa", "settings_aa_fxaa_extreme"}) {
      const auto label = std::find_if(labels.begin(), labels.end(),
          [symbol](const auto& entry) { return entry.first == symbol; });
      CHECK_TRUE(label != labels.end());
      if (label != labels.end() && locale == "eng") CHECK_TRUE(label->second.size() <= 28);
    }
  }
  ConfigureMenu(MenuConfiguration{});
}

void TestHiddenDisplayGroup() {
  BeginCase("hidden device display rows remove the empty Display and Advanced routes");
  MenuConfiguration configuration;
  configuration.hidden = {"graphics.interface_orientation", "graphics.gameplay_orientation",
                           "graphics.display", "graphics.aspect_ratio", "graphics.render_scale",
                           "graphics.vsync", "graphics.renderer", "guest.overscan",
                           "graphics.interface_resolution", "graphics.gameplay_resolution",
                           "graphics.interface_render_scale", "graphics.gameplay_render_scale",
                           "graphics.force_16_by_9"};
  ConfigureMenu(configuration);
  CHECK_TRUE(PageRows("settings_av_panel") ==
             std::vector<std::string>({"settings_audio", "settings_video_menu"}));
  CHECK_TRUE(PanelRowSymbols("settings_display_panel") ==
             std::vector<std::string>{"settings_performance_overlay"});
  CHECK_TRUE(PanelRowSymbols("settings_graphics_panel") ==
             std::vector<std::string>({"settings_aa", "settings_filtering", "settings_dof",
                                       "settings_framerate_menu"}));
  const std::vector<std::string> framerate_rows{"settings_fps_limit"};
  CHECK_TRUE(PanelRowSymbols("settings_framerate_panel") == framerate_rows);
  CHECK_TRUE(PanelRowSymbols("settings_framerate_pause_panel") == framerate_rows);
  CHECK_FALSE(PageRows("settings_controls_panel").empty());

  // An emptied quality group must also disappear from Audio & Video. Retail audio remains.
  configuration.hidden.insert("graphics.anti_aliasing");
  configuration.hidden.insert("graphics.filtering");
  configuration.hidden.insert("gameplay.disable_dof");
  configuration.hidden.insert("graphics.fps_limit");
  configuration.hidden.insert("graphics.fps_counter");
  ConfigureMenu(configuration);
  CHECK_TRUE(PageRows("settings_av_panel") == std::vector<std::string>({"settings_audio"}));
  ConfigureMenu(MenuConfiguration{});
}

void TestGameplayMappingTreeAfterP4() {
  BeginCase("Gameplay Mapping: one action list, keyboard text, and controller confirmation");
  MenuConfiguration configuration;
  configuration.controller_layout_enabled = true;
  ConfigureMenu(configuration);
  const auto controls = PanelRowSymbols("settings_controls_panel");
  CHECK_TRUE(std::find(controls.begin(), controls.end(), "settings_controller_presets") != controls.end());
  CHECK_TRUE(std::find(controls.begin(), controls.end(), "settings_controls_layout") != controls.end());
  CHECK_TRUE(controls[0] == "settings_controls_layout");
  CHECK_TRUE(controls[2] == "settings_controller_presets");
  CHECK_TRUE(PageRows("settings_gameplay_mapping_panel") ==
      std::vector<std::string>({"settings_keyboard_mouse_notes",
                                "settings_keyboard_mouse_move_lane",
                                "settings_keyboard_mouse_pause_powerup",
                                "settings_reset_gameplay"}));
  using Action = rb_blitz::profile::gameplay_remap::Action;
  const std::vector<std::pair<std::string, std::vector<std::string>>> groups{
      {"settings_keyboard_mouse_notes_panel",
       {"settings_bind_keyboard_mouse_first_note", "settings_bind_keyboard_mouse_second_note"}},
      {"settings_keyboard_mouse_move_lane_panel",
       {"settings_bind_keyboard_mouse_move_lane_right", "settings_bind_keyboard_mouse_move_lane_left"}},
      {"settings_keyboard_mouse_pause_powerup_panel",
       {"settings_bind_keyboard_mouse_pause", "settings_bind_keyboard_mouse_powerup"}},
  };
  for (const auto& [panel, actions] : groups) {
    CHECK_TRUE(PageRows(panel) == actions);
    CHECK_TRUE(PageRows(PausePanel(panel)) == actions);
    for (const auto& action : actions) {
      CHECK_TRUE(PageRows(action + "_panel") ==
          std::vector<std::string>({action + "_add", action + "_replace", action + "_reset"}));
      CHECK_TRUE(PageRows(PausePanel(action + "_panel")) ==
                 PageRows(action + "_panel"));
    }
  }
  const auto warning = PageRows("settings_controller_capture_warning_panel");
  CHECK_TRUE(warning == std::vector<std::string>({"settings_controller_capture_cancel",
                                                   "settings_controller_capture_confirm"}));
  CHECK_TRUE(PageRows("settings_controller_capture_warning_pause_panel") == warning);
  const auto paths = RequestPaths();
  const auto has_path = [&paths](const std::string& path) {
    return std::find(paths.begin(), paths.end(), path) != paths.end();
  };
  CHECK_TRUE(has_path("rbbz-settings/capture/input.keyboard_mouse.first_note/-"));
  CHECK_TRUE(has_path("rbbz-settings/capture/input.keyboard_mouse.first_note/b:1"));
  CHECK_TRUE(has_path("rbbz-settings/bind-reset-all/input.reset.keyboard_mouse/-"));
  CHECK_TRUE(has_path("rbbz-settings/bind-reset-all/input.reset.controller/-"));
  CHECK_TRUE(has_path("rbbz-settings/invoke/controller.capture_confirm/-"));
  CHECK_TRUE(has_path("rbbz-settings/invoke/controller.capture_cancel/-"));
  CHECK_TRUE(has_path("rbbz-settings/snapshot/controller.capture_pending/b:1"));
  CHECK_TRUE(PageRows("settings_gameplay_controller_panel").empty());
  CHECK_TRUE(PageRows("settings_gameplay_keyboard_mouse_panel").empty());
  ConfigureMenu(MenuConfiguration{});
}
// P3 (interface/gameplay mapping restructure plan): General Mapping is rebuilt as Interface
// Mapping - nine rows in three groups (D1), the seven remaining targets hidden but still reset by
// Reset All (D2), Reset All drawn as a plain action (D9), and every `[remap]` token unchanged so an
// existing profile binds the same controls.
void TestInterfaceMappingTreeAfterP3() {
  BeginCase("Interface Mapping: the three groups, the hidden targets and a plain Reset All");

  // The top page, in D1's order.
  const std::vector<std::string> top = PageRows("settings_interface_mapping_panel");
  CHECK_EQ(top.size(), 6u);
  if (top.size() == 6u) {
    CHECK_TRUE(top[0] == "settings_interface_navigation");
    CHECK_TRUE(top[1] == "settings_bind_general_a");
    CHECK_TRUE(top[2] == "settings_bind_general_b");
    CHECK_TRUE(top[3] == "settings_interface_music_library");
    // D9: one symbol, no `_on`/`_off` pair - so the row can never draw a `: Nothing` spelling.
    CHECK_TRUE(top[4] == "settings_interface_music_play");
    CHECK_TRUE(top[5] == "settings_reset_general");
  }

  const std::vector<std::string> navigation = PageRows("settings_interface_navigation_panel");
  CHECK_EQ(navigation.size(), 4u);
  if (navigation.size() == 4u) {
    CHECK_TRUE(navigation[0] == "settings_bind_general_dpad_up");
    CHECK_TRUE(navigation[1] == "settings_bind_general_dpad_down");
    CHECK_TRUE(navigation[2] == "settings_bind_general_dpad_left");
    CHECK_TRUE(navigation[3] == "settings_bind_general_dpad_right");
  }

  const std::vector<std::string> library = PageRows("settings_interface_music_library_panel");
  CHECK_EQ(library.size(), 6u);
  if (library.size() == 6u) {
    CHECK_TRUE(library[0] == "settings_bind_general_start");   // Search
    CHECK_TRUE(library[1] == "settings_bind_general_y");       // Shortcuts
    CHECK_TRUE(library[2] == "settings_bind_general_x");       // Manage Songs
    CHECK_TRUE(library[3] == "settings_bind_general_back");    // Sort
    CHECK_TRUE(library[4] == "settings_bind_general_left_trigger");
    CHECK_TRUE(library[5] == "settings_bind_general_right_trigger");
  }
  const std::string confirm = "settings_bind_general_a";
  CHECK_TRUE(PageRows(confirm + "_panel") ==
      std::vector<std::string>({confirm + "_add", confirm + "_replace", confirm + "_reset"}));
  CHECK_TRUE(PageRows(PausePanel(confirm + "_panel")) == PageRows(confirm + "_panel"));

  // Every page of the Controls tree is inside the six-visible-row budget: the old 16-row list and
  // its 16 children are gone.
  for (const char* panel : {"settings_controls_panel",
                            "settings_interface_mapping_panel",
                            "settings_interface_navigation_panel",
                            "settings_interface_music_library_panel"}) {
    CHECK_TRUE(PageRows(panel).size() <= 6u);
  }

  // The titles say what each page owns.
  const std::vector<std::pair<std::string, std::string>> labels = Labels();
  const auto has_label = [&labels](const std::string& key, const std::string& text) {
    return std::find(labels.begin(), labels.end(), std::make_pair(key, text)) != labels.end();
  };
  CHECK_TRUE(has_label("settings_title_settings_interface_mapping_panel", "MENU BINDINGS"));
  CHECK_TRUE(has_label("settings_title_settings_interface_navigation_panel", "NAVIGATION"));
  CHECK_TRUE(
      has_label("settings_title_settings_interface_music_library_panel", "MUSIC LIBRARY OPTIONS"));
  // Binding values are supplied at entry; their old Custom/Default locale pairs are retired.
  CHECK_FALSE(has_label("settings_bind_general_a_on", "Confirm: Custom"));
  CHECK_FALSE(has_label("settings_bind_general_a_off", "Confirm: Default"));
  CHECK_TRUE(has_label("settings_interface_navigation", "Navigation"));
  CHECK_TRUE(has_label("settings_interface_music_library", "Music Library Options"));
  CHECK_TRUE(has_label("settings_reset_general", "Reset All"));
  CHECK_TRUE(has_label("settings_title_settings_bind_general_a_panel", "CONFIRM"));
  CHECK_TRUE(has_label("settings_title_settings_bind_general_x_panel", "MANAGE SONGS"));
  CHECK_TRUE(has_label("settings_title_settings_bind_general_dpad_up_panel", "UP"));

  // The four hidden targets have no capture, reset or row path; the twelve visible
  // targets each have their own Assign and Reset page.
  const std::vector<std::string> paths = RequestPaths();
  for (const char* hidden : {"input.general.left_shoulder",
                             "input.general.right_shoulder", "input.general.left_thumb",
                             "input.general.right_thumb"}) {
    const std::string token(hidden);
    for (const std::string& path : paths) {
      CHECK_TRUE(path.find(token) == std::string::npos);
    }
  }
  for (const char* visible : {"input.general.a", "input.general.b", "input.general.x", "input.general.y",
                              "input.general.back", "input.general.start",
                              "input.general.left_trigger", "input.general.right_trigger",
                              "input.general.dpad_up", "input.general.dpad_down",
                              "input.general.dpad_left", "input.general.dpad_right"}) {
    const std::string token(visible);
    const bool capture =
        std::find(paths.begin(), paths.end(), "rbbz-settings/capture/" + token + "/-") !=
        paths.end();
    const bool reset =
        std::find(paths.begin(), paths.end(), "rbbz-settings/bind-reset/" + token + "/-") !=
        paths.end();
    CHECK_TRUE(capture);
    CHECK_TRUE(reset);
  }
  // D9's Reset All is still the *table* reset, which is what keeps the hidden targets restorable.
  CHECK_TRUE(std::find(paths.begin(), paths.end(),
                       "rbbz-settings/bind-reset-all/input.reset.general/-") != paths.end());

  // The in-song twin is the same tree, so a paused song edits the same rows.
  CHECK_TRUE(PageRows("settings_interface_navigation_pause_panel") == navigation);
  CHECK_TRUE(PageRows("settings_interface_music_library_pause_panel") == library);

  // The token stability the plan asks for: the page renamed, the `[remap]` spelling did not.
  CHECK_TRUE(rb_blitz::profile::GeneralBindingToken(rb_blitz::profile::remap::Target::kA) ==
             "input.general.a");
  CHECK_TRUE(rb_blitz::profile::GeneralBindingToken(rb_blitz::profile::remap::Target::kDpadUp) ==
             "input.general.dpad_up");
}

void TestLiveBindingText() {
  BeginCase(
      "live binding text: snapshot parity, refresh, reset and index dispatch in both contexts");
  rb_blitz::input::EffectiveInput snapshot;
  using namespace rb_blitz::profile;
  const auto roots = DefinitionRoots();
  size_t live_pages = 0;
  for (const auto& root : roots) {
    if (root.kids.size() < 3 || root.kids[1].text != "UIPanel") continue;
    const std::string panel = root.kids[2].text;
    const auto text = PanelBindingText(panel, snapshot);
    if (text.empty()) continue;
    ++live_pages;
    const auto symbols = PageRows(panel);
    CHECK_EQ(text.size(), symbols.size());
    // The press table identifies rows by index; scrolling never publishes a caption here.
    for (const char* member : {"select_row"}) {
      std::vector<const Node*> members;
      CollectMembers(root, member, &members);
      CHECK_EQ(members.size(), 1u);
      if (members.empty()) continue;
      CHECK_TRUE(HasWord(*members.front(), "selected_pos"));
      CHECK_FALSE(HasWord(*members.front(), "selected_sym"));
      std::vector<const Node*> tables;
      CollectRowTables(*members.front(), &tables);
      CHECK_EQ(tables.size(), 1u);
      if (tables.empty()) continue;
      CHECK_EQ(tables.front()->kids.size(), text.size() + 2);
      for (size_t i = 0; i < text.size(); ++i) {
        const auto& key = tables.front()->kids[i + 2].kids.front();
        CHECK_EQ(key.tag, dtb::kInt);
        CHECK_EQ(key.scalar, i);
      }
    }
    std::vector<const Node*> scroll_members;
    CollectMembers(root, "SCROLL_MSG", &scroll_members);
    CHECK_TRUE(scroll_members.empty());
    CHECK_TRUE(HasWord(root, "rbbz-settings/text/" + panel));
    for (const char* member : {"move_up", "move_down"}) {
      std::vector<const Node*> members;
      CollectMembers(root, member, &members);
      CHECK_EQ(members.size(), 1u);
      if (!members.empty()) {
        CHECK_TRUE(HasWord(*members.front(), "selected_pos"));
        CHECK_FALSE(HasWord(*members.front(), "selected_sym"));
      }
    }
    for (size_t i = 0; i < symbols.size(); ++i) {
      const auto row = ParseInputRowSymbol(symbols[i]);
      if (!row.valid())
        CHECK_TRUE(text[i] == symbols[i]);
      else
        CHECK_TRUE(text[i].find(BindingRowLabel(row) + ": ") == 0);
    }
  }
  CHECK_EQ(live_pages, 14u);  // 4 interface + 3 gameplay lists, main menu and pause
  const std::string panel = "settings_interface_mapping_panel";
  const auto defaults = PanelBindingText(panel, snapshot);
  snapshot.general.Set(remap::Target::kA, *remap::ParseSourceList("key:g, key:h"));
  auto changed = PanelBindingText(panel, snapshot);
  CHECK_TRUE(changed[1] == "Confirm: G, H");
  CHECK_TRUE(changed[0] == defaults[0] && changed[4] == defaults[4]);
  snapshot.general.Set(remap::Target::kA, *remap::ParseSourceList("key:g, key:h, key:j"));
  CHECK_TRUE(PanelBindingText(panel, snapshot)[1] == "Confirm: G, H, J");
  CHECK_TRUE(PanelBindingText(PausePanel(panel), snapshot) == PanelBindingText(panel, snapshot));
  snapshot.general.ResetAll();
  CHECK_TRUE(PanelBindingText(panel, snapshot) == defaults);
  snapshot.general.Set(remap::Target::kA, {});
  CHECK_TRUE(PanelBindingText(panel, snapshot)[1] == "Confirm: (no inputs)");
  // No DTA source is interpolated: quotes and backslashes are data, even for future key names.
  snapshot.general.Set(remap::Target::kA, {{remap::SourceKind::kKey, "quote\"slash\\"}});
  const auto token = ParseInputRowToken("input.general.a");
  CHECK_TRUE(PanelBindingText(panel, snapshot)[1] ==
             BindingRowText(token, snapshot.general.Effective(remap::Target::kA)));
  for (auto kind : {gameplay_remap::TableKind::kKeyboardMouse}) {
    auto& table = snapshot.keyboard_mouse;
    const std::string group = "settings_keyboard_mouse_notes_panel";
    table.Set(gameplay_remap::Action::kFirstNote, *remap::ParseSourceList("key:q, mouse:right"));
    CHECK_TRUE(PanelBindingText(group, snapshot)[0] == "First Note: Q, Right Click");
    table.ResetAll();
    CHECK_TRUE(PanelBindingText(group, snapshot)[0] ==
               BindingRowText(ParseInputRowToken(
                                  GameplayBindingToken(kind, gameplay_remap::Action::kFirstNote)),
                              table.Effective(gameplay_remap::Action::kFirstNote)));
  }
  CHECK_TRUE(PanelBindingText("settings_controls_panel", snapshot).empty());
  CHECK_TRUE(PanelBindingText("unknown", snapshot).empty());
}

void TestScreenBindingRows() {
  BeginCase("binding rows: each Controls page names its rows in list order");

  // P3: Interface Mapping's top page is Navigation, Confirm, Go Back, Music Library Options,
  // Reset All - so the overlay replaces exactly the two bindings and draws nothing over a
  // submenu or over Reset All.
  const auto interface_page = ScreenBindingRows("settings_interface_mapping_screen");
  CHECK_EQ(interface_page.size(), 6u);
  if (interface_page.size() == 6u) {
    CHECK_TRUE(interface_page[0].empty());  // Navigation
    CHECK_TRUE(interface_page[1] == "input.general.a");
    CHECK_TRUE(interface_page[2] == "input.general.b");
    CHECK_TRUE(interface_page[3].empty());  // Music Library Options
    CHECK_TRUE(interface_page[4].empty());  // Background Music Play is not a binding row
    CHECK_TRUE(interface_page[5].empty());  // Reset All is not a binding row
  }
  const auto navigation = ScreenBindingRows("settings_interface_navigation_screen");
  CHECK_EQ(navigation.size(), 4u);
  if (navigation.size() == 4u) {
    CHECK_TRUE(navigation[0] == "input.general.dpad_up");
    CHECK_TRUE(navigation[1] == "input.general.dpad_down");
    CHECK_TRUE(navigation[2] == "input.general.dpad_left");
    CHECK_TRUE(navigation[3] == "input.general.dpad_right");
  }
  const auto library = ScreenBindingRows("settings_interface_music_library_screen");
  CHECK_EQ(library.size(), 6u);
  if (library.size() == 6u) {
    CHECK_TRUE(library[0] == "input.general.start");
    CHECK_TRUE(library[1] == "input.general.y");
    CHECK_TRUE(library[2] == "input.general.x");
    CHECK_TRUE(library[3] == "input.general.back");
    CHECK_TRUE(library[4] == "input.general.left_trigger");
    CHECK_TRUE(library[5] == "input.general.right_trigger");
  }

  // Gameplay Mapping lists each action once and draws keyboard/mouse bindings only.
  using rb_blitz::profile::gameplay_remap::Action;
  using rb_blitz::profile::gameplay_remap::TableKind;
  const auto gameplay_token = [](TableKind kind, Action action) {
    return rb_blitz::profile::GameplayBindingToken(kind, action);
  };
  const std::vector<std::pair<std::string, std::vector<std::string>>> groups{
      {"settings_keyboard_mouse_notes_screen",
       {gameplay_token(TableKind::kKeyboardMouse, Action::kFirstNote),
        gameplay_token(TableKind::kKeyboardMouse, Action::kSecondNote)}},
      {"settings_keyboard_mouse_move_lane_screen",
       {gameplay_token(TableKind::kKeyboardMouse, Action::kMoveLaneRight),
        gameplay_token(TableKind::kKeyboardMouse, Action::kMoveLaneLeft)}},
      {"settings_keyboard_mouse_pause_powerup_screen",
       {gameplay_token(TableKind::kKeyboardMouse, Action::kPause),
        gameplay_token(TableKind::kKeyboardMouse, Action::kPowerup)}},
  };
  CHECK_TRUE(ScreenBindingRows("settings_gameplay_mapping_screen").empty());
  for (const auto& [screen, expected] : groups) {
    CHECK_TRUE(ScreenBindingRows(screen) == expected);
  }

  // The in-song twins answer the same rows: one page tree, two contexts.
  CHECK_TRUE(ScreenBindingRows("settings_interface_mapping_pause_screen") == interface_page);
  CHECK_TRUE(PanelRowSymbols(PausePanel("settings_interface_mapping_panel")) ==
             PanelRowSymbols("settings_interface_mapping_panel"));
  CHECK_TRUE(ScreenBindingRows("settings_interface_navigation_pause_screen") == navigation);
  CHECK_TRUE(ScreenBindingRows("settings_interface_music_library_pause_screen") == library);
  CHECK_TRUE(ScreenBindingRows("settings_gameplay_mapping_pause_screen").empty());
  for (const auto& [screen, expected] : groups) {
    CHECK_TRUE(ScreenBindingRows(PauseScreen(screen)) == expected);
  }

  // A page with no binding row, an Assign/Reset page (its rows are actions) and an unknown screen
  // all answer nothing, so the overlay draws nothing there.
  CHECK_TRUE(ScreenBindingRows("settings_input_types_screen").empty());
  CHECK_TRUE(ScreenBindingRows("settings_bind_general_a_screen").empty());
  CHECK_TRUE(ScreenBindingRows("settings_listen_screen").empty());
  CHECK_TRUE(ScreenBindingRows("splash_screen").empty());
  CHECK_TRUE(ScreenBindingRows("").empty());
}

void TestRhythmVerseRows() {
  BeginCase("Library & Store routes, row order, labels and defaults");

  const std::vector<std::string> expected_store = {
      "settings_rhythmverse", "settings_mm_rhythmverse", "settings_rhythmverse_filter",
      "settings_hidden_songs", "settings_group_song_versions"};
  CHECK_TRUE(PanelRowSymbols("settings_rhythmverse_panel") == expected_store);
  const std::vector<std::string> hidden_songs = {
      "settings_hidden_songs_search", "settings_auto_hide_failed_songs", "settings_unhide_songs"};
  CHECK_TRUE(PanelRowSymbols("settings_hidden_songs_panel") == hidden_songs);
  CHECK_TRUE(PanelRowSymbols(PausePanel("settings_hidden_songs_panel")) == hidden_songs);
  // Pause twins are generated from these rows; verify their navigation declarations too.
  int back_targets = 0;
  for (const auto& root : DefinitionRoots()) {
    ScreenFacts facts;
    if (!ReadScreenFacts(root, &facts)) continue;
    for (const bool pause : {false, true}) {
      const auto screen = [&](const char* name) {
        return pause ? PauseScreen(name) : std::string(name);
      };
      if (facts.name == screen("settings_rhythmverse_screen")) {
        CHECK_TRUE(facts.back == screen("settings_general_screen"));
        ++back_targets;
      }
      if (facts.name == screen("settings_rhythmverse_filter_screen")) {
        CHECK_TRUE(facts.back == screen("settings_rhythmverse_screen"));
        ++back_targets;
      }
      if (facts.name == screen("settings_hidden_songs_screen")) {
        CHECK_TRUE(facts.back == screen("settings_rhythmverse_screen"));
        ++back_targets;
      }
      if (facts.name == screen("settings_unhide_songs_confirm_screen")) {
        CHECK_TRUE(facts.back == screen("settings_hidden_songs_screen"));
        ++back_targets;
      }
      if (facts.name == screen("settings_menu_music_screen")) {
        CHECK_TRUE(facts.back == screen("av_options_screen"));
        ++back_targets;
      }
    }
  }
  CHECK_EQ(back_targets, 10);

  // The filter page holds the five instruments in the owner's order (plan §1.6).
  const std::vector<std::string> filter = PanelRowSymbols("settings_rhythmverse_filter_panel");
  CHECK_EQ(filter.size(), 5u);
  const std::vector<std::string> expected_filter = {"settings_rv_guitar", "settings_rv_bass",
                                                   "settings_rv_drums", "settings_rv_vocals",
                                                   "settings_rv_keys"};
  CHECK_TRUE(filter == expected_filter);

  CHECK_TRUE(PanelRowSymbols("settings_menu_music_panel") ==
      std::vector<std::string>({"settings_dlc_menu_songs", "settings_music_player", "settings_music_navigation", "settings_play_current"}));

  // Both new pages have a screen in each context, so a song reaches them too.
  const std::vector<std::string> panels = PanelNames();
  CHECK_TRUE(std::find(panels.begin(), panels.end(), "settings_rhythmverse_filter_panel") !=
             panels.end());
  CHECK_TRUE(std::find(panels.begin(), panels.end(), "settings_rhythmverse_filter_pause_panel") !=
             panels.end());
  CHECK_TRUE(std::find(panels.begin(), panels.end(), "settings_menu_music_panel") != panels.end());
  CHECK_TRUE(std::find(panels.begin(), panels.end(), "settings_menu_music_pause_panel") !=
             panels.end());

  // Text: the owner's spellings, and every drawn line within the measured 28-character budget.
  bool master_on = false;
  bool master_off = false;
  bool filter_title = false;
  bool guitar_on = false;
  bool menu_title = false;
  for (const auto& label : Labels()) {
    if (label.first == "settings_rhythmverse_on") {
      master_on = true;
      CHECK_TRUE(label.second == "RhythmVerse: On");
    }
    if (label.first == "settings_rhythmverse_off") {
      master_off = true;
      CHECK_TRUE(label.second == "RhythmVerse: Off");
    }
    if (label.first == "settings_rhythmverse_filter") {
      filter_title = true;
      CHECK_TRUE(label.second == "Filters");
    }
    if (label.first == "settings_rv_guitar_on") {
      guitar_on = true;
      CHECK_TRUE(label.second == "Require Guitar: On");
    }
    if (label.first == "settings_menu_music") {
      menu_title = true;
      CHECK_TRUE(label.second == "Background Music");
    }
    if (label.first.rfind("settings_rhythmverse", 0) == 0 ||
        label.first.rfind("settings_rv_", 0) == 0 || label.first == "settings_menu_music") {
      CHECK_TRUE(label.second.size() <= 28u);
    }
  }
  CHECK_TRUE(master_on);
  CHECK_TRUE(master_off);
  CHECK_TRUE(filter_title);
  CHECK_TRUE(guitar_on);
  CHECK_TRUE(menu_title);

  // The compiled default (owner pass of 2026-10-22, RhythmVerse plan §9/P9-1): the master is **On**.
  // `store_client` pins the store's own snapshot to the same value; one table is what the page shows
  // before a commit and the other is what a worker reads before one, so the two must never disagree.
  const rb_blitz::settings::schema::SchemaRow* master =
      rb_blitz::settings::schema::FindRow(rb_blitz::settings::SettingId::kRhythmVerse);
  CHECK_TRUE(master != nullptr);
  if (master != nullptr) {
    CHECK_TRUE(master->descriptor.value_kind == rb_blitz::settings::ValueKind::kBool);
    CHECK_TRUE(master->descriptor.compiled_default.boolean);
    CHECK_TRUE(master->storage.section == "general");
    CHECK_TRUE(master->storage.key == "rhythmverse");
  }
}

// The symbols of every main-menu option array, for the hide decision's test: whether a row the R5
// list names is still there, and whether the store entry survived the removal.
void CollectRowSymbols(const dtb::Node& node, bool* has_hidden, bool* has_store) {
  if (node.tag == dtb::kArray) {
    bool has_start = false;
    bool has_exit = false;
    for (const dtb::Node& kid : node.kids) {
      has_start = has_start || (kid.tag == dtb::kSymbol && kid.text == "splash_start");
      has_exit = has_exit || (kid.tag == dtb::kSymbol && kid.text == "splash_exit");
    }
    if (has_start && has_exit) {
      for (const dtb::Node& kid : node.kids) {
        if (kid.tag != dtb::kSymbol) continue;
        if (kid.text == "splash_dlc" || kid.text == "splash_leaderboard" ||
            kid.text == "splash_achievements")
          *has_hidden = true;
        if (kid.text == kRhythmVerseRow) *has_store = true;
      }
    }
  }
  for (const dtb::Node& kid : node.kids) CollectRowSymbols(kid, has_hidden, has_store);
}

void TestRhythmVerseRow() {
  BeginCase("the RhythmVerse row: built only when configured, and gated at press time");

  // The retail splash shape the edits are aimed at: an option array with both anchors and one
  // `splash_dlc` case in the panel's row table. The two rows R5 hides by default are in it too, so
  // the baked hide decision has something to remove.
  const auto fixture = [] {
    const std::vector<dtb::Node> rows = {Sym("splash_start"), Sym("splash_leaderboard"),
                                         Sym("splash_achievements"), Sym("splash_options"),
                                         Sym("splash_dlc"), Sym("splash_exit")};
    const Node enter =
        Cmd({Sym("do"), Cmd({Var("options_array"), Cmd({Sym("array"), Arr(rows)})}),
             Cmd({Sym("start.lst"), Sym("set_data"), Var("options_array")})});
    const Node dlc_case = Arr({Sym("splash_dlc"), Cmd({Sym("if_else"), Sym("online"),
                                                       Sym("store"), Sym("popup")})});
    const Node start_case = Arr({Sym("splash_start"), Cmd({Var("this"), Sym("goto_main_hub")})});
    const Node exit_case = Arr(
        {Sym("splash_exit"), Cmd({Sym("ui"), Sym("goto_screen"), Sym("confirm_exit_game_screen")})});
    const Node table = Cmd({Sym("switch"), Cmd({Sym("start.lst"), Sym("selected_sym")}),
                           start_case, dlc_case, exit_case});
    return std::vector<dtb::Node>{Cmd({Sym("new"), Sym("UIPanel"), Sym("splash_panel"),
                                      Arr({Sym("file"), Str("splash.milo")}),
                                      Arr({Sym("enter"), enter}),
                                      Arr({Sym("SELECT_MSG"), table})})};
  };

  // Off: refused, record untouched.
  ConfigureMenu(MenuConfiguration{});
  std::vector<dtb::Node> refused = fixture();
  std::string why;
  CHECK_FALSE(AddRhythmVerseRow(&refused, &why));
  CHECK_TRUE(!why.empty());

  // On: the row follows `splash_dlc` - the retail store row's own position, and the only one
  // measured selectable - and its case asks the host gate and enters the retail store.
  MenuConfiguration config;
  config.rhythmverse_row = true;
  ConfigureMenu(config);
  std::vector<dtb::Node> nodes = fixture();
  CHECK_TRUE(AddRhythmVerseRow(&nodes, &why));

  bool row_in_array = false;
  bool follows_dlc = false;
  bool asks_gate = false;
  bool enters_store = false;
  const auto visit = [&](auto&& self, const Node& node) -> void {
    if (node.text == rb_blitz::store::kStoreEnabledQuery) asks_gate = true;
    if (node.tag == dtb::kSymbol && node.text == "store_menu_screen") enters_store = true;
    if (node.tag == dtb::kArray && node.kids.size() >= 3) {
      bool has_start = false;
      bool has_exit = false;
      for (const Node& kid : node.kids) {
        has_start = has_start || (kid.tag == dtb::kSymbol && kid.text == "splash_start");
        has_exit = has_exit || (kid.tag == dtb::kSymbol && kid.text == "splash_exit");
      }
      if (has_start && has_exit) {
        for (size_t i = 0; i < node.kids.size(); ++i) {
          if (node.kids[i].tag == dtb::kSymbol && node.kids[i].text == kRhythmVerseRow) {
            row_in_array = true;
            follows_dlc = i > 0 && node.kids[i - 1].tag == dtb::kSymbol &&
                          node.kids[i - 1].text == "splash_dlc";
          }
        }
      }
    }
    for (const Node& kid : node.kids) self(self, kid);
  };
  for (const Node& root : nodes) visit(visit, root);
  CHECK_TRUE(row_in_array);
  CHECK_TRUE(follows_dlc);
  CHECK_TRUE(asks_gate);
  CHECK_TRUE(enters_store);

  // A stale shortcut must stop before both entry and catalogue retry when the store is Off.
  const auto find_case_body = [](const Node& node, const auto& self) -> const Node* {
    if (node.tag == dtb::kArray && node.kids.size() >= 2 && node.kids[0].tag == dtb::kSymbol &&
        node.kids[0].text == kRhythmVerseRow) {
      return &node.kids[1];
    }
    for (const Node& kid : node.kids) {
      if (const Node* found = self(kid, self)) return found;
    }
    return nullptr;
  };
  const Node* case_body = nullptr;
  for (const Node& root : nodes) {
    case_body = find_case_body(root, find_case_body);
    if (case_body != nullptr) break;
  }
  CHECK_TRUE(case_body != nullptr);
  if (case_body != nullptr) {
    CHECK_TRUE(case_body->tag == dtb::kCommand && case_body->kids.size() == 3 &&
               case_body->kids[0].text == "if");
    if (case_body->kids.size() == 3) {
      const Node& gate = case_body->kids[1];
      CHECK_TRUE(gate.kids.size() == 2 && gate.kids[0].text == "file_exists" &&
                 gate.kids[1].text == rb_blitz::store::kStoreEnabledQuery);
      case_body = &case_body->kids[2];
    }
    CHECK_TRUE(case_body->tag == dtb::kCommand && case_body->kids.size() == 4 &&
               case_body->kids[0].text == "if_else");
    if (case_body->kids.size() == 4) {
      const Node& test = case_body->kids[1];
      CHECK_TRUE(test.kids.size() >= 2 && test.kids[0].text == "file_exists" &&
                 test.kids[1].text == rb_blitz::store::kCatalogueFailedQuery);
      const Node& failed = case_body->kids[2];
      CHECK_TRUE(failed.kids.size() >= 3 && failed.kids[0].text == "do");
      if (failed.kids.size() >= 3) {
        const Node& write = failed.kids[1];
        CHECK_TRUE(write.kids.size() >= 3 && write.kids[0].text == "write_file" &&
                   write.kids[1].text == rb_blitz::store::kCatalogueRetryCommand);
        CHECK_TRUE(write.kids[2].tag == dtb::kInt && write.kids[2].scalar == 0);
        const Node& popup = failed.kids[2];
        CHECK_TRUE(popup.kids.size() >= 4 && popup.kids[0].text == "error_popup_panel" &&
                   popup.kids[1].text == "show_popup" &&
                   popup.kids[2].text == kStoreUnreachableKey &&
                   popup.kids[3].text == "splash_panel");
      }
      const Node& otherwise = case_body->kids[3];
      CHECK_TRUE(otherwise.kids.size() == 3 && otherwise.kids[0].text == "ui" &&
                 otherwise.kids[1].text == "goto_screen" && otherwise.kids[2].text == "store_menu_screen");
    }
  }

  // The label the menu draws for the row's symbol exists only on the boot that built it.
  bool labelled = false;
  for (const auto& label : Labels()) {
    if (label.first == kRhythmVerseRow) {
      labelled = true;
      CHECK_TRUE(label.second == kRhythmVerseLabel);
    }
  }
  CHECK_TRUE(labelled);

  // A second pass refuses (the row is already there), and the record still compiles.
  CHECK_FALSE(AddRhythmVerseRow(&nodes, &why));
  std::string error;
  CHECK_TRUE(Reparse(nodes, &error).size() == nodes.size());

  // The R5 hide decision is baked into the same record: the rows it names leave the option array,
  // every other row (including the store entry just inserted) stays, and a second pass finds
  // nothing left to hide rather than touching the tree.
  const std::vector<std::string> hidden = {"splash_leaderboard", "splash_achievements",
                                           "splash_dlc"};
  CHECK_TRUE(HideMenuRows(&nodes, hidden, &why));
  bool still_hidden = false;
  bool store_survives = false;
  for (const Node& root : nodes) CollectRowSymbols(root, &still_hidden, &store_survives);
  CHECK_FALSE(still_hidden);
  CHECK_TRUE(store_survives);
  CHECK_TRUE(HideMenuRows(&nodes, hidden, &why) == false);  // nothing left to hide is a refusal
  CHECK_TRUE(Reparse(nodes, &error).size() == nodes.size());

  ConfigureMenu(MenuConfiguration{});
}

// Where a main-menu option array *draws* its rows: the array's direct symbols, in order, with a
// `#ifdef`/`#endif` pair kept in the list so a shape change shows up instead of passing silently
// (a defined macro's block is drawn, so its contents belong in the sequence).
bool MenuDrawOrder(const Node& root, std::vector<std::string>* order) {
  const Node* array = nullptr;
  const auto find = [&](const auto& self, const Node& scan) -> void {
    if (array != nullptr) {
      return;
    }
    if (scan.tag == dtb::kArray) {
      for (const Node& kid : scan.kids) {
        if (kid.tag == dtb::kSymbol && kid.text == "splash_start") {
          array = &scan;
          return;
        }
      }
    }
    for (const Node& kid : scan.kids) {
      self(self, kid);
    }
  };
  find(find, root);
  if (array == nullptr) {
    return false;
  }
  for (const Node& kid : array->kids) {
    if (kid.tag == dtb::kIfdef) {
      order->push_back("#ifdef " + kid.text);
    } else if (kid.tag == dtb::kEndif) {
      order->push_back("#endif");
    } else if (kid.tag == dtb::kSymbol) {
      order->push_back(kid.text);
    }
  }
  return true;
}

void TestMainMenuOrder() {
  BeginCase("the main menu is ordered Play / Play Current Song / RhythmVerse / Refresh Songs / the "
            "hidden rows / Exit last, in both shipped array shapes");

  // A splash record whose option array already carries every row the payload can build. `parked`
  // selects retail's shape (Exit Game inside `#ifdef HX_XBOX`); both records park
  // `splash_achievements` that way.
  const auto fixture = [](bool parked) {
    Node ifdef;
    ifdef.tag = dtb::kIfdef;
    ifdef.text = "HX_XBOX";
    Node endif;
    endif.tag = dtb::kEndif;
    const auto parked_block = [&](const char* row) {
      std::vector<dtb::Node> block = {ifdef, Sym(row), endif};
      return block;
    };
    std::vector<dtb::Node> kids = {Sym("splash_start"), Sym("splash_play_current"),
                                   Sym("splash_leaderboard")};
    const std::vector<dtb::Node> achievements = parked_block("splash_achievements");
    kids.insert(kids.end(), achievements.begin(), achievements.end());
    kids.push_back(Sym("splash_options"));
    kids.push_back(Sym("mod_settings"));
    kids.push_back(Sym("splash_upgrade"));
    if (parked) {
      const std::vector<dtb::Node> exit_block = parked_block("splash_exit");
      kids.insert(kids.end(), exit_block.begin(), exit_block.end());
    } else {
      kids.push_back(Sym("splash_exit"));
    }
    kids.push_back(Sym("splash_dlc"));
    kids.push_back(Sym("splash_dlc_store"));
    kids.push_back(Sym("rbbz_rhythmverse"));
    const Node enter =
        Cmd({Sym("do"), Cmd({Var("options_array"), Cmd({Sym("array"), Arr(kids)})}),
             Cmd({Sym("start.lst"), Sym("set_data"), Var("options_array")})});
    const Node table = Cmd({Sym("switch"), Cmd({Sym("start.lst"), Sym("selected_sym")}),
                           Arr({Sym("splash_start"), Cmd({Var("this"), Sym("goto_main_hub")})})});
    return std::vector<dtb::Node>{Cmd({Sym("new"), Sym("UIPanel"), Sym("splash_panel"),
                                      Arr({Sym("file"), Str("splash.milo")}),
                                      Arr({Sym("enter"), enter}), Arr({Sym("SELECT_MSG"), table})})};
  };

  // The payload's shape: Exit Game is an element of its own, so it lands in the last row slot.
  const std::vector<std::string> payload_order = {
      "splash_start",  "splash_play_current", "rbbz_rhythmverse", "splash_dlc",
      "splash_dlc_store", "splash_leaderboard", "#ifdef HX_XBOX", "splash_achievements",
      "#endif",        "splash_options",      "splash_upgrade",   "mod_settings",
      "splash_exit"};
  // Retail's shape: the exit row travels inside its conditional block, which is why the directives
  // move with it - a dangling block is a fault the loader does not survive.
  const std::vector<std::string> retail_order = {
      "splash_start",       "splash_play_current", "rbbz_rhythmverse",    "splash_dlc",
      "splash_dlc_store",   "splash_leaderboard",  "#ifdef HX_XBOX",      "splash_achievements",
      "#endif",             "splash_options",      "splash_upgrade",      "mod_settings",
      "#ifdef HX_XBOX",     "splash_exit",         "#endif"};

  for (const bool parked : {false, true}) {
    std::vector<dtb::Node> nodes = fixture(parked);
    std::string reason;
    CHECK_TRUE(OrderMainMenuRows(&nodes, &reason));
    CHECK_TRUE(reason.empty());

    std::vector<std::string> order;
    CHECK_TRUE(MenuDrawOrder(nodes[0], &order));
    // The exit row is last in both shapes; `mod_settings` is a row this table does not name, so it
    // keeps its place among the unnamed rows, before the exit.
    CHECK_TRUE(order.back() == "splash_exit" || order.back() == "#endif");

    // Idempotent: a record that already reads in order must not be shuffled by a second pass.
    std::string again;
    CHECK_TRUE(OrderMainMenuRows(&nodes, &again));
    std::vector<std::string> twice;
    CHECK_TRUE(MenuDrawOrder(nodes[0], &twice));
    CHECK_TRUE(twice == order);

    std::string error;
    CHECK_TRUE(Reparse(nodes, &error).size() == nodes.size());
  }

  // The exact sequences: in retail's shape the exit block is the array's tail, in the payload's the
  // exit symbol is.
  {
    std::vector<dtb::Node> nodes = fixture(false);
    std::string reason;
    CHECK_TRUE(OrderMainMenuRows(&nodes, &reason));
    std::vector<std::string> order;
    CHECK_TRUE(MenuDrawOrder(nodes[0], &order));
    CHECK_TRUE(order == payload_order);
  }
  {
    std::vector<dtb::Node> nodes = fixture(true);
    std::string reason;
    CHECK_TRUE(OrderMainMenuRows(&nodes, &reason));
    std::vector<std::string> order;
    CHECK_TRUE(MenuDrawOrder(nodes[0], &order));
    CHECK_TRUE(order == retail_order);
  }

  // A record without an option array is a refusal, and the tree is left alone.
  std::vector<dtb::Node> none = {Cmd({Sym("new"), Sym("UIPanel"), Sym("other_panel")})};
  std::string reason;
  CHECK_FALSE(OrderMainMenuRows(&none, &reason));
  CHECK_TRUE(!reason.empty());
  CHECK_EQ(none.size(), 1u);
}

void TestControllerLayoutCatalogPage() {
  BeginCase("Layout groups the boot catalog and applies only a confirmed choice");
  MenuConfiguration configuration;
  configuration.controller_layout_enabled = true;
  configuration.choices["controller.scheme"] = {
      {"retail", "Xbox 360"}, {"xbox-series", "Xbox Series"},
      {"ps3", "PlayStation 3"}, {"playstation-5", "PlayStation 5"},
      {"nintendo-switch-pro-controller", "Switch Pro"},
      {"steam-deck", "Steam Deck"}, {"test-markers", "Test Markers"}};
  ConfigureMenu(configuration);

  const auto panels = PanelNames();
  CHECK_TRUE(std::find(panels.begin(), panels.end(), "settings_controller_layout_panel") != panels.end());
  const std::vector<std::string> devices = {
      "settings_controls_layout", "settings_invert_face_buttons", "settings_controller_presets",
      "settings_controls_interface", "settings_controls_gameplay", "settings_controls_touch"};
  CHECK_TRUE(PanelRowSymbols("settings_controls_panel") == devices);
  CHECK_TRUE(PanelRowSymbols("settings_controls_pause_panel") == devices);
  CHECK_TRUE(PanelRowSymbols("settings_touch_panel") == std::vector<std::string>({"settings_touch_buttons", "settings_touch_lane_swipe", "settings_touch_motion_deploy"}));
  CHECK_TRUE(PageRows("settings_touch_pause_panel") == PageRows("settings_touch_panel"));
  CHECK_TRUE(PageRows("settings_controls_pause_panel") ==
             PageRows("settings_controls_panel"));
  const std::vector<std::string> groups = {
      "settings_layout_mode_auto", "settings_layout_mode_manual",
      "settings_layout_xbox", "settings_layout_playstation",
      "settings_layout_nintendo", "settings_layout_others"};
  CHECK_TRUE(PageRows("settings_controller_layout_panel") == groups);
  CHECK_TRUE(PageRows("settings_controller_layout_pause_panel") == groups);
  const std::vector<std::pair<std::string, std::vector<std::string>>> catalog{
      {"settings_layout_xbox_panel", {"settings_layout_choice_retail",
                                      "settings_layout_choice_xbox-series"}},
      {"settings_layout_playstation_panel", {"settings_layout_choice_ps3",
                                             "settings_layout_choice_playstation-5"}},
      {"settings_layout_nintendo_panel", {"settings_layout_choice_nintendo-switch-pro-controller"}},
      {"settings_layout_others_panel", {"settings_layout_choice_steam-deck",
                                        "settings_layout_choice_test-markers"}},
  };
  for (const auto& [panel, rows] : catalog) {
    CHECK_TRUE(PanelRowSymbols(panel) == rows);
    CHECK_TRUE(PanelRowSymbols(PausePanel(panel)) == rows);
  }

  bool active_label = false;
  for (const auto& [key, label] : Labels()) {
    if (key == "settings_layout_choice_retail_selected") active_label = label == "* Xbox 360";
  }
  CHECK_TRUE(active_label);
  const auto requests = RequestPaths();
  CHECK_TRUE(std::find(requests.begin(), requests.end(),
                       "rbbz-settings/snapshot/controller.layout_mode/t:manual") != requests.end());
  CHECK_TRUE(std::find(requests.begin(), requests.end(),
                       "rbbz-settings/set/controller.layout_mode/t:auto") != requests.end());
  CHECK_TRUE(std::find(requests.begin(), requests.end(),
                       "rbbz-settings/set/controller.layout_mode/t:manual") != requests.end());
  CHECK_TRUE(std::find(requests.begin(), requests.end(),
                       "rbbz-settings/set/controller.layout_choice/t:test-markers") != requests.end());
  CHECK_TRUE(std::find(requests.begin(), requests.end(),
                       "rbbz-settings/snapshot/controller.scheme/t:retail") != requests.end());
  const auto authored = DefinitionRoots();
  for (const auto* panel : {"settings_controller_layout_panel", "settings_controller_layout_pause_panel",
                            "settings_controls_panel", "settings_controls_pause_panel"}) {
    const bool is_layout = std::string_view(panel).starts_with("settings_controller_layout_");
    const auto* first = is_layout ? "settings_layout_xbox" : "settings_invert_face_buttons_on";
    const auto* last = is_layout ? "settings_layout_others" : "settings_invert_face_buttons_off";
    bool gates_manual_rows = false;
    for (const auto& root : authored) {
      if (root.kids.size() < 3 || root.kids[2].text != panel) continue;
      std::vector<const dtb::Node*> members;
      CollectMembers(root, "populate_menu", &members);
      for (const auto* member : members) {
        for (const auto* statement : DoStatements(*member)) {
          gates_manual_rows |= HasWord(*statement, "rbbz-settings/snapshot/controller.layout_mode/t:manual") &&
                               HasWord(*statement, "remove_elem") &&
                               HasWord(*statement, first) && HasWord(*statement, last);
        }
      }
    }
    CHECK_TRUE(gates_manual_rows);
  }
  const auto browse = CaseWords(authored, "settings_layout_xbox");
  CHECK_TRUE(std::find(browse.begin(), browse.end(), "rbbz-settings/set/controller.layout_choice/t:retail") ==
             browse.end());
  const auto select = CaseWords(authored, "settings_layout_choice_xbox-series");
  CHECK_TRUE(std::find(select.begin(), select.end(),
                       "rbbz-settings/set/controller.layout_choice/t:xbox-series") != select.end());
  CHECK_TRUE(std::find(select.begin(), select.end(), "settings_face_order_screen") != select.end());
  CHECK_TRUE(std::find(select.begin(), select.end(), "settings_face_order_pause_screen") != select.end());
  for (const auto* row : {"settings_layout_choice_retail", "settings_layout_choice_retail_selected"}) {
    const auto words = CaseWords(authored, row);
    CHECK_TRUE(std::ranges::find(words, "rbbz-settings/set/controller.layout_choice/t:retail") != words.end());
    CHECK_TRUE(std::ranges::find(words, "rbbz-settings/snapshot/controller.face_order_pending/b:1") != words.end());
    CHECK_TRUE(std::ranges::find(words, "settings_face_order_screen") != words.end());
    CHECK_TRUE(std::ranges::find(words, "settings_face_order_pause_screen") != words.end());
  }
  const std::vector<std::string> actions{"settings_face_order_keep", "settings_face_order_swap"};
  CHECK_TRUE(PanelRowSymbols("settings_face_order_panel") == actions);
  CHECK_TRUE(PanelRowSymbols("settings_face_order_pause_panel") == actions);
  for (const auto& [action, value] : {std::pair{actions[0], "b:0"}, std::pair{actions[1], "b:1"}}) {
    const auto words = CaseWords(authored, action);
    CHECK_TRUE(std::ranges::find(words, "rbbz-settings/invoke/controller.face_order_resolve/" +
                                      std::string(value)) != words.end());
  }

  ConfigureMenu(MenuConfiguration{});
  CHECK_EQ(PanelRowSymbols("settings_controls_panel").size(), 6u);
  configuration.hidden.insert("controller.touch_lane_swipe");
  configuration.hidden.insert("controller.touch_buttons");
  configuration.hidden.insert("controller.touch_motion_deploy");
  ConfigureMenu(configuration);
  CHECK_TRUE(PageRows("settings_controls_panel") ==
             std::vector<std::string>({"settings_controls_layout", "settings_invert_face_buttons",
                                       "settings_controller_presets", "settings_controls_interface",
                                       "settings_controls_gameplay"}));
  CHECK_TRUE(PageRows("settings_touch_panel").empty());
  ConfigureMenu(MenuConfiguration{});
  CHECK_TRUE(PanelRowSymbols("settings_layout_xbox_panel") ==
             std::vector<std::string>({"settings_layout_choice_retail"}));
  CHECK_TRUE(PanelRowSymbols("settings_layout_others_panel") ==
             std::vector<std::string>({"settings_layout_empty_others"}));
  CHECK_TRUE(PanelRowSymbols("settings_input_types_panel").empty());
}

void TestNotePrecisionSubmenu() {
  BeginCase("Note Precision uses the same path and native choices with or without Ultimate");
  ConfigureMenu({});
  const auto roots = DefinitionRoots();
  const auto screens = ScreenNames();
  for (const bool pause : {false, true}) {
    const auto panel = [&](const char* name) { return pause ? PausePanel(name) : std::string(name); };
    const auto screen = [&](const char* name) { return pause ? PauseScreen(name) : std::string(name); };
    CHECK_TRUE(PanelRowSymbols(panel("settings_note_precision_panel")) ==
               std::vector<std::string>({"settings_note_precision_loose",
                   "settings_note_precision_default", "settings_note_precision_precise"}));
    for (const auto& root : roots) {
      ScreenFacts facts;
      if (ReadScreenFacts(root, &facts) && facts.name == screen("settings_note_precision_screen"))
        CHECK_TRUE(facts.back == screen("settings_tracks_screen"));
      if (root.kids.size() < 3 || root.kids[1].text != "UIPanel") continue;
      if (root.kids[2].text == panel("settings_tracks_panel"))
        CHECK_TRUE(HasSymbol(root, screen("settings_note_precision_screen")));
      if (root.kids[2].text == panel("settings_gameplay_panel"))
        CHECK_TRUE(HasSymbol(root, screen("settings_tracks_screen")));
      if (root.kids[2].text != panel("settings_note_precision_panel")) continue;
      CHECK_FALSE(HasText(root, kProviderQuery));
      for (const auto mode : {"loose", "default", "precise"}) {
        CHECK_TRUE(HasText(root, std::string("rbbz-settings/set/gameplay.note_precision/t:") + mode));
        CHECK_TRUE(HasText(root, std::string("rbbz-settings/snapshot/gameplay.note_precision/t:") + mode));
      }
    }
  }
  CHECK_TRUE(std::ranges::find(screens, "settings_note_precision_screen") != screens.end());
}

void TestUltimateTrialDispatchIsCommitGuarded() {
  BeginCase("Ultimate trial assignment follows a successful menu commit for only its selected row");
  const auto roots = DefinitionRoots();
  const dtb::Node* menu = nullptr;
  const dtb::Node* pause = nullptr;
  for (const dtb::Node& root : roots) {
    if (root.tag != dtb::kCommand || root.kids.size() < 3 ||
        root.kids[2].tag != dtb::kSymbol) continue;
    if (root.kids[2].text == "settings_tracks_panel") menu = &root;
    if (root.kids[2].text == "settings_tracks_pause_panel") pause = &root;
  }
  CHECK_TRUE(menu != nullptr);
  CHECK_TRUE(pause != nullptr);
  if (!menu || !pause) return;

  std::vector<const dtb::Node*> methods;
  CollectMembers(*menu, "apply_ultimate_value", &methods);
  CHECK_EQ(methods.size(), 1u);
  if (methods.empty()) return;
  CHECK_TRUE(HasText(*methods.front(), "rbbz-settings/ultimate/trial-enabled"));
  CHECK_TRUE(HasText(*methods.front(), "rbbz-settings/ultimate/value/gameplay.gems"));
  CHECK_FALSE(HasText(*methods.front(), "rbbz-settings/ultimate/value/gameplay.precision_mode"));
  CHECK_FALSE(HasText(*methods.front(), "rbbz-settings/ultimate/value/gameplay.game_speed"));
  methods.clear();
  CollectMembers(*pause, "apply_ultimate_value", &methods);
  CHECK_TRUE(methods.empty());
  CHECK_FALSE(HasText(*pause, "rbbz-settings/ultimate/trial-enabled"));

  // The installed provider polls Gold Star Progress from a score callback. A paused song may
  // trial that assignment after commit; scene construction and Game Speed stay out of this path.
  const dtb::Node* pause_hud = nullptr;
  for (const dtb::Node& root : roots) {
    if (root.tag == dtb::kCommand && root.kids.size() >= 3 &&
        root.kids[2].tag == dtb::kSymbol &&
        root.kids[2].text == "settings_hud_score_pause_panel") pause_hud = &root;
  }
  CHECK_TRUE(pause_hud != nullptr);
  if (pause_hud) {
    CHECK_TRUE(HasText(*pause_hud, "rbbz-ultimate/hud-live"));
    CHECK_TRUE(HasSymbol(*pause_hud, "rbbz_refresh_ultimate_hud"));
    CHECK_TRUE(HasText(*pause_hud, "rbbz-ultimate/hud-applied/interface.goldprogress"));
    CHECK_TRUE(HasText(*pause_hud, "rbbz-ultimate/hud-applied/interface.show_pb"));
    methods.clear();
    CollectMembers(*pause_hud, "apply_ultimate_value", &methods);
    CHECK_EQ(methods.size(), 1u);
    if (!methods.empty()) {
      CHECK_TRUE(HasText(*methods.front(), "rbbz-settings/ultimate/trial-enabled"));
      CHECK_TRUE(HasText(*methods.front(), "rbbz-settings/ultimate/value/interface.goldprogress"));
      CHECK_FALSE(HasText(*methods.front(), "rbbz-settings/ultimate/value/interface.hide_hud"));
      CHECK_FALSE(HasText(*methods.front(), "rbbz-settings/ultimate/value/interface.progressbar"));
    }
  }
  CHECK_TRUE(HelpTextFor("settings_hud_timer_next_song") ==
             HelpTextFor("settings_hud_timer") + " - Applies on the next song you play");
  CHECK_TRUE(HelpTextFor("settings_hud_gold_next_song").empty());
  CHECK_TRUE(HelpTextFor("settings_camera_next_song") == "Applies on the next song you play");
  CHECK_TRUE(HelpTextFor("settings_hud_pb_next_selection") == "Applies on the next song pick");

  std::vector<const dtb::Node*> select_members;
  CollectMembers(*menu, "select_row", &select_members);
  CHECK_EQ(select_members.size(), 1u);
  if (select_members.empty()) return;
  std::vector<const dtb::Node*> tables;
  CollectRowTables(*select_members.front(), &tables);
  CHECK_EQ(tables.size(), 1u);
  if (tables.empty()) return;
  const dtb::Node* gem_case = nullptr;
  for (const dtb::Node& candidate : tables.front()->kids) {
    if (candidate.tag == dtb::kArray && !candidate.kids.empty() &&
        candidate.kids.front().tag == dtb::kSymbol &&
        candidate.kids.front().text == "settings_gems_default") gem_case = &candidate;
  }
  CHECK_TRUE(gem_case != nullptr);
  if (!gem_case) return;
  bool guarded_success = false;
  std::vector<const dtb::Node*> stack{gem_case};
  while (!stack.empty()) {
    const dtb::Node* node = stack.back();
    stack.pop_back();
    if (node->tag == dtb::kCommand && node->kids.size() == 4 &&
        node->kids[0].tag == dtb::kSymbol && node->kids[0].text == "if_else" &&
        HasText(node->kids[1], "rbbz-settings/snapshot/commit.ok/b:1")) {
      guarded_success = HasText(node->kids[2], "apply_ultimate_value") &&
                        !HasText(node->kids[3], "apply_ultimate_value");
    }
    for (const dtb::Node& kid : node->kids) stack.push_back(&kid);
  }
  CHECK_TRUE(guarded_success);
}

}  // namespace

int main(int argc, char** argv) {
  if (argc >= 3 && std::strcmp(argv[1], "emit-def") == 0) {
    return EmitDef(argv[2]);
  }
  if (argc >= 4 && std::strcmp(argv[1], "emit-append") == 0) {
    return EmitAppend(argv[2], argv[3]);
  }
  if (argc >= 4 && std::strcmp(argv[1], "emit-ui") == 0) {
    return EmitUi(argv[2], argv[3]);
  }
  if (argc >= 4 &&
      (std::strcmp(argv[1], "emit-splash") == 0 || std::strcmp(argv[1], "emit-pause") == 0)) {
    return EmitReroute(argv[1], argv[2], argv[3]);
  }
  if (argc >= 4 && std::strcmp(argv[1], "emit-locale") == 0) {
    return EmitLocale(argv[2], argv[3]);
  }
  if (argc >= 3 && std::strcmp(argv[1], "dump-def") == 0) {
    return DumpDef(argv[2]);
  }
  if (argc >= 3 && std::strcmp(argv[1], "dump-record") == 0) {
    return DumpRecord(argv[2], argc >= 4 ? argv[3] : nullptr);
  }

  TestDefinitionRoundTrip();
  TestMergedRootShape();
  TestListOwnership();
  TestScreenBackTargets();
  TestScreenBackgroundLights();
  TestRequestPathsParse();
  TestPanelLoadEdit();
  TestPanelEnterAppend();
  TestNativeAudioOrganization();
  TestAudioRoute();
  TestSplashReroute();
  TestPlayCurrentSongRow();
  TestDownloadContentRow();
  TestDownloadContentVisibilityAndNoDlc();
  TestRhythmVerseRows();
  TestRhythmVerseRow();
  TestMainMenuOrder();
  TestPauseReroute();
  TestInSongContext();
  TestPauseMergeEdits();
  TestRerouteRefusesWithoutTheCase();
  TestDoTakesStatementsDirectly();
  TestLocaleEntry();
  TestEveryFillPlacesTheSelection();
  TestEveryDestinationExists();
  TestButtonTableIsOneSwitch();
  TestSelectAdvancesAndWraps();
  TestDisplayConfirmation();
  TestRestartPromptOnlyOnLeave();
  TestRestartPromptLeavesTheSurface();
  TestManualRestartPrompt();
  TestInvertedBoolRow();
  TestProviderRowRemoval();
  TestHideMobileExit();
  TestRendererRowVisibility();
  TestHiddenDisplayGroup();
  TestAntiAliasingSelect();
  TestMobileVideoModeRows();
  TestDesktopDynamicResolutionRows();
  TestResolutionProfileRows();
  TestScreenBindingRows();
  TestLiveBindingText();
  TestInterfaceMappingTreeAfterP3();
  TestGameplayMappingTreeAfterP4();
  TestLocaleFormatReplacement();
  TestLabels();
  TestSettingsLocaleLabels();
  TestHelpTextLimits();
  TestHelpEventsInTheDefinition();
  TestHelpTopicsResolve();
  TestConfirmationPagesAreCaptionFree();
  TestSaveErrorSaysWhy();
  TestHudShapeAndVisibilityLabels();
  TestShowHeadersRow();
  TestSettingsLabelsRow();
  TestMusicNavigationSurface();
  TestFeatureTreeAndRestoreProfiles();
  TestUnlockPowerupsSurface();
  TestNotePrecisionSubmenu();
  TestLaunchSurface();
  TestLoadGuardSurface();
  TestAchievementActionWording();
  TestAchievementGrantAfterConfirmation();
  TestControllerLayoutCatalogPage();
  TestUltimateTrialDispatchIsCommitGuarded();
  return Finish();
}
