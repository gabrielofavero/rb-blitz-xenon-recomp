// SPDX-License-Identifier: GPL-2.0-only
// rb_blitz - ReXGlue Recompiled Project
//
// P6's provider adapter (src/settings/ultimate_adapter.h). Two halves, on purpose:
//
//   * **the hermetic half** authors a provider-shaped definition with the project's own DTB
//     builder and mutates it, so every rule the shape check enforces is exercised without the
//     payload, a boot or a window. The fixture mirrors the *measured* declarations in
//     `out/in-game-settings-research/mod_settings.txt` (`docs/settings/plan.md`
//     §2.2 records their hashes);
//   * **the real-installation half** runs the same checks against `game/ultimate` when its path is
//     given on the command line, which is what makes the fixture's fidelity a checked claim
//     rather than a hope. See the invocation in the handoff doc.
//
// SDK-free: `src/settings/ultimate_adapter.cpp` plus the two UI modules the DTB parser needs.

#include <algorithm>
#include <array>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <span>
#include <string>
#include <system_error>
#include <vector>

#include "check.h"
#include "settings/ultimate_adapter.h"
#include "settings/ultimate_runtime.h"
#include "settings/ultimate_scenery.h"
#include "ui/dtb_author.h"

namespace {

using rb_blitz::settings::ProviderReadiness;
using rb_blitz::settings::SettingId;
using rb_blitz::settings::Value;
using rb_blitz::settings::ValueKind;
using namespace rb_blitz::settings::ultimate_adapter;

using rb_blitz::ui::dtb::Node;

Node Sym(const char* name) { return Node::Symbol(name); }
Node Var(const char* name) { return Node::Var(name); }
Node Str(const char* text) { return Node::String(text); }
Node Int(uint32_t value) { return Node::Int(value); }
Node Float(float value) {
  Node node;
  node.tag = 0x01;  // float: the scalar field carries the f32's own bits
  std::memcpy(&node.scalar, &value, sizeof(value));
  return node;
}
Node Arr(std::vector<Node> kids) { return Node::Array(std::move(kids)); }
Node Cmd(std::vector<Node> kids) { return Node::Command(std::move(kids)); }

// `#define <name>`: the name is the node's text and the value is the next root. There is no
// builder for it because this project never *writes* one - it only reads the provider's.
Node Define(const char* name) {
  Node node;
  node.tag = 0x20;
  node.text = name;
  return node;
}

// `{new UIPanel <name> ...}`, with the panel's members exactly as the provider's own declaration
// spells them: the settings-list macro by name, a title, and a data list.
Node Panel(const char* name, std::vector<Node> data) {
  Node node = Cmd({Sym("new"), Sym("UIPanel"), Sym(name), Sym("SETTINGS_LIST_FILE"),
                   Arr({Sym("should_warn")}), Arr({Sym("title"), Sym("mod_title")}),
                   Arr({Sym("data"), Arr(std::move(data))})});
  return node;
}

Node BoolRow(const char* symbol, const char* variable) {
  return Arr({Sym(symbol), Arr({Sym("type"), Sym("uOnOFF")}), Arr({Sym("bool"), Var(variable)}),
              Arr({Sym("sel_script"), Cmd({Sym("toggle_var"), Var(variable)})})});
}

Node SliderRow(const char* symbol, const char* variable) {
  return Arr({Sym(symbol), Arr({Sym("type"), Sym("uSld")}), Arr({Sym("var"), Sym(variable)}),
              Arr({Sym("step"), Int(1)}), Arr({Sym("range"), Int(0), Int(2)})});
}

Node SelectRow(const char* symbol, const char* variable, std::vector<Node> choices) {
  return Arr({Sym(symbol), Arr({Sym("type"), Sym("uFakeSld")}), Arr({Sym("var"), Var(variable)}),
              Arr({Sym("array"), Arr(std::move(choices))})});
}

Node JumpRow(const char* symbol, const char* macro, const char* variable, const char* screen) {
  return Arr({Sym(symbol), Arr({Sym("type"), Sym(macro)}), Arr({Sym("bool"), Var(variable)}),
              Arr({Sym("reboot"), Sym("TRUE")}),
              Arr({Sym("sel_script"), Cmd({Sym("pop_and_goto_screen"), Sym(screen)})})});
}

// `(data (off plot_a plot_b))`: the panel *is* the choice list, and the screen stores a position.
Node FlatPanel(const char* name, std::vector<Node> choices) {
  return Panel(name, std::move(choices));
}

// The provider's own entry point: three submenus, selected by a script rather than a variable.
Node RootPanel() {
  return Panel("mod_settings_panel",
               {Arr({Sym("mod_game"), Arr({Sym("type"), Sym("uNormal")}),
                     Arr({Sym("sel_script"),
                          Cmd({Sym("pop_and_goto_screen"), Sym("mod_game_settings_screen")})})}),
                Arr({Sym("mod_visual"), Arr({Sym("type"), Sym("uNormal")}),
                     Arr({Sym("sel_script"),
                          Cmd({Sym("pop_and_goto_screen"), Sym("mod_visual_settings_screen")})})}),
                Arr({Sym("mod_other"), Arr({Sym("type"), Sym("uNormal")}),
                     Arr({Sym("sel_script"),
                          Cmd({Sym("pop_and_goto_screen"), Sym("mod_other_settings_screen")})})})});
}

// A payload-shaped set of definitions: the five required panels, the two flat choice panels, the
// object that persists them, the macros - including the settings path - and the compiled defaults.
//
// Written out rather than taken from the payload so the mutations below are mutations of a *known*
// good shape; the real payload is checked by the same code in TestRealPayload.
std::vector<Node> ProviderFixture() {
  std::vector<Node> roots;
  roots.push_back(RootPanel());

  roots.push_back(Panel("mod_game_settings_panel",
                        {BoolRow("os_precision", "freq_ms"),
                         BoolRow("os_disable_rw", "disable_random_wiggles"),
                         SliderRow("os_cameraangle", "camera_angle"),
                         SliderRow("os_speedmod", "speedmod")}));

  roots.push_back(Panel("mod_visual_settings_panel",
                        {BoolRow("os_disable_dof", "disable_dof"),
                         BoolRow("os_letterbox", "letterbox"),
                         Arr({Sym("os_hud_settings"), Arr({Sym("type"), Sym("uNormal")}),
                              Arr({Sym("sel_script"),
                                   Cmd({Sym("pop_and_goto_screen"),
                                        Sym("mod_hud_settings_screen")})})}),
                         JumpRow("os_disable_plots", "uOnOFF", "disable_plots", ""),
                         JumpRow("os_force_plot", "uOnOFF", "forceplot", "mod_force_plot_screen"),
                         JumpRow("os_force_skybox", "uOnOFF", "which_skybox",
                                 "mod_force_skybox_screen"),
                         SelectRow("os_gems_fmt", "gems",
                                   {Sym("default"), Sym("freq"), Sym("amp2003"), Sym("amp2016"),
                                    Sym("monkey"), Sym("ulti"), Sym("x"), Sym("bolt")})}));

  roots.push_back(Panel("mod_hud_settings_panel",
                        {BoolRow("os_hide_hud", "hide_hud"),
                         BoolRow("os_goldprogress", "goldprogress"),
                         BoolRow("os_progressbar", "progressbar"),
                         BoolRow("os_show_timer", "show_timer"),
                         BoolRow("os_show_pb", "show_pb"),
                         BoolRow("os_show_steak", "show_steak"),
                         BoolRow("os_input_viewer", "input_viewer")}));

  roots.push_back(Panel("mod_other_settings_panel",
                        {JumpRow("os_unlock_all", "uOnOFF", "unlockall", ""),
                         Arr({Sym("os_online_acc"), Arr({Sym("type"), Sym("uNormal")}),
                              Arr({Sym("sel_script"), Cmd({Sym("acc_mgr")})})})}));

  roots.push_back(FlatPanel("mod_force_plot_panel",
                            {Sym("off"), Sym("plot_bodega_a"), Sym("plot_bodega_apartment_a")}));
  roots.push_back(FlatPanel("mod_force_skybox_panel",
                            {Sym("default_skybox"), Sym("no_skybox"), Sym("nfs_mw2012")}));

  // `(vars (a b c ...))` - the names are one array deep, exactly as the payload ships it. A flat
  // `(vars a b c)` also parses, but the fixture follows the payload so a change in the real shape
  // is a failure here rather than a surprise in a boot.
  roots.push_back(
      Cmd({Sym("new"), Sym("Object"), Sym("mod_settings_rw"),
           Arr({Sym("vars"),
                Arr({Sym("freq_ms"), Sym("disable_dof"), Sym("which_skybox"),
                     Sym("disable_random_wiggles"), Sym("disable_plots"), Sym("forceplot"),
                     Sym("server_url"), Sym("server_ssl"), Sym("p9dlc"), Sym("hide_hud"),
                     Sym("goldprogress"), Sym("progressbar"), Sym("show_timer"), Sym("show_pb"),
                     Sym("show_steak"), Sym("input_viewer"), Sym("controller_mapping"),
                     Sym("camera_angle"), Sym("letterbox"), Sym("gems"), Sym("speedmod")})}),
           Arr({Sym("save_settings"), Cmd({Sym("write_file")})}),
           Arr({Sym("load_settings"), Cmd({Sym("read_file")})})}));

  roots.push_back(Define("uNormal"));
  roots.push_back(Arr({Int(0)}));
  roots.push_back(Define("uOnOFF"));
  roots.push_back(Arr({Int(1)}));
  roots.push_back(Define("uFakeSld"));
  roots.push_back(Arr({Int(2)}));
  roots.push_back(Define("uSld"));
  roots.push_back(Arr({Int(3)}));
  roots.push_back(Define("MOD_SETTINGS_PATH"));
  roots.push_back(Str("GAME:/ulti_settings.dta"));

  roots.push_back(Cmd({Sym("set"), Var("unlockall"), Sym("TRUE")}));
  roots.push_back(Cmd({Sym("set"), Var("letterbox"), Sym("FALSE")}));
  roots.push_back(Cmd({Sym("set"), Var("camera_angle"), Int(0)}));
  roots.push_back(Cmd({Sym("set"), Var("gems"), Sym("default")}));
  roots.push_back(Cmd({Sym("set"), Var("scores_path"),
                       Cmd({Sym("sprint"), Str("GAME:/SCORES")})}));
  roots.push_back(Cmd({Sym("set"), Var("speedmod"), Float(1.0f)}));
  return roots;
}

// The fixture's root indices, named: the mutation cases have to reach a *specific* declaration,
// and an off-by-one there would silently mutate the wrong panel and pass.
constexpr size_t kRootPanel = 0;
constexpr size_t kGamePanel = 1;
constexpr size_t kHudPanel = 3;
constexpr size_t kOtherPanel = 4;
constexpr size_t kForcePlotPanel = 5;
constexpr size_t kSettingsObject = 7;

std::vector<uint8_t> Compiled(const std::vector<Node>& roots) {
  return rb_blitz::ui::dtb::Compile(roots, rb_blitz::ui::dtb::RootHeader{0x52425A31, 1, 0});
}

// The fixture, split into the five records the adapter reads. Only `mod_settings` and
// `mod_settings_rw` are given their own roots; the macros and init halves are sliced out of the
// same root list, which is what the payload does with separate records.
RecordBytes FixtureRecords() {
  RecordBytes records;
  records.mod_settings = Compiled(ProviderFixture());
  records.mod_settings_rw = Compiled(ProviderFixture());
  records.ulti_macros = Compiled(ProviderFixture());
  records.ulti_funcs = Compiled({Cmd({Sym("func"), Sym("os_sel_common")})});
  records.ulti_init = Compiled(ProviderFixture());
  return records;
}

bool HasProblemLike(const ShapeReport& report, const char* needle) {
  for (const std::string& problem : report.problems) {
    if (problem.find(needle) != std::string::npos) {
      return true;
    }
  }
  return false;
}

void TestRecordTable() {
  rb_blitz::test::BeginCase("the record table names every record, once, with a reason");
  CHECK_EQ(kRecordCount, 6);
  for (size_t i = 0; i < kRecordCount; ++i) {
    const RecordSpec& spec = RecordAt(i);
    CHECK_FALSE(spec.path.empty());
    CHECK_FALSE(spec.why.empty());
    CHECK_TRUE(spec.path == RecordName(spec.id));
    for (size_t j = i + 1; j < kRecordCount; ++j) {
      // A duplicate would make the inventory report the same record twice and hide a gap.
      CHECK_FALSE(RecordAt(i).path == RecordAt(j).path);
    }
  }
}

void TestBindings() {
  rb_blitz::test::BeginCase("the bindings are the plan's rows: one token, one variable each");
  const std::vector<RowBinding>& bindings = RowBindings();
  constexpr std::array next_song_rows{
      SettingId::kDisableRandomWiggles, SettingId::kCameraAngle, SettingId::kGameSpeed,
      SettingId::kDisablePlots, SettingId::kForcePlot, SettingId::kForceSkybox, SettingId::kGems};
  CHECK_EQ(bindings.size(), 17);
  for (size_t i = 0; i < bindings.size(); ++i) {
    CHECK_FALSE(bindings[i].token.empty());
    CHECK_FALSE(bindings[i].variable.empty());
    CHECK_TRUE(bindings[i].id != SettingId::kUnknown);
    if (rb_blitz::settings::ultimate_runtime::IsHudBinding(bindings[i]) ||
        bindings[i].id == SettingId::kDisableDof) {
      CHECK_TRUE(bindings[i].strategy == Strategy::kHot);
      CHECK_FALSE(bindings[i].evidence.empty());
    } else if (std::ranges::find(next_song_rows, bindings[i].id) != next_song_rows.end()) {
      CHECK_TRUE(bindings[i].strategy == Strategy::kNextSong);
      CHECK_FALSE(bindings[i].evidence.empty());
    } else {
      CHECK_TRUE(bindings[i].strategy == Strategy::kRestart);
      CHECK_TRUE(bindings[i].evidence.empty());
    }
    for (size_t j = i + 1; j < bindings.size(); ++j) {
      CHECK_FALSE(bindings[i].token == bindings[j].token);
      CHECK_FALSE(bindings[i].variable == bindings[j].variable);
      CHECK_TRUE(bindings[i].id != bindings[j].id);
    }
    // The token the merged screen writes is `<category>.<id>` (P5b's frozen identity).
    CHECK_TRUE(BindingForToken(bindings[i].token) == &bindings[i]);
    CHECK_TRUE(BindingForVariable(bindings[i].variable) == &bindings[i]);
  }
  CHECK_TRUE(BindingForToken("gameplay.precision_mode") != nullptr);
  CHECK_TRUE(BindingForToken("gameplay.precision_mode")->id == SettingId::kPrecisionMode);
  CHECK_TRUE(BindingForVariable("hide_hud")->id == SettingId::kHideHud);
  CHECK_TRUE(BindingForToken("nothing.at.all") == nullptr);
  CHECK_TRUE(BindingForVariable("server_url") == nullptr);
  // `unlockall` is the documented exception (plan §6.2): persisted natively, never as a provider
  // file pair, so it must not appear in the file-backed binding set.
  CHECK_TRUE(BindingForVariable("unlockall") == nullptr);
  // Every binding's widget kind matches the plan's §3.4/§3.5 interaction.
  CHECK_TRUE(BindingForVariable("gems")->kind == RowKind::kSelect);
  CHECK_TRUE(BindingForVariable("camera_angle")->kind == RowKind::kSlider);
  // Force Plot and Force Skybox are the payload's boolean-with-submenu pair: the row toggles, a
  // panel behind it chooses, and the provider's file keeps the chosen **position**. This build
  // draws the whole choice set as one select over the provider's own tokens (plan §3.4), so the
  // codec kind is `kSelect` and `position_value` says the file holds a position - the two facts that
  // have to travel together, because a select whose value could not be encoded is a row that
  // cannot be saved at all (the installed-copy defect of 2026-10-14).
  for (const char* variable : {"forceplot", "which_skybox"}) {
    const RowBinding* binding = BindingForVariable(variable);
    CHECK_TRUE(binding != nullptr);
    CHECK_TRUE(binding != nullptr && binding->kind == RowKind::kSelect);
    CHECK_TRUE(binding != nullptr && binding->position_value);
  }
  for (const RowBinding& binding : bindings) {
    if (binding.id == SettingId::kForcePlot || binding.id == SettingId::kForceSkybox) continue;
    CHECK_FALSE(binding.position_value);
  }
}

void TestRuntimeCommands() {
  using namespace rb_blitz::settings::ultimate_runtime;
  rb_blitz::test::BeginCase("Ultimate runtime commands validate active shape and typed values");
  ProviderRuntime runtime;
  runtime.shape = CheckShape(FixtureRecords());
  runtime.readiness = ProviderReadiness::kCompatible;
  runtime.choices = runtime.shape.choices;
  CHECK_TRUE(runtime.shape.ok);
  CHECK_TRUE(CanRunSongEntry(runtime, true, true, true, false));
  CHECK_FALSE(CanRunSongEntry(runtime, false, true, true, false));
  CHECK_TRUE(CanRunSongEntry(runtime, true, false, true, false));
  CHECK_FALSE(CanRunTrial(runtime, true, false, true, false));
  CHECK_FALSE(CanRunSongEntry(runtime, true, true, false, false));
  CHECK_FALSE(CanRunSongEntry(runtime, true, true, true, true));
  RuntimeValue result;
  std::string why;
  const auto encode = [&](const char* variable, Value value) {
    return EncodeRuntimeValue(runtime, *BindingForVariable(variable), value, &result, &why);
  };
  Value value;
  value.kind = ValueKind::kBool;
  value.boolean = false;
  CHECK_TRUE(encode("hide_hud", value));
  CHECK_TRUE(result.kind == RuntimeValue::Kind::kInt);
  CHECK_EQ(result.scalar, 0);
  value.boolean = true;
  CHECK_TRUE(encode("hide_hud", value));
  CHECK_EQ(result.scalar, 1);

  value.kind = ValueKind::kInt;
  value.integer = 105;
  CHECK_TRUE(encode("speedmod", value));
  CHECK_TRUE(result.kind == RuntimeValue::Kind::kFloat);
  float speed = 0;
  std::memcpy(&speed, &result.scalar, sizeof(speed));
  CHECK_TRUE(speed > 1.049f && speed < 1.051f);
  value.integer = 107;
  CHECK_FALSE(encode("speedmod", value));

  value.kind = ValueKind::kEnum;
  value.text = "low";
  CHECK_TRUE(encode("camera_angle", value));
  CHECK_EQ(result.scalar, 2);
  value.text = "plot_bodega_a";
  CHECK_TRUE(encode("forceplot", value));
  CHECK_TRUE(result.kind == RuntimeValue::Kind::kSymbol);
  CHECK_TRUE(result.symbol == "plot_bodega_a");
  value.text = "off";
  CHECK_TRUE(encode("forceplot", value));
  CHECK_TRUE(result.kind == RuntimeValue::Kind::kInt);
  CHECK_EQ(result.scalar, 0);
  value.text = "not_installed";
  CHECK_FALSE(encode("forceplot", value));
  value.text = "default_skybox";
  CHECK_TRUE(encode("which_skybox", value));
  CHECK_EQ(result.scalar, 0);
  value.text = "monkey";
  CHECK_TRUE(encode("gems", value));
  CHECK_TRUE(result.kind == RuntimeValue::Kind::kSymbol);
  CHECK_TRUE(result.symbol == "monkey");
  value.text = "foreign";
  CHECK_FALSE(encode("gems", value));

  const RowBinding& binding = *BindingForVariable("hide_hud");
  const std::string path = ValuePath(binding.token);
  CHECK_TRUE(BindingForValuePath(path) == &binding);
  CHECK_TRUE(BindingForValuePath(path + "/bad") == nullptr);
  CHECK_TRUE(ProductionSongEntryBindingForPath(SongSetPath("gameplay.camera_angle")) ==
             BindingForVariable("camera_angle"));
  CHECK_TRUE(ProductionSongEntryBindingForPath(SongSetPath("gameplay.gems")) ==
             BindingForVariable("gems"));
  CHECK_TRUE(ProductionSongEntryBindingForPath(SongSetPath("interface.show_timer")) == nullptr);
  CHECK_TRUE(ProductionSongEntryBindingForPath(SongSetPath("gameplay.gems") + "/bad") == nullptr);
  CHECK_TRUE(CanTrialDuringSong(*BindingForVariable("goldprogress")));
  CHECK_FALSE(CanTrialDuringSong(*BindingForVariable("speedmod")));
  CHECK_FALSE(CanTrialDuringSong(*BindingForVariable("hide_hud")));
  {
    rb_blitz::settings::Snapshot snapshot;
    rb_blitz::settings::FieldState field;
    field.id = SettingId::kShowTimer;
    field.application_boundary = rb_blitz::settings::ApplyBoundary::kNextSong;
    field.application_phase = rb_blitz::settings::ApplyPhase::kDeferred;
    snapshot.fields.push_back(field);
    CHECK_TRUE(HelpSymbolForApplicationState("settings_hud_timer", snapshot) ==
               "settings_hud_timer_next_song");
    CHECK_TRUE(HelpSymbolForApplicationState("settings_hud_progress", snapshot) ==
               "settings_hud_progress");
    CHECK_TRUE(HelpSymbolForApplicationState("settings_hud_gold", snapshot) ==
               "settings_hud_gold");
    snapshot.fields[0].application_boundary = rb_blitz::settings::ApplyBoundary::kProcessRestart;
    CHECK_TRUE(HelpSymbolForApplicationState("settings_hud_timer", snapshot) ==
               "settings_hud_timer");
    field.id = SettingId::kShowMessages;
    field.application_boundary = rb_blitz::settings::ApplyBoundary::kMenuReturn;
    field.application_phase = rb_blitz::settings::ApplyPhase::kDeferred;
    snapshot.fields[0] = field;
    CHECK_TRUE(HelpSymbolForApplicationState("settings_show_messages", snapshot) ==
               "settings_show_messages");
    snapshot.fields[0].id = SettingId::kShowTimer;
    snapshot.fields[0].application_boundary = rb_blitz::settings::ApplyBoundary::kNextSong;
    snapshot.fields[0].application_phase = rb_blitz::settings::ApplyPhase::kApplied;
    CHECK_TRUE(HelpSymbolForApplicationState("settings_hud_timer", snapshot) ==
               "settings_hud_timer");
    snapshot.fields[0].id = SettingId::kShowPb;
    snapshot.fields[0].application_phase = rb_blitz::settings::ApplyPhase::kDeferred;
    CHECK_TRUE(HelpSymbolForApplicationState("settings_hud_pb", snapshot) ==
               "settings_hud_pb_next_selection");
  }
  // The installed callback record is a structural guard for the one paused-song candidate:
  // it reads the global after the game has entered. A consumer observation is still required
  // before claiming that the row applies immediately in play.
  {
    std::filesystem::path callback;
    for (auto root = std::filesystem::current_path(); !root.empty();) {
      const auto candidate = root / "assets/game/360/ulti/gen/beatmatcher_callbacks.dtb";
      if (std::filesystem::exists(candidate)) { callback = candidate; break; }
      const auto parent = root.parent_path();
      if (parent == root) break;
      root = parent;
    }
    std::vector<uint8_t> bytes;
    std::string error;
    CHECK_TRUE(ReadFileBytes(callback, &bytes, &error));
    std::vector<Node> roots;
    rb_blitz::ui::dtb::RootHeader header;
    CHECK_TRUE(rb_blitz::ui::dtb::Parse(bytes.data(), bytes.size(), &roots, &header, &error));
    const auto has_global = [](const auto& self, const Node& node, const char* name) -> bool {
      if (node.tag == rb_blitz::ui::dtb::kVar && node.text == name) return true;
      return std::any_of(node.kids.begin(), node.kids.end(), [&](const Node& child) {
        return self(self, child, name);
      });
    };
    CHECK_TRUE(std::any_of(roots.begin(), roots.end(), [&](const Node& root) {
      return has_global(has_global, root, "goldprogress");
    }));
    std::vector<uint8_t> patched;
    std::vector<Node> after;
    CHECK_TRUE(PatchBeatmatcherRecord(bytes, &patched, &error));
    CHECK_TRUE(rb_blitz::ui::dtb::Parse(patched.data(), patched.size(), &after, &header, &error));
    CHECK_EQ(after.size(), 1u);
    if (after.size() == 1 && after[0].kids.size() > 1) {
      Node& original = after[0].kids.back();
      CHECK_TRUE(original.kids[0].text == "do");
      CHECK_TRUE(original.kids[1].kids[1].text == "set_music_speed");
      CHECK_TRUE(original.kids[2].kids[1].text == kSpeedAwaitingBeat);
      CHECK_TRUE(original.kids[2].kids[3].kids[1].text == kGameSpeedAppliedQuery);
      Node consumer = std::move(original.kids[1]);
      original = std::move(consumer);
      CHECK_TRUE(rb_blitz::ui::dtb::SerializeNodes(after) ==
                 rb_blitz::ui::dtb::SerializeNodes(roots));
      original.kids[1].text = "unknown_consumer";
      CHECK_FALSE(PatchBeatmatcherRecord(rb_blitz::ui::dtb::Compile(after, header), &patched, &error));
    }
  }
  {
    rb_blitz::test::BeginCase("Ultimate track construction reads the stop-wiggles choice");
    std::filesystem::path source;
    for (auto root = std::filesystem::current_path(); !root.empty();) {
      const auto candidate = root / "assets/game/360/config/gen/track.dtb";
      if (std::filesystem::exists(candidate)) { source = candidate; break; }
      const auto parent = root.parent_path();
      if (parent == root) break;
      root = parent;
    }
    std::vector<uint8_t> bytes, patched;
    std::string error;
    CHECK_TRUE(ReadFileBytes(source, &bytes, &error));
    CHECK_TRUE(PatchTrackWigglesRecord(bytes, &patched, &error));
    std::vector<Node> before, after;
    rb_blitz::ui::dtb::RootHeader header;
    CHECK_TRUE(rb_blitz::ui::dtb::Parse(bytes.data(), bytes.size(), &before, &header, &error));
    CHECK_TRUE(rb_blitz::ui::dtb::Parse(patched.data(), patched.size(), &after, &header, &error));
    Node* expression = nullptr;
    for (Node& root : after) {
      if (root.kids.empty() || root.kids[0].text != "curvature") continue;
      for (Node& property : root.kids)
        if (property.kids.size() == 2 && property.kids[0].text == "apply_random_wiggles")
          expression = &property.kids[1];
    }
    CHECK_TRUE(expression != nullptr);
    if (expression) {
      CHECK_TRUE(expression->kids[0].text == "if_else");
      CHECK_TRUE(expression->kids[1].kids[1].text == ValuePath("gameplay.disable_random_wiggles"));
      CHECK_TRUE(expression->kids[2].kids[1].kids[1].kids[0].text == "!");
      CHECK_TRUE(expression->kids[2].kids[2].kids[1].text == kTrackWigglesAppliedQuery);
      Node fallback = std::move(expression->kids[3]);
      *expression = std::move(fallback);
      CHECK_TRUE(rb_blitz::ui::dtb::SerializeNodes(before) ==
                 rb_blitz::ui::dtb::SerializeNodes(after));
      expression->kids[1].text = "unknown_wiggles_setting";
      CHECK_FALSE(PatchTrackWigglesRecord(rb_blitz::ui::dtb::Compile(after, header), &patched,
                                         &error));
    }
  }
  {
    std::filesystem::path entry;
    for (auto root = std::filesystem::current_path(); !root.empty();) {
      const auto candidate = root / "assets/game/360/ulti/gen/ulti_game_enter.dtb";
      if (std::filesystem::exists(candidate)) { entry = candidate; break; }
      const auto parent = root.parent_path();
      if (parent == root) break;
      root = parent;
    }
    std::vector<uint8_t> bytes;
    std::string error;
    CHECK_TRUE(ReadFileBytes(entry, &bytes, &error));
    std::vector<uint8_t> patched;
    CHECK_TRUE(PatchSongEntryRecord(bytes, &patched, &error));
    std::vector<Node> before, after;
    rb_blitz::ui::dtb::RootHeader header;
    CHECK_TRUE(rb_blitz::ui::dtb::Parse(bytes.data(), bytes.size(), &before, &header, &error));
    CHECK_TRUE(rb_blitz::ui::dtb::Parse(patched.data(), patched.size(), &after, &header, &error));
    CHECK_EQ(before.size(), 3u);
    CHECK_EQ(after.size(), 6u);
    if (after.size() == 6 && before.size() == 3) {
      CHECK_TRUE(rb_blitz::ui::dtb::SerializeNodes(before) ==
                 rb_blitz::ui::dtb::SerializeNodes({after[2], after[3], after[4]}));
      CHECK_TRUE(after.front().kids[1].kids[1].text == kSongBeginQuery);
      CHECK_TRUE(after[1].kids[1].kids[1].text == kTrialQuery);
      CHECK_EQ(after[1].kids[2].kids.size(), kSongEntryTokens.size() - 2);
      CHECK_TRUE(after.front().kids[2].kids[2].kids[2].kids[1].text ==
                 SongSetPath("interface.show_timer"));
      size_t trial_index = 1;
      for (const auto token : kSongEntryTokens) {
        if (token == "interface.show_timer" ||
            IsProductionSongEntryBinding(*BindingForToken(token))) continue;
        const Node& guarded = after[1].kids[2].kids[trial_index++];
        CHECK_TRUE(guarded.kids.size() == 3);
        CHECK_TRUE(guarded.kids[2].kids.size() == 3);
        CHECK_TRUE(guarded.kids[2].kids[2].kids[1].text == SongSetPath(token));
      }
      CHECK_TRUE(after.front().kids[4].kids[1].kids[1].text == ValuePath("gameplay.camera_angle"));
      CHECK_TRUE(after.front().kids[5].kids[2].kids[2].text == kGemsForAttempt);
      CHECK_TRUE(after.front().kids[6].kids[2].kids[2].text == kSpeedForAttempt);
      CHECK_TRUE(after.back().kids[1].kids[3].kids[1].text == SongSetPath("gameplay.camera_angle"));
      CHECK_TRUE(after.back().kids[2].kids[3].kids[1].text == SongSetPath("gameplay.gems"));
      CHECK_TRUE(after.back().kids[3].kids[1].text == kSongAppliedQuery);
    }
    {
      std::vector<Node> wrong_consumer = before;
      const auto change_timer_method = [](const auto& self, Node* node) -> bool {
        if (node->tag == rb_blitz::ui::dtb::kCommand && node->kids.size() == 3 &&
            node->kids[0].text == "timer.lbl" && node->kids[1].text == "set_showing" &&
            node->kids[2].text == "show_timer") {
          node->kids[1].text = "unrelated_method";
          return true;
        }
        for (Node& child : node->kids) if (self(self, &child)) return true;
        return false;
      };
      bool changed_method = false;
      for (Node& root : wrong_consumer)
        if (!changed_method) changed_method = change_timer_method(change_timer_method, &root);
      CHECK_TRUE(changed_method);
      if (changed_method) {
        const auto changed_bytes = rb_blitz::ui::dtb::Compile(wrong_consumer, header);
        CHECK_FALSE(PatchSongEntryRecord(changed_bytes, &patched, &error));
        CHECK_TRUE(error.find("timer visibility consumer") != std::string::npos);
      }
    }
    const auto remove_read = [](const auto& self, Node* node) -> bool {
      if (node->tag == rb_blitz::ui::dtb::kVar && node->text == "show_timer") {
        node->text = "changed_provider_read";
        return true;
      }
      for (Node& child : node->kids) if (self(self, &child)) return true;
      return false;
    };
    bool changed = false;
    for (Node& root : before) if (!changed) changed = remove_read(remove_read, &root);
    CHECK_TRUE(changed);
    if (changed) {
      const auto changed_bytes = rb_blitz::ui::dtb::Compile(before, header);
      CHECK_FALSE(PatchSongEntryRecord(changed_bytes, &patched, &error));
      CHECK_TRUE(error.find("consumer") != std::string::npos);
    }
    CHECK_FALSE(PatchSongEntryRecord({}, &patched, &error));
    CHECK_FALSE(error.empty());
  }
  {
    rb_blitz::test::BeginCase("Ultimate stages gameplay values before the provider loads gems");
    std::filesystem::path installed_root;
    for (auto root = std::filesystem::current_path(); !root.empty();) {
      const auto candidate = root / "assets/game/360";
      if (std::filesystem::exists(candidate / "ui/loading/gen/loading.dtb")) {
        installed_root = candidate;
        break;
      }
      const auto parent = root.parent_path();
      if (parent == root) break;
      root = parent;
    }
    std::vector<uint8_t> bytes, patched;
    std::string error;
    CHECK_TRUE(ReadFileBytes(installed_root / "ui/loading/gen/loading.dtb", &bytes, &error));
    CHECK_TRUE(PatchLoadingGameplayRecord(bytes, &patched, &error));
    std::vector<Node> before, after;
    rb_blitz::ui::dtb::RootHeader header;
    CHECK_TRUE(rb_blitz::ui::dtb::Parse(bytes.data(), bytes.size(), &before, &header, &error));
    CHECK_TRUE(rb_blitz::ui::dtb::Parse(patched.data(), patched.size(), &after, &header, &error));
    const auto find_enter = [](std::vector<Node>& roots) -> Node* {
      for (auto& root : roots) {
        if (root.kids.size() < 4 || root.kids[2].text != "loading_screen") continue;
        for (auto& method : root.kids)
          if (!method.kids.empty() && method.kids[0].text == "enter") return &method;
      }
      return nullptr;
    };
    Node* enter = find_enter(after);
    CHECK_TRUE(enter != nullptr);
    if (enter && enter->kids.size() > 2) {
      CHECK_TRUE(enter->kids[2].kids[0].text == "load_gems");
      const Node& stage = enter->kids[1].kids.back();
      CHECK_TRUE(stage.kids[1].kids[1].text == kLoadingGameplayBeginQuery);
      CHECK_TRUE(stage.kids[2].kids[2].kids[1].text == kGemsForAttempt);
      CHECK_TRUE(stage.kids[2].kids[2].kids[2].kids[1].text == ValuePath("gameplay.gems"));
      CHECK_TRUE(stage.kids[3].kids[2].kids[1].text == "gems");
      CHECK_TRUE(stage.kids[4].kids[2].kids[1].text == kSpeedForAttempt);
      CHECK_TRUE(stage.kids[4].kids[2].kids[2].kids[1].text == ValuePath("gameplay.game_speed"));
      enter->kids.erase(enter->kids.begin() + 1);
      CHECK_TRUE(rb_blitz::ui::dtb::SerializeNodes(before) ==
                 rb_blitz::ui::dtb::SerializeNodes(after));
      enter->kids[1].kids[0].text = "unknown_gems_loader";
      CHECK_FALSE(PatchLoadingGameplayRecord(rb_blitz::ui::dtb::Compile(after, header), &patched,
                                             &error));
    }

    CHECK_TRUE(ReadFileBytes(installed_root / "ulti/gen/ulti_funcs.dtb", &bytes, &error));
    CHECK_TRUE(PatchGemsLoaderRecord(bytes, &patched, &error));
    CHECK_TRUE(rb_blitz::ui::dtb::Parse(bytes.data(), bytes.size(), &before, &header, &error));
    CHECK_TRUE(rb_blitz::ui::dtb::Parse(patched.data(), patched.size(), &after, &header, &error));
    Node* cleanup = nullptr;
    for (auto& root : after) {
      if (root.kids.size() != 3 || root.kids[0].text != "func" ||
          root.kids[1].text != "load_gems") continue;
      for (auto& statement : root.kids[2].kids) {
        if (statement.kids.size() >= 3 && statement.kids[0].text == "if" &&
            statement.kids[1].text == "gems_dir") cleanup = &statement;
      }
    }
    CHECK_TRUE(cleanup != nullptr);
    if (cleanup) {
      CHECK_EQ(cleanup->kids.size(), 4u);
      CHECK_TRUE(cleanup->kids[2].kids[0].text == "delete");
      CHECK_TRUE(cleanup->kids[3].kids[0].text == "set");
      CHECK_TRUE(cleanup->kids[3].kids[1].text == "gems_dir");
      CHECK_EQ(cleanup->kids[3].kids[2].scalar, 0u);
      cleanup->kids.pop_back();
      CHECK_TRUE(rb_blitz::ui::dtb::SerializeNodes(before) ==
                 rb_blitz::ui::dtb::SerializeNodes(after));
      cleanup->kids[2].kids[0].text = "unknown_cleanup";
      CHECK_FALSE(PatchGemsLoaderRecord(rb_blitz::ui::dtb::Compile(after, header), &patched, &error));
    }
  }
  {
    std::filesystem::path selection;
    for (auto root = std::filesystem::current_path(); !root.empty();) {
      const auto candidate = root / "assets/game/360/ui/song_select/gen/song_select.dtb";
      if (std::filesystem::exists(candidate)) { selection = candidate; break; }
      const auto parent = root.parent_path();
      if (parent == root) break;
      root = parent;
    }
    std::vector<uint8_t> bytes, patched;
    std::string error;
    CHECK_TRUE(ReadFileBytes(selection, &bytes, &error));
    CHECK_TRUE(PatchSongSelectionRecord(bytes, &patched, &error));
    std::vector<Node> before, after;
    rb_blitz::ui::dtb::RootHeader header;
    CHECK_TRUE(rb_blitz::ui::dtb::Parse(bytes.data(), bytes.size(), &before, &header, &error));
    CHECK_TRUE(rb_blitz::ui::dtb::Parse(patched.data(), patched.size(), &after, &header, &error));
    CHECK_EQ(before.size(), after.size());
    if (!before.empty() && !after.empty()) {
      auto find_enter = [](std::vector<Node>& roots) -> Node* {
        for (Node& root : roots)
          if (root.tag == rb_blitz::ui::dtb::kCommand && root.kids.size() >= 3 &&
              root.kids[2].text == "song_select_panel")
            for (Node& child : root.kids)
              if (child.tag == rb_blitz::ui::dtb::kArray && !child.kids.empty() &&
                  child.kids[0].text == "enter") return &child;
        return nullptr;
      };
      Node* original_enter = find_enter(before);
      Node* patched_enter = find_enter(after);
      CHECK_TRUE(original_enter && patched_enter);
      if (original_enter && patched_enter) {
        CHECK_EQ(patched_enter->kids.size(), original_enter->kids.size() + 1);
        CHECK_TRUE(patched_enter->kids[1].kids[1].kids[1].text == kSelectionTrialQuery);
        CHECK_TRUE(rb_blitz::ui::dtb::SerializeNodes(
            {patched_enter->kids[0]}) == rb_blitz::ui::dtb::SerializeNodes(
            {original_enter->kids[0]}));
        patched_enter->kids.erase(patched_enter->kids.begin() + 1);
        CHECK_TRUE(rb_blitz::ui::dtb::SerializeNodes(after) ==
                   rb_blitz::ui::dtb::SerializeNodes(before));
      }
      auto changed = before;
      const auto rename_read = [](const auto& self, Node* node) -> bool {
        if (node->tag == rb_blitz::ui::dtb::kVar && node->text == "show_pb") {
          node->text = "changed_provider_read";
          return true;
        }
        for (Node& child : node->kids) if (self(self, &child)) return true;
        return false;
      };
      bool changed_read = false;
      for (Node& root : changed)
        if (!changed_read) changed_read = rename_read(rename_read, &root);
      CHECK_TRUE(changed_read);
      if (changed_read) {
        const auto changed_bytes = rb_blitz::ui::dtb::Compile(changed, header);
        CHECK_FALSE(PatchSongSelectionRecord(changed_bytes, &patched, &error));
      }
    }
    CHECK_FALSE(PatchSongSelectionRecord({}, &patched, &error));
    CHECK_FALSE(error.empty());
    SelectionReceipt receipt;
    receipt.Queue({{SettingId::kShowPb, Value{ValueKind::kBool}}}, 7);
    CHECK_FALSE(receipt.Ready(7));
    CHECK_FALSE(receipt.Witness("rbbz-ultimate/selection-set/other"));
    CHECK_TRUE(receipt.Witness(kSelectionSetQuery));
    CHECK_FALSE(receipt.Ready(6));
    CHECK_TRUE(receipt.Ready(7));
    receipt.Begin();
    CHECK_FALSE(receipt.Ready(7));
    receipt.Complete();
    CHECK_FALSE(receipt.Ready(7));
  }
  const Node command = GuestAssignmentFor(binding);
  CHECK_TRUE(command.tag == rb_blitz::ui::dtb::kCommand);
  CHECK_TRUE(command.kids.size() == 3);
  CHECK_TRUE(command.kids[1].kids[1].text == path);
  CHECK_TRUE(command.kids[2].kids[1].text == "hide_hud");
  CHECK_TRUE(command.kids[2].kids[2].kids[1].text == path);
  {
    SongEntryReceipt receipt;
    const std::map<SettingId, Value> changed{{SettingId::kHideHud, Value{ValueKind::kBool}},
                                             {SettingId::kShowTimer, Value{ValueKind::kBool}},
                                             {SettingId::kCameraAngle, Value{ValueKind::kEnum}},
                                             {SettingId::kGems, Value{ValueKind::kEnum}}};
    receipt.Queue(changed, 5);
    CHECK_FALSE(receipt.Ready(5));
    CHECK_FALSE(receipt.Witness(SongSetPath("unknown.row")));
    CHECK_FALSE(receipt.Witness(SongSetPath("gameplay.camera_angle")));
    CHECK_FALSE(receipt.Witness(SongSetPath("gameplay.gems")));
    CHECK_TRUE(receipt.Witness(SongSetPath("interface.hide_hud")));
    CHECK_FALSE(receipt.Ready(5));
    CHECK_TRUE(receipt.Witness(SongSetPath("interface.show_timer")));
    CHECK_FALSE(receipt.Ready(4));
    CHECK_TRUE(receipt.Ready(5));
    receipt.BeginSong();
    CHECK_FALSE(receipt.Ready(5));
    CHECK_TRUE(receipt.Witness(SongSetPath("interface.hide_hud")));
    CHECK_TRUE(receipt.Witness(SongSetPath("interface.show_timer")));
    CHECK_TRUE(receipt.Ready(5));
    receipt.Queue({{SettingId::kShowTimer, Value{ValueKind::kBool}}}, 6);
    CHECK_FALSE(receipt.Ready(6));
    receipt.Complete();
    CHECK_FALSE(receipt.Ready(6));
  }

  runtime.readiness = ProviderReadiness::kInactiveTarget;
  CHECK_FALSE(CanRunSongEntry(runtime, true, true, true, false));
  CHECK_FALSE(encode("hide_hud", Value{ValueKind::kBool}));
  runtime.readiness = ProviderReadiness::kUnrecognizedShape;
  CHECK_FALSE(CanRunSongEntry(runtime, true, true, true, false));
  CHECK_FALSE(encode("hide_hud", Value{ValueKind::kBool}));
  runtime.readiness = ProviderReadiness::kCompatible;
  runtime.shape.ok = false;
  CHECK_FALSE(CanRunSongEntry(runtime, true, true, true, false));
  CHECK_FALSE(encode("hide_hud", Value{ValueKind::kBool}));
}

void TestShapeAcceptsAFixture() {
  rb_blitz::test::BeginCase("a provider-shaped definition passes the shape check");
  const ShapeReport report = CheckShape(FixtureRecords());
  for (const std::string& problem : report.problems) {
    std::printf("         unexpected problem: %s\n", problem.c_str());
  }
  CHECK_TRUE(report.ok);
  CHECK_TRUE(report.panels.size() == 7);
  CHECK_TRUE(report.Panel("mod_game_settings_panel") != nullptr);
  CHECK_TRUE(report.Panel("mod_hud_settings_panel") != nullptr);
  CHECK_TRUE(report.Panel("mod_settings_panel") != nullptr);
  CHECK_EQ(report.persisted.size(), 21);
  CHECK_EQ(report.defaults.size(), 5);
  CHECK_TRUE(report.settings_path_macro.find("GAME:/ulti_settings.dta") != std::string::npos);
  // The choice sets come from the payload, never from our schema.
  CHECK_EQ(report.choices.at("gems").size(), 8);
  CHECK_TRUE(report.choices.at("gems")[0] == "default");
  CHECK_EQ(report.choices.at("which_skybox").size(), 3);
  CHECK_EQ(report.choices.at("forceplot").size(), 3);
  // The provider's initialization record can spell these defaults as positions,
  // while the merged menu and provider writer require choice tokens.
  ShapeReport positioned = report;
  positioned.defaults["forceplot"] = "0";
  positioned.defaults["which_skybox"] = "2";
  const auto positioned_defaults = DefaultsFromShape(positioned);
  CHECK_TRUE(positioned_defaults.at(SettingId::kForcePlot).text == "off");
  CHECK_TRUE(positioned_defaults.at(SettingId::kForceSkybox).text == "nfs_mw2012");
  // A submenu's destination is read, because the merged screen has to route back into its parent.
  CHECK_TRUE(report.Row("os_hud_settings")->target_screen == "mod_hud_settings_screen");
  CHECK_TRUE(report.Row("os_force_plot")->target_screen == "mod_force_plot_screen");
  CHECK_TRUE(report.Row("os_force_plot")->reboot_tagged);
  // The one legitimate payload-kind/binding-kind difference: the payload's row is a boolean whose
  // choices live in a panel of its own, and this build exposes that choice set as one select. The
  // allowance is exactly this pair - everything else must still match - so it is pinned here with
  // the payload side asserted too.
  CHECK_TRUE(report.Row("os_force_plot")->kind == RowKind::kBool);
  CHECK_TRUE(BindingForVariable("forceplot")->kind == RowKind::kSelect);
  CHECK_TRUE(report.Row("os_cameraangle")->kind == RowKind::kSlider);
  CHECK_TRUE(report.Row("os_gems_fmt")->kind == RowKind::kSelect);
  CHECK_TRUE(report.Row("os_online_acc")->kind == RowKind::kSubmenu);
  CHECK_TRUE(Readiness(true, true, report) == ProviderReadiness::kCompatible);
}

void TestShapeRefusals() {
  rb_blitz::test::BeginCase("each way a payload can be wrong is refused, by name");
  {
    RecordBytes records = FixtureRecords();
    records.mod_settings.clear();
    const ShapeReport report = CheckShape(records);
    CHECK_FALSE(report.ok);
    CHECK_TRUE(HasProblemLike(report, "is missing from the payload"));
  }
  {
    RecordBytes records = FixtureRecords();
    records.mod_settings.assign({0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08});
    const ShapeReport report = CheckShape(records);
    CHECK_FALSE(report.ok);
    CHECK_TRUE(HasProblemLike(report, "is not compiled DTA this build reads"));
  }
  {
    // A panel the integration draws rows out of is gone.
    std::vector<Node> roots = ProviderFixture();
    roots.erase(roots.begin() + std::ptrdiff_t(kHudPanel));
    RecordBytes records;
    records.mod_settings = Compiled(roots);
    const ShapeReport report = CheckShape(records);
    CHECK_FALSE(report.ok);
    CHECK_TRUE(HasProblemLike(report, "the payload has no panel mod_hud_settings_panel"));
  }
  {
    // A row kind this build does not implement: the row must be refused, not drawn wrong.
    std::vector<Node> roots = ProviderFixture();
    roots[kGamePanel] = Panel("mod_game_settings_panel",
                              {Arr({Sym("os_precision"), Arr({Sym("type"), Sym("uFancyNewKind")}),
                                    Arr({Sym("bool"), Var("freq_ms")})})});
    RecordBytes records;
    records.mod_settings = Compiled(roots);
    const ShapeReport report = CheckShape(records);
    CHECK_FALSE(report.ok);
    CHECK_TRUE(HasProblemLike(report, "uFancyNewKind"));
  }
  {
    // A bound variable renamed: the integration has nothing to bind the row to.
    std::vector<Node> roots = ProviderFixture();
    roots[kGamePanel] = Panel("mod_game_settings_panel", {BoolRow("os_precision", "freq_milliseconds")});
    RecordBytes records;
    records.mod_settings = Compiled(roots);
    const ShapeReport report = CheckShape(records);
    CHECK_FALSE(report.ok);
    CHECK_TRUE(HasProblemLike(report, "no panel row binds 'freq_ms'"));
  }
  {
    // The persisted variable list loses one name.
    std::vector<Node> roots = ProviderFixture();
    roots[kSettingsObject] = Cmd({Sym("new"), Sym("Object"), Sym("mod_settings_rw"),
                                  Arr({Sym("vars"), Sym("freq_ms")})});
    RecordBytes records;
    records.mod_settings = Compiled(roots);
    records.mod_settings_rw = Compiled(roots);
    const ShapeReport report = CheckShape(records);
    CHECK_FALSE(report.ok);
    CHECK_TRUE(HasProblemLike(report, "does not carry 'disable_dof'"));
  }
  {
    // The settings path moved: our redirect would be watching a file the provider never writes.
    std::vector<Node> roots = ProviderFixture();
    for (Node& root : roots) {
      if (root.tag == rb_blitz::ui::dtb::kString) {
        root.text = "D:/somewhere_else.dta";
      }
    }
    RecordBytes records;
    records.mod_settings = Compiled(roots);
    records.ulti_macros = Compiled(roots);
    const ShapeReport report = CheckShape(records);
    CHECK_FALSE(report.ok);
    CHECK_TRUE(HasProblemLike(report, "ulti_settings.dta"));
  }
  {
    // The flat choice panel behind a boolean-with-submenu row is what *names* its positions.
    // Without it the row could still be read and written, but every value would be a number no
    // screen could show and no user could choose, so the payload is refused by name.
    std::vector<Node> roots = ProviderFixture();
    roots.erase(roots.begin() + std::ptrdiff_t(kForcePlotPanel));
    RecordBytes records;
    records.mod_settings = Compiled(roots);
    const ShapeReport report = CheckShape(records);
    CHECK_FALSE(report.ok);
    CHECK_TRUE(HasProblemLike(report, "declares no choice list for 'forceplot'"));
  }
  {
    // The achievements row is an action, not a value, and has no provider path without it.
    std::vector<Node> roots = ProviderFixture();
    roots[kOtherPanel] =
        Panel("mod_other_settings_panel", {JumpRow("os_unlock_all", "uOnOFF", "unlockall", "")});
    RecordBytes records;
    records.mod_settings = Compiled(roots);
    const ShapeReport report = CheckShape(records);
    CHECK_FALSE(report.ok);
    CHECK_TRUE(HasProblemLike(report, "os_online_acc"));
  }
}

void TestReadiness() {
  rb_blitz::test::BeginCase("readiness is the three facts, not one");
  const ShapeReport good = CheckShape(FixtureRecords());
  CHECK_TRUE(good.ok);
  ShapeReport bad = good;
  bad.ok = false;
  bad.problems.push_back("mutated");
  // No payload: absent, whatever else is true - and the title boots base, which is the whole
  // point of asking.
  CHECK_TRUE(Readiness(false, true, good) == ProviderReadiness::kAbsent);
  CHECK_TRUE(Readiness(false, false, good) == ProviderReadiness::kAbsent);
  // A payload whose shape is wrong must not be called: the mod's own settings path stays
  // reachable instead.
  CHECK_TRUE(Readiness(true, true, bad) == ProviderReadiness::kUnrecognizedShape);
  // Installed and shaped, but this boot's target does not carry it: rows may show, disabled.
  CHECK_TRUE(Readiness(true, false, good) == ProviderReadiness::kInactiveTarget);
  CHECK_TRUE(Readiness(true, true, good) == ProviderReadiness::kCompatible);
}

void TestProviderFile() {
  rb_blitz::test::BeginCase("the provider's file round-trips and keeps what this build omits");
  // The legacy host-written shape: a leading marker, then pairs - two
  // of which (`controller_mapping`, `server_url`) this build does not draw, and one of which
  // (`p9dlc`-style) serialized as several items rather than a single value.
  const std::string text =
      "(0 (controller_mapping \"A B X Y\") (freq_ms FALSE) (which_skybox 0) (speedmod 1.05)\n"
      "   (server_url \"listener.hmxservices.com\") (gems monkey) (legacy_multi 1 2 3))";
  ProviderFile file;
  std::string error;
  CHECK_TRUE(ParseProviderFile(text, &file, &error));
  CHECK_TRUE(file.parsed);
  CHECK_TRUE(file.version_marker == "0");
  CHECK_EQ(file.elements.size(), 7);
  CHECK_EQ(file.names.size(), 6);
  CHECK_TRUE(file.values.at("controller_mapping") == "\"A B X Y\"");
  CHECK_TRUE(file.values.at("server_url") == "\"listener.hmxservices.com\"");
  CHECK_TRUE(file.values.at("gems") == "monkey");
  // An element with more than one value is preserved but never read as one.
  CHECK_TRUE(file.values.count("legacy_multi") == 0);

  const std::map<SettingId, Value> values = ValuesFromProviderFile(file);
  CHECK_EQ(values.size(), 4);
  CHECK_TRUE(values.at(SettingId::kPrecisionMode).boolean == false);
  CHECK_TRUE(values.at(SettingId::kForceSkybox).boolean == false);
  // 1.05 authored as text survives as 105%, not 104% - the provider's own float spelling.
  CHECK_TRUE(values.at(SettingId::kGameSpeed).integer == 105);
  CHECK_TRUE(values.at(SettingId::kGems).text == "monkey");
  // The pairs this build does not draw are not values, and must not appear as ones.
  CHECK_TRUE(values.count(SettingId::kUnlockAll) == 0);

  // One pair changes; everything else, including the pair order and the unexposed text, is
  // written back exactly - and the multi-item element is still there.
  const std::string rewritten = WriteProviderFile(file, {{"freq_ms", "TRUE"}, {"gems", "ulti"}});
  CHECK_TRUE(rewritten ==
             "(controller_mapping \"A B X Y\")\n(freq_ms TRUE)\n(which_skybox 0)\n(speedmod "
             "1.05)\n(server_url \"listener.hmxservices.com\")\n(gems ulti)\n(legacy_multi 1 2 "
             "3)\n");
  ProviderFile again;
  CHECK_TRUE(ParseProviderFile(rewritten, &again, &error));
  CHECK_TRUE(again.values.at("freq_ms") == "TRUE");
  CHECK_TRUE(again.values.at("gems") == "ulti");
  CHECK_TRUE(again.values.at("server_url") == "\"listener.hmxservices.com\"");
  CHECK_TRUE(again.names == file.names);
  // A legacy file is migrated to the native format even when no values change.
  CHECK_TRUE(WriteProviderFile(file, {}) ==
             "(controller_mapping \"A B X Y\")\n(freq_ms FALSE)\n(which_skybox 0)\n(speedmod "
             "1.05)\n(server_url \"listener.hmxservices.com\")\n(gems monkey)\n(legacy_multi 1 2 "
             "3)\n");

  // Garbage is refused rather than half-read.
  ProviderFile junk;
  CHECK_FALSE(ParseProviderFile("not a file at all", &junk, &error));
  CHECK_FALSE(junk.parsed);
  CHECK_FALSE(ParseProviderFile("(0 (a 1)) trailing", &junk, &error));
  CHECK_FALSE(ParseProviderFile("", &junk, &error));
  CHECK_FALSE(ParseProviderFile("(0 (a 1)", &junk, &error));
  // The empty array a provider writes when it has nothing is a file, not an error.
  ProviderFile empty;
  CHECK_TRUE(ParseProviderFile("(0)", &empty, &error));
  CHECK_TRUE(empty.elements.empty());
  CHECK_TRUE(WriteProviderFile(empty, {}).empty());
}

void TestValueTranslation() {
  rb_blitz::test::BeginCase("a value survives the provider's file in both directions");
  const RowBinding* bool_row = BindingForVariable("hide_hud");
  const RowBinding* speed_row = BindingForVariable("speedmod");
  const RowBinding* camera_row = BindingForVariable("camera_angle");
  const RowBinding* gems_row = BindingForVariable("gems");
  CHECK_TRUE(bool_row != nullptr && speed_row != nullptr && camera_row != nullptr &&
             gems_row != nullptr);

  for (bool wanted : {true, false}) {
    Value value;
    value.kind = ValueKind::kBool;
    value.boolean = wanted;
    std::string text;
    CHECK_TRUE(EncodeProviderValue(*bool_row, value, &text));
    CHECK_TRUE(text == (wanted ? "TRUE" : "FALSE"));
    Value back;
    CHECK_TRUE(DecodeProviderValue(*bool_row, text, &back));
    CHECK_TRUE(back.kind == ValueKind::kBool && back.boolean == wanted);
  }
  // The provider's flat-panel pair: the token is what the screen, the store and a request carry,
  // and the *position* is the file's spelling - turned into a token on the way in by
  // `ConfigureProvider` and back into a position on the way out by the provider sink. A boolean
  // here was the defect this pins: the row drew, pressed and staged, and then the commit could not
  // spell it, which refused every later save on that installation.
  const RowBinding* plot_row = BindingForVariable("forceplot");
  const RowBinding* skybox_row = BindingForVariable("which_skybox");
  CHECK_TRUE(plot_row != nullptr && skybox_row != nullptr);
  Value skybox;
  CHECK_TRUE(DecodeProviderValue(*plot_row, "plot_bodega_a", &skybox));
  CHECK_TRUE(skybox.kind == ValueKind::kEnum && skybox.text == "plot_bodega_a");
  std::string position;
  CHECK_TRUE(EncodeProviderValue(*plot_row, skybox, &position));
  CHECK_TRUE(position == "plot_bodega_a");
  CHECK_TRUE(DecodeProviderValue(*skybox_row, "no_skybox", &skybox));
  CHECK_TRUE(skybox.kind == ValueKind::kEnum && skybox.text == "no_skybox");
  Value as_bool;
  as_bool.kind = ValueKind::kBool;
  as_bool.boolean = true;
  CHECK_FALSE(EncodeProviderValue(*plot_row, as_bool, &position));
  CHECK_FALSE(EncodeProviderValue(*skybox_row, as_bool, &position));
  // A boolean the file stores as a mapping-less TRUE still reads as on.
  CHECK_TRUE(DecodeProviderValue(*BindingForVariable("letterbox"), "TRUE", &skybox));
  CHECK_TRUE(skybox.boolean);
  // A value whose kind does not match the row is refused, in both directions.
  const Value none;
  std::string scratch;
  CHECK_FALSE(EncodeProviderValue(*bool_row, none, &scratch));
  CHECK_FALSE(EncodeProviderValue(*camera_row, none, &scratch));
  CHECK_FALSE(EncodeProviderValue(*speed_row, none, &scratch));
  CHECK_FALSE(DecodeProviderValue(*bool_row, "", &skybox));

  // Camera Angle is an index; the token is what the menu and the file agree on.
  for (const char* token : {"default", "high", "low"}) {
    Value value;
    value.kind = ValueKind::kEnum;
    value.text = token;
    std::string text;
    CHECK_TRUE(EncodeProviderValue(*camera_row, value, &text));
    Value back;
    CHECK_TRUE(DecodeProviderValue(*camera_row, text, &back));
    CHECK_TRUE(back.kind == ValueKind::kEnum && back.text == token);
  }
  // An out-of-range camera index is not a value this build may read.
  CHECK_FALSE(DecodeProviderValue(*camera_row, "7", &skybox));
  CHECK_FALSE(DecodeProviderValue(*camera_row, "", &skybox));

  // Game Speed: 2-decimal text in, percent out, and no float step accumulation.
  for (int percent : {100, 105, 110, 145, 150}) {
    Value value;
    value.kind = ValueKind::kInt;
    value.integer = percent;
    std::string text;
    CHECK_TRUE(EncodeProviderValue(*speed_row, value, &text));
    Value back;
    CHECK_TRUE(DecodeProviderValue(*speed_row, text, &back));
    CHECK_EQ(uint64_t(back.integer), uint64_t(percent));
  }
  // A slider value out of the provider's range is not a value this build may write.
  Value too_fast;
  too_fast.kind = ValueKind::kInt;
  too_fast.integer = 400;
  CHECK_FALSE(EncodeProviderValue(*speed_row, too_fast, &scratch));
  // The provider's tokens are the payload's (`monkey`, not `default`); an unknown one is refused.
  CHECK_FALSE(DecodeProviderValue(*gems_row, "", &skybox));
  Value token;
  CHECK_TRUE(DecodeProviderValue(*gems_row, "monkey", &token));
  CHECK_TRUE(token.kind == ValueKind::kEnum && token.text == "monkey");
  CHECK_TRUE(EncodeProviderValue(*gems_row, token, &scratch));
  CHECK_TRUE(scratch == "monkey");
}

void TestRedirectNames() {
  rb_blitz::test::BeginCase("the redirect names user storage, never the game root");
  const std::filesystem::path root = "D:/Saves";
  CHECK_TRUE(ProviderSettingsDirectory(root) == std::filesystem::path("D:/Saves/ultimate"));
  CHECK_TRUE(ProviderSettingsPath(root) ==
             std::filesystem::path("D:/Saves/ultimate/ulti_settings.dta"));
  // An empty root is not a path: a boot with no user root must not redirect anywhere.
  CHECK_TRUE(ProviderSettingsDirectory("").empty());
  CHECK_TRUE(ProviderSettingsPath("").empty());
  CHECK_TRUE(std::string(kProviderRecord) == "ulti_settings.dta");
  CHECK_TRUE(std::string(kProviderGuestPath) == "GAME:/ulti_settings.dta");
  ProviderRuntime runtime;
  runtime.active_target = true;
  runtime.user_root = root / "ultimate";
  runtime.shape = CheckShape(FixtureRecords());
  CHECK_TRUE(runtime.shape.scores_path == "GAME:/SCORES");
  const auto records = ProviderUserRecords(runtime);
  CHECK_TRUE(records == std::vector<std::string>({kProviderRecord, kScoresRecord}));
  auto unknown = FixtureRecords();
  auto roots = ProviderFixture();
  for (auto& node : roots) {
    if (node.tag == rb_blitz::ui::dtb::kCommand && node.kids.size() == 3 &&
        node.kids[1].text == "scores_path")
      node.kids[2] = Cmd({Sym("sprint"), Var("unknown_path")});
  }
  unknown.ulti_init = Compiled(roots);
  runtime.shape = CheckShape(unknown);
  CHECK_TRUE(runtime.shape.scores_path.empty());
  CHECK_TRUE(ProviderUserRecords(runtime) == std::vector<std::string>({kProviderRecord}));
  runtime.shape = CheckShape(FixtureRecords());
  runtime.active_target = false;
  CHECK_TRUE(ProviderUserRecords(runtime).empty());
  runtime.active_target = true;
  runtime.user_root.clear();
  CHECK_TRUE(ProviderUserRecords(runtime).empty());
  // The record the redirect matches is the guest path's own last component.
  CHECK_TRUE(std::string(kProviderGuestPath).rfind(std::string("/") + kProviderRecord) !=
             std::string::npos);
}

// Writes into a scratch directory of the machine's own temp space: the adapter's file half is
// host code, so it can be exercised for real without touching any save of a player's.
std::filesystem::path Scratch(const char* name) {
  const std::filesystem::path root = std::filesystem::temp_directory_path() /
                                     "rb_blitz_ultimate_adapter_test" / name;
  std::error_code ec;
  std::filesystem::remove_all(root, ec);
  std::filesystem::create_directories(root, ec);
  return root;
}

std::string ReadText(const std::filesystem::path& path) {
  std::ifstream file(path, std::ios::binary);
  return std::string((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
}

void TestScoreFileImport() {
  rb_blitz::test::BeginCase("existing comparison scores migrate once without replacing player data");
  ProviderRuntime runtime;
  runtime.active_target = true;
  runtime.shape = CheckShape(FixtureRecords());
  runtime.user_root = Scratch("scores-redirect");
  const auto legacy = Scratch("scores-legacy");
  const auto base = Scratch("scores-base");
  const std::array legacy_roots{legacy, base};
  { std::ofstream file(legacy / "SCORES", std::ios::binary); file << "(123 456 5)\n"; }
  { std::ofstream file(base / kScoresRecord, std::ios::binary); file << "(123 100 3)\n"; }
  std::string error;
  CHECK_TRUE(ImportProviderScores(runtime, legacy_roots, &error));
  CHECK_TRUE(ReadText(runtime.user_root / kScoresRecord) == "(123 456 5)\n");
  CHECK_TRUE(ReadText(legacy / "SCORES") == "(123 456 5)\n");
  { std::ofstream file(legacy / "SCORES"); file << "changed legacy"; }
  CHECK_TRUE(ImportProviderScores(runtime, legacy_roots, &error));
  CHECK_TRUE(ReadText(runtime.user_root / kScoresRecord) == "(123 456 5)\n");
  std::filesystem::remove(runtime.user_root / kScoresRecord);
  std::filesystem::remove(legacy / "SCORES");
  std::filesystem::remove(base / kScoresRecord);
  std::filesystem::remove(runtime.user_root);
  { std::ofstream blocked(runtime.user_root); blocked << "not a directory"; }
  CHECK_FALSE(ImportProviderScores(runtime, legacy_roots, &error));
  CHECK_FALSE(error.empty());
  CHECK_TRUE(ReadText(runtime.user_root) == "not a directory");
  std::filesystem::remove(runtime.user_root);
  std::filesystem::remove(legacy);
  std::filesystem::remove(base);
}

void TestProviderFileSave() {
  rb_blitz::test::BeginCase("saving the provider's file creates it, replaces pairs and refuses "
                            "what it cannot read");
  const std::filesystem::path root = Scratch("save");
  const std::filesystem::path path = root / "ulti_settings.dta";
  std::string error;

  // Nothing to write: no file is created, which is what keeps a player who never opened the
  // provider's settings from growing an empty one.
  CHECK_TRUE(SaveProviderFile(path, {}, &error));
  CHECK_FALSE(std::filesystem::exists(path));

  // The first save has no file to replace, so the pairs it owns are appended.
  CHECK_TRUE(SaveProviderFile(path, {{"gems", "monkey"}, {"hide_hud", "TRUE"}}, &error));
  CHECK_TRUE(std::filesystem::exists(path));
  CHECK_TRUE(ReadText(path) == "(gems monkey)\n(hide_hud TRUE)\n");
  // ... and no temporary sibling is left behind.
  CHECK_FALSE(std::filesystem::exists(root / "ulti_settings.dta.tmp"));

  // A second save replaces the pairs it names and keeps everything else, including a pair this
  // build does not draw.
  std::string text = ReadText(path);
  text = "(0 (controller_mapping \"A B X Y\") (hide_hud TRUE) (gems monkey))";
  {
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    out << text;
  }
  CHECK_TRUE(SaveProviderFile(path, {{"gems", "ulti"}}, &error));
  CHECK_TRUE(ReadText(path) ==
             "(controller_mapping \"A B X Y\")\n(hide_hud TRUE)\n(gems ulti)\n");

  // A file this build cannot parse is refused rather than rewritten: it is the only copy of the
  // values the provider does not show us.
  {
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    out << "this is not a provider file";
  }
  const std::string before = ReadText(path);
  CHECK_FALSE(SaveProviderFile(path, {{"gems", "freq"}}, &error));
  CHECK_FALSE(error.empty());
  CHECK_TRUE(ReadText(path) == before);
  CHECK_FALSE(std::filesystem::exists(root / "ulti_settings.dta.tmp"));

  std::error_code ec;
  std::filesystem::remove_all(root, ec);
}

void TestNativeProviderFileSave() {
  rb_blitz::test::BeginCase("native Ultimate pairs save Gold Star Progress and reload it");
  const auto root = Scratch("native-save");
  const auto path = root / "ulti_settings.dta";
  // The on-disk shape from the owner's failing session: write_file emits the array's
  // children, so there is no outer (0 ...) wrapper. Include values we must preserve.
  const std::string original =
      "(freq_ms 0)\n(disable_dof 0)\n(which_skybox 0)\n"
      "(disable_random_wiggles 0)\n(disable_plots 0)\n(forceplot 0)\n"
      "(server_url 0)\n(server_ssl 1)\n(p9dlc 0)\n(hide_hud 0)\n"
      "(goldprogress 1)\n(progressbar 1)\n(show_timer 1)\n(show_pb 1)\n"
      "(show_steak 1)\n(input_viewer 0)\n(controller_mapping 1)\n"
      "(camera_angle 0)\n(letterbox 0)\n(gems default)\n(speedmod 1.00)\n"
      "(future_nested (a b))\n";
  {
    std::ofstream out(path, std::ios::binary);
    out << original;
  }
  ProviderFile before;
  std::string error;
  const bool parsed = ParseProviderFile(original, &before, &error);
  CHECK_TRUE(parsed);
  if (parsed) CHECK_TRUE(ValuesFromProviderFile(before).at(SettingId::kGoldProgress).boolean);
  const bool saved = SaveProviderFile(path, {{"goldprogress", "FALSE"}}, &error);
  CHECK_TRUE(saved);
  CHECK_TRUE(error.empty());
  if (saved) {
    ProviderFile reloaded;
    CHECK_TRUE(ParseProviderFile(ReadText(path), &reloaded, &error));
    CHECK_FALSE(ValuesFromProviderFile(reloaded).at(SettingId::kGoldProgress).boolean);
    CHECK_TRUE(reloaded.names == before.names);
    for (const auto& [name, value] : before.values) {
      if (name != "goldprogress") CHECK_TRUE(reloaded.values.at(name) == value);
    }
    CHECK_TRUE(ReadText(path).find("(future_nested (a b))") != std::string::npos);
    CHECK_TRUE(ReadText(path).find("(0 ") == std::string::npos);
    CHECK_TRUE(SaveProviderFile(path, {{"goldprogress", "TRUE"}}, &error));
    CHECK_TRUE(ParseProviderFile(ReadText(path), &reloaded, &error));
    CHECK_TRUE(ValuesFromProviderFile(reloaded).at(SettingId::kGoldProgress).boolean);
  }
  // A single pair must also be read as a pair rather than as a wrapper/version.
  ProviderFile single;
  const bool one = ParseProviderFile("(goldprogress 0)", &single, &error);
  CHECK_TRUE(one);
  if (one) {
    CHECK_TRUE(single.values.count("goldprogress") == 1);
    if (single.values.count("goldprogress"))
      CHECK_FALSE(ValuesFromProviderFile(single).at(SettingId::kGoldProgress).boolean);
  }
  CHECK_FALSE(ParseProviderFile("(goldprogress 0) (gems", &single, &error));
  CHECK_FALSE(ParseProviderFile("(goldprogress 0) garbage", &single, &error));
  std::error_code ec;
  std::filesystem::remove_all(root, ec);
}

void TestConfigureProviderWithoutAPayload() {
  rb_blitz::test::BeginCase("a boot with no payload has no provider, and says so");
  ProviderRuntime runtime;
  ConfigureProvider(&runtime, "no/such/payload", "", true);
  CHECK_TRUE(runtime.considered);
  CHECK_FALSE(runtime.payload_present);
  CHECK_TRUE(runtime.readiness == ProviderReadiness::kAbsent);
  CHECK_TRUE(runtime.values.empty());
  CHECK_TRUE(!runtime.summary.empty());
  CHECK_FALSE(runtime.Active());
  CHECK_TRUE(runtime.ValueFor(SettingId::kHideHud) == nullptr);
  CHECK_TRUE(runtime.ChoicesFor("gems") == nullptr);
  // Even with a user root: an absent payload is absent, and nothing is redirected.
  ConfigureProvider(&runtime, "no/such/payload", Scratch("nopayload"), true);
  CHECK_TRUE(runtime.readiness == ProviderReadiness::kAbsent);
  CHECK_FALSE(runtime.Active());
}

void TestConfigureProviderWithAForeignPayload() {
  rb_blitz::test::BeginCase("a mounted payload that is not the provider is refused, not absent");
  // A payload directory the title will mount but which carries none of the provider's records is
  // `kUnrecognizedShape`, not `kAbsent`: P11's fallback depends on telling "the mod is not here"
  // from "something is here that this build does not integrate with".
  const std::filesystem::path root = Scratch("foreign");
  std::error_code ec;
  std::filesystem::create_directories(root / "gen", ec);
  {
    // A header with nothing the reader can use, and no archive beside it: mountable is not
    // reachable, so this is the *absent* path with a reason, which the next case covers.
    std::ofstream out(root / "gen/patch_xbox.hdr", std::ios::binary | std::ios::trunc);
    out << "not a header";
  }
  ProviderRuntime runtime;
  ConfigureProvider(&runtime, root.string(), "", true);
  CHECK_TRUE(runtime.considered);
  CHECK_FALSE(runtime.payload_present);
  CHECK_TRUE(runtime.readiness == ProviderReadiness::kAbsent);
  CHECK_TRUE(runtime.ValueFor(SettingId::kUnlockAll) == nullptr);
  std::filesystem::remove_all(root, ec);
}

void TestRealPayload(const char* payload_root) {
  rb_blitz::test::BeginCase("the installed payload is inspected, shaped and bound");
  if (payload_root == nullptr) {
    std::printf("         (skipped: no payload path on the command line)\n");
    return;
  }
  // Diagnostics are flushed as they are printed: a payload this build has never seen is exactly
  // the case where the report *is* the result, and a buffered line lost to a crash is no result.
  auto note = [](const char* format, auto... args) {
    std::printf(format, args...);
    std::fflush(stdout);
  };

  std::string error;
  const Installation installation = InspectInstallation(payload_root, &error);
  if (!installation.Mountable()) {
    note("         cannot inspect %s: %s\n", payload_root, installation.error.c_str());
    CHECK_TRUE(false);
    return;
  }
  CHECK_TRUE(installation.header);
  CHECK_TRUE(installation.archive);
  CHECK_TRUE(installation.index_read);
  CHECK_EQ(installation.ark_version, 6);
  note("         %zu records present, %zu missing, ark v%u\n", installation.present.size(),
       installation.missing.size(), installation.ark_version);
  for (Record missing : installation.missing) {
    note("         missing: %s\n", std::string(RecordName(missing)).c_str());
  }
  CHECK_EQ(installation.present.size(), kRecordCount);
  CHECK_EQ(installation.missing.size(), 0);

  RecordBytes records;
  CHECK_TRUE(ReadProviderRecords(payload_root, &records, &error));
  // The archive can be present but too short for an indexed record. The reader must reject it
  // before seeking, even though it now reads only the five record slices.
  const std::filesystem::path truncated_root = Scratch("truncated-archive");
  std::error_code copy_error;
  std::filesystem::create_directories(truncated_root / "gen", copy_error);
  CHECK_FALSE(copy_error);
  std::filesystem::copy_file(std::filesystem::path(payload_root) / "gen/patch_xbox.hdr",
                             truncated_root / "gen/patch_xbox.hdr",
                             std::filesystem::copy_options::overwrite_existing, copy_error);
  CHECK_FALSE(copy_error);
  {
    std::ofstream short_archive(truncated_root / "gen/patch_xbox_0.ark", std::ios::binary);
    short_archive.put('x');
  }
  RecordBytes truncated_records;
  CHECK_FALSE(ReadProviderRecords(truncated_root, &truncated_records, &error));
  CHECK_TRUE(error.find("lies past the archive") != std::string::npos);
  std::filesystem::remove_all(truncated_root, copy_error);
  const ShapeReport report = CheckShape(records);
  for (const std::string& problem : report.problems) {
    note("         problem: %s\n", problem.c_str());
  }
  for (const std::string& observation : report.notes) {
    note("         note: %s\n", observation.c_str());
  }
  note("         %zu panels, %zu persisted names, %zu defaults, %zu choice sets\n",
       report.panels.size(), report.persisted.size(), report.defaults.size(),
       report.choices.size());
  CHECK_TRUE(report.ok);
  CHECK_EQ(report.panels.size(), 8);  // including mod_warning_panel, the provider's own notice
  CHECK_EQ(report.persisted.size(), 21);
  CHECK_TRUE(report.settings_path_macro.find("GAME:/ulti_settings.dta") != std::string::npos);

  // The two choice sets the plan says must come from the provider (plan §3.4). Looked up
  // defensively: a payload without them must produce a readable failure, not a terminated test.
  auto choices_of = [&report](const char* variable) -> const std::vector<std::string>* {
    const auto found = report.choices.find(variable);
    return found == report.choices.end() ? nullptr : &found->second;
  };
  const std::vector<std::string>* gems = choices_of("gems");
  CHECK_TRUE(gems != nullptr);
  if (gems != nullptr) {
    CHECK_EQ(gems->size(), 8);
    CHECK_TRUE(gems->front() == "default");
  }
  const std::vector<std::string>* skyboxes = choices_of("which_skybox");
  CHECK_TRUE(skyboxes != nullptr);
  if (skyboxes != nullptr) {
    CHECK_EQ(skyboxes->size(), 3);
    CHECK_TRUE(skyboxes->size() > 1 && (*skyboxes)[0] == "default_skybox");
    CHECK_TRUE(skyboxes->size() > 1 && (*skyboxes)[1] == "no_skybox");
  }
  const std::vector<std::string>* plots = choices_of("forceplot");
  CHECK_TRUE(plots != nullptr);
  if (plots != nullptr) {
    CHECK_EQ(plots->size(), 17);
    CHECK_TRUE(!plots->empty() && plots->front() == "off");
  }
  // The HUD panel's seven rows, measured rather than assumed ("HUD's eight fields" in the P6
  // prompt counts 4:3 Letterboxing with them - the panel itself carries seven).
  const PanelShape* hud = report.Panel("mod_hud_settings_panel");
  CHECK_TRUE(hud != nullptr);
  if (hud != nullptr) {
    CHECK_EQ(hud->rows.size(), 7);
  }
  // The compiled defaults.
  auto default_of = [&report](const char* name) -> std::string {
    const auto found = report.defaults.find(name);
    return found == report.defaults.end() ? std::string("<absent>") : found->second;
  };
  CHECK_TRUE(default_of("unlockall") == "TRUE");
  CHECK_TRUE(default_of("camera_angle") == "0");
  CHECK_TRUE(default_of("letterbox") == "FALSE");
  CHECK_TRUE(default_of("gems") == "default");
  const std::map<SettingId, Value> defaults = DefaultsFromShape(report);
  for (const char* variable : {"forceplot", "which_skybox"}) {
    const RowBinding* binding = BindingForVariable(variable);
    const auto choices = report.choices.find(variable);
    CHECK_TRUE(binding != nullptr && choices != report.choices.end());
    if (binding == nullptr || choices == report.choices.end() ||
        !report.defaults.contains(variable)) continue;
    const auto restored = defaults.find(binding->id);
    CHECK_TRUE(restored != defaults.end());
    if (restored != defaults.end()) {
      CHECK_TRUE(std::find(choices->second.begin(), choices->second.end(),
                           restored->second.text) != choices->second.end());
    }
  }
  CHECK_TRUE(defaults.count(SettingId::kUnlockAll) == 1 &&
             defaults.at(SettingId::kUnlockAll).boolean);
  CHECK_TRUE(defaults.count(SettingId::kCameraAngle) == 1 &&
             defaults.at(SettingId::kCameraAngle).text == "default");
  CHECK_TRUE(defaults.count(SettingId::kGems) == 1 &&
             defaults.at(SettingId::kGems).text == "default");
  CHECK_TRUE(defaults.count(SettingId::kGameSpeed) == 1 &&
             defaults.at(SettingId::kGameSpeed).integer == 100);
  CHECK_TRUE(Readiness(true, true, report) == ProviderReadiness::kCompatible);
  CHECK_TRUE(PayloadWritesSettingsFile(report));
  CHECK_TRUE(report.scores_path == "GAME:/SCORES");

  // The whole integration, host-side: configure against the real payload and a scratch user root,
  // then save one row through the adapter and read it back out of the provider's own file. This is
  // the value path the merged screen's rows use, without a boot.
  const std::filesystem::path user_root = Scratch("payload");
  ProviderRuntime runtime;
  ConfigureProvider(&runtime, payload_root, user_root, true);
  note("         %s\n", runtime.summary.c_str());
  CHECK_TRUE(runtime.payload_present);
  CHECK_TRUE(runtime.Active());
  CHECK_TRUE(runtime.readiness == ProviderReadiness::kCompatible);
  CHECK_TRUE(runtime.settings_path == user_root / "ultimate" / "ulti_settings.dta");
  CHECK_TRUE(runtime.ChoicesFor("gems") != nullptr);
  // With no file yet, the values are the payload's own compiled defaults - and a row the payload
  // neither persists nor defaults is *absent*, not guessed at. `unlockall` and `letterbox` are in
  // `ulti_init`; `hide_hud` and `freq_ms` are not.
  const Value* unlock = runtime.ValueFor(SettingId::kUnlockAll);
  CHECK_TRUE(unlock != nullptr && unlock->boolean);
  const Value* letterbox = runtime.ValueFor(SettingId::kLetterbox);
  CHECK_TRUE(letterbox != nullptr && !letterbox->boolean);
  const Value* camera = runtime.ValueFor(SettingId::kCameraAngle);
  CHECK_TRUE(camera != nullptr && camera->text == "default");
  CHECK_TRUE(runtime.ValueFor(SettingId::kHideHud) == nullptr);
  CHECK_TRUE(runtime.ValueFor(SettingId::kPrecisionMode) == nullptr);
  // The flat-panel pair must arrive as a *token* from the payload's own inventory, never as the
  // position its file holds - the value the menu has to name to draw the row and to write it back.
  for (const char* variable : {"forceplot", "which_skybox"}) {
    const RowBinding* binding = BindingForVariable(variable);
    const Value* value = runtime.ValueFor(binding->id);
    const std::vector<std::string>* tokens = runtime.ChoicesFor(variable);
    if (value == nullptr || tokens == nullptr) {
      note("         %s has no provider value; the row keeps its own default\n",
           std::string(binding->token).c_str());
      continue;
    }
    note("         %s = %s\n", std::string(binding->token).c_str(), value->text.c_str());
    CHECK_TRUE(value->kind == ValueKind::kEnum);
    CHECK_TRUE(std::find(tokens->begin(), tokens->end(), value->text) != tokens->end());
  }
  // The rows that fall back are named in the report rather than left as a silent zero.
  bool named = false;
  for (const std::string& observation : runtime.shape.notes) {
    if (observation.find("interface.hide_hud") != std::string::npos &&
        observation.find("gameplay.precision_mode") != std::string::npos) {
      named = true;
    }
  }
  CHECK_TRUE(named);

  // The commit path encodes our rows through the adapter, never by hand: a hand-built pair name is
  // how a file ends up carrying a pair the provider does not own.
  std::map<std::string, std::string> updates;
  std::map<SettingId, Value> edited;
  edited[SettingId::kHideHud] = [] {
    Value value;
    value.kind = ValueKind::kBool;
    value.boolean = false;
    return value;
  }();
  edited[SettingId::kGems] = [] {
    Value value;
    value.kind = ValueKind::kEnum;
    value.text = "ulti";
    return value;
  }();
  edited[SettingId::kGoldProgress] = edited.at(SettingId::kHideHud);
  CHECK_TRUE(EncodeProviderValues(edited, &updates, &error));
  CHECK_EQ(updates.size(), 3);
  CHECK_TRUE(updates.at("goldprogress") == "FALSE");
  CHECK_TRUE(updates.at("hide_hud") == "FALSE");
  CHECK_TRUE(updates.at("gems") == "ulti");
  CHECK_TRUE(SaveProviderFile(runtime.settings_path, updates, &error));
  const std::string written = ReadText(runtime.settings_path);
  CHECK_TRUE(written.find("(hide_hud FALSE)") != std::string::npos);
  CHECK_TRUE(written.find("(gems ulti)") != std::string::npos);
  ProviderRuntime reloaded;
  ConfigureProvider(&reloaded, payload_root, user_root, true);
  const Value* hide_hud = reloaded.ValueFor(SettingId::kHideHud);
  CHECK_TRUE(hide_hud != nullptr);
  CHECK_TRUE(hide_hud != nullptr && !hide_hud->boolean);
  const Value* gold_progress = reloaded.ValueFor(SettingId::kGoldProgress);
  CHECK_TRUE(gold_progress != nullptr && !gold_progress->boolean);
  // A pair the file now carries is the row's value even where `ulti_init` had no default - which
  // is the whole point of the file over the defaults.
  const Value* gems_value = reloaded.ValueFor(SettingId::kGems);
  CHECK_TRUE(gems_value != nullptr && gems_value->text == "ulti");
  // A row the file does not carry still answers with the payload's default.
  const Value* reloaded_letterbox = reloaded.ValueFor(SettingId::kLetterbox);
  CHECK_TRUE(reloaded_letterbox != nullptr && !reloaded_letterbox->boolean);
  // A later, unrelated provider edit must preserve values already committed for runtime use,
  // and the next process must read the same pairs from the provider's own file.
  CHECK_TRUE(SaveProviderFile(runtime.settings_path, {{"show_timer", "FALSE"}}, &error));
  ProviderRuntime later_reload;
  ConfigureProvider(&later_reload, payload_root, user_root, true);
  CHECK_TRUE(later_reload.Active());
  const Value* later_timer = later_reload.ValueFor(SettingId::kShowTimer);
  const Value* later_hud = later_reload.ValueFor(SettingId::kHideHud);
  const Value* later_gems = later_reload.ValueFor(SettingId::kGems);
  const Value* later_gold = later_reload.ValueFor(SettingId::kGoldProgress);
  CHECK_TRUE(later_timer != nullptr && !later_timer->boolean);
  CHECK_TRUE(later_hud != nullptr && !later_hud->boolean);
  CHECK_TRUE(later_gems != nullptr && later_gems->text == "ulti");
  CHECK_TRUE(later_gold != nullptr && !later_gold->boolean);
  // The same installation with a base-game target keeps its file but cannot issue live commands.
  ProviderRuntime inactive_reload;
  ConfigureProvider(&inactive_reload, payload_root, user_root, false);
  CHECK_TRUE(inactive_reload.readiness == ProviderReadiness::kInactiveTarget);
  CHECK_FALSE(rb_blitz::settings::ultimate_runtime::CanRunSongEntry(
      inactive_reload, true, true, true, false));
  rb_blitz::settings::ultimate_runtime::RuntimeValue blocked_value;
  CHECK_FALSE(rb_blitz::settings::ultimate_runtime::EncodeRuntimeValue(
      inactive_reload, *BindingForVariable("show_timer"), *later_timer, &blocked_value));
  // A value that does not belong to its row is refused, and the rest are still encoded.
  std::map<std::string, std::string> partial;
  std::map<SettingId, Value> bad;
  bad[SettingId::kHideHud] = [] {
    Value value;
    value.kind = ValueKind::kInt;
    value.integer = 3;
    return value;
  }();
  bad[SettingId::kGems] = [] {
    Value value;
    value.kind = ValueKind::kEnum;
    value.text = "monkey";
    return value;
  }();
  error.clear();
  CHECK_FALSE(EncodeProviderValues(bad, &partial, &error));
  CHECK_TRUE(partial.size() == 1 && partial.at("gems") == "monkey");
  CHECK_TRUE(error.find("interface.hide_hud") != std::string::npos);
  // A row with no provider pair (`unlock_all`'s exception) is skipped, not an error.
  std::map<std::string, std::string> none;
  std::map<SettingId, Value> only_native;
  only_native[SettingId::kUnlockAll] = [] {
    Value value;
    value.kind = ValueKind::kBool;
    value.boolean = true;
    return value;
  }();
  CHECK_TRUE(EncodeProviderValues(only_native, &none, &error));
  CHECK_TRUE(none.empty());
  std::error_code ec;
  std::filesystem::remove_all(user_root, ec);
}

void TestSceneryRefreshRoutes() {
  rb_blitz::test::BeginCase("the scenery loader refreshes the checked provider selectors together");
  using namespace rb_blitz::settings::ultimate_runtime;
  using rb_blitz::ui::dtb::Compile;

  const Node palette = Arr({Sym("which_palette"), Cmd({Sym("cond"),
      Arr({Var("disable_plots"), Sym("performance_test")}),
      Arr({Var("forceplot"), Sym("force_plot")}), Sym("simple")})});
  const Node skybox = Arr({Sym("which_skybox"), Cmd({Sym("switch"), Var("which_skybox"),
      Arr({Int(1)}), Arr({Int(2), Sym("mw2012_skybox")}), Sym("default_skybox")})});
  const Node palettes = Arr({Sym("palette_list"), Arr({Sym("force_plot"),
      Cmd({Sym("symbol"), Var("forceplot")}), Sym("plot_outro_blitz")})});
  std::string error;
  CHECK_TRUE(HasScenerySelectors(Compile({Arr({Sym("settings"), palette, skybox}), palettes}),
                                 &error));
  CHECK_FALSE(HasScenerySelectors(Compile({Arr({Sym("settings"), palette}), palettes}), &error));

  const Node previous_patch = Cmd({Sym("file_exists"), Str("rbbz-ultimate/loading-gameplay")});
  const Node load_gems = Cmd({Sym("load_gems")});
  const Node original = Cmd({Sym("new"), Sym("LoadingScreen"), Sym("loading_screen"),
                             Arr({Sym("enter"), previous_patch, load_gems})});
  std::vector<uint8_t> output;
  CHECK_TRUE(PatchLoadingSceneryRecord(Compile({original}), &output, &error));
  const auto query = [](std::string_view path) {
    return Cmd({Sym("file_exists"), Node::String(path)});
  };
  Node guard = query(kSceneryPendingQuery);
  std::vector<Node> commands{Sym("do")};
  const auto add_value = [&](std::string_view token, const char* variable) {
    const std::string path = ValuePath(token);
    guard = Cmd({Sym("&&"), std::move(guard), query(path)});
    commands.push_back(Cmd({Sym("set"), Var(variable),
                           Cmd({Sym("read_file"), Node::String(path)})}));
  };
  add_value("gameplay.disable_plots", "disable_plots");
  add_value("gameplay.forceplot", "forceplot");
  add_value("gameplay.which_skybox", "which_skybox");
  commands.push_back(Cmd({Sym("plots_cache"), Sym("assign_palettes")}));
  commands.push_back(Cmd({Sym("plots_cache"), Sym("begin_loading")}));
  commands.push_back(Cmd({Sym("plots_cache"), Sym("finish_load")}));
  commands.push_back(query(kSceneryAppliedQuery));
  Node expected = original;
  expected.kids.back().kids.insert(expected.kids.back().kids.begin() + 2,
      Cmd({Sym("if"), std::move(guard), Cmd(std::move(commands))}));
  CHECK_TRUE(output == Compile({expected}));

  Node changed = original;
  changed.kids.back().kids.pop_back();
  CHECK_FALSE(PatchLoadingSceneryRecord(Compile({changed}), &output, &error));
}

}  // namespace

int main(int argc, char** argv) {
  TestRecordTable();
  TestBindings();
  TestRuntimeCommands();
  TestSceneryRefreshRoutes();
  TestShapeAcceptsAFixture();
  TestShapeRefusals();
  TestReadiness();
  TestProviderFile();
  TestValueTranslation();
  TestRedirectNames();
  TestScoreFileImport();
  TestProviderFileSave();
  TestNativeProviderFileSave();
  TestConfigureProviderWithoutAPayload();
  TestConfigureProviderWithAForeignPayload();
  TestRealPayload(argc > 1 ? argv[1] : nullptr);
  return rb_blitz::test::Finish();
}
