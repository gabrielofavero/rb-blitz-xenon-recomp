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
  auto* gold_textures = gold ? find(find, *gold, [](const Node& node) {
    return node.tag == dtb::kCommand && node.kids.size() == 3 &&
           node.kids[0].text == "with" && node.kids[1].text == "pers_tex";
  }) : nullptr;
  if (!gold_textures) return fail("Ultimate Gold Star Progress renderer changed");

  // Capture the native material textures before the provider paints a partial gold star.
  // Restore them while the score is still below the actual gold-star threshold.
  const auto hud = c({s("get_hud")});
  const auto star_board = c({hud, s("find"), s("star_board")});
  const auto frames = v("rbbz_gold_frames");
  const auto material = v("rbbz_star_material");
  const auto capture_gold = c({s("unless"), frames,
      c({s("set"), frames, c({s("array"), a({})})}),
      c({star_board, s("iterate"), s("RndDir"), v("rbbz_star_dir"),
          c({s("do"), a({material, c({v("rbbz_star_dir"), s("find"), s("star_frame.mat")})}),
              c({s("push_back"), frames, c({s("`"), a({c({s(","), material}),
                  c({s(","), c({material, s("get"), s("diffuse_tex")})})})})})})})});
  *gold_textures = c({s("do"), capture_gold, std::move(*gold_textures)});
  const auto stars = c({s("player_state.ep"), s("get"), s("stars")});
  const auto frame = v("rbbz_gold_frame");
  const auto refresh_gold = c({s("if_else"), v("goldprogress"), *gold,
      c({s("if"), frames,
          c({s("if"), c({s("<"), stars, Node::Int(6)}),
              c({s("foreach"), frame, frames, c({c({s("elem"), frame, Node::Int(0)}),
                  s("set"), s("diffuse_tex"), c({s("elem"), frame, Node::Int(1)})})})}),
          c({s("set"), frames, s("FALSE")})})});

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
  refresh.push_back(refresh_gold);
  refresh.push_back(c({s("set"), refreshed, s("TRUE")}));
  game_screen->kids.push_back(a({s(kHudRefreshMethod),
      c({s("do"), a({refreshed, s("FALSE")}),
          c({s("if"), hud, c({s("with"), hud, c(std::move(refresh))})}),
          refreshed})}));

  // All four records are published together. The master switches visibility on the existing
  // objects, so restoring the HUD never recreates labels, animations, or score callbacks.
  // The guest executes this statement inside `with` as a command. Disable its condition
  // so the live visibility handler can keep the widgets available for restoration.
  hide->kids[1] = Node::Int(0);
  entry.roots.push_back(c({s("set"), hidden, s("FALSE")}));
  entry.roots.push_back(c({s("set"), frames, s("FALSE")}));
  entry.roots.push_back(c({s("game_screen"), s(kHudRefreshMethod)}));
  records[kGame] = dtb::Compile(game.roots, game.header);
  records[kEnter] = dtb::Compile(entry.roots, entry.header);
  records[kBeat] = dtb::Compile(beat.roots, beat.header);
  records[kSelect] = dtb::Compile(selection.roots, selection.header);
  if (why) why->clear();
  return true;
}

}  // namespace rb_blitz::settings::ultimate_runtime
