// SPDX-License-Identifier: GPL-2.0-only
#pragma once

#include "settings/menu_payload.h"
#include "settings/ultimate_runtime.h"

namespace rb_blitz::settings::ultimate_runtime {

inline bool InstallLiveHud(const RecordReader& read, MenuRecords& records, std::string* why) {
  using ui::dtb::Node;
  namespace dtb = ui::dtb;
  const auto s = Node::Symbol;
  const auto v = Node::Var;
  const auto c = [](std::vector<Node> kids) { return Node::Command(std::move(kids)); };
  const auto a = [](std::vector<Node> kids) { return Node::Array(std::move(kids)); };
  const auto fail = [&](const char* error) {
    if (why) *why = error;
    return false;
  };
  constexpr char kGame[] = "ui/gen/game.dtb";
  constexpr char kEnter[] = "ulti/gen/ulti_game_enter.dtb";
  constexpr char kBeat[] = "ulti/gen/beatmatcher_callbacks.dtb";
  constexpr char kSelect[] = "ui/song_select/gen/song_select.dtb";
  constexpr char kRefreshVisibility[] = "rbbz_refresh_ultimate_hud_visibility";
  struct Record {
    std::vector<Node> roots;
    dtb::RootHeader header;
  };
  const auto load = [&](const char* path, Record& record) {
    std::vector<uint8_t> source;
    const auto existing = records.find(path);
    if (existing == records.end()) {
      if (!read(path, &source, why)) return false;
    } else {
      source = existing->second;
    }
    return dtb::Parse(source.data(), source.size(), &record.roots, &record.header, why);
  };
  Record game, entry, beat, selection;
  if (!load(kGame, game) || !load(kEnter, entry) || !load(kBeat, beat) ||
      !load(kSelect, selection)) return false;

  const auto starts = [](const Node& node, uint32_t tag, std::string_view first,
                         std::string_view second) {
    return node.tag == tag && node.kids.size() >= 2 &&
           node.kids[0].text == first && node.kids[1].text == second;
  };
  const auto find = [](auto&& self, Node& node, const auto& match) -> Node* {
    if (match(node)) return &node;
    for (auto& child : node.kids)
      if (auto* found = self(self, child, match)) return found;
    return nullptr;
  };
  const auto game_screen = std::ranges::find_if(game.roots, [](const Node& node) {
    return node.tag == dtb::kCommand && node.kids.size() > 3 &&
           node.kids[0].text == "new" && node.kids[1].text == "GameScreen" &&
           node.kids[2].text == "game_screen";
  });
  Node* hide = nullptr;
  for (auto& root : entry.roots) {
    if ((hide = find(find, root, [&](const Node& node) {
          return starts(node, dtb::kCommand, "if", "hide_hud") && node.kids.size() == 6 &&
                 starts(node.kids[2], dtb::kCommand, "delete", "blitz_points.lbl");
        }))) break;
  }
  const auto tick = std::ranges::find_if(beat.roots, [](const Node& node) {
    return node.tag == dtb::kArray && !node.kids.empty() && node.kids[0].text == "sixteenth_note";
  });
  if (game_screen == game.roots.end() || !hide || tick == beat.roots.end())
    return fail("Ultimate HUD lifecycle changed");

  constexpr std::array widgets{
      std::pair{"progress_bar.sld", "progressbar"}, std::pair{"timer.lbl", "show_timer"},
      std::pair{"streak.lbl", "show_steak"}, std::pair{"inputs.lbl", "input_viewer"}};
  for (const auto& [widget, preference] : widgets) {
    const auto consumer = [&](const Node& node) {
      return starts(node, dtb::kCommand, widget, "set_showing") && node.kids.size() == 3 &&
             node.kids[2].tag == dtb::kVar && node.kids[2].text == preference;
    };
    if (!std::ranges::any_of(entry.roots, [&](Node& node) { return find(find, node, consumer); }))
      return fail("Ultimate HUD widget visibility consumer changed");
  }

  auto* pb = find(find, *tick, [&](const Node& node) {
    return node.tag == dtb::kCommand && node.kids.size() >= 3 &&
           node.kids[0].text == "if" && starts(node.kids[1], dtb::kCommand, "&&", "pb");
  });
  if (!pb) return fail("Ultimate Personal Best score callback changed");
  pb->kids[1].kids.push_back(v("show_pb"));
  auto* gold = find(find, *tick, [&](const Node& node) {
    return starts(node, dtb::kCommand, "if", "goldprogress");
  });
  if (!gold || gold->kids.size() != 3)
    return fail("Ultimate Gold Star Progress callback changed");
  const auto& update = gold->kids[2];
  if (update.tag != dtb::kCommand || update.kids.size() != 3 ||
      update.kids[0].text != "do" || update.kids[1].tag != dtb::kArray ||
      update.kids[1].kids.size() != 2 || update.kids[1].kids[0].tag != dtb::kVar ||
      update.kids[1].kids[0].text != "stars" ||
      update.kids[2].tag != dtb::kCommand || update.kids[2].kids.size() != 3 ||
      update.kids[2].kids[0].text != "if")
    return fail("Ultimate Gold Star Progress score guard changed");
  const auto& score_gate = update.kids[2];
  const auto& gold_textures = score_gate.kids[2];
  if (!starts(gold_textures, dtb::kCommand, "with", "pers_tex") || gold_textures.kids.size() != 3)
    return fail("Ultimate Gold Star Progress renderer changed");
  const auto& paint = gold_textures.kids[2];
  if (paint.tag != dtb::kCommand || paint.kids.size() != 5 ||
      paint.kids[1].text != "iterate" || paint.kids[2].text != "RndDir")
    return fail("Ultimate Gold Star Progress directory changed");
  const auto& assignment = paint.kids[4];
  if (assignment.tag != dtb::kCommand || assignment.kids.size() != 4 ||
      assignment.kids[1].text != "set" || assignment.kids[2].text != "diffuse_tex" ||
      assignment.kids[3].tag != dtb::kCommand || assignment.kids[3].kids.empty() ||
      assignment.kids[3].kids[0].text != "cond")
    return fail("Ultimate Gold Star Progress texture selection changed");

  const auto hud = c({s("get_hud")});
  // Both layouts draw the same guest star board. Keep the provider's directory
  // traversal and texture bands on the native frame materials in either layout.
  const auto painted = v("rbbz_gold_progress_painted");
  auto restore_frames = paint;
  restore_frames.kids[4].kids[3] = c({paint.kids[3], s("find"), s("score_star_frame.tex")});
  const auto reset_gold = c({s("do"), std::move(restore_frames),
      c({s("set"), painted, s("FALSE")})});
  const auto update_frames = c({s("if_else"), c({s("&&"), v("goldprogress"), score_gate.kids[1]}),
      c({s("do"), gold_textures, c({s("set"), painted, s("TRUE")})}),
      c({s("if"), c({s("&&"), painted, c({s("<"), v("stars"), Node::Int(6)})}), reset_gold})});
  const auto update_gold = c({s("if"), c({s("||"), v("goldprogress"), painted}),
      c({s("do"), update.kids[1], update_frames})});
  *gold = update_gold;
  const auto refresh_gold = c({s("if"), v("wtd"), c({s("with"), v("wtd"), update_gold})});

  // Keep the score target when its HUD preference is off, including for Random Song.
  // Ultimate can then construct its existing offline widgets once and mask their drawables.
  for (auto method : {"update_current_song", "SELECT_MSG"}) {
    Node* consumer = nullptr;
    for (auto& root : selection.roots) {
      if (!starts(root, dtb::kCommand, "new", "SongSelectPanel") ||
          root.kids.size() < 3 || root.kids[2].text != "song_select_panel") continue;
      consumer = find(find, root, [&](const Node& node) {
        return node.tag == dtb::kArray && !node.kids.empty() && node.kids[0].text == method;
      });
    }
    if (!consumer) return fail("Ultimate Personal Best selection changed");
    auto* gate = find(find, *consumer, [&](const Node& node) {
      if (node.tag != dtb::kCommand || node.kids.size() != 3 ||
          node.kids[0].text != "if" ||
          !starts(node.kids[2], dtb::kCommand, "set", "pb")) return false;
      const auto& test = node.kids[1];
      return method == std::string_view("SELECT_MSG")
          ? starts(test, dtb::kCommand, "&&", "show_pb") && test.kids.size() == 3
          : test.tag == dtb::kVar && test.text == "show_pb";
    });
    if (!gate) return fail("Ultimate Personal Best value guard changed");
    if (method == std::string_view("SELECT_MSG")) {
      Node score_guard = std::move(gate->kids[1].kids[2]);
      gate->kids[1] = std::move(score_guard);
    } else {
      Node assignment = std::move(gate->kids[2]);
      *gate = std::move(assignment);
    }
  }

  const auto hidden = v("rbbz_hud_hidden");
  const auto hide_pref = v("hide_hud");
  const auto visible = [&](Node object, Node condition) {
    return c({std::move(object), s("set_showing"), std::move(condition)});
  };
  std::vector<Node> mask{s("if"), c({s("!="), hidden, c({s("!"), c({s("!"), hide_pref})})})};
  for (auto name : {"blitz_points.lbl", "score.lbl", "hud.grp", "star_board"}) {
    const Node object = name == std::string_view("star_board")
        ? c({s(name), s("find"), s("draw.grp")}) : s(name);
    const auto saved = v(std::string("rbbz_hud_showing_") + name);
    mask.push_back(c({s("if"), c({s("exists"), s(name)}),
        c({s("if_else"), hide_pref,
            c({s("do"), c({s("set"), saved, c({object, s("showing")})}),
                visible(object, s("FALSE"))}),
            visible(object, saved)})}));
  }
  mask.push_back(c({s("set"), hidden, c({s("!"), c({s("!"), hide_pref})})}));

  const auto refreshed = v("rbbz_hud_refreshed");
  std::vector<Node> refresh{s("if"), c({s("exists"), s("timer.lbl")}), c(std::move(mask))};
  for (const auto& [widget, preference] : widgets) {
    refresh.push_back(visible(s(widget), c({s("&&"), c({s("!"), hide_pref}), v(preference)})));
  }
  const auto show_pb = c({s("&&"), v("show_pb"), c({s("!"), hide_pref})});
  refresh.push_back(c({s("if"), c({s("&&"), c({s("exists"), s("pb.lbl")}),
                                  c({s("!"), c({s("is_online")})})}),
      visible(s("pb.lbl"), show_pb),
      c({s("with"), s("dynamic_leaderboard"), visible(s("competitor_board_0"), show_pb),
          visible(s("draw.grp"), show_pb)})}));
  refresh.push_back(c({s("set"), refreshed, s("TRUE")}));
  game_screen->kids.push_back(a({s(kRefreshVisibility),
      c({s("do"), a({refreshed, s("FALSE")}),
          c({s("if"), hud, c({s("with"), hud, c(std::move(refresh))})}),
          refreshed})}));
  game_screen->kids.push_back(a({s(kHudRefreshMethod),
      c({s("do"), a({refreshed, c({s("game_screen"), s(kRefreshVisibility)})}),
          c({s("if"), refreshed, refresh_gold}), refreshed})}));

  // All four records are published together. The master switches visibility on the existing
  // objects, so restoring the HUD never recreates labels, animations, or score callbacks.
  // The guest executes this statement inside `with` as a command. Disable its condition
  // so the live visibility handler can keep the widgets available for restoration.
  hide->kids[1] = Node::Int(0);
  entry.roots.push_back(c({s("set"), hidden, s("FALSE")}));
  // The HUD can be reused across runs. Restore its authored frame texture
  // before the first score callback, even when Gold Star Progress is hidden.
  entry.roots.push_back(reset_gold);
  entry.roots.push_back(c({s("game_screen"), s(kRefreshVisibility)}));
  records[kGame] = dtb::Compile(game.roots, game.header);
  records[kEnter] = dtb::Compile(entry.roots, entry.header);
  records[kBeat] = dtb::Compile(beat.roots, beat.header);
  records[kSelect] = dtb::Compile(selection.roots, selection.header);
  if (why) why->clear();
  return true;
}

}  // namespace rb_blitz::settings::ultimate_runtime
