// SPDX-License-Identifier: GPL-2.0-only
#include "ui/song_management_payload.h"
#include "ui/menu_options.h"
#include "ui/portrait_menu.h"

#include <algorithm>
#include <bit>
#include <initializer_list>
#include <utility>

namespace rb_blitz::ui::song_management {
namespace {

using dtb::Node;

Node S(std::string_view value) { return Node::Symbol(value); }
Node V(std::string_view value) { return Node::Var(value); }
Node T(std::string_view value) { return Node::String(value); }
Node I(uint32_t value) { return Node::Int(value); }
Node Unhandled() {
  Node node;
  node.tag = 0x06;
  return node;
}
Node F(float value) {
  Node node = I(std::bit_cast<uint32_t>(value));
  node.tag = dtb::kFloat;
  return node;
}
Node C(std::vector<Node> kids) { return Node::Command(std::move(kids)); }
Node A(std::vector<Node> kids) { return Node::Array(std::move(kids)); }
Node P(std::string_view key) { return Node::Property({S(key)}); }
Node Q(std::string_view path) { return C({S("file_exists"), T("rbbz-manage/" + std::string(path))}); }
Node W(std::string_view path) { return C({S("write_file"), T("rbbz-manage/" + std::string(path)), I(0)}); }
Node R(std::string_view path) { return C({S("read_file"), T("rbbz-manage/" + std::string(path))}); }
Node This(std::string_view method, std::initializer_list<Node> args = {}) {
  std::vector<Node> call{V("this"), S(method)};
  call.insert(call.end(), args.begin(), args.end());
  return C(std::move(call));
}
Node Member(std::string_view name, std::initializer_list<Node> body) {
  std::vector<Node> nodes{S(name)};
  nodes.insert(nodes.end(), body.begin(), body.end());
  return A(std::move(nodes));
}
Node Show(std::string_view object, bool showing) {
  return C({S(object), S("set_showing"), S(showing ? "TRUE" : "FALSE")});
}

Node* Object(std::vector<Node>& roots, std::string_view name) {
  for (auto& node : roots)
    if (node.tag == dtb::kCommand && node.kids.size() >= 3 &&
        node.kids[0].text == "new" && node.kids[2].text == name)
      return &node;
  return nullptr;
}

Node* Method(Node& object, std::string_view name) {
  for (auto& member : object.kids)
    if (member.tag == dtb::kArray && !member.kids.empty() && member.kids[0].text == name)
      return &member;
  return nullptr;
}

Node* FindCase(Node& node, std::string_view name) {
  if (node.tag == dtb::kArray && !node.kids.empty() && node.kids[0].text == name) return &node;
  for (auto& kid : node.kids)
    if (auto* match = FindCase(kid, name)) return match;
  return nullptr;
}

Node* SelectedSongBranch(Node& node) {
  if (node.tag == dtb::kCommand && node.kids.size() == 4 &&
      node.kids[0].text == "if_else" && node.kids[1].tag == dtb::kVar &&
      node.kids[1].text == "selected_song") return &node;
  for (auto& kid : node.kids)
    if (auto* branch = SelectedSongBranch(kid)) return branch;
  return nullptr;
}

bool ReplaceShellOptionHint(Node& node, const Node& hint) {
  if (node.tag == dtb::kCommand && node.kids.size() >= 3 &&
      node.kids[0].text == "InlineHelp.ihp" && node.kids[2].text == "kAction_ShellOption" &&
      (node.kids[1].text == "set_action_token" || node.kids[1].text == "clear_action_token")) {
    node = hint;
    return true;
  }
  bool replaced = false;
  for (auto& kid : node.kids) replaced |= ReplaceShellOptionHint(kid, hint);
  return replaced;
}

bool Refuse(std::string* error, std::string_view message) {
  if (error) *error = message;
  return false;
}

Node SetFocusPanel(Node panel) {
  return C({C({S("ui"), S("current_screen")}), S("set_focus_panel"), std::move(panel)});
}

Node Label(std::string_view name, Node value) {
  return C({S(name), S("set_display_text_string"), C({S("sprintf"), T("%s"), std::move(value)})});
}

Node Choice(std::string_view action, std::string_view method) {
  return A({S(action), This(method), I(1)});
}

Node CardDefinition(std::string_view name) {
  const Node song = P("card_song");
  const Node content = P("card_content");
  const Node loading = P("card_loading");
  const Node path = C({S("song_mgr"), S("get_album_art_path"), song});
  const Node mounted = C({S("content_mgr"), S("is_mounted"), content});
  const Node key = V("card_key");
  const Node id = V("card_id");
  const Node row = V("card_row");
  const Node metadata = V("card_metadata");
  const Node matches = C({S("file_exists"),
      C({S("sprintf"), T("rbbz-manage/card-match/%i/%i"), row, id})});
  const Node prepare = C({S("do"), A({metadata, C({S("song_mgr"), S("data"), id})}),
      C({S("set"), song, id}),
      C({S("set"), content, C({S("song_mgr"), S("content_name"), id})}),
      C({S("artist.lbl"), S("set_artist_name_from_metadata"), metadata}),
      C({S("album.lbl"), S("set_album_name"), metadata}),
      C({S("genre.lbl"), S("set"), S("text_token"), C({metadata, S("genre_loc")})}),
      C({S("year.lbl"), S("set_int"), C({metadata, S("year_released")})}),
      C({S("pack_songs.lst"), S("set_showing"), S("FALSE")}),
      C({S("foreach"), V("part"), A({S("guitar"), S("drum"), S("vocals"), S("bass"), S("keys")}),
          This("set_inst_difficulty", {C({S("sprintf"), T("diff_%s"), V("part")}),
              C({S("song_mgr"), S("rank_tier_for_song"), id, V("part")}), S("TRUE")})}),
      C({S("album_art.pic"), S("set"), S("tex_file"), T("")}),
      C({S("album.mat"), S("set"), S("diffuse_tex"), S("cover_art_none.tex")}),
      C({S("if_else"), C({S("||"), C({metadata, S("is_on_disc")}), mounted}),
          This("load_cover"),
          C({S("do"), C({S("set"), loading, S("TRUE")}),
              C({S("content_mgr"), S("mount_content"), content})})})});
  const Node select_song = C({S("do"),
      A({id, C({S("song_mgr"), S("get_song_id_from_short_name"), key})}),
      C({S("if_else"), matches,
          C({S("do"), C({S("unless"), C({S("=="), song, id}), prepare}),
              This("set_showing", {S("TRUE")})}),
          This("clear_card")})});
  const Node show_card = C({S("do"),
      A({key, C({S("read_file"), C({S("sprintf"), T("rbbz-manage/card-key/%i"), row})})}),
      C({S("if_else"), C({S("=="), key, S("")}), This("clear_card"), select_song})});
  const Node load_cover = C({S("album_art.pic"), S("set"), S("tex_file"), path});
  return C({S("new"), S("HeldButtonPanel"), S(name),
      A({S("file"), T("../store/song_management_card.milo")}),
      A({S("card_song"), I(0)}), A({S("card_content"), T("")}), A({S("card_loading"), S("FALSE")}),
      Member("enter", {This("clear_card")}),
      Member("exit", {This("clear_card")}),
      Member("clear_card", {C({S("set"), song, I(0)}), C({S("set"), loading, S("FALSE")}),
          This("set_showing", {S("FALSE")})}),
      Member("show_card", {A({row}), show_card}),
      Member("load_cover", {C({S("set"), loading, S("FALSE")}), load_cover}),
      Member("poll", {C({S("if"), C({S("&&"), loading, mounted}), This("load_cover")})}),
      Member("mounting_failed", {A({V("failed_content")}),
          C({S("if"), C({S("=="), content, V("failed_content")}),
              C({S("set"), loading, S("FALSE")})})})});
}

Node PanelDefinition(std::string_view name, std::string_view card, std::string_view caller,
                     bool store, std::optional<float> portrait) {
  const Node pos = C({S("buttons.lst"), S("selected_pos")});
  const Node act = C({S("write_file"), C({S("sprintf"), T("rbbz-manage/row/%i"), pos}), I(0)});
  const Node return_to_caller = store
      ? C({S(caller), S("refresh_buttons"), S("TRUE")})
      : C({S(caller), S("rbbz_return_from_manage")});
  const Node focus = R("focus");
  const Node working = Q("deleting");
  const int displayed_rows = portrait ? PortraitSongManage(*portrait).PromptRows() : 4;
  const Node row_disabled = C({S("file_exists"),
      C({S("sprintf"), T("rbbz-manage/disabled/%i"), V("manage_row")})});
  const Node active = P("active");
  const Node clear_card = C({S(card), S("clear_card")});
  const Node leave_manage = C({S("do"), clear_card, C({S("set"), active, S("FALSE")}),
      Show("all.grp", false)});
  const Node open_package = store
      ? C({S("do"), W("package-from-store"), C({S("ui"), S("push_screen"), S("song_select_screen")})})
      : C({S("song_select_panel"), S("rbbz_show_package")});
  const Node update_card = C({S(card), S("show_card"), pos});
  const Node details = V("manage_text");
  const Node body = C({S("if_else"),
      C({S("&&"), C({S(">"), C({S("size"), details}), I(2)}),
          C({S(">"), C({S(card), S("get"), S("card_song")}), I(0)})}),
      C({S("elem"), details, I(2)}), C({S("elem"), details, I(1)})});
  const Node refresh = C({S("do"), W("exit"), clear_card,
      C({S("set"), active, S("FALSE")}), Show("all.grp", false),
      C({S("ui"), S("goto_screen"), S(menu_options::kRefreshRowDiscoverScreen)})});
  std::vector<Node> show{S("do"), C({S("set"), active, S("TRUE")}), Show(caller, false)};
  std::vector<Node> close{S("close_manage"), C({S("set"), active, S("FALSE")}), clear_card,
      Show("all.grp", false), Show(caller, true)};
  if (store) {
    show.push_back(Show("store_details_panel", false));
    close.push_back(Show("store_details_panel", true));
  }
  show.insert(show.end(), {Show("all.grp", true), Show("rating.grp", false),
      Show("recommended.grp", false), Show("recommended_wait.grp", false),
      Show("loading.grp", false), Show("cost.lbl", false), Show("cost_ps3.lbl", false),
      Show("view_offer.ihp", false), SetFocusPanel(V("this")),
      This("set_focus", {S("buttons.lst")}), This("redraw")});
  if (portrait)
    show.insert(show.end() - 1, C({S("portrait_manage_header.lbl"), S("set_token_fmt"), S("rbbz_manage_title")}));
  close.insert(close.end(), {SetFocusPanel(S(caller)), return_to_caller, W("exit")});

  auto panel = C({S("new"), S("UIPanel"), S(name),
      A({S("file"), T("../store/song_management.milo")}),
      A({S("focus"), S("buttons.lst")}),
      A({S("active"), S("FALSE")}),
      Member("enter", {C({S("set"), active, S("FALSE")}), Show("all.grp", false)}),
      Member("exit", {C({S("unless"), Q(store ? "package-from-store" : "package-return-store"), W("exit")}),
          leave_manage}),
      Member("show_manage", {C({S("if"), Q("active"), C(std::move(show))})}),
      Member("redraw_or_package", {C({S("if_else"), Q("package"),
          C({S("do"), leave_manage, open_package}), This("redraw")})}),
      Member("redraw", {C({S("if_else"), Q("active"), C({S("do"),
          A({details, R("text")}),
          Label("song.lbl", C({S("elem"), details, I(0)})),
          C({S("if_else"), working,
              C({S("do"), Show("buttons.lst", false), clear_card}),
              C({S("do"), This("redraw_rows"), update_card})}),
          Label("drm.lbl", body),
          C({S("if_else"), working,
              C({S("store_info.ihp"), S("clear_action_token"), S("kAction_Confirm")}),
              C({S("store_info.ihp"), S("set_action_token"), S("kAction_Confirm"), S("select")})}),
          C({S("if_else"), Q("cancel-enabled"),
              C({S("store_info.ihp"), S("set_action_token"), S("kAction_Cancel"), S("cancel")}),
              C({S("store_info.ihp"), S("clear_action_token"), S("kAction_Cancel")})}),
          C({S("store_info.ihp"), S("clear_action_token"), S("kAction_ShellOption")})}),
          This("close_manage")})}),
      Member("redraw_rows", {C({S("do"), A({V("manage_rows"), R("rows")}),
          C({S("buttons.lst"), S("set"), S("display_num"), I(displayed_rows)}),
          C({S("buttons.lst"), S("set"), S("max_display"), I(displayed_rows - 1)}),
          C({S("buttons.lst"), S("set_data"), V("manage_rows")}),
          C({S("foreach_int"), V("manage_row"), I(0), C({S("size"), V("manage_rows")}),
              C({S("if"), row_disabled, C({S("buttons.lst"), S("disable_data"), V("manage_row")})})}),
          C({S("buttons.lst"), S("set_selected"), focus}),
          Show("buttons.lst", true)})}),
      A(std::move(close)),
      Member("activate", {C({S("if_else"), Q("refresh"), refresh,
          C({S("do"), act, This("redraw_or_package")})})}),
      Member("cancel_manage", {W("back"), This("redraw_or_package")}),
      Member("poll", {C({S("if"), C({S("&&"), active, Q("job-changed")}), This("redraw")}),
          store ? C({S("if"), C({S("&&"), Q("package-return-store"),
                C({S("=="), C({S("ui"), S("current_screen")}), S("store_info_screen")}),
                C({S("!"), C({S("ui"), S("in_transition")})})}),
              W("package-returned"), This("show_manage")}) : I(0)}),
      Member("SELECT_MSG", {C({S("if"), C({S("=="), V("component"), S("buttons.lst")}), This("activate")}), I(1)}),
      Member("SCROLL_MSG", {C({S("if"), active, update_card})}),
      Member("BUTTON_DOWN_MSG", {C({S("switch"), V("action"),
          Choice("kAction_Cancel", "cancel_manage"),
          Choice("kAction_Confirm", "activate"),
          A({S("kAction_Up"), Unhandled()}), A({S("kAction_Down"), Unhandled()}), I(1)})})});
  const Node song_actions = Q("song-actions");
  const Node sources = Q("sources");
  const Node rows = V("manage_rows");
  const Node title = C({S("elem"), details, I(0)});
  const Node message = C({S("elem"), details, I(1)});
  const auto action_label = [&](std::string_view label, unsigned index) {
    return C({S("if_else"), C({S(">"), C({S("size"), rows}), I(index)}),
        C({S("do"), Label(label, C({S("elem"), rows, I(index)})), Show(label, true)}), Show(label, false)});
  };
  const auto accept_prompt = [&](Node index) {
    return C({S("if_else"), Q("refresh"), refresh, This("portrait_action", {std::move(index)})});
  };
  const Node confirmation = C({S("do"), Show("buttons.lst", false),
      Show("portrait_manage_confirmation.grp", true), Label("portrait_manage_prompt_title.lbl", title),
      Label("portrait_manage_prompt_body.lbl", message), C({S("do"), A({rows, R("rows")}),
          action_label("portrait_manage_prompt_accept.lbl", 0), action_label("portrait_manage_prompt_cancel.lbl", 1)})});
  const Node prompt_action = Member("portrait_action", {A({V("manage_action")}),
      C({S("write_file"), C({S("sprintf"), T("rbbz-manage/row/%i"), V("manage_action")}), I(0)}),
      This("redraw_or_package")});
  if (!portrait) {
    const auto base_visibility = [&](bool showing) {
      return C({S("do"), Show("song.lbl", showing), Show("drm.lbl", showing),
                Show("neon_panel.mesh", showing), Show("neon_light.mesh", showing),
                Show("store_info.ihp", showing), Show("portrait_manage_prompt.grp", !showing)});
    };
    const auto original_redraw = *Method(panel, "redraw");
    const Node show_confirmation = C({S("do"), base_visibility(false), clear_card,
        A({details, R("text")}), confirmation});
    *Method(panel, "redraw") = Member("redraw", {C({S("if_else"), Q("prompt"), show_confirmation,
        C({S("do"), base_visibility(true), original_redraw.kids[1]})})});
    auto& buttons = *Method(panel, "BUTTON_DOWN_MSG");
    *FindCase(buttons, "kAction_Confirm") = A({S("kAction_Confirm"),
        C({S("if_else"), Q("prompt"), accept_prompt(focus), This("activate")}), I(1)});
    for (const auto& [action, direction] : {std::pair{"kAction_Up", "previous-action"},
                                                       {"kAction_Down", "next-action"}}) {
      *FindCase(buttons, action) = A({S(action),
          C({S("if_else"), Q("prompt"), W(direction), Unhandled()})});
    }
    buttons.kids[1].kids.insert(buttons.kids[1].kids.end() - 1, A({S("kAction_Start"),
        C({S("if"), Q("prompt"), accept_prompt(I(0))}), I(1)}));
    panel.kids.push_back(prompt_action);
    return panel;
  }

  std::vector<Node> show_actions{S("do"), A({rows, R("rows")}), Show("buttons.lst", false),
      Show("portrait_manage_prompt.grp", false), Show("portrait_manage_details.grp", true),
      C({S(card), S("show_card"), I(0)}), Label("song.lbl", title), Label("drm.lbl", body)};
  for (unsigned i = 0; i < kPortraitManageControls.size(); ++i)
    show_actions.push_back(action_label(std::string(kPortraitManageControls[i].name) + ".lbl", i));

  const Node source_list = C({S("do"), Show("portrait_manage_confirmation.grp", false),
      Show("portrait_manage_sources.grp", true), Label("portrait_manage_sources_title.lbl", title),
      Label("portrait_manage_sources_body.lbl", message), This("redraw_rows"),
      This("set_focus", {S("buttons.lst")})});
  const Node show_prompt = C({S("do"), Show("portrait_manage_details.grp", false), clear_card,
      Show("portrait_manage_prompt.grp", true), C({S("if_else"), sources, source_list,
          C({S("do"), Show("portrait_manage_sources.grp", false), confirmation})})});
  *Method(panel, "redraw") = Member("redraw", {C({S("if_else"), Q("active"), C({S("do"),
      A({details, R("text")}), C({S("if_else"), song_actions, C(std::move(show_actions)), show_prompt})}),
      This("close_manage")})});

  auto& actions = Method(panel, "BUTTON_DOWN_MSG")->kids[1].kids;
  *FindCase(*Method(panel, "BUTTON_DOWN_MSG"), "kAction_Confirm") =
      A({S("kAction_Confirm"), C({S("if_else"), song_actions,
          This("portrait_action", {focus}), C({S("unless"), working,
              C({S("if_else"), sources, This("activate"), accept_prompt(focus)})})}), I(1)});
  for (size_t i = 0; i < kPortraitManageControls.size(); ++i) {
    if (i == kPortraitManageBack) continue;
    const auto& control = kPortraitManageControls[i];
    const Node action = This("portrait_action", {I(i)});
    const Node route = control.hint == 4
        ? C({S("if_else"), song_actions, action,
            C({S("unless"), C({S("||"), sources, working}), accept_prompt(I(0))})})
        : C({S("if"), song_actions, action});
    actions.insert(actions.end() - 1, A({S(control.action), route, I(1)}));
  }
  actions.insert(actions.end() - 1, {
      A({S("kAction_Left"), W("previous-action"), I(1)}),
      A({S("kAction_Right"), W("next-action"), I(1)})});
  for (const auto& [action, direction] : {std::pair{"kAction_Up", "action-above"},
                                                     {"kAction_Down", "action-below"}}) {
    *FindCase(*Method(panel, "BUTTON_DOWN_MSG"), action) = A({S(action),
        C({S("if_else"), song_actions, C({S("do"), W(direction), I(1)}), Unhandled()})});
  }
  *Method(panel, "SCROLL_MSG") = Member("SCROLL_MSG", {I(1)});
  *Method(panel, "SELECT_MSG") = Member("SELECT_MSG", {C({S("if"), C({S("&&"),
      sources, C({S("=="), V("component"), S("buttons.lst")})}), This("activate")}), I(1)});
  panel.kids.push_back(prompt_action);
  return panel;
}

Node Provider() { return This("get_songs_provider"); }
Node Pos(std::string_view list) { return C({S(list), S("selected_pos")}); }
Node Count(std::string_view list) { return C({S(list), S("num_data")}); }
Node ListPos(std::string_view list) {
  return C({S("&&"), C({S(">="), Pos(list), I(0)}), C({S("<"), Pos(list), Count(list)})});
}

Node VersionPath(std::string_view action, Node id) {
  return C({S("sprintf"), T("rbbz-manage/" + std::string(action) + "/%i"), std::move(id)});
}

Node VersionRepresentative(Node id) {
  return C({S("read_file"), VersionPath("version-representative", std::move(id))});
}

Node BuildProvider() {
  return C({Provider(), S("build_list"), C({S("find"), V("syscfg"), S("song_sort"),
      S("groupings"), This("get_current_sort")})});
}

Node SelectionAtCurrentId() {
  return C({S("do"), A({V("manage_previous_id"), This("get_current_song_id")}),
      A({V("manage_previous_pos"), Pos("songs.lst")}), BuildProvider(),
      C({S("songs.lst"), S("refresh")}),
      C({S("if"), Count("songs.lst"), C({S("do"),
          A({V("manage_return_pos"), C({Provider(), S("get_position"),
              VersionRepresentative(V("manage_previous_id"))})}),
          C({S("songs.lst"), S("set_selected"), C({S("if_else"),
              C({S("&&"), C({S(">"), V("manage_previous_id"), I(0)}),
                          C({S(">"), V("manage_return_pos"), I(0)})}),
              V("manage_return_pos"), C({S("max"), I(0),
                  C({S("min"), V("manage_previous_pos"), C({S("-"), Count("songs.lst"), I(1)})})})})})})}),
      This("update_current_song")});
}

Node SearchStart() {
  return C({S("virtual_keyboard"), S("show_keyboard"), V("user"), I(100),
      C({S("localize"), S("search_for_song")}), C({S("localize"), S("search_for_song_desc")}),
      T(""), V("this")});
}

Node Normalized(Node value) {
  return C({S("tolower"), C({S("strip_syms"), std::move(value)})});
}

bool AddRetailSearch(Node& panel) {
  auto* select = Method(panel, "SELECT_MSG");
  auto* buttons = Method(panel, "BUTTON_DOWN_MSG");
  auto* scroll = Method(panel, "SCROLL_MSG");
  auto* cancel = buttons && buttons->kids.size() == 2 && buttons->kids[1].kids.size() == 4
      ? FindCase(buttons->kids[1].kids[3], "kAction_Cancel") : nullptr;
  auto* start = buttons ? FindCase(*buttons, "kAction_Start") : nullptr;
  auto* sort = buttons ? FindCase(*buttons, "kAction_ViewModify") : nullptr;
  auto* shortcuts = buttons ? FindCase(*buttons, "kAction_Option") : nullptr;
  if (!select || select->kids.size() != 2 || select->kids[1].kids.size() < 4 ||
      !scroll || !cancel || !start || !sort || !shortcuts) return false;
  const Node search_mode = P("search_mode");
  const Node results = P("results");
  const Node is_results = C({S("=="), V("component"), S("song_search.lst")});
  select->kids[1].kids[1] = C({S("||"), select->kids[1].kids[1], is_results});
  scroll->kids.push_back(C({S("if"), C({S("&&"), search_mode,
      C({S("=="), This("focus_name"), S("song_search.lst")})}), This("rbbz_scroll_search")}));
  *cancel = A({S("kAction_Cancel"),
      C({S("if_else"), search_mode, This("update_search_mode", {S("FALSE")}), cancel->kids[1]})});
  // Match the Ultimate library's Start binding. Help & Options remains on the main menu.
  *start = A({S("kAction_Start"), SearchStart()});
  for (auto* item : {sort, shortcuts}) {
    std::vector<Node> body{S("unless"), search_mode};
    for (size_t i = 1; i < item->kids.size(); ++i) body.push_back(std::move(item->kids[i]));
    item->kids.resize(1);
    item->kids.push_back(C(std::move(body)));
  }
  panel.kids.push_back(A({S("search_mode"), S("FALSE")}));
  panel.kids.push_back(A({S("results"), A({})}));
  panel.kids.push_back(Member("finish_load", {
      C({S("new"), S("UIList"), S("song_search.lst")}),
      C({S("song_search.lst"), S("copy"), S("songs.lst"), I(0)}),
      C({S("song_search.lst"), S("set"), S("list_resource"), S("list_store_songpage")}),
      C({S("song_search.lst"), S("set"), S("display_num"), I(14)}),
      C({S("song_search.lst"), S("set"), S("max_display"), I(12)}),
      C({S("song_search.lst"), S("set_local_pos"), F(0), F(0), F(165)}),
      C({S("song_search.lst"), S("set_local_scale"), F(1), F(1), F(1)}),
      Show("song_search.lst", false),
      C({S("InlineHelp.ihp"), S("set_action_token"), S("kAction_Start"), S("search")}),
      This("update_search_mode", {S("FALSE")}), This("sync_objects")}));
  panel.kids.push_back(Member("unload", {C({S("set"), results, C({S("array"), I(0)})}),
      This("update_search_mode", {S("FALSE")})}));
  panel.kids.push_back(Member("update_search_mode", {A({V("bool")}),
      C({S("set"), search_mode, V("bool")}),
      C({S("if_else"), V("bool"),
          C({S("do"), Show("songs.lst", false), Show("song_search.lst", true), Show("scroller.grp", false),
                      Show("sorting.lbl", false), This("set_focus", {S("song_search.lst")})}),
          C({S("do"), Show("song_search.lst", false), Show("songs.lst", true), Show("scroller.grp", true),
                      Show("sorting.lbl", true), This("set_focus", {S("songs.lst")})})})}));
  const auto matches = [&](std::string_view field) {
    return C({S("has_substr"), Normalized(C({V("search_song"), S(field)})), V("string")});
  };
  const Node title = C({V("search_song"), S("title")});
  const Node id = C({V("search_song"), S("id")});
  const Node clear = C({S("array"), I(0)});
  panel.kids.push_back(Member("search_for", {A({V("string")}),
      C({S("set"), results, clear}),
      C({S("do"), A({V("search_sorted"), clear}), A({V("search_titles"), clear}),
          C({S("foreach_int"), V("search_pos"), I(0), Count("songs.lst"),
              C({S("do"), A({V("search_song"), C({Provider(), S("get_metadata"), V("search_pos")})}),
                  C({S("if"), C({S("&&"), V("search_song"), C({S("||"), matches("title"), matches("artist")})}),
                      C({S("push_back"), V("search_sorted"), C({S("array"), A({title, id})})})})})}),
          C({S("sort"), V("search_sorted")}),
          C({S("foreach"), V("search_entry"), V("search_sorted"),
              C({S("push_back"), V("search_titles"), C({S("elem"), V("search_entry"), I(0)})}),
              C({S("push_back"), results, C({S("elem"), V("search_entry"), I(1)})})}),
          C({S("if_else"), C({S("size"), results}),
              C({S("do"), C({S("song_search.lst"), S("set_data"), V("search_titles")}),
                  C({S("song_search.lst"), S("set_selected"), I(0)}),
                  This("update_search_mode", {S("TRUE")}), This("rbbz_scroll_search")}),
              C({S("do"), C({S("shell_sfx"), S("play_purchase_error")}),
                  This("update_search_mode", {S("FALSE")})})})})}));
  panel.kids.push_back(Member("rbbz_scroll_search", {
      C({S("if"), ListPos("song_search.lst"), C({S("do"),
          C({S("songs.lst"), S("set_selected"), C({Provider(), S("get_position"),
              C({S("elem"), results, Pos("song_search.lst")})})}),
          This("update_current_song")})})}));
  panel.kids.push_back(Member("virtual_keyboard_result_msg", {A({V("ok"), V("text")}),
      C({S("if"), V("ok"), This("search_for", {Normalized(V("text"))})})}));
  return true;
}

// The memory-backed search list in the Ultimate record holds native song IDs,
// resolving preview and playback against that same native provider.
bool PatchSearch(Node& panel) {
  auto* search = Method(panel, "search_for");
  auto* mode = Method(panel, "update_search_mode");
  auto* unload = Method(panel, "unload");
  if (!search || !mode || !unload || search->kids.size() < 3) return false;
  const Node building = P("rbbz_search_built");
  const Node results = P("results");
  search->kids.insert(search->kids.begin() + 2, {
      C({S("set"), P("rbbz_previous_result"),
          C({S("if_else"), C({S("&&"), P("search_mode"), ListPos("song_search.lst")}),
              C({S("elem"), results, Pos("song_search.lst")}), I(0)})}),
      C({S("set"), P("rbbz_previous_result_pos"),
          C({S("if_else"), P("search_mode"), Pos("song_search.lst"), I(0)})})});
  search->kids.insert(search->kids.begin() + 4, {
      C({S("set"), P("rbbz_query"), V("string")}), C({S("set"), building, S("TRUE")}),
      W("search"), BuildProvider(), C({S("songs.lst"), S("refresh")})});
  search->kids.push_back(C({S("if"), P("search_mode"), C({S("do"),
      C({S("song_search.lst"), S("set_selected"), C({S("min"), P("rbbz_previous_result_pos"),
          C({S("-"), C({S("size"), results}), I(1)})})}),
      C({S("foreach_int"), V("previous_result_index"), I(0), C({S("size"), results}),
          C({S("if"), C({S("=="), P("rbbz_previous_result"), C({S("elem"), results, V("previous_result_index")})}),
              C({S("song_search.lst"), S("set_selected"), V("previous_result_index")})})}),
      This("component_scroll", {I(0), I(0), I(0)})})}));
  mode->kids.push_back(C({S("if"), C({S("&&"), C({S("!"), V("bool")}), building}),
      C({S("do"), C({S("set"), building, S("FALSE")}), W("ordinary"), SelectionAtCurrentId()})}));
  unload->kids.insert(unload->kids.begin() + 1, {C({S("set"), building, S("FALSE")}), W("ordinary")});
  return true;
}

bool AddVersionResults(Node& panel, Node& screen, bool management) {
  auto* select = Method(panel, "SELECT_MSG");
  auto* buttons = Method(panel, "BUTTON_DOWN_MSG");
  auto* scroll = Method(panel, "SCROLL_MSG");
  auto* enter = Method(panel, "enter");
  auto* exit = Method(screen, "exit");
  auto* search = Method(panel, "search_for");
  if (!select || !buttons || !scroll || !enter || !exit || !search) return false;

  const Node mode = P("rbbz_version_mode");
  const Node manage = P("rbbz_version_manage");
  const Node from_search = P("rbbz_version_from_search");
  const Node parent_id = P("rbbz_version_parent_id");
  const Node parent_pos = P("rbbz_version_parent_pos");
  const Node result_pos = Pos("song_search.lst");
  const Node result_selected = ListPos("song_search.lst");
  const Node results = P("results");
  const Node search_mode = P("search_mode");
  const Node current_id = This("get_current_song_id");
  const auto set = [](Node prop, Node value) { return C({S("set"), std::move(prop), std::move(value)}); };
  const auto position = [](Node id) { return C({Provider(), S("get_position"), std::move(id)}); };
  const auto data = [](Node titles) { return C({S("song_search.lst"), S("set_data"), std::move(titles)}); };
  const auto selected = [](Node pos) { return C({S("song_search.lst"), S("set_selected"), std::move(pos)}); };
  const auto footer = [](std::string_view action, std::string_view token = {}) {
    if (token.empty()) return C({S("InlineHelp.ihp"), S("clear_action_token"), S(action)});
    return C({S("InlineHelp.ihp"), S("set_action_token"), S(action), S(token)});
  };
  const auto wrap = [](Node& method, Node condition, Node action) {
    std::vector<Node> original{S("do")};
    for (size_t i = 1; i < method.kids.size(); ++i) original.push_back(std::move(method.kids[i]));
    method.kids.resize(1);
    method.kids.push_back(C({S("if_else"), std::move(condition), std::move(action), C(std::move(original))}));
  };
  const Node has_versions = C({S("file_exists"), VersionPath("has-versions", current_id)});
  const Node show_versions = C({S("&&"), C({S("!"), mode}), C({S("!"), Q("refresh-view")}),
      C({S("!"), C({S("ui"), S("in_transition")})}), has_versions});
  const auto is_action = [](std::string_view action) { return C({S("=="), V("action"), S(action)}); };
  if (management) {
    auto* manage_selected = Method(panel, "rbbz_manage_selected");
    if (!manage_selected) return false;
    wrap(*manage_selected, C({S("&&"), mode, manage}), I(1));
    wrap(*manage_selected, show_versions, This("rbbz_open_versions", {S("TRUE")}));
    wrap(*select, C({S("&&"), mode, manage, C({S("=="), V("component"), S("song_search.lst")})}),
         C({S("do"), This("rbbz_manage_song_version"), I(1)}));
  }
  const Node result_component = C({S("=="), V("component"), S("song_search.lst")});
  wrap(*select, C({S("&&"), show_versions, C({S("||"), result_component,
      C({S("=="), V("component"), S("songs.lst")})})}), This("rbbz_open_versions", {S("FALSE")}));
  wrap(*buttons, C({S("&&"), mode, is_action("kAction_Cancel")}), This("rbbz_close_versions"));
  wrap(*buttons, C({S("&&"), mode, is_action("kAction_Start")}), I(1));
  wrap(*scroll, mode, This("rbbz_scroll_version"));
  enter->kids.insert(enter->kids.begin() + 1, W("version-routes"));
  enter->kids.insert(enter->kids.end() - 1, C({S("if"), Q("rebuild-ordinary"), SelectionAtCurrentId()}));
  exit->kids.insert(exit->kids.begin() + 1, {
      C({S("song_select_panel"), S("rbbz_leave_versions")})});

  const Node labels = V("version_labels");
  const Node id = V("version_id");
  const Node song = V("version_song");
  const Node entries = V("version_entries");
  const Node index = V("version_index");
  const Node empty_array = C({S("array"), I(0)});
  const Node build_labels = C({S("do"), A({V("label_ids"), results}), set(results, empty_array),
      C({S("foreach"), id, V("label_ids"), C({S("do"), A({song, This("rbbz_song_for_version_id", {id})}),
          C({S("if"), song, C({S("push_back"), labels, C({song, S("title")})}),
              C({S("push_back"), results, id})})})})});
  const auto restore_result = [&](Node old_id, Node fallback) {
    return C({S("do"), selected(C({S("min"), std::move(fallback),
        C({S("-"), C({S("size"), results}), I(1)})})),
        C({S("foreach_int"), index, I(0), C({S("size"), results}),
            C({S("if"), C({S("=="), std::move(old_id), C({S("elem"), results, index})}), selected(index)})})});
  };
  search->kids.insert(search->kids.end() - 1, C({S("if"), C({S("&&"), search_mode, Q("versions-available")}),
      This("rbbz_group_search")}));
  panel.kids.insert(panel.kids.end(), {
      A({S("rbbz_version_mode"), S("FALSE")}), A({S("rbbz_version_manage"), S("FALSE")}),
      A({S("rbbz_version_from_search"), S("FALSE")}), A({S("rbbz_version_parent_id"), I(0)}),
      A({S("rbbz_version_parent_pos"), I(0)}),
      Member("rbbz_song_for_version_id", {A({V("requested_version")}),
          C({S("do"), A({V("requested_position"), position(V("requested_version"))}),
              A({V("requested_song"), C({S("if_else"), C({S(">="), V("requested_position"), I(0)}),
                  C({Provider(), S("get_metadata"), V("requested_position")}), I(0)})}),
              C({S("if_else"), C({S("&&"), V("requested_song"),
                  C({S("=="), C({V("requested_song"), S("id")}), V("requested_version")})}),
                  V("requested_song"), I(0)})})}),
      Member("rbbz_group_search", {
          C({S("do"), A({entries, results}), A({labels, empty_array}), set(results, empty_array),
              C({S("foreach"), V("match_id"), entries, C({S("do"),
                  A({id, VersionRepresentative(V("match_id"))}),
                  C({S("unless"), C({S("find_elem"), results, id}), C({S("push_back"), results, id})})})}),
              build_labels, data(labels)})}),
      Member("rbbz_open_versions", {A({V("manage_versions")}),
          set(from_search, search_mode), set(manage, V("manage_versions")), set(parent_id, current_id),
          set(parent_pos, C({S("if_else"), from_search, result_pos, Pos("songs.lst")})),
          C({S("write_file"), VersionPath("open-versions", parent_id), I(0)}),
          set(mode, S("TRUE")), This("rbbz_refresh_versions", {I(0), I(0)}), W("view-current"), I(1)}),
      Member("rbbz_refresh_versions", {A({V("old_version_id"), V("old_version_pos")}),
          W("versions-provider"), BuildProvider(), C({S("songs.lst"), S("refresh")}),
          set(results, R("version-ids")),
          C({S("do"), A({labels, empty_array}), build_labels,
              C({S("if_else"), C({S(">"), C({S("size"), results}), I(1)}),
                  C({S("do"), data(labels), restore_result(V("old_version_id"), V("old_version_pos")),
                      This("update_search_mode", {S("TRUE")}), This("rbbz_scroll_version")}),
                  This("rbbz_close_versions")})})}),
      Member("rbbz_scroll_version", {
          C({S("if"), result_selected, C({S("songs.lst"), S("set_selected"),
              position(C({S("elem"), results, result_pos}))}), This("update_current_song")}),
          footer("kAction_Start"), footer("kAction_Option")}),
      Member("rbbz_close_versions", {
          set(mode, S("FALSE")), set(P("rbbz_search_built"), S("FALSE")),
          This("update_search_mode", {S("FALSE")}), W("ordinary"),
          footer("kAction_Start", "search"), footer("kAction_Option", "shortcuts"),
          C({S("if_else"), from_search,
              C({S("do"), This("search_for", {P("rbbz_query")}),
                  C({S("if"), search_mode, restore_result(VersionRepresentative(parent_id), parent_pos),
                      This("component_scroll", {I(0), I(0), I(0)})})}),
              C({S("do"), BuildProvider(), C({S("songs.lst"), S("refresh")}),
                  C({S("if"), Count("songs.lst"), C({S("do"),
                      A({id, VersionRepresentative(parent_id)}),
                      C({S("songs.lst"), S("set_selected"), C({S("if_else"),
                          This("rbbz_song_for_version_id", {id}), position(id),
                          C({S("min"), parent_pos, C({S("-"), Count("songs.lst"), I(1)})})})})})}),
                  This("update_current_song")})}), W("view-current"), I(1)}),
      Member("rbbz_leave_versions", {
          set(mode, S("FALSE")),
          footer("kAction_Start", "search"), footer("kAction_Option", "shortcuts")})});
  return true;
}

// Package browsing uses the same list and detail widgets as Search. Its rows
// come from the captured package membership, including explicitly hidden songs.
bool AddPackageResults(Node& panel, Node& screen, bool portrait, const Node& compact) {
  auto* select = Method(panel, "SELECT_MSG");
  auto* buttons = Method(panel, "BUTTON_DOWN_MSG");
  auto* scroll = Method(panel, "SCROLL_MSG");
  auto* enter = Method(screen, "enter");
  auto* exit = Method(screen, "exit");
  if (!select || !buttons || !scroll || !enter || !exit) return false;

  const Node mode = P("rbbz_package_mode");
  const Node old_search = P("rbbz_package_old_search");
  const Node old_id = P("rbbz_package_old_id");
  const Node old_pos = P("rbbz_package_old_pos");
  const Node old_result = P("rbbz_package_old_result");
  const Node results = P("results");
  const Node result_pos = Pos("song_search.lst");
  const Node result_selected = ListPos("song_search.lst");
  const Node manage = C({S(kLibraryPanel), S("show_manage")});
  const auto guarded = [&](Node& method, Node package) {
    std::vector<Node> normal{S("do")};
    for (size_t i = 1; i < method.kids.size(); ++i) normal.push_back(std::move(method.kids[i]));
    method.kids.resize(1);
    method.kids.push_back(C({S("if_else"), mode, std::move(package), C(std::move(normal))}));
  };
  guarded(*select, C({S("do"), C({S("if"), C({S("=="), V("component"), S("song_search.lst")}),
      This("rbbz_manage_package_member")}), I(1)}));
  guarded(*scroll, C({S("if"), result_selected, This("rbbz_scroll_package")}));
  guarded(*buttons, C({S("switch"), V("action"), Choice("kAction_Cancel", "rbbz_close_package"),
      Choice("kAction_Confirm", "rbbz_manage_package_member"),
      Choice("kAction_ShellOption", "rbbz_manage_package_member"),
      A({S("kAction_Option"), C({S("if"), compact, This("rbbz_manage_package_member")}), I(1)}),
      A({S("kAction_Up"), Unhandled()}), A({S("kAction_Down"), Unhandled()}), I(1)}));
  enter->kids.push_back(C({S("if"), Q("package-from-store"),
      C({S("song_select_panel"), S("rbbz_show_package")})}));
  exit->kids.push_back(C({S("song_select_panel"), S("set"), S("rbbz_package_mode"), S("FALSE")}));

  const auto footer = [](std::string_view action, std::string_view token) {
    if (token.empty()) return C({S("InlineHelp.ihp"), S("clear_action_token"), S(action)});
    return C({S("InlineHelp.ihp"), S("set_action_token"), S(action), S(token)});
  };
  const Node labels = V("package_labels");
  const Node index = V("package_index");
  const Node id = V("package_id");
  const Node match = C({S("file_exists"),
      C({S("sprintf"), T("rbbz-manage/card-match/%i/%i"), index, id})});
  panel.kids.insert(panel.kids.end(), {
      A({S("rbbz_package_mode"), S("FALSE")}), A({S("rbbz_package_old_search"), S("FALSE")}),
      A({S("rbbz_package_old_id"), I(0)}), A({S("rbbz_package_old_pos"), I(0)}),
      A({S("rbbz_package_old_result"), I(0)}),
      Member("rbbz_show_package", {
          C({S("unless"), mode, C({S("do"),
              C({S("set"), old_search, P("search_mode")}),
              C({S("set"), old_result, result_pos}),
              C({S("set"), old_id, This("get_current_song_id")}),
              C({S("set"), old_pos, Pos("songs.lst")}),
              W("package-provider"), BuildProvider(), C({S("songs.lst"), S("refresh")})})}),
          C({S("set"), mode, S("TRUE")}), Show("song_select_panel", true),
          SetFocusPanel(S("song_select_panel")),
          C({S("do"), A({labels, R("rows")}),
              C({S("set"), results, C({S("array"), I(0)})}),
              C({S("foreach_int"), index, I(0), C({S("size"), labels}),
                  C({S("do"), A({id, C({S("song_mgr"), S("get_song_id_from_short_name"),
                      C({S("read_file"), C({S("sprintf"), T("rbbz-manage/card-key/%i"), index})})})}),
                      C({S("push_back"), results, C({S("if_else"), match, id, I(0)})})})}),
              C({S("song_search.lst"), S("set_data"), labels})}),
          C({S("song_search.lst"), S("set_selected"), R("focus")}),
          This("update_search_mode", {S("TRUE")}), This("rbbz_scroll_package")}),
      Member("rbbz_scroll_package", {
          C({S("do"), A({id, C({S("elem"), results, result_pos})}),
              C({S("songs.lst"), S("set_selected"), C({S("if_else"), id,
                  C({Provider(), S("get_position"), id}), I(0)})}),
              This("update_current_song"),
              C({S("unless"), id, Label("artist.lbl", T(""))})}),
          footer("kAction_Start", ""),
          footer("kAction_ViewModify", ""), footer("kAction_Option", ""),
          footer("kAction_Confirm", "select"), This("rbbz_manage_hint", {result_selected}), I(1)}),
      Member("rbbz_manage_package_member", {
          C({S("if"), result_selected, C({S("do"),
              C({S("write_file"), C({S("sprintf"), T("rbbz-manage/row/%i"), result_pos}), I(0)}),
              This("stop_preview_audio"), manage})}), I(1)}),
      Member("rbbz_close_package", {
          W("back"), This("stop_preview_audio"), C({S("set"), mode, S("FALSE")}),
          C({S("set"), P("rbbz_search_built"), S("FALSE")}),
          This("update_search_mode", {S("FALSE")}),
          C({S("unless"), P("rbbz_version_mode"), W("ordinary")}),
          footer("kAction_ShellOption", ""), footer("kAction_Start", "search"),
          footer("kAction_Option", "shortcuts"),
          C({S("if_else"), C({S("&&"), Q("package-from-store"), C({S("!"), Q("deleted")})}),
              C({S("do"), W("package-return-store"), C({S("ui"), S("pop_screen")})}),
              C({S("do"), C({S("if_else"), P("rbbz_version_mode"),
                  This("rbbz_refresh_versions", {old_id, old_result}),
                  C({S("if_else"), old_search, C({S("do"), This("search_for", {P("rbbz_query")}),
                      C({S("if"), P("search_mode"),
                          C({S("song_search.lst"), S("set_selected"), old_result}),
                          This("component_scroll", {I(0), I(0), I(0)})})}),
                      C({S("do"), BuildProvider(), C({S("songs.lst"), S("refresh")}),
                          C({S("if"), Count("songs.lst"), C({S("songs.lst"), S("set_selected"),
                              C({S("if_else"), old_id, C({Provider(), S("get_position"), old_id}),
                                  C({S("min"), old_pos, C({S("-"), Count("songs.lst"), I(1)})})})})}),
                          This("update_current_song")})})}), manage})}), I(1)})});
  if (portrait) {
    auto& open = Method(panel, "rbbz_show_package")->kids;
    open.insert(open.end(), {Show("sorting.lbl", false), Show("portrait_search.lbl", false),
        Label("portrait_package_title.lbl", C({S("elem"), R("text"), I(0)})),
        Show("portrait_package_title.lbl", true)});
    auto& close = Method(panel, "rbbz_close_package")->kids;
    close.insert(close.begin() + 4, {Show("portrait_package_title.lbl", false), Show("portrait_search.lbl", true)});
    exit->kids.push_back(C({S("song_select_panel"), S("rbbz_clear_package_title")}));
    panel.kids.push_back(Member("rbbz_clear_package_title", {Show("portrait_package_title.lbl", false),
        Show("portrait_search.lbl", true)}));
  }
  return true;
}

}  // namespace

Node SelectLocale() {
  return C({S("write_file"), C({S("sprintf"), T("rbbz-manage/locale/%s"),
      C({S("localize"), S("rbbz_manage_locale")})}), I(0)});
}

bool AddPanel(std::vector<Node>* roots, bool store, std::string* error, std::optional<float> portrait) {
  if (!roots) return Refuse(error, "no management record");
  const auto* name = store ? kStorePanel : kLibraryPanel;
  const auto* card = store ? "rbbz_store_manage_card" : "rbbz_song_manage_card";
  if (Object(*roots, name)) return true;
  auto* screen = Object(*roots, store ? "store_info_screen" : "song_select_screen");
  auto* panels = screen ? Method(*screen, "panels") : nullptr;
  if (!panels) return Refuse(error, "management screen is missing its panel list");
  panels->kids.push_back(S(name));
  panels->kids.push_back(S(card));
  roots->insert(roots->begin(), {CardDefinition(card),
      PanelDefinition(name, card, store ? "store_info_panel" : "song_select_panel", store, portrait)});
  return true;
}

bool EnsureLibrarySearch(std::vector<Node>* roots, std::string* error) {
  auto* panel = roots ? Object(*roots, "song_select_panel") : nullptr;
  if (!panel) return Refuse(error, "song selection panel is missing");
  if (!Method(*panel, "search_for") && !AddRetailSearch(*panel))
    return Refuse(error, "retail search entry could not be composed");
  return true;
}

bool AddLibraryRoutes(std::vector<Node>* roots, bool management, std::string* error,
                      std::optional<float> portrait, bool mobile) {
  if (!roots) return Refuse(error, "no song selection record");
  auto staged = *roots;
  auto* panel = Object(staged, "song_select_panel");
  auto* screen = Object(staged, "song_select_screen");
  if (!panel || !screen) return Refuse(error, "song selection objects are missing");
  if (management && !Method(*panel, "search_for") && !AddRetailSearch(*panel))
    return Refuse(error, "retail search entry could not be composed");
  auto* update = Method(*panel, "update_current_song");
  auto* buttons = Method(*panel, "BUTTON_DOWN_MSG");
  auto* enter = Method(*panel, "enter");
  auto* select = Method(*panel, "SELECT_MSG");
  auto* exit = Method(*screen, "exit");
  auto* manage = buttons ? FindCase(*buttons, "kAction_ShellOption") : nullptr;
  auto* option = buttons ? FindCase(*buttons, "kAction_Option") : nullptr;
  if (!update || !manage || !option || !enter || !select || !exit)
    return Refuse(error, "song selection handlers changed");
  const bool search = Method(*panel, "search_for") != nullptr;
  enter->kids.insert(enter->kids.begin() + 1, W("ordinary"));
  enter->kids.push_back(W("view-current"));
  exit->kids.push_back(W("ordinary"));
  if (search) {
    exit->kids.push_back(C({S("song_select_panel"), S("set"), S("rbbz_search_built"), S("FALSE")}));
    exit->kids.push_back(C({S("song_select_panel"), S("update_search_mode"), S("FALSE")}));
  }
  const Node random_row = This("is_play_random_song", {Pos("songs.lst")});
  std::vector<Node> select_body{S("do")};
  for (size_t i = 1; i < select->kids.size(); ++i) select_body.push_back(std::move(select->kids[i]));
  select->kids.resize(1);
  select->kids.push_back(C({S("if_else"),
      C({S("||"), Q("launch-blocked"), C({S("&&"), Q("ordinary-empty"), random_row})}),
      I(1), C({S("if_else"), Q("refresh-view"),
          C({S("do"), This("rbbz_refresh_visibility"), I(1)}), C(std::move(select_body))})}));

  const Node compact = mobile ? C({S("read_file"), T("rbbz-mobile-layout/songs/portrait")})
                              : S(portrait ? "TRUE" : "FALSE");
  const Node manage_hint = This("rbbz_manage_hint", {S("TRUE")});
  const Node clear_hint = This("rbbz_manage_hint", {S("FALSE")});
  if (!management && (mobile || portrait)) {
    std::vector<Node> original{S("unless"), compact};
    for (size_t i = 1; i < option->kids.size(); ++i) original.push_back(std::move(option->kids[i]));
    *option = A({S("kAction_Option"), C(std::move(original))});
  }
  if (management) {
    const Node trial = C({S("trial_mgr"), S("get_trial_mode")});
    const auto restricted = [&](Node song) {
      return C({S("&&"), trial, C({S("!"), C({std::move(song), S("trial_song")})})});
    };
    // The native "if" builtin returns integer zero even after executing its body.
    // Use the existing selected-song branch for drawing and the panel's native
    // getter for the press, so no statement result is interpreted as metadata.
    auto* selection_branch = SelectedSongBranch(*update);
    const Node version_manage = C({S("&&"), P("rbbz_version_mode"), P("rbbz_version_manage")});
    if (!selection_branch ||
        !ReplaceShellOptionHint(selection_branch->kids[2],
            C({S("if_else"), C({S("||"), version_manage, restricted(V("selected_song"))}), clear_hint, manage_hint})) ||
        !ReplaceShellOptionHint(selection_branch->kids[3],
            C({S("if_else"), Q("refresh-needed"), manage_hint, clear_hint})))
      return Refuse(error, "native selected-song footer changed");
    const Node ordinary_view = search ? C({S("!"), P("search_mode")}) : S("TRUE");
    update->kids.push_back(C({S("if"), ordinary_view,
        C({S("if_else"), Q("ordinary-empty"),
            C({S("do"), Show("songs.lst", false), Show("scroller.grp", false),
                C({S("artist.lbl"), S("set_token_fmt"), S("rbbz_music_library_empty")})}),
            C({S("do"), Show("songs.lst", true), Show("scroller.grp", mobile || !portrait)})})}));
    if (auto* shortcuts = Method(*panel, "show_shortcuts")) {
      std::vector<Node> body{S("unless"), Q("ordinary-empty")};
      for (size_t i = 1; i < shortcuts->kids.size(); ++i) body.push_back(std::move(shortcuts->kids[i]));
      body.push_back(clear_hint);
      shortcuts->kids.resize(1);
      shortcuts->kids.push_back(C(std::move(body)));
    }
    // Mounting a cover can notify the library's normal preview handler while
    // the list is behind Manage.
    if (auto* preview = Method(*panel, "start_preview_audio"); preview && preview->kids.size() > 2) {
      std::vector<Node> body{S("if"), C({S("||"), C({S("!"), Q("active")}),
          C({S("&&"), P("rbbz_package_mode"), Q("package")})})};
      for (size_t i = 2; i < preview->kids.size(); ++i) body.push_back(std::move(preview->kids[i]));
      preview->kids.resize(2);
      preview->kids.push_back(C(std::move(body)));
    }
    if (buttons->kids.size() == 2 && buttons->kids[1].kids.size() == 4) {
      if (auto* cancel = FindCase(buttons->kids[1].kids[2], "kAction_Cancel"))
        cancel->kids.push_back(This("update_current_song"));
    }
    const Node show_manage = C({S(kLibraryPanel), S("show_manage")});
    const Node run_manage = C({S("unless"), C({S("ui"), S("in_transition")}), SelectLocale(),
        C({S("if_else"), Q("refresh-needed"),
            C({S("do"), W("reopen-refresh"), This("stop_preview_audio"), show_manage}),
            C({S("do"), A({V("managed_song"), This("get_current_song")}),
                C({S("if"), V("managed_song"),
                    C({S("unless"), restricted(V("managed_song")),
                        C({S("write_file"), C({S("sprintf"), T("rbbz-manage/song/%i/%i/%s"),
                            C({V("managed_song"), S("id")}), C({V("managed_song"), S("is_on_disc")}),
                            C({V("managed_song"), S("short_name")})}), I(0)}),
                        This("stop_preview_audio"), show_manage})})})})});
    *manage = Choice("kAction_ShellOption", "rbbz_manage_selected");
    if (mobile || portrait) {
      std::vector<Node> original{S("do")};
      for (size_t i = 1; i < option->kids.size(); ++i) original.push_back(std::move(option->kids[i]));
      *option = A({S("kAction_Option"), C({S("if_else"), compact,
          This("rbbz_manage_selected"), C(std::move(original))})});
    }
    panel->kids.push_back(Member("rbbz_manage_song_version", {run_manage, I(1)}));
    panel->kids.push_back(Member("rbbz_manage_selected", {This("rbbz_manage_song_version")}));
    panel->kids.push_back(Member("rbbz_return_from_manage", {
        C({S("if_else"), C({S("&&"), Q("deleted"), P("rbbz_package_mode")}),
            C({S("do"), This("rbbz_close_package"), W("view-current")}),
            C({S("if_else"), Q("changed"), This("rbbz_refresh_visibility"), This("update_current_song")})})}));
  }
  if (search && !PatchSearch(*panel)) return Refuse(error, "song search lifecycle changed");
  if (search && !AddVersionResults(*panel, *screen, management))
    return Refuse(error, "song versions could not reuse the song search view");
  if (management && !AddPackageResults(*panel, *screen, mobile || portrait.has_value(), compact))
    return Refuse(error, "package results could not reuse the song search view");
  if (management) {
    const Node available = P("rbbz_manage_available");
    const auto set = [&](Node property, Node value) { return C({S("set"), property, value}); };
    const auto token = [](std::string_view name) {
      return C({S("InlineHelp.ihp"), S("set_action_token"), S("kAction_ShellOption"), S(name)});
    };
    panel->kids.push_back(A({S("rbbz_manage_available"), S("FALSE")}));
    const Node hide_manage = C({S("&&"), P("rbbz_version_mode"), P("rbbz_version_manage"),
        C({S("!"), P("rbbz_package_mode")})});
    const Node clear_manage = C({S("InlineHelp.ihp"), S("clear_action_token"), S("kAction_ShellOption")});
    panel->kids.push_back(Member("rbbz_manage_hint", {A({V("manage_available")}),
        set(available, V("manage_available")),
        C({S("if_else"), hide_manage, clear_manage,
            C({S("if_else"), available, token("rbbz_manage"), C({S("if_else"), compact,
                token("rbbz_manage_unavailable"), clear_manage})})})}));
    if (mobile) {
      const Node previous = P("rbbz_manage_compact");
      panel->kids.push_back(A({S("rbbz_manage_compact"), I(uint32_t(-1))}));
      const auto update_hint = C({S("unless"), C({S("=="), previous, compact}),
          set(previous, compact), This("rbbz_manage_hint", {available})});
      if (auto* poll = Method(*panel, "poll")) poll->kids.push_back(update_hint);
      else panel->kids.push_back(Member("poll", {update_hint}));
    }
  }
  panel->kids.push_back(A({S("rbbz_search_built"), S("FALSE")}));
  panel->kids.push_back(A({S("rbbz_query"), T("")}));
  panel->kids.push_back(A({S("rbbz_previous_result"), I(0)}));
  panel->kids.push_back(A({S("rbbz_previous_result_pos"), I(0)}));
  const Node refresh_search = search
      ? C({S("if_else"), P("rbbz_version_mode"),
          This("rbbz_refresh_versions", {This("get_current_song_id"), Pos("song_search.lst")}),
          C({S("if_else"), P("search_mode"), This("search_for", {P("rbbz_query")}), SelectionAtCurrentId()})})
      : SelectionAtCurrentId();
  panel->kids.push_back(Member("rbbz_refresh_visibility", {refresh_search, W("view-current")}));
  const auto poll = C({S("if"), C({S("&&"), Q("refresh-view"), C({S("!"), Q("active")}),
      C({S("!"), C({S("ui"), S("in_transition")})}),
      C({S("=="), C({C({S("ui"), S("current_screen")}), S("focus_panel")}), S("song_select_panel")}),
      C({S("!"), C({S("shortcuts.grp"), S("showing")})})}), This("rbbz_refresh_visibility")});
  if (auto* existing = Method(*panel, "poll")) existing->kids.push_back(poll);
  else panel->kids.push_back(Member("poll", {poll}));
  if (management && !AddPanel(&staged, false, error, portrait)) return false;
  *roots = std::move(staged);
  return true;
}

}  // namespace rb_blitz::ui::song_management
