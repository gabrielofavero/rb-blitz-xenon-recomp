// SPDX-License-Identifier: GPL-2.0-only
#include "settings/menu_payload.h"
#include "ui/content_progress.h"
#include "hooks/offline_powerups.h"
#include "input/touch_controls.h"
#include "loading/hidden_tips.h"
#include "loading/loading_text.h"
#include "localization/catalog.h"

#include <algorithm>
#include <array>
#include <bit>
#include <iterator>
#include <numeric>
#include <set>
#include <span>
#include "store/store_metadata.h"
#include "store/store_payload.h"
#include "ui/settings_screen.h"
#include "ui/input_font_scene.h"
#include "ui/download_queue_view.h"
#include "ui/menu_options.h"
#include "ui/portrait_menu.h"
#include "ui/portrait_dialog_payload.h"
#include "ui/song_management_payload.h"

namespace rb_blitz::settings {
namespace {
using ui::dtb::Node;
bool PatchTutorialButtonNames(std::vector<Node>* roots, std::string* error) {
  constexpr std::array<std::pair<std::string_view, std::string_view>, 5> names{{
      {"lane0_swing_token", "rbbz_hint_first_note"},
      {"lane1_swing_token", "rbbz_hint_second_note"},
      {"track_up_token", "rbbz_hint_move_right"},
      {"track_down_token", "rbbz_hint_move_left"},
      {"powerup_token", "rbbz_hint_powerup"}}};
  unsigned tables = 0;
  auto walk = [&](auto&& self, Node& node) -> bool {
    if (node.tag == ui::dtb::kArray && node.kids.size() == 2 &&
        node.kids[0].text == "button_names") {
      auto& rows = node.kids[1];
      if (rows.tag != ui::dtb::kArray || rows.kids.size() != names.size()) return false;
      for (auto& row : rows.kids) {
        if (row.tag != ui::dtb::kArray || row.kids.size() != 2 ||
            row.kids[1].tag != ui::dtb::kSymbol ||
            !row.kids[1].text.starts_with("controls_")) return false;
        const auto match = std::find_if(names.begin(), names.end(), [&](const auto& pair) {
          return row.kids[0].text == pair.first;
        });
        if (match == names.end()) return false;
        row.kids[1].text = match->second;
      }
      ++tables;
      return true;
    }
    for (auto& child : node.kids) if (!self(self, child)) return false;
    return true;
  };
  for (auto& root : *roots) if (!walk(walk, root)) {
    if (error) *error = "tutorial button-names table changed";
    return false;
  }
  if (tables != 4) {
    if (error) *error = "tutorial button-names preset count changed";
    return false;
  }
  return true;
}
void U32(std::vector<uint8_t>& out, uint32_t n) {
  for (int i = 0; i < 4; ++i) out.push_back(static_cast<uint8_t>(n >> (8 * i)));
}
void U64(std::vector<uint8_t>& out, uint64_t n) {
  U32(out, static_cast<uint32_t>(n)); U32(out, static_cast<uint32_t>(n >> 32));
}
}

namespace {
Node* PanelMethod(std::vector<Node>* roots, std::string_view panel, std::string_view method) {
  if (!roots) return nullptr;
  for (auto& root : *roots) {
    if (root.tag != ui::dtb::kCommand || root.kids.size() < 3 ||
        root.kids[0].text != "new" || root.kids[2].text != panel) continue;
    for (auto& child : root.kids) {
      if (child.tag == ui::dtb::kArray && !child.kids.empty() &&
          child.kids[0].text == method) return &child;
    }
  }
  return nullptr;
}

bool FilterLoadingTipPool(std::vector<Node>& roots, std::string* initial_tip, std::string* error) {
  namespace dtb = ui::dtb;
  auto* pool = PanelMethod(&roots, "loading_panel", "loading_tips_array");
  auto* tutorial = PanelMethod(&roots, "loading_panel", "tutorial_tip");
  if (!pool || pool->kids.size() != 2 || pool->kids[1].tag != dtb::kArray ||
      !tutorial || tutorial->kids.size() != 2 || tutorial->kids[1].tag != dtb::kSymbol) {
    if (error) *error = "loading tip pool or tutorial token changed shape";
    return false;
  }
  auto& rows = pool->kids[1].kids;
  if (!std::ranges::all_of(rows, [](const Node& row) {
        return row.tag == dtb::kArray && row.kids.size() == 3 &&
               row.kids[0].tag == dtb::kInt && row.kids[1].tag == dtb::kSymbol &&
               row.kids[2].tag == dtb::kFloat;
      })) {
    if (error) *error = "loading tip pool contains an unsupported row";
    return false;
  }
  std::erase_if(rows, [](const Node& row) { return loading::IsTipHidden(row.kids[1].text); });
  if (rows.empty()) {
    if (error) *error = "loading tip pool has no visible tips";
    return false;
  }
  // The weighted chooser always needs a candidate when the player has no Power-ups.
  auto fallback = std::ranges::min_element(rows, {}, [](const Node& row) {
    return row.kids[0].scalar;
  });
  fallback->kids[0].scalar = 0;
  if (loading::IsTipHidden(tutorial->kids[1].text))
    tutorial->kids[1].text = fallback->kids[1].text;
  if (loading::IsTipHidden(loading::kInitialTip))
    *initial_tip = fallback->kids[1].text;
  return true;
}

constexpr char kQuickRestartRow[] = "pause_quick_restart";

bool ConfigurePauseMenu(std::vector<Node>* roots, std::string* error) {
  auto* populate = PanelMethod(roots, "pause_panel", "populate_menu");
  auto* done = PanelMethod(roots, "pause_panel", "SELECT_DONE_MSG");
  const auto refuse = [&] {
    if (error) *error = "pause menu inventory or selection handler changed";
    return false;
  };
  if (!populate || populate->kids.size() != 2 || !done || done->kids.size() != 2)
    return refuse();
  auto& body = populate->kids[1].kids;
  auto& selection = done->kids[1].kids;
  if (body.size() < 3 || body[0].text != "do" || body[1].tag != ui::dtb::kArray ||
      body[1].kids.size() != 2 || body[1].kids[0].tag != ui::dtb::kVar ||
      selection.size() < 3 || selection[0].text != "switch") return refuse();
  const auto rows_variable = body[1].kids[0];
  auto& array_constructor = body[1].kids[1].kids;
  if (array_constructor.size() != 2 || array_constructor[0].text != "array" ||
      array_constructor[1].tag != ui::dtb::kArray) return refuse();
  auto& rows = array_constructor[1].kids;
  const auto has_row = [](const Node& node, std::string_view row) {
    return node.tag == ui::dtb::kSymbol && node.text == row;
  };
  const auto restart = std::find_if(rows.begin(), rows.end(), [&](const Node& row) {
    return has_row(row, "pause_restart");
  });
  const auto& fill = body.back().kids;
  if (restart == rows.end() || fill.size() != 3 || fill[0].text != "pause.lst" ||
      fill[1].text != "set_data" || fill[2].tag != ui::dtb::kVar ||
      fill[2].text != rows_variable.text) return refuse();

  const auto sym = Node::Symbol;
  const auto cmd = [](std::vector<Node> kids) { return Node::Command(std::move(kids)); };
  const auto query = [&](std::string_view suffix) {
    return cmd({sym("file_exists"), Node::String("rbbz-menu/" + std::string(suffix))});
  };
  // Insert after the conditional Achievements block and let the native roster
  // keep its platform directives, trial handling, and regular Restart action.
  rows.insert(restart, sym(kQuickRestartRow));
  for (const char* row : {"pause_achievements", kQuickRestartRow, "pause_exit_game"}) {
    body.insert(body.end() - 1, cmd({sym("if"), query("hidden/" + std::string(row)),
        cmd({sym("remove_elem"), rows_variable, sym(row)})}));
  }
  body.push_back(cmd({sym("unless"),
      cmd({sym("find_elem"), rows_variable, cmd({sym("pause.lst"), sym("selected_sym")})}),
      cmd({sym("pause.lst"), sym("set_selected"), Node::Int(0)})}));
  body.push_back(query("pause-applied"));

  // Like Resume, wait for the native list's selection animation to finish.
  // LoadingScreen retains the song and its three equipped symbols across unload.
  // Remount DLC using the native quick-start sequence and load the same run setup.
  const auto song = cmd({sym("loading_screen"), sym("get_song")});
  const auto content = Node::Var("rbbz_restart_content");
  selection.push_back(Node::Array({sym(kQuickRestartRow), cmd({sym("do"),
      Node::Array({content, cmd({sym("song_mgr"), sym("content_name"), cmd({song, sym("id")})})}),
      cmd({sym("taskmgr"), sym("clear_tasks")}),
      cmd({sym("if"), cmd({sym("!="), content, Node::String("")}),
          cmd({sym("content_mgr"), sym("mount_content"), content})}),
      cmd({sym("loading_screen"), sym("set"), sym("wait_for_button_press"), sym("FALSE")}),
      cmd({sym("ui"), sym("goto_screen"), sym("pause_to_new_game_screen")})})}));
  return true;
}

bool RefreshPauseMenuOnEntry(std::vector<Node>* roots, std::string* error) {
  auto* enter = PanelMethod(roots, "game_screen", "enter");
  auto* show_pause = PanelMethod(roots, "game_screen", "show_pause");
  if (!enter || !show_pause) {
    if (error) *error = "game_screen pause lifecycle changed";
    return false;
  }
  const auto sym = Node::Symbol;
  const auto refresh = Node::Command({sym("pause_panel"), sym("populate_menu")});
  show_pause->kids.insert(show_pause->kids.begin() + 1, refresh);
  // Returning from paused settings can enter the screen with pause already up.
  enter->kids.push_back(Node::Command({sym("if"),
      Node::Command({Node::Command({Node::Var("this"), sym("get_game")}), sym("is_paused")}),
      refresh}));
  return true;
}

bool AddMobilePauseLayout(std::vector<Node>* roots, float aspect, bool confirmation,
                          std::string* error, bool messages_update = false) {
  const char* panel_name = messages_update ? "messages_update_panel" :
      confirmation ? "pause_exit_game_panel" : "pause_panel";
  const char* original_file = messages_update ? "../pause/settings_confirmation.milo" :
      confirmation ? "confirmation_message.milo" : "pause.milo";
  auto* file = PanelMethod(roots, panel_name, "file");
  auto* enter = PanelMethod(roots, panel_name, "enter");
  if (!file || !enter || file->kids.size() != 2 || file->kids[1].text != original_file) {
    if (error) *error = "mobile pause panel lifecycle changed";
    return false;
  }
  file->kids[1].text = messages_update ? "../pause/confirmation_message_mobile.milo" :
      confirmation ? "confirmation_message_mobile.milo" : "pause_mobile.milo";
  const auto s = Node::Symbol;
  const auto c = [](std::vector<Node> nodes) { return Node::Command(std::move(nodes)); };
  const auto f = [](float value) {
    Node node;
    node.tag = ui::dtb::kFloat;
    node.scalar = std::bit_cast<uint32_t>(value);
    return node;
  };
  const auto self = [&](std::string_view name) { return c({Node::Var("this"), s(name)}); };
  const auto read = [&](std::string_view path) { return c({s("read_file"), Node::String(path)}); };
  const auto property = [&](std::string_view name) { return Node::Property({s(name)}); };
  const auto set = [&](std::string_view object, Node field, Node value) {
    return c({s(object), s("set"), std::move(field), std::move(value)});
  };
  const auto show = [&](std::string_view object, Node value) {
    return c({s(object), s("set_showing"), std::move(value)});
  };
  const auto pose = [&](std::string_view object, float scale, float x, float z,
                        std::optional<float> horizontal_scale = std::nullopt) {
    return c({s("do"), c({s(object), s("set_local_scale"), f(horizontal_scale.value_or(scale)),
                          f(scale), f(scale)}),
                      c({s(object), s("set_local_pos"), f(x), f(0), f(z)})});
  };
  const auto style_list = [&](std::string_view name, bool portrait) {
    const auto row = Node::Var("rbbz_pause_row");
    const auto selected = c({s(name), s("selected_pos")});
    std::vector<Node> body{s("do"), Node::Array({row, selected})};
    if (name == "pause.lst")
      body.push_back(set(name, s("display_num"), Node::Int(portrait ? ui::PortraitPauseLayout::rows : 8)));
    body.push_back(set(name, s("list_resource"), s(portrait ? "portrait_prompt" : "list_popup")));
    body.push_back(c({s(name), s("refresh")}));
    body.push_back(c({s("if"), c({s("&&"), c({s(">="), row, Node::Int(0)}), c({s("!="), row, selected})}),
                      c({s(name), s("set_selected"), row})}));
    return c(std::move(body));
  };
  const auto pause = ui::PortraitPause(aspect);
  const auto prompt = ui::PortraitConfirmationLayout(aspect);
  const auto title_size = Node::Array({s("styles"), Node::Int(0), s("text_size")});
  constexpr std::string_view frame = "portrait_mobile_pause.grp";
  constexpr std::string_view revision = "rbbz_pause_layout_revision";
  constexpr std::string_view portrait_mode = "rbbz_pause_layout_portrait";
  const auto portrait = read("rbbz-mobile-layout/portrait");
  const auto new_revision = Node::Var("rbbz_new_pause_revision");
  std::vector<Node> compact{s("do")}, wide{s("do")};
  if (!confirmation) {
    compact.push_back(show(frame, s("TRUE")));
    compact.push_back(show("popup_neon", s("FALSE")));
    wide.push_back(show(frame, s("FALSE")));
    wide.push_back(show("popup_neon", s("TRUE")));
  }
  // The wide poses and label styles come from the stock Pause and confirmation scenes.
  for (const auto list : {"pause.lst", "options.lst"}) {
    if (confirmation && std::string_view(list) == "pause.lst") continue;
    compact.push_back(style_list(list, true));
    compact.push_back(confirmation
        ? pose(list, prompt.width / ui::kPortraitMenuButtonWidth,
               0, -26.f, prompt.TextWidth() / ui::kPortraitMenuButtonWidth)
        : pose(list, pause.list_scale, 0, pause.list_z));
    wide.push_back(style_list(list, false));
    wide.push_back(pose(list, 1, 0, confirmation ? -38.4226f : 82.92822f));
  }
  compact.push_back(pose("pause.lbl", 1, 0, confirmation ? 66.f : pause.title_z));
  compact.push_back(set("pause.lbl", s("width"), f(confirmation ? prompt.TextWidth() : pause.width - 24.f)));
  compact.push_back(set("pause.lbl", title_size, f(confirmation ? 16.f : pause.title_size)));
  wide.push_back(pose("pause.lbl", 1, 2.17735f, confirmation ? 40.99837f : 120.94664f));
  wide.push_back(set("pause.lbl", s("width"), f(confirmation ? 350.f : 0.f)));
  wide.push_back(set("pause.lbl", title_size, f(confirmation ? 19.087036f : 28.63057f)));
  std::vector<Node> bookmarks;
  if (!confirmation) {
    for (const auto& [object, saved] : {std::pair{"main_bg1.mesh", "rbbz_pause_background"},
                                       {"select.ihp", "rbbz_pause_hint"}}) {
      bookmarks.push_back(Node::Array({s(saved), Node::Int(0)}));
      compact.push_back(c({s("set"), property(saved), c({s(object), s("get"), s("showing")})}));
      compact.push_back(show(object, s("FALSE")));
      wide.push_back(show(object, property(saved)));
    }
  }
  const auto update = self("rbbz_update_pause_layout");
  const auto change_layout = c({s("unless"), c({s("=="), portrait, property(portrait_mode)}),
      c({s("do"), c({s("if_else"), portrait, c(std::move(compact)), c(std::move(wide))}),
          c({s("set"), property(portrait_mode), portrait})})});
  const auto poll_layout = c({s("do"), Node::Array({new_revision, read("rbbz-mobile-layout/revision")}),
      c({s("unless"), c({s("=="), new_revision, property(revision)}),
          c({s("do"), c({s("set"), property(revision), new_revision}), change_layout})})});
  enter->kids.push_back(c({s("set"), property(revision), Node::Int(uint32_t(-1))}));
  enter->kids.push_back(update);
  auto* poll = PanelMethod(roots, panel_name, "poll");
  if (poll) poll->kids.push_back(update);
  for (auto& root : *roots) {
    if (root.tag != ui::dtb::kCommand || root.kids.size() < 3 || root.kids[0].text != "new" ||
        root.kids[2].text != panel_name) continue;
    if (!poll) root.kids.push_back(Node::Array({s("poll"), update}));
    root.kids.push_back(Node::Array({s(revision), Node::Int(uint32_t(-1))}));
    root.kids.push_back(Node::Array({s(portrait_mode), Node::Int(0)}));
    root.kids.insert(root.kids.end(), bookmarks.begin(), bookmarks.end());
    root.kids.push_back(Node::Array({s("rbbz_update_pause_layout"), poll_layout}));
    return true;
  }
  if (error) *error = "mobile pause panel definition changed";
  return false;
}

bool FitFourByThreePanel(std::vector<Node>* roots, std::string_view panel,
                          std::string* error) {
  Node* enter = PanelMethod(roots, panel, "enter");
  Node scale;
  scale.tag = ui::dtb::kFloat;
  scale.scalar = std::bit_cast<uint32_t>(0.75f);
  Node statement = Node::Command({
      Node::Command({Node::Var("this"), Node::Symbol("loaded_dir")}),
      Node::Symbol("set_local_scale"),
                                  scale, scale, scale});
  if (enter) {
    enter->kids.push_back(std::move(statement));
    return true;
  }
  // A few retail panels (the Store banner among them) have no authored enter.
  for (auto& root : *roots) {
    if (root.tag == ui::dtb::kCommand && root.kids.size() >= 3 &&
        root.kids[0].text == "new" && root.kids[2].text == panel) {
      root.kids.push_back(Node::Array({Node::Symbol("enter"), std::move(statement)}));
      return true;
    }
  }
  if (error) *error = "4:3 panel definition changed: " + std::string(panel);
  return false;
}

bool FitFourByThreeHeader(std::vector<Node>* roots, std::string* error) {
  Node* refresh = PanelMethod(roots, "background_panel", "rbbz_refresh_headers");
  Node* enter = PanelMethod(roots, "background_panel", "enter");
  if (!refresh || !enter) {
    if (error) *error = "4:3 header callbacks changed";
    return false;
  }
  unsigned keys = 0;
  const auto fit_keys = [&](auto&& self, Node& node) -> void {
    if (node.tag == ui::dtb::kCommand && node.kids.size() == 6 &&
        node.kids[1].text == "set_key_val" &&
        node.kids[3].tag == ui::dtb::kArray && node.kids[3].kids.size() == 2 &&
        node.kids[3].kids[0].text == "local_xfm" && node.kids[3].kids[1].text == "x" &&
        node.kids[5].tag == ui::dtb::kInt) {
      const int x = int32_t(node.kids[5].scalar);
      node.kids[5] = Node::Int(uint32_t((x * 3) / 4 + 35));
      ++keys;
    }
    for (auto& child : node.kids) self(self, child);
  };
  fit_keys(fit_keys, *refresh);
  if (keys < 25) {
    if (error) *error = "4:3 header position keys changed";
    return false;
  }
  Node scale;
  scale.tag = ui::dtb::kFloat;
  scale.scalar = std::bit_cast<uint32_t>(0.75f);
  for (std::string_view transform : {"main_home.trans", "main_mySongs.trans", "main_store.trans",
                                     "main_inbox.trans", "main_newMessage.trans"}) {
    enter->kids.push_back(Node::Command({Node::Symbol(transform), Node::Symbol("set_local_scale"),
                                          scale, scale, scale}));
  }
  const auto arrow = [](std::string_view name, std::string_view prefix, int offset) {
    const std::string x = std::string(prefix) + "_x";
    const std::string y = std::string(prefix) + "_y";
    const std::string z = std::string(prefix) + "_z";
    return std::array<Node, 2>{
        Node::Command({Node::Symbol(name), Node::Symbol("get_local_pos"),
                       Node::Var(x), Node::Var(y), Node::Var(z)}),
        Node::Command({Node::Symbol(name), Node::Symbol("set_local_pos"),
                       Node::Command({Node::Symbol("+"), Node::Var(x), Node::Int(uint32_t(offset))}),
                       Node::Var(y), Node::Var(z)})};
  };
  const auto left = arrow("Left_arrow.grp", "rbbz_4x3_left_arrow", 100);
  const auto right = arrow("Rt_arrow.grp", "rbbz_4x3_right_arrow", -100);
  Node loaded_dir = Node::Command({Node::Var("this"), Node::Symbol("loaded_dir")});
  enter->kids.push_back(Node::Command({Node::Symbol("unless"),
      Node::Command({loaded_dir, Node::Symbol("has"),
                     Node::Array({Node::Symbol("rbbz_4x3_arrows_placed")})}),
      Node::Command({Node::Symbol("do"), left[0], left[1], right[0], right[1],
          Node::Command({loaded_dir, Node::Symbol("set"),
                         Node::Symbol("rbbz_4x3_arrows_placed"), Node::Symbol("TRUE")})})}));
  return true;
}

bool FitPortraitLibraryHeader(std::vector<Node>* roots, float aspect, std::string* error) {
  auto* enter = PanelMethod(roots, "background_panel", "enter");
  if (!enter) {
    if (error) *error = "portrait background entry changed";
    return false;
  }
  const auto f = [](float value) {
    Node node; node.tag = ui::dtb::kFloat; node.scalar = std::bit_cast<uint32_t>(value); return node;
  };
  const auto layout = ui::PortraitSongs(aspect);
  // The persistent background owns these groups. Page exits must not reset
  // them after the next page enters or while their native press Flows run.
  for (const bool right : {false, true}) {
    const auto arrow = Node::Command({Node::Var("this"), Node::Symbol("find"),
        Node::Symbol(right ? "Rt_arrow.grp" : "Left_arrow.grp")});
    enter->kids.push_back(Node::Command({arrow, Node::Symbol("set_local_scale"),
        f(ui::kPortraitSongArrowScale), f(ui::kPortraitSongArrowScale), f(ui::kPortraitSongArrowScale)}));
    enter->kids.push_back(Node::Command({arrow, Node::Symbol("set_local_pos"),
        f((right ? 1.f : -1.f) * (layout.width / 2 - ui::kPortraitSongArrowInset)),
        f(-1), f(layout.tabs_z)}));
  }
  return true;
}

bool FitMobileLibraryHeader(std::vector<Node>* roots, float aspect, std::string* error) {
  auto* enter = PanelMethod(roots, "background_panel", "enter");
  if (!enter) {
    if (error) *error = "mobile library background entry changed";
    return false;
  }
  const auto s = [](std::string_view value) { return Node::Symbol(value); };
  const auto c = [](std::vector<Node> kids) { return Node::Command(std::move(kids)); };
  const auto f = [](float value) {
    Node node;
    node.tag = ui::dtb::kFloat;
    node.scalar = std::bit_cast<uint32_t>(value);
    return node;
  };
  const auto property = [&](std::string_view name) { return Node::Property({s(name)}); };
  const auto set = [&](std::string_view name, Node value) {
    return c({Node::Var("this"), s("set"), s(name), std::move(value)});
  };
  const auto update = c({Node::Var("this"), s("rbbz_mobile_library_header")});
  enter->kids.push_back(update);
  auto* poll = PanelMethod(roots, "background_panel", "poll");
  if (poll) poll->kids.push_back(update);
  constexpr char kMode[] = "rbbz_mobile_header_mode";
  const auto mode = property(kMode);
  const auto layout = ui::PortraitSongs(aspect);
  std::vector<Node> compact{s("do")};
  std::vector<Node> restore{s("do")};
  std::vector<Node> bookmarks;
  for (const bool right : {false, true}) {
    const auto arrow = c({Node::Var("this"), s("find"), s(right ? "Rt_arrow.grp" : "Left_arrow.grp")});
    const std::string stem = right ? "rbbz_mobile_header_r_" : "rbbz_mobile_header_l_";
    for (const auto& [getter, setter, part] : {
        std::tuple{"get_local_pos", "set_local_pos", "pos"},
        std::tuple{"get_local_scale", "set_local_scale", "scale"}}) {
      std::vector<Node> snapshot{s("do")};
      std::vector<Node> get{arrow, s(getter)};
      std::vector<Node> put{arrow, s(setter)};
      std::vector<Node> values;
      for (const char axis : {'x', 'y', 'z'}) {
        const auto key = stem + part + axis;
        const auto var = Node::Var(key);
        bookmarks.push_back(Node::Array({s(key), Node::Int(0)}));
        snapshot.push_back(Node::Array({var, f(0)}));
        get.push_back(var);
        put.push_back(property(key));
        values.push_back(set(key, var));
      }
      snapshot.push_back(c(std::move(get)));
      snapshot.insert(snapshot.end(), values.begin(), values.end());
      compact.push_back(c(std::move(snapshot)));
      restore.push_back(c(std::move(put)));
    }
    const auto scale = f(ui::kPortraitSongArrowScale);
    compact.push_back(c({arrow, s("set_local_scale"), scale, scale, scale}));
    compact.push_back(c({arrow, s("set_local_pos"),
        f((right ? 1.f : -1.f) * (layout.width / 2 - ui::kPortraitSongArrowInset)),
        f(-1), f(layout.tabs_z)}));
  }
  compact.push_back(set(kMode, Node::Int(1)));
  restore.push_back(set(kMode, Node::Int(0)));
  for (auto& root : *roots) {
    if (root.tag != ui::dtb::kCommand || root.kids.size() < 3 ||
        root.kids[0].text != "new" || root.kids[2].text != "background_panel") continue;
    if (!poll) root.kids.push_back(Node::Array({s("poll"), update}));
    root.kids.push_back(Node::Array({s(kMode), Node::Int(0)}));
    root.kids.insert(root.kids.end(), bookmarks.begin(), bookmarks.end());
    root.kids.push_back(Node::Array({s("rbbz_mobile_library_header"), c({s("if_else"),
        c({s("read_file"), Node::String("rbbz-mobile-layout/songs/header")}),
        c({s("unless"), mode, c(std::move(compact))}), c({s("if"), mode, c(std::move(restore))})})}));
    return true;
  }
  if (error) *error = "mobile library background definition changed";
  return false;
}
}  // namespace

bool CaptureMainMenuInventory(const std::vector<Node>& roots, Node* inventory, std::string* why) {
  if (!inventory) { if (why) *why = "no inventory destination"; return false; }
  std::vector<Node> copy = roots;
  const Node* method = PanelMethod(&copy, "splash_panel", "check_trial");
  if (!method) { if (why) *why = "splash_panel lacks check_trial"; return false; }
  const Node* found = nullptr;
  unsigned matches = 0;
  const auto walk = [&](auto&& self, const Node& node) -> void {
    if (node.tag == ui::dtb::kArray) {
      bool start = false, exit = false;
      for (const auto& kid : node.kids) {
        start |= kid.tag == ui::dtb::kSymbol && kid.text == "splash_start";
        exit |= kid.tag == ui::dtb::kSymbol && kid.text == "splash_exit";
      }
      if (start && exit) { found = &node; ++matches; }
    }
    for (const auto& kid : node.kids) self(self, kid);
  };
  walk(walk, *method);
  if (matches != 1) {
    if (why) *why = "check_trial lacks one complete splash option array";
    return false;
  }
  *inventory = *found;
  if (why) why->clear();
  return true;
}

bool AddLoadedMainMenuRefresh(std::vector<Node>* roots, const Node& inventory,
                               bool trial_mode, std::string* why) {
  if (!roots || inventory.tag != ui::dtb::kArray) {
    if (why) *why = "no canonical splash inventory";
    return false;
  }
  auto staged = *roots;
  Node* enter = PanelMethod(&staged, "splash_screen", "enter");
  if (!enter || PanelMethod(&staged, "splash_panel", "rbbz_refresh_menu")) {
    if (why) *why = "splash_screen entry or refresh method changed";
    return false;
  }
  std::vector<std::string> rows;
  std::set<std::string> seen;
  for (const auto& kid : inventory.kids) {
    if (kid.tag == ui::dtb::kSymbol) {
      if (!seen.insert(kid.text).second) {
        if (why) *why = "canonical splash inventory repeats a row";
        return false;
      }
      rows.push_back(kid.text);
    } else if (kid.tag != ui::dtb::kIfdef && kid.tag != ui::dtb::kEndif &&
               kid.tag != 0x23) {
      if (why) *why = "canonical splash inventory has an unknown node";
      return false;
    }
  }
  if (rows.empty() || rows.front() != "splash_start" || rows.back() != "splash_exit" ||
      !seen.contains("splash_options")) {
    if (why) *why = "canonical splash inventory lacks protected rows";
    return false;
  }
  const auto sym = [](std::string_view name) { return Node::Symbol(name); };
  const auto var = [](std::string_view name) { return Node::Var(name); };
  const auto cmd = [](std::vector<Node> kids) { return Node::Command(std::move(kids)); };
  const auto query = [&](std::string_view row) {
    return cmd({sym("file_exists"), Node::String("rbbz-menu/visible/" + std::string(row))});
  };
  const auto absent = [&](std::string_view row) {
    return cmd({sym("file_exists"), Node::String("rbbz-menu/hidden/" + std::string(row))});
  };
  // The screen's enter calls check_trial *after* the panel's enter. check_trial
  // fills start.lst from the boot-filtered inventory, so a panel-enter refresh
  // is overwritten on every return. Insert directly after that one retail call.
  size_t trial_call = 0;
  size_t trial_calls = 0;
  for (size_t i = 1; i < enter->kids.size(); ++i) {
    const Node& kid = enter->kids[i];
    if (kid.tag == ui::dtb::kCommand && kid.kids.size() == 2 &&
        kid.kids[0].tag == ui::dtb::kSymbol && kid.kids[0].text == "splash_panel" &&
        kid.kids[1].tag == ui::dtb::kSymbol && kid.kids[1].text == "check_trial") {
      trial_call = i;
      ++trial_calls;
    }
  }
  if (trial_calls != 1) {
    if (why) *why = "splash_screen entry lacks one direct check_trial call";
    return false;
  }
  enter->kids.insert(enter->kids.begin() + trial_call,
      cmd({sym("set"), var("rbbz_menu_previous"), cmd({sym("start.lst"), sym("selected_sym")})}));
  enter->kids.insert(enter->kids.begin() + trial_call + 2,
      cmd({sym("splash_panel"), sym("rbbz_refresh_menu")}));
  // Adding a method may relocate the screen entry, so find the panel after its edit.
  Node* panel = nullptr;
  for (auto& root : staged)
    if (root.tag == ui::dtb::kCommand && root.kids.size() >= 3 &&
        root.kids[0].text == "new" && root.kids[2].text == "splash_panel") panel = &root;
  if (!panel) { if (why) *why = "splash_panel definition changed"; return false; }
  // Array declarations execute inside a `do`, as in retail's check_trial and
  // the generated settings populate_menu. A sibling array at method level can
  // leave options_array uninitialized when remove_elem first reads it.
  std::vector<Node> body{sym("do"),
      Node::Array({var("options_array"), cmd({sym("array"), inventory})})};
  // Trial mode is a process choice. It removes a different retail row, exactly
  // as check_trial does; the host visibility snapshot governs the remaining rows.
  const std::string trial_removed = trial_mode ? "splash_dlc" : "splash_upgrade";
  body.push_back(cmd({sym("remove_elem"), var("options_array"), sym(trial_removed)}));
  for (const auto& row : rows) {
    if (row == "splash_start" || row == "splash_options") continue;
    body.push_back(cmd({sym("if"), absent(row),
                        cmd({sym("remove_elem"), var("options_array"), sym(row)})}));
  }
  body.push_back(cmd({sym("start.lst"), sym("set_data"), var("options_array")}));
  body.push_back(cmd({sym("start.lst"), sym("set_selected"), Node::Int(0)}));
  std::vector<Node> selection{sym("switch"), var("rbbz_menu_previous")};
  for (size_t i = 0; i < rows.size(); ++i) {
    Node rank = Node::Int(0);
    for (size_t before = 0; before < i; ++before) {
      if (rows[before] == trial_removed) continue;
      Node present = rows[before] == "splash_start" || rows[before] == "splash_options"
          ? Node::Int(1)
          : cmd({sym("if_else"), query(rows[before]), Node::Int(1), Node::Int(0)});
      rank = cmd({sym("+"), std::move(rank), std::move(present)});
    }
    selection.push_back(Node::Array({sym(rows[i]),
        cmd({sym("start.lst"), sym("set_selected"), std::move(rank)})}));
  }
  body.push_back(cmd(std::move(selection)));
  // This is deliberately after both provider replacement and focus restoration.
  // The host treats the query as a one-way completion signal for this revision.
  body.push_back(cmd({sym("file_exists"), Node::String("rbbz-menu/rows-applied")}));
  panel->kids.push_back(Node::Array({sym("rbbz_refresh_menu"), cmd(std::move(body))}));
  *roots = std::move(staged);
  if (why) why->clear();
  return true;
}
namespace {
void FindTriggerCases(Node& node, std::string_view action, std::vector<Node*>* cases) {
  if (node.tag == ui::dtb::kArray && !node.kids.empty()) {
    const auto& first = node.kids[0];
    // Song list / Inbox / Recommendations use switch cases; both store panels use cond.
    if ((first.tag == ui::dtb::kSymbol && first.text == action) ||
        (first.tag == ui::dtb::kCommand && first.kids.size() == 3 &&
         first.kids[0].text == "==" && first.kids[1].tag == ui::dtb::kVar &&
         first.kids[1].text == "action" && first.kids[2].text == action)) {
      cases->push_back(&node);
      return;
    }
  }
  for (auto& child : node.kids) FindTriggerCases(child, action, cases);
}
constexpr std::array<const char*, 4> kHeaderScreens = {
    "song_select_screen", "store_menu_screen", "inbox_screen", "recommendation_screen"};
LibraryHeader AdjacentHeader(LibraryHeader current, int direction, LibraryHeaderOptions options) {
  const std::array<bool, 4> enabled = {true, options.store, options.messages, options.recommendations};
  for (int step = 1; step <= 4; ++step) {
    const int index = (static_cast<int>(current) + direction * step + 8) % 4;
    if (enabled[index]) return static_cast<LibraryHeader>(index);
  }
  return LibraryHeader::kSongs;
}
Node HeaderDestination(LibraryHeader header) {
  if (header == LibraryHeader::kStore) {
    return Node::Command({Node::Symbol("store_menu_screen"), Node::Symbol("get"),
                          Node::Symbol("which_store_screen")});
  }
  return Node::Symbol(kHeaderScreens[static_cast<int>(header)]);
}
Node HeaderArrow(int direction) {
  return Node::Command({Node::Command({Node::Symbol("background_panel"), Node::Symbol("find"),
      Node::Symbol(direction > 0 ? "arrow_rt.flow" : "arrow_lt.flow")}), Node::Symbol("activate")});
}
Node DownloadPromptQuery(const char* name) {
  return Node::Command({Node::Symbol("file_exists"),
                        Node::String(std::string("rbbz-store/discovery/") + name)});
}

Node OpenDownloadPrompt(Node target) {
  return Node::Command({Node::Symbol(ui::screen::kDownloadRefreshScreen), Node::Symbol("open"),
                        std::move(target)});
}

void RouteDownloadPromptFromPlay(std::vector<Node>* roots) {
  if (auto* hub = PanelMethod(roots, "splash_panel", "goto_main_hub"); hub && hub->kids.size() == 2) {
    hub->kids.back() = Node::Command({Node::Symbol("if_else"), DownloadPromptQuery("pending"),
        OpenDownloadPrompt(Node::Symbol("song_select_screen")), std::move(hub->kids.back())});
  }
}

void RouteDownloadPromptFromHeader(std::vector<Node>& roots) {
  for (auto& root : roots) {
    if (root.tag != ui::dtb::kCommand || root.kids.size() != 4 ||
        root.kids[0].text != "func" || root.kids[1].text != kLibraryHeaderTransition) continue;
    const Node current = Node::Command({Node::Symbol("ui"), Node::Symbol("current_screen")});
    root.kids.back() = Node::Command({Node::Symbol("if_else"),
        Node::Command({Node::Symbol("&&"), DownloadPromptQuery("pending"),
            Node::Command({Node::Symbol("=="), Node::Var("screen_b"), Node::Symbol("song_select_screen")}),
            Node::Command({Node::Symbol("!="), current, Node::Symbol("song_select_screen")})}),
        OpenDownloadPrompt(Node::Symbol("song_select_screen")), std::move(root.kids.back())});
    break;
  }
}

void PollDownloadPrompt(std::vector<Node>* roots, const char* panel) {
  const Node poll = Node::Command({Node::Symbol("if"), DownloadPromptQuery("take-hold"),
      OpenDownloadPrompt(Node::Command({Node::Symbol("ui"), Node::Symbol("current_screen")}))});
  if (auto* method = PanelMethod(roots, panel, "poll")) {
    method->kids.push_back(poll);
    return;
  }
  for (auto& root : *roots) {
    if (root.tag == ui::dtb::kCommand && root.kids.size() > 3 &&
        root.kids[0].text == "new" && root.kids[2].text == panel) {
      root.kids.push_back(Node::Array({Node::Symbol("poll"), poll}));
      return;
    }
  }
}

// Rewrite only the transition in each authored case: retain preview cleanup, store
// highlight saves and the arrow Flow. Expand Recommendations' RT helper locally,
// since its other callers must still go to Your Songs.
bool RewriteHeaderTransition(Node& node, LibraryHeader destination, int direction, const Node* song_helper) {
  if (node.tag == ui::dtb::kCommand && node.kids.size() == 2 &&
      node.kids[1].text == "go_to_song_select") {
    if (!song_helper) return false;
    std::vector<Node> body{Node::Symbol("do")};
    body.insert(body.end(), song_helper->kids.begin() + 1, song_helper->kids.end());
    node = Node::Command(std::move(body));
  }
  if (node.tag == ui::dtb::kCommand && node.kids.size() == 2 &&
      node.kids[0].text == "transition_to") {
    node.kids = {Node::Symbol(kLibraryHeaderTransition), HeaderDestination(destination),
                 Node::Int(static_cast<uint32_t>(direction))};
    return true;
  }
  if (destination != LibraryHeader::kStore) {
    std::erase_if(node.kids, [](const Node& child) {
      return child.tag == ui::dtb::kCommand && child.kids.size() >= 3 &&
             child.kids[0].text == "data_mine_mgr" && child.kids[1].text == "add_event" &&
             child.kids[2].text == "enter_store";
    });
  }
  bool found = false;
  for (auto& child : node.kids) found |= RewriteHeaderTransition(child, destination, direction, song_helper);
  return found;
}
}

namespace {
bool SameDtbShape(const Node& a, const Node& b) {
  return a.tag == b.tag && a.text == b.text && a.scalar == b.scalar &&
         std::ranges::equal(a.kids, b.kids, SameDtbShape);
}

Node* FindNode(Node& node, uint32_t tag, std::string_view first, std::string_view second = {}) {
  if (node.tag == tag && !node.kids.empty() && node.kids[0].text == first &&
      (second.empty() || (node.kids.size() > 1 && node.kids[1].text == second))) return &node;
  for (auto& child : node.kids) if (auto* found = FindNode(child, tag, first, second)) return found;
  return nullptr;
}
// The installed memory definition sizes the guest heap per platform. Xbox uses
// 137,000,000 bytes while PS3 uses 160,000,000; the generated records and the
// copied font scenes add resident allocations, so the Xbox heap gets the PS3
// definition's headroom. A larger heap changes no address the title reads.
constexpr uint32_t kXboxMainHeapBytes = 160000000;
bool RaiseXboxMainHeap(std::vector<Node>* roots, uint32_t bytes, std::string* error) {
  if (!roots) return false;
  for (auto& root : *roots) {
    if (root.tag != ui::dtb::kArray || root.kids.size() < 3 ||
        root.kids[0].tag != ui::dtb::kSymbol || root.kids[0].text != "heaps") continue;
    for (size_t i = 1; i + 1 < root.kids.size(); ++i) {
      // The platform names are #ifdef macros, not symbols; the heap definitions that
      // follow one are bare arrays ((main (size ...)) parses as an array of a name
      // symbol and a size array, not as an array named "main").
      if (root.kids[i].tag != ui::dtb::kIfdef || root.kids[i].text != "HX_XBOX") continue;
      for (size_t j = i + 1; j < root.kids.size() && root.kids[j].tag == ui::dtb::kArray; ++j) {
        auto& heap = root.kids[j];
        if (heap.kids.size() < 2 || heap.kids[0].tag != ui::dtb::kSymbol ||
            heap.kids[0].text != "main") continue;
        auto& size = heap.kids[1];
        if (size.tag != ui::dtb::kArray || size.kids.size() < 2 ||
            size.kids[0].tag != ui::dtb::kSymbol || size.kids[0].text != "size" ||
            size.kids[1].tag != ui::dtb::kInt) break;
        if (size.kids[1].scalar < bytes) size.kids[1] = Node::Int(bytes);
        return true;
      }
      break;
    }
  }
  if (error) *error = "the Xbox main heap definition changed";
  return false;
}
// The cached transition object must receive the override before goto_screen starts it.
// Ordinary transitions explicitly reset it, including when they reuse a tab transition.
bool SetHeaderAnimationBeforeGoto(Node& function, Node direction) {
  auto* jump = FindNode(function, ui::dtb::kCommand, "ui", "goto_screen");
  if (!jump) return false;
  Node setter = Node::Command({Node::Command({Node::Symbol("object"), Node::Var("screen_name")}),
      Node::Symbol("set"), Node::Symbol("rbbz_header_animation"), std::move(direction)});
  *jump = Node::Command({Node::Symbol("do"), std::move(setter), *jump});
  return true;
}
}

// Retail interprets an index gap greater than one as a wrap. Skipping a hidden
// tab breaks that inference, and two-tab rings need opposite swipes for the same
// endpoints. Trigger and mouse routes override it; keep the retail expression intact
// for every other caller. See RhythmVerse plan P9-4's animation/layout correction.
bool ConfigureLibraryHeaderAnimations(std::vector<Node>* roots, std::string* why) {
  if (!roots) { if (why) *why = "no transition definitions"; return false; }
  auto staged = *roots;
  Node* between = nullptr;
  Node* transition = nullptr;
  for (auto& root : staged) {
    if (auto* found = FindNode(root, ui::dtb::kCommand, "func", "transition_between")) between = found;
    if (auto* found = FindNode(root, ui::dtb::kCommand, "new", "TransitionScreen")) transition = found;
  }
  Node* animation = transition ? FindNode(*transition, ui::dtb::kArray, "anim_type") : nullptr;
  if (!between || between->kids.size() != 4 || between->kids[2].tag != ui::dtb::kArray ||
      !animation || animation->kids.size() != 2) {
    if (why) *why = "transition definitions lack the header animation selector";
    return false;
  }
  Node directional = *between;
  directional.kids[1] = Node::Symbol("rbbz_header_transition_between");
  directional.kids[2].kids.push_back(Node::Var("rbbz_header_direction"));
  if (!SetHeaderAnimationBeforeGoto(directional, Node::Var("rbbz_header_direction")) ||
      !SetHeaderAnimationBeforeGoto(*between, Node::Int(0))) {
    if (why) *why = "transition_between lacks goto_screen";
    return false;
  }
  const auto property = [] { return Node::Property({Node::Symbol("rbbz_header_animation")}); };
  animation->kids[1] = Node::Command({Node::Symbol("if_else"),
      Node::Command({Node::Symbol("!="), property(), Node::Int(0)}),
      Node::Command({Node::Symbol("if_else"),
          Node::Command({Node::Symbol(">"), property(), Node::Int(0)}),
          Node::Symbol("shift_right"), Node::Symbol("shift_left")}), animation->kids[1]});
  transition->kids.push_back(Node::Array({Node::Symbol("rbbz_header_animation"), Node::Int(0)}));
  staged.push_back(std::move(directional));
  staged.push_back(Node::Command({Node::Symbol("func"), Node::Symbol(kLibraryHeaderTransition),
      Node::Array({Node::Var("screen_b"), Node::Var("rbbz_header_direction")}),
      Node::Command({Node::Symbol("rbbz_header_transition_between"),
          Node::Command({Node::Symbol("ui"), Node::Symbol("current_screen")}),
          Node::Var("screen_b"), Node::Var("rbbz_header_direction")})}));
  *roots = std::move(staged);
  return true;
}

bool ConfigureLibraryHeaderBar(std::vector<Node>* roots, LibraryHeaderOptions options, std::string* why) {
  if (!roots) { if (why) *why = "no background record"; return false; }
  auto staged = *roots;
  Node* mode = PanelMethod(&staged, "background_panel", "set_offline_mode_headers");
  Node* inbox = PanelMethod(&staged, "background_panel", "update_inbox_header");
  Node* enter = PanelMethod(&staged, "background_panel", "enter");
  Node* flow = nullptr;
  if (mode) {
    for (auto& command : mode->kids) {
      if (command.tag == ui::dtb::kCommand && command.kids.size() == 4 &&
          command.kids[0].text == "if_else") {
        if (flow) { if (why) *why = "ambiguous header Flow"; return false; }
        flow = &command;
      }
    }
  }
  if (!flow || !inbox || !enter) {
    if (why) *why = "background_panel lacks its header Flow, enter or inbox callback";
    return false;
  }
  // Full LT/RT appearance whenever there is another enabled tab, regardless of sign-in.
  flow->kids[1] = Node::Symbol(options.navigation_enabled() ? "FALSE" : "TRUE");
  const auto hide = [](const char* label) {
    return Node::Command({Node::Symbol(label), Node::Symbol("set_showing"), Node::Symbol("FALSE")});
  };
  std::vector<Node> hidden;
  if (!options.store) hidden.push_back(hide("main_store.lbl"));
  if (!options.recommendations) hidden.push_back(hide("main_Home.lbl"));
  if (!options.messages) {
    hidden.push_back(hide("main_inbox.lbl"));
    hidden.push_back(hide("main_new_msg.lbl"));
    inbox->kids.push_back(hide("main_new_msg.lbl"));
  }
  mode->kids.insert(mode->kids.end(), hidden.begin(), hidden.end());
  // Search results enter store_browser_screen without the front menu's header
  // setup. Scene/Flow restoration can re-show a disabled label at its old slot,
  // overlapping an enabled label whose animation keys were compacted below.
  // Enforce only the visibility mask at the shared panel's lifecycle boundaries;
  // never restart header Flows or move animated labels from poll.
  enter->kids.insert(enter->kids.end(), hidden.begin(), hidden.end());
  if (!hidden.empty()) {
    Node* poll = PanelMethod(&staged, "background_panel", "poll");
    if (poll) {
      poll->kids.insert(poll->kids.end(), hidden.begin(), hidden.end());
    } else {
      std::vector<Node> body{Node::Symbol("poll")};
      body.insert(body.end(), hidden.begin(), hidden.end());
      // Adding a method can move its siblings; finish using mode/inbox first and
      // reacquire enter before appending the position-key edits.
      for (auto& root : staged) {
        if (root.tag == ui::dtb::kCommand && root.kids.size() >= 3 &&
            root.kids[0].text == "new" && root.kids[2].text == "background_panel") {
          root.kids.push_back(Node::Array(std::move(body)));
          break;
        }
      }
      enter = PanelMethod(&staged, "background_panel", "enter");
    }
  }
  // TextShift.anim owns the label positions throughout a transition, so moving
  // transforms after a snap would be overwritten on the next frame. Reauthor its
  // existing X keys once the scene is loaded, before the screen's jump_to_header.
  // Its five endpoints are Recommendations/Songs/Store/Messages/Recommendations.
  // Keep the retail offscreen wrap keys, scale, colour, and all unrelated tracks.
  const std::array<bool, 4> visible = {options.recommendations, true, options.store, options.messages};
  constexpr std::array<const char*, 5> transforms = {"main_home.trans", "main_mySongs.trans",
      "main_store.trans", "main_inbox.trans", "main_newMessage.trans"};
  constexpr std::array<int, 4> slots = {-345, -43, 91, 226};
  if (!(options.store && options.messages && options.recommendations)) {
    for (int frame = 0; frame <= 4; ++frame) {
      const int current = frame % 4;
      int slot = 0;
      for (int offset = 0; offset < 4; ++offset) {
        const int header = (current + offset) % 4;
        if (!visible[header]) continue;
        const int x = header == 0 && slot == 3 ? 235 : slots[slot];
        const auto set_x = [&](int transform) {
          enter->kids.push_back(Node::Command({
              Node::Command({Node::Var("this"), Node::Symbol("find"), Node::Symbol("TextShift.anim")}),
              Node::Symbol("set_key_val"),
              Node::Command({Node::Var("this"), Node::Symbol("find"), Node::Symbol(transforms[transform])}),
              Node::Array({Node::Symbol("local_xfm"), Node::Symbol("x")}),
              Node::Int(frame * 10), Node::Int(static_cast<uint32_t>(x))}));
        };
        set_x(header);
        if (header == 3) set_x(4);  // Messages' badge follows its header.
        ++slot;
      }
    }
  }
  *roots = std::move(staged);
  return true;
}

namespace {
Node HeaderPredicate(std::string_view name) {
  return Node::Command({Node::Symbol("file_exists"),
                        Node::String("rbbz-menu/" + std::string(name))});
}
Node HeaderMask() {
  // A single expression is used for the label group and both trigger routes.
  // Bits are Store, Messages, Recommendations, in that order.
  const auto choice = [](Node predicate, Node yes, Node no) {
    return Node::Command({Node::Symbol("if_else"), std::move(predicate),
                          std::move(yes), std::move(no)});
  };
  const auto rec = [&choice](int base) {
    return choice(HeaderPredicate("recommendations"), Node::Int(base | 4), Node::Int(base));
  };
  return choice(HeaderPredicate("rhythmverse"),
      choice(HeaderPredicate("messages"), rec(3), rec(1)),
      choice(HeaderPredicate("messages"), rec(2), rec(0)));
}
Node SetHeaderLabel(std::string_view name, bool showing) {
  return Node::Command({Node::Symbol(name), Node::Symbol("set_showing"),
                        Node::Symbol(showing ? "TRUE" : "FALSE")});
}
void HeaderPositionCommands(int mask, std::vector<Node>* body) {
  constexpr std::array<const char*, 5> transforms = {"main_home.trans", "main_mySongs.trans",
      "main_store.trans", "main_inbox.trans", "main_newMessage.trans"};
  constexpr std::array<int, 4> slots = {-345, -43, 91, 226};
  const std::array<bool, 4> visible = {bool(mask & 4), true, bool(mask & 1), bool(mask & 2)};
  for (int frame = 0; frame <= 4; ++frame) {
    int slot = 0;
    for (int offset = 0; offset < 4; ++offset) {
      const int header = (frame + offset) % 4;
      if (!visible[header]) continue;
      const int x = header == 0 && slot == 3 ? 235 : slots[slot];
      const auto set_x = [&](int transform) {
        body->push_back(Node::Command({
            Node::Command({Node::Var("this"), Node::Symbol("find"), Node::Symbol("TextShift.anim")}),
            Node::Symbol("set_key_val"),
            Node::Command({Node::Var("this"), Node::Symbol("find"), Node::Symbol(transforms[transform])}),
            Node::Array({Node::Symbol("local_xfm"), Node::Symbol("x")}),
            Node::Int(frame * 10), Node::Int(static_cast<uint32_t>(x))}));
      };
      set_x(header);
      if (header == 3) set_x(4);
      ++slot;
    }
  }
}
}  // namespace

bool ConfigureLibraryHeaderRuntimeBar(std::vector<Node>* roots, std::string* why) {
  if (!roots) { if (why) *why = "no runtime background record"; return false; }
  // Use the complete retail group as the base. Its static path adds no hides or
  // compacted keys, so a later On transition has every original label to restore.
  auto staged = *roots;
  if (!ConfigureLibraryHeaderBar(&staged, {true, true, true}, why)) return false;
  auto* mode = PanelMethod(&staged, "background_panel", "set_offline_mode_headers");
  auto* inbox = PanelMethod(&staged, "background_panel", "update_inbox_header");
  auto* enter = PanelMethod(&staged, "background_panel", "enter");
  if (!mode || !inbox || !enter || inbox->kids.size() < 3 ||
      inbox->kids[1].tag != ui::dtb::kArray || inbox->kids[1].kids.size() != 1 ||
      inbox->kids[1].kids[0].tag != ui::dtb::kVar) {
    if (why) *why = "runtime background panel callbacks changed";
    return false;
  }
  Node* flow = nullptr;
  for (auto& command : mode->kids)
    if (command.tag == ui::dtb::kCommand && command.kids.size() == 4 &&
        command.kids[0].text == "if_else") flow = &command;
  if (!flow) { if (why) *why = "runtime background Flow changed"; return false; }
  flow->kids[1] = Node::Command({Node::Symbol("=="), HeaderMask(), Node::Int(0)});
  // A mask can change while the background panel stays loaded. Re-run the
  // authored Flow choice only at the refresh boundary; a label-only poll would
  // leave LT/RT and offline styling in their previous state.
  const Node refresh_flow = *flow;
  // Store entry can reactivate the retail online Flow without changing the
  // enabled tabs. Apply the same visibility mask after that Flow runs.
  *flow = Node::Command({Node::Var("this"), Node::Symbol("rbbz_refresh_headers")});
  // The badge's retail callback remains authoritative for the new-message count.
  // Remember its most recent count so an Off -> On change can invoke the same
  // callback and restore the badge only when retail would have drawn it.
  inbox->kids.insert(inbox->kids.begin() + 2,
      Node::Command({Node::Symbol("set"), Node::Var("rbbz_header_new_msgs"),
                     inbox->kids[1].kids[0]}));
  inbox->kids.push_back(Node::Command({Node::Symbol("if"),
      Node::Command({Node::Symbol("=="), HeaderPredicate("messages"), Node::Int(0)}),
      SetHeaderLabel("main_new_msg.lbl", false)}));
  auto* panel = static_cast<Node*>(nullptr);
  for (auto& root : staged)
    if (root.tag == ui::dtb::kCommand && root.kids.size() >= 3 &&
        root.kids[0].text == "new" && root.kids[2].text == "background_panel") panel = &root;
  if (!panel) { if (why) *why = "runtime background definition changed"; return false; }
  std::vector<Node> refresh{Node::Symbol("rbbz_refresh_headers"),
      Node::Command({Node::Symbol("set"), Node::Var("rbbz_header_mask"), HeaderMask()}),
      refresh_flow};
  for (int mask = 0; mask < 8; ++mask) {
    std::vector<Node> body{Node::Symbol("do"),
        SetHeaderLabel("main_store.lbl", mask & 1),
        SetHeaderLabel("main_inbox.lbl", mask & 2),
        SetHeaderLabel("main_Home.lbl", mask & 4)};
    if (!(mask & 2)) body.push_back(SetHeaderLabel("main_new_msg.lbl", false));
    HeaderPositionCommands(mask, &body);
    refresh.push_back(Node::Command({Node::Symbol("if"),
        Node::Command({Node::Symbol("=="), Node::Var("rbbz_header_mask"), Node::Int(mask)}),
        Node::Command(std::move(body))}));
  }
  refresh.push_back(Node::Command({Node::Var("this"),
      Node::Symbol("update_inbox_header"), Node::Var("rbbz_header_new_msgs")}));
  refresh.push_back(Node::Command({Node::Symbol("file_exists"),
      Node::String("rbbz-menu/headers-applied")}));
  panel->kids.push_back(Node::Array(std::move(refresh)));
  // Appending the method relocates the panel children; reacquire before editing.
  enter = PanelMethod(&staged, "background_panel", "enter");
  if (!enter) { if (why) *why = "runtime background entry relocated"; return false; }
  const auto call = [] { return Node::Command({Node::Var("this"), Node::Symbol("rbbz_refresh_headers")}); };
  enter->kids.push_back(call());
  auto* poll = PanelMethod(&staged, "background_panel", "poll");
  Node changed = Node::Command({Node::Symbol("!="), HeaderMask(), Node::Var("rbbz_header_mask")});
  Node update = Node::Command({Node::Symbol("if"), std::move(changed), call()});
  if (poll) poll->kids.push_back(std::move(update));
  else {
    for (auto& root : staged)
      if (root.tag == ui::dtb::kCommand && root.kids.size() >= 3 &&
          root.kids[0].text == "new" && root.kids[2].text == "background_panel") {
        root.kids.push_back(Node::Array({Node::Symbol("poll"), std::move(update)}));
        break;
      }
  }
  *roots = std::move(staged);
  return true;
}

bool RouteLibraryHeaderNavigation(std::vector<Node>* roots, LibraryHeader current,
                                   LibraryHeaderOptions options, std::string* why) {
  if (!roots) { if (why) *why = "no navigation record"; return false; }
  auto staged = *roots;
  const std::array<std::vector<const char*>, 4> panels = {{
      {"song_select_panel"}, {"store_menu_panel", "store_browser_panel"},
      {"inbox_panel"}, {"recommendation_panel"}}};
  for (const char* panel : panels[static_cast<int>(current)]) {
    Node* buttons = PanelMethod(&staged, panel, "BUTTON_DOWN_MSG");
    const Node* helper = PanelMethod(&staged, panel, "go_to_song_select");
    // Keep the authored departure work (preview shutdown, highlight saves, etc.)
    // for direct mouse destinations too, before the trigger cases are rewritten.
    std::array<Node, 2> click_templates;
    for (int side = 0; side < 2; ++side) {
      std::vector<Node*> cases;
      if (buttons) FindTriggerCases(*buttons, side == 0 ? "kAction_PageDown" : "kAction_PageUp", &cases);
      if (cases.size() != 1) {
        if (why) *why = std::string(panel) + " lacks its mouse departure template";
        return false;
      }
      click_templates[side] = *cases[0];
    }
    std::vector<Node> click_routes{Node::Symbol("cond")};
    const std::array<bool, 4> enabled = {true, options.store, options.messages, options.recommendations};
    for (int target = 0; target < 4; ++target) {
      if (!enabled[target] || target == static_cast<int>(current)) continue;
      const int distance = (target - static_cast<int>(current) + 4) % 4;
      const int direction = distance <= 2 ? 1 : -1;
      Node route = click_templates[direction > 0 ? 0 : 1];
      route.kids[0] = Node::Command({Node::Symbol("file_exists"),
          Node::String(std::string("rbbz-mouse/header/") + panel + "/" + std::to_string(target))});
      if (current == LibraryHeader::kSongs && route.kids.size() == 2 &&
          route.kids[1].kids.size() >= 4 && route.kids[1].kids[0].text == "if")
        route.kids[1].kids[1] = Node::Symbol("TRUE");
      if (!RewriteHeaderTransition(route, static_cast<LibraryHeader>(target),
                                   direction, helper)) {
        if (why) *why = std::string(panel) + " lacks its mouse header transition";
        return false;
      }
      click_routes.push_back(std::move(route));
    }
    for (int direction : {1, -1}) {
      std::vector<Node*> cases;
      if (buttons) FindTriggerCases(*buttons,
          direction > 0 ? "kAction_PageDown" : "kAction_PageUp", &cases);
      if (cases.size() != 1) {
        if (why) *why = std::string(panel) + " lacks its unique trigger case";
        return false;
      }
      Node& kase = *cases[0];
      const LibraryHeader next = AdjacentHeader(current, direction, options);
      if (next == current) {
        kase.kids = {kase.kids[0], HeaderArrow(direction)};
        continue;
      }
      if (current == LibraryHeader::kSongs) {
        if (kase.kids.size() != 2 || kase.kids[1].tag != ui::dtb::kCommand ||
            kase.kids[1].kids.size() < 4 || kase.kids[1].kids[0].text != "if") {
          if (why) *why = "song list lacks its offline navigation gate";
          return false;
        }
        kase.kids[1].kids[1] = Node::Symbol("TRUE");
      }
      if (!RewriteHeaderTransition(kase, next, direction, helper)) {
        if (why) *why = std::string(panel) + " lacks its header transition";
        return false;
      }
    }
    if (click_routes.size() > 1) {
      Node command = Node::Command(std::move(click_routes));
      if (auto* poll = PanelMethod(&staged, panel, "poll")) {
        poll->kids.push_back(std::move(command));
      } else {
        for (auto& root : staged) {
          if (root.tag == ui::dtb::kCommand && root.kids.size() >= 3 &&
              root.kids[0].text == "new" && root.kids[2].text == panel) {
            root.kids.push_back(Node::Array({Node::Symbol("poll"), std::move(command)}));
            break;
          }
        }
      }
    }
  }
  *roots = std::move(staged);
  return true;
}

bool RouteLibraryHeaderRuntimeNavigation(std::vector<Node>* roots,
                                          LibraryHeader current, std::string* why) {
  if (!roots) { if (why) *why = "no runtime navigation record"; return false; }
  std::array<std::vector<Node>, 8> variants;
  for (int mask = 0; mask < 8; ++mask) {
    variants[mask] = *roots;
    if (!RouteLibraryHeaderNavigation(&variants[mask], current,
                                      {bool(mask & 1), bool(mask & 2), bool(mask & 4)}, why))
      return false;
  }
  auto staged = variants[7];  // includes all direct mouse destinations
  const std::array<std::vector<const char*>, 4> panels = {{
      {"song_select_panel"}, {"store_menu_panel", "store_browser_panel"},
      {"inbox_panel"}, {"recommendation_panel"}}};
  for (const char* panel : panels[static_cast<int>(current)]) {
    for (const char* action : {"kAction_PageDown", "kAction_PageUp"}) {
      std::vector<Node*> target;
      auto* buttons = PanelMethod(&staged, panel, "BUTTON_DOWN_MSG");
      if (buttons) FindTriggerCases(*buttons, action, &target);
      if (target.size() != 1) {
        if (why) *why = std::string(panel) + " lacks its runtime trigger";
        return false;
      }
      std::vector<Node> branches{Node::Symbol("cond")};
      for (int mask = 0; mask < 8; ++mask) {
        auto* variant_buttons = PanelMethod(&variants[mask], panel, "BUTTON_DOWN_MSG");
        std::vector<Node*> cases;
        if (variant_buttons) FindTriggerCases(*variant_buttons, action, &cases);
        if (cases.size() != 1 || cases[0]->kids.size() < 2) {
          if (why) *why = std::string(panel) + " lacks one runtime mask route";
          return false;
        }
        std::vector<Node> body{Node::Symbol("do")};
        body.insert(body.end(), cases[0]->kids.begin() + 1, cases[0]->kids.end());
        branches.push_back(Node::Array({
            Node::Command({Node::Symbol("=="), HeaderMask(), Node::Int(mask)}),
            Node::Command(std::move(body))}));
      }
      target[0]->kids = {target[0]->kids[0], Node::Command(std::move(branches))};
    }
  }
  *roots = std::move(staged);
  return true;
}

bool ConfigureMessagesUpdateInbox(std::vector<Node>* roots, std::string* why) {
  if (!roots) { if (why) *why = "no inbox record"; return false; }
  auto staged = *roots;
  Node* help = PanelMethod(&staged, "inbox_panel", "update_inline_help");
  Node* buttons = PanelMethod(&staged, "inbox_panel", "BUTTON_DOWN_MSG");
  Node* enter = PanelMethod(&staged, "inbox_panel", "enter");
  std::vector<Node*> start_cases;
  if (buttons) FindTriggerCases(*buttons, "kAction_Start", &start_cases);
  if (!help || !enter || start_cases.size() != 1 || start_cases[0]->kids.size() != 3 ||
      start_cases[0]->kids[1].tag != ui::dtb::kCommand ||
      start_cases[0]->kids[1].kids.empty() ||
      start_cases[0]->kids[1].kids[0].text != "options_screen" ||
      start_cases[0]->kids[2].tag != ui::dtb::kCommand ||
      start_cases[0]->kids[2].kids.empty() ||
      start_cases[0]->kids[2].kids[0].text != "ui") {
    if (why) *why = "inbox START action changed";
    return false;
  }
  Node* token = nullptr;
  auto find_token = [&](auto&& self, Node& node) -> void {
    if (node.tag == ui::dtb::kCommand && node.kids.size() == 4 &&
        node.kids[0].text == "InlineHelp.ihp" &&
        node.kids[1].text == "set_action_token" &&
        node.kids[2].text == "kAction_Start" &&
        node.kids[3].text == "inline_help_options") {
      if (!token) token = &node;
      else token = help;  // Ambiguous retail shape: refuse instead of patching one copy.
      return;
    }
    for (auto& child : node.kids) self(self, child);
  };
  find_token(find_token, *help);
  if (!token || token == help) {
    if (why) *why = "inbox START inline-help token changed";
    return false;
  }
  // D6: the query reads the *active* feed. A network answer can arrive after the
  // payload was built, so both the hint and action must consult it on use.
  const auto available = [] {
    return Node::Command({Node::Symbol("file_exists"),
                          Node::String("rbbz-messages/update/available")});
  };
  token->kids[3] = Node::Symbol("inline_help_update_game");
  *token = Node::Command({Node::Symbol("if"), available(), std::move(*token)});
  *start_cases[0] = Node::Array({Node::Symbol("kAction_Start"),
      Node::Command({Node::Symbol("if"), available(),
          Node::Command({Node::Symbol("do"),
              Node::Command({Node::Symbol("messages_update_screen"), Node::Symbol("set"),
                             Node::Symbol("back_screen"), Node::Symbol("inbox_screen")}),
              Node::Command({Node::Symbol("ui"), Node::Symbol("goto_screen"),
                             Node::Symbol("messages_update_screen")})})})});
  // A fetched answer can land while Messages is idle. One cheap query per poll
  // refreshes the guest's own InlineHelp only when availability changes.
  constexpr const char* kLast = "rbbz_messages_update_available_last";
  enter->kids.push_back(Node::Command({Node::Symbol("set"), Node::Var(kLast), available()}));
  const Node refresh = Node::Command({Node::Symbol("if"),
      Node::Command({Node::Symbol("!="), available(), Node::Var(kLast)}),
      Node::Command({Node::Symbol("do"),
          Node::Command({Node::Symbol("set"), Node::Var(kLast), available()}),
          Node::Command({Node::Var("this"), Node::Symbol("update_inline_help")})})});
  if (Node* poll = PanelMethod(&staged, "inbox_panel", "poll")) {
    poll->kids.push_back(refresh);
  } else {
    for (auto& root : staged) {
      if (root.tag == ui::dtb::kCommand && root.kids.size() >= 3 &&
          root.kids[0].text == "new" && root.kids[2].text == "inbox_panel") {
        root.kids.push_back(Node::Array({Node::Symbol("poll"), refresh}));
        break;
      }
    }
  }
  for (auto& node : ui::screen::MessagesUpdateRoots()) staged.push_back(std::move(node));
  *roots = std::move(staged);
  if (why) why->clear();
  return true;
}

namespace {

Node* UniqueLocaleString(std::vector<Node>& roots, std::string_view key) {
  Node* target = nullptr;
  for (auto& root : roots) {
    if (root.tag != ui::dtb::kArray || root.kids.empty() ||
        root.kids[0].tag != ui::dtb::kSymbol || root.kids[0].text != key)
      continue;
    if (target || root.kids.size() != 2 || root.kids[1].tag != ui::dtb::kString)
      return nullptr;
    target = &root.kids[1];
  }
  return target;
}

bool ReplaceRequiredLocaleValue(std::vector<Node>& roots, std::string_view key,
                                std::string_view value) {
  auto* target = UniqueLocaleString(roots, key);
  if (!target || value.empty()) return false;
  target->text = value;
  return true;
}

std::string_view GuestLocaleId(std::string_view record) {
  constexpr std::string_view prefix = "ui/locale/";
  if (!record.starts_with(prefix)) return "eng";
  record.remove_prefix(prefix.size());
  return record.substr(0, record.find('/'));
}

}  // namespace

bool SetRefreshRowLabel(std::vector<ui::dtb::Node>* roots, bool refresh_row_active,
                        std::string_view locale) {
  return roots && refresh_row_active &&
         ReplaceRequiredLocaleValue(*roots, menu_options::kDlcRowKey,
                                    localization::Text(locale, "recomp.library.refresh_songs"));
}

namespace {

// The credit sections the project prefixes, and the rows it puts there (owner request,
// 2026-10-19; the third-party thanks added 2026-10-21). The retail DTA and the Ultimate
// payload's own DTA are told apart by the heading of their first section; a file whose heading
// is neither is a different document and is left alone.
constexpr std::string_view kRetailCreditsHeading = "Core Development Team";
constexpr std::string_view kUltimateCreditsHeading =
    "Rock Band Blitz Ultimate 2.0 Development Team";
constexpr std::string_view kRecompilationName = "Gabriel Fávero";
constexpr std::string_view kUltimateName = "Synchrony";

// Everything the build stands on, under its own heading (owner request, 2026-10-21; the adapted
// layout art added 2026-10-29): the recompiler it runs on and the research behind it, the Rock
// Band 3 recompilation whose hooks are ported here, the catalogue and asset tools that carry the
// content it shows, and the artists whose button and controller layouts the schemes adapt
// (assets/controller/Attributions.txt). One table, read by both credit files, so the two cannot
// drift. Both columns stay well inside what the retail screen already draws - its own longest
// role is 53 characters, its longest name 36.
struct CreditRow {
  std::string_view role_key;
  std::string_view name;
  bool translate_name = false;
};
constexpr CreditRow kThanksRows[] = {
    {"recomp.credits.recompiler", "ReXGlue Team"},
    {"recomp.credits.static_recompiler", "XenonRecomp"},
    {"recomp.credits.emulation", "Xenia Project"},
    {"recomp.credits.engine", "band3_recomp by ihatecompvir"},
    {"recomp.credits.store", "RhythmVerse"},
    {"recomp.credits.asset_tools", "MiloLib"},
    {"recomp.credits.song_format", "Onyx Music Game Toolkit"},
    {"recomp.credits.button_layouts", "Nicolae (XELU) Berbece, Paul Paun"},
    {"recomp.credits.controller_layouts", "Nicolae (XELU) Berbece, Paul Paun"},
    {"recomp.credits.switch_layouts", "zacksly"},
    {"recomp.credits.steam_deck_layouts", "recomp.credits.official_artwork", true},
    {"recomp.credits.quest_layouts", "recomp.credits.official_artwork", true},
};

bool IsArrayWithSymbol(const Node& node, std::string_view symbol) {
  return node.tag == ui::dtb::kArray && !node.kids.empty() &&
         node.kids[0].tag == ui::dtb::kSymbol &&
         std::string_view(node.kids[0].text) == symbol;
}

constexpr char kAudioBassBoostToken[] = "rbbz_av_bass_boost";
constexpr char kAudioEnabledToken[] = "rbbz_av_enabled";
constexpr char kAudioDisabledToken[] = "rbbz_av_disabled";

bool RetargetAudioBassBoost(std::vector<Node>* roots, std::string* error) {
  auto* populate = PanelMethod(roots, "av_options_panel", "enter_audio_video");
  auto* select = PanelMethod(roots, "av_options_panel", "SELECT_MSG");
  const auto find_row = [](auto&& self, Node& node) -> Node* {
    if (IsArrayWithSymbol(node, "av_bass_boost")) return &node;
    for (auto& kid : node.kids) {
      if (auto* match = self(self, kid)) return match;
    }
    return nullptr;
  };
  auto* row = populate ? find_row(find_row, *populate) : nullptr;
  auto* action = select ? find_row(find_row, *select) : nullptr;
  if (!row || !action || row->kids.size() != 2 || row->kids[1].tag != ui::dtb::kCommand) {
    if (error) *error = "native audio bass-boost row or selection changed";
    return false;
  }
  auto& value = row->kids[1].kids;
  if (value.size() != 4 || value[0].tag != ui::dtb::kSymbol || value[0].text != "if_else" ||
      value[2].tag != ui::dtb::kSymbol || value[2].text != "enabled_token" ||
      value[3].tag != ui::dtb::kSymbol || value[3].text != "disabled_token") {
    if (error) *error = "native audio bass-boost value changed";
    return false;
  }
  row->kids[0].text = kAudioBassBoostToken;
  action->kids[0].text = kAudioBassBoostToken;
  value[2].text = kAudioEnabledToken;
  value[3].text = kAudioDisabledToken;
  return true;
}

bool AddAudioLocale(std::vector<Node>* roots, std::string_view locale, std::string* error) {
  constexpr std::string_view kRetailSeparator = " | %s";
  auto* retail = UniqueLocaleString(*roots, "av_bass_boost");
  if (!retail || !retail->text.ends_with(kRetailSeparator)) {
    if (error) *error = "native audio bass-boost locale format changed";
    return false;
  }
  auto caption = retail->text.substr(0, retail->text.size() - kRetailSeparator.size());
  caption += locale == "fre" ? " : %s" : ": %s";
  return ui::screen::AddLocaleEntry(roots, kAudioBassBoostToken, caption, error) &&
         ui::screen::AddLocaleEntry(roots, kAudioEnabledToken,
                                   localization::Text(locale, "recomp.audio.enabled"), error) &&
         ui::screen::AddLocaleEntry(roots, kAudioDisabledToken,
                                   localization::Text(locale, "recomp.audio.disabled"), error);
}

struct UltimateLocaleRecord {
  std::vector<Node> shared;
  std::vector<std::pair<std::string_view, std::string_view>> tokens;
  std::vector<Node> conditional;
  ui::dtb::RootHeader header;
};

using LocaleToken = std::pair<std::string_view, std::string_view>;
constexpr LocaleToken kUltimateModTokens[] = {
    {"screenshot_taken", "recomp.results.screenshot_saved"},
    {"take_screenshot", "recomp.results.save_screenshot"},
    {"mod_settings", "ultimate.settings.mod"},
    {"mod_game", "ultimate.settings.gameplay"},
    {"mod_visual", "ultimate.settings.visual"},
    {"mod_other", "ultimate.settings.other"},
    {"reboot_warning", "ultimate.settings.reboot_warning"},
    {"server_url", "ultimate.settings.server_address"},
    {"os_unlock_all", "ultimate.settings.unlock_all"},
    {"os_precision", "ultimate.settings.precision"},
    {"os_disable_dof", "ultimate.settings.disable_depth_of_field"},
    {"os_disable_rw", "ultimate.settings.disable_track_wiggles"},
    {"os_force_skybox", "ultimate.settings.force_skybox"},
    {"os_server_url", "ultimate.settings.redirect_server"},
    {"os_server_ssl", "ultimate.settings.use_ssl"},
    {"os_p9dlc", "ultimate.settings.load_beatles_dlc"},
    {"os_hud_settings", "ultimate.settings.hud"},
    {"os_hide_hud", "ultimate.settings.hide_hud"},
    {"os_hide_hud0", "ultimate.settings.hide_hud_off"},
    {"os_goldprogress", "ultimate.settings.show_gold_progress"},
    {"os_progressbar", "ultimate.settings.show_progress_bar"},
    {"os_show_timer", "ultimate.settings.show_song_timer"},
    {"os_show_pb", "ultimate.settings.show_personal_best"},
    {"os_show_steak", "ultimate.settings.show_note_streak"},
    {"os_input_viewer", "ultimate.settings.show_input_viewer"},
    {"os_plot_settings", "ultimate.settings.scenery"},
    {"os_disable_plots", "ultimate.settings.disable_scenery"},
    {"os_force_plot", "ultimate.settings.force_scenery"},
    {"default", "ultimate.settings.default"},
    {"high", "ultimate.settings.high"},
    {"low", "ultimate.settings.low"},
    {"os_letterbox", "ultimate.settings.letterboxing"},
    {"os_cameraangle", "ultimate.settings.camera_angle"},
    {"os_gems_fmt", "ultimate.settings.gems"},
    {"os_speedmod", "ultimate.settings.game_speed"},
    {"plot_bodega_a", "ultimate.scenery.bodega"},
    {"plot_bodegapartment_a", "ultimate.scenery.bodega_apartment"},
    {"plot_brownstone_a", "ultimate.scenery.brownstone_a"},
    {"plot_brownstone_b", "ultimate.scenery.brownstone_b"},
    {"plot_bus_used_car", "ultimate.scenery.used_cars"},
    {"plot_firehouse_townhall", "ultimate.scenery.firehouse_town_hall"},
    {"plot_gasstation_a", "ultimate.scenery.gas_station"},
    {"plot_hotel_a", "ultimate.scenery.hotel"},
    {"plot_quickmart_a", "ultimate.scenery.quickmart"},
    {"plot_stores_a", "ultimate.scenery.stores"},
    {"plot_subway_a", "ultimate.scenery.subway"},
    {"plot_subwaylong_a", "ultimate.scenery.long_subway"},
    {"plot_theater_a", "ultimate.scenery.theater"},
    {"plot_tokyo_a", "ultimate.scenery.tokyo_a"},
    {"plot_tokyo_b", "ultimate.scenery.tokyo_b"},
    {"plot_tokyo_c", "ultimate.scenery.tokyo_c"},
    {"no_skybox", "ultimate.scenery.no_skybox"},
    {"default_skybox", "ultimate.scenery.default_skybox"},
    {"personal_best", "ultimate.results.personal_best"},
    {"personal_best_msg", "ultimate.results.personal_best_score"},
    {"previous_best_msg", "ultimate.results.previous_best_score"},
    {"new_pb", "ultimate.results.new_best"},
    {"your_best", "ultimate.results.your_best"},
    {"on", "ultimate.settings.on"},
    {"off", "ultimate.settings.off"},
    {"search", "recomp.search.keyboard_title"},
    {"search_for_song", "ultimate.search.title"},
    {"search_for_song_desc", "ultimate.search.description"},
};

constexpr LocaleToken kUltimateSourceTokens[] = {
    {"customs", "ultimate.source.customs"},
    {"djhero2_beta", "ultimate.source.djhero2_beta"},
    {"djhero2dlc", "ultimate.source.djhero2dlc"},
    {"djhero_beta", "ultimate.source.djhero_beta"},
    {"djherodlc", "ultimate.source.djherodlc"},
    {"gh", "ultimate.source.gh"},
    {"gh1_beta", "ultimate.source.gh1_beta"},
    {"gh2_beta", "ultimate.source.gh2_beta"},
    {"gh2dlc", "ultimate.source.gh2dlc"},
    {"gh3_beta", "ultimate.source.gh3_beta"},
    {"gh3dlc", "ultimate.source.gh3dlc"},
    {"gh5_beta", "ultimate.source.gh5_beta"},
    {"gh5dlc", "ultimate.source.gh5dlc"},
    {"gh6_beta", "ultimate.source.gh6_beta"},
    {"gh80s_beta", "ultimate.source.gh80s_beta"},
    {"ghdlc", "ultimate.source.ghdlc"},
    {"ghwordlc", "ultimate.source.ghwordlc"},
    {"ghwtdlc", "ultimate.source.ghwtdlc"},
    {"jd", "ultimate.source.jd"},
    {"lipsdlc", "ultimate.source.lipsdlc"},
    {"meme", "ultimate.source.meme"},
    {"pgdlc", "ultimate.source.pgdlc"},
    {"rb1_beta", "ultimate.source.rb1_beta"},
    {"rb1_dlc", "ultimate.source.rb1_dlc"},
    {"rb2_beta", "ultimate.source.rb2_beta"},
    {"rb3_beta", "ultimate.source.rb3_beta"},
    {"rb3_dlc", "ultimate.source.rb3_dlc"},
    {"rb4_dlc", "ultimate.source.rb4_dlc"},
    {"rb4dlc", "ultimate.source.rb4dlc"},
    {"rhythmverse", "ultimate.source.rhythmverse"},
    {"rrdlc", "ultimate.source.rrdlc"},
    {"rs2014dlc", "ultimate.source.rs2014dlc"},
    {"rsdlc", "ultimate.source.rsdlc"},
    {"scgmd", "ultimate.source.scgmd"},
    {"ssdlc", "ultimate.source.ssdlc"},
    {"ssgdlc", "ultimate.source.ssgdlc"},
    {"ugc", "ultimate.source.ugc"},
    {"ugc_plus", "ultimate.source.ugc_plus"},
    {"ugc_rv", "ultimate.source.ugc_rv"},
    {"yargdlc", "ultimate.source.yargdlc"},
};

bool ReadUltimateLocale(const RecordReader& read, const std::string& path,
                        std::span<const LocaleToken> tokens, bool mod, UltimateLocaleRecord* out,
                        std::string* error) {
  std::vector<uint8_t> bytes;
  std::vector<Node> nodes;
  if (!read(path, &bytes, error) ||
      !ui::dtb::Parse(bytes.data(), bytes.size(), &nodes, &out->header, error))
    return false;

  bool include_sources = false;
  std::map<std::string_view, std::string_view> moved;
  for (size_t i = 0; i < nodes.size(); ++i) {
    auto& node = nodes[i];
    if (mod && i == 0) include_sources = node.tag == 0x21 && node.text == "locale_sources.dta";
    if (mod && node.tag == ui::dtb::kIfdef && node.text == "HX_PS3") {
      // Keep both OS-dependent definitions under the same #ifdef / #else as the installed record.
      constexpr uint32_t kElse = 0x08;
      if (!out->conditional.empty() || i + 4 >= nodes.size() ||
          !IsArrayWithSymbol(nodes[i + 1], "os_online_acc") || nodes[i + 2].tag != kElse ||
          !IsArrayWithSymbol(nodes[i + 3], "os_online_acc") ||
          nodes[i + 4].tag != ui::dtb::kEndif) {
        if (error) *error = "Ultimate locale platform conditional changed";
        return false;
      }
      for (const size_t j : {i + 1, i + 3}) {
        if (nodes[j].kids.size() != 2 || nodes[j].kids[1].tag != ui::dtb::kString) {
          if (error) *error = "Ultimate online achievements label changed shape";
          return false;
        }
      }
      out->conditional.assign(nodes.begin() + i, nodes.begin() + i + 5);
      i += 4;
      continue;
    }
    if (node.tag == ui::dtb::kArray && node.kids.size() == 2 &&
        node.kids[0].tag == ui::dtb::kSymbol && node.kids[1].tag == ui::dtb::kString) {
      const auto match = std::ranges::find(tokens, std::string_view(node.kids[0].text), &LocaleToken::first);
      if (match != tokens.end()) {
        const auto [entry, inserted] = moved.emplace(match->first, node.kids[1].text);
        if (!inserted && (match->first != "os_force_skybox" || entry->second != node.kids[1].text)) {
          if (error) *error = "unexpected duplicate Ultimate locale token " + node.kids[0].text;
          return false;
        }
        if (inserted) out->tokens.push_back(*match);
        continue;
      }
    }
    out->shared.push_back(std::move(node));
  }
  if (out->tokens.size() != tokens.size() ||
      (mod && (!include_sources || out->conditional.empty()))) {
    if (error) *error = "Ultimate locale token inventory or source include changed";
    return false;
  }
  return true;
}

bool AddUltimateLocale(std::vector<Node>& roots, const UltimateLocaleRecord& record,
                       std::string_view locale, bool rename_settings, std::string* error) {
  for (const auto& [token, key] : record.tokens) {
    const auto catalog_key = rename_settings && token == "mod_settings"
        ? std::string_view("ultimate.settings.ultimate") : key;
    const auto value = localization::Text(locale, catalog_key);
    std::string why;
    if (ui::screen::AddLocaleEntry(&roots, token, value, &why)) continue;
    // The Ultimate sources reword retail DLC and Rock Band Network categories. Its
    // own search prompt can also share a token with the recomp's store keyboard.
    if (why == "the locale already has that key" &&
        (token == "rb1_dlc" || token == "rb3_dlc" || token == "ugc" || token == "ugc_plus" ||
         token == "search_for_song" || token == "search_for_song_desc") &&
        ReplaceRequiredLocaleValue(roots, token, value)) continue;
    if (error) *error = "Ultimate locale token " + std::string(token) + ": " + why;
    return false;
  }
  if (!record.conditional.empty()) {
    auto branch = record.conditional;
    branch[1].kids[1].text = localization::Text(locale, "ultimate.settings.online_trophies");
    branch[3].kids[1].text = localization::Text(locale, "ultimate.settings.online_achievements");
    roots.insert(roots.end(), std::make_move_iterator(branch.begin()),
                 std::make_move_iterator(branch.end()));
  }
  return true;
}

bool HeadingIs(const Node& node, std::string_view heading) {
  return IsArrayWithSymbol(node, "heading") && node.kids.size() >= 2 &&
         node.kids[1].tag == ui::dtb::kString &&
         std::string_view(node.kids[1].text) == heading;
}

bool TitleNameIs(const Node& node, std::string_view role, std::string_view name) {
  return IsArrayWithSymbol(node, "title_name") && node.kids.size() >= 3 &&
         node.kids[1].tag == ui::dtb::kString &&
         std::string_view(node.kids[1].text) == role && node.kids[2].tag == ui::dtb::kString &&
         std::string_view(node.kids[2].text) == name;
}

Node HeadingNode(std::string_view heading) {
  return Node::Array({Node::Symbol("heading"), Node::String(heading)});
}

Node TitleNameNode(std::string_view role, std::string_view name) {
  return Node::Array({Node::Symbol("title_name"), Node::String(role), Node::String(name)});
}

bool IsBlankRoot(const Node& node) { return node.tag == ui::dtb::kArray && node.kids.empty(); }

// The third-party thanks' heading and rows. The caller appends the one blank row retail puts
// between two sections - unless the section that follows already opens with blanks (the
// Ultimate payload's file carries sixteen).
std::vector<Node> ThanksSection(std::string_view locale) {
  std::vector<Node> nodes{HeadingNode(localization::Text(locale, "recomp.credits.thanks"))};
  for (const CreditRow& row : kThanksRows) {
    const auto name = row.translate_name ? localization::Text(locale, row.name) : row.name;
    nodes.push_back(TitleNameNode(localization::Text(locale, row.role_key), name));
  }
  return nodes;
}

// The first non-empty root, i.e. the first rendered section. The leading roots of both shipped
// files are blank spacer rows.
size_t FirstSection(const std::vector<Node>& roots) {
  for (size_t i = 0; i < roots.size(); ++i) {
    if (roots[i].tag == ui::dtb::kArray && !roots[i].kids.empty()) return i;
  }
  return roots.size();
}

}  // namespace

bool AddRecompilationCredits(std::vector<Node>* roots, bool ultimate, std::string* why,
                             std::string_view locale) {
  if (roots == nullptr) {
    if (why) *why = "no roots";
    return false;
  }
  const size_t first = FirstSection(*roots);
  if (first == roots->size()) {
    if (why) *why = "the credits DTA carries no sections";
    return false;
  }
  if (!ultimate) {
    if (!HeadingIs((*roots)[first], kRetailCreditsHeading)) {
      if (why) *why = "the first credits section is not the retail game's";
      return false;
    }
    // The section goes where the official credits begin, after the file's leading blank rows,
    // and one blank row separates each section from the next: the project's own row, then the
    // third-party thanks, then "Core Development Team".
    std::vector<Node> added = {
        HeadingNode(localization::Text(locale, "recomp.credits.heading")),
        TitleNameNode(localization::Text(locale, "recomp.credits.developer"), kRecompilationName),
        Node::Array({}),
    };
    const std::vector<Node> thanks = ThanksSection(locale);
    added.insert(added.end(), thanks.begin(), thanks.end());
    added.push_back(Node::Array({}));
    roots->insert(roots->begin() + static_cast<std::ptrdiff_t>(first), added.begin(),
                  added.end());
    return true;
  }

  if (!HeadingIs((*roots)[first], kUltimateCreditsHeading)) {
    if (why) *why = "the first credits section is not the Ultimate payload's";
    return false;
  }
  // The Ultimate payload's file has exactly one row after that heading: "Only Dev"/"Synchrony".
  // Check it before changing anything, so a newer payload whose row moved is left untouched
  // rather than half-rewritten.
  size_t row = first + 1;
  while (row < roots->size() && !IsArrayWithSymbol((*roots)[row], "title_name")) ++row;
  if (row == roots->size() || !TitleNameIs((*roots)[row], "Only Dev", kUltimateName)) {
    if (why) *why = "the Ultimate credits section does not carry its one 'Only Dev' row";
    return false;
  }
  (*roots)[first].kids[1].text = std::string(localization::Text(locale, "recomp.credits.ultimate_heading"));
  // The two owner rows, then the same third-party thanks the retail file gets.
  std::vector<Node> rows = {
      TitleNameNode(localization::Text(locale, "recomp.credits.recomp_developer"), kRecompilationName),
      TitleNameNode(localization::Text(locale, "recomp.credits.ultimate_developer"), kUltimateName),
      Node::Array({}),
  };
  const std::vector<Node> thanks = ThanksSection(locale);
  rows.insert(rows.end(), thanks.begin(), thanks.end());
  if (row + 1 >= roots->size() || !IsBlankRoot((*roots)[row + 1])) rows.push_back(Node::Array({}));
  roots->erase(roots->begin() + static_cast<std::ptrdiff_t>(row));
  roots->insert(roots->begin() + static_cast<std::ptrdiff_t>(row), rows.begin(), rows.end());
  return true;
}

// The payload copy takes the same native discovery route as the in-flight edit.
std::vector<Node> RefreshRowBody() {
  return {Node::Command({Node::Symbol("ui"), Node::Symbol("goto_screen"),
                         Node::Symbol(menu_options::kRefreshRowDiscoverScreen)})};
}

// The `splash_dlc` case wherever the switch that dispatches it lives, in these roots. The walk
// mirrors menu_options::FindSwitchCase, which owns the same idea for the byte-level twin: the
// case's first element is the row's name, which is what tells it apart from the option array
// that lists the same name somewhere else.
Node* FindRefreshRowCase(Node* node) {
  if (node->tag == ui::dtb::kArray && node->kids.size() >= 2 &&
      node->kids[0].tag == ui::dtb::kSymbol && node->kids[0].text == menu_options::kDlcRowKey) {
    return node;
  }
  for (Node& kid : node->kids) {
    if (Node* found = FindRefreshRowCase(&kid)) return found;
  }
  return nullptr;
}

bool ContainsNativeDiscovery(const Node& node) {
  if (node.tag == ui::dtb::kCommand && node.kids.size() == 3 &&
      node.kids[0].text == "ui" && node.kids[1].text == "goto_screen" &&
      node.kids[2].text == menu_options::kRefreshRowDiscoverScreen) return true;
  for (const Node& kid : node.kids) {
    if (ContainsNativeDiscovery(kid)) return true;
  }
  return false;
}

bool SetRefreshRowAction(std::vector<ui::dtb::Node>* roots, bool refresh_row_active) {
  if (!refresh_row_active || roots == nullptr) return false;
  // The in-flight twin's guard, for the same reason: a case already entering discovery is left
  // alone rather than rewritten a second time.
  for (Node& root : *roots) {
    if (Node* row = FindRefreshRowCase(&root)) {
      for (size_t i = 1; i < row->kids.size(); ++i) {
        if (ContainsNativeDiscovery(row->kids[i])) return false;
      }
      break;
    }
  }
  std::string why;
  return ui::screen::RerouteRow(roots, menu_options::kDlcRowKey, RefreshRowBody(), &why);
}

bool SetDiscoveryStartLabel(std::vector<Node>* roots) {
  Node* method = PanelMethod(roots, "server_connect_panel", "update_state");
  if (!method) return false;
  const auto state_case = [](const Node& node, uint32_t number, const char* name) {
    return node.tag == ui::dtb::kArray && !node.kids.empty() &&
        ((node.kids[0].tag == ui::dtb::kInt && node.kids[0].scalar == number) ||
         (node.kids[0].tag == ui::dtb::kSymbol && node.kids[0].text == name));
  };
  const auto visit = [&](auto&& self, Node& node) -> bool {
    if (node.tag == ui::dtb::kCommand && node.kids.size() >= 3 &&
        node.kids[0].text == "switch" && node.kids[1].tag == ui::dtb::kVar &&
        node.kids[1].text == "state") {
      for (const auto& branch : node.kids) {
        if (state_case(branch, 28, "kServerConnectPanel_StartEnumeratingContent")) return true;
      }
      for (const auto& branch : node.kids) {
        if (state_case(branch, 29, "kServerConnectPanel_EnumeratingContent") &&
            branch.kids.size() == 2 && branch.kids[1].text == menu_options::kEnumeratingContentKey) {
          Node waiting = branch;
          // Numeric on purpose: the byte-neutral offline-prompt edit removes the
          // unused StartEnumeratingContent definition to pay for its transitions.
          waiting.kids[0] = Node::Int(28);
          waiting.kids[1] = Node::Symbol("rbbz_discovery_scanning");
          node.kids.insert(node.kids.end() - 1, std::move(waiting));
          return true;
        }
      }
    }
    for (auto& child : node.kids) if (self(self, child)) return true;
    return false;
  };
  return visit(visit, *method);
}

bool AddGraphicsLoadingGate(std::vector<Node>* roots, std::string* why, bool portrait) {
  using namespace ui::dtb;
  if (!roots) return false;
  auto staged = *roots;
  Node* panel = nullptr;
  for (auto& root : staged)
    if (root.tag == kCommand && root.kids.size() >= 3 && root.kids[0].text == "new" &&
        root.kids[1].text == "ServerConnectPanel" && root.kids[2].text == "server_connect_panel") panel = &root;
  if (!panel || PanelMethod(&staged,"server_connect_panel","rbbz_begin_graphics")) {
    if (why) *why = "missing connect panel or graphics gate already installed";
    return false;
  }
  const auto sym = [](const char* s) { return Node::Symbol(s); };
  const auto cmd = [](std::vector<Node> n) { return Node::Command(std::move(n)); };
  const auto query = [&](const char* name) {
    return cmd({sym("file_exists"),Node::String(std::string("rbbz-graphics/")+name)});
  };
  const auto discovery = [&](const char* name) {
    return cmd({sym("file_exists"), Node::String(std::string("rbbz-discovery/") + name)});
  };
  const auto call = [&](const char* method) { return cmd({Node::Var("this"),sym(method)}); };
  const auto pending = Node::Property({sym("rbbz_graphics_pending")});
  const auto set_pending = [&](bool v) { return cmd({sym("set"),pending,sym(v?"TRUE":"FALSE")}); };
  Node continuation;
  size_t replaced = 0;
  const auto rewrite = [&](auto&& self, Node& n) -> void {
    for (size_t i = 0; i+1 < n.kids.size(); ++i) {
      const auto& a = n.kids[i]; const auto& b = n.kids[i+1];
      const bool state = a.tag == kCommand && a.kids.size() == 4 &&
          a.kids[0].tag == kCommand && a.kids[0].kids.size() == 2 &&
          a.kids[0].kids[0].text == "splash_panel" && a.kids[0].kids[1].text == "loaded_dir" &&
          a.kids[1].text == "set" && a.kids[2].text == "state" && a.kids[3].text == "main_menu";
      const bool jump = b.tag == kCommand && b.kids.size() == 3 && b.kids[0].text == "ui" &&
          b.kids[1].text == "goto_screen" && b.kids[2].text == "splash_screen";
      if (!state || !jump) continue;
      continuation = cmd({sym("do"),set_pending(false),discovery("return"),a,b});
      n.kids[i] = call("rbbz_begin_graphics");
      n.kids.erase(n.kids.begin()+i+1);
      ++replaced;
    }
    for (auto& child : n.kids) self(self,child);
  };
  rewrite(rewrite,*panel);
  if (replaced != 2) {
    if (why) *why = "expected exactly Confirm and Option menu continuations";
    return false;
  }
  // A graphics failure is recoverable within this same loaded screen: A retries
  // only graphics; B explicitly accepts ordinary demand compilation/caching.
  auto* buttons = PanelMethod(&staged,"server_connect_panel","BUTTON_DOWN_MSG");
  if (!buttons) { if (why) *why = "missing connect input handler"; return false; }
  std::vector<Node> original{sym("do")};
  original.insert(original.end(),buttons->kids.begin()+1,buttons->kids.end());
  const auto recovery = cmd({sym("switch"),Node::Var("action"),
      Node::Array({sym("kAction_Confirm"),cmd({sym("if"),query("retry"),call("rbbz_graphics_poll")})}),
      Node::Array({sym("kAction_Cancel"),cmd({sym("if"),query("ignore"),call("rbbz_finish_graphics")})})});
  const auto failed = query("failed");
  const auto skip_action = sym(portrait ? "kAction_Confirm" : "kAction_Cancel");
  const auto skip = cmd({sym("if"),cmd({sym("&&"),
      cmd({sym("=="),Node::Var("action"),skip_action}),query("skip")}),
      call("rbbz_finish_graphics")});
  buttons->kids = {sym("BUTTON_DOWN_MSG"),cmd({sym("if_else"),pending,
      cmd({sym("if_else"),failed,recovery,skip}),cmd(std::move(original))})};
  const auto set_label = [&](const char* token) { return cmd({sym("status.lbl"),sym("set"),sym("text_token"),sym(token)}); };
  const auto preparing_label = cmd({sym("status.lbl"),sym("set_token_fmt"),sym("rbbz_graphics_preparing"),
      query("current"),query("total")});
  const auto showing = [&](const char* object, bool value) { return cmd({sym(object),sym("set_showing"),sym(value?"TRUE":"FALSE")}); };
  const auto skip_token = sym("rbbz_graphics_back");
  const auto ignore_token = sym("rbbz_graphics_ignore");
  const auto confirm_token = portrait
      ? cmd({sym("if_else"),failed,sym("rbbz_loading_retry"),skip_token})
      : sym("rbbz_graphics_retry");
  const auto cancel_token = portrait ? ignore_token : cmd({sym("if_else"),failed,ignore_token,skip_token});
  const auto directory_set = [&](const char* property, Node value) {
    return cmd({cmd({Node::Var("this"),sym("loaded_dir")}),sym("set"),sym(property),std::move(value)});
  };
  const auto set = [&](const Node& target, Node value) {
    return cmd({sym("set"), target, std::move(value)});
  };
  const auto is = [&](const Node& value, int number) {
    return cmd({sym("=="), value, Node::Int(number)});
  };
  const auto content_status = Node::Property({sym("rbbz_discovery_status")});
  const auto last_phase = Node::Property({sym("rbbz_discovery_last_phase")});
  const auto last_fill = Node::Property({sym("rbbz_discovery_last_fill")});
  const auto last_scanned = Node::Property({sym("rbbz_discovery_last_scanned")});
  const auto last_scan_total = Node::Property({sym("rbbz_discovery_last_scan_total")});
  auto* enter = PanelMethod(&staged, "server_connect_panel", "enter");
  auto* update = PanelMethod(&staged, "server_connect_panel", "update_state");
  if (!enter || !update || update->kids.size() < 3 ||
      update->kids[1].tag != kArray || update->kids[1].kids.empty() ||
      update->kids[1].kids[0].text != "state") {
    if (why) *why = "missing connect progress lifecycle";
    return false;
  }
  enter->kids.insert(enter->kids.begin() + 1, {
      discovery("enter"), set(content_status, Node::Int(0)),
      set(last_fill, Node::Int(-1)),
      directory_set("current_content", Node::Int(-1)),
      directory_set("total_content", Node::Int(-1)), call("rbbz_discovery_poll")});
  update->kids.insert(update->kids.begin() + 2, {
      set(content_status, cmd({sym("||"), is(Node::Var("state"), 28), is(Node::Var("state"), 29)})),
      set(last_phase, Node::Int(-1))});
  panel->kids.push_back(Node::Array({sym("rbbz_discovery_status"), Node::Int(0)}));
  panel->kids.push_back(Node::Array({sym("rbbz_discovery_last_phase"), Node::Int(-1)}));
  panel->kids.push_back(Node::Array({sym("rbbz_discovery_last_fill"), Node::Int(-1)}));
  panel->kids.push_back(Node::Array({sym("rbbz_discovery_last_scanned"), Node::Int(-1)}));
  panel->kids.push_back(Node::Array({sym("rbbz_discovery_last_scan_total"), Node::Int(0)}));
  const auto phase = Node::Var("rbbz_discovery_phase");
  const auto fill = Node::Var("rbbz_discovery_fill");
  const auto scanned = Node::Var("rbbz_discovery_scanned");
  const auto scan_total = Node::Var("rbbz_discovery_scan_total");
  const auto phase_label = [&](content_progress::Phase p, const char* token) {
    return Node::Array({Node::Int(static_cast<int>(p)), sym(token)});
  };
  panel->kids.push_back(Node::Array({sym("rbbz_discovery_poll"),
      cmd({sym("do"), Node::Array({fill, discovery("fill")}),
      cmd({sym("unless"), cmd({sym("=="), fill, last_fill}),
          set(last_fill, fill), directory_set("current_content", fill),
          directory_set("total_content", cmd({sym("if_else"), is(fill, -1), Node::Int(-1), Node::Int(100)}))}),
      cmd({sym("if"), cmd({sym("&&"), content_status, cmd({sym("!"), pending})}),
          cmd({sym("do"),
              Node::Array({phase, discovery("phase")}),
              Node::Array({scanned, discovery("scanned")}),
              Node::Array({scan_total, discovery("scan_total")}),
              cmd({sym("unless"), cmd({sym("&&"), cmd({sym("=="), phase, last_phase}),
                                           cmd({sym("&&"), cmd({sym("=="), scanned, last_scanned}),
                                                cmd({sym("=="), scan_total, last_scan_total})})}),
                  set(last_phase, phase),
                  set(last_scanned, scanned), set(last_scan_total, scan_total),
                  cmd({sym("if_else"), cmd({sym("!"), is(scan_total, 0)}),
                  cmd({sym("status.lbl"), sym("set_token_fmt"), cmd({sym("if_else"),
                       is(phase, static_cast<int>(content_progress::Phase::kCheckingFiles)),
                       sym("rbbz_discovery_checking_files"), sym("rbbz_discovery_scanning_count")}),
                       scanned, scan_total}),
                  cmd({sym("status.lbl"), sym("set"), sym("text_token"),
                      cmd({sym("switch"), phase,
                          phase_label(content_progress::Phase::kScanning, "rbbz_discovery_scanning"),
                          phase_label(content_progress::Phase::kIndexing, "rbbz_discovery_indexing"),
                          phase_label(content_progress::Phase::kEnumerating, "rbbz_discovery_enumerating"),
                          phase_label(content_progress::Phase::kMounting, "rbbz_discovery_mounting"),
                          phase_label(content_progress::Phase::kFinalizing, "rbbz_discovery_finalizing"),
                          sym(menu_options::kEnumeratingContentKey)})})})})})})})}));
  panel->kids.push_back(Node::Array({sym("rbbz_graphics_pending"),sym("FALSE")}));
  panel->kids.push_back(Node::Array({sym("rbbz_finish_graphics"),continuation}));
  panel->kids.push_back(Node::Array({sym("rbbz_begin_graphics"),cmd({sym("unless"),pending,
      set_pending(true),query("request"),call("rbbz_graphics_poll")})}));
  panel->kids.push_back(Node::Array({sym("rbbz_graphics_poll"),cmd({sym("if"),pending,
      cmd({sym("if_else"),query("ready"),call("rbbz_finish_graphics"),
          cmd({sym("do"),
              cmd({sym("if_else"),failed,
                  cmd({sym("if_else"),query("failed_data"),set_label("rbbz_graphics_failed_data"),
                      cmd({sym("if_else"),query("failed_cache"),set_label("rbbz_graphics_failed_cache"),
                          set_label("rbbz_graphics_failed")})}),
                  cmd({sym("if_else"),query("checking"),set_label("rbbz_graphics_checking"),preparing_label})}),
              cmd({sym("continue.ihp"),sym("set_action_token"),sym("kAction_Confirm"),confirm_token}),
              cmd({sym("back.ihp"),sym("set_action_token"),sym("kAction_Cancel"),cancel_token}),
              cmd({sym("continue.ihp"),sym("set_showing"),portrait ? sym("TRUE") : failed}),
              cmd({sym("back.ihp"),sym("set_showing"),portrait ? failed : sym("TRUE")}),
              showing("skip.ihp",false),
              showing("enter_name.grp",false),showing("enter_password.grp",false)})})})}));
  panel->kids.push_back(Node::Array({sym("poll"),call("rbbz_graphics_poll"),
                                    call("rbbz_discovery_poll")}));
  if (auto* exit = PanelMethod(&staged,"server_connect_panel","exit")) {
    exit->kids.push_back(discovery("leave"));
    exit->kids.push_back(query("cancel")); exit->kids.push_back(set_pending(false));
  } else panel->kids.push_back(Node::Array({sym("exit"),discovery("leave"),
                                          query("cancel"),set_pending(false)}));
  *roots = std::move(staged);
  return true;
}

bool AddCrashRecoveryHooks(std::vector<Node>* roots, std::string* why) {
  if (!roots) return false;
  auto staged = *roots;
  auto* enter = PanelMethod(&staged, "splash_panel", "enter");
  auto* screen_enter = PanelMethod(&staged, "splash_screen", "enter");
  if (!enter || !screen_enter || PanelMethod(&staged, "splash_panel", "rbbz_recovery_boot")) {
    if (why) *why = "unsupported splash recovery lifecycle";
    return false;
  }
  const auto sym = [](const char* s) { return Node::Symbol(s); };
  const auto cmd = [](std::vector<Node> kids) { return Node::Command(std::move(kids)); };
  const auto query = [&](const char* leaf) {
    return cmd({sym("file_exists"), Node::String(std::string("rbbz-load/recovery/") + leaf)});
  };
  const auto set = [&](Node value) {
    return cmd({Node::Var("this"), sym("set"), sym("rbbz_recovery_boot"), std::move(value)});
  };
  enter->kids.push_back(set(query("active")));
  const auto start_action = cmd({sym("do"),
      query("starting"), cmd({sym("ui"), sym("goto_screen"), sym("server_connect_screen")}),
      cmd({sym("user_mgr"), sym("set_participating_user"), Node::Var("rbbz_recovery_user")})});
  const auto user = Node::Array({Node::Var("rbbz_recovery_user"),
      cmd({sym("user_mgr"), sym("get_user_from_pad_num"), Node::Int(0)})});
  const auto start = cmd({sym("if"), query("start"), cmd({sym("do"), user,
      cmd({sym("if"), Node::Var("rbbz_recovery_user"), start_action})})});
  const auto panel_state = cmd({cmd({sym("splash_panel"), sym("loaded_dir")}), sym("get"), sym("state")});
  const auto popup_condition = cmd({sym("&&"), cmd({sym("=="), panel_state, sym("main_menu")}), query("popup")});
  const auto hidden_token = cmd({sym("if_else"), query("hidden_in_search"),
      sym("rbbz_load_hidden_search_on"), sym("rbbz_load_hidden_search_off")});
  const auto native_token = cmd({sym("if_else"), query("graphics"), sym("rbbz_graphics_recovered"),
      cmd({sym("if_else"), query("timeout30"), sym("rbbz_load_timeout_30"),
          cmd({sym("if_else"), query("timeout60"), sym("rbbz_load_timeout_60"), sym("rbbz_load_crashed")})})});
  const auto popup_action = cmd({sym("do"), set(sym("FALSE")),
      cmd({sym("if_else"), query("song_hidden"),
           cmd({sym("error_popup_panel"), sym("rbbz_show_hidden_song_popup"), hidden_token, sym("splash_panel")}),
           cmd({sym("error_popup_panel"), sym("show_popup"), native_token, sym("splash_panel")})})});
  const auto popup = cmd({sym("if"), popup_condition, popup_action});
  const auto poll = cmd({sym("if"), Node::Property({sym("rbbz_recovery_boot")}),
                         cmd({sym("do"), start, popup})});
  if (auto* existing = PanelMethod(&staged, "splash_panel", "poll")) existing->kids.push_back(poll);
  else for (auto& root : staged) {
    if (root.tag == ui::dtb::kCommand && root.kids.size() >= 3 && root.kids[2].text == "splash_panel")
      root.kids.push_back(Node::Array({sym("poll"), poll}));
  }
  // Add the property after appending to enter: vector growth can invalidate it.
  for (auto& root : staged) {
    if (root.tag == ui::dtb::kCommand && root.kids.size() >= 3 && root.kids[2].text == "splash_panel")
      root.kids.push_back(Node::Array({sym("rbbz_recovery_boot"), sym("FALSE")}));
  }
  *roots = std::move(staged);
  return true;
}

bool BypassAutomaticUnlockError(std::vector<Node>* roots, std::string* why) {
  if (!roots) return false;
  auto staged = *roots;
  auto* enter = PanelMethod(&staged, "error_screen", "enter");
  auto* panels = PanelMethod(&staged, "error_screen", "panels");
  Node* visual = nullptr;
  for (auto& root : staged) {
    if (root.tag == ui::dtb::kCommand && root.kids.size() >= 3 &&
        root.kids[0].text == "new" && root.kids[2].text == "error_panel") {
      visual = &root;
      break;
    }
  }
  if (!enter || enter->kids.size() < 3 || enter->kids[1].tag != ui::dtb::kCommand ||
      enter->kids[1].kids.size() < 2 || enter->kids[1].kids[1].text != "reset_audio" ||
      enter->kids[2].tag != ui::dtb::kCommand || enter->kids[2].kids.size() < 3 ||
      enter->kids[2].kids[1].text != "set" || enter->kids[2].kids[2].text != "text_token" ||
      !panels || panels->kids.size() != 3 || panels->kids[1].text != "shell_music_panel" ||
      panels->kids[2].text != "error_panel" || !visual ||
      PanelMethod(&staged, "error_panel", "load")) {
    if (why) *why = "unsupported native error-screen entry";
    return false;
  }
  const auto sym = [](const char* s) { return Node::Symbol(s); };
  const auto cmd = [](std::vector<Node> kids) { return Node::Command(std::move(kids)); };
  // Keep the native screen's panel ownership. Sharing the title panel here
  // draws its menu through the error scene and also activates it before the
  // native Continue transition returns to it.
  visual->kids.push_back(Node::Array({sym("load"),
      cmd({Node::Var("this"), sym("set_showing"), sym("FALSE")})}));
  std::vector<Node> original{sym("do")};
  original.insert(original.end(), enter->kids.begin() + 1, enter->kids.end());
  original.insert(original.begin() + 1,
      cmd({sym("error_panel"), sym("set_showing"), sym("TRUE")}));
  enter->kids.erase(enter->kids.begin() + 1, enter->kids.end());
  const auto marker = [&](const char* leaf) {
    return cmd({sym("file_exists"),
                Node::String(std::string("rbbz-load/recovery/") + leaf)});
  };
  const auto matches = cmd({sym("=="), Node::Property({sym("error_token")}),
                            sym("error_signin_unlocked_full_game")});
  // This is the full-screen native error route. The purchased licence was
  // selected before launch, so the automatic Fast sign-in is not an upgrade.
  // Clear the spurious error and take the normal guest discovery route again.
  enter->kids.push_back(marker("unlock_error_enter"));
  enter->kids.push_back(cmd({sym("if_else"), matches,
      cmd({sym("do"), marker("unlock_error_match"), cmd({sym("ui"), sym("reset_error")}),
           cmd({sym("ui"), sym("goto_screen"), sym("server_connect_screen")})}),
      cmd(std::move(original))}));
  *roots = std::move(staged);
  if (why) why->clear();
  return true;
}

bool SkipStartupLogos(std::vector<Node>* roots, std::string* why) {
  if (!roots) return false;
  Node* order = nullptr;
  Node* wait = nullptr;
  for (auto& root : *roots) {
    if (root.tag != ui::dtb::kArray || root.kids.empty() ||
        root.kids[0].tag != ui::dtb::kSymbol) continue;
    if (root.kids[0].text == "splash_order") order = &root;
    else if (root.kids[0].text == "wait_for_splash") wait = &root;
  }
  if (!order || !wait || wait->kids.size() != 2) {
    if (why) *why = "unsupported startup splash playlist";
    return false;
  }
  // Clear the complete list, including regional directives and provider logos.
  // startup_splasher.cpp guards the native scene operations on this empty list;
  // retail otherwise dereferences its sentinel as the first scene.
  order->kids.resize(1);
  wait->kids[1] = Node::Symbol("FALSE");
  return true;
}

bool KeepStartupLogos(std::vector<Node>* roots, std::string* why) {
  if (!roots) return false;
  Node* order = nullptr;
  Node* wait = nullptr;
  for (auto& root : *roots) {
    if (root.tag != ui::dtb::kArray || root.kids.empty() ||
        root.kids[0].tag != ui::dtb::kSymbol) continue;
    if (root.kids[0].text == "splash_order") {
      if (order) { if (why) *why = "duplicate startup splash playlist"; return false; }
      order = &root;
    } else if (root.kids[0].text == "wait_for_splash") {
      if (wait) { if (why) *why = "duplicate startup splash wait"; return false; }
      wait = &root;
    }
  }
  if (!order || order->kids.size() < 2 || !wait || wait->kids.size() != 2 ||
      wait->kids[1].tag != ui::dtb::kSymbol ||
      (wait->kids[1].text != "TRUE" && wait->kids[1].text != "FALSE")) {
    if (why) *why = "unsupported startup splash playlist";
    return false;
  }
  return true;
}

bool SelectUltimateStartupLogo(std::vector<Node>* roots, std::string* why) {
  if (!roots) return false;
  Node* order = nullptr;
  Node* wait = nullptr;
  for (auto& root : *roots) {
    if (root.tag != ui::dtb::kArray || root.kids.empty() ||
        root.kids[0].tag != ui::dtb::kSymbol) continue;
    if (root.kids[0].text == "splash_order") {
      if (order) { if (why) *why = "duplicate startup splash playlist"; return false; }
      order = &root;
    } else if (root.kids[0].text == "wait_for_splash") {
      if (wait) { if (why) *why = "duplicate startup splash wait"; return false; }
      wait = &root;
    }
  }
  auto scene = [](const Node& node, std::string_view path) {
    return node.tag == ui::dtb::kArray && node.kids.size() == 2 &&
           node.kids[0].tag == ui::dtb::kSymbol && node.kids[0].text == path &&
           node.kids[1].tag == ui::dtb::kInt;
  };
  if (!order || !wait || wait->kids.size() != 2 ||
      wait->kids[1].tag != ui::dtb::kSymbol ||
      wait->kids[1].text != "FALSE" || order->kids.size() != 8 ||
      !scene(order->kids[1], "ulti/ultimate_mods.milo") ||
      order->kids[2].tag != ui::dtb::kIfdef || order->kids[2].text != "REGION_NA" ||
      !scene(order->kids[3], "ui/startup/hmx_logo_screen.milo") ||
      !scene(order->kids[4], "ui/startup/esrb.milo") ||
      order->kids[5].tag != 0x08 || // #else
      !scene(order->kids[6], "ui/startup/hmx_logo_screen.milo") ||
      order->kids[7].tag != ui::dtb::kEndif ||
      order->kids[3].kids[1].scalar != order->kids[6].kids[1].scalar) {
    if (why) *why = "unsupported Ultimate startup splash order";
    return false;
  }
  // Put Harmonix first, then the ESRB scene with Ultimate Mods art. The next
  // authored screen is the autosave warning. Without the wait flag, the native
  // state-7 readiness path retires every remaining logo in a single poll.
  // The authored Ultimate scene reuses HMX_logo.tex, so the second draw reuses
  // the first scene's image. The ESRB scene has a separate texture identity;
  // BuildUltimateRatingScene replaces its bitmap with Ultimate Mods artwork.
  const Node harmonix = order->kids[3];
  const Node esrb = order->kids[4];
  order->kids = {Node::Symbol("splash_order"), harmonix, esrb};
  wait->kids[1] = Node::Symbol("TRUE");
  return true;
}

bool BuildUltimateRatingScene(const RecordReader& read, std::vector<uint8_t>* output,
                             std::string* why) {
  if (!output) return false;
  std::vector<uint8_t> ultimate;
  std::vector<uint8_t> esrb;
  if (!read("ulti/gen/ultimate_mods.milo_xbox", &ultimate, why) ||
      !read("ui/startup/gen/esrb.milo_xbox", &esrb, why)) return false;
  // Both installed scenes store a 1024x512 bitmap in their first, uncompressed
  // chunk. Copy only its pixel bytes, leaving ESRB's material, mesh and unique
  // esrb_keep.tex name intact. These offsets are checked against both assets.
  constexpr size_t chunk = 0x810;
  constexpr size_t ultimate_pixels = chunk + 768;
  constexpr size_t esrb_pixels = chunk + 829;
  constexpr size_t pixel_bytes = 349455;
  constexpr std::array<uint8_t, 4> next_object{0xAD, 0xDE, 0xAD, 0xDE};
  constexpr std::array<uint8_t, 12> bitmap_format{
      0x04, 0x00, 0x00, 0x00, 0x08, 0x05, 0x04, 0x00, 0x02, 0x00, 0x02, 0x00};
  const auto matches = [](const std::vector<uint8_t>& bytes, size_t offset,
                          auto expected) {
    return offset + expected.size() <= bytes.size() &&
           std::equal(expected.begin(), expected.end(), bytes.begin() + offset);
  };
  if (ultimate.size() != 352580 || esrb.size() != 352645 ||
      !matches(ultimate, chunk + 48, std::string_view("HMX_logo.tex")) ||
      !matches(esrb, chunk + 48, std::string_view("esrb_keep.tex")) ||
      !matches(ultimate, ultimate_pixels - bitmap_format.size(), bitmap_format) ||
      !matches(esrb, esrb_pixels - bitmap_format.size(), bitmap_format) ||
      !matches(ultimate, ultimate_pixels + pixel_bytes, next_object) ||
      !matches(esrb, esrb_pixels + pixel_bytes, next_object)) {
    if (why) *why = "unsupported Ultimate or ESRB startup scene bitmap layout";
    return false;
  }
  std::copy_n(ultimate.begin() + ultimate_pixels, pixel_bytes,
              esrb.begin() + esrb_pixels);
  *output = std::move(esrb);
  return true;
}

namespace {
constexpr uint32_t kRetailPreciseWindowMs = 70;

struct NotePrecisionWindowNodes {
  Node* value;
  const Node* default_value;
  const Node* ultimate_precise_value;
};

using NotePrecisionTable = std::array<NotePrecisionWindowNodes, 4>;

bool ParseNotePrecision(const std::vector<uint8_t>& original, std::vector<Node>* roots,
                        ui::dtb::RootHeader* header, NotePrecisionTable* table,
                        std::string* why) {
  const auto refuse = [why](const char* reason) {
    if (why) *why = reason;
    return false;
  };
  if (!ui::dtb::Parse(original.data(), original.size(), roots, header, why)) return false;
  const auto find_array = [](std::vector<Node>& nodes, std::string_view name) -> Node* {
    const auto it = std::find_if(nodes.begin(), nodes.end(), [name](const Node& node) {
      return node.tag == ui::dtb::kArray && !node.kids.empty() &&
             node.kids[0].tag == ui::dtb::kSymbol && node.kids[0].text == name;
    });
    return it == nodes.end() ? nullptr : &*it;
  };
  Node* difficulties = find_array(*roots, "per_difficulty");
  if (!difficulties || difficulties->kids.size() != table->size() + 1)
    return refuse("unsupported scoring difficulty table");
  const auto is_number = [](const Node& node) {
    return node.tag == ui::dtb::kInt || node.tag == ui::dtb::kFloat;
  };
  for (size_t i = 1; i < difficulties->kids.size(); ++i) {
    auto& difficulty = difficulties->kids[i];
    if (difficulty.tag != ui::dtb::kArray) return refuse("unsupported scoring difficulty");
    Node* beatmatch = find_array(difficulty.kids, "beatmatch");
    Node* window = beatmatch ? find_array(beatmatch->kids, "slop_window_ms") : nullptr;
    if (!window || window->kids.size() != 2) return refuse("missing beatmatcher hit window");

    Node& value = window->kids[1];
    if (value.tag == ui::dtb::kCommand) {
      if (value.kids.size() != 4 ||
          value.kids[0].tag != ui::dtb::kSymbol || value.kids[0].text != "if_else" ||
          value.kids[1].tag != ui::dtb::kVar || value.kids[1].text != "freq_ms" ||
          !is_number(value.kids[2]) || !is_number(value.kids[3]))
        return refuse("unsupported beatmatcher hit window");
      (*table)[i - 1] = {&value, &value.kids[3], &value.kids[2]};
    } else {
      if (!is_number(value)) return refuse("unsupported beatmatcher hit window");
      (*table)[i - 1] = {&value, &value, nullptr};
    }
  }
  if (why) why->clear();
  return true;
}

float ReadWindowMs(const Node& value) {
  return value.tag == ui::dtb::kFloat ? std::bit_cast<float>(value.scalar)
                                     : static_cast<float>(std::bit_cast<int32_t>(value.scalar));
}
}  // namespace

bool ReadNotePrecisionWindows(const std::vector<uint8_t>& original,
                              NotePrecisionWindows* windows, std::string* why) {
  if (!windows) {
    if (why) *why = "missing note precision output";
    return false;
  }
  NotePrecisionTable table;
  std::vector<Node> roots;
  ui::dtb::RootHeader header;
  if (!ParseNotePrecision(original, &roots, &header, &table, why)) return false;
  for (size_t i = 0; i < table.size(); ++i) {
    windows->default_ms[i] = ReadWindowMs(*table[i].default_value);
    windows->precise_ms[i] = table[i].ultimate_precise_value
                                 ? ReadWindowMs(*table[i].ultimate_precise_value)
                                 : kRetailPreciseWindowMs;
  }
  return true;
}

bool PatchNotePrecision(const std::vector<uint8_t>& original, std::string_view mode,
                        std::vector<uint8_t>* patched, std::string* why) {
  if (!patched || (mode != "loose" && mode != "default" && mode != "precise")) {
    if (why) *why = "invalid note precision mode or output";
    return false;
  }
  NotePrecisionTable table;
  std::vector<Node> roots;
  ui::dtb::RootHeader header;
  if (!ParseNotePrecision(original, &roots, &header, &table, why)) return false;
  for (auto& entry : table) {
    const bool ultimate = entry.ultimate_precise_value != nullptr;
    if (ultimate) {
      Node chosen = mode == "precise" ? *entry.ultimate_precise_value : *entry.default_value;
      *entry.value = std::move(chosen);
    }
    if (mode == "loose" || (mode == "precise" && !ultimate)) {
      const float milliseconds =
          mode == "loose" ? NotePrecisionWindows::kLooseMs : kRetailPreciseWindowMs;
      entry.value->scalar = entry.value->tag == ui::dtb::kFloat
          ? std::bit_cast<uint32_t>(milliseconds) : static_cast<uint32_t>(milliseconds);
    }
  }
  *patched = ui::dtb::Compile(roots, header);
  return true;
}

bool SetFirstBootScreen(std::vector<Node>* roots, bool fast, std::string* why) {
  if (!roots) return false;
  Node* assignment = nullptr;
  Node* init = nullptr;
  size_t app_label_index = 0;
  bool has_splash_load = false;
  for (auto& root : *roots) {
    if (root.tag != ui::dtb::kArray || root.kids.empty() ||
        root.kids[0].tag != ui::dtb::kSymbol || root.kids[0].text != "init") continue;
    for (size_t i = 0; i < root.kids.size(); ++i) {
      auto& statement = root.kids[i];
      if (statement.tag == ui::dtb::kCommand && statement.kids.size() == 2 &&
          statement.kids[0].text == "splash_panel" && statement.kids[1].text == "load")
        has_splash_load = true;
      if (statement.tag == ui::dtb::kCommand && statement.kids.size() == 1 &&
          statement.kids[0].text == "app_label_register") app_label_index = i;
      if (statement.tag != ui::dtb::kCommand || statement.kids.size() < 2 ||
          statement.kids[0].tag != ui::dtb::kSymbol || statement.kids[0].text != "set" ||
          statement.kids[1].tag != ui::dtb::kVar || statement.kids[1].text != "first_screen") continue;
      if (assignment) {
        if (why) *why = "duplicate first_screen assignment";
        return false;
      }
      assignment = &statement;
      init = &root;
    }
  }
  if (!assignment || assignment->kids.size() != 3 ||
      assignment->kids[2].tag != ui::dtb::kSymbol ||
      (assignment->kids[2].text != "splash_screen" &&
       assignment->kids[2].text != "autosave_warning_screen")) {
    if (why) *why = "unsupported first_screen assignment";
    return false;
  }
  assignment->kids[2] = Node::Symbol(fast ? "splash_screen" : "autosave_warning_screen");
  if (fast && !has_splash_load) {
    // Load the guest title scene before the first screen transition. The
    // default init loads other panels here, but leaves splash_panel lazy;
    // the first few presented frames can therefore be a bare guest clear.
    const auto position = app_label_index ? app_label_index + 1 : 1;
    init->kids.insert(init->kids.begin() + position,
        Node::Command({Node::Symbol("splash_panel"), Node::Symbol("load")}));
  }
  return true;
}

namespace {
Node CurrencyVisible() {
  return Node::Command({Node::Symbol("file_exists"), Node::String("rbbz-menu/currency")});
}
}  // namespace

bool ConfigurePowerupCurrency(std::vector<Node>* roots, std::string* why) {
  if (!roots) { if (why) *why = "no power-up selection record"; return false; }
  auto staged = *roots;
  Node* enter = PanelMethod(&staged, "powerup_select_panel", "enter");
  Node* cost = PanelMethod(&staged, "powerup_select_panel", "update_powerup_cost_display");
  if (!enter || !cost) { if (why) *why = "power-up selection lacks enter or cost update"; return false; }
  constexpr std::array<const char*, 2> labels = {"your_monies_text.lbl", "your_cred.lbl"};
  for (const char* label : labels) {
    const auto showing = std::find_if(enter->kids.begin(), enter->kids.end(), [label](const Node& node) {
      return node.tag == ui::dtb::kCommand && node.kids.size() == 4 && node.kids[0].text == label &&
             node.kids[1].text == "set" && node.kids[2].text == "showing";
    });
    if (showing == enter->kids.end()) {
      if (why) *why = std::string("power-up selection lacks visibility for ") + label;
      return false;
    }
    showing->kids[3] = Node::Command({Node::Symbol("&&"), std::move(showing->kids[3]), CurrencyVisible()});
  }

  // Guard the currency branches of this label. The separate description callback still shows
  // the trial upgrade message, and the cost callback still updates affordability and focus.
  const auto guard_cost = [&](auto&& visit, Node& node) -> bool {
    if (node.tag == ui::dtb::kCommand && node.kids.size() == 3 &&
        node.kids[0].text == "cost_text.lbl" && node.kids[1].text == "set_showing" &&
        node.kids[2].text == "TRUE") {
      node.kids[2] = CurrencyVisible();
      return true;
    }
    bool found = false;
    for (auto& child : node.kids) found |= visit(visit, child);
    return found;
  };
  if (!guard_cost(guard_cost, *cost)) {
    if (why) *why = "power-up cost label visibility changed";
    return false;
  }
  *roots = std::move(staged);
  return true;
}

bool ConfigureResultsCurrency(std::vector<Node>* roots, std::string* why) {
  Node* enter = PanelMethod(roots, "song_results_panel", "enter");
  Node* poll = PanelMethod(roots, "song_results_panel", "poll");
  if (!enter || !poll) { if (why) *why = "song results lacks enter or poll"; return false; }
  std::vector<Node> hide{Node::Symbol("unless"), CurrencyVisible()};
  for (const char* group : {"Coins.grp", "cred.grp"}) {
    enter->kids.push_back(Node::Command({Node::Symbol(group), Node::Symbol("set_showing"),
                                         CurrencyVisible()}));
    hide.push_back(Node::Command({Node::Symbol(group), Node::Symbol("set_showing"),
                                  Node::Symbol("FALSE")}));
  }
  // Preserve the native earnings animation and suppress anything it re-shows when Hidden.
  poll->kids.push_back(Node::Command(std::move(hide)));
  return true;
}

bool ReplacePortraitResultsTransition(std::vector<Node>* roots, std::string_view panel,
                                      std::string_view from, const Node& replacement,
                                      bool mobile, std::string* why) {
  auto* buttons = PanelMethod(roots, panel, "BUTTON_DOWN_MSG");
  const auto replace = [&](auto&& self, Node& node) -> unsigned {
    if (node.tag == ui::dtb::kCommand && node.kids.size() == 2 &&
        node.kids[0].text == "transition_to" && node.kids[1].text == from) {
      node = mobile ? Node::Command({Node::Symbol("if_else"),
          Node::Command({Node::Symbol("read_file"), Node::String("rbbz-mobile-layout/portrait")}),
          replacement, node}) : replacement;
      return 1;
    }
    unsigned count = 0;
    for (auto& child : node.kids) count += self(self, child);
    return count;
  };
  if (buttons && replace(replace, *buttons) == 1) return true;
  if (why) *why = "portrait results route changed for " + std::string(panel);
  return false;
}

bool AddPortraitResultsAccuracy(std::vector<Node>* roots, bool mobile, std::string* why) {
  constexpr auto s = Node::Symbol, v = Node::Var;
  const auto c = [](std::vector<Node> kids) { return Node::Command(std::move(kids)); };
  const auto a = [](std::vector<Node> kids) { return Node::Array(std::move(kids)); };
  const auto p = [](std::vector<Node> kids) { return Node::Property(std::move(kids)); };
  constexpr std::string_view panel = "results_breakdown_panel";
  const auto results = c({c({s("game_panel"), s("get_game")}), s("get_results")});
  auto* enter = PanelMethod(roots, panel, "enter");
  auto* buttons = PanelMethod(roots, panel, "BUTTON_DOWN_MSG");
  if (!enter || !buttons) {
    if (why) *why = "portrait breakdown has no enter or button handler";
    return false;
  }
  std::vector<Node> init{s("do"), a({v("rbbz_results"), results})};
  for (const auto& [track, instrument] : ui::kResultsInstruments) {
    const auto seen = v("rbbz_gems_seen"), accuracy = v("rbbz_accuracy");
    init.push_back(c({s("do"),
        a({seen, c({v("rbbz_results"), s("get_track_gems_seen"), s(track)})}),
        a({accuracy, c({s("if_else"), seen,
            c({s("round"), c({s("/"),
                c({s("*"), Node::Int(100), c({v("rbbz_results"), s("get_track_gems_hit"), s(track)})}),
                seen})}), Node::Int(0)})}),
        c({s(std::string("portrait_accuracy_") + instrument + ".lbl"), s("set_token_fmt"),
            a({s("results_accuracy_value"), accuracy})})}));
  }
  enter->kids.push_back(c(std::move(init)));

  std::vector<Node*> screenshot_cases;
  FindTriggerCases(*buttons, "kPad_3ds_R", &screenshot_cases);
  if (!screenshot_cases.empty()) {
    // The offline Ultimate career page only leads back to the library. Its
    // accuracy rows are now available here before that same return.
    return ReplacePortraitResultsTransition(roots, panel, "career_results_screen",
        c({s("ui"), s("goto_screen"), c({s("results_shared_panel"), s("get"), s("next_screen")})}),
        mobile, why);
  }

  const auto help = c({s("results_shared_panel"), s("find"), s("InlineHelp.ihp")});
  const auto action = s("kAction_Option");
  const auto caption = [&](std::string_view token) { return c({help, s("set_action_token"), action, s(token)}); };
  const auto taken = p({s("rbbz_screenshot_taken")});
  auto* exit = PanelMethod(roots, panel, "exit");
  if (!exit || buttons->kids.size() != 2 || buttons->kids[1].kids.empty() ||
      buttons->kids[1].kids[0].text != "switch") {
    if (why) *why = "portrait breakdown screenshot handler changed";
    return false;
  }
  enter->kids.push_back(c({s("set"), taken, s("FALSE")}));
  enter->kids.push_back(caption("rbbz_results_save_screenshot"));
  exit->kids.push_back(c({help, s("clear_action_token"), action}));
  buttons->kids[1].kids.push_back(a({action, c({s("unless"), taken,
      c({s("set"), taken, s("TRUE")}),
      c({s("rnd"), s("screen_dump_unique"), c({s("sprint"), Node::String("%s"),
          c({c({results, s("get_song_metadata")}), s("short_name")})})}),
      caption("rbbz_results_screenshot_saved")})}));
  for (auto& root : *roots) {
    if (root.tag == ui::dtb::kCommand && root.kids.size() >= 3 && root.kids[2].text == panel)
      root.kids.push_back(a({s("rbbz_screenshot_taken"), s("FALSE")}));
  }
  return true;
}

void AllowResultsScreenshotRetry(std::vector<Node>& roots, std::string_view panel) {
  auto* buttons = PanelMethod(&roots, panel, "BUTTON_DOWN_MSG");
  if (!buttons) return;
  const auto rewrite = [&](const auto& self, Node& node) -> void {
    if (node.tag == ui::dtb::kCommand && node.kids.size() == 5 &&
        node.kids[0].text == "unless" && node.kids[2].kids.size() == 3 &&
        node.kids[2].kids[0].text == "set" && node.kids[3].tag == ui::dtb::kCommand &&
        node.kids[3].kids.size() == 3 && node.kids[3].kids[0].text == "rnd" &&
        node.kids[3].kids[1].text == "screen_dump_unique" && node.kids[4].kids.size() == 4 &&
        node.kids[4].kids[1].text == "set_action_token") {
      // The mobile library reports completion after the guest action returns.
      Node capture = std::move(node.kids[3]);
      node = std::move(capture);
      return;
    }
    for (auto& child : node.kids) self(self, child);
  };
  rewrite(rewrite, *buttons);
}

bool PreparePortraitCalibrationFlow(std::vector<ui::dtb::Node>* roots, std::string* why) {
  if (!roots) return false;
  auto staged = *roots;
  for (auto& root : staged) {
    auto* method = FindNode(root, ui::dtb::kArray, "set_state");
    auto* states = method ? FindNode(*method, ui::dtb::kCommand, "switch") : nullptr;
    auto* init = states ? FindNode(*states, ui::dtb::kArray, "init") : nullptr;
    auto* success = states ? FindNode(*states, ui::dtb::kArray, "success") : nullptr;
    if (!init || !success || !FindNode(*success, ui::dtb::kCommand, "cal_instructions.lbl")) continue;
    for (const auto& [state, showing] : {std::pair{init, "TRUE"}, std::pair{success, "FALSE"}}) {
      for (const char* graphic : ui::kPortraitCalibrationGraphics) {
        const bool hidden_at_init = state == init &&
            (std::string_view(graphic) == "audio_anim.grp" || std::string_view(graphic) == "visuals_anim.grp");
        const auto command = Node::Command({Node::Symbol(graphic), Node::Symbol("set_showing"),
                                            Node::Symbol(hidden_at_init ? "FALSE" : showing)});
        const auto text = ui::dtb::SerializeNodes({command});
        if (std::none_of(state->kids.begin() + 1, state->kids.end(), [&](const auto& child) {
              return ui::dtb::SerializeNodes({child}) == text;
            })) state->kids.push_back(command);
      }
    }
    *roots = std::move(staged);
    return true;
  }
  if (why) *why = "calibration init/success states changed";
  return false;
}

bool PrepareCalibrationPrompt(std::vector<ui::dtb::Node>* roots, std::string* why) {
  if (!roots) return false;
  for (auto& root : *roots) {
    auto* countdown = FindNode(root, ui::dtb::kArray, "start_countdown");
    auto* script = countdown ? FindNode(*countdown, ui::dtb::kArray, "script") : nullptr;
    if (!script) continue;
    auto* set_state = FindNode(root, ui::dtb::kArray, "set_state");
    auto* states = set_state ? FindNode(*set_state, ui::dtb::kCommand, "switch") : nullptr;
    auto* init = states ? FindNode(*states, ui::dtb::kArray, "init") : nullptr;
    if (!init) break;

    const auto command = [](const char* object, const char* method) {
      return Node::Command({Node::Symbol(object), Node::Symbol(method)});
    };
    constexpr auto xbox = "button_press_xbox_fade_out.mnm";
    constexpr auto ps3 = "button_press_ps3_fade_out.mnm";
    const auto frame = [&](const char* anim, int value) {
      auto set = command(anim, "set_frame");
      set.kids.push_back(Node::Int(value));
      return set;
    };
    const auto animate = [&](const char* anim) {
      auto play = command(anim, "animate");
      play.kids.push_back(Node::Array({Node::Symbol("range"), Node::Int(0), Node::Int(4)}));
      return play;
    };
    const auto start = Node::Command({Node::Var("this"), Node::Symbol("start_test"), Node::Var("user")});
    const auto sampling = Node::Command({Node::Var("task"), Node::Symbol("wait"),
        Node::Command({Node::Var("this"), Node::Symbol("is_processing_input")})});
    const std::vector<Node> reset{
        command(xbox, "stop_animation"), command(ps3, "stop_animation"),
        frame(xbox, 0), frame(ps3, 0)};
    // The native task waits while the test is processing input. Start the fade
    // at start_test, before that wait. The one-shot ends at zero opacity.
    // Both materials are independent. Native mesh visibility selects the prompt.
    const std::vector<Node> fade{
        command("button_press_xbox.mnm", "stop_animation"),
        command("button_press_ps3.mnm", "stop_animation"), animate(xbox), animate(ps3)};
    const auto start_test = std::find_if(script->kids.begin(), script->kids.end(),
        [&](const Node& child) { return SameDtbShape(child, start); });
    if (start_test == script->kids.end()) break;
    const auto after_start = start_test + 1;
    const auto wait_for_samples = std::find_if(after_start, script->kids.end(),
        [&](const Node& child) { return SameDtbShape(child, sampling); });
    if (wait_for_samples == script->kids.end()) break;
    const bool installed = std::ranges::equal(after_start, wait_for_samples,
                                               fade.begin(), fade.end(), SameDtbShape);
    if (!installed && after_start != wait_for_samples) break;
    if (!installed) script->kids.insert(after_start, fade.begin(), fade.end());
    if (std::search(init->kids.begin(), init->kids.end(), reset.begin(), reset.end(), SameDtbShape) ==
        init->kids.end()) {
      init->kids.insert(init->kids.end(), reset.begin(), reset.end());
    }
    return true;
  }
  if (why) *why = "calibration prompt start or reset route changed";
  return false;
}

bool AddIOSAutoPause(std::vector<ui::dtb::Node>* roots, std::string* why) {
  if (!roots) return false;
  auto staged = *roots;
  auto* enter = PanelMethod(&staged, "game_screen", "enter");
  auto* exit = PanelMethod(&staged, "game_screen", "exit");
  if (!enter || !exit || !PanelMethod(&staged, "game_screen", "check_pause")) {
    if (why) *why = "game_screen lifecycle or native pause method changed";
    return false;
  }
  const auto sym = [](const char* name) { return Node::Symbol(name); };
  const auto activity = [&](const char* path) {
    return Node::Command({sym("write_file"), Node::String(path), Node::Int(0)});
  };
  enter->kids.push_back(activity("rbbz-ios/game/enter"));
  exit->kids.push_back(activity("rbbz-ios/game/exit"));
  // Success and failure share submit_results_screen. Publish the native
  // outcome before its handler transfers focus to the results route.
  for (const auto& [method, path] : {
      std::pair{"game_won", "rbbz-ios/game/won"}, std::pair{"game_lost", "rbbz-ios/game/lost"}}) {
    if (auto* outcome = PanelMethod(&staged, "game_screen", method))
      outcome->kids.insert(outcome->kids.begin() + 1, activity(path));
  }
  // Defer consumption until the native game can pause (including song intro).
  // check_pause guards is_paused itself, so inactivity can never resume a song.
  const auto game = Node::Command({sym("game_panel"), sym("get_game")});
  const auto poll = Node::Command({sym("if"), Node::Command({sym("&&"),
      Node::Command({game, sym("can_pause")}),
      Node::Command({sym("file_exists"), Node::String("rbbz-ios/pause-request")})}),
      Node::Command({sym("game_screen"), sym("check_pause")})});
  bool found_panel = false;
  if (auto* existing = PanelMethod(&staged, "game_panel", "poll")) {
    existing->kids.push_back(poll);
    found_panel = true;
  } else {
    for (auto& root : staged) {
      if (root.tag == ui::dtb::kCommand && root.kids.size() >= 3 &&
          root.kids[0].text == "new" && root.kids[2].text == "game_panel") {
        root.kids.push_back(Node::Array({sym("poll"), poll}));
        found_panel = true;
        break;
      }
    }
  }
  if (!found_panel) {
    if (why) *why = "game_panel definition changed";
    return false;
  }
  *roots = std::move(staged);
  return true;
}

bool AddTouchHudAnimation(std::vector<ui::dtb::Node>* roots, std::string* why) {
  auto* enter = PanelMethod(roots, "game_screen", "enter");
  if (!enter || enter->kids.size() < 2) {
    if (why) *why = "game_screen enter method changed";
    return false;
  }
  const auto get_game = Node::Command({Node::Var("this"), Node::Symbol("get_game")});
  const auto hud = Node::Command({get_game, Node::Symbol("get_hud_dir")});
  const auto anim = Node::Command({hud, Node::Symbol("find"), Node::Symbol("touch_pause.anim")});
  // Native RndAnimatable::animate syntax, also used by calibration.dtb.
  enter->kids.push_back(Node::Command({anim, Node::Symbol("animate"),
      Node::Array({Node::Symbol("loop"), Node::Int(0), Node::Int(480)})}));
  return true;
}

bool AddGameplayHudLabelLayout(std::vector<Node>* roots, bool mobile, std::string* error) {
  auto* enter = PanelMethod(roots, "game_screen", "enter");
  if (!enter) {
    if (error) *error = "game_screen enter method changed";
    return false;
  }
  const auto s = Node::Symbol;
  const auto c = [](std::vector<Node> children) { return Node::Command(std::move(children)); };
  const auto hud = Node::Var("rbbz_hud");
  const auto gameplay_hud = c({c({s("game_panel"), s("get_game")}), s("get_hud_dir")});
  std::vector<Node> compact{s("do")}, wide{s("do")};
  std::vector<Node> properties;
  for (const auto& [name, alignment, bookmark] : {
           std::tuple{"score.lbl", 0x21, "rbbz_landscape_score_alignment"},
           std::tuple{"timer.lbl", 0x22, "rbbz_landscape_timer_alignment"},
           std::tuple{"pb.lbl", 0x24, "rbbz_landscape_pb_alignment"}}) {
    const auto find = c({hud, s("find"), s(name), Node::Int(0)});
    const auto label = Node::Var("rbbz_hud_label");
    const auto original = Node::Property({s(bookmark)});
    const auto set = [&](Node value) { return c({label, s("set"), s("alignment"), std::move(value)}); };
    const auto apply = [&](Node body) {
      return c({s("do"), Node::Array({label, find}), c({s("if"), label, std::move(body)})});
    };
    auto align = set(Node::Int(alignment));
    if (mobile) {
      properties.push_back(Node::Array({s(bookmark), Node::Int(0)}));
      align = c({s("do"), c({s("set"), original, c({label, s("get"), s("alignment")})}),
                 std::move(align)});
      wide.push_back(apply(set(original)));
    }
    compact.push_back(apply(std::move(align)));
  }
  if (!mobile) {
    enter->kids.push_back(c({s("do"), Node::Array({hud, gameplay_hud}), c(std::move(compact))}));
    return true;
  }

  // Snapshot each live label's authored alignment on the way into portrait.
  // Ultimate creates its optional labels in the game-screen enter handler.
  const auto update = c({s("game_panel"), s("rbbz_update_hud_label_layout")});
  const auto mode = s("rbbz_hud_labels_portrait");
  const auto current = Node::Property({mode});
  const auto portrait = Node::Var("rbbz_hud_portrait");
  const auto refresh = c({s("do"), Node::Array({portrait,
      c({s("read_file"), Node::String("rbbz-mobile-layout/gameplay/portrait")})}),
      c({s("if"), c({s("&&"), c({s("!="), portrait, current}), c({s("game_panel"), s("get_game")})}),
          c({s("do"), Node::Array({hud, gameplay_hud}),
             c({s("if"), hud, c({s("if_else"), portrait, c(std::move(compact)), c(std::move(wide))}),
                c({s("set"), current, portrait})})})})});
  enter->kids.push_back(update);
  const auto reset = c({s("set"), current, Node::Int(0)});
  auto* unload = PanelMethod(roots, "game_panel", "unload");
  if (unload) unload->kids.push_back(reset);
  auto* poll = PanelMethod(roots, "game_panel", "poll");
  if (poll) poll->kids.push_back(update);
  for (auto& root : *roots) {
    if (root.tag != ui::dtb::kCommand || root.kids.size() < 3 ||
        root.kids[0].text != "new" || root.kids[2].text != "game_panel") continue;
    if (!unload) root.kids.push_back(Node::Array({s("unload"), reset}));
    if (!poll) root.kids.push_back(Node::Array({s("poll"), update}));
    root.kids.push_back(Node::Array({mode, Node::Int(0)}));
    root.kids.insert(root.kids.end(), properties.begin(), properties.end());
    root.kids.push_back(Node::Array({s("rbbz_update_hud_label_layout"), refresh}));
    return true;
  }
  if (error) *error = "game_panel definition changed";
  return false;
}

bool AddPortraitSongsLayout(std::vector<Node>* roots, float aspect, std::string* why,
                            const ui::input_font::MobileSongSceneGroups* mobile) {
  if (!roots) return false;
  auto staged = *roots;
  if (PanelMethod(&staged, "song_select_panel", "rbbz_portrait_layout")) return true;
  if (!ui::song_management::EnsureLibrarySearch(&staged, why)) return false;
  for (const char* method : {"finish_load", "update_current_song", "mounting_finished",
                             "mounting_failed", "on_return_from_song_leaderboard", "SELECT_MSG"})
    if (!PanelMethod(&staged, "song_select_panel", method)) {
      if (why) *why = std::string("portrait song panel is missing ") + method;
      return false;
    }
  const auto s = [](std::string_view v) { return Node::Symbol(v); };
  const auto c = [](std::vector<Node> v) { return Node::Command(std::move(v)); };
  const auto f = [](float v) {
    Node node; node.tag = ui::dtb::kFloat; node.scalar = std::bit_cast<uint32_t>(v); return node;
  };
  const auto current_song = c({Node::Var("this"), s("get_current_song")});
  const auto selected_pos = c({s("songs.lst"), s("selected_pos")});
  const auto is_random = c({Node::Var("this"), s("is_play_random_song"), selected_pos});
  const auto reads_list_position = [](const Node& node, std::string_view method) {
    return node.tag == ui::dtb::kCommand && node.kids.size() == 3 &&
           node.kids[1].text == method && node.kids[2].tag == ui::dtb::kCommand &&
           node.kids[2].kids.size() == 2 && node.kids[2].kids[0].text == "songs.lst" &&
           node.kids[2].kids[1].text == "selected_pos";
  };
  // The guest's current song owns the card and preview. A viewport refresh
  // can change the native cursor without updating that song.
  for (const char* method : {"mounting_finished", "mounting_failed", "on_return_from_song_leaderboard"}) {
    auto& commands = PanelMethod(&staged, "song_select_panel", method)->kids;
    auto& body = commands.back().kids;
    if (body.size() < 4 || body[0].text != "do" ||
        body[1].kids.size() != 2 || body[1].kids[0].text != "songs_provider" ||
        body[2].kids.size() != 2 || body[2].kids[0].text != "selected_song" ||
        !reads_list_position(body[2].kids[1], "get_metadata")) {
      if (why) *why = "portrait song preview handler changed";
      return false;
    }
    body[2].kids[1] = current_song;
    body.erase(body.begin() + 1);
  }
  auto& select = PanelMethod(&staged, "song_select_panel", "SELECT_MSG")->kids;
  if (select.size() != 2 || select[1].kids.size() != 4 ||
      select[1].kids[0].text != "if_else") {
    if (why) *why = "portrait song selection handler changed";
    return false;
  }
  const auto song = Node::Var("rbbz_selected_song");
  auto& launch = select[1].kids[2];
  int metadata_reads = 0, random_checks = 0;
  const auto rewrite_launch = [&](const auto& self, Node& node) -> void {
    if (reads_list_position(node, "get_metadata")) {
      node = song;
      ++metadata_reads;
    } else if (reads_list_position(node, "is_play_random_song")) {
      node = c({s("!"), song});
      ++random_checks;
    } else {
      for (auto& child : node.kids) self(self, child);
    }
  };
  rewrite_launch(rewrite_launch, launch);
  if (metadata_reads != 5 || random_checks != 2) {
    if (why) *why = "portrait song launch paths changed";
    return false;
  }
  launch = c({s("do"), Node::Array({song, current_song}),
              c({s("if"), c({s("||"), song, is_random}), std::move(launch)})});
  const auto layout = ui::PortraitSongs(aspect);
  std::vector<Node> apply{s("rbbz_portrait_layout")};
  apply.push_back(c({s("portrait_search.lbl"), s("set_token_fmt"), s("search")}));
  for (const auto& [name, token] : {
      std::pair{"portrait_tab_songs.lbl", "my_songs"}, std::pair{"portrait_tab_store.lbl", "store"},
      std::pair{"portrait_tab_messages.lbl", "header_inbox"}, std::pair{"portrait_tab_recs.lbl", "recs"}}) {
    apply.push_back(c({s(name), s("set_token_fmt"), s(token)}));
    apply.push_back(c({s(name), s("set_showing"), s("TRUE")}));
  }
  const int rows = layout.Rows(layout.list_top, layout.list_bottom);
  for (const char* name : {"songs.lst", "song_search.lst"}) {
    apply.push_back(c({s(name), s("set"), s("display_num"), Node::Int(rows)}));
    apply.push_back(c({s(name), s("set"), s("max_display"), Node::Int(rows - 1)}));
  }
  apply.push_back(c({s("song_search.lst"), s("set"), s("list_resource"), s("portrait_song_search")}));
  apply.push_back(c({s("song_search.lst"), s("set_local_pos"), Node::Int(0), Node::Int(0),
                     f(layout.FirstRowZ(layout.list_top))}));
  apply.push_back(c({s("song_search.lst"), s("set_local_scale"), f(layout.list_scale), f(layout.list_scale), f(layout.list_scale)}));
  const float album_scale = .24f;
  apply.push_back(c({s("album_art"), s("set_local_scale"), f(album_scale), f(album_scale), f(album_scale)}));
  apply.push_back(c({s("album_art"), s("set_local_pos"),
      f(-layout.width / 2 + 27), Node::Int(0), f(layout.card_z)}));
  apply.push_back(c({c({s("album_art"), s("find"), s("album_black_bg.mesh")}),
                     s("set"), s("showing"), s("FALSE")}));
  apply.push_back(c({s("diff_meter_rnd"), s("set_local_scale"), f(.32f), f(.32f), f(.32f)}));
  apply.push_back(c({s("diff_meter_rnd"), s("set_local_pos"), f(layout.DifficultyX()), Node::Int(0),
                     f(layout.detail_text_z)}));
  apply.push_back(c({s("songs.lst"), s("refresh")}));
  // Fixed previews apply the portrait layout before native entry restores the song.
  if (!mobile) PanelMethod(&staged, "song_select_panel", "finish_load")->kids.push_back(
      c({Node::Var("this"), s("rbbz_portrait_layout")}));
  const auto details = c({s("do"), Node::Array({Node::Var("portrait_song"), current_song}),
      c({s("portrait_song_title.lbl"), s("set_display_text_string"),
         c({s("if_else"), Node::Var("portrait_song"),
            c({Node::Var("portrait_song"), s("title")}), Node::String("")})})});
  PanelMethod(&staged, "song_select_panel", "update_current_song")->kids.push_back(details);
  // Search owns the same footprint with its own native data provider.
  for (auto& root : staged) {
    const auto hide_rail = [&](const auto& self, Node& node) -> void {
      if (node.tag == ui::dtb::kCommand && node.kids.size() == 3 &&
          node.kids[0].text == "scroller.grp" && node.kids[1].text == "set_showing")
        node.kids[2] = s("FALSE");
      for (auto& child : node.kids) self(self, child);
    };
    if (!mobile) hide_rail(hide_rail, root);
    if (root.tag == ui::dtb::kCommand && root.kids.size() > 2 &&
        root.kids[0].text == "new" && root.kids[2].text == "song_select_panel") {
      if (!mobile) {
        root.kids.push_back(Node::Array(apply));
        continue;
      }
      constexpr char kMode[] = "rbbz_mobile_songs_mode";
      constexpr char kRevision[] = "rbbz_mobile_songs_revision";
      constexpr char kReady[] = "rbbz_mobile_songs_ready";
      const auto set = [&](std::string_view key, Node value) {
        return c({Node::Var("this"), s("set"), s(key), std::move(value)});
      };
      const auto property = [&](std::string_view key) { return Node::Property({s(key)}); };
      const auto read = [&](std::string_view key) {
        return c({s("read_file"), Node::String("rbbz-mobile-layout/songs/" + std::string(key))});
      };
      const auto write = [&](std::string_view key) {
        return c({s("write_file"), Node::String("rbbz-mobile-layout/songs/" + std::string(key)), Node::Int(0)});
      };
      const auto showing = [&](std::string_view name, bool light) {
        return c({s(name), s("set_showing"), s(light ? "TRUE" : "FALSE")});
      };
      const auto poll_layout = c({Node::Var("this"), s("rbbz_mobile_songs_layout")});
      if (auto* poll = PanelMethod(&staged, "song_select_panel", "poll")) poll->kids.push_back(poll_layout);
      else root.kids.push_back(Node::Array({s("poll"), poll_layout}));
      auto* load = PanelMethod(&staged, "song_select_panel", "finish_load");
      for (const auto& [list, retained] : {std::pair{"songs.lst", "rbbz_retained_mysongs.lst"},
           std::pair{"song_search.lst", "rbbz_retained_song_search.lst"}}) {
        // Keep the resident retail art alive while the same visible list uses
        // compact rows. The owner directory releases both on unload.
        load->kids.push_back(c({s("new"), s("UIList"), s(retained)}));
        load->kids.push_back(c({s(retained), s("copy"), s(list), Node::Int(0)}));
        load->kids.push_back(showing(retained, false));
      }
      load->kids.push_back(set(kMode, Node::Int(0)));
      load->kids.push_back(set(kRevision, Node::Int(uint32_t(-1))));
      load->kids.push_back(set(kReady, Node::Int(0)));
      root.kids.push_back(Node::Array({s(kMode), Node::Int(0)}));
      root.kids.push_back(Node::Array({s(kRevision), Node::Int(uint32_t(-1))}));
      root.kids.push_back(Node::Array({s(kReady), Node::Int(0)}));
      std::vector<Node> record{s("do")};
      std::vector<Node> restore{s("do")};
      std::vector<Node> compact{s("do")};
      const auto bookmark = [&](Node object, Node key) {
        const std::string name = "rbbz_mobile_songs_saved_" + std::to_string(root.kids.size());
        root.kids.push_back(Node::Array({s(name), Node::Int(0)}));
        record.push_back(set(name, c({object, s("get"), key})));
        restore.push_back(c({std::move(object), s("set"), std::move(key), property(name)}));
      };
      const auto rail_insets = ui::PortraitSongTool(aspect, false);
      const auto text_size = Node::Array({s("styles"), Node::Int(0), s("text_size")});
      const auto label = [&](std::string_view name, float width, float size) {
        for (const auto& [key, value] : {std::pair{Node::Symbol("width"), f(width)},
             std::pair{text_size, f(size)}}) {
          bookmark(s(name), key);
          compact.push_back(c({s(name), s("set"), key, value}));
        }
      };
      label("sorting.lbl", rail_insets.width - 8, 12);
      label("artist.lbl", 0, 10);
      label("album.lbl", 0, 9);
      label("genre_year.lbl", 0, 9);
      for (const char* text : {"artist.lbl", "album.lbl", "genre_year.lbl"}) {
        bookmark(s(text), s("alignment"));
        compact.push_back(c({s(text), s("set"), s("alignment"), Node::Int(0x21)}));
      }

      // These controls stay in their retail parent graph. The shared groups
      // move to identity in portrait, so child positions match the compact scene.
      const auto pose = [&](std::string_view object, float x, float z, float sx = 1, float sz = 1) {
        const std::string stem = "rbbz_mobile_songs_xfm_" + std::to_string(root.kids.size());
        for (const auto& [getter, setter, part] : {
            std::tuple{"get_local_pos", "set_local_pos", "pos"},
            std::tuple{"get_local_scale", "set_local_scale", "scale"}}) {
          std::vector<Node> capture{s("do")};
          std::vector<Node> get{s(object), s(getter)};
          std::vector<Node> put{s(object), s(setter)};
          std::vector<Node> variables;
          for (const char axis : {'x', 'y', 'z'}) {
            const auto key = stem + part + axis;
            const auto var = Node::Var(key);
            root.kids.push_back(Node::Array({s(key), Node::Int(0)}));
            capture.push_back(Node::Array({var, f(0)}));
            get.push_back(var);
            put.push_back(property(key));
            variables.push_back(set(key, var));
          }
          capture.push_back(c(std::move(get)));
          capture.insert(capture.end(), variables.begin(), variables.end());
          record.push_back(c(std::move(capture)));
          restore.push_back(c(std::move(put)));
        }
        compact.push_back(c({s(object), s("set_local_scale"), f(sx), f(1), f(sz)}));
        compact.push_back(c({s(object), s("set_local_pos"), f(x), f(0), f(z)}));
      };
      for (const char* group : {"songlist.grp", "songselect.grp", "right_col.grp"}) pose(group, 0, 0);
      pose("songs.lst", 0, layout.FirstRowZ(layout.list_top), layout.list_scale, layout.list_scale);
      pose("song_search.lst", 0, layout.FirstRowZ(layout.list_top), layout.list_scale, layout.list_scale);
      pose("artist.lbl", layout.DetailTextX(), layout.card_z + 4);
      pose("album.lbl", layout.DetailTextX(), layout.card_z - 8);
      pose("genre_year.lbl", layout.DetailTextX(), layout.detail_text_z);
      pose("sorting.lbl", rail_insets.x, rail_insets.z);
      pose("album_art", -layout.width / 2 + 27, layout.card_z, .24f, .24f);
      const auto album_background = c({s("album_art"), s("find"), s("album_black_bg.mesh")});
      bookmark(album_background, s("showing"));
      compact.push_back(c({album_background, s("set"), s("showing"), s("FALSE")}));
      pose("diff_meter_rnd", layout.DifficultyX(), layout.detail_text_z, .32f, .32f);
      pose("InlineHelp.ihp", 0, -197);

      for (const auto& [name, landscape_style, portrait_style] : {
           std::tuple{"songs.lst", "list_mysongs", "portrait_mysongs"},
           std::tuple{"song_search.lst", "list_store_songpage", "portrait_song_search"}}) {
        for (const auto& key : {"display_num", "max_display"}) bookmark(s(name), s(key));
        restore.push_back(c({s(name), s("set"), s("list_resource"), s(landscape_style)}));
        compact.push_back(c({s(name), s("set"), s("display_num"), Node::Int(rows)}));
        compact.push_back(c({s(name), s("set"), s("max_display"), Node::Int(rows - 1)}));
        compact.push_back(c({s(name), s("set"), s("list_resource"), s(portrait_style)}));
        compact.push_back(c({s(name), s("refresh")}));
        restore.push_back(c({s(name), s("refresh")}));
      }
      for (const auto& group : mobile->portrait) {
        compact.push_back(showing(group, true));
        restore.push_back(showing(group, false));
      }
      for (const auto& group : mobile->landscape) {
        compact.push_back(showing(group, false));
        restore.push_back(showing(group, true));
      }
      for (const auto& [name, token] : {std::pair{"portrait_tab_songs.lbl", "my_songs"},
           std::pair{"portrait_tab_store.lbl", "store"}, std::pair{"portrait_tab_messages.lbl", "header_inbox"},
           std::pair{"portrait_tab_recs.lbl", "recs"}, std::pair{"portrait_search.lbl", "search"}}) {
        compact.push_back(c({s(name), s("set_token_fmt"), s(token)}));
      }
      compact.push_back(set(kMode, Node::Int(1)));
      restore.push_back(set(kMode, Node::Int(0)));
      const auto version = Node::Var("rbbz_mobile_songs_next_revision");
      // Let the retail provider construct its custom rows before loading the
      // compact resource, including on a cold portrait boot.
      root.kids.push_back(Node::Array({s("rbbz_mobile_songs_layout"), c({s("if"),
          c({s("||"), property(kReady), read("ready")}), c({s("do"),
          Node::Array({version, read("revision")}),
          c({s("unless"), c({s("=="), property(kRevision), version}), c({s("do"),
              set(kReady, Node::Int(1)), set(kRevision, version),
              c({s("if_else"), read("portrait"),
                  c({s("unless"), property(kMode), c({s("do"),
                      c({s("if"), c({s("shortcuts.grp"), s("showing")}),
                          showing("shortcuts.grp", false),
                          c({Node::Var("this"), s("set_focus"), s("songs.lst")})}),
                      write("capture"),
                      c(std::move(record)), c(std::move(compact)), write("restore")})}),
                  c({s("if"), property(kMode), c({s("do"), write("capture"),
                      c(std::move(restore)), write("restore")})})})})})})})}));
    }
  }
  *roots = std::move(staged);
  return true;
}

std::optional<Node> PortraitStoreDialogAction(const Node& node) {
  if (node.tag != ui::dtb::kCommand || node.kids.size() != 3 || node.kids[0].text != "continue.lbl" ||
      (node.kids[1].text != "set_token_fmt" && node.kids[1].text != "set_display_text_string")) return {};
  const auto s = [](std::string_view value) { return Node::Symbol(value); };
  const auto c = [](std::vector<Node> values) { return Node::Command(std::move(values)); };
  const bool token = node.kids[1].text == "set_token_fmt";
  const auto& value = node.kids[2].text;
  const bool refresh = token && value == store::kDownloadRefreshToken;
  const bool cancel = token && (value == store::kDownloadCancelToken || value == store::kSearchCancelToken);
  std::string caption, close_caption;
  if (!token) {
    constexpr std::string_view confirm = "<alt1>A</alt1> ";
    constexpr std::string_view dismiss = "<alt1>B</alt1> ";
    const auto back = value.find(dismiss);
    if (value.starts_with(confirm)) {
      caption = value.substr(confirm.size(), back - confirm.size());
      while (!caption.empty() && caption.back() == ' ') caption.pop_back();
    }
    if (back != std::string::npos) close_caption = value.substr(back + dismiss.size());
  }
  return c({s("do"),
      c({s("continue.lbl"), s(refresh ? "set_token_fmt" : "set_display_text_string"),
          refresh ? s("rbbz_portrait_refresh") : Node::String(caption)}),
      c({s("continue.lbl"), s("set_showing"), s(refresh || !caption.empty() ? "TRUE" : "FALSE")}),
      c({s("portrait_dialog_close.lbl"), s(token ? "set_token_fmt" : "set_display_text_string"),
          token ? s(cancel ? "cancel" : "rbbz_portrait_close") : Node::String(close_caption)}),
      c({s("portrait_dialog_close.lbl"), s("set_showing"), s(token || !close_caption.empty() ? "TRUE" : "FALSE")})});
}

bool AddPortraitStoreLayout(std::vector<Node>* roots, float aspect, bool info, std::string* why) {
  if (!roots) return false;
  auto staged = *roots;
  const auto s = [](std::string_view v) { return Node::Symbol(v); };
  const auto c = [](std::vector<Node> v) { return Node::Command(std::move(v)); };
  const auto f = [](float v) {
    Node node; node.tag = ui::dtb::kFloat; node.scalar = std::bit_cast<uint32_t>(v); return node;
  };
  const auto layout = ui::PortraitSongs(aspect);
  const auto offer = ui::PortraitStoreOffer(aspect);
  const auto append = [&](const char* panel, const char* method, std::vector<Node> commands) {
    auto* target = PanelMethod(&staged, panel, method);
    if (!target) { if (why) *why = std::string("portrait store lifecycle missing: ") + panel + "." + method; return false; }
    // Entry can end in a native state guard that refuses commerce while the
    // screen callback initializes it. Geometry must already be in place.
    const auto at = std::string_view(method) == "enter" ? target->kids.begin() + 1 : target->kids.end();
    target->kids.insert(at, commands.begin(), commands.end());
    return true;
  };
  const auto position = [&](const char* name, float x, float z) {
    return c({s(name), s("set_local_pos"), f(x), f(0), f(z)});
  };
  const auto scale = [&](Node object, float value) {
    return c({object, s("set_local_scale"), f(value), f(value), f(value)});
  };
  const auto list = [&](const char* name, int rows, const char* resource, float z) {
    return std::vector<Node>{
      c({s(name), s("set"), s("display_num"), Node::Int(rows)}),
      c({s(name), s("set"), s("max_display"), Node::Int(rows - 1)}),
      c({s(name), s("set"), s("list_resource"), s(resource)}),
      position(name, 0, z), scale(s(name), layout.list_scale),
      // SetNumDisplay rebuilds the label elements, including after a native
      // provider callback has filled them. Refill before the next draw.
      c({s(name), s("refresh")})};
  };
  if (info) {
    if (!PanelMethod(&staged, "store_info_panel", "refresh_panel")) return false;
    auto commands = list("buttons.lst", 2, "portrait_store_info", -45);
    commands.push_back(c({s("portrait_tab_store.lbl"), s("set_token_fmt"), s("store")}));
    commands.push_back(c({s("rating.grp"), s("set_local_pos"), f(0), f(0), f(0)}));
    // Credit generation writes landscape geometry on every refresh. Reapply
    // the portrait bounds after it, keeping optional credit visibility intact.
    for (const auto& text : ui::PortraitStoreOfferLabels(offer)) {
      commands.push_back(position(text.name.data(), offer.Left(), text.top));
      for (const auto& [property, value] : {std::pair{"width", offer.TextWidth()}, {"height", text.height}})
        commands.push_back(c({s(text.name), s("set"), s(property), f(value)}));
      commands.push_back(c({s(text.name), s("set"), Node::Array({s("styles"), Node::Int(0), s("text_size")}), f(text.size)}));
    }
    commands.push_back(c({s("store_details_panel"), s("rbbz_portrait_offer_layout"), s("TRUE")}));
    if (!append("store_info_panel", "refresh_panel", commands)) return false;
    if (auto* refresh = PanelMethod(&staged, "store_info_panel", "refresh_buttons")) {
      // The focused list dispatches the current action through its native
      // SELECT_MSG. Back is represented by the separate footer action.
      const auto remove_exit = [&](const auto& self, Node& node) -> void {
        // The guest's do evaluator executes each statement as a command.
        // Erase the insertion so no literal is left in its place.
        if (node.tag == ui::dtb::kCommand && !node.kids.empty() && node.kids[0].text == "do") {
          std::erase_if(node.kids, [](const Node& statement) {
            return statement.tag == ui::dtb::kCommand && statement.kids.size() == 4 &&
                   statement.kids[0].text == "insert_elem" && statement.kids[3].text == "exit";
          });
        }
        for (auto& kid : node.kids) self(self, kid);
      };
      remove_exit(remove_exit, *refresh);
      refresh->kids.push_back(c({s("store_info.ihp"), s("set_action_token"), s("kAction_Cancel"), s("back")}));
      refresh->kids.push_back(c({s("if_else"), c({s(">"), c({s("buttons.lst"), s("num_data")}), Node::Int(0)}),
          c({s("do"), c({s("buttons.lst"), s("set_selected"), Node::Int(0)}),
             c({s("store_info.ihp"), s("set_action_token"), s("kAction_Confirm"),
                c({s("buttons.lst"), s("selected_sym")})})}),
          c({s("store_info.ihp"), s("clear_action_token"), s("kAction_Confirm")})}));
    }
  } else {
    for (const auto& [panel, method, name, resource] : {
        std::tuple{"store_menu_panel", "enter", "filter.lst", "portrait_store_menu"},
        {"store_menu_panel", "new_provider", "filter.lst", "portrait_store_menu"},
        {"store_browser_panel", "refresh_list", "song.lst", "portrait_store_browser"}}) {
      const bool menu = std::string_view(name) == "filter.lst";
      const float top = ui::kPortraitLibraryContentTop;
      const float bottom = menu ? ui::kPortraitLibraryFooterTop + ui::kPortraitLibraryGap : layout.list_bottom;
      const int rows = layout.Rows(top, bottom, ui::kPortraitMenuRowStep);
      auto commands = list(name, rows, resource, layout.FirstRowZ(top));
      if (!menu)
        commands.push_back(c({s("store_details_panel"), s("rbbz_portrait_offer_layout"), s("FALSE")}));
      commands.push_back(c({s("portrait_tab_store.lbl"), s("set_token_fmt"), s("store")}));
      if (!append(panel, method, commands)) return false;
    }
    if (!append("store_menu_panel", "enter", {
        c({s("store_banner_panel"), s("set_album_visibility"), s("FALSE")})})) return false;
    if (!append("store_details_panel", "refresh", {
        scale(s("difficulty"), .28f)})) return false;
    // The browser and the offer screen share this panel and its art loader.
    // Switch the geometry when the browser binds its provider or opens an offer.
    const auto place_details = [&](bool expanded) {
      const auto show = [&](const char* name, bool showing) {
        return c({s(name), s("set_showing"), s(showing ? "TRUE" : "FALSE")});
      };
      const float left = expanded ? offer.Left() : -layout.width / 2 + 54;
      const float z = expanded ? offer.ExtrasTop() : layout.card_z + 7;
      return c({s("do"),
          scale(s("album.mesh"), expanded ? offer.art_size / 40 : 1),
          position("album.mesh", expanded ? 0.f : -layout.width / 2 + 27,
                   expanded ? offer.ArtZ() : layout.card_z),
          show("portrait_store_card.mesh", !expanded), show("portrait_store_card_border.mesh", !expanded),
          show("portrait_store_cover.mesh", expanded), show("portrait_store_cover_border.mesh", expanded),
          show("artist.lbl", !expanded),
          position("album.lbl", left, z), position("genre.lbl", left, z - (expanded ? 10 : 12)),
          position("year.lbl", left, z - (expanded ? 23 : 24)),
          position("difficulty", layout.width / 2 - 30, expanded ? z - 24 : layout.card_z - 20)});
    };
    for (auto& root : staged) {
      if (root.tag != ui::dtb::kCommand || root.kids.size() < 3 || root.kids[2].text != "store_details_panel") continue;
      root.kids.push_back(Node::Array({s("rbbz_portrait_offer_layout"), Node::Array({Node::Var("expanded")}),
          c({s("if_else"), Node::Var("expanded"), place_details(true), place_details(false)})}));
      break;
    }
    // Retire the landscape rails/banner and loading chrome after their state
    // callbacks, which can otherwise re-show them after a catalogue request.
    const auto suppress = [&](const auto& self, Node& node) -> void {
      if (node.tag == ui::dtb::kCommand && node.kids.size() >= 3 &&
          node.kids[1].text == "set_showing" && node.kids[0].text == "scroller.grp")
        node.kids[2] = s("FALSE");
      if (node.tag == ui::dtb::kCommand && node.kids.size() >= 3 &&
          node.kids[0].text == "store_banner_panel" && node.kids[1].text == "set_album_visibility")
        node.kids[2] = s("FALSE");
      for (auto& kid : node.kids) self(self, kid);
    };
    for (auto& root : staged) suppress(suppress, root);
  }
  // Search and transfer status share one portrait scene and retain
  // their native poll and input handlers.
  for (auto& root : staged) {
    if (root.tag != ui::dtb::kCommand || root.kids.size() < 3) continue;
    const auto& panel = root.kids[2].text;
    if (panel != store::kSearchLoadingPanel && panel != store::kDownloadPanelName &&
        panel != "rbbz_library_panel") continue;
    for (auto& member : root.kids)
      if (member.tag == ui::dtb::kArray && member.kids.size() == 2 && member.kids[0].text == "file")
        member.kids[1] = Node::String("../error/portrait_store_dialog.milo");
    const auto actions = [&](const auto& self, Node& node) -> void {
      if (auto action = PortraitStoreDialogAction(node)) {
        node = std::move(*action);
        return;
      }
      for (auto& kid : node.kids) self(self, kid);
    };
    actions(actions, root);
  }
  *roots = std::move(staged);
  return true;
}

bool AddMobileHubLayout(std::vector<Node>* roots, float aspect, bool inbox,
                        const ui::input_font::MobileSceneGroups& groups, std::string* error) {
  const std::string panel = inbox ? "inbox_panel" : "recommendation_panel";
  const std::string route = inbox ? "inbox" : "recommendations";
  const std::string prefix = "rbbz_mobile_" + route + "_";
  const std::string mode = prefix + "portrait";
  const std::string revision = prefix + "revision";
  const std::string ready = prefix + "ready";
  const std::string update = prefix + "update";
  const auto s = Node::Symbol;
  const auto c = [](std::vector<Node> nodes) { return Node::Command(std::move(nodes)); };
  const auto f = [](float value) {
    Node node; node.tag = ui::dtb::kFloat; node.scalar = std::bit_cast<uint32_t>(value); return node;
  };
  const auto property = [&](std::string_view name) { return Node::Property({s(name)}); };
  const auto set = [&](std::string_view name, Node value) {
    return c({s("set"), property(name), std::move(value)});
  };
  const auto self = [&](std::string_view name) { return c({Node::Var("this"), s(name)}); };
  const auto show = [&](std::string_view object, bool visible) {
    return c({s(object), s("set_showing"), s(visible ? "TRUE" : "FALSE")});
  };
  const auto read = [&](std::string_view action) {
    return c({s("read_file"), Node::String("rbbz-mobile-layout/" + std::string(action))});
  };
  const auto write = [&](std::string_view action) {
    return c({s("write_file"), Node::String("rbbz-mobile-layout/lists/" + std::string(action)), Node::Int(0)});
  };
  auto* load = PanelMethod(roots, panel, "finish_load");
  const bool has_load = load != nullptr;
  auto* poll = PanelMethod(roots, panel, "poll");
  for (auto& root : *roots) {
    if (root.tag != ui::dtb::kCommand || root.kids.size() < 3 ||
        root.kids[0].text != "new" || root.kids[2].text != panel) continue;
    if (poll) poll->kids.push_back(self(update));
    if (load) {
      // The owner vector can move when its new methods are appended below.
      for (const auto& name : {mode, ready}) load->kids.push_back(set(name, Node::Int(0)));
      load->kids.push_back(set(revision, Node::Int(uint32_t(-1))));
    }
    if (!poll) root.kids.push_back(Node::Array({s("poll"), self(update)}));
    for (const auto& name : {mode, ready}) root.kids.push_back(Node::Array({s(name), Node::Int(0)}));
    root.kids.push_back(Node::Array({s(revision), Node::Int(uint32_t(-1))}));
    std::vector<Node> initialize{s("finish_load")};
    if (!has_load) {
      initialize.push_back(set(mode, Node::Int(0)));
      initialize.push_back(set(ready, Node::Int(0)));
      initialize.push_back(set(revision, Node::Int(uint32_t(-1))));
    }
    std::vector<Node> snapshot{s("do")}, compact{s("do")}, wide{s("do")};
    const auto assign = [&](std::string_view object, Node field, std::optional<Node> value) {
      const auto saved = prefix + "property_" + std::to_string(root.kids.size());
      root.kids.push_back(Node::Array({s(saved), Node::Int(0)}));
      snapshot.push_back(set(saved, c({s(object), s("get"), field})));
      if (value) compact.push_back(c({s(object), s("set"), field, std::move(*value)}));
      wide.push_back(c({s(object), s("set"), std::move(field), property(saved)}));
    };
    const auto pose = [&](std::string_view object, float x, float z, float scale = 1.f) {
      for (const auto& [getter, setter] : {std::pair{"get_local_scale", "set_local_scale"},
                                         std::pair{"get_local_pos", "set_local_pos"}}) {
        const auto pose_name = prefix + "pose_" + std::to_string(root.kids.size());
        std::vector<Node> get{s(object), s(getter)}, put{s(object), s(setter)};
        std::array<std::string, 3> saved{pose_name + "x", pose_name + "y", pose_name + "z"};
        for (const auto& field : saved) {
          root.kids.push_back(Node::Array({s(field), Node::Int(0)}));
          const auto var = Node::Var(field);
          snapshot.push_back(Node::Array({var, f(0)}));
          get.push_back(var);
          put.push_back(property(field));
        }
        snapshot.push_back(c(std::move(get)));
        for (const auto& field : saved) snapshot.push_back(set(field, Node::Var(field)));
        wide.push_back(c(std::move(put)));
        const bool sizing = std::string_view(setter) == "set_local_scale";
        compact.push_back(c({s(object), s(setter), f(sizing ? scale : x),
                             f(sizing ? scale : 0), f(sizing ? scale : z)}));
      }
    };
    const auto label = [&](const char* name, float x, float z, float width, float size) {
      pose(name, x, z);
      assign(name, s("width"), f(width));
      assign(name, s("alignment"), Node::Int(0x11));
      assign(name, s("fit_type"), Node::Int(0));
      assign(name, Node::Array({s("styles"), Node::Int(0), s("text_size")}), f(size));
      assign(name, s("height"), std::nullopt);
    };
    const auto list = [&](const char* name, const char* retail, const char* portrait, int rows) {
      const auto hold = prefix + name;
      initialize.push_back(c({s("new"), s("UIList"), s(hold)}));
      initialize.push_back(c({s(hold), s("copy"), s(name), Node::Int(0)}));
      initialize.push_back(show(hold, false));
      assign(name, s("display_num"), Node::Int(rows));
      assign(name, s("min_display"), Node::Int(0));
      assign(name, s("max_display"), Node::Int(rows - 1));
      for (const auto& [commands, resource] : {std::pair{&compact, portrait}, std::pair{&wide, retail}}) {
        commands->push_back(c({s(name), s("set"), s("list_resource"), s(resource)}));
        commands->push_back(c({s(name), s("refresh")}));
      }
    };
    pose("InlineHelp.ihp", 0, -197);
    if (inbox) {
      const auto layout = ui::PortraitMessages(aspect);
      const float left = -layout.width / 2 + ui::kPortraitLibraryInset;
      const float width = layout.width - 2 * ui::kPortraitLibraryInset;
      pose("songs.lst", 0, layout.list_z);
      pose("loading.grp", 0, 70, .7f);
      label("subject.lbl", left, layout.subject_top, width, 16.f);
      label("message.lbl", left, layout.body_top, width, 13.f);
      for (const char* name : {"waiting_txt.lbl", "challenge_txt.lbl"}) label(name, left, 35, width, 14.f);
      list("songs.lst", "list_inbox", "portrait_inbox", layout.rows);
    } else {
      const auto layout = ui::PortraitRecommendations(aspect);
      for (const char* name : {"home.grp", "info.grp", "mini_leaders.grp", "no_board.grp", "unavailable.grp"})
        pose(name, 0, 0);
      pose("recommendations.lst", 0, layout.carousel_z);
      pose("mini_leaders.lst", 0, layout.leaderboard_z);
      pose("loading_audio.grp", layout.width / 2 - 12, -152, .25f);
      for (const auto& [name, z, size] : {std::tuple{"song_title.lbl", layout.TitleTop(), 18.f},
            {"song_artist.lbl", layout.ArtistTop(), 13.f}, {"song_info.lbl", layout.InfoTop(), 11.f},
            {"description.lbl", layout.ReasonTop(), 13.f},
            {"lb_title.lbl", layout.leaderboard_title_top, 11.f},
            {"rank_first.lbl", -136.f, 12.f}, {"unavailablel.lbl", -136.f, 12.f}})
        label(name, layout.Left(), z, layout.TextWidth(), size);
      for (const char* name : {"spinner_hoz", "spinner_vert", "spinner_hoz1"}) pose(name, 0, 0);
      for (const char* setting : {"circular", "scroll_past_min_display", "scroll_past_max_display"})
        assign("recommendations.lst", s(setting), s("FALSE"));
      list("recommendations.lst", "list_recommendations_albums", "portrait_recommendations", 1);
      list("mini_leaders.lst", "list_home_lb", "portrait_rec_leaders", 2);
    }
    for (const auto& group : groups.portrait) {
      compact.push_back(show(group, true)); wide.push_back(show(group, false));
    }
    for (const auto& group : groups.landscape) {
      compact.push_back(show(group, false)); wide.push_back(show(group, true));
    }
    for (const auto* name : inbox ? std::initializer_list<const char*>{"subject.lbl", "message.lbl"}
                                  : std::initializer_list<const char*>{"song_title.lbl", "song_artist.lbl",
                                                                        "song_info.lbl", "description.lbl"})
      compact.push_back(c({s(name), s("set_height_from_text")}));
    if (auto* finish = PanelMethod(roots, panel, "finish_load"))
      finish->kids.insert(finish->kids.end(), initialize.begin() + 1, initialize.end());
    else
      root.kids.push_back(Node::Array(std::move(initialize)));
    const auto next = Node::Var(prefix + "next_revision");
    const auto change = c({s("if_else"), read("portrait"),
        c({s("unless"), property(mode), c({s("do"), write("capture"), c(std::move(snapshot)),
            c(std::move(compact)), write("restore"), set(mode, Node::Int(1))})}),
        c({s("if"), property(mode), c({s("do"), write("capture"), c(std::move(wide)),
            write("restore"), set(mode, Node::Int(0))})})});
    const char* focus_list = inbox ? "songs.lst" : "recommendations.lst";
    const auto empty = c({s("=="), c({s(focus_list), s("num_data")}), Node::Int(0)});
    const auto settled = c({s("!"), c({s("ui"), s("in_transition")})});
    root.kids.push_back(Node::Array({s(update), c({s("if"),
        c({s("||"), property(ready), read("lists/ready"),
            c({s("&&"), self("is_up"), settled, empty})}),
        c({s("do"), Node::Array({next, read("revision")}),
            c({s("unless"), c({s("=="), property(revision), next}), c({s("do"),
                set(ready, Node::Int(1)), set(revision, next), change})})})})}));
    return true;
  }
  if (error) *error = "mobile library panel definition changed: " + panel;
  return false;
}

bool AddPortraitMessagesLayout(std::vector<Node>* roots, float aspect, std::string* why,
                               bool live) {
  if (!roots) return false;
  auto staged = *roots;
  auto* enter = PanelMethod(&staged, "inbox_panel", "enter");
  auto* updated = PanelMethod(&staged, "inbox_panel", "on_messages_updated");
  auto* scroll = PanelMethod(&staged, "inbox_panel", "SCROLL_MSG");
  auto* exit = PanelMethod(&staged, "inbox_panel", "exit");
  auto* help = PanelMethod(&staged, "inbox_panel", "update_inline_help");
  if (!enter || !updated || !scroll || !exit || !help) {
    if (why) *why = "portrait messages lifecycle changed";
    return false;
  }
  const auto s = [](std::string_view v) { return Node::Symbol(v); };
  const auto c = [](std::vector<Node> v) { return Node::Command(std::move(v)); };
  const auto f = [](float v) {
    Node n; n.tag = ui::dtb::kFloat; n.scalar = std::bit_cast<uint32_t>(v); return n;
  };
  const auto layout = ui::PortraitMessages(aspect);
  if (!live) {
    enter->kids.insert(enter->kids.begin() + 1, {
        c({s("songs.lst"), s("set"), s("display_num"), Node::Int(layout.rows)}),
        c({s("songs.lst"), s("set"), s("min_display"), Node::Int(0)}),
        c({s("songs.lst"), s("set"), s("max_display"), Node::Int(layout.rows - 1)})});
    for (const char* action : {"kAction_Confirm", "kAction_Start", "kAction_Option", "kAction_ShellOption"})
      help->kids.push_back(c({s("InlineHelp.ihp"), s("clear_action_token"), s(action)}));
    enter->kids.push_back(c({s("songs.lst"), s("refresh")}));
  }
  enter->kids.push_back(c({s("portrait_tab_messages.lbl"), s("set_token_fmt"), s("header_inbox")}));
  for (auto* callback : {enter, updated, scroll})
    for (const char* label : {"subject.lbl", "message.lbl"}) {
      const auto measure = c({s(label), s("set_height_from_text")});
      callback->kids.push_back(live
          ? c({s("if"), Node::Property({s("rbbz_mobile_inbox_portrait")}), measure}) : measure);
    }
  const auto hide_rail = [&](auto&& self, Node& node) -> void {
    if (node.tag == ui::dtb::kCommand && node.kids.size() == 3 &&
        node.kids[0].text == "scroller.grp" && node.kids[1].text == "set_showing")
      node.kids[2] = s("FALSE");
    for (auto& kid : node.kids) self(self, kid);
  };
  if (!live) for (auto& root : staged) hide_rail(hide_rail, root);
  *roots = std::move(staged);
  return true;
}

bool AddPortraitCareerLeaderboardLayout(std::vector<Node>* roots, std::string* error) {
  auto* header = PanelMethod(roots, "career_leaderboard_panel", "set_header");
  auto* enter = PanelMethod(roots, "career_leaderboard_screen", "enter");
  if (!header || header->kids.size() != 3 || !enter) {
    if (error) *error = "portrait career leaderboard callbacks changed";
    return false;
  }
  const auto background_object = [](const Node& node, std::string_view name) {
    return node.tag == ui::dtb::kCommand && node.kids.size() == 3 &&
        node.kids[0].text == "background_panel" && node.kids[1].text == "find" &&
        node.kids[2].text == name;
  };
  auto& body = header->kids[2].kids;
  const auto title = std::find_if(body.begin(), body.end(), [&](const Node& node) {
    return node.tag == ui::dtb::kArray && node.kids.size() == 2 &&
        node.kids[0].text == "header_label" && background_object(node.kids[1], "lb_header.lbl");
  });
  const auto shared_group = std::find_if(enter->kids.begin(), enter->kids.end(), [&](const Node& node) {
    return node.tag == ui::dtb::kCommand && node.kids.size() == 3 &&
        background_object(node.kids[0], "Leaderboards.grp") && node.kids[1].text == "set_showing";
  });
  if (title == body.end() || shared_group == enter->kids.end()) {
    if (error) *error = "portrait career leaderboard title route changed";
    return false;
  }
  // The career panel owns its title in portrait. The shared title still serves
  // the song leaderboard panel when it takes focus in other screens.
  title->kids[1] = Node::Command({Node::Var("this"), Node::Symbol("find"), Node::Symbol("lb_header.lbl")});
  shared_group->kids[2] = Node::Symbol("FALSE");
  return true;
}

bool AddPortraitRecommendationsLayout(std::vector<Node>* roots, float /*aspect*/, std::string* why,
                                      bool live) {
  if (!roots) return false;
  auto staged = *roots;
  auto* enter = PanelMethod(&staged, "recommendation_panel", "enter");
  auto* exit = PanelMethod(&staged, "recommendation_panel", "exit");
  auto* update = PanelMethod(&staged, "recommendation_panel", "update_recommendation_info");
  auto* board = PanelMethod(&staged, "recommendation_panel", "update_lb_ui_for_focus_rec");
  auto* board_updated = PanelMethod(&staged, "recommendation_panel", "on_mini_leaderboards_updated");
  auto* board_failed = PanelMethod(&staged, "recommendation_panel", "on_leaderboard_failed");
  if (!enter || !exit || !update || !board || !board_updated || !board_failed) {
    if (why) *why = "portrait recommendations lifecycle changed";
    return false;
  }
  const auto s = [](std::string_view v) { return Node::Symbol(v); };
  const auto c = [](std::vector<Node> v) { return Node::Command(std::move(v)); };
  const auto f = [](float v) {
    Node n; n.tag = ui::dtb::kFloat; n.scalar = std::bit_cast<uint32_t>(v); return n;
  };
  // Size before the native provider bindings, preserving saved selection and
  // avoiding empty elements when SetNumDisplay recreates the widgets.
  if (!live) enter->kids.insert(enter->kids.begin() + 1, {
      c({s("recommendations.lst"), s("set"), s("display_num"), Node::Int(1)}),
      c({s("recommendations.lst"), s("set"), s("min_display"), Node::Int(0)}),
      c({s("recommendations.lst"), s("set"), s("max_display"), Node::Int(0)}),
      c({s("recommendations.lst"), s("set"), s("circular"), s("FALSE")}),
      c({s("recommendations.lst"), s("set"), s("scroll_past_min_display"), s("FALSE")}),
      c({s("recommendations.lst"), s("set"), s("scroll_past_max_display"), s("FALSE")}),
      c({s("mini_leaders.lst"), s("set"), s("display_num"), Node::Int(2)}),
      c({s("mini_leaders.lst"), s("set"), s("max_display"), Node::Int(1)})});
  for (const auto& [label, token] : {std::pair{"portrait_tab_recs.lbl", "recs"},
      {"portrait_rec_previous.lbl", "rbbz_rec_previous"}, {"portrait_rec_next.lbl", "rbbz_rec_next"},
      {"portrait_rec_empty.lbl", "rbbz_rec_empty"}})
    enter->kids.push_back(c({s(label), s("set_token_fmt"), s(token)}));
  enter->kids.push_back(c({s("portrait_tab_recs.lbl"), s("set_showing"), s("TRUE")}));
  enter->kids.push_back(c({s("portrait_rec_empty.lbl"), s("set_height_from_text")}));
  if (!live) for (const char* spinner : {"spinner_hoz", "spinner_vert", "spinner_hoz1"})
    enter->kids.push_back(c({s(spinner), s("set_local_pos"), f(0), f(0), f(0)}));
  const auto count = c({s("recommendations.lst"), s("num_data")});
  const auto selected = c({s("recommendations.lst"), s("selected_pos")});
  const auto has = c({s(">"), count, Node::Int(0)});
  const auto showing = [&](const char* name, Node value) { return c({s(name), s("set_showing"), std::move(value)}); };
  if (!live) for (const char* name : {"recommendations.lst", "song_title.lbl", "song_artist.lbl",
                                     "song_info.lbl", "description.lbl"})
    update->kids.push_back(showing(name, has));
  for (const char* name : {"portrait_rec_position.lbl",
                           "portrait_rec_hero.mesh", "portrait_rec_hero_border.mesh",
                           "portrait_rec_details.mesh", "portrait_rec_details_border.mesh"})
    update->kids.push_back(showing(name, has));
  if (!live) update->kids.push_back(showing("rec_icon", s("FALSE")));
  if (!live) update->kids.push_back(c({s("if"), has,
      c({s("InlineHelp.ihp"), s("set_action_token"), s("kAction_Confirm"), s("select")})}));
  update->kids.push_back(showing("portrait_rec_empty.lbl", c({s("!"), has})));
  update->kids.push_back(showing("portrait_rec_previous.lbl", c({s("&&"), has,
      c({s(">"), selected, Node::Int(0)})})));
  update->kids.push_back(showing("portrait_rec_next.lbl", c({s("&&"), has,
      c({s("<"), selected, c({s("-"), count, Node::Int(1)})})})));
  update->kids.push_back(c({s("portrait_rec_position.lbl"), s("set_token_fmt"), s("rbbz_rec_position"),
      c({s("+"), selected, Node::Int(1)}), count}));
  for (const char* name : {"song_title.lbl", "song_artist.lbl", "song_info.lbl", "description.lbl"}) {
    const auto measure = c({s(name), s("set_height_from_text")});
    update->kids.push_back(live
        ? c({s("if"), Node::Property({s("rbbz_mobile_recommendations_portrait")}), measure}) : measure);
  }
  if (!live) update->kids.push_back(c({s("unless"), has,
      c({s("InlineHelp.ihp"), s("clear_action_token"), s("kAction_Confirm")}),
      c({s("InlineHelp.ihp"), s("clear_action_token"), s("kAction_Option")}),
      c({s("InlineHelp.ihp"), s("clear_action_token"), s("kAction_ShellOption")})}));
  const auto state = c({s("leaderboard_mode.ep"), s("get"), s("display_state")});
  const auto board_showing = c({s("&&"), has,
      c({s("!="), state, s("hidden")}), c({s("!="), state, s("loading")})});
  for (auto* callback : {update, board, board_updated, board_failed})
    callback->kids.push_back(showing("portrait_rec_board_state.grp", board_showing));
  *roots = std::move(staged);
  return true;
}

bool AddPortraitPowerupsLayout(std::vector<Node>* roots, float aspect, std::string* why,
                              bool mobile) {
  if (!roots) return false;
  auto staged = *roots;
  auto* enter = PanelMethod(&staged, "powerup_select_panel", "enter");
  auto* buttons = PanelMethod(&staged, "powerup_select_panel", "BUTTON_DOWN_MSG");
  auto* select = PanelMethod(&staged, "powerup_select_panel", "SELECT_MSG");
  auto* exit = PanelMethod(&staged, "powerup_select_panel", "exit");
  if (!enter || !buttons || !select || !exit) {
    if (why) *why = "portrait powerup panel lifecycle changed";
    return false;
  }
  const auto s = [](std::string_view v) { return Node::Symbol(v); };
  const auto c = [](std::vector<Node> v) { return Node::Command(std::move(v)); };
  const auto f = [](float v) {
    Node node; node.tag = ui::dtb::kFloat; node.scalar = std::bit_cast<uint32_t>(v); return node;
  };
  // Reuse the exact launch statements, including song-preview shutdown and
  // the native purchase flow. Do not turn a page-arrow press into Confirm.
  std::vector<Node*> launch;
  const auto find_launch = [&](const auto& self, Node& node) -> void {
    if (node.tag == ui::dtb::kArray && !node.kids.empty() && node.kids[0].text == "play_song")
      launch.push_back(&node);
    for (auto& child : node.kids) self(self, child);
  };
  find_launch(find_launch, *select);
  if (launch.size() != 1 || buttons->kids.size() < 2 ||
      buttons->kids[1].tag != ui::dtb::kCommand || buttons->kids[1].kids.empty() ||
      buttons->kids[1].kids[0].text != "switch") {
    if (why) *why = "portrait powerup launch handler changed";
    return false;
  }
  const auto portrait = mobile
      ? Node::Property({s("rbbz_mobile_powerups_portrait")}) : Node::Int(1);
  auto start = *launch.front(); start.kids[0] = s("kAction_Start");
  if (mobile) {
    std::vector<Node> actions{s("do")};
    actions.insert(actions.end(), start.kids.begin() + 1, start.kids.end());
    start.kids.resize(1);
    start.kids.push_back(c({s("if"), portrait, c(std::move(actions))}));
  }
  buttons->kids[1].kids.push_back(std::move(start));
  const auto layout = ui::PortraitPowerups(aspect);
  if (!mobile) {
    for (const char* name : {"active_powerups.lst", "passive_powerups_a.lst", "passive_powerups_b.lst"}) {
      // Apply before set_provider/refresh and set_selected_simulate_scroll run.
      enter->kids.insert(enter->kids.begin() + 1, c({s(name), s("set"), s("max_display"), Node::Int(2)}));
      enter->kids.insert(enter->kids.begin() + 1, c({s(name), s("set"), s("display_num"), Node::Int(layout.choices)}));
    }
    // Two columns keep all five instrument meters below the title and artist.
    const float meter_scale = layout.width / 480;
    enter->kids.push_back(c({s("difficulty"), s("set_local_scale"),
                             f(meter_scale), f(meter_scale), f(meter_scale)}));
    enter->kids.push_back(c({s("difficulty"), s("set_local_pos"),
        f(-layout.width / 2 + 64 * layout.width / 249), f(0), f(118)}));
    int instrument = 0;
    for (const char* name : {"diff_bass", "diff_drum", "diff_guitar", "diff_keys", "diff_vocals"}) {
      const int column = instrument / 3, row = instrument % 3;
      enter->kids.push_back(c({c({s("difficulty"), s("find"), s(name)}), s("set_local_pos"),
          f(55 + column * 170.f), f(0), f((1 - row) * 20.f)}));
      ++instrument;
    }
  }
  enter->kids.push_back(c({s("selection_artist.lbl"), s("set_display_text_string"),
      c({c({Node::Var("this"), s("get_song")}), s("artist")})}));
  const auto shared_title = c({s("background_panel"), s("find"), s("PowerupSelection.lbl")});
  if (!mobile) enter->kids.push_back(c({shared_title, s("set_showing"), s("FALSE")}));
  exit->kids.push_back(c({shared_title, s("set_showing"), s("TRUE")}));
  const auto info = Node::Property({s("rbbz_powerup_info")});
  const auto call = [&](const char* method) { return c({Node::Var("this"), s(method)}); };
  const auto showing = [&](const char* name, Node value) {
    return c({s(name), s("set_showing"), std::move(value)});
  };
  const auto choices = c({s("||"), c({s("||"), c({s("active_powerups.lst"), s("showing")}),
      c({s("passive_powerups_a.lst"), s("showing")})}), c({s("passive_powerups_b.lst"), s("showing")})});
  const auto content = c({s("!"), info});
  const auto compact = c({s("&&"), portrait, content});
  const auto controls = c({s("&&"), compact, choices});
  std::vector<Node> update{s("do")};
  for (const char* name : {"Selected_Song.grp", "Lists.grp", "cred_column.grp"})
    update.push_back(showing(name, content));
  if (mobile) {
    for (const char* name : {"description.grp", "title_deployed.lbl", "title_seeded.lbl",
                             "title_automatic.lbl", "title_playsong.lbl"})
      update.push_back(showing(name, content));
  }
  update.push_back(showing("portrait_powerup_captions.grp", compact));
  update.push_back(showing("help.ihp", mobile ? c({s("&&"), c({s("!"), portrait}), content}) : content));
  if (mobile) {
    update.push_back(showing("portrait_powerup_help.ihp", compact));
    update.push_back(c({shared_title, s("set_showing"), c({s("!"), portrait})}));
  }
  update.push_back(showing("portrait_currency_surface.grp", c({s("&&"), compact, c({s("||"),
      c({s("your_monies_text.lbl"), s("showing")}), c({s("your_cred.lbl"), s("showing")})})})));
  for (const char* name : {"portrait_powerup_controls.grp", "portrait_powerup_choices_surface.grp"})
    update.push_back(showing(name, controls));
  update.push_back(showing("portrait_powerup_info.grp", info));
  const auto refresh = call("rbbz_update_powerup_info");
  enter->kids.push_back(c({s("set"), info, Node::Int(0)}));
  enter->kids.push_back(refresh);
  const auto close = call("rbbz_close_powerup_info");
  const auto gate = [&](Node* method, Node when_open) {
    std::vector<Node> original{s("do")};
    original.insert(original.end(), method->kids.begin() + 1, method->kids.end());
    method->kids.erase(method->kids.begin() + 1, method->kids.end());
    method->kids.push_back(c({s("if_else"), info, std::move(when_open), c(std::move(original))}));
  };
  buttons->kids[1].kids.push_back(Node::Array({s("kAction_Option"),
      c({s("if"), c({s("&&"), portrait, choices}), call("rbbz_open_powerup_info")})}));
  gate(buttons, c({s("switch"), Node::Var("action"),
      Node::Array({s("kAction_Cancel"), close}), Node::Array({s("kAction_Confirm"), close}),
      Node::Array({s("kAction_Option"), close}), Node::Array({s("default"), Node::Int(0)})}));
  gate(select, Node::Int(0));
  if (auto* scroll = PanelMethod(&staged, "powerup_select_panel", "SCROLL_MSG"))
    gate(scroll, Node::Int(0));
  // Append members after editing existing methods: appending may relocate them.
  for (auto& root : staged) {
    if (root.tag != ui::dtb::kCommand || root.kids.size() < 3 || root.kids[2].text != "powerup_select_panel") continue;
    root.kids.push_back(Node::Array({s("rbbz_powerup_info"), Node::Int(0)}));
    root.kids.push_back(Node::Array({s("rbbz_update_powerup_info"), c(std::move(update))}));
    root.kids.push_back(Node::Array({s("rbbz_open_powerup_info"),
        c({Node::Var("this"), s("update_powerup_desc"), c({Node::Var("this"), s("focus_name")})}),
        c({s("set"), info, Node::Int(1)}), refresh}));
    std::vector<Node> dismiss{s("rbbz_close_powerup_info"), c({s("set"), info, Node::Int(0)})};
    if (mobile) dismiss.push_back(c({s("unless"), portrait, call("rbbz_restore_powerup_description")}));
    dismiss.push_back(refresh);
    root.kids.push_back(Node::Array(std::move(dismiss)));
    root.kids.push_back(Node::Array({s("poll"), refresh}));
  }
  *roots = std::move(staged);
  return true;
}

static std::pair<Node, Node> PortraitAutosavePositions(Node center_z, Node radius, Node gap) {
  const auto s = [](const char* value) { return Node::Symbol(value); };
  const auto c = [](std::vector<Node> kids) { return Node::Command(std::move(kids)); };
  // The top-aligned label anchors its first line. Center the measured text,
  // gap and diameter together, then place the spinner above the label.
  const auto height = c({s("autosave.lbl"), s("get"), s("height")});
  const auto icon_space = c({s("+"), c({s("+"), radius, radius}), gap});
  const auto text_z = c({s("+"), std::move(center_z),
                        c({s("/"), c({s("-"), height, icon_space}), Node::Int(2)})});
  return {text_z, c({s("+"), text_z, c({s("+"), std::move(radius), std::move(gap)})})};
}

bool AddPortraitAutosaveLayout(std::vector<Node>* roots, std::string* why, float aspect) {
  auto* enter = PanelMethod(roots, "autosave_warning_panel", "enter");
  if (!enter) {
    if (why) *why = "portrait autosave entry changed";
    return false;
  }
  const auto sym = [](const char* value) { return Node::Symbol(value); };
  const auto cmd = [](std::vector<Node> kids) { return Node::Command(std::move(kids)); };
  Node icon_scale;
  icon_scale.tag = ui::dtb::kFloat;
  icon_scale.scalar = std::bit_cast<uint32_t>(ui::kPortraitAutosaveSpinnerScale);
  // Entry scripts can reset serialized label properties. Apply the portrait
  // wrapping width after native entry and before measuring localized text.
  Node text_width;
  text_width.tag = ui::dtb::kFloat;
  text_width.scalar = std::bit_cast<uint32_t>(ui::PortraitSplash(aspect).width * .84f);
  enter->kids.push_back(cmd({sym("autosave.lbl"), sym("set"), sym("width"), text_width}));
  enter->kids.push_back(cmd({sym("autosave.lbl"), sym("set_height_from_text")}));
  const auto [text_z, icon_z] = PortraitAutosavePositions(
      Node::Int(0), Node::Int(ui::kPortraitAutosaveSpinnerRadius), Node::Int(ui::kPortraitAutosaveGap));
  enter->kids.push_back(cmd({sym("autosave.lbl"), sym("set_local_pos"),
      Node::Int(0), Node::Int(0), text_z}));
  for (const char* name : {"wedges.grp", "spinner.trans"}) {
    enter->kids.push_back(cmd({sym(name), sym("set_local_scale"),
        icon_scale, icon_scale, icon_scale}));
    enter->kids.push_back(cmd({sym(name), sym("set_local_pos"),
        Node::Int(0), Node::Int(0), icon_z}));
  }
  return true;
}

bool AddPortraitSplashLayout(std::vector<Node>* roots, float aspect, std::string* why) {
  if (!roots) return false;
  auto staged = *roots;
  auto* enter = PanelMethod(&staged, "splash_panel", "enter");
  if (!enter || !PanelMethod(&staged, "splash_panel", "BUTTON_DOWN_MSG") ||
      PanelMethod(&staged, "splash_panel", "rbbz_portrait_layout")) {
    if (why) *why = "portrait splash lifecycle changed";
    return false;
  }
  const auto layout = ui::PortraitSplash(aspect);
  const auto sym = [](std::string_view s) { return Node::Symbol(s); };
  const auto cmd = [](std::vector<Node> kids) { return Node::Command(std::move(kids)); };
  const auto number = [](float value) {
    Node n; n.tag = ui::dtb::kFloat; n.scalar = std::bit_cast<uint32_t>(value); return n;
  };
  const auto place = [&](std::string_view name, float scale, float x, float y, float z) {
    return cmd({sym("do"),
        cmd({sym(name), sym("set_local_scale"), number(scale), number(scale), number(scale)}),
        cmd({sym(name), sym("set_local_pos"), number(x), number(y), number(z)})});
  };
  const auto call = cmd({Node::Var("this"), sym("rbbz_portrait_layout")});
  enter->kids.push_back(cmd({Node::Var("this"), sym("set"), sym("rbbz_portrait_main"),
                              Node::Int(uint32_t(-1))}));
  enter->kids.push_back(call);
  if (auto* poll = PanelMethod(&staged, "splash_panel", "poll")) poll->kids.push_back(call);
  else for (auto& root : staged)
    if (root.tag == ui::dtb::kCommand && root.kids.size() >= 3 && root.kids[2].text == "splash_panel")
      root.kids.push_back(Node::Array({sym("poll"), call}));
  const Node state = cmd({cmd({Node::Var("this"), sym("loaded_dir")}), sym("get"), sym("state")});
  Node apply = cmd({sym("unless"),
      cmd({sym("=="), Node::Property({sym("rbbz_portrait_main")}), state}),
      cmd({sym("do"),
          cmd({Node::Var("this"), sym("set"), sym("rbbz_portrait_main"), state}),
          place("anim_logo.grp", layout.logo_scale, layout.logo_x, 0, layout.logo_z),
          place("start_panel.grp", layout.start_scale, 0, 8, layout.start_z),
          place("list.grp", 1, 0, -15.76387f, 0),
          place("start.lst", layout.menu_list_scale, 0, 0, layout.list_z),
          // The city's transform parent is the scene, not its draw group.
          place("splash_city.mesh", layout.city_scale, 0, 82.35371f, layout.city_z),
          cmd({sym("continue.ihp"), sym("set_showing"), sym("FALSE")}),
          cmd({sym("back.ihp"), sym("set_showing"), sym("FALSE")}),
          cmd({sym("start_inner_neon.mesh"), sym("set_showing"), sym("FALSE")}),
          cmd({sym("start_outer_neon.mesh"), sym("set_showing"), sym("FALSE")})})});
  for (auto& root : staged)
    if (root.tag == ui::dtb::kCommand && root.kids.size() >= 3 && root.kids[2].text == "splash_panel") {
      root.kids.push_back(Node::Array({sym("rbbz_portrait_main"), Node::Int(uint32_t(-1))}));
      root.kids.push_back(Node::Array({sym("rbbz_portrait_layout"), std::move(apply)}));
    }
  *roots = std::move(staged);
  return true;
}

bool AddMobileSplashLayout(std::vector<Node>* roots, std::string* error) {
  auto* enter = PanelMethod(roots, "splash_panel", "enter");
  if (!enter || !PanelMethod(roots, "splash_panel", "BUTTON_DOWN_MSG")) {
    if (error) *error = "mobile splash lifecycle changed";
    return false;
  }
  const auto s = [](std::string_view value) { return Node::Symbol(value); };
  const auto c = [](std::vector<Node> kids) { return Node::Command(std::move(kids)); };
  const auto f = [](float value) {
    Node node;
    node.tag = ui::dtb::kFloat;
    node.scalar = std::bit_cast<uint32_t>(value);
    return node;
  };
  const auto read_layout = [&](std::string_view field) {
    return c({s("read_file"), Node::String("rbbz-mobile-layout/splash/" + std::string(field))});
  };
  const auto property = [&](std::string_view name) { return Node::Property({s(name)}); };
  const auto set_property = [&](std::string_view name, Node value) {
    return c({Node::Var("this"), s("set"), s(name), std::move(value)});
  };
  const auto place = [&](std::string_view object, Node sx, Node sy, Node sz, Node x, Node y, Node z) {
    return c({s("do"),
        c({s(object), s("set_local_scale"), std::move(sx), std::move(sy), std::move(sz)}),
        c({s(object), s("set_local_pos"), std::move(x), std::move(y), std::move(z)})});
  };
  const auto uniform = [&](std::string_view object, std::string_view scale, Node x, Node y, Node z) {
    const auto scale_var = Node::Var("rbbz_splash_scale");
    return c({s("do"), Node::Array({scale_var, read_layout(scale)}),
        place(object, scale_var, scale_var, scale_var, std::move(x), std::move(y), std::move(z))});
  };
  const auto retail_pose = [&](std::string_view object, float sx, float sy, float sz,
                               float x, float y, float z) {
    return place(object, f(sx), f(sy), f(sz), f(x), f(y), f(z));
  };
  const auto showing = [&](std::string_view object, Node value) {
    return c({s(object), s("set_showing"), std::move(value)});
  };
  const auto list_style = [&](std::string_view style) {
    const auto row = Node::Var("rbbz_splash_selected");
    const auto selected = c({s("start.lst"), s("selected_pos")});
    return c({s("unless"), c({s("=="), c({s("start.lst"), s("get"), s("list_resource")}), s(style)}),
        c({s("do"), Node::Array({row, selected}),
            c({s("start.lst"), s("set"), s("list_resource"), s(style)}),
            // The style setter recreates its label and mesh elements. Refill
            // them from the same provider, as the Store list does on a style change.
            c({s("start.lst"), s("refresh")}),
            c({s("if"), c({s("&&"), c({s(">="), row, Node::Int(0)}), c({s("!="), selected, row})}),
                c({s("start.lst"), s("set_selected"), row})})})});
  };

  constexpr std::string_view kRevision = "rbbz_splash_layout_revision";
  constexpr std::string_view kMode = "rbbz_splash_portrait";
  constexpr std::string_view kNativeState = "rbbz_splash_native_state";
  const auto portrait = property(kMode);
  const auto next_revision = Node::Var("rbbz_next_splash_revision");
  const auto native_state = c({c({Node::Var("this"), s("loaded_dir")}), s("get"), s("state")});
  const auto update = c({Node::Var("this"), s("rbbz_mobile_layout")});
  std::vector<Node> portrait_layout{s("do")};
  std::vector<Node> landscape_layout{s("do")};
  std::vector<Node> snapshot{s("do")};
  std::vector<Node> bookmarks;
  for (const auto& [object, bookmark] : {
      std::pair{"continue.ihp", "rbbz_splash_continue"}, std::pair{"back.ihp", "rbbz_splash_back"},
      std::pair{"start_inner_neon.mesh", "rbbz_splash_inner"},
      std::pair{"start_outer_neon.mesh", "rbbz_splash_outer"}}) {
    bookmarks.push_back(Node::Array({s(bookmark), Node::Int(0)}));
    snapshot.push_back(set_property(bookmark, c({s(object), s("get"), s("showing")})));
    portrait_layout.push_back(showing(object, s("FALSE")));
    landscape_layout.push_back(showing(object, property(bookmark)));
  }
  portrait_layout.insert(portrait_layout.begin() + 1, c({s("unless"), portrait, c(std::move(snapshot))}));
  portrait_layout.push_back(list_style("list_mobile_splash_portrait"));
  portrait_layout.push_back(uniform("anim_logo.grp", "logo_scale", read_layout("center_x"), f(0),
                                    read_layout("logo_z")));
  portrait_layout.push_back(uniform("start_panel.grp", "start_scale", read_layout("center_x"), f(8),
                                    read_layout("start_z")));
  portrait_layout.push_back(uniform("list.grp", "list_fit", read_layout("center_x"), f(-15.76387f),
                                    read_layout("center_z")));
  portrait_layout.push_back(uniform("start.lst", "list_scale", f(0), f(0), read_layout("list_z")));
  portrait_layout.push_back(uniform("splash_city.mesh", "city_scale", f(0), f(82.353714f), read_layout("city_z")));
  portrait_layout.push_back(place("splash_skybox.mesh", read_layout("backdrop_scale"), f(1), f(1),
                                  read_layout("backdrop_x"), f(129.481384f), f(-39.720917f)));
  portrait_layout.push_back(c({s("portrait_shade.mesh"), s("set_local_scale"), read_layout("shade_scale"), f(1), f(1)}));
  portrait_layout.push_back(showing("portrait_shade.mesh", s("TRUE")));
  portrait_layout.push_back(set_property(kMode, Node::Int(1)));

  // These are the original local poses in the checksum-checked splash.milo.
  // The logo animation remains on the native child meshes in both layouts.
  landscape_layout.push_back(list_style("list_mobile_splash_landscape"));
  landscape_layout.push_back(retail_pose("anim_logo.grp", .85f, .85f, .85f, 0, 0, 46.2087975f));
  landscape_layout.push_back(retail_pose("start_panel.grp", .6946877f, 1, .6946878f, 0, 8.1422195f, -156.702454f));
  landscape_layout.push_back(retail_pose("list.grp", .9954351f, 1, .9954351f, 0, -15.7638702f, -126.911957f));
  landscape_layout.push_back(retail_pose("start.lst", .9210529f, 1, .9210529f, 0, 0, 38.0632401f));
  landscape_layout.push_back(retail_pose("splash_city.mesh", .5880915f, .5880915f, .5880915f,
                                        2.00185204f, 82.353714f, -196.817932f));
  landscape_layout.push_back(retail_pose("splash_skybox.mesh", 1, 1, 1, 7.18688965f, 129.481384f, -39.720917f));
  landscape_layout.push_back(showing("portrait_shade.mesh", s("FALSE")));
  landscape_layout.push_back(set_property(kMode, Node::Int(0)));

  enter->kids.push_back(set_property(kRevision, Node::Int(uint32_t(-1))));
  enter->kids.push_back(update);
  auto* poll = PanelMethod(roots, "splash_panel", "poll");
  if (poll) poll->kids.push_back(update);
  for (auto& root : *roots) {
    if (root.tag != ui::dtb::kCommand || root.kids.size() < 3 || root.kids[0].text != "new" ||
        root.kids[2].text != "splash_panel") continue;
    if (!poll) root.kids.push_back(Node::Array({s("poll"), update}));
    root.kids.push_back(Node::Array({s(kRevision), Node::Int(uint32_t(-1))}));
    root.kids.push_back(Node::Array({s(kMode), Node::Int(0)}));
    root.kids.push_back(Node::Array({s(kNativeState), Node::Int(0)}));
    root.kids.insert(root.kids.end(), bookmarks.begin(), bookmarks.end());
    root.kids.push_back(Node::Array({s("rbbz_mobile_layout"), c({s("do"),
        Node::Array({next_revision, read_layout("revision")}),
        c({s("unless"), c({s("&&"), c({s("=="), property(kRevision), next_revision}),
                                   c({s("=="), property(kNativeState), native_state})}),
            c({s("do"), set_property(kRevision, next_revision), set_property(kNativeState, native_state),
                c({s("if_else"), read_layout("portrait"), c(std::move(portrait_layout)),
                    c({s("if"), portrait, c(std::move(landscape_layout))})})})})})}));
    return true;
  }
  if (error) *error = "mobile splash definition changed";
  return false;
}

namespace {
struct MobileStartupLayout {
  static Node S(std::string_view name) { return Node::Symbol(name); }
  static Node C(std::vector<Node> nodes) { return Node::Command(std::move(nodes)); }
  static Node F(float value) {
    Node node;
    node.tag = ui::dtb::kFloat;
    node.scalar = std::bit_cast<uint32_t>(value);
    return node;
  }
  static Node Read(std::string_view field) {
    if (field == "revision" || field == "portrait")
      return C({S("read_file"), Node::String("rbbz-mobile-layout/" + std::string(field))});
    return C({S("read_file"), Node::String("rbbz-mobile-layout/startup/" + std::string(field))});
  }
  static Node Property(std::string_view name) { return Node::Property({S(name)}); }
  static Node Set(std::string_view name, Node value) {
    return C({Node::Var("this"), S("set"), S(name), std::move(value)});
  }
  void Save(Node native, Node* bookmark) {
    const auto name = "rbbz_mobile_startup_saved_" + std::to_string(bookmarks.size());
    bookmarks.push_back(Node::Array({S(name), Node::Int(0)}));
    capture.push_back(Set(name, std::move(native)));
    *bookmark = Property(name);
  }
  void Field(Node object, Node property, Node value, std::optional<Node> stock = {}) {
    if (!stock) {
      stock.emplace();
      Save(C({object, S("get"), property}), &*stock);
    }
    restore.push_back(C({object, S("set"), property, std::move(*stock)}));
    apply.push_back(C({std::move(object), S("set"), std::move(property), std::move(value)}));
  }
  void Vector(Node object, std::string_view setter, std::string_view getter,
              Node x, Node y, Node z, const std::optional<std::array<float, 3>>& stock = {}) {
    std::array<Node, 3> old;
    if (stock) {
      for (size_t i = 0; i < old.size(); ++i) old[i] = F((*stock)[i]);
    } else {
      const std::array scratch{Node::Var("rbbz_startup_x"), Node::Var("rbbz_startup_y"),
                               Node::Var("rbbz_startup_z")};
      capture.push_back(Node::Array({scratch[0], F(0)}));
      capture.push_back(Node::Array({scratch[1], F(0)}));
      capture.push_back(Node::Array({scratch[2], F(0)}));
      capture.push_back(C({object, S(getter), scratch[0], scratch[1], scratch[2]}));
      for (size_t i = 0; i < old.size(); ++i) Save(scratch[i], &old[i]);
    }
    restore.push_back(C({object, S(setter), old[0], old[1], old[2]}));
    apply.push_back(C({std::move(object), S(setter), std::move(x), std::move(y), std::move(z)}));
  }
  void Pos(std::string_view object, Node x, Node z, std::optional<std::array<float, 3>> stock = {}) {
    Vector(S(object), "set_local_pos", "get_local_pos", std::move(x), F(0), std::move(z), stock);
  }
  void Scale(std::string_view object, Node x, Node z, std::optional<std::array<float, 3>> stock = {}) {
    Vector(S(object), "set_local_scale", "get_local_scale", std::move(x), F(1), std::move(z), stock);
  }
  struct TextStyle {
    float width, size;
    std::optional<float> height;
    uint32_t alignment, fit;
  };
  void Text(std::string_view object, Node width, Node size, uint32_t alignment, float height,
            std::optional<TextStyle> stock = {}) {
    Field(S(object), S("width"), std::move(width), stock ? std::optional{F(stock->width)} : std::nullopt);
    Field(S(object), S("height"), F(height), stock && stock->height ? std::optional{F(*stock->height)} : std::nullopt);
    Field(S(object), S("alignment"), Node::Int(alignment), stock ? std::optional{Node::Int(stock->alignment)} : std::nullopt);
    Field(S(object), S("fit_type"), Node::Int(0), stock ? std::optional{Node::Int(stock->fit)} : std::nullopt);
    Field(S(object), Node::Array({S("styles"), Node::Int(0), S("text_size")}), std::move(size),
          stock ? std::optional{F(stock->size)} : std::nullopt);
  }
  std::vector<Node> bookmarks, capture{S("do")}, restore{S("do")}, apply{S("do")}, refresh{S("do")};
};
}  // namespace

bool AddMobileStorePanelLayout(std::vector<Node>* roots, std::string_view panel, std::string_view kind,
                               const ui::input_font::MobileSceneGroups& groups, float aspect,
                               std::string* error) {
  using Layout = MobileStartupLayout;
  const auto s = Layout::S;
  const auto c = Layout::C;
  const auto f = Layout::F;
  const auto prop = Layout::Property;
  const auto set = Layout::Set;
  auto owner = std::find_if(roots->begin(), roots->end(), [&](const auto& root) {
    return root.tag == ui::dtb::kCommand && root.kids.size() >= 3 && root.kids[0].text == "new" &&
        root.kids[2].text == panel;
  });
  if (owner == roots->end()) {
    if (error) *error = "mobile store panel missing: " + std::string(panel);
    return false;
  }
  const auto extend = [&](std::string_view method, std::vector<Node> nodes, bool before = false) {
    if (auto* body = PanelMethod(roots, panel, method)) {
      const auto where = before ? std::next(body->kids.begin()) : body->kids.end();
      body->kids.insert(where, nodes.begin(), nodes.end());
    } else {
      nodes.insert(nodes.begin(), s(method));
      owner->kids.push_back(Node::Array(std::move(nodes)));
    }
  };
  const auto write = [&](std::string_view value) {
    return c({s("write_file"), Node::String("rbbz-mobile-layout/lists/" + std::string(value)), Node::Int(0)});
  };
  const auto show = [&](std::string_view name, bool visible) {
    return c({s(name), s("set_showing"), s(visible ? "TRUE" : "FALSE")});
  };
  const auto position = [&](std::string_view name, float x, float z) {
    return c({s(name), s("set_local_pos"), f(x), f(0), f(z)});
  };
  const auto call = [&](std::string_view method) { return c({Node::Var("this"), s(method)}); };
  const auto layout = ui::PortraitSongs(aspect);
  const auto offer = ui::PortraitStoreOffer(aspect);
  constexpr std::string_view kMode = "rbbz_mobile_store_portrait", kRevision = "rbbz_mobile_store_revision";
  constexpr std::string_view kReady = "rbbz_mobile_store_list_ready";
  constexpr std::string_view kUpdate = "rbbz_mobile_store_update";
  Layout state;
  const auto pose = [&](std::string_view object, float x, float z, float scale = 1) {
    state.Pos(object, f(x), f(z));
    if (scale != 1) state.Vector(s(object), "set_local_scale", "get_local_scale", f(scale), f(scale), f(scale));
  };
  const auto label = [&](std::string_view name, float x, float z, float width, float size,
                         uint32_t alignment = 0x21, float height = 40) {
    pose(name, x, z);
    state.Text(name, f(width), f(size), alignment, height);
  };
  const auto list = [&](const char* name, int rows, const char* retail, const char* compact,
                        float z, float scale) {
    const std::string retained = "rbbz_retained_store_" + std::string(name);
    extend("finish_load", {c({s("new"), s("UIList"), s(retained)}),
        c({s(retained), s("copy"), s(name), Node::Int(0)}), show(retained, false),
        set(kMode, Node::Int(0)), set(kReady, Node::Int(0)), set(kRevision, Node::Int(uint32_t(-1)))});
    state.Field(s(name), s("display_num"), Node::Int(rows));
    state.Field(s(name), s("max_display"), Node::Int(rows - 1));
    pose(name, 0, z, scale);
    state.apply.push_back(c({s(name), s("set"), s("list_resource"), s(compact)}));
    state.restore.push_back(c({s(name), s("set"), s("list_resource"), s(retail)}));
    state.apply.push_back(c({s(name), s("refresh")}));
    state.restore.push_back(c({s(name), s("refresh")}));
  };
  if (kind == "menu" || kind == "browser" || kind == "info") {
    const bool menu = kind == "menu", info = kind == "info";
    const float top = ui::kPortraitLibraryContentTop;
    const float bottom = menu ? ui::kPortraitLibraryFooterTop + ui::kPortraitLibraryGap : layout.list_bottom;
    if (menu) {
      list("filter.lst", layout.Rows(top, bottom, ui::kPortraitMenuRowStep), "list_store_frontmenu",
           "portrait_store_menu", layout.FirstRowZ(top), layout.list_scale);
      label("store_unavailable.lbl", -layout.width * .43f, 30, layout.width * .86f, 17);
    } else if (info) {
      list("buttons.lst", 2, "list_store_songpage", "portrait_store_info", -45, layout.list_scale);
      pose("rating.grp", 0, 0);
      const auto selected = c({s("buttons.lst"), s("selected_sym")});
      constexpr std::string_view kOfferActions = "rbbz_mobile_store_offer_actions";
      owner->kids.push_back(Node::Array({s(kOfferActions),
          c({s("if_else"), selected,
              c({s("store_info.ihp"), s("set_action_token"), s("kAction_Confirm"), selected}),
              c({s("store_info.ihp"), s("clear_action_token"), s("kAction_Confirm")})})}));
      const auto update_action = c({s("if"), prop(kMode), call(kOfferActions)});
      extend("SCROLL_MSG", {update_action});
      extend("refresh_buttons", {update_action});
      state.refresh.push_back(call(kOfferActions));
      state.restore.push_back(c({s("store_info.ihp"), s("set_action_token"), s("kAction_Confirm"), s("select")}));
      for (const auto& text : ui::PortraitStoreOfferLabels(offer))
        label(text.name, offer.Left(), text.top, offer.TextWidth(), text.size, 0x21, text.height);
      std::vector<Node> reflow{s("do")};
      for (const auto& text : ui::PortraitStoreOfferLabels(offer)) {
        reflow.push_back(position(text.name, offer.Left(), text.top));
        for (const auto& [field, value] : {std::pair{"width", offer.TextWidth()}, {"height", text.height}})
          reflow.push_back(c({s(text.name), s("set"), s(field), f(value)}));
      }
      extend("refresh_panel", {c({s("if"), prop(kMode), c(std::move(reflow))})});
    } else {
      list("song.lst", layout.Rows(top, bottom, ui::kPortraitMenuRowStep), "list_held_button",
           "portrait_store_browser", layout.FirstRowZ(top), layout.list_scale);
      const auto header = c({s("store_browser_screen"), s("get"), s("header_index")});
      const auto snap = c({s("background_panel"), s("jump_to_header"), header});
      if (auto* enter = PanelMethod(roots, "store_browser_screen", "enter")) enter->kids.push_back(snap);
      state.restore.push_back(snap);
    }
    state.apply.push_back(c({s("portrait_tab_store.lbl"), s("set_token_fmt"), s("store")}));
  } else if (kind == "chrome") {
    const float z = ui::kPortraitLibraryContentTop - ui::kPortraitLibraryButtonHeight / 2;
    label("crumb.lbl", -layout.width / 2 + 6, z, layout.width - 12, 12);
    pose("wait.grp", layout.width / 2 - 10, z, .4f);
  } else if (kind == "details") {
    const float left = -layout.width / 2 + 54;
    label("artist.lbl", left, layout.card_z + 19, layout.width - 64, 10);
    label("album.lbl", left, layout.card_z + 7, layout.width - 64, 10);
    label("genre.lbl", left, layout.card_z - 5, layout.width - 64, 10);
    label("year.lbl", left, layout.card_z - 17, std::max(20.f, layout.width - 120), 10);
    pose("difficulty", layout.width / 2 - 30, layout.card_z - 20, .28f);
    state.Field(s("artist.lbl"), s("showing"), s("TRUE"));
    const auto adjust = [&](bool expanded) {
      const float x = expanded ? offer.Left() : left;
      const float z = expanded ? offer.ExtrasTop() : layout.card_z + 7;
      const float scale = expanded ? offer.art_size / 40 : 1;
      return c({s("do"), show("artist.lbl", !expanded),
          show("portrait_store_card.mesh", !expanded), show("portrait_store_card_border.mesh", !expanded),
          show("portrait_store_cover.mesh", expanded), show("portrait_store_cover_border.mesh", expanded),
          c({s("portrait_store_album.mesh"), s("set_local_scale"), f(scale), f(scale), f(scale)}),
          position("portrait_store_album.mesh", expanded ? 0.f : -layout.width / 2 + 27,
                   expanded ? offer.ArtZ() : layout.card_z),
          position("album.lbl", x, z), position("genre.lbl", x, z - (expanded ? 10 : 12)),
          position("year.lbl", x, z - (expanded ? 23 : 24)),
          position("difficulty", layout.width / 2 - 30, expanded ? z - 24 : layout.card_z - 20)});
    };
    constexpr std::string_view kExpanded = "rbbz_mobile_store_expanded";
    const auto expanded = Node::Var("rbbz_mobile_store_next_expanded");
    owner->kids.push_back(Node::Array({s(kExpanded), Node::Int(uint32_t(-1))}));
    owner->kids.push_back(Node::Array({s("rbbz_mobile_store_details"), c({s("do"),
        Node::Array({expanded, c({s("=="), c({s("ui"), s("current_screen")}), s("store_info_screen")})}),
        c({s("unless"), c({s("=="), prop(kExpanded), expanded}), Layout::Set(kExpanded, expanded),
            c({s("if_else"), expanded, adjust(true), adjust(false)})})})}));
    extend("refresh", {c({s("if"), prop(kMode), Layout::Set(kExpanded, Node::Int(uint32_t(-1))),
                          call("rbbz_mobile_store_details")})});
    extend("poll", {c({s("if"), prop(kMode), call("rbbz_mobile_store_details")})});
    state.apply.push_back(Layout::Set(kExpanded, Node::Int(uint32_t(-1))));
    state.refresh.push_back(call("rbbz_mobile_store_details"));
  } else if (kind == "queue") {
    const auto queue = ui::download_queue::Geometry(true, aspect);
    const float title_width = queue.HeaderTitleWidth();
    list("buttons.lst", ui::download_queue::kVisibleRows, "download_queue_list", "compact_download_queue_list",
         queue.top - queue.row_height / 2, 1);
    label("song.lbl", 0, queue.TitleZ(), title_width, std::min(23.f, title_width / 6.8f), 0x22);
    label("download_queue_history_title.lbl", 0, queue.TitleZ(), queue.width,
          std::min(23.f, queue.width / 8.f), 0x22);
    label("drm.lbl", 0, 25, queue.width - 14, 17, 0x22, 95);
    const auto refill = c({s("if"), prop("queue_open"), call("layout"), call("reload")});
    state.refresh.push_back(refill);
    state.restore.push_back(refill);
  } else if (kind == "dialog") {
    const auto dialog = ui::PortraitStoreDialog(aspect);
    pose("all.grp", 0, 0);
    label("error.lbl", 0, dialog.text_top, dialog.TextWidth(), 16, 0x12, dialog.text_height);
    label("continue.lbl", dialog.ActionX(), dialog.action_z, dialog.ActionWidth() - 8, 14, 0x22, 44);
    for (auto& member : owner->kids)
      if (member.tag == ui::dtb::kArray && member.kids.size() == 2 && member.kids[0].text == "file")
        member.kids[1] = Node::String("../error/mobile_store_dialog.milo");
    constexpr std::string_view kCaption = "rbbz_mobile_store_caption";
    constexpr std::string_view kCaptionId = "rbbz_mobile_store_caption_id";
    std::vector<Node> captions{s("switch"), prop(kCaptionId)};
    const auto replace = [&](const auto& self, Node& node) -> void {
      if (auto compact = PortraitStoreDialogAction(node)) {
        const auto id = Node::Int(uint32_t(captions.size() - 1));
        const auto retail = c({s("do"), node, show("continue.lbl", true), show("portrait_dialog_close.lbl", false)});
        captions.push_back(Node::Array({id, c({s("if_else"), prop(kMode), std::move(*compact), retail})}));
        node = c({s("do"), set(kCaptionId, id), call(kCaption)});
        return;
      }
      for (auto& child : node.kids) self(self, child);
    };
    for (auto& member : owner->kids) replace(replace, member);
    owner->kids.push_back(Node::Array({s(kCaptionId), Node::Int(0)}));
    owner->kids.push_back(Node::Array({s(kCaption), c(std::move(captions))}));
    state.refresh.push_back(call(kCaption));
    state.restore.push_back(set(kMode, Node::Int(0)));
    state.restore.push_back(call(kCaption));
  }

  for (const auto& name : groups.portrait) {
    state.apply.push_back(show(name, true));
    state.restore.push_back(show(name, false));
  }
  for (const auto& name : groups.landscape) {
    state.apply.push_back(show(name, false));
    state.restore.push_back(show(name, true));
  }
  extend("enter", {set(kRevision, Node::Int(uint32_t(-1)))});
  extend("poll", {call(kUpdate)});
  owner->kids.push_back(Node::Array({s(kMode), Node::Int(0)}));
  owner->kids.push_back(Node::Array({s(kRevision), Node::Int(uint32_t(-1))}));
  owner->kids.push_back(Node::Array({s(kReady), Node::Int(0)}));
  owner->kids.insert(owner->kids.end(), state.bookmarks.begin(), state.bookmarks.end());
  const auto version = Node::Var("rbbz_mobile_store_next_revision");
  const auto portrait = Layout::Read("portrait");
  const bool needs_ready = kind == "menu" || kind == "browser" || kind == "info";
  const auto geometry_ready = needs_ready ? c({s("||"), prop(kReady),
      c({s("read_file"), Node::String("rbbz-mobile-layout/lists/ready")})}) :
      kind == "queue" ? prop("queue_open") : s("TRUE");
  const auto refresh = state.refresh.size() > 1 ? c(std::move(state.refresh)) : Node::Int(0);
  owner->kids.push_back(Node::Array({s(kUpdate), c({s("if"), c({s("&&"), geometry_ready, call("loaded_dir")}), c({s("do"),
      Node::Array({version, Layout::Read("revision")}),
      c({s("unless"), c({s("=="), prop(kRevision), version}), c({s("do"),
          set(kReady, Node::Int(1)), set(kRevision, version), c({s("if_else"), portrait,
              c({s("do"), c({s("unless"), prop(kMode), c({s("do"), write("capture"),
                  c(std::move(state.capture)), c(std::move(state.apply)), set(kMode, Node::Int(1)),
                  write("restore")})}), refresh}),
              c({s("if"), prop(kMode), c({s("do"), write("capture"), c(std::move(state.restore)),
                  set(kMode, Node::Int(0)), write("restore")})})})})})})})}));
  return true;
}

bool AddMobileStoreBanner(std::vector<Node>* roots, std::string* error) {
  using Layout = MobileStartupLayout;
  const auto s = Layout::S;
  const auto c = Layout::C;
  constexpr std::string_view panel = "store_banner_panel", visibility = "rbbz_store_banner_requested";
  auto* change = PanelMethod(roots, panel, "set_album_visibility");
  if (!change || change->kids.size() != 3) {
    if (error) *error = "mobile store banner lifecycle changed";
    return false;
  }
  const auto adjust = c({s("album_art.grp"), s("set_showing"),
      c({s("&&"), Layout::Property(visibility), c({s("!"), Layout::Read("portrait")})})});
  change->kids[2] = c({s("do"), Layout::Set(visibility, Node::Var("bVisible")), adjust});
  const auto next = Node::Var("rbbz_store_banner_next_revision");
  constexpr std::string_view revision = "rbbz_store_banner_revision";
  for (auto& root : *roots) {
    if (root.tag != ui::dtb::kCommand || root.kids.size() < 3 || root.kids[0].text != "new" ||
        root.kids[2].text != panel) continue;
    root.kids.push_back(Node::Array({s(visibility), s("TRUE")}));
    root.kids.push_back(Node::Array({s(revision), Node::Int(uint32_t(-1))}));
    root.kids.push_back(Node::Array({s("poll"), c({s("do"), Node::Array({next, Layout::Read("revision")}),
        c({s("unless"), c({s("=="), next, Layout::Property(revision)}),
            c({s("do"), Layout::Set(revision, next), adjust})})})}));
    return true;
  }
  return false;
}

bool AddMobileStartupLayout(std::vector<Node>* roots, std::string_view panel, std::string* error) {
  using Layout = MobileStartupLayout;
  const auto s = Layout::S;
  const auto f = Layout::F;
  const auto c = Layout::C;
  const auto read = Layout::Read;
  const bool song = panel == "loading_panel";
  const std::string_view owner = song ? "loading_screen" : panel;
  auto* enter = PanelMethod(roots, owner, "enter");
  auto* screen_poll = song ? PanelMethod(roots, owner, "poll") : nullptr;
  auto* poll = PanelMethod(roots, panel, "poll");
  auto* exit = PanelMethod(roots, panel, "exit");
  if (!enter || PanelMethod(roots, panel, "rbbz_mobile_startup_update")) {
    if (error) *error = "mobile startup panel lifecycle changed: " + std::string(panel);
    return false;
  }
  Layout layout;
  if (panel == "results_shared_panel") {
    const auto results = ui::PortraitResults(ui::screen::CurrentMenuConfiguration().portrait_aspect);
    layout.Text("song_title.lbl", f(results.width - 16), f(results.title_text_size), 0x22, 0);
  } else if (panel == "autosave_warning_panel") {
    layout.Text("autosave.lbl", read("warning_width"), read("warning_text"), 0x12, 180);
    layout.apply.push_back(c({s("autosave.lbl"), s("set_height_from_text")}));
    const auto [text_z, icon_z] = PortraitAutosavePositions(
        read("center_z"), read("warning_spinner_radius"), read("warning_gap"));
    layout.Pos("autosave.lbl", read("center_x"), text_z);
    for (const auto* object : {"wedges.grp", "spinner.trans"}) {
      layout.Scale(object, read("warning_spinner"), read("warning_spinner"));
      layout.Pos(object, read("center_x"), icon_z);
    }
  } else if (panel == "server_connect_panel") {
    layout.Scale("status.lbl", f(1), f(1));
    layout.Text("status.lbl", read("connection_width"), read("connection_text"), 0x42, 180);
    layout.Pos("status.lbl", read("center_x"), read("connection_status_z"));
    layout.Scale("progress_bar.grp", read("connection_bar_scale"), read("connection_bar_scale"));
    layout.Pos("progress_bar.grp", read("center_x"), read("connection_status_z"));
    layout.Scale("content_percent.lbl", f(.467f), f(.467f));
    layout.Pos("content_percent.lbl", read("center_x"), read("connection_percent_z"));
    layout.refresh.push_back(c({s("status.lbl"), s("set_height_from_text")}));
    const auto bar_z = c({s("+"), c({s("+"), read("connection_status_z"),
        c({s("status.lbl"), s("get"), s("height")})}), read("connection_bar_offset")});
    layout.refresh.push_back(c({s("progress_bar.grp"), s("set_local_pos"), read("center_x"), f(0), bar_z}));
    for (const auto* hint : {"continue.ihp", "back.ihp", "skip.ihp"}) {
      layout.Scale(hint, read("connection_button_width_scale"), read("connection_button_scale"));
      layout.Pos(hint, read("center_x"), read("connection_footer_z"));
    }
    const auto showing = [&](const char* target) { return c({s(target), s("get"), s("showing")}); };
    const auto footer_x = [&](const char* other, Node offset) {
      return c({s("+"), read("center_x"), c({s("if_else"), showing(other), std::move(offset), f(0)})});
    };
    const auto right_hint = c({s("||"), showing("back.ihp"), showing("skip.ihp")});
    const auto left = c({s("-"), read("center_x"),
                        c({s("if_else"), right_hint, read("connection_button_x"), f(0)})});
    layout.refresh.push_back(c({s("continue.ihp"), s("set_local_pos"), left, f(0), read("connection_footer_z")}));
    layout.refresh.push_back(c({s("back.ihp"), s("set_local_pos"), footer_x("continue.ihp", read("connection_button_x")),
                                f(0), read("connection_footer_z")}));
    layout.refresh.push_back(c({s("skip.ihp"), s("set_local_pos"), footer_x("continue.ihp", read("connection_button_x")),
                                f(0), read("connection_footer_z")}));
  } else if (panel == "loading_panel") {
    // Restore the installed loading.milo's authored offsets and label styles.
    // Power-up Flow chooses the native tip height at runtime.
    const auto position = [](float x, float z) { return std::array{x, 0.f, z}; };
    layout.Text("tip.lbl", read("song_tip_width"), read("song_tip_text"), 0x22, 188,
                Layout::TextStyle{550, 22.90444946f, {}, 0x12, 2});
    layout.Pos("tip.lbl", read("center_x"), read("song_tip_z"), position(0, 183.93681335f));
    layout.Pos("Powerups.grp", read("center_x"), read("song_powerups_z"), position(0, 2.78208923f));
    layout.Pos("active.grp", c({s("-"), f(0), read("song_powerup_step")}), f(0), position(-165, -4.46530533f));
    layout.Pos("Passive_b.grp", read("song_powerup_step"), f(0), position(165, 0));
    struct Powerup {
      const char* icon;
      const char* label;
      float x, icon_z, label_z;
    };
    for (const auto& [icon, label, x, icon_z, label_z] : {
         Powerup{"active_pup.mesh", "name_active_powerup.lbl", .77243042f, 10.43485069f, -83.32235718f},
         Powerup{"passive_a_pup.mesh", "name_passive_powerup_a.lbl", 0, 5.72141838f, -87.78208923f},
         Powerup{"passive_b_pup.mesh", "name_passive_powerup_b.lbl", .51144409f, 5.72141838f, -87.78208923f}}) {
      layout.Scale(icon, read("song_powerup_scale"), read("song_powerup_scale"), std::array{1.2f, 1.2f, 1.2f});
      layout.Pos(icon, f(0), f(0), position(x, icon_z));
      layout.Text(label, read("song_powerup_width"), read("song_powerup_text"), 0x12, 54,
                  Layout::TextStyle{130, 19.08703613f, 50, 0x22, 2});
      layout.Pos(label, f(0), read("song_powerup_name_z"), position(x, label_z));
    }
    layout.Pos("splash.grp", read("center_x"), read("center_z"), position(0, -14.61904144f));
    layout.Pos("load_vert.grp", f(0), f(-138), position(0, -137.84986877f));
    layout.Text("wait.lbl", read("song_status_width"), read("song_status_text"), 0x22, 60,
                Layout::TextStyle{0, 42.94583130f, 0, 0x22, 0});
    layout.Pos("wait.lbl", f(0), f(-25), position(-.00334167f, -37.39764023f));
    layout.Text("loading.lbl", read("song_ready_width"), read("song_ready_text"), 0x22, 80,
                Layout::TextStyle{0, 23.85881042f, 0, 0x22, 0});
    layout.Pos("loading.lbl", f(0), f(-165), position(-.66381454f, -155.40658569f));
  } else {
    if (error) *error = "unknown mobile startup panel";
    return false;
  }

  constexpr std::string_view kMode = "rbbz_mobile_startup_portrait", kRevision = "rbbz_mobile_startup_revision";
  const auto portrait = Layout::Property(kMode);
  const auto revision = Node::Var("rbbz_mobile_startup_revision_next");
  const auto update = c({Node::Var("this"), s("rbbz_mobile_startup_update")});
  const auto reset = c({Node::Var("this"), s("rbbz_mobile_startup_restore")});
  if (song) {
    const auto song_update = c({s(panel), s("rbbz_mobile_startup_update")});
    enter->kids.push_back(c({s(panel), s("set"), s(kRevision), Node::Int(uint32_t(-1))}));
    enter->kids.push_back(song_update);
    if (screen_poll) screen_poll->kids.push_back(song_update);
    else for (auto& root : *roots) {
      if (root.tag == ui::dtb::kCommand && root.kids.size() >= 3 && root.kids[0].text == "new" &&
          root.kids[2].text == owner) {
        root.kids.push_back(Node::Array({s("poll"), song_update}));
        break;
      }
    }
  } else {
    enter->kids.push_back(Layout::Set(kRevision, Node::Int(uint32_t(-1))));
    enter->kids.push_back(update);
  }
  if (poll) poll->kids.push_back(update);
  if (exit) exit->kids.insert(exit->kids.begin() + 1, reset);
  for (auto& root : *roots) {
    if (root.tag != ui::dtb::kCommand || root.kids.size() < 3 || root.kids[0].text != "new" ||
        root.kids[2].text != panel) continue;
    if (!poll) root.kids.push_back(Node::Array({s("poll"), update}));
    if (!exit) root.kids.push_back(Node::Array({s("exit"), reset}));
    root.kids.push_back(Node::Array({s(kMode), Node::Int(0)}));
    root.kids.push_back(Node::Array({s(kRevision), Node::Int(uint32_t(-1))}));
    root.kids.insert(root.kids.end(), layout.bookmarks.begin(), layout.bookmarks.end());
    root.kids.push_back(Node::Array({s("rbbz_mobile_startup_restore"), c({s("if"), portrait,
        c(std::move(layout.restore)), Layout::Set(kMode, Node::Int(0)),
        Layout::Set(kRevision, Node::Int(uint32_t(-1)))})}));
    const auto refresh = layout.refresh.size() > 1 ? c(std::move(layout.refresh)) : Node::Int(0);
    root.kids.push_back(Node::Array({s("rbbz_mobile_startup_update"), c({s("do"),
        Node::Array({revision, read("revision")}),
        c({s("if_else"), read("portrait"), c({s("do"),
            c({s("unless"), portrait, c(std::move(layout.capture)), Layout::Set(kMode, Node::Int(1))}),
            c({s("unless"), c({s("=="), Layout::Property(kRevision), revision}),
                c(std::move(layout.apply)), Layout::Set(kRevision, revision)}),
            refresh}), reset}), Node::Int(1)})}));
    return true;
  }
  return false;
}

bool AddMobilePowerupsLayout(std::vector<Node>* roots, float aspect,
                             const ui::input_font::MobileSceneGroups& groups, std::string* error) {
  if (!AddPortraitPowerupsLayout(roots, aspect, error, true)) return false;
  using Layout = MobileStartupLayout;
  const auto s = Layout::S;
  const auto c = Layout::C;
  const auto f = Layout::F;
  const auto read = [](std::string_view field) {
    return Layout::C({Layout::S("read_file"), Node::String("rbbz-mobile-layout/" + std::string(field))});
  };
  const auto write = [](std::string_view field) {
    return Layout::C({Layout::S("write_file"), Node::String("rbbz-mobile-layout/lists/" + std::string(field)),
                      Node::Int(0)});
  };
  const auto showing = [&](std::string_view object, bool enabled) {
    return c({s(object), s("set_showing"), s(enabled ? "TRUE" : "FALSE")});
  };
  const auto call = [&](const char* method) { return c({Node::Var("this"), s(method)}); };
  constexpr char kPanel[] = "powerup_select_panel";
  constexpr char kMode[] = "rbbz_mobile_powerups_portrait";
  constexpr char kVersion[] = "rbbz_mobile_powerups_revision";
  const auto portrait = Layout::Property(kMode), revision = Layout::Property(kVersion);
  const auto details = Layout::Property("rbbz_powerup_info");
  const auto geometry = Node::Var("rbbz_powerups_geometry");
  auto* enter = PanelMethod(roots, kPanel, "enter");
  auto* load = PanelMethod(roots, kPanel, "finish_load");
  auto* exit = PanelMethod(roots, kPanel, "exit");
  auto* poll = PanelMethod(roots, kPanel, "poll");
  if (!enter || !exit || !poll) return false;
  const auto invalidate = Layout::Set(kVersion, Node::Int(uint32_t(-1)));
  const auto reset_mode = Layout::Set(kMode, Node::Int(0));
  enter->kids.push_back(invalidate);
  poll->kids.insert(poll->kids.begin() + 1, call("rbbz_mobile_powerups_layout"));
  exit->kids.push_back(c({s("if"), details, call("rbbz_close_powerup_info")}));
  // The selector still draws after exit while the next screen loads. Keep its
  // layout with the loaded directory and reset the snapshots on a fresh load.
  if (load) load->kids.insert(load->kids.end(), {reset_mode, invalidate});

  Layout change;
  const auto layout = ui::PortraitPowerups(aspect);
  const auto pose = [&](std::string_view name, float x, float z, float scale = 1) {
    change.Pos(name, f(x), f(z));
    change.Scale(name, f(scale), f(scale));
  };
  const auto text = [&](std::string_view name, float width, float size, uint32_t alignment = 0x22) {
    change.Field(s(name), s("width"), f(width));
    change.Field(s(name), s("alignment"), Node::Int(alignment));
    change.Field(s(name), Node::Array({s("styles"), Node::Int(0), s("text_size")}), f(size));
  };
  for (const char* name : {"powerup_panel.grp", "Lists.grp", "Selected_Song.grp", "description.grp",
                           "type_1.grp", "type_2.grp", "type_3.grp", "cred_column.grp"})
    pose(name, 0, 0);
  pose("powerup_select.lst", -120 * layout.category_scale, layout.categories_z, layout.category_scale);
  static constexpr std::array choices{"active_powerups.lst", "passive_powerups_a.lst",
                                      "passive_powerups_b.lst"};
  std::vector<Node> choice_rows, restore_choice_rows;
  size_t choice_index = 0;
  for (const char* name : choices) {
    // The Overdrive strip inherits sub_in.trans, even after its native
    // entrance settles. Keep that animation and offset its authored endpoint.
    const bool overdrive = name == std::string_view("active_powerups.lst");
    pose(name, -64 * layout.choices_scale + (overdrive ? 107.59846f : 0.f),
         layout.choices_z + (overdrive ? 31.57781f : 0.f), layout.choices_scale);
    change.Field(s(name), s("display_num"), Node::Int(layout.choices));
    change.Field(s(name), s("max_display"), Node::Int(layout.choices - 1));
    const auto row = Node::Var("rbbz_powerup_row_" + std::to_string(choice_index++));
    const auto selected = c({s(name), s("selected_pos")});
    choice_rows.push_back(Node::Array({row, selected}));
    restore_choice_rows.push_back(c({s("if"),
        c({s("&&"), c({s(">="), row, Node::Int(0)}), c({s("!="), row, selected})}),
        c({s(name), s("set_selected"), row})}));
  }
  for (const char* name : {"powerup_select.lst", choices[0], choices[1], choices[2]}) {
    const bool categories = name == std::string_view("powerup_select.lst");
    // Symbol aliases resolve the loaded list resources. The property getter
    // can return the directory object rather than its alias.
    change.Field(s(name), s("list_resource"),
                 s(categories ? "portrait_powerup_categories" : "portrait_powerup_choices"),
                 s(categories ? "list_powerup_main_select" : "list_powerup_left_to_right_temp"));
    change.apply.push_back(c({s(name), s("refresh")}));
    change.restore.push_back(c({s(name), s("refresh")}));
  }
  const auto width_scale = layout.width / 249;
  const auto left = -layout.width / 2;
  const float album_scale = 44.f / 165 * width_scale;
  pose("album_art_panel.mesh", left + 6, layout.card_z + 165 * album_scale / 2, album_scale);
  for (const auto& [name, z, size] : {std::tuple{"selection_title.lbl", 149.f, 12.f},
                                      {"selection_artist.lbl", 139.f, 10.f}}) {
    pose(name, left + 58 * width_scale, z);
    text(name, layout.width - 64 * width_scale, size * width_scale, 0x21);
  }
  const float meter_scale = layout.width / 480;
  change.Vector(s("difficulty"), "set_local_scale", "get_local_scale",
                f(meter_scale), f(meter_scale), f(meter_scale));
  change.Pos("difficulty", f(left + 64 * width_scale), f(118));
  size_t i = 0;
  for (const char* name : {"diff_bass", "diff_drum", "diff_guitar", "diff_keys", "diff_vocals"}) {
    change.Vector(c({s("difficulty"), s("find"), s(name)}), "set_local_pos", "get_local_pos",
                  f(55 + (i / 3) * 170.f), f(0), f((1 - int(i % 3)) * 20.f));
    ++i;
  }
  for (const auto& [name, x] : {std::pair{"your_monies_text.lbl", -layout.width / 4},
                                {"your_cred.lbl", layout.width / 4}}) {
    // The coins label is the child of coins.trans. Its settled transform
    // remains separate from the zeroed credit column to keep the pulse.
    const bool coins = name == std::string_view("your_monies_text.lbl");
    pose(name, x - (coins ? 860.52344f : 0.f), layout.currency_z - (coins ? 185.84744f : 0.f));
    text(name, layout.width / 2 - 4, 9);
  }
  for (const auto& [name, token, x] : {std::tuple{"title_deployed.lbl", "rbbz_powerup_overdrive", -layout.width / 3},
       {"title_seeded.lbl", "rbbz_powerup_note", 0.f}, {"title_automatic.lbl", "rbbz_powerup_track", layout.width / 3}}) {
    pose(name, x, layout.CategoryCaptionZ());
    text(name, layout.width / 3 - 4, 10 * width_scale);
    change.Field(s(name), s("text_token"), s(token));
  }
  const auto detail_apply_at = change.apply.size(), detail_restore_at = change.restore.size();
  change.Text("name.lbl", f(layout.width - 20), f(18 * width_scale), 0x22, 30);
  change.Pos("name.lbl", f(0), f(layout.name_z));
  change.Text("powerup_desc.lbl", f(layout.width - 20), f(14 * width_scale), 0x22, layout.description_height);
  change.Pos("powerup_desc.lbl", f(0), f(layout.description_z));
  std::vector<Node> restore_description{s("do")};
  restore_description.insert(restore_description.end(),
      std::make_move_iterator(change.restore.begin() + detail_restore_at),
      std::make_move_iterator(change.restore.end()));
  change.restore.resize(detail_restore_at);
  std::vector<Node> wide_description{s("do")};
  wide_description.insert(wide_description.end(), change.apply.begin() + detail_apply_at, change.apply.end());
  // Both UILabels inherit the landscape description group's native offset.
  // While Details is open, align them with the modal frame at the center.
  for (auto& command : wide_description) {
    if (command.kids.size() != 5 || command.kids[1].text != "set_local_pos") continue;
    command.kids[2] = f(339.47223f);
    command.kids[4] = f(60.73837f + (command.kids[0].text == "name.lbl" ? layout.name_z : layout.description_z));
  }
  change.capture.insert(change.capture.begin() + 1,
      c({s("if"), details, call("rbbz_restore_powerup_description")}));
  change.restore.push_back(c({s("if_else"), details, c(std::move(wide_description)),
                                                   call("rbbz_restore_powerup_description")}));
  pose("confirm.grp", 0, 0, ui::PortraitPromptScale(aspect));
  pose("purchasing_text.lbl", -7.16908f, -165.82331f);
  text("purchasing_text.lbl", layout.width, 11);

  for (const auto& group : groups.portrait) {
    change.apply.push_back(showing(group, true));
    change.restore.push_back(showing(group, false));
  }
  for (const auto& group : groups.landscape) {
    change.apply.push_back(showing(group, false));
    change.restore.push_back(showing(group, true));
  }
  // On entry the focused category list shows the equipped icons, but gameplay
  // reads the three hidden choice lists. Preserve their rows across both
  // resource swaps as well as the focused list's scroll position.
  for (auto* script : {&change.apply, &change.restore}) {
    script->insert(script->begin() + 1, write("capture"));
    script->insert(script->begin() + 1, choice_rows.begin(), choice_rows.end());
    script->push_back(write("restore"));
    script->insert(script->end(), restore_choice_rows.begin(), restore_choice_rows.end());
  }
  for (auto& root : *roots) {
    if (root.tag != ui::dtb::kCommand || root.kids.size() < 3 || root.kids[2].text != kPanel) continue;
    if (!load) root.kids.push_back(Node::Array({s("finish_load"), reset_mode, invalidate}));
    root.kids.insert(root.kids.end(), change.bookmarks.begin(), change.bookmarks.end());
    root.kids.push_back(Node::Array({s(kMode), Node::Int(0)}));
    root.kids.push_back(Node::Array({s(kVersion), Node::Int(uint32_t(-1))}));
    root.kids.push_back(Node::Array({s("rbbz_restore_powerup_description"), c(std::move(restore_description))}));
    root.kids.push_back(Node::Array({s("rbbz_restore_powerups_layout"),
        c(std::move(change.restore)), Layout::Set(kMode, Node::Int(0))}));
    root.kids.push_back(Node::Array({s("rbbz_mobile_powerups_layout"),
        c({s("do"), Node::Array({geometry, read("revision")}),
            c({s("unless"), c({s("=="), geometry, revision}),
                c({s("if_else"), read("portrait"),
                    c({s("if"), c({s("||"), portrait, read("lists/ready")}),
                        c({s("unless"), portrait, c(std::move(change.capture)),
                            c(std::move(change.apply)), Layout::Set(kMode, Node::Int(1))}),
                        Layout::Set(kVersion, geometry)}),
                    c({s("do"), c({s("if"), portrait, call("rbbz_restore_powerups_layout")}),
                        Layout::Set(kVersion, geometry)})})})})}));
    return true;
  }
  return false;
}

bool AddPortraitLoadingLayout(std::vector<Node>* roots, bool song_loading,
                              float aspect, std::string* why) {
  if (!roots) return false;
  auto staged = *roots;
  auto* enter = PanelMethod(&staged, song_loading ? "loading_screen" : "server_connect_panel", "enter");
  if (!enter) {
    if (why) *why = "portrait loading entry changed";
    return false;
  }
  const auto number = [](float value) {
    Node n; n.tag = ui::dtb::kFloat; n.scalar = std::bit_cast<uint32_t>(value); return n;
  };
  // Connection text is measured in guest UI units. Its animated label and bar
  // must share an identity root at every aspect.
  const float scale = song_loading ? ui::PortraitSongLoading(aspect).scene_scale : 1.f;
  const Node dir = Node::Command({Node::Symbol(song_loading ? "loading_panel" : "server_connect_panel"),
                                   Node::Symbol("loaded_dir")});
  enter->kids.push_back(Node::Command({dir, Node::Symbol("set_local_scale"),
                                       number(scale), number(scale), number(scale)}));
  // The song scene owns its own transforms and label styles. Connection
  // layout still follows the text height at runtime.
  if (!song_loading) {
    const auto sym = [](const char* value) { return Node::Symbol(value); };
    const auto set = [&](const char* name, Node property, Node value) {
      enter->kids.push_back(Node::Command({sym(name), sym("set"),
                                          std::move(property), std::move(value)}));
    };
    const auto size = [&](const char* name, float x, float z) {
      enter->kids.push_back(Node::Command({sym(name), sym("set_local_scale"),
                                          number(x / scale), number(1), number(z / scale)}));
    };
    const auto position = [&](const char* name, float z, float x = 0) {
      enter->kids.push_back(Node::Command({sym(name), sym("set_local_pos"),
                                          number(x / scale), number(0), number(z / scale)}));
    };
    const auto layout = ui::PortraitLoading(aspect);
    // Keep the scene fit for its native footer/login controls. Size the
    // loading content independently so narrow screens retain readable text.
    size("status.lbl", 1, 1);
    set("status.lbl", sym("width"), number(layout.text_width));
    set("status.lbl", sym("height"), number(180));
    set("status.lbl", sym("alignment"), Node::Int(0x42)); // bottom center
    // The retail label uses ellipsis (2). set_height_from_text is a no-op
    // outside wrap mode (0), leaving the full 180-unit box as the bar offset.
    set("status.lbl", sym("fit_type"), Node::Int(0));
    set("status.lbl", Node::Array({sym("styles"), Node::Int(0), sym("text_size")}), number(layout.text_size));
    // The status and footer transform directly under the scene. The count
    // and bar's enumeration parent has a net zero authored translation.
    position("status.lbl", layout.text_bottom_z);
    size("content_percent.lbl", 14.f / 30, 14.f / 30);
    position("content_percent.lbl", layout.percent_z);
    // The native frame spans 256 x 32 units. Preserve its animated fill.
    size("progress_bar.grp", layout.bar_width / 256, layout.bar_height / 32);
    for (const char* hint : {"continue.ihp", "back.ihp", "skip.ihp"})
      size(hint, layout.button_scale, layout.button_scale);
    position("continue.ihp", -187, layout.button_x);
    position("back.ihp", -187, -layout.button_x);
    position("skip.ihp", -187, -layout.button_x);

    const auto cmd = [](std::vector<Node> n) { return Node::Command(std::move(n)); };
    enter->kids.push_back(cmd({sym("continue.ihp"), sym("set_action_token"),
                              sym("kAction_Confirm"), sym("rbbz_loading_continue")}));
    // Native state changes still own hint visibility. The matching button
    // backgrounds and hit areas follow those hints, with at most two slots.
    std::vector<Node> update{sym("do")};
    // Bottom alignment fixes the last line below the logo at every aspect.
    // Native measurement follows status changes and localized wrapping.
    update.push_back(cmd({sym("status.lbl"), sym("set_height_from_text")}));
    update.push_back(cmd({sym("progress_bar.grp"), sym("set_local_pos"), number(0), number(0),
        cmd({sym("/"), cmd({sym("+"),
            cmd({sym("status.lbl"), sym("get"), sym("height")}),
            number(layout.text_bottom_z + layout.bar_gap + layout.bar_height / 2)}), number(scale)})}));
    for (const char* action : {"continue", "back", "skip"})
      for (const char* suffix : {".mesh", "_border.mesh"})
        update.push_back(cmd({Node::Symbol(std::string("portrait_") + action + suffix),
            sym("set_showing"), cmd({Node::Symbol(std::string(action) + ".ihp"),
                                     sym("get"), sym("showing")})}));
    // A single action is centred; pairs share the same balanced footer slots.
    update.push_back(cmd({sym("continue.ihp"), sym("set_local_pos"),
        cmd({sym("if_else"), cmd({sym("||"), cmd({sym("back.ihp"), sym("get"), sym("showing")}),
                                             cmd({sym("skip.ihp"), sym("get"), sym("showing")})}),
             number(layout.button_x), number(0)}), number(0), number(-187)}));
    update.push_back(cmd({sym("back.ihp"), sym("set_local_pos"),
        cmd({sym("if_else"), cmd({sym("||"), cmd({sym("continue.ihp"), sym("get"), sym("showing")}),
                                             cmd({sym("skip.ihp"), sym("get"), sym("showing")})}),
             number(-layout.button_x), number(0)}), number(0), number(-187)}));
    update.push_back(cmd({sym("skip.ihp"), sym("set_local_pos"),
        cmd({sym("if_else"), cmd({sym("back.ihp"), sym("get"), sym("showing")}),
             number(layout.button_x / scale),
             cmd({sym("if_else"), cmd({sym("continue.ihp"), sym("get"), sym("showing")}),
                  number(-layout.button_x / scale), number(0)})}),
        number(0), number(-187 / scale)}));
    const auto apply = cmd({Node::Var("this"), sym("rbbz_portrait_loading")});
    enter->kids.push_back(apply);
    if (auto* poll = PanelMethod(&staged, "server_connect_panel", "poll")) poll->kids.push_back(apply);
    else for (auto& root : staged)
      if (root.tag == ui::dtb::kCommand && root.kids.size() >= 3 && root.kids[2].text == "server_connect_panel")
        root.kids.push_back(Node::Array({sym("poll"), apply}));
    for (auto& root : staged)
      if (root.tag == ui::dtb::kCommand && root.kids.size() >= 3 && root.kids[2].text == "server_connect_panel")
        root.kids.push_back(Node::Array({sym("rbbz_portrait_loading"), cmd(std::move(update))}));
  }
  *roots = std::move(staged);
  return true;
}

namespace {

Node PowerupCommand(std::initializer_list<Node> nodes) { return Node::Command(nodes); }
constexpr char kOfflineLaunchStarted[] = "rbbz_offline_launch_started";
constexpr char kRunUsedOfflineSelector[] = "rbbz_run_used_offline_selector";

bool ContainsPowerupShape(const Node& root, const Node& target) {
  return SameDtbShape(root, target) || std::ranges::any_of(root.kids,
      [&](const Node& child) { return ContainsPowerupShape(child, target); });
}

Node OfflinePowerupQuery() {
  return PowerupCommand({Node::Symbol("file_exists"), Node::String(offline_powerups::kActiveQuery)});
}

Node IsNormalPowerupSong() {
  const auto s = Node::Symbol;
  return PowerupCommand({s("!"), PowerupCommand({
      PowerupCommand({s("loading_screen"), s("get_song")}), s("is_fake_song")})});
}

Node RetailUserOnline() {
  return PowerupCommand({Node::Symbol("user_mgr"), Node::Symbol("is_participating_user_online")});
}

Node GuardedSongLaunch(Node launch) {
  const auto s = Node::Symbol;
  return PowerupCommand({s("unless"), PowerupCommand({s("file_exists"),
      Node::String("rbbz-store/library/play-blocked")}), std::move(launch)});
}

bool SameSongLaunchShape(const Node& command, const Node& launch) {
  return SameDtbShape(command, launch) ||
      SameDtbShape(command, GuardedSongLaunch(launch));
}

bool ExtendRetailPowerupGate(Node& condition, Node offline) {
  const auto s = Node::Symbol;
  const auto original = PowerupCommand({s("||"),
      PowerupCommand({s("rock_central"), s("is_login_blocked")}), RetailUserOnline()});
  auto replacement = PowerupCommand({s("||"), original, std::move(offline)});
  if (SameDtbShape(condition, replacement)) return true;
  if (!SameDtbShape(condition, original)) return false;
  condition = std::move(replacement);
  return true;
}

bool EditOfflineSongChoice(std::vector<Node>& roots) {
  const auto s = Node::Symbol;
  auto* chosen = PanelMethod(&roots, "song_select_screen", "song_chosen");
  auto* branch = chosen ? FindNode(*chosen, ui::dtb::kCommand, "if_else") : nullptr;
  return branch && branch->kids.size() == 4 &&
      SameSongLaunchShape(branch->kids[2], PowerupCommand({s("ui"), s("goto_screen"), s("powerup_select_screen")})) &&
      FindNode(branch->kids[3], ui::dtb::kCommand, "loading_screen", "set_equipped_powerups") &&
      ExtendRetailPowerupGate(branch->kids[1],
          PowerupCommand({s("&&"), OfflinePowerupQuery(), IsNormalPowerupSong()}));
}

bool EditOfflineRestart(std::vector<Node>& roots) {
  const auto s = Node::Symbol;
  const auto v = Node::Var;
  auto* restart = PanelMethod(&roots, "pause_panel", "restart_song");
  auto* can_select = restart ? FindNode(*restart, ui::dtb::kArray, "can_select_powerup") : nullptr;
  auto* branch = restart ? FindNode(*restart, ui::dtb::kCommand, "if_else") : nullptr;
  const auto bypass = PowerupCommand({s("||"), v("is_tutorial"),
                                     PowerupCommand({s("!"), v("can_select_powerup")})});
  return can_select && can_select->kids.size() == 2 && can_select->kids[0].tag == ui::dtb::kVar &&
      branch && branch->kids.size() == 4 && SameDtbShape(branch->kids[1], bypass) &&
      FindNode(branch->kids[2], ui::dtb::kCommand, "pause_to_new_game_screen", "quick_start_song") &&
      SameSongLaunchShape(branch->kids[3], PowerupCommand({s("ui"), s("goto_screen"), s("powerup_select_screen")})) &&
      ExtendRetailPowerupGate(can_select->kids[1], OfflinePowerupQuery());
}

bool EditOfflineResultsReturn(std::vector<Node>& roots) {
  const auto s = Node::Symbol;
  auto* method = PanelMethod(&roots, "results_shared_panel", "get_return_screen");
  auto* branch = method ? FindNode(*method, ui::dtb::kCommand, "if_else") : nullptr;
  return branch && branch->kids.size() == 4 &&
      FindNode(branch->kids[2], ui::dtb::kCommand, "powerup_select_screen", "get") &&
      FindNode(branch->kids[3], ui::dtb::kCommand, "if_else", "is_tutorial") &&
      ExtendRetailPowerupGate(branch->kids[1], PowerupCommand({s("&&"),
          PowerupCommand({s("loading_screen"), s("get"), s(kRunUsedOfflineSelector)}),
          PowerupCommand({s("!"), Node::Var("is_tutorial")})}));
}

bool EditOfflineLoading(std::vector<Node>& roots) {
  const auto s = Node::Symbol;
  auto loading = std::ranges::find_if(roots, [](const Node& node) {
    return node.tag == ui::dtb::kCommand && node.kids.size() >= 3 &&
        node.kids[0].text == "new" && node.kids[1].text == "LoadingScreen" &&
        node.kids[2].text == "loading_screen";
  });
  if (loading == roots.end()) return false;
  auto* enter = PanelMethod(&roots, "loading_screen", "enter");
  const auto original = PowerupCommand({Node::Var("this"), s("set"), s("is_load_done"), s("FALSE")});
  if (!enter || enter->kids.size() < 2 || !SameDtbShape(enter->kids[1], original)) return false;

  // Results must follow the actual launch when settings change during the song.
  const auto field = Node::Array({s(kRunUsedOfflineSelector), s("FALSE")});
  const auto remember = PowerupCommand({Node::Var("this"), s("set"), s(kRunUsedOfflineSelector),
      PowerupCommand({s("powerup_select_panel"), s("get"), s(kOfflineLaunchStarted)})});
  const auto reset = PowerupCommand({s("powerup_select_panel"), s("set"),
      s(kOfflineLaunchStarted), s("FALSE")});
  if (const auto* installed = FindNode(*loading, ui::dtb::kArray, kRunUsedOfflineSelector)) {
    return SameDtbShape(*installed, field) && enter->kids.size() >= 4 &&
        SameDtbShape(enter->kids[2], remember) && SameDtbShape(enter->kids[3], reset);
  }
  enter->kids.insert(enter->kids.begin() + 2, {remember, reset});
  loading->kids.push_back(field);
  return true;
}

bool EditOfflineConfirmation(std::vector<Node>& roots) {
  const auto s = Node::Symbol;
  const auto v = Node::Var;
  auto* chosen = PanelMethod(&roots, "powerup_select_panel", "powerups_chosen");
  auto* enter = PanelMethod(&roots, "powerup_select_panel", "enter");
  auto* exit = PanelMethod(&roots, "powerup_select_panel", "exit");
  const auto* purchase_complete = PanelMethod(&roots, "powerup_select_panel", "purchase_complete");
  auto* afford = PanelMethod(&roots, "powerup_select_panel", "update_ability_to_afford");
  auto* selection = PanelMethod(&roots, "powerup_select_panel", "SELECT_MSG");
  auto* buttons = PanelMethod(&roots, "powerup_select_panel", "BUTTON_DOWN_MSG");
  auto* handoff = exit ? FindNode(*exit, ui::dtb::kCommand, "loading_screen", "set_equipped_powerups") : nullptr;
  if (!enter || !chosen || chosen->kids.size() != 2 || !afford || afford->kids.size() != 3 ||
      !selection || !buttons ||
      !handoff || !SameDtbShape(*handoff, PowerupCommand({s("loading_screen"),
          s("set_equipped_powerups"), PowerupCommand({v("this"), s("get_equipped_powerups")})})))
    return false;

  const auto local = PowerupCommand({s("&&"), OfflinePowerupQuery(), IsNormalPowerupSong()});
  const auto purchase = PowerupCommand({v("this"), s("purchase_powerups")});
  // The selector's exit performs the normal equip handoff. Only the local launch
  // setup runs here. The result panel's native ticket starts as an empty string.
  const auto flag = Node::Property({s(kOfflineLaunchStarted)});
  const auto reset = PowerupCommand({s("set"), flag, s("FALSE")});
  const auto can_afford = Node::Property({s("can_afford")});
  const auto free_afford = PowerupCommand({s("set"), can_afford, s("TRUE")});
  const auto afford_check = PowerupCommand({s("||"), local, can_afford});
  const auto loading = PowerupCommand({s("ui"), s("goto_screen"), s("loading_screen")});
  if (!purchase_complete || !ContainsPowerupShape(*purchase_complete, loading)) return false;
  auto local_launch = PowerupCommand({s("do"),
      PowerupCommand({s("set"), flag, s("TRUE")}),
      PowerupCommand({PowerupCommand({s("user_mgr"), s("get_participating_user")}),
                      s("set_difficulty"), s("kDifficultyExpert")}),
      PowerupCommand({s("shell_sfx"), s("play_splash")}),
      PowerupCommand({s("loading_screen"), s("set"), s("wait_for_button_press"), s("TRUE")}),
      PowerupCommand({s("submit_results_panel"), s("set"), s("powerups_transaction_ticket"), Node::String("")}),
      loading});
  // Mirror the installed package-removal guard before changing the launch state.
  if (ContainsPowerupShape(*purchase_complete, GuardedSongLaunch(loading))) {
    local_launch = GuardedSongLaunch(std::move(local_launch));
  }
  auto continuation = PowerupCommand({s("unless"), flag,
      PowerupCommand({s("if_else"), local, std::move(local_launch), purchase})});
  if (SameDtbShape(chosen->kids[1], continuation)) {
    return enter->kids.size() > 1 && SameDtbShape(enter->kids[1], reset) &&
           ContainsPowerupShape(afford->kids[2], free_afford) &&
           ContainsPowerupShape(*selection, afford_check) && ContainsPowerupShape(*buttons, afford_check);
  }
  auto* selection_afford = FindNode(*selection, ui::dtb::kProperty, "can_afford");
  auto* button_afford = FindNode(*buttons, ui::dtb::kProperty, "can_afford");
  if (!SameDtbShape(chosen->kids[1], purchase) ||
      !selection_afford || !button_afford ||
      !FindNode(afford->kids[2], ui::dtb::kCommand, "this", "get_current_coin_display")) return false;
  const auto panel = std::ranges::find_if(roots, [](const Node& root) {
    return root.tag == ui::dtb::kCommand && root.kids.size() >= 3 && root.kids[0].text == "new" &&
           root.kids[1].text == "PowerupSelectPanel" && root.kids[2].text == "powerup_select_panel";
  });
  if (panel == roots.end() || FindNode(*panel, ui::dtb::kArray, kOfflineLaunchStarted)) return false;
  continuation.kids[2].kids[3] = std::move(chosen->kids[1]);
  chosen->kids[1] = std::move(continuation);
  enter->kids.insert(enter->kids.begin() + 1, reset);
  // Free choices bypass the preview's comparison with the remaining balance.
  afford->kids[2] = PowerupCommand({s("if_else"), local, free_afford, afford->kids[2]});
  // A change in connectivity can leave the previous preview on screen. Check
  // the same policy at the input gate before it can reject an otherwise free choice.
  *selection_afford = afford_check;
  *button_afford = afford_check;
  panel->kids.push_back(Node::Array({s(kOfflineLaunchStarted), s("FALSE")}));
  return true;
}

bool ValidateRetailPowerups(std::vector<Node>& roots) {
  const auto list = std::ranges::find_if(roots, [](const Node& root) {
    return root.tag == ui::dtb::kArray && !root.kids.empty() && root.kids[0].text == "list";
  });
  if (list == roots.end()) return false;
  std::set<std::string_view> seen;
  for (size_t i = 1; i < list->kids.size(); ++i) {
    auto& entry = list->kids[i];
    auto* type = FindNode(entry, ui::dtb::kArray, "type");
    if (entry.tag != ui::dtb::kArray || entry.kids.empty() || entry.kids[0].tag != ui::dtb::kSymbol ||
        !type || type->kids.size() != 2 || type->kids[1].tag != ui::dtb::kSymbol) return false;
    const auto& name = entry.kids[0].text;
    const auto& kind = type->kids[1].text;
    if (kind == "upgrade" && !offline_powerups::Selectable(name)) continue;
    if (!std::ranges::any_of(offline_powerups::kSelectable, [&](const auto& powerup) {
          return powerup.name == name && powerup.type == kind;
        }) || !seen.insert(name).second) return false;
  }
  return seen.size() == std::size(offline_powerups::kSelectable);
}

bool ValidateOfflineResults(std::vector<Node>& roots) {
  auto* enter = PanelMethod(&roots, "submit_results_screen", "enter");
  auto* branch = enter ? FindNode(*enter, ui::dtb::kCommand, "if_else") : nullptr;
  return branch && branch->kids.size() == 4 && SameDtbShape(branch->kids[1], RetailUserOnline()) &&
      FindNode(branch->kids[2], ui::dtb::kCommand, "submit_results_panel", "upload_score") &&
      FindNode(branch->kids[3], ui::dtb::kCommand, "submit_results_panel", "check_for_accomplishments") &&
      !FindNode(branch->kids[3], ui::dtb::kCommand, "submit_results_panel", "upload_score") &&
      !FindNode(branch->kids[3], ui::dtb::kCommand, "submit_results_panel", "upload_save_data");
}

}  // namespace

bool InstallOfflinePowerupRoutes(const RecordReader& read, bool requested, MenuRecords* records,
                                std::string* why) {
  if (!requested) return false;
  struct Route {
    const char* path;
    bool (*transform)(std::vector<Node>&);
    bool publish;
  };
  constexpr Route routes[] = {
      {"config/gen/powerups.dtb", ValidateRetailPowerups, false},
      {"ui/results_hub/gen/submit_results.dtb", ValidateOfflineResults, false},
      {"ui/song_select/gen/song_select.dtb", EditOfflineSongChoice, true},
      {"ui/pause/gen/pause.dtb", EditOfflineRestart, true},
      {"ui/powerup_select/gen/powerup_select.dtb", EditOfflineConfirmation, true},
      {"ui/loading/gen/loading.dtb", EditOfflineLoading, true},
      {"ui/results_hub/gen/results_shared.dtb", EditOfflineResultsReturn, true},
  };
  MenuRecords staged;
  for (const auto& route : routes) {
    std::vector<uint8_t> source;
    std::vector<Node> roots;
    ui::dtb::RootHeader header;
    std::string reason;
    if (const auto found = records->find(route.path); found != records->end()) {
      source = found->second;
    } else if (!read(route.path, &source, &reason)) {
      if (why) *why = std::string(route.path) + ": " + reason;
      return false;
    }
    if (!ui::dtb::Parse(source.data(), source.size(), &roots, &header, &reason) || !route.transform(roots)) {
      if (why) *why = std::string(route.path) + ": " + (reason.empty() ? "unexpected retail shape" : reason);
      return false;
    }
    if (route.publish) staged.emplace(route.path, ui::dtb::Compile(roots, header));
  }
  for (auto& [path, bytes] : staged) records->insert_or_assign(path, std::move(bytes));
  return true;
}

static bool GuardSongLaunches(Node& node) {
  bool changed = false;
  for (auto& child : node.kids) changed |= GuardSongLaunches(child);
  if (node.tag != ui::dtb::kCommand || node.kids.size() < 2) return changed;
  const auto named = [&](size_t i, std::string_view name) {
    return node.kids[i].tag == ui::dtb::kSymbol && node.kids[i].text == name;
  };
  const auto song_screen = [&](size_t i) {
    return named(i, "powerup_select_screen") || named(i, "loading_screen") ||
        named(i, "pause_to_new_game_screen");
  };
  const bool launch =
      (node.kids.size() >= 3 && named(0, "ui") && named(1, "goto_screen") && song_screen(2)) ||
      ((named(0, "transition_to") || named(0, "pop_and_goto_screen")) && song_screen(1)) ||
      (named(0, "pause_to_new_game_screen") && named(1, "quick_start_song")) ||
      (named(0, "loading_screen") && named(1, "set_song"));
  if (!launch) return changed;
  node = GuardedSongLaunch(std::move(node));
  return true;
}

bool BuildMenuRecords(const RecordReader& read, const std::vector<std::string>& locales,
                      MenuRecords* records, std::string* error, bool merge_provider,
                      bool refresh_row_active,
                      std::vector<std::string>* notes,
                      const std::vector<std::string>& hidden_menu_rows,
                      bool skip_startup_logos,
                      MenuRefreshRoutes* refresh_routes,
                      const std::function<void()>& pump_startup_window,
                      bool portrait_interface,
                      bool skip_offline_prompts,
                      std::optional<bool> portrait_gameplay,
                      bool rename_ultimate_settings) {
  const bool portrait_hud = portrait_gameplay.value_or(portrait_interface);
  namespace screen = ui::screen;
  namespace font = ui::input_font;
  const bool mobile_splash = screen::CurrentMenuConfiguration().DynamicWindowLayout();
  const bool portrait_results = portrait_interface || mobile_splash;
  const bool download_prompt = screen::CurrentMenuConfiguration().rhythmverse_row ||
                               screen::CurrentMenuConfiguration().menu_refresh_trial;
  MenuRecords built;
  std::map<std::string, font::MobileSceneLayout> mobile_panel_layouts;
  MenuRefreshRoutes installed_routes;
  if (refresh_routes) *refresh_routes = {};
  auto note = [notes](std::string line) {
    if (notes != nullptr) notes->push_back(std::move(line));
  };
  // Validate the effective provider's native popup contract before installing
  // a recovery route that depends on it. Never ship half of that route.
  {
    std::vector<uint8_t> popup_bytes;
    std::vector<Node> popup_roots;
    ui::dtb::RootHeader popup_header;
    if (!read("ui/error/gen/error_general.dtb", &popup_bytes, error) ||
        !ui::dtb::Parse(popup_bytes.data(), popup_bytes.size(), &popup_roots, &popup_header, error)) return false;
    const auto* popup = PanelMethod(&popup_roots, "error_popup_panel", "show_popup");
    if (!popup || popup->kids.size() < 3 || popup->kids[1].tag != ui::dtb::kArray ||
        popup->kids[1].kids.size() != 2 || popup->kids[1].kids[0].tag != ui::dtb::kVar ||
        popup->kids[1].kids[0].text != "error_token" || popup->kids[1].kids[1].tag != ui::dtb::kVar ||
        popup->kids[1].kids[1].text != "ret_panel") {
      if (error) *error = "unsupported native crash-popup arguments";
      return false;
    }
    if (portrait_interface) {
      if (!ui::portrait_dialog::Install(popup_roots)) {
        if (error) *error = "unsupported native portrait-popup confirmation";
        return false;
      }
    }
    Node hidden_popup = *PanelMethod(&popup_roots, "error_popup_panel", "show_popup");
    hidden_popup.kids[0] = Node::Symbol("rbbz_show_hidden_song_popup");
    const auto label = std::find_if(hidden_popup.kids.begin() + 2, hidden_popup.kids.end(), [](const Node& node) {
      return node.tag == ui::dtb::kCommand && node.kids.size() == 3 &&
             node.kids[0].text == "error.lbl" && node.kids[1].text == "set_token_fmt" &&
             node.kids[2].text == "error_token";
    });
    if (label == hidden_popup.kids.end()) {
      if (error) *error = "unsupported native crash-popup label";
      return false;
    }
    label->kids.push_back(Node::Command({Node::Symbol("read_file"), Node::String("rbbz-load/recovery/song")}));
    for (auto& root : popup_roots) {
      if (root.tag != ui::dtb::kCommand || root.kids.size() < 3 ||
          root.kids[2].text != "error_popup_panel") continue;
      root.kids.push_back(std::move(hidden_popup));
      break;
    }
    built["ui/error/gen/error_general.dtb"] = ui::dtb::Compile(popup_roots, popup_header);
  }
  auto edit = [&](const std::string& path, auto transform) {
    std::vector<uint8_t> bytes;
    std::vector<Node> roots;
    ui::dtb::RootHeader header;
    if (!read(path, &bytes, error) ||
        !ui::dtb::Parse(bytes.data(), bytes.size(), &roots, &header, error) ||
        !transform(roots)) return false;
    built[path] = ui::dtb::Compile(roots, header);
    if (pump_startup_window) pump_startup_window();
    return true;
  };
  if (mobile_splash) {
    const auto aspect = screen::CurrentMenuConfiguration().portrait_aspect;
    std::vector<uint8_t> buttons, welcome;
    if (!read(font::kListRecord, &buttons, error) ||
        !read("ui/calibration/gen/cal_welcome.milo_xbox", &welcome, error)) return false;
    for (const auto* path : {font::kCalibrationRecord, "ui/calibration/gen/cal_welcome.milo_xbox",
                             "ui/calibration/gen/cal_manual.milo_xbox", "ui/calibration/gen/cal_quick.milo_xbox",
                             "ui/calibration/gen/cal_complete.milo_xbox", "ui/calibration/gen/cal_failed.milo_xbox",
                             font::kControllerSceneRecord}) {
      std::vector<uint8_t> native, wide, compact;
      if (!read(path, &native, error) ||
          !font::PreparePortraitControls(native, buttons, welcome, aspect, &compact, error)) return false;
      if (path == std::string_view(font::kCalibrationRecord)) {
        if (!font::PrepareCalibrationLayout(native, &wide, error)) return false;
      } else {
        wide = std::move(native);
      }
      const auto file = std::filesystem::path(path).filename().string();
      const auto key = file.substr(0, file.size() - 5);  // guest file token omits "_xbox"
      if (!font::PrepareMobileScene(wide, compact, &built[path], &mobile_panel_layouts[key], error))
        return false;
    }
  } else {
    std::vector<uint8_t> source, buttons, welcome;
    if (!read(ui::input_font::kCalibrationRecord, &source, error) ||
        (portrait_interface && !read(ui::input_font::kListRecord, &buttons, error)) ||
        (portrait_interface && !read("ui/calibration/gen/cal_welcome.milo_xbox", &welcome, error)) ||
        !(portrait_interface ? ui::input_font::PreparePortraitControls(source, buttons, welcome,
            screen::CurrentMenuConfiguration().portrait_aspect,
            &built[ui::input_font::kCalibrationRecord], error) :
          ui::input_font::PrepareCalibrationLayout(
            source, &built[ui::input_font::kCalibrationRecord], error))) return false;
  }
  if (portrait_interface && !mobile_splash) {
    std::vector<uint8_t> buttons, welcome;
    if (!read(ui::input_font::kListRecord, &buttons, error) ||
        !read("ui/calibration/gen/cal_welcome.milo_xbox", &welcome, error)) return false;
    for (const char* path : {"ui/calibration/gen/cal_welcome.milo_xbox",
                            "ui/calibration/gen/cal_manual.milo_xbox",
                            "ui/calibration/gen/cal_quick.milo_xbox",
                            "ui/calibration/gen/cal_complete.milo_xbox",
                            "ui/calibration/gen/cal_failed.milo_xbox",
                            "ui/controller_config/gen/controller_config.milo_xbox"}) {
      std::vector<uint8_t> source;
      if (!read(path, &source, error) ||
          !ui::input_font::PreparePortraitControls(source, buttons, welcome,
              screen::CurrentMenuConfiguration().portrait_aspect, &built[path], error)) return false;
    }
  }
  if (!edit("ui/calibration/gen/calibration.dtb", [&](auto& roots) {
        return PrepareCalibrationPrompt(&roots, error) &&
            (!(portrait_interface || mobile_splash) || PreparePortraitCalibrationFlow(&roots, error));
      })) return false;
  if (screen::CurrentMenuConfiguration().controller_layout_enabled &&
      !edit("config/gen/beatmatch_controller.dtb", [&](auto& roots) {
        return PatchTutorialButtonNames(&roots, error);
      })) return false;
  if (skip_startup_logos && !screen::CurrentMenuConfiguration().trial_mode &&
      !edit("ui/net/gen/error_flow.dtb", [&](auto& roots) {
        return BypassAutomaticUnlockError(&roots, error);
      })) return false;
  if (!edit("ui/startup/gen/startup.dtb", [&](auto& roots) {
        if (skip_startup_logos) return SkipStartupLogos(&roots, error);
        return (!merge_provider || SelectUltimateStartupLogo(&roots, error)) &&
               KeepStartupLogos(&roots, error);
      })) return false;
  if (merge_provider && !skip_startup_logos) {
    if (!BuildUltimateRatingScene(read, &built["ui/startup/gen/esrb.milo_xbox"],
                                  error)) return false;
    if (portrait_interface && !mobile_splash) {
      std::vector<uint8_t> scene;
      if (!ui::input_font::PreparePortraitStartupLogo(
              built["ui/startup/gen/esrb.milo_xbox"], &scene, error)) return false;
      built["ui/startup/gen/esrb.milo_xbox"] = std::move(scene);
    }
    if (pump_startup_window) pump_startup_window();
  }
  ui::input_font::MobileSceneGroups mobile_powerup_groups;
  if (mobile_splash) {
    namespace font = ui::input_font;
    const auto aspect = screen::CurrentMenuConfiguration().portrait_aspect;
    std::vector<uint8_t> source, buttons;
    if (!read(font::kPowerupSelectRecord, &source, error) ||
        !read(font::kListRecord, &buttons, error) ||
        !font::PrepareMobilePowerups(source, buttons, aspect, &built[font::kPowerupSelectRecord],
                                      &mobile_powerup_groups, error)) return false;
    for (const bool categories : {true, false}) {
      const auto path = categories ? font::kPortraitPowerupCategoriesRecord
                                   : font::kPortraitPowerupChoicesRecord;
      if (!read(categories ? "ui/resource/lists/gen/list_powerup_main_select.milo_xbox" :
                             "ui/resource/lists/gen/list_powerup_left_to_right_temp.milo_xbox",
                &source, error) ||
          !font::PreparePortraitPowerupList(source, categories, &built[path], error)) return false;
    }
  }
  if (!edit("ui/powerup_select/gen/powerup_select.dtb", [&](auto& roots) {
        if (!ConfigurePowerupCurrency(&roots, error)) return false;
        const auto aspect = screen::CurrentMenuConfiguration().portrait_aspect;
        return mobile_splash ? AddMobilePowerupsLayout(&roots, aspect, mobile_powerup_groups, error)
                             : !portrait_interface || AddPortraitPowerupsLayout(&roots, aspect, error);
      })) return false;
  const bool native_screenshots = screen::CurrentMenuConfiguration().native_results_screenshots;
  const auto edit_results = [&](std::string_view screen_name, auto transform) {
    const std::string name(screen_name);
    return edit("ui/results_hub/gen/" + name + ".dtb", [&](auto& roots) {
      if (!transform(roots)) return false;
      if (native_screenshots) AllowResultsScreenshotRetry(roots, name + "_panel");
      return true;
    });
  };
  {
    const auto leaderboard = Node::Command(
        {Node::Symbol("transition_to"), Node::Symbol("leaderboard_results_screen")});
    if (!edit_results("song_results", [&](auto& roots) {
          return ConfigureResultsCurrency(&roots, error) &&
              (!portrait_results || ReplacePortraitResultsTransition(&roots, "song_results_panel",
                  "career_results_screen", leaderboard, mobile_splash, error));
        })) return false;
    if ((portrait_results || native_screenshots) && (!edit_results("results_breakdown", [&](auto& roots) {
          return !portrait_results || AddPortraitResultsAccuracy(&roots, mobile_splash, error);
        }) || !edit_results("leaderboard_results", [&](auto& roots) {
          return !portrait_results || ReplacePortraitResultsTransition(&roots, "leaderboard_results_panel",
              "career_results_screen", Node::Command(
                  {Node::Symbol("transition_to"), Node::Symbol("results_breakdown_screen")}), mobile_splash, error);
        }))) return false;
    if (portrait_results && !edit_results("results_unlock", [&](auto& roots) {
          return ReplacePortraitResultsTransition(&roots, "results_unlock_panel",
              "career_results_screen", leaderboard, mobile_splash, error);
        })) return false;
    if (native_screenshots && !edit_results("career_results", [](auto&) { return true; })) return false;
    if (mobile_splash && !edit_results("results_shared", [&](auto& roots) {
          return AddMobileStartupLayout(&roots, "results_shared_panel", error);
        })) return false;
  }
  if (!edit(screen::kDefinitionRecord, [&](auto& roots) {
        const auto added = screen::EarlyDefinitionRoots();
        roots.insert(roots.end(), added.begin(), added.end());
        if (download_prompt) {
          const auto prompt = screen::DownloadRefreshRoots();
          roots.insert(roots.end(), prompt.begin(), prompt.end());
        }
        return true;
      }) || !edit("ui/gen/ui.dtb", [&](auto& roots) {
        if (!screen::AddDeferredScreens(&roots, error)) return false;
        for (const auto& panel : screen::PanelNames()) {
          if (!screen::AddPanelLoad(&roots, panel, error)) return false;
        }
        if (!screen::AddPanelLoad(&roots, "messages_update_panel", error)) return false;
        if (download_prompt && !screen::AddPanelLoad(&roots, screen::kDownloadRefreshPanel, error))
          return false;
        return SetFirstBootScreen(&roots, skip_startup_logos, error);
      }) || !edit("ui/splash/gen/splash.dtb", [&](auto& roots) {
        if (!AddCrashRecoveryHooks(&roots, error)) return false;
        if (download_prompt) {
          RouteDownloadPromptFromPlay(&roots);
          PollDownloadPrompt(&roots, "splash_panel");
        }
        if (mobile_splash && !AddMobileSplashLayout(&roots, error)) return false;
        if (!mobile_splash && portrait_interface && !AddPortraitSplashLayout(
            &roots, screen::CurrentMenuConfiguration().portrait_aspect, error)) return false;
        if (merge_provider) {
          // A compatible provider's own settings entry is *removed*: its pages are all reachable
          // from Help & Options now, so keeping a second button to the same things is one button
          // too many (owner decision, 2026-10-13). A payload that never had the row refuses, and
          // that refusal is deliberately not fatal - there is nothing to remove.
          std::string ignored;
          screen::RemoveRow(&roots, screen::kProviderMenuRow, &ignored);
        }
        // R7's own row (2026-10-15): this copy is the one the overlay prefers, so the action is
        // built here rather than left to menu_filter's in-flight edit, which cannot be relied on
        // for a mounted record (measured: the press ran the title's own store body while every
        // read that carried the row was rewritten). A record without that case is not an error -
        // the in-flight edit is still armed for the retail copy.
        //
        // The restored Download Content row (owner request, 2026-10-20) must be cloned *before*
        // that call: it copies the shipped `splash_dlc` action verbatim, which R7 is about to
        // replace with the refresh body.
        if (screen::CurrentMenuConfiguration().download_content_row ||
            screen::CurrentMenuConfiguration().menu_refresh_trial) {
          std::string why;
          if (!screen::AddDownloadContentRow(&roots, &why)) {
            note("the Download Content row was refused: " + why);
          }
        }
        SetRefreshRowAction(&roots, refresh_row_active ||
                                     screen::CurrentMenuConfiguration().menu_refresh_trial);
        // The Play Current Song entry (owner feature, 2026-10-14), when the boot configured it:
        // the row right after PLAY, and the case that starts the song the menu is playing. A boot
        // with no pool refuses, and that refusal is *not* fatal - a menu without the row is exactly
        // what "no DLC song is playing" means. (No log here: this file is also compiled into the
        // SDK-free menu_payload test; settings_payload.cpp reports the configuration it passed in.)
        if (screen::CurrentMenuConfiguration().play_current_song ||
            screen::CurrentMenuConfiguration().menu_refresh_trial) {
          std::string why;
          if (!screen::AddPlayCurrentSongRow(&roots, &why, merge_provider)) {
            note("the Play Current Song row was refused: " + why);
          }
        }
        // The canonical list keeps the shortcut so menu entry can reveal it after a live toggle.
        if (screen::CurrentMenuConfiguration().rhythmverse_row) {
          std::string why;
          if (!screen::AddRhythmVerseRow(&roots, &why)) {
            note("the RhythmVerse row was refused: " + why);
          }
        }
        // Save the complete ordered list before the boot hide edit removes rows.
        // The loaded-panel refresh must start from this inventory on every entry;
        // reusing a filtered list could never restore a row switched back on.
        if (screen::CurrentMenuConfiguration().menu_refresh_trial) {
          std::string why;
          if (!screen::OrderMainMenuRows(&roots, &why))
            note("ordering the complete main-menu inventory was refused: " + why);
        }
        Node canonical;
        std::string inventory_why;
        const bool have_canonical = screen::CurrentMenuConfiguration().menu_refresh_trial &&
            CaptureMainMenuInventory(roots, &canonical, &inventory_why);
        if (screen::CurrentMenuConfiguration().menu_refresh_trial && !have_canonical)
          note("the loaded main-menu inventory was refused: " + inventory_why);
        // The R5 hide decision, baked into the record this payload generates. The in-flight twin
        // (menu_filter::HideRows) cannot deliver it for this file when it spans two ark reads
        // (measured 2026-10-20), and the rows it was meant to hide are what pushed the store entry
        // off the visible page. Applied last, so the anchors above still find the shipped rows.
        std::vector<std::string> boot_hidden = hidden_menu_rows;
        if (screen::CurrentMenuConfiguration().menu_refresh_trial) {
          if (!screen::CurrentMenuConfiguration().download_content_row)
            boot_hidden.push_back(screen::kDownloadContentRow);
          if (!screen::CurrentMenuConfiguration().play_current_song)
            boot_hidden.push_back(screen::kPlayCurrentRow);
        }
        if (screen::CurrentMenuConfiguration().rhythmverse_hidden_at_boot)
          boot_hidden.push_back(screen::kRhythmVerseRow);
        if (!boot_hidden.empty()) {
          std::string why;
          if (!screen::HideMenuRows(&roots, boot_hidden, &why)) {
            note("hiding the main-menu rows was refused: " + why);
          }
        }
        // The owner's row order (2026-10-23): Play, Play Current Song, RhythmVerse, Refresh Songs,
        // retail's own rows, then Exit Game last. After every insertion and after the hide
        // decision, so the rows it orders are all present; the rows it removes are already gone.
        {
          std::string why;
          if (!screen::OrderMainMenuRows(&roots, &why)) {
            note("ordering the main-menu rows was refused: " + why);
          }
        }
        if (have_canonical) {
          std::string why;
          if (AddLoadedMainMenuRefresh(&roots, canonical,
                                       screen::CurrentMenuConfiguration().trial_mode, &why))
            installed_routes.rows = true;
          else
            note("the loaded main-menu refresh was refused: " + why);
        }
        return screen::RerouteRow(&roots, screen::kMainMenuRow, screen::MainMenuRouteBody(), error);
      }) || !edit("ui/pause/gen/pause.dtb", [&](auto& roots) {
        if (!ConfigurePauseMenu(&roots, error) ||
            !screen::RerouteRow(&roots, screen::kPauseMenuRow,
            {Node::Command({Node::Symbol("ui"), Node::Symbol("goto_screen"),
                             Node::Symbol(screen::kRootPauseScreen)})}, error)) return false;
        if (screen::CurrentMenuConfiguration().DynamicWindowLayout() &&
            !AddMobilePauseLayout(&roots, screen::CurrentMenuConfiguration().portrait_aspect,
                                  false, error)) return false;
        // P7: the in-song list's Controls row is retail's own `pause_controls` case, which opened
        // retail's controller page. It now opens our Controls page (the same jump shape retail's
        // case already used, so the measured in-song transition is unchanged); Default Presets
        // inside it is the row that reaches retail's page in song.
        return screen::RerouteRow(&roots, "pause_controls",
            {Node::Command({Node::Symbol("ui"), Node::Symbol("goto_screen"),
                             Node::Symbol("settings_controls_pause_screen")})}, error);
      }) || !edit("ui/av_options/gen/av_options.dtb", [&](auto& roots) {
        return screen::ReorganizeAudioPage(&roots, error) && RetargetAudioBassBoost(&roots, error);
      })) return false;
  if (screen::CurrentMenuConfiguration().DynamicWindowLayout() &&
      !edit("ui/pause/gen/exit_game_confirmation.dtb", [&](auto& roots) {
        return AddMobilePauseLayout(&roots, screen::CurrentMenuConfiguration().portrait_aspect,
                                    true, error);
      })) return false;
  constexpr char kUltimateSharedLocale[] = "ulti/locale/gen/locale_mod.dtb";
  constexpr char kUltimateSharedSources[] = "ulti/locale/gen/locale_sources.dtb";
  UltimateLocaleRecord ultimate_locale, ultimate_sources;
  bool localize_ultimate = false;
  if (merge_provider && !locales.empty()) {
    std::string why;
    localize_ultimate = ReadUltimateLocale(read, kUltimateSharedLocale, kUltimateModTokens, true,
                                          &ultimate_locale, &why) &&
        ReadUltimateLocale(read, kUltimateSharedSources, kUltimateSourceTokens, false,
                           &ultimate_sources, &why);
    if (localize_ultimate) {
      // The guest loads the selected retail locale and the shared Ultimate record. Keep
      // the known locale-dependent tokens in only the selected file, with the existing
      // source include and untranslated proper names retained by the shared record.
      built[kUltimateSharedLocale] = ui::dtb::Compile(ultimate_locale.shared, ultimate_locale.header);
      built[kUltimateSharedSources] = ui::dtb::Compile(ultimate_sources.shared, ultimate_sources.header);
    } else {
      note("Ultimate locale migration was refused: " + why);
    }
  }
  for (const auto& locale : locales) {
    const std::string_view locale_id = GuestLocaleId(locale);
    const auto text = [locale_id](std::string_view key) {
      return localization::Text(locale_id, key);
    };
    if (!edit(locale, [&](auto& roots) {
      if (!screen::AddLocaleEntry(&roots, kQuickRestartRow, text("recomp.menu.quick_restart"),
                                  error)) return false;
      // InlineHelp's action character uses the same private image font as P9
      // mapping rows. The retail <alt> tag selects the old button style; the
      // private font is reached through the numbered alternate style.
      std::string help_why;
      if (!screen::ReplaceLocaleEntry(&roots, "inline_help_fmt", "<alt>%s</alt> %s",
                                      "<alt1>%s</alt1> %s", &help_why) ||
          !help_why.empty()) {
        if (error) *error = "inline help locale format changed: " + help_why;
        return false;
      }
      // The loading screen accepts Confirm or Start. Advertise Confirm, the
      // action represented by its retail A prompt. The early private glyph
      // aliases Confirm's image slot.
      if (screen::CurrentMenuConfiguration().controller_layout_enabled) {
        bool loading_prompt = false;
        bool splash_start = false;
        for (auto& root : roots) {
          if (root.tag != ui::dtb::kArray || root.kids.size() < 2 ||
              root.kids[1].tag != ui::dtb::kString) continue;
          const bool prompt = root.kids[0].text == "loading_press_button";
          const bool splash = root.kids[0].text == "splash_press_start";
          if (!prompt && !splash) continue;
          constexpr std::string_view matched_glyph = "<alt1>A</alt1>";
          const size_t at = root.kids[1].text.find(matched_glyph);
          if (at == std::string::npos ||
              root.kids[1].text.find(matched_glyph, at + matched_glyph.size()) != std::string::npos) {
            if (error) *error = prompt ? "loading prompt Confirm glyph changed" :
                                      "splash Start glyph changed";
            return false;
          }
          root.kids[1].text.replace(at, matched_glyph.size(),
                                    prompt ? "<alt1>\xC2\x81</alt1>" : "<alt1>\xC2\x80</alt1>");
          if (prompt) loading_prompt = true;
          else splash_start = true;
        }
        if (!loading_prompt || !splash_start) {
          if (error) *error = !loading_prompt ? "loading prompt locale key is missing" :
                                                     "splash Start locale key is missing";
          return false;
        }
        // Preserve the stock tip's live glyph if its authored override is unavailable.
        if (auto* powerup_tip = UniqueLocaleString(roots, loading::text::kPowerupTipToken)) {
          constexpr std::string_view stock_glyph = "<alt>X</alt>";
          const auto pos = powerup_tip->text.find(stock_glyph);
          if (pos != std::string::npos &&
              powerup_tip->text.find(stock_glyph, pos + stock_glyph.size()) == std::string::npos)
            powerup_tip->text.replace(pos, stock_glyph.size(), "<alt1>\xC2\x86</alt1>");
        }
        bool song_sort = false;
        for (auto& root : roots) {
          if (root.tag != ui::dtb::kArray || root.kids.size() < 2 ||
              root.kids[0].text != "song_sort_str" ||
              root.kids[1].tag != ui::dtb::kString) continue;
          constexpr std::string_view before = "<alt1>s</alt1>";
          const size_t at = root.kids[1].text.find(before);
          if (song_sort || at == std::string::npos ||
              root.kids[1].text.find(before, at + before.size()) != std::string::npos) {
            if (error) *error = "song sort label glyph changed";
            return false;
          }
          root.kids[1].text.replace(at, before.size(), "<alt1>\xC2\x85</alt1>");
          song_sort = true;
        }
        if (!song_sort) {
          if (error) *error = "song sort locale key is missing";
          return false;
        }
        struct HintText { const char* key; const char* before; const char* after; };
        constexpr std::array<HintText, 12> hint_text{{
            {"cal_audio_desc_pad", "<alt1>A</alt1>", "<alt1>\xC2\x81</alt1>"},
            {"cal_video_desc_pad", "<alt1>A</alt1>", "<alt1>\xC2\x81</alt1>"},
            {"error_return_button", "<alt1>A</alt1>", "<alt1>\xC2\x81</alt1>"},
            {"remedial_help_powerup", "<alt>X</alt>", "<alt1>\xC2\x86</alt1>"},
            {"active_description", "<alt>X</alt>", "<alt1>\xC2\x86</alt1>"},
            {"autoplay_desc", "<alt>X</alt>", "<alt1>\xC2\x86</alt1>"},
            {"grenade_desc", "<alt>X</alt>", "<alt1>\xC2\x86</alt1>"},
            {"jackpot_desc", "<alt>X</alt>", "<alt1>\xC2\x86</alt1>"},
            {"overdrive_desc", "<alt>X</alt>", "<alt1>\xC2\x86</alt1>"},
            {"plasma_desc", "<alt>X</alt>", "<alt1>\xC2\x86</alt1>"},
            {"ripple_desc", "<alt>X</alt>", "<alt1>\xC2\x86</alt1>"},
            {"press_start_to_continue", "START", "<alt1>\xC2\x8D</alt1>"}}};
        for (const auto& route : hint_text) {
          size_t found = 0;
          for (auto& root : roots) {
            if (root.tag != ui::dtb::kArray || root.kids.size() < 2 ||
                root.kids[0].text != route.key || root.kids[1].tag != ui::dtb::kString)
              continue;
            auto& value = root.kids[1].text;
            const std::string_view before = route.before;
            const auto at = value.find(before);
            if (at == std::string::npos ||
                value.find(before, at + before.size()) != std::string::npos) break;
            value.replace(at, before.size(), route.after);
            ++found;
          }
          if (found != 1) {
            if (error) *error = std::string("action hint locale entry changed: ") + route.key;
            return false;
          }
        }
        size_t account_link_variants = 0;
        for (auto& root : roots) {
          if (root.tag != ui::dtb::kArray || root.kids.size() < 2 ||
              root.kids[0].text != "link_facebook_email_entry" ||
              root.kids[1].tag != ui::dtb::kString) continue;
          auto& value = root.kids[1].text;
          constexpr std::string_view old_glyph = "<alt>A</alt>";
          const auto at = value.find(old_glyph);
          if (at == std::string::npos ||
              value.find(old_glyph, at + old_glyph.size()) != std::string::npos) break;
          value.replace(at, old_glyph.size(), "<alt1>\xC2\x81</alt1>");
          ++account_link_variants;
        }
        if (account_link_variants != 3) {
          if (error) *error = "account-link Confirm locale variants changed";
          return false;
        }
        for (const auto& [key, value] :
             std::array<std::pair<const char*, const char*>, 5>{{
                 {"rbbz_hint_first_note", "<alt1>\xC2\x87</alt1>"},
                 {"rbbz_hint_second_note", "<alt1>\xC2\x88</alt1>"},
                 {"rbbz_hint_move_right", "<alt1>\xC2\x89</alt1>"},
                 {"rbbz_hint_move_left", "<alt1>\xC2\x8B</alt1>"},
                 {"rbbz_hint_powerup", "<alt1>\xC2\x86</alt1>"}}}) {
          std::string why;
          if (!screen::AddLocaleEntry(&roots, key, value, &why)) {
            if (error) *error = "tutorial hint locale entry refused: " + why;
            return false;
          }
        }
      }
      if (portrait_interface || mobile_splash) {
        for (const auto& [key, value] : {
                 std::pair{"rbbz_rec_previous", std::string_view("<")},
                 std::pair{"rbbz_rec_next", std::string_view(">")},
                 std::pair{"rbbz_rec_position", std::string_view("%i / %i")},
                 std::pair{"rbbz_rec_empty", text("recomp.recommendations.empty")},
                 std::pair{"rbbz_powerup_overdrive", text("recomp.hud.overdrive")},
                 std::pair{"rbbz_powerup_note", text("recomp.powerup.note")},
                 std::pair{"rbbz_powerup_track", text("recomp.powerup.track")},
                 std::pair{"rbbz_results_save_screenshot", text("recomp.results.save_screenshot")},
                 std::pair{"rbbz_results_screenshot_saved", text("recomp.results.screenshot_saved")},
                 std::pair{"rbbz_powerup_details", text("recomp.powerup.details")}}) {
          std::string why;
          if (!screen::AddLocaleEntry(&roots, key, value, &why)) {
            if (error) *error = "portrait locale entry refused: " + why;
            return false;
          }
        }
        if (portrait_interface && !ReplaceRequiredLocaleValue(roots, "song_sort_str",
                                        text("recomp.library.sort_caption"))) {
          if (error) *error = "song sort locale entry changed";
          return false;
        }
      }
      for (const auto& [token, key] : {
               std::pair{"rbbz_discovery_scanning", "recomp.discovery.scanning"},
               std::pair{"rbbz_discovery_checking_files", "recomp.discovery.checking_files"},
               std::pair{"rbbz_discovery_scanning_count", "recomp.discovery.scanning_count"},
               std::pair{"rbbz_discovery_indexing", "recomp.discovery.indexing"},
               std::pair{"rbbz_discovery_enumerating", "recomp.discovery.enumerating"},
               std::pair{"rbbz_discovery_mounting", "recomp.discovery.mounting"},
               std::pair{"rbbz_discovery_finalizing", "recomp.discovery.finalizing"},
               std::pair{"rbbz_graphics_checking", "recomp.graphics.checking"},
               std::pair{"rbbz_graphics_preparing", "recomp.graphics.preparing"},
               std::pair{"rbbz_graphics_failed", "recomp.graphics.failed"},
               std::pair{"rbbz_graphics_failed_data", "recomp.graphics.failed_data"},
               std::pair{"rbbz_graphics_failed_cache", "recomp.graphics.failed_cache"},
               std::pair{"rbbz_graphics_retry", "recomp.graphics.retry"},
               std::pair{"rbbz_loading_retry", "recomp.loading.retry"},
               std::pair{"rbbz_calibration_next", "recomp.calibration.next"},
               std::pair{"rbbz_loading_continue", "recomp.loading.continue"},
               std::pair{"rbbz_graphics_ignore", "recomp.graphics.ignore"},
               std::pair{"rbbz_graphics_back", "recomp.graphics.skip"},
               std::pair{"rbbz_load_crashed", "recomp.loading.crashed"},
               std::pair{"rbbz_load_hidden_search_on", "recomp.loading.hidden_search_on"},
               std::pair{"rbbz_load_hidden_search_off", "recomp.loading.hidden_search_off"},
               std::pair{"rbbz_graphics_recovered", "recomp.graphics.recovered"},
               std::pair{"rbbz_load_timeout_30", "recomp.loading.timeout_30"},
               std::pair{"rbbz_load_timeout_60", "recomp.loading.timeout_60"}}) {
        std::string why;
        if (!screen::AddLocaleEntry(&roots, token, text(key), &why) &&
            why != "the locale already has that key") {
          if (error) *error = why;
          return false;
        }
      }
      for (const auto& [token, key] : {
               std::pair{"inline_help_update_game", "recomp.messages.update_game"},
               std::pair{"messages_update_open", "recomp.messages.open_releases"},
               std::pair{"messages_update_later", "recomp.messages.update_later"},
               std::pair{"messages_update_open_failed", "recomp.messages.releases_failed"}}) {
        std::string why;
        if (!screen::AddLocaleEntry(&roots, token, text(key), &why)) {
          if (error) *error = "Messages update locale entry refused: " + why;
          return false;
        }
      }
      SetRefreshRowLabel(&roots, refresh_row_active ||
                                  screen::CurrentMenuConfiguration().menu_refresh_trial, locale_id);
      if (!AddAudioLocale(&roots, locale_id, error)) return false;
      for (const auto& [token, key] : {
               std::pair{"search_for_song", "recomp.search.keyboard_title"},
               std::pair{"search_for_song_desc", "recomp.search.keyboard_description"}}) {
        std::string why;
        if (!screen::AddLocaleEntry(&roots, token, text(key), &why) &&
            why != "the locale already has that key") {
          if (error) *error = why;
          return false;
        }
      }
      {
        std::string why;
        screen::AddLocaleEntry(&roots, "rbbz_manage", text("recomp.library.manage"), &why);
        screen::AddLocaleEntry(&roots, "rbbz_manage_unavailable", text("recomp.library.manage"), &why);
        screen::AddLocaleEntry(&roots, "rbbz_manage_locale", locale_id, &why);
        screen::AddLocaleEntry(&roots, "rbbz_manage_cancel", text("recomp.store.cancel"), &why);
        screen::AddLocaleEntry(&roots, "rbbz_music_library_empty", text("recomp.library.empty"), &why);
        if (portrait_interface) {
          screen::AddLocaleEntry(&roots, "rbbz_manage_title", text("recomp.library.manage.header"), &why);
        }
      }
      if (download_prompt) {
        std::string locale_why;
        if (!screen::AddLocaleEntry(&roots, "rbbz_store_download_locale", locale_id, &locale_why) &&
            locale_why != "the locale already has that key") {
          if (error) *error = locale_why;
          return false;
        }
        for (const auto& [token, key] : std::array{
                 std::pair{"rbbz_store_downloads", "recomp.store.download.downloads"},
                 std::pair{"rbbz_store_download_history", "recomp.store.download.history"},
                 std::pair{"rbbz_store_download_history_short", "recomp.store.download.history_short"},
                 std::pair{"rbbz_store_download_back", "recomp.input.interface.back"},
                 std::pair{"rbbz_store_download_back_compact", "recomp.setup.back"},
                 std::pair{"rbbz_store_download_queue_empty", "recomp.store.download.queue_empty"},
                 std::pair{"rbbz_store_download_history_empty", "recomp.store.download.history_empty"},
                 std::pair{"rbbz_store_download_pause_all", "recomp.store.download.pause_all"},
                 std::pair{"rbbz_store_download_resume_all", "recomp.store.download.resume_all"},
                 std::pair{"rbbz_store_download_cancel_all", "recomp.store.download.cancel_all"},
                 std::pair{"rbbz_store_download_cancel_all_prompt", "recomp.store.download.cancel_all_prompt"},
                 std::pair{"rbbz_store_download_pause_one", "recomp.store.download.pause_one"},
                 std::pair{"rbbz_store_download_resume_one", "recomp.store.download.resume_one"},
                 std::pair{"rbbz_store_download_cancel_one", "recomp.store.download.cancel_one"},
                 std::pair{"rbbz_store_download_refresh_prompt", "recomp.store.download.refresh_prompt"},
                 std::pair{"rbbz_store_download_refresh", "recomp.store.download.refresh"},
                 std::pair{"rbbz_store_download_ignore", "recomp.store.download.ignore"}}) {
          std::string why;
          if (!screen::AddLocaleEntry(&roots, token, text(key), &why) &&
              why != "the locale already has that key") {
            if (error) *error = why;
            return false;
          }
        }
      }
      if (screen::CurrentMenuConfiguration().rhythmverse_row) {
        std::string why;
        if (!store::SetStoreHeading(&roots, store::kStoreHeadingText, &why)) {
          note("the store heading was refused: " + why);
        }
        // P5's button label. The button list is built from symbols (`insert_elem buttons 0
        // store_download_now`), and `component` resolves that symbol to a locale key of the same
        // name - retail's `store_download_again` row is spelled exactly like its own label key. So
        // the row this build inserts needs its key here, or it draws with no text at all.
        why.clear();
        if (!screen::AddLocaleEntry(&roots, "store_download_now", text("recomp.store.download"), &why) &&
            why != "the locale already has that key") {
          note("the Download label was refused: " + why);
        }
        screen::AddLocaleEntry(&roots, "store_delete_song", text("recomp.store.delete_song"), &why);
        if (portrait_interface) {
          screen::AddLocaleEntry(&roots, "rbbz_portrait_refresh", text("recomp.store.refresh"), &why);
          screen::AddLocaleEntry(&roots, "rbbz_portrait_close", text("recomp.store.close"), &why);
        }
        screen::AddLocaleEntry(&roots, "store_checking_library", text("recomp.store.checking_library"), &why);
        // P9-7's footer caption: the store's Start button now opens the Search Song Filter page, so
        // its inline help names that page instead of the scene's `inline_help_options`
        // (store_payload.h's `SetStoreFooterStart` writes the token on both store screens).
        why.clear();
        if (!screen::AddLocaleEntry(&roots, store::kFooterSearchFiltersToken,
                                    text("recomp.store.search_filters"), &why) &&
            why != "the locale already has that key") {
          note("the Search Filters footer label was refused: " + why);
        }
        // P9-10's failed-press sentence: the store row's case shows this in the main menu's own
        // error popup when the catalogue could not be reached (the same panel the store's download
        // modal borrows its resource from; this is that screen's own sentence).
        why.clear();
        if (!screen::AddLocaleEntry(&roots, screen::kStoreUnreachableKey,
                                    text("recomp.store.unreachable"), &why) &&
            why != "the locale already has that key") {
          note("the store-unreachable popup sentence was refused: " + why);
        }
        // Store search keeps its own caption when Ultimate supplies labels for library search.
        why.clear();
        if (!screen::AddLocaleEntry(&roots, store::kSearchKeyboardTitleToken,
                                    text("recomp.search.keyboard_title"), &why) &&
            why != "the locale already has that key") {
          note("the search keyboard's title was refused: " + why);
        }
        why.clear();
        if (!screen::AddLocaleEntry(&roots, store::kSearchKeyboardDescToken,
                                    text("recomp.search.keyboard_description"), &why) &&
            why != "the locale already has that key") {
          note("the search keyboard's description was refused: " + why);
        }
        for (const auto& [key, text] : {
                 std::pair{"rbbz_credit_charter", text("recomp.store.credit.charter")},
                 std::pair{"rbbz_credit_release", text("recomp.store.credit.release")},
                 std::pair{"rbbz_credit_downloads", text("recomp.store.credit.downloads")},
                 std::pair{"rbbz_download_no_job", text("recomp.store.download.no_job")},
                 std::pair{"rbbz_download_success_named", text("recomp.store.download.success_named")},
                 std::pair{"rbbz_store_delete_prompt", text("recomp.store.delete.confirm")},
                 std::pair{"rbbz_store_delete_actions", text("recomp.store.delete.actions")},
                 std::pair{"rbbz_store_refresh_prompt", text("recomp.store.delete.refresh_prompt")},
                 std::pair{"rbbz_store_refresh_actions", text("recomp.store.delete.refresh_actions")},
                 std::pair{"rbbz_store_delete_active", text("recomp.store.delete.active")},
                 std::pair{"rbbz_store_delete_wait", text("recomp.store.delete.wait")},
                 std::pair{"rbbz_store_delete_unavailable", text("recomp.store.delete.unavailable")},
                 std::pair{store::kSearchLoadingToken, text("recomp.store.search_loading")},
                 std::pair{store::kSearchCancelToken, text("recomp.store.press_cancel")},
                 std::pair{store::kSearchEmptyToken, text("recomp.store.search_empty")},
                 std::pair{store::kSearchFailedToken, text("recomp.store.search_failed")},
                 std::pair{store::kSearchShortToken, text("recomp.store.search_short")},
                 // P9-6's modal: the download popup's own sentences. The installed state composes
                 // its line from the offer, so it needs no entry here; P9-14 adds the prompt that
                 // state draws (A Refresh   B Close).
                 std::pair{store::kDownloadLoadingToken, text("recomp.store.download_loading")},
                 std::pair{store::kDownloadProgressToken, text("recomp.store.download_progress")},
                 std::pair{store::kDownloadCancelToken, text("recomp.store.press_cancel")},
                 std::pair{store::kDownloadCloseToken, text("recomp.store.press_close")},
                 std::pair{store::kDownloadRefreshToken, text("recomp.store.download_refresh")},
                 std::pair{store::kDownloadFailedToken, text("recomp.store.download_failed")}}) {
          why.clear();
          // error_general's alternate font uses the live action glyphs when
          // controller layouts are enabled. Retail A/B codes are blank there.
          std::string caption(text);
          if (screen::CurrentMenuConfiguration().controller_layout_enabled) {
            for (const auto& [before, after] : {
                     std::pair{"<alt1>A</alt1>", "<alt1>\xC2\x81</alt1>"},
                     std::pair{"<alt1>B</alt1>", "<alt1>\xC2\x82</alt1>"}}) {
              const auto at = caption.find(before);
              if (at != std::string::npos) caption.replace(at, std::string_view(before).size(), after);
            }
          }
          if (!screen::AddLocaleEntry(&roots, key, caption, &why) &&
              why != "the locale already has that key") {
            note("the search popup label was refused: " + why);
          }
        }
      }
      if (!screen::AddLocaleEntry(&roots, localization::kGuestLocaleToken, locale_id, error))
        return false;
      for (const auto& [key, text] : screen::Labels(locale_id)) {
        std::string why;
        if (!screen::AddLocaleEntry(&roots, key, text, &why) &&
            why != "the locale already has that key") {
          if (error) *error = why;
          return false;
        }
      }
      if (localize_ultimate &&
          (!AddUltimateLocale(roots, ultimate_locale, locale_id, rename_ultimate_settings, error) ||
           !AddUltimateLocale(roots, ultimate_sources, locale_id, rename_ultimate_settings, error)))
        return false;
      for (const auto& [token, catalog, touch_only] : loading::text::kTokenOverrides) {
        if (touch_only) continue;
        const auto authored = loading::text::Template(locale_id, catalog, loading::text::Mode::kDefault);
        const auto value = loading::text::Render(authored, {});
        if (!value || !ReplaceRequiredLocaleValue(roots, token, *value))
          note(locale + ": loading text override unavailable for " + std::string(token));
      }
      return true;
    })) return false;
  }
  // The recompilation project's credit line, added to the credits DTA the title loads. The
  // record is replaced under its own path in the generated archive, which the overlay prefers,
  // so neither the retail archive nor the Ultimate payload is touched. Which file is the
  // effective one is decided by what is installed: the Ultimate payload ships its own credits
  // DTA, while the base game's `config/gen/sync_keep.dtb` names the locale record.
  {
    std::vector<uint8_t> credits_bytes;
    std::vector<Node> credits_roots;
    ui::dtb::RootHeader credits_header;
    std::string probe;
    const bool ultimate_credits = read("ulti/gen/credits.dtb", &credits_bytes, &probe);
    const std::string credits_path =
        ultimate_credits ? "ulti/gen/credits.dtb" : "ui/locale/gen/locale_credits_keep.dtb";
    std::string why;
    if (ultimate_credits || read(credits_path, &credits_bytes, &why)) {
      if (!ui::dtb::Parse(credits_bytes.data(), credits_bytes.size(), &credits_roots,
                          &credits_header, &why)) {
        // Not fatal: a boot that cannot parse the credits DTA has bigger problems than the
        // project's credit line, and this payload is not the thing that should refuse it.
        credits_roots.clear();
      } else if (AddRecompilationCredits(&credits_roots, ultimate_credits, &why,
                                           localization::ActiveLocale())) {
        built[credits_path] = ui::dtb::Compile(credits_roots, credits_header);
      }
    }
  }
  // P2's local-server spike (RhythmVerse plan §5/P2): with a root configured, the retail
  // store's netcache definition is rewritten to fetch its metadata from a local (host-file)
  // server (src/store/store_payload.h). Not fatal in either direction: a boot that cannot read or
  // rewrite the record keeps the retail server, which is exactly the behaviour every ordinary
  // boot has, and the reason is reported by the caller's log.
  const std::string& local_store_root = screen::CurrentMenuConfiguration().store_local_server_root;
  if (!local_store_root.empty()) {
    std::vector<uint8_t> store_bytes;
    std::vector<Node> store_roots;
    ui::dtb::RootHeader store_header;
    std::string why;
    if (read("config/gen/store.dtb", &store_bytes, &why) &&
        ui::dtb::Parse(store_bytes.data(), store_bytes.size(), &store_roots, &store_header,
                       &why) &&
        store::PointNetcacheAtLocalServer(&store_roots, local_store_root, &why)) {
      built["config/gen/store.dtb"] = ui::dtb::Compile(store_roots, store_header);
    } else {
      note("the store's local-server rewrite was refused: " + why);
    }
    // The manager is created once, at boot, from a definition it looks up in the engine's syscfg
    // (`{net_cache_mgr init {find syscfg store netcache_init}}`). That lookup is unmeasured, so the
    // same switch also hands the manager the record's own rewritten definition — the shipped
    // shape by construction, not a literal that guesses what the native manager reads.
    const ui::dtb::Node* definition = store::FindNetcacheInit(store_roots);
    std::vector<uint8_t> ui_bytes;
    std::vector<Node> ui_roots;
    ui::dtb::RootHeader ui_header;
    std::string ui_why;
    if (definition != nullptr && read("ui/gen/ui.dtb", &ui_bytes, &ui_why) &&
        ui::dtb::Parse(ui_bytes.data(), ui_bytes.size(), &ui_roots, &ui_header, &ui_why) &&
        store::PointUiNetcacheAtLocalServer(&ui_roots, *definition, &ui_why)) {
      built["ui/gen/ui.dtb"] = ui::dtb::Compile(ui_roots, ui_header);
    } else {
      if (definition == nullptr) ui_why = "the store record carries no netcache_init";
      note("the store's netcache-init rewrite was refused: " + ui_why);
    }
  }
  // Independently enabled tabs share one cyclic route and one header appearance.
  const auto& menu_config = screen::CurrentMenuConfiguration();
  const bool mobile_songs = menu_config.DynamicWindowLayout();
  ui::input_font::MobileSongSceneGroups mobile_song_groups;
  if (mobile_songs) {
    namespace font = ui::input_font;
    std::vector<uint8_t> source, buttons, scene;
    if (!read(font::kSongSelectRecord, &source, error) || !read(font::kListRecord, &buttons, error) ||
        !font::PrepareMobileSongs(source, buttons, menu_config.portrait_aspect, &scene, &mobile_song_groups, error) ||
        !font::PreparePortraitCanvas(scene, &built[font::kSongSelectRecord], error)) return false;
    if (!portrait_interface) {
      // The shared song panel can enter portrait during a landscape launch.
      // Its new list resources must be in the mounted archive from boot.
      for (const bool grouped : {true, false}) {
        if (!read(grouped ? "ui/resource/lists/gen/list_mysongs.milo_xbox" :
                            "ui/resource/lists/gen/list_popup.milo_xbox", &source, error) ||
            !font::PreparePortraitSongList(source, buttons, grouped,
                &built[grouped ? font::kPortraitSongListRecord : font::kPortraitSongSearchRecord], error))
          return false;
      }
    }
  }
  const auto management_portrait = portrait_interface ? std::optional{menu_config.portrait_aspect} : std::nullopt;
  bool song_management_available = false;
  {
    std::vector<uint8_t> source, scene, card_source, picture, card;
    std::vector<uint8_t> buttons, list_source, list;
    std::string why;
    const auto aspect = menu_config.portrait_aspect;
    const bool portrait_ready = read(ui::input_font::kListRecord, &buttons, &why) &&
        (!portrait_interface ||
         (read("ui/resource/lists/gen/list_store_songpage.milo_xbox", &list_source, &why) &&
         ui::input_font::PreparePortraitStoreList(list_source, buttons, "info", &list, &why)));
    if (portrait_ready && read(ui::song_management::kSceneSource, &source, &why) &&
        (portrait_interface ? ui::input_font::PreparePortraitSongManagement(source, buttons, aspect, &scene, &why)
                            : ui::input_font::PrepareSongManagement(source, buttons, &scene, &why)) &&
        read(ui::song_management::kCardSceneSource, &card_source, &why) &&
        read(ui::song_management::kCardPictureSource, &picture, &why) &&
        ui::input_font::PrepareSongManagementCard(card_source, picture, &card, &why,
                                                  portrait_interface ? &buttons : nullptr, aspect)) {
      built[ui::song_management::kSceneRecord] = std::move(scene);
      built[ui::song_management::kCardSceneRecord] = std::move(card);
      if (portrait_interface) built[ui::song_management::kPortraitListRecord] = std::move(list);
      song_management_available = true;
    } else {
      note("the song management scene could not be prepared: " + why);
    }
  }
  const bool four_by_three = menu_config.four_by_three;
  const LibraryHeaderOptions headers{menu_config.rhythmverse_row && !menu_config.rhythmverse_hidden_at_boot,
                                     menu_config.show_messages,
                                     menu_config.show_recommendations};
  if (!edit("ui/background/gen/background.dtb", [&](auto& roots) {
        if (!(menu_config.menu_refresh_trial
            ? ConfigureLibraryHeaderRuntimeBar(&roots, error)
            : ConfigureLibraryHeaderBar(&roots, headers, error))) return false;
        if (four_by_three && !FitFourByThreeHeader(&roots, error)) return false;
        if (download_prompt) PollDownloadPrompt(&roots, "background_panel");
        if (mobile_songs) return FitMobileLibraryHeader(&roots, menu_config.portrait_aspect, error);
        return !portrait_interface || FitPortraitLibraryHeader(&roots, menu_config.portrait_aspect, error);
      })) return false;
  if (!edit("ui/gen/transition_screens.dtb", [&](auto& roots) {
        if (!ConfigureLibraryHeaderAnimations(&roots, error)) return false;
        if (download_prompt) RouteDownloadPromptFromHeader(roots);
        return true;
      })) return false;
  for (const auto& [path, tab] : std::array<std::pair<const char*, LibraryHeader>, 4>{{
      {"ui/song_select/gen/song_select.dtb", LibraryHeader::kSongs},
      {"ui/store/gen/store.dtb", LibraryHeader::kStore},
      {"ui/inbox/gen/inbox.dtb", LibraryHeader::kMessages},
      {"ui/recommendations/gen/recommendations.dtb", LibraryHeader::kRecommendations}}}) {
    if (!edit(path, [&](auto& roots) {
          if (!(menu_config.menu_refresh_trial
              ? RouteLibraryHeaderRuntimeNavigation(&roots, tab, error)
              : RouteLibraryHeaderNavigation(&roots, tab, headers, error))) return false;
          if (tab == LibraryHeader::kMessages &&
              !ConfigureMessagesUpdateInbox(&roots, error)) return false;
          if (tab == LibraryHeader::kMessages && mobile_songs &&
              !AddMobilePauseLayout(&roots, menu_config.portrait_aspect, true, error, true)) return false;
          if (tab == LibraryHeader::kSongs) {
            // The portrait rewrite updates the title's selection branch before the
            // library routes wrap that branch with refresh and launch guards.
            if ((portrait_interface || mobile_songs) && !AddPortraitSongsLayout(
                &roots, menu_config.portrait_aspect, error, mobile_songs ? &mobile_song_groups : nullptr)) return false;
            std::string why;
            if (!ui::song_management::AddLibraryRoutes(&roots, song_management_available, &why,
                                                       management_portrait, mobile_songs))
              note("the My Songs management route was refused: " + why);
            else if (song_management_available && four_by_three &&
                     !FitFourByThreePanel(&roots, ui::song_management::kLibraryPanel, error))
              return false;
          }
          if (!four_by_three) return true;
          if (tab == LibraryHeader::kStore) {
            for (std::string_view panel : {"store_menu_panel", "store_banner_panel",
                                           "store_browser_panel", "store_details_panel"})
              if (!FitFourByThreePanel(&roots, panel, error)) return false;
            return true;
          }
          const std::string_view panel = tab == LibraryHeader::kSongs ? "song_select_panel" :
              tab == LibraryHeader::kMessages ? "inbox_panel" : "recommendation_panel";
          return FitFourByThreePanel(&roots, panel, error);
        })) return false;
  }
  installed_routes.headers = menu_config.menu_refresh_trial;
  // Prepare the native store records for the first live enable, including on an Off boot:
  //
  //   * `store.dtb` - the commerce bypass (the panel starts its first request only from its own
  //     `on_init_commerce_success`, which offline never fires), the price footer retail shows on the
  //     Xbox branch of the panel's `enter` (§2.12), and P4's Search row (the gate that opens the
  //     authored keys while no answer is waiting).
  //   * `store_info.dtb` - the details page's two cost labels.
  //
  // Both are refusals-not-errors: a boot that cannot read a record keeps retail's behaviour and
  // the reason is reported. The P2 spike's netcache rewrite above stays gated on its own cvar and
  // is independent of these.
  if (screen::CurrentMenuConfiguration().rhythmverse_row) {
    ui::input_font::MobileSceneGroups mobile_queue_groups;
    {
      std::vector<uint8_t> popup, info, buttons, list;
      const float aspect = menu_config.portrait_aspect;
      if (!read("ui/error/gen/error_general.milo_xbox", &popup, error) ||
          !read("ui/store/gen/store_info.milo_xbox", &info, error) ||
          !read(ui::input_font::kListRecord, &buttons, error) ||
          !read("ui/resource/lists/gen/list_store_songpage.milo_xbox", &list, error))
        return false;
      if (mobile_splash) {
        if (!ui::input_font::PrepareMobileDownloadQueue(popup, info, buttons, aspect,
              &built[store::kDownloadQueueScene], &mobile_queue_groups, error) ||
            !ui::input_font::PrepareDownloadQueueList(list, false, &built[store::kDownloadQueueList], error) ||
            !ui::input_font::PrepareDownloadQueueList(list, true, &built[store::kCompactDownloadQueueList], error))
          return false;
      } else if (!ui::input_font::PrepareDownloadQueue(popup, info, buttons, portrait_interface, aspect,
                     &built[store::kDownloadQueueScene], error) ||
                 !ui::input_font::PrepareDownloadQueueList(list, portrait_interface,
                                                          &built[store::kDownloadQueueList], error)) {
        return false;
      }
    }
    std::vector<uint8_t> store_ui_bytes;
    std::vector<Node> store_ui_roots;
    ui::dtb::RootHeader store_ui_header;
    std::string store_ui_why;
    // Carry the hidden-header navigation edit into the RhythmVerse edits below.
    const auto header_record = built.find("ui/store/gen/store.dtb");
    const bool have_store = header_record != built.end();
    if (have_store) store_ui_bytes = header_record->second;
    if ((have_store || read("ui/store/gen/store.dtb", &store_ui_bytes, &store_ui_why)) &&
        ui::dtb::Parse(store_ui_bytes.data(), store_ui_bytes.size(), &store_ui_roots,
                       &store_ui_header, &store_ui_why)) {
      std::string why;
      if (!store::AddStoreEntryBypass(&store_ui_roots, &why)) {
        note("the store's commerce-bypass edit was refused: " + why);
      }
      why.clear();
      if (!store::HideStorePriceChrome(&store_ui_roots, &why)) {
        note("hiding the store's price footer was refused: " + why);
      }
      why.clear();
      // The details panel's `get_data (rank <part>)` is a two-component path the offer walk cannot
      // resolve (store_payload.h), so its loop reads the record's own `diff_<part>` tiers.
      if (!store::UnrollOfferDifficulty(&store_ui_roots, &why)) {
        note("unrolling the details panel's difficulty read was refused: " + why);
      }
      why.clear();
      // The details panel's own `art_loaded` message never fires for our synchronous delivery, so
      // the material is linked right after `load_art` returns (store_payload.h).
      if (!store::LinkAlbumArt(&store_ui_roots, &why)) {
        note("linking the details page's album art was refused: " + why);
      }
      // P4's entry from the store, re-pointed by P9-11 at the title's own keyboard: the front
      // menu's Search row opens the keyboard while no answer is waiting, and asks for the search
      // page (which the serving policy answers with the accepted answer) once one is. The row's
      // index is the one the front menu writer puts it at, so the DTA gate and the served record
      // cannot disagree. Both halves are screen methods the same edit adds (store_payload.h).
      why.clear();
      if (!store::AddSearchKeyboard(&store_ui_roots, &why)) {
        note("adding the store's search keyboard was refused: " + why);
      }
      why.clear();
      if (!store::RouteSearchRowToKeyboard(&store_ui_roots, store::kSearchMenuRow,
                                           store::kSearchKeyboardMethod, &why)) {
        note("routing the store's Search row to the keyboard was refused: " + why);
      }
      why.clear();
      if (!store::AddDownloadQueue(&store_ui_roots, &why, portrait_interface, four_by_three, mobile_splash)) {
        if (error) *error = "the Downloads panel could not be authored: " + why;
        return false;
      }
      if (mobile_splash && !AddMobileStorePanelLayout(&store_ui_roots, store::kDownloadQueuePanel, "queue",
                                                   mobile_queue_groups, menu_config.portrait_aspect, error))
        return false;
      // P9-7: the store's Start button opens the Search Song Filter page, and Back from there
      // returns to the store front menu - the shipped case's own back target, re-pointed at a page
      // whose Back reads its current screen (store_payload.h).
      why.clear();
      if (!store::RouteStoreStartToFilter(&store_ui_roots, screen::kRhythmVerseFilterScreen, &why)) {
        note("routing the store's Start button to the filter page was refused: " + why);
      }
      // P9-7/P9-8: the store's own footer. Start reads SEARCH FILTERS (it now opens that page), and
      // Y's caption goes - the front menu's option case opens a trial upsell or a marquee offer we
      // never serve, and the browser's opens a shortcut list our provider never supplies.
      why.clear();
      if (!store::SetStoreFooterStart(&store_ui_roots, store::kFooterSearchFiltersToken, &why)) {
        note("the store's Start footer caption was refused: " + why);
      }
      why.clear();
      if (!store::ClearStoreFooterOption(&store_ui_roots, &why)) {
        note("hiding the store's View Item caption was refused: " + why);
      }
      built["ui/store/gen/store.dtb"] = ui::dtb::Compile(store_ui_roots, store_ui_header);
    } else {
      note("the store's screen record could not be read: " + store_ui_why);
    }
    std::vector<uint8_t> info_bytes;
    std::vector<Node> info_roots;
    ui::dtb::RootHeader info_header;
    std::string info_why;
    if (read("ui/store/gen/store_info.dtb", &info_bytes, &info_why) &&
        ui::dtb::Parse(info_bytes.data(), info_bytes.size(), &info_roots, &info_header,
                       &info_why)) {
      std::string why;
      if (!store::HideStoreInfoPriceChrome(&info_roots, &why)) {
        note("hiding the details page's price was refused: " + why);
      }
      // P9-13: the box that carries the Download / Cancel rows carries the custom's own credit
      // block. It runs **after** the price-chrome transform, because it re-shows `cost.lbl` -
      // the scene's last free row - and the price transform's hides have to be the earlier
      // statements (store_payload.h).
      why.clear();
      if (!store::ShowOfferCredits(&info_roots, &why)) {
        note("writing the details page's credit block was refused: " + why);
      }
      why.clear();
      if (!store::AlwaysShowOfferDetails(&info_roots, &why)) {
        note("opening the details page for a free offer was refused: " + why);
      }
      why.clear();
      if (!store::HidePreviewButton(&info_roots, &why)) {
        note("hiding the details page's preview row was refused: " + why);
      }
      why.clear();
      // `refresh_buttons` gates the Downloaded row on the offer's *native* `is_purchased`, which a
      // data-only custom never has, so the gate is redirected to the record's own key
      // (store_payload.h).
      if (!store::UseDataForDownloadedRow(&info_roots, &why)) {
        note("redirecting the details page's Downloaded row was refused: " + why);
      }
      why.clear();
      // The native `set_offer` enumeration reports an error for a served offer, so the browser's A
      // press populates the details screen directly (store_payload.h).
      if (!store::ShowOfferDetailsDirectly(&info_roots, &why)) {
        note("the details page's direct route was refused: " + why);
      }
      why.clear();
      // P5's row (store_payload.h): a free custom is never purchasable, so the page a served offer
      // opens would carry Exit alone - this inserts the Download row, and then rewrites its press
      // to reach the download worker through the request channel instead of the commerce object.
      if (!store::AddDownloadButton(&info_roots, &why)) {
        note("adding the details page's Download row was refused: " + why);
      }
      why.clear();
      if (!store::RouteDownloadButtons(&info_roots, &why, true)) {
        note("routing the details page's Download rows was refused: " + why);
      }
      why.clear();
      if (!store::AddLibraryManagement(&info_roots, &why, song_management_available,
                                       management_portrait, mobile_splash)) {
        note("adding the details page's library management was refused: " + why);
      } else if (song_management_available && four_by_three &&
                 !FitFourByThreePanel(&info_roots, ui::song_management::kStorePanel, &why)) {
        note("fitting the store's management panel was refused: " + why);
      }
      // P9-8: the details page's Y caption goes too - its option case only opens a recommendation,
      // and this build never shows the recommendation band (store_payload.h).
      why.clear();
      if (!store::ClearDetailsFooterOption(&info_roots, &why)) {
        note("hiding the details page's View Item caption was refused: " + why);
      }
      built["ui/store/gen/store_info.dtb"] = ui::dtb::Compile(info_roots, info_header);
    } else {
      note("the store's details record could not be read: " + info_why);
    }
  }
  if (!read(screen::kSceneSourceRecord, &built[screen::kSceneRecord], error)) return false;
  if (portrait_interface || mobile_splash) {
    std::vector<uint8_t> buttons, scene, tutorials_scene;
    const auto aspect = screen::CurrentMenuConfiguration().portrait_aspect;
    if (!read(ui::input_font::kListRecord, &buttons, error) ||
        !ui::input_font::PreparePortraitSettings(built[screen::kSceneRecord], buttons,
            aspect, &scene, error) ||
        !ui::input_font::PreparePortraitSettings(built[screen::kSceneRecord], buttons,
            aspect, &tutorials_scene, error, "tutorial") ||
        !edit("ui/tutorials/gen/tutorials.dtb", [&](auto& roots) {
          auto* file = PanelMethod(&roots, "tutorials_panel", "file");
          if (!file || file->kids.size() != 2 || file->kids[1].text != "tutorials.milo") {
            if (error) *error = "tutorials panel scene changed";
            return false;
          }
          file->kids[1].text = "../options_menu/settings_tutorials.milo";
          if (mobile_splash) {
            auto* enter = PanelMethod(&roots, "tutorials_panel", "enter");
            if (!enter) return false;
            enter->kids.push_back(Node::Command({Node::Symbol("header.lbl"), Node::Symbol("set"),
                                                 Node::Symbol("text_token"), Node::Symbol("tutorial")}));
          }
          return true;
        })) return false;
    if (mobile_splash) {
      std::vector<uint8_t> stock = built[screen::kSceneRecord];
      if (!font::PrepareMobileScene(stock, scene, &scene,
              &mobile_panel_layouts["settings_menu.milo"], error) ||
          !font::PrepareMobileScene(stock, tutorials_scene, &tutorials_scene,
              &mobile_panel_layouts["settings_tutorials.milo"], error)) return false;
      mobile_panel_layouts["settings_menu_pause.milo"] = mobile_panel_layouts.at("settings_menu.milo");
    }
    built[screen::kSceneRecord] = std::move(scene);
    built["ui/options_menu/gen/settings_tutorials.milo_xbox"] = std::move(tutorials_scene);
  }
  built[screen::kPauseSceneRecord] = built[screen::kSceneRecord];
  {
    constexpr char audio_path[] = "ui/av_options/gen/av_options.milo_xbox";
    constexpr char scale_path[] = "ui/av_options/gen/settings_scale.milo_xbox";
    std::vector<uint8_t> buttons, source, audio;
    const auto& menu = screen::CurrentMenuConfiguration();
    const auto aspect = menu.portrait_aspect;
    const bool four_stop_wheel = menu.render_scales_in_display;
    if (!read(audio_path, &source, error) ||
        ((portrait_interface || mobile_splash) && !read(font::kListRecord, &buttons, error)) ||
        !font::PrepareAudioScene(source, buttons, aspect, portrait_interface && !mobile_splash, &audio, error))
      return false;
    std::vector<uint8_t> compact_audio;
    if (mobile_splash && !font::PrepareAudioScene(source, buttons, aspect, true, &compact_audio, error))
      return false;
    if (!menu.mobile_video_modes) {
      if (!ui::input_font::PrepareRenderScaleScene(audio, aspect, portrait_interface && !mobile_splash, four_stop_wheel,
                                                  &built[scale_path], error)) return false;
      if (mobile_splash) {
        std::vector<uint8_t> compact_scale;
        if (!font::PrepareRenderScaleScene(compact_audio, aspect, true, four_stop_wheel,
                                          &compact_scale, error) ||
            !font::PrepareMobileScene(built.at(scale_path), compact_scale, &built.at(scale_path),
                                      &mobile_panel_layouts["settings_scale.milo"], error)) return false;
        mobile_panel_layouts["settings_scale_pause.milo"] = mobile_panel_layouts.at("settings_scale.milo");
      }
      built["ui/av_options/gen/settings_scale_pause.milo_xbox"] = built[scale_path];
    }
    if (mobile_splash && !font::PrepareMobileScene(audio, compact_audio, &audio,
                            &mobile_panel_layouts["av_options.milo"], error)) return false;
    built[audio_path] = std::move(audio);
    if (four_stop_wheel &&
        (!read(ui::input_font::kFourStopWheelSource, &source, error) ||
         !ui::input_font::PrepareFourStopWheel(source,
             &built[ui::input_font::kFourStopWheelRecord], error))) return false;

    if (portrait_interface || mobile_splash) {
      constexpr char credits_path[] = "ui/credits/gen/credits.milo_xbox";
      constexpr char credits_list_path[] = "ui/resource/lists/gen/list_credits.milo_xbox";
      std::vector<uint8_t> compact;
      if (!read(credits_path, &source, error) ||
          !font::PreparePortraitCredits(source, buttons, aspect, &compact, error)) return false;
      if (mobile_splash) {
        if (!font::PrepareMobileScene(source, compact, &built[credits_path],
                                      &mobile_panel_layouts["credits.milo"], error)) return false;
      } else {
        built[credits_path] = std::move(compact);
      }
      const char* target = mobile_splash ?
          "ui/resource/lists/gen/list_mobile_credits_portrait.milo_xbox" : credits_list_path;
      if (!read(credits_list_path, &source, error) ||
          !font::PreparePortraitCreditsList(source, aspect, &built[target], error)) return false;
    }
  }
  {
    // Size the guest heap before the title creates it. This is the direct
    // remedy for a large texture request that fails against a fragmented
    // free list after repeated screen loads.
    std::vector<uint8_t> mem_bytes;
    std::vector<Node> mem_roots;
    ui::dtb::RootHeader mem_header;
    std::string why;
    if (read("config/gen/mem.dtb", &mem_bytes, &why) &&
        ui::dtb::Parse(mem_bytes.data(), mem_bytes.size(), &mem_roots, &mem_header, &why) &&
        RaiseXboxMainHeap(&mem_roots, kXboxMainHeapBytes, &why)) {
      built["config/gen/mem.dtb"] = ui::dtb::Compile(mem_roots, mem_header);
    } else {
      note("the guest heap size was left unchanged: " + why);
    }
  }
  const bool touch_hud =
#if defined(RB_BLITZ_IOS) || defined(RB_BLITZ_ANDROID)
      true;
#elif defined(RB_BLITZ_TOUCH_HUD)
      rb_blitz::input::touch::PreviewEnabled();
#else
      false;
#endif
  if (!edit("ui/gen/game.dtb", [&](auto& roots) {
        if (!RefreshPauseMenuOnEntry(&roots, error)) return false;
        if ((portrait_hud || mobile_splash) &&
            !AddGameplayHudLabelLayout(&roots, mobile_splash, error)) return false;
#if defined(RB_BLITZ_IOS) || defined(RB_BLITZ_TOUCH_HUD)
        if (touch_hud && !AddTouchHudAnimation(&roots, error)) return false;
#if defined(RB_BLITZ_IOS) || defined(RB_BLITZ_ANDROID)
        return AddIOSAutoPause(&roots, error);
#else
        return true;
#endif
#else
        return true;
#endif
      })) return false;
  if (portrait_hud || touch_hud || mobile_splash) {
    namespace font = ui::input_font;
    std::vector<uint8_t> source, buttons;
    if (!read(font::kHudRecord, &source, error) ||
        !read(font::kListRecord, &buttons, error) ||
        (touch_hud && !font::PrepareTouchGameplayHud(source, &source, error)) ||
        !font::PrepareTutorialDialog(source, buttons, &built[font::kHudRecord], error))
      return false;
  }
  {
    std::vector<uint8_t> original;
    std::vector<uint8_t> prepared;
    std::vector<uint8_t> bc3;
    std::string why;
    if (read(ui::input_font::kSceneRecord, &original, &why)) {
      if (ui::input_font::PrepareScene(original, &prepared, &bc3, &why)) {
        std::vector<uint8_t> button_source;
        if (!read(ui::input_font::kButtonSceneRecord, &button_source, &why) ||
            !ui::input_font::PrepareOriginalButtons(button_source, &why)) {
          if (error) *error = "retail button sheet preparation was refused: " + why;
          return false;
        }
        if (screen::CurrentMenuConfiguration().controller_layout_enabled) {
          std::vector<uint8_t> controller_source;
          if (!read(ui::input_font::kControllerSceneRecord, &controller_source, &why) ||
              !ui::input_font::PrepareRetailPsPads(controller_source, &why))
            note("retail PS pad cache unavailable: " + why);
        }
        std::vector<uint8_t> list_source, list;
        if (!read(ui::input_font::kListRecord, &list_source, &why) ||
            !ui::input_font::PrepareList(list_source, &list, &why)) {
          if (error) *error = "input image label preparation was refused: " + why;
          return false;
        }
        std::vector<uint8_t> help_source, help, hint_font;
        if (!ui::input_font::PrepareHintScene(prepared, &hint_font, &why)) {
          if (error) *error = "inline help icon font preparation was refused: " + why;
          return false;
        }
        if (!read(ui::input_font::kInlineHelpRecord, &help_source, &why) ||
            !ui::input_font::PrepareInlineHelp(help_source, &help, &why)) {
          if (error) *error = "inline help image font preparation was refused: " + why;
          return false;
        }
        built[ui::input_font::kIconSceneRecord] = std::move(prepared);
        built[ui::input_font::kHintSceneRecord] = std::move(hint_font);
        built[ui::input_font::kListRecord] = std::move(list);
        built[ui::input_font::kInlineHelpRecord] = std::move(help);
        if (screen::CurrentMenuConfiguration().controller_layout_enabled) {
          std::vector<uint8_t> loading_source, loading;
          if (!read(ui::input_font::kLoadingRecord, &loading_source, &why) ||
              !ui::input_font::PrepareLoading(loading_source, &loading, &why)) {
            if (error) *error = "loading prompt icon font preparation was refused: " + why;
            return false;
          }
          built[ui::input_font::kLoadingRecord] = std::move(loading);
          std::vector<uint8_t> splash_source, splash;
          if (!read(ui::input_font::kSplashRecord, &splash_source, &why) ||
              !ui::input_font::PrepareSplash(splash_source, &splash, &why)) {
            if (error) *error = "splash Start icon font preparation was refused: " + why;
            return false;
          }
          built[ui::input_font::kSplashRecord] = std::move(splash);
          std::vector<uint8_t> song_select_source, song_select;
          if (const auto existing = built.find(ui::input_font::kSongSelectRecord);
              existing != built.end()) {
            song_select_source = existing->second;
          } else if (!read(ui::input_font::kSongSelectRecord, &song_select_source, &why)) {
            if (error) *error = "song sort icon font source was refused: " + why;
            return false;
          }
          if (
              !ui::input_font::PrepareSongSelect(song_select_source, &song_select, &why)) {
            if (error) *error = "song sort icon font preparation was refused: " + why;
            return false;
          }
          built[ui::input_font::kSongSelectRecord] = std::move(song_select);
          auto prepare_hint_scene = [&](const char* path, auto prepare) {
            std::vector<uint8_t> source, generated;
            const auto existing = built.find(path);
            const bool have_source = existing != built.end();
            if (have_source) source = existing->second;
            if ((!have_source && !read(path, &source, &why)) ||
                !prepare(source, &generated, &why)) {
              if (error) *error = std::string("action hint scene preparation was refused: ") +
                                  path + ": " + why;
              return false;
            }
            built[path] = std::move(generated);
            return true;
          };
          if (!prepare_hint_scene(ui::input_font::kCalibrationRecord,
                                  ui::input_font::PrepareCalibration) ||
              !prepare_hint_scene(ui::input_font::kHudRecord,
                                  ui::input_font::PrepareHudHints) ||
              !prepare_hint_scene(ui::input_font::kPowerupSelectRecord,
                                  ui::input_font::PreparePowerupSelect) ||
              !prepare_hint_scene(ui::input_font::kErrorReturnRecord,
                                  ui::input_font::PrepareErrorReturn) ||
              !prepare_hint_scene(ui::input_font::kAccountLinkRecord,
                                  ui::input_font::PrepareAccountLink)) return false;
        }
      } else {
        note("input image font preparation was refused: " + why);
      }
    } else {
      note("input image font is unavailable: " + why);
    }
  }
  std::string initial_loading_tip;
  if (mobile_splash || portrait_interface || loading::kHiddenTips.size() != 0) {
    if (!edit("ui/loading/gen/loading.dtb", [&](auto& roots) {
          if (loading::kHiddenTips.size() != 0 &&
              !FilterLoadingTipPool(roots, &initial_loading_tip, error)) return false;
          if (mobile_splash) return AddMobileStartupLayout(&roots, "loading_panel", error);
          return !portrait_interface || AddPortraitLoadingLayout(&roots, true,
              screen::CurrentMenuConfiguration().portrait_aspect, error);
        })) return false;
  }
  if (portrait_interface || mobile_splash) {
    if (!edit("ui/startup/gen/autosave_icon_startup.dtb", [&](auto& roots) {
          if (mobile_splash) return AddMobileStartupLayout(&roots, "autosave_warning_panel", error);
          return AddPortraitAutosaveLayout(&roots, error,
              screen::CurrentMenuConfiguration().portrait_aspect);
        })) return false;
  }
  if (portrait_interface || mobile_songs) {
    namespace font = ui::input_font;
    const auto aspect = menu_config.portrait_aspect;
    std::vector<uint8_t> source, buttons, background, scene;
    font::MobileSceneGroups inbox_groups, recommendation_groups;
    const auto compose = [&](const char* path, const auto& transform) {
      const auto found = built.find(path);
      if (found == built.end()) {
        if (error) *error = "library routing record missing: " + std::string(path);
        return false;
      }
      std::vector<Node> roots;
      ui::dtb::RootHeader header;
      const auto& record = found->second;
      if (!ui::dtb::Parse(record.data(), record.size(), &roots, &header, error) || !transform(roots))
        return false;
      found->second = ui::dtb::Compile(roots, header);
      return true;
    };
    if (!read(font::kListRecord, &buttons, error) ||
        !read(font::kMessagesRecord, &source, error) ||
        !(mobile_songs ? font::PrepareMobileMessages(source, buttons, aspect, &scene, &inbox_groups, error)
                       : font::PreparePortraitMessages(source, buttons, aspect, &scene, error))) return false;
    built[font::kMessagesRecord] = std::move(scene);
    if (!compose("ui/inbox/gen/inbox.dtb", [&](auto& roots) {
          return AddPortraitMessagesLayout(&roots, aspect, error, mobile_songs) &&
                 (!mobile_songs || AddMobileHubLayout(&roots, aspect, true, inbox_groups, error));
        })) return false;
    if (!read("ui/resource/lists/gen/list_inbox.milo_xbox", &source, error) ||
        !font::PreparePortraitMessagesList(source, buttons, aspect, &scene, error)) return false;
    built[font::kPortraitMessagesListRecord] = std::move(scene);
    if (!read("ui/background/gen/background.milo_xbox", &background, error) ||
        !read(font::kRecommendationsRecord, &source, error) ||
        !(mobile_songs ? font::PrepareMobileRecommendations(source, buttons, background, aspect, &scene,
                                                            &recommendation_groups, error)
                       : font::PreparePortraitRecommendations(source, buttons, background, aspect, &scene, error)))
      return false;
    built[font::kRecommendationsRecord] = std::move(scene);
    if (!compose("ui/recommendations/gen/recommendations.dtb", [&](auto& roots) {
          return AddPortraitRecommendationsLayout(&roots, aspect, error, mobile_songs) &&
                 (!mobile_songs || AddMobileHubLayout(&roots, aspect, false, recommendation_groups, error));
        })) return false;
    if (!read("ui/resource/lists/gen/list_recommendations_albums.milo_xbox", &source, error) ||
        !font::PreparePortraitRecommendationList(source, aspect, &scene, error)) return false;
    built[font::kPortraitRecommendationListRecord] = std::move(scene);
    if (!read("ui/resource/lists/gen/list_home_lb.milo_xbox", &source, error) ||
        !font::PreparePortraitRecommendationLeaderboard(source, aspect, &scene, error)) return false;
    built[font::kPortraitRecommendationLeaderboardRecord] = std::move(scene);
  }
  if (mobile_splash && menu_config.rhythmverse_row) {
    namespace font = ui::input_font;
    std::vector<uint8_t> source, buttons;
    if (!read(font::kListRecord, &buttons, error)) return false;
    std::map<std::string_view, font::MobileSceneGroups> groups;
    for (const auto kind : {"menu", "browser", "details", "info", "chrome", "dialog"}) {
      const bool dialog = std::string_view(kind) == "dialog";
      const auto path = dialog ? std::string("ui/error/gen/error_general.milo_xbox") :
          std::string_view(kind) == "chrome" ? std::string("ui/store/gen/store.milo_xbox") :
          std::string("ui/store/gen/store_") + kind + ".milo_xbox";
      if (!read(path, &source, error) ||
          !font::PrepareMobileStore(source, buttons, kind, menu_config.portrait_aspect,
                                    &built[dialog ? font::kMobileStoreDialogRecord : path],
                                    &groups[kind], error)) return false;
    }
    for (const auto& [kind, original] : {std::pair{"menu", "list_store_frontmenu"},
          {"browser", "list_held_button"}, {"info", "list_store_songpage"}}) {
      if (!read(std::string("ui/resource/lists/gen/") + original + ".milo_xbox", &source, error) ||
          !font::PreparePortraitStoreList(source, buttons, kind,
              &built[std::string("ui/resource/lists/gen/portrait_store_") + kind + ".milo_xbox"], error))
        return false;
    }
    for (const bool info : {false, true}) {
      const auto path = info ? "ui/store/gen/store_info.dtb" : "ui/store/gen/store.dtb";
      auto record = built.find(path);
      if (record == built.end()) {
        if (error) *error = "mobile store requires its generated screen records";
        return false;
      }
      std::vector<Node> roots;
      ui::dtb::RootHeader header;
      if (!ui::dtb::Parse(record->second.data(), record->second.size(), &roots, &header, error)) return false;
      if (!info && !AddMobileStoreBanner(&roots, error)) return false;
      for (const auto& [panel, kind] : {std::pair{"store_menu_panel", "menu"},
           {"store_browser_panel", "browser"}, {"store_info_panel", "info"},
           {"store_details_panel", "details"}, {"store_panel", "chrome"}}) {
        if ((std::string_view(kind) == "info") == info &&
            !AddMobileStorePanelLayout(&roots, panel, kind, groups.at(kind),
                                       menu_config.portrait_aspect, error)) return false;
      }
      const std::string_view dialog = info ? store::kDownloadPanelName : store::kSearchLoadingPanel;
      const bool has_dialog = std::ranges::any_of(roots, [&](const auto& root) {
        return root.tag == ui::dtb::kCommand && root.kids.size() >= 3 &&
            root.kids[0].text == "new" && root.kids[2].text == dialog;
      });
      if (has_dialog && !AddMobileStorePanelLayout(&roots, dialog, "dialog", groups.at("dialog"),
                                                 menu_config.portrait_aspect, error)) return false;
      record->second = ui::dtb::Compile(roots, header);
    }
  }
  if (portrait_results) {
    std::vector<uint8_t> source, buttons, scene;
    const auto songs_aspect = screen::CurrentMenuConfiguration().portrait_aspect;
    namespace font = ui::input_font;
    std::vector<uint8_t> career, accuracy;
    if (!read(font::kListRecord, &buttons, error) ||
        !read(font::kResultsSharedRecord, &source, error) ||
        !font::PreparePortraitResultsShared(source, buttons, songs_aspect, &scene, error,
                                            mobile_splash)) return false;
    if (mobile_splash && !font::PreparePortraitCanvas(scene, &scene, error, true)) return false;
    built[font::kResultsSharedRecord] = std::move(scene);
    if (!read(font::kResultsBreakdownRecord, &source, error) ||
        !read(font::kCareerResultsRecord, &career, error) || !read(font::kCareerStatRecord, &accuracy, error) ||
        !font::PreparePortraitResultsBreakdown(source, career, accuracy, buttons, songs_aspect, &scene, error))
      return false;
    if (mobile_splash && !font::PreparePortraitCanvas(scene, &scene, error, true)) return false;
    built[font::kResultsBreakdownRecord] = std::move(scene);
  }
  if (portrait_interface) {
    std::vector<uint8_t> source, buttons, scene;
    const auto songs_aspect = screen::CurrentMenuConfiguration().portrait_aspect;
    if (!read(font::kListRecord, &buttons, error)) return false;
    std::vector<uint8_t> background;
    if (!read("ui/background/gen/background.milo_xbox", &background, error) ||
        !edit("ui/song_leaderboard/gen/career_leaderboard.dtb", [&](auto& roots) {
          return AddPortraitCareerLeaderboardLayout(&roots, error);
        }) ||
        !read(ui::input_font::kCareerLeaderboardRecord, &source, error) ||
        !ui::input_font::PreparePortraitCareerLeaderboard(
            source, buttons, background, songs_aspect, &scene, error)) return false;
    built[ui::input_font::kCareerLeaderboardRecord] = std::move(scene);
    if (!mobile_splash && screen::CurrentMenuConfiguration().rhythmverse_row) {
      for (const bool info : {false, true}) {
        const auto found = built.find(info ? "ui/store/gen/store_info.dtb" : "ui/store/gen/store.dtb");
        if (found == built.end()) {
          if (error) *error = "portrait store requires its generated screen records";
          return false;
        }
        auto& record = found->second;
        std::vector<Node> roots; ui::dtb::RootHeader header;
        if (!ui::dtb::Parse(record.data(), record.size(), &roots, &header, error) ||
            !AddPortraitStoreLayout(&roots, songs_aspect, info, error)) return false;
        record = ui::dtb::Compile(roots, header);
      }
      if (!read(ui::input_font::kListRecord, &buttons, error)) return false;
      for (const char* kind : {"menu", "browser", "details", "info", "dialog", "chrome"}) {
        const auto path = std::string(kind) == "dialog" ? "ui/error/gen/error_general.milo_xbox" :
            std::string(kind) == "chrome" ? "ui/store/gen/store.milo_xbox" :
            std::string("ui/store/gen/store_") + kind + ".milo_xbox";
        if (!read(path, &source, error) ||
            !ui::input_font::PreparePortraitStore(source, buttons, kind, songs_aspect, &scene, error)) return false;
        built[std::string(kind) == "dialog" ? ui::input_font::kPortraitStoreDialogRecord : path] = std::move(scene);
      }
      for (const auto& [kind, original] : {std::pair{"menu", "list_store_frontmenu"},
            {"browser", "list_held_button"}, {"info", "list_store_songpage"}}) {
        if (!read(std::string("ui/resource/lists/gen/") + original + ".milo_xbox", &source, error) ||
            !ui::input_font::PreparePortraitStoreList(source, buttons, kind, &scene, error)) return false;
        built[std::string("ui/resource/lists/gen/portrait_store_") + kind + ".milo_xbox"] = std::move(scene);
      }
    }

    if (!mobile_splash) {
      if (!read(ui::input_font::kPowerupSelectRecord, &source, error) ||
          !read(ui::input_font::kListRecord, &buttons, error) ||
          !ui::input_font::PreparePortraitPowerups(source, buttons, songs_aspect, &scene, error)) return false;
      if (screen::CurrentMenuConfiguration().controller_layout_enabled) {
        source = std::move(scene);
        if (!ui::input_font::PreparePowerupSelect(source, &scene, error)) return false;
      }
      built[ui::input_font::kPowerupSelectRecord] = std::move(scene);
      for (const bool categories : {true, false}) {
        if (!read(categories ? "ui/resource/lists/gen/list_powerup_main_select.milo_xbox" :
                               "ui/resource/lists/gen/list_powerup_left_to_right_temp.milo_xbox", &source, error) ||
            !ui::input_font::PreparePortraitPowerupList(source, categories, &scene, error)) return false;
        built[categories ? ui::input_font::kPortraitPowerupCategoriesRecord :
                           ui::input_font::kPortraitPowerupChoicesRecord] = std::move(scene);
      }
    }
    if (!mobile_songs) {
      if (!read(ui::input_font::kSongSelectRecord, &source, error) ||
          !read(ui::input_font::kListRecord, &buttons, error) ||
          !ui::input_font::PreparePortraitSongs(source, buttons, songs_aspect, &scene, error)) return false;
      if (screen::CurrentMenuConfiguration().controller_layout_enabled) {
        source = std::move(scene);
        if (!ui::input_font::PrepareSongSelect(source, &scene, error)) return false;
      }
      built[ui::input_font::kSongSelectRecord] = std::move(scene);
    }
    for (const bool grouped : {true, false}) {
      if (!read(grouped ? "ui/resource/lists/gen/list_mysongs.milo_xbox" :
                          "ui/resource/lists/gen/list_popup.milo_xbox", &source, error) ||
          !ui::input_font::PreparePortraitSongList(source, buttons, grouped, &scene, error)) return false;
      built[grouped ? ui::input_font::kPortraitSongListRecord : ui::input_font::kPortraitSongSearchRecord] = std::move(scene);
    }
    if (!mobile_splash) {
      if (!read(ui::input_font::kLoadingRecord, &source, error) ||
          !ui::input_font::PreparePortraitSongLoading(source, songs_aspect, &scene, error)) return false;
      if (screen::CurrentMenuConfiguration().controller_layout_enabled) {
        if (!ui::input_font::PrepareLoading(scene, &source, error)) return false;
        scene = std::move(source);
      }
      built[ui::input_font::kLoadingRecord] = std::move(scene);
      if (!read(ui::input_font::kAutosaveRecord, &source, error) ||
          !ui::input_font::PreparePortraitAutosave(source,
              screen::CurrentMenuConfiguration().portrait_aspect, &scene, error)) return false;
      built[ui::input_font::kAutosaveRecord] = std::move(scene);
      if (!read(ui::input_font::kConnectionRecord, &source, error) ||
          !read(ui::input_font::kListRecord, &buttons, error) ||
          !ui::input_font::PreparePortraitConnection(source, buttons,
              screen::CurrentMenuConfiguration().portrait_aspect, &scene, error)) return false;
      built[ui::input_font::kConnectionRecord] = std::move(scene);
    }
    if (!read(ui::input_font::kSplashListRecord, &source, error) ||
        !read(ui::input_font::kListRecord, &buttons, error) ||
        !ui::input_font::PreparePortraitSplashList(source, buttons, &scene, error,
            built.contains(ui::input_font::kIconSceneRecord))) return false;
    built[ui::input_font::kSplashListRecord] = std::move(scene);
    if (!ui::input_font::PreparePortraitCalibrationList(source, buttons, &scene, error)) return false;
    built[ui::input_font::kPortraitCalibrationListRecord] = std::move(scene);
    if (!read(ui::input_font::kSceneRecord, &source, error) ||
        !ui::input_font::PreparePortraitSplashFont(source, &scene, error)) return false;
    built[ui::input_font::kPortraitSplashFontRecord] = std::move(scene);
    if (!mobile_splash) {
      std::vector<uint8_t> splash, themed;
      if (!read(ui::input_font::kSplashRecord, &splash, error) ||
          !ui::input_font::PreparePortraitSplash(splash, buttons,
              screen::CurrentMenuConfiguration().portrait_aspect, &themed, error)) return false;
      if (screen::CurrentMenuConfiguration().controller_layout_enabled) {
        if (!ui::input_font::PrepareSplash(themed, &splash, error)) return false;
        themed = std::move(splash);
      }
      built[ui::input_font::kSplashRecord] = std::move(themed);
    }
  }
  if (portrait_interface || mobile_splash) {
    // Dual-layout scenes load their hidden portrait footers in landscape too.
    std::vector<uint8_t> source, scene;
    if (!read(font::kInlineHelpRecord, &source, error) ||
        !font::PreparePortraitActions(source, menu_config.portrait_aspect, &scene, error)) return false;
    built[font::kPortraitActionsRecord] = std::move(scene);
  }
  if (mobile_splash) {
    namespace font = ui::input_font;
    std::vector<uint8_t> source, buttons, scene;
    if (!read(font::kListRecord, &buttons, error) ||
        !read(font::kSplashListRecord, &built[font::kMobileLandscapeSplashListRecord], error)) return false;
    if (!portrait_interface &&
        (!font::PreparePortraitCalibrationList(built.at(font::kMobileLandscapeSplashListRecord), buttons,
                                              &built[font::kPortraitCalibrationListRecord], error)))
      return false;
    if (!read(font::kConnectionRecord, &source, error) ||
        !font::PreparePortraitConnection(source, buttons, screen::CurrentMenuConfiguration().portrait_aspect,
                                         &built[font::kConnectionRecord], error, true)) return false;
    if (portrait_interface) {
      built[font::kMobilePortraitSplashListRecord] = built.at(font::kSplashListRecord);
    } else {
      if (!font::PreparePortraitSplashList(built.at(font::kMobileLandscapeSplashListRecord), buttons,
              &built[font::kMobilePortraitSplashListRecord], error, built.contains(font::kIconSceneRecord)) ||
          !read(font::kSceneRecord, &source, error) ||
          !font::PreparePortraitSplashFont(source, &built[font::kPortraitSplashFontRecord], error))
        return false;
    }
    if (!read(font::kSplashRecord, &source, error) ||
        !font::PreparePortraitSplash(source, buttons, screen::CurrentMenuConfiguration().portrait_aspect,
                                    &scene, error, true)) return false;
    if (screen::CurrentMenuConfiguration().controller_layout_enabled) {
      if (!font::PrepareSplash(scene, &source, error)) return false;
      scene = std::move(source);
    }
    built[font::kSplashRecord] = std::move(scene);
  }
  if (!read("ui/pause/gen/confirmation_message.milo_xbox",
            &built["ui/pause/gen/settings_confirmation.milo_xbox"], error)) return false;
  if (screen::CurrentMenuConfiguration().DynamicWindowLayout()) {
    namespace font = ui::input_font;
    std::vector<uint8_t> pause, buttons;
    const auto aspect = screen::CurrentMenuConfiguration().portrait_aspect;
    if (!read(font::kPauseRecord, &pause, error) || !read(font::kListRecord, &buttons, error) ||
        !font::PrepareMobilePause(pause, buttons, aspect, &built[font::kMobilePauseRecord],
                                  error)) return false;
    if (!portrait_interface) {
      std::vector<uint8_t> source;
      if (!read(font::kSplashListRecord, &source, error) ||
          !font::PreparePortraitPromptList(source, buttons, &built[font::kPortraitPromptListRecord],
                                           error)) return false;
    }
    constexpr char settings_prompt[] = "ui/pause/gen/settings_confirmation.milo_xbox";
    std::vector<uint8_t> compact;
    auto& layout = mobile_panel_layouts["settings_confirmation.milo"];
    if (!font::PreparePortraitPrompt(built.at(settings_prompt), aspect, &compact, error) ||
        !font::PrepareMobileScene(built.at(settings_prompt), compact,
                                  &built.at(settings_prompt), &layout, error)) return false;
    built[font::kMobilePauseConfirmationRecord] = built.at(settings_prompt);
    mobile_panel_layouts["settings_confirmation_pause.milo"] = layout;
  }
  if (portrait_interface) {
    std::vector<uint8_t> scene, source, buttons;
    if (!read(ui::input_font::kPauseRecord, &source, error) ||
        !read(ui::input_font::kListRecord, &buttons, error) ||
        !ui::input_font::PreparePortraitPause(source, buttons,
          screen::CurrentMenuConfiguration().portrait_aspect, &scene, error)) return false;
    built[ui::input_font::kPauseRecord] = std::move(scene);
    if (!read("ui/pause/gen/confirmation_message.milo_xbox", &source, error) ||
        !ui::input_font::PreparePortraitPrompt(source,
          screen::CurrentMenuConfiguration().portrait_aspect, &scene, error)) return false;
    built["ui/pause/gen/confirmation_message.milo_xbox"] = scene;
    if (!mobile_splash)
      built["ui/pause/gen/settings_confirmation.milo_xbox"] = std::move(scene);
    if (!read(ui::input_font::kSplashListRecord, &source, error) ||
        !read(ui::input_font::kListRecord, &buttons, error) ||
        !ui::input_font::PreparePortraitPromptList(source, buttons, &scene, error)) return false;
    built[ui::input_font::kPortraitPromptListRecord] = std::move(scene);
  }
  built["ui/pause/gen/settings_confirmation_pause.milo_xbox"] =
      built["ui/pause/gen/settings_confirmation.milo_xbox"];
  // Bake the offline transitions into the complete generated record. The record
  // can span archive reads, whose first bytes the guest may already have copied
  // by the time the read-time filter sees the rest of the file.
  {
    constexpr char path[] = "ui/net/gen/server_connect.dtb";
    std::vector<uint8_t> bytes;
    std::vector<Node> roots;
    ui::dtb::RootHeader header;
    std::string why;
    if (read(path, &bytes, &why) &&
        ui::dtb::Parse(bytes.data(), bytes.size(), &roots, &header, &why) &&
        SetDiscoveryStartLabel(&roots) && AddGraphicsLoadingGate(&roots, &why, portrait_interface && !mobile_splash) &&
        (mobile_splash ? AddMobileStartupLayout(&roots, "server_connect_panel", &why)
                       : !portrait_interface || AddPortraitLoadingLayout(&roots, false,
                            screen::CurrentMenuConfiguration().portrait_aspect, &why))) {
      if (download_prompt) {
        const Node prompt = Node::Symbol(screen::kDownloadRefreshScreen);
        if (auto* finish = PanelMethod(&roots, "server_connect_panel", "rbbz_finish_graphics")) {
          if (auto* jump = FindNode(*finish, ui::dtb::kCommand, "ui", "goto_screen")) {
            *jump = Node::Command({Node::Symbol("if_else"),
                Node::Command({prompt, Node::Symbol("get"), Node::Symbol("discovery_return")}),
                Node::Command({prompt, Node::Symbol("finish")}), *jump});
          }
        }
        if (auto* leave = PanelMethod(&roots, "server_connect_panel", "exit")) {
          leave->kids.push_back(Node::Command({Node::Symbol("write_file"),
              Node::String("rbbz-store/discovery/leave"), Node::Int(0)}));
          leave->kids.push_back(Node::Command({prompt, Node::Symbol("set"),
                                              Node::Symbol("discovery_return"), Node::Int(0)}));
        }
      }
      built[path] = ui::dtb::Compile(roots, header);
      if (skip_offline_prompts) {
        auto& record = built[path];
        const auto skipped = menu_options::SkipOfflinePrompts(record.data(), record.size());
        if (!skipped.applied) {
          if (error) *error = "the required offline prompt skip could not be authored: " + skipped.reason;
          return false;
        }
      }
    } else {
      if (error) *error = "the required graphics loading gate could not be authored: " + why;
      return false;
    }
  }
  {
    namespace font = ui::input_font;
    std::vector<uint8_t> stock, buttons, rows, scene;
    const auto existing = built.find(font::kSongSelectRecord);
    std::string why;
    if ((existing != built.end() || read(font::kSongSelectRecord, &stock, &why)) &&
        read(font::kListRecord, &buttons, &why) && read(font::kSongListRecord, &rows, &why) &&
        font::PrepareSongRailPreview(existing == built.end() ? stock : existing->second,
                                     buttons, rows, &scene, &why)) {
      built.insert_or_assign(font::kSongSelectRecord, std::move(scene));
    } else {
      note("the song scrollbar preview scene could not be prepared: " + why);
    }
  }
  if (portrait_interface) {
    for (auto& [path, bytes] : built) {
      const bool mobile_store_scene = mobile_splash && menu_config.rhythmverse_row &&
          (path == ui::input_font::kMobileStoreDialogRecord || path == store::kDownloadQueueScene ||
           path == "ui/store/gen/store.milo_xbox" || path.starts_with("ui/store/gen/store_"));
      if (!path.starts_with("ui/") || !path.ends_with(".milo_xbox") ||
          mobile_store_scene ||
          (mobile_splash && (path == ui::input_font::kSplashRecord ||
                             path == ui::input_font::kLoadingRecord ||
                             path == ui::input_font::kAutosaveRecord ||
                             path == ui::input_font::kConnectionRecord ||
                             path == ui::input_font::kPowerupSelectRecord ||
                             path == ui::input_font::kResultsSharedRecord ||
                             path == ui::input_font::kResultsBreakdownRecord ||
                             path == ui::input_font::kMobilePauseRecord ||
                             path == ui::input_font::kMobilePauseConfirmationRecord)) ||
          (mobile_songs && (path == ui::input_font::kSongSelectRecord ||
                            path == ui::input_font::kMessagesRecord ||
                            path == ui::input_font::kRecommendationsRecord))) continue;
      // These hybrid scenes already fit portrait and retain their native
      // landscape footer's screen-space transform.
      if (mobile_splash) {
        const auto name = std::filesystem::path(path).stem().string();
        if (mobile_panel_layouts.contains(name + ".milo")) continue;
      }
      std::vector<uint8_t> fitted;
      if (!ui::input_font::PreparePortraitCanvas(bytes, &fitted, error)) return false;
      bytes = std::move(fitted);
    }
  } else {
    // After provider-specific composition, gate native handoffs while the
    // loaded SongMgr still holds metadata for a package removed from disk.
    for (const char* path : {"ui/song_select/gen/song_select.dtb", "ui/splash/gen/splash.dtb",
          "ui/recommendations/gen/recommendations.dtb", "ui/challenge/gen/challenge_request.dtb",
          "ui/pause/gen/pause.dtb", "ui/pause/gen/pause_to_new_game.dtb",
          "ui/powerup_select/gen/powerup_select.dtb", "ui/tutorials/gen/tutorials.dtb"}) {
      std::vector<uint8_t> source;
      std::string why;
      const auto existing = built.find(path);
      if (existing != built.end()) source = existing->second;
      else if (!read(path, &source, &why)) continue;
      std::vector<Node> roots;
      ui::dtb::RootHeader header;
      if (!ui::dtb::Parse(source.data(), source.size(), &roots, &header, &why)) continue;
      bool changed = false;
      for (auto& root : roots) changed |= GuardSongLaunches(root);
      if (changed) built.insert_or_assign(path, ui::dtb::Compile(roots, header));
    }
  }
  if (!initial_loading_tip.empty()) {
    constexpr auto path = ui::input_font::kLoadingRecord;
    std::vector<uint8_t> source, scene;
    const auto staged = built.find(path);
    if (staged == built.end() && !read(path, &source, error)) return false;
    if (!ui::input_font::RetargetLoadingInitialTip(
            staged == built.end() ? source : staged->second, loading::kInitialTip,
            initial_loading_tip, &scene, error)) return false;
    built.insert_or_assign(path, std::move(scene));
  }
  if (mobile_splash) {
    for (const char* path : {screen::kDefinitionRecord, "ui/av_options/gen/av_options.dtb",
                            "ui/controller_config/gen/controller_config.dtb", "ui/credits/gen/credits.dtb",
                            "ui/tutorials/gen/tutorials.dtb", "ui/calibration/gen/calibration.dtb"}) {
      std::vector<uint8_t> source;
      std::vector<Node> roots;
      ui::dtb::RootHeader header;
      const auto staged = built.find(path);
      if (staged != built.end()) source = staged->second;
      else if (!read(path, &source, error)) return false;
      if (!ui::dtb::Parse(source.data(), source.size(), &roots, &header, error)) return false;
      size_t attached = 0;
      for (size_t index = 0; index < roots.size(); ++index) {
        auto& root = roots[index];
        std::string scene;
        if (root.tag == ui::dtb::kArray && index && roots[index - 1].text == "CAL_AUTO_PANEL") {
          scene = "cal_auto.milo";
        } else {
          const auto file = std::find_if(root.kids.begin(), root.kids.end(), [](const Node& child) {
            return child.tag == ui::dtb::kArray && child.kids.size() == 2 && child.kids[0].text == "file";
          });
          if (file == root.kids.end()) continue;
          // The four auto steps share their lifecycle through CAL_AUTO_PANEL.
          scene = std::filesystem::path(file->kids[1].text).filename().string();
          if (scene == "cal_auto.milo") continue;
        }
        const auto layout = mobile_panel_layouts.find(scene);
        if (layout == mobile_panel_layouts.end() || layout->second.empty()) continue;
        screen::AddMobileSceneLayout(root, layout->second);
        ++attached;
      }
      if (!attached) {
        if (error) *error = "mobile settings or calibration panel definitions changed: " + std::string(path);
        return false;
      }
      built.insert_or_assign(path, ui::dtb::Compile(roots, header));
    }
  }
  auto& calibration_scene = built.at(font::kCalibrationRecord);
  if (!font::PrepareCalibrationFadeScene(calibration_scene, &calibration_scene, error)) return false;
  *records = std::move(built);
  if (refresh_routes) *refresh_routes = installed_routes;
  return true;
}

// Append `records` to the mounted patch archive, and return the header to write.
//
// **One part, always - this is the whole point of `mounted_part`.** Every archive this title
// ships or reads declares exactly one part (`game/gen/main_xbox.hdr`: `gen/main_xbox_0.ark`;
// `game/ultimate/gen/patch_xbox.hdr`: `gen/patch_xbox_0.ark`, measured 2026-10-12 with
// `scripts/assets/hmx_ark.py list`). Growing the ark by *adding* a second part - which is what this
// function used to do - produced the title's only two-part ark, and an Ultimate boot that read the
// generated part forever and never presented (docs/settings/status.md (part 2, the black startup)).
// So when the mounted index has a single part, its bytes are carried into the new part unchanged
// and our records are appended after them: the existing entries keep their offsets, the part list
// keeps its one entry (same name, new size), and the guest sees the shape it has always seen.
//
// `part_path` receives the record path the caller must write `part` to. It is the mounted part's
// own name in that case, which is also what makes the union prefer it: the settings overlay's
// payload side then serves the extended ark where the base used to serve the provider's copy.
std::vector<uint8_t> ExtendMenuArchive(ultimate_adapter::ArkIndex index, const MenuRecords& records,
                                       const std::vector<uint8_t>& mounted_part,
                                       std::string* part_path, std::vector<uint8_t>* part) {
  part->clear();
  // Extending in place is only well-defined for the single-part mounted archive; anything else
  // falls back to appending a part of our own (the previous behaviour).
  const bool extend_in_place = index.parts.size() == 1 &&
                               mounted_part.size() == index.part_sizes.front();
  if (extend_in_place) {
    *part = mounted_part;
  }
  // The ark offset of the first byte our part owns: the whole mounted part when extending, and the
  // whole mounted ark when a new part is appended.
  const uint64_t ark_prefix =
      std::accumulate(index.part_sizes.begin(), index.part_sizes.end(), uint64_t{});
  const size_t preloaded = part->size();
  for (const auto& [path, bytes] : records) {
    part->resize((part->size() + 15) & ~size_t(15));
    const ultimate_adapter::ArkEntry added{path, ark_prefix + (part->size() - preloaded),
                                          bytes.size(), 0};
    auto old = std::find_if(index.entries.begin(), index.entries.end(),
                           [&](const auto& entry) { return entry.path == path; });
    if (old == index.entries.end()) index.entries.push_back(added);
    else *old = added;
    part->insert(part->end(), bytes.begin(), bytes.end());
  }
  if (extend_in_place) {
    index.part_sizes.front() = static_cast<uint32_t>(part->size());
    *part_path = index.parts.front();
  } else {
    index.parts.push_back("gen/settings_xbox_0.ark");
    index.part_sizes.push_back(static_cast<uint32_t>(part->size()));
    index.checksums.push_back(0);
    *part_path = "gen/settings_xbox_0.ark";
  }
  std::vector<uint8_t> body;
  U32(body, 6);
  if (index.extra.size() != 20) index.extra.assign(20, 0xFF);
  body.insert(body.end(), index.extra.begin(), index.extra.end());
  const uint32_t count = static_cast<uint32_t>(index.parts.size());
  U32(body, count); U32(body, count);
  for (uint32_t size : index.part_sizes) U32(body, size);
  U32(body, count);
  for (const auto& path : index.parts) {
    U32(body, static_cast<uint32_t>(path.size()));
    body.insert(body.end(), path.begin(), path.end());
  }
  U32(body, count);
  for (uint32_t checksum : index.checksums) U32(body, checksum);
  std::vector<uint8_t> strings{0};
  std::vector<uint32_t> offsets;
  std::map<std::string, uint32_t> interned;
  auto intern = [&](const std::string& text) {
    auto found = interned.find(text);
    if (found != interned.end()) return found->second;
    const auto id = static_cast<uint32_t>(offsets.size());
    offsets.push_back(static_cast<uint32_t>(strings.size()));
    strings.insert(strings.end(), text.begin(), text.end()); strings.push_back(0);
    interned[text] = id;
    return id;
  };
  std::vector<uint8_t> table;
  U32(table, static_cast<uint32_t>(index.entries.size()));
  for (const auto& entry : index.entries) {
    const auto slash = entry.path.rfind('/');
    U64(table, entry.offset);
    U32(table, intern(slash == std::string::npos ? entry.path : entry.path.substr(slash + 1)));
    U32(table, slash == std::string::npos ? uint32_t(-1) : intern(entry.path.substr(0, slash)));
    U32(table, static_cast<uint32_t>(entry.size)); U32(table, static_cast<uint32_t>(entry.inflate));
  }
  U32(body, static_cast<uint32_t>(strings.size()));
  body.insert(body.end(), strings.begin(), strings.end());
  U32(body, static_cast<uint32_t>(offsets.size()));
  for (uint32_t at : offsets) U32(body, at);
  body.insert(body.end(), table.begin(), table.end());
  std::vector<uint8_t> encrypted;
  uint32_t key = 0x5A5A5A5A;
  U32(encrypted, key);
  for (uint8_t byte : body) {
    key = static_cast<uint32_t>((uint64_t(key) * 16807) % 2147483647);
    encrypted.push_back(byte ^ static_cast<uint8_t>(key));
  }
  return encrypted;
}
}
