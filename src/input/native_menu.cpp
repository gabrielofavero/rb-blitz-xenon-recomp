// SPDX-License-Identifier: GPL-2.0-only
// Retail guest ABI and validation: docs/engine/input-flow.md.
#include "assets/texture_override.h"
#include "graphics/preparation_loading.h"
#include "input/native_menu.h"
#include "platform/mobile_window_geometry.h"
#include "hooks/ultimate.h"
#include "input/native_mesh.h"
#include "input/native_list_draw.h"
#include "input/touch_scroll.h"
#include "input/reading_viewport.h"
#include "hooks/hud_layout_runtime.h"
#include "input/inline_help.h"
#include "input/dialog_prompts.h"
#include "input/last_device.h"
#include "input/start_prompt.h"
#include "input/tutorial_text.h"
#include "library/song_management_guest.h"
#include "input/calibration_text.h"
#include "diag/shader_trace.h"
#include "input/remap.h"
#if defined(RB_BLITZ_IOS)
#include "platform/ios_runtime.h"
#endif
#if defined(RB_BLITZ_IOS) || defined(RB_BLITZ_TOUCH_HUD)
#include "input/touch_controls.h"
#endif
#include <rex/ppc/hook.h>
#include <rex/ppc/call.h>
#include <rex/utility.h>
#include <rex/memory/endian.h>
#include "input/touch_controls.h"
#include "settings/runtime_settings.h"
#include "settings/schema.h"
#include "store/store_download_service.h"
#include <rex/diagnostics/compile_trace.h>
#include "input/title_input.h"
#include "hooks/help_observer.h"
#include "hooks/menu_filter.h"
#include "hooks/note_precision.h"
#include "settings/boot.h"
#include "store/store_settings.h"
#include "hooks/action_hint_probe.h"
#include "ui/dtb_author.h"
#include "ui/input_font_scene.h"
#include "ui/achievements_overlay.h"
#include "ui/portrait_menu.h"
#include "ui/tutorial_dialog.h"
#include "ui/portrait_dialog.h"
#include "hooks/portrait_layout.h"
#include "input/portrait_panel.h"
#include "input/portrait_results_pager.h"
#include "input/dialog_target.h"
#include "input/menu_marquee.h"
#include "hooks/render_settings.h"
#include "ui/settings_screen.h"
#include "ui/download_prompt.h"
#include "ui/download_queue_view.h"
#include "ui/help_layout.h"
#include "ui/text_marquee.h"
#include "loading/load_trace.h"
#include "loading/crash_recovery.h"
#include "loading/loading_text.h"
#include "localization/catalog.h"
#include "hooks/content_progress.h"
#include <bit>
#include <chrono>
#include <algorithm>
#include <cstring>
#include <mutex>
#include <string>
#include <array>
#include <unordered_map>
#include <unordered_set>




REX_EXTERN(__imp__sub_824B2958); // UIManager::Poll
REX_EXTERN(__imp__sub_824E6DC8); // UIListDir::BuildDrawState
REX_EXTERN(sub_824B1980);       // UIManager::FocusComponent
REX_EXTERN(sub_824C1938);       // UIList::SetSelected
REX_EXTERN(sub_824C1F08);       // UIList::ScrollComplete
REX_EXTERN(sub_824C1DE8);       // UIList::ScrollStart
REX_EXTERN(__imp__sub_824E07A8); // UIListWidget::CalcXfm
REX_EXTERN(__imp__sub_824E9A90); // UIListLabelElement::Draw
REX_EXTERN(__imp__sub_824E8920); // UIListCustomElement::Draw
REX_EXTERN(__imp__sub_824E0900); // UIListWidget::DrawMesh
REX_EXTERN(__imp__sub_824BFEF0); // UIListMeshElement::Draw
REX_EXTERN(sub_821E14A8);       // Multiply(Vector3, Transform)
REX_EXTERN(sub_821FF4A0);       // RndCam::WorldToScreen
REX_EXTERN(sub_824E3008);       // UIListState::Selected (logical index)
REX_EXTERN(sub_824C0C08);       // UIList::NumData (dispatches to the current provider)
REX_EXTERN(sub_82402DE8);       // ObjectDir::FindObject
REX_EXTERN(__imp__sub_8239E110); // Tutorial: pause for an instruction or resume the lesson
REX_EXTERN(sub_821F12C8);       // RndTransformable::SetWorldXfm
REX_EXTERN(sub_821F13D0);       // RndTransformable::WorldXfm
REX_EXTERN(sub_821F0300);       // RndTransformable::SetWorldDirty
REX_EXTERN(__imp__sub_824BC668); // UILabel::DrawShowing (label +260)
REX_EXTERN(sub_824BA9F8);       // UILabel::LabelStyle
REX_EXTERN(sub_824BAF98);       // UILabel::Update (text rectangle and style layout)
REX_EXTERN(sub_824BC7D0);       // UILabel::SetText
REX_EXTERN(__imp__sub_824BC7D0);
REX_EXTERN(sub_8245C878);       // Symbol(out_slot, chars)
REX_EXTERN(sub_82457F50);       // size-class allocator
REX_EXTERN(sub_823FB260);       // DataArray constructor
REX_EXTERN(sub_82190510);       // DataArray::Release
REX_EXTERN(sub_823F9538);       // DataNode::Str
REX_EXTERN(sub_822DAF38);       // SongsProvider::ShortcutToPos
REX_EXTERN(sub_82462FA0);       // Localize(Symbol, found, Locale*)
REX_EXTERN(sub_824DC0B0);       // UISlider::SetCurrent
REX_EXTERN(__imp__sub_824DC1E8); // UISlider::DrawShowing
REX_EXTERN(__imp__sub_8229FD60); // RndText: cumulative UTF-16 advances during normal layout
REX_EXTERN(sub_8220DB30);       // RndMesh::Sync
REX_EXTERN(__imp__sub_8220DB30);

namespace rb_blitz::input {
namespace {
uint32_t U32(uint8_t* base, uint32_t address) {
  return rex::memory::load_and_swap<uint32_t>(base + address);
}
float F32(uint8_t* base, uint32_t address) { return std::bit_cast<float>(U32(base, address)); }
void Float(uint8_t* base, uint32_t address, float value) {
  rex::memory::store_and_swap<uint32_t>(base + address, std::bit_cast<uint32_t>(value));
}
std::string ObjectName(uint8_t* base, uint32_t object) {
  if (!object) return {};
  auto name = U32(base, object + 32);
  if (!name) return {};
  const char* text = reinterpret_cast<char*>(base + name);
  return std::string(text, strnlen(text, 96));
}
uint32_t ObjectBase(uint8_t* base, uint32_t object) {
  if (!object) return 0;
  const auto table = U32(base, object + 4);
  return table ? object + 4 + U32(base, table + 4) : 0;
}
std::mutex mutex;
MenuMouseQueue queue;
DownloadQueueStickScroll download_queue_stick;
DownloadQueuePadBoundary download_queue_pad;
constexpr std::string_view kDownloadQueuePanel = "rbbz_download_queue_panel";
bool window_focused = false;
uint64_t window_focus_revision = 0;
std::optional<uint64_t> observed_pointer_geometry{0};
bool pointer_geometry_ready = true;
bool PointerGeometryUsable() {
  return pointer_geometry_ready && observed_pointer_geometry == MobilePointerGeometryVersion();
}
std::optional<MenuPoint> menu_pointer;
bool menu_available = false;
bool song_search_shortcut_available = false;
int song_search_shortcut_polls = 0;
bool game_screen_active = false;
bool tutorial_paused = false;
MenuMouseQueue tutorial_pad;
std::optional<MenuBounds> tutorial_target;
uint32_t tutorial_target_frame = 0;
TutorialDialogPress tutorial_press;
bool gameplay_resolution_active = false;
bool portrait_splash_active = false;
PortraitPanelPublisher portrait_panel_state;
DialogTargetPublisher dialog_target_state;
uint32_t current_screen = 0, current_focus = 0;
uint32_t current_panel = 0;
void ResetTutorialPointer() {
  tutorial_target.reset();
  tutorial_press.Reset();
  tutorial_pad.Reset();
}
thread_local uint32_t current_panel_dir = 0, current_dialog_dir = 0, current_input_scope = 0;
thread_local MenuDialogScope dialog_scope = MenuDialogScope::kNone;
thread_local uint32_t setting_prompt_label = 0;
thread_local uint32_t drawing_loading_directory = 0;
thread_local std::unordered_map<uint32_t, std::vector<DialogPromptSpan>> dialog_prompts;
uint64_t screen_generation = 0;
// The current screen's guest object name, used by native mouse navigation.
std::string current_screen_name;
thread_local std::string_view drawing_panel_screen;
thread_local MenuPoint drawing_panel_translation;
enum class ResultsPanel { kNone, kShared, kBreakdown };
thread_local ResultsPanel drawing_results_panel = ResultsPanel::kNone;
std::string_view DrawScreenName() {
  return drawing_panel_screen.empty() ? std::string_view(current_screen_name) : drawing_panel_screen;
}
bool MobileSettingsScreen(std::string_view screen) {
  return screen.starts_with("settings_") || screen.starts_with("cal_") ||
      screen == "av_options_screen" || screen == "av_options_pause_screen" ||
      screen == "credits_screen" || screen == "pause_credits_screen" ||
      screen.starts_with("tutorials_") || screen.starts_with("controller_config");
}
bool PortraitLayoutForScreen(std::string_view screen) {
  if ((screen == "song_select_screen" || screen == "server_connect_screen" ||
       screen == "inbox_screen" || screen == "recommendation_screen" ||
       screen == "messages_update_screen" || screen == ui::screen::kDownloadRefreshScreen ||
       ui::PortraitStoreScreen(screen) || ui::PortraitLibraryTransition(screen) ||
       ui::PortraitResultsScreen(screen) || ui::PortraitResultsTransition(screen) ||
       screen == "powerup_select_screen" || MobileSettingsScreen(screen)) &&
      ui::screen::CurrentMenuConfiguration().DynamicWindowLayout())
    return settings::InterfacePortraitEnabled();
  return settings::AuthoredInterfacePortraitEnabled();
}
bool ControllerPresetScreen(std::string_view screen) {
  return screen == "controller_config_screen" || screen == "controller_config_pause_screen";
}
int PowerupChoiceCategory(std::string_view name) {
  if (name == "active_powerups.lst") return 0;
  if (name == "passive_powerups_a.lst") return 1;
  if (name == "passive_powerups_b.lst") return 2;
  return -1;
}
bool UsesMobileListLayout(std::string_view panel, std::string_view name = {}) {
  if (panel == ui::screen::kDownloadRefreshPanel)
    return name.empty() || name == "options.lst";
  if (panel.starts_with("settings_") || panel == "av_options_panel" ||
      panel == "tutorials_panel" || panel == "cal_welcome_panel" || panel == "credits_panel")
    return name.empty() || name == "options.lst" || name == "checkbox.lst" ||
        name == "cal_mode.lst" || name == "credits.lst";
  if (panel == "song_select_panel")
    return name.empty() || name == "songs.lst" || name == "song_search.lst" || name == "shortcuts.lst";
  if (panel == "powerup_select_panel")
    return name.empty() || name == "powerup_select.lst" || PowerupChoiceCategory(name) >= 0;
  if (panel == "inbox_panel") return name.empty() || name == "songs.lst";
  if (panel == "recommendation_panel")
    return name.empty() || name == "recommendations.lst" || name == "mini_leaders.lst";
  if (panel == "store_menu_panel") return name.empty() || name == "filter.lst";
  if (panel == "store_browser_panel")
    return name.empty() || name == "song.lst" || name == "shortcuts.lst";
  return (panel == "store_info_panel" || panel == "rbbz_download_queue_panel") &&
         (name.empty() || name == "buttons.lst");
}
bool PortraitStoreActive() {
  return ui::screen::CurrentMenuConfiguration().rhythmverse_row && ui::PortraitStoreScreen(DrawScreenName());
}

// The focused list the previous frame's draw identified (see DrawList). Read by the help caption
// observer; 0 when no list has been drawn as the focused component yet.
uint32_t focused_list_drawn = 0;
uint32_t music_list_screen = 0, music_list_frame = 0, observed_menu_frame = 0;

struct DownloadQueueActionTarget {
  MenuBounds bounds;
  int index;
  DownloadQueueRowAction action;
  std::string token;
};
struct Geometry {
  uint32_t list = 0, frame = 0;
  bool horizontal = false;
  MenuBounds bounds;
  std::vector<MenuRow> rows;
  std::optional<MenuBounds> download_viewport;
  std::vector<DownloadQueueActionTarget> download_actions;
  std::optional<MenuBounds> left_arrow, right_arrow;
  // The focused row's logical data index, preserved while the viewport scrolls.
  int selected = -1;
};
thread_local Geometry geometry;
// Portrait touch can use the category icons and captions with either list focused.
// Pointer clicks can also reach categories while the inner choice list has focus.
struct PowerupCategoryTargets {
  struct Caption {
    uint32_t frame = 0;
    MenuBounds bounds;
  };
  uint32_t frame = 0;
  bool inner_open = false;
  bool portrait = false;
  MenuBounds bounds;
  std::vector<MenuRow> rows;
  std::array<Caption, 3> captions;

  int Hit(MenuPoint point) const {
    const int row = HitMenuRow(point, bounds, rows);
    if (row >= 0 && row < int(captions.size())) return row;
    for (const auto& target : rows) {
      if (!target.enabled || target.index < 0 || target.index >= int(captions.size())) continue;
      const auto& caption = captions[target.index];
      if (caption.frame == frame && caption.bounds.Contains(point)) return target.index;
    }
    return -1;
  }
};
PowerupCategoryTargets powerup_categories;
struct PowerupCategorySwitch {
  uint32_t screen, panel, source_list, first_frame;
  uint64_t focus_revision;
  int row;
};
thread_local std::optional<PowerupCategorySwitch> powerup_switch;
// Shared gesture state is protected by mutex; guest draw state stays thread local.
struct TouchTarget {
  uint32_t list = 0, frame = 0;
  MenuBounds bounds;
  float pitch = 0;
  int first = 0, maximum = 0;
  TouchScrollAxis axis = TouchScrollAxis::kVertical;
  std::vector<MenuRow> hold_rows;

  TouchScrollPoint At(MenuPoint point, float x, float y) const {
    const float position = axis == TouchScrollAxis::kHorizontal ? point.x : point.y;
    return {x, y, pitch > 0 ? position / pitch : 0};
  }
  int HoldRow(MenuPoint point) const { return HitMenuRow(point, bounds, hold_rows); }
};
TouchTarget touch_target;
TouchListScroll touch_scroll;
bool touch_captured = false;
int touch_hold_row = -1;
void CheckTouchHoldRow(MenuPoint point) {
  if (touch_hold_row >= 0 && touch_target.HoldRow(point) != touch_hold_row) {
    touch_scroll.CancelTap();
    touch_hold_row = -1;
  }
}
struct PowerupCategoryTouch {
  int row;
  float x, y;
  bool moved = false;
};
std::optional<PowerupCategoryTouch> powerup_category_touch;
struct ReadingTarget {
  uint32_t screen = 0, focus = 0, frame = 0;
  int selection = -1;
  MenuBounds bounds;
  float offset = 0, maximum = 0, pitch = 0;
  bool captured = false;
  TouchListScroll scroll;
};
ReadingTarget reading_target;
struct AudioSliderTarget {
  uint32_t frame = 0;
  MenuBounds bounds;
  int intervals = -1;
};
AudioSliderTarget audio_slider_target;
SliderTouchDrag audio_slider_touch;
struct ResultsFooterHit { MenuBounds bounds; uint16_t button; };
struct ResultsTouchTarget {
  uint32_t frame = 0;
  std::optional<MenuBounds> swipe_area;
  std::array<std::optional<MenuBounds>, 2> indicators;
  std::array<std::optional<ResultsFooterHit>, 2> footer;
};
struct ResultsTouchPress {
  MenuPoint start;
  float x, y;
  bool in_swipe_area = false, moved = false, dragging = false;
};
ResultsTouchTarget results_target;
std::optional<ResultsTouchPress> results_press;
bool results_touch_active = false;
PortraitResultsPager results_pager;
thread_local float results_page_position = 0;
constexpr float kReadingLineStep = 18;
thread_local uint32_t touch_draw_list = 0;
thread_local float touch_draw_position = 0;
thread_local bool touch_hold_down = false;
double TouchTime() {
  return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
}
void ResetListTouch() {
  touch_scroll.Reset();
  touch_captured = false;
  touch_hold_row = -1;
}
void ResetTouchScroll() {
  touch_target = {};
  ResetListTouch();
  reading_target = {};
  audio_slider_target = {};
  audio_slider_touch.Reset();
  results_target = {};
  results_press.reset();
  results_pager.CancelDrag(TouchTime());
  powerup_category_touch.reset();
}
struct PowerupInfoTarget {
  uint32_t screen = 0, focus = 0, frame = 0;
  MenuBounds bounds;
  MenuPoint row;
};
thread_local std::array<PowerupInfoTarget, 3> powerup_info_targets;
thread_local uint32_t powerup_info_screen = 0, powerup_info_frame = 0;
thread_local uint32_t frame_number = 0;
struct HeaderGeometry { uint32_t screen = 0, focus = 0, frame = 0; MenuBounds bounds; };
thread_local std::array<HeaderGeometry, 4> header_geometry;
thread_local std::vector<MenuHintTarget> hint_targets;
struct FooterDraw {
  uint32_t owner;
  std::vector<InlineHelpEntry> entries;
  size_t index, count;
};
thread_local const FooterDraw* drawing_footer = nullptr;
thread_local MenuFooterTouchPress footer_touch_press;
thread_local int clicked_header = -1;
thread_local uint32_t header_click_frame = 0;
thread_local std::string current_panel_name;
thread_local std::string current_panel_scene;
// The last row a draw positively identified as selected. The guest sets the selected
// *slot* to -1 when a scroll left the selection outside the band, so the slot cannot
// be the anchor; this survives that and is reset on every screen or focus change.
thread_local int last_selected_row = -1;
// The mouse's hover ownership and the unhover lift (MouseHighlight in native_menu.h).
// Only a hover the mouse itself set may be lifted when the pointer leaves it; a
// controller's own selection is never touched by mouse motion.
thread_local MouseHighlight mouse_highlight;
thread_local MenuTouchHighlight touch_highlight;
// The scroll-aware hover (MouseScrollFollow in native_menu.h): a scroll the mouse applied moves
// the rows, so the row that comes to rest under the pointer is caught once the burst has drained
// and the drawn frame shows the new view.
thread_local MouseScrollFollow scroll_follow;
struct SliderGeometry {
  uint32_t focus = 0, screen = 0, frame = 0;
  MenuBounds bounds;
};
thread_local std::array<SliderGeometry, 2> slider_geometries;
thread_local int slider_drag = -1;
thread_local uint32_t slider_drag_screen = 0;
thread_local SliderFocusEdit slider_pending;
thread_local std::optional<MenuPoint> slider_button_click;
thread_local uint32_t slider_button_screen = 0;
thread_local Geometry slider_buttons_geometry;
thread_local uint32_t slider_buttons_screen = 0;
thread_local MenuRailDrag rail_drag;
struct SongRailGesture {
  std::vector<MenuRailSection> sections;
  int origin = 0;
  int max_first = 0;
  int target = 0;
  float pointer_y = 0;
  float min_band = 0;

  const MenuRailSection* Section(int first, const MenuRail& rail) const {
    const float per_first = RailPerFirst(rail.bottom - rail.top, rail.thumb_height, max_first);
    return RailSectionAt(sections, first, max_first, per_first, min_band);
  }
};
thread_local SongRailGesture song_rail_gesture;

// The gutter the window thread may arm a drag in: published per draw so input that
// arrives between frames still sees the last confirmed strip, never a retired list.
std::mutex rail_mutex;
MenuRail menu_rail;
MenuRail RailSnapshot() { std::lock_guard lock(rail_mutex); return menu_rail; }
void PublishRail(const MenuRail& rail) { std::lock_guard lock(rail_mutex); menu_rail = rail; }

// All side calls use isolated registers and reserve space below the guest frame.
// Output buffers are above that call's linkage area and survive nested guest calls.
struct GuestCall {
  PPCContext ctx;
  PPCContext& parent;
  uint32_t scratch;
  explicit GuestCall(PPCContext& caller, uint8_t* base, uint32_t bytes = 256)
      : ctx(caller), parent(caller) {
    rex::ppc::OpenCallFrame(ctx, base, bytes);
    scratch = ctx.r1.u32 + 128;
  }
  ~GuestCall() { parent.fpscr = ctx.fpscr; }
};

std::vector<MenuRailSection> ReadSongRailSections(PPCContext& ctx, uint8_t* base, uint32_t list) {
  // UIListState holds the provider actually used by songs.lst. SongsProvider's
  // shortcut array has both symbols and literal strings, depending on the sort.
  constexpr uint32_t kSongsProviderVtable = 0x820445BC;
  const auto provider = U32(base, list + 176 + 32);
  if (!provider || U32(base, provider) != kSongsProviderVtable) return {};
  const auto array = U32(base, provider + 48);
  if (!array) return {};
  const auto count = rex::memory::load_and_swap<uint16_t>(base + array + 8);
  const auto data = U32(base, array);
  if (!data || !count) return {};

  GuestCall call(ctx, base);
  std::vector<MenuRailSection> sections;
  for (uint32_t index = 0; index < count; ++index) {
    const auto node = data + index * 8;
    const auto type = U32(base, node + 4);
    if (type != ui::dtb::kSymbol && type != ui::dtb::kString) continue;
    auto text = rex::ppc::Call<uint32_t>(call.ctx, base, sub_823F9538, node);
    if (!text || !base[text]) continue;
    uint32_t key = text;
    if (type == ui::dtb::kString) {
      rex::ppc::Call<void>(call.ctx, base, sub_8245C878, call.scratch, text);
      key = U32(base, call.scratch);
    }
    const int first = rex::ppc::Call<int>(call.ctx, base, sub_822DAF38, provider, key);
    // Unknown shortcut keys and Random Song both resolve to position zero.
    if (first <= 0) continue;
    if (type == ui::dtb::kSymbol) {
      constexpr uint32_t kLocale = 0x8298D810;
      const auto translated = rex::ppc::Call<uint32_t>(call.ctx, base, sub_82462FA0, key, uint32_t(0), kLocale);
      if (translated && base[translated]) text = translated;
    }
    const auto* chars = reinterpret_cast<const char*>(base + text);
    const auto size = strnlen(chars, 256);
    if (size < 256) sections.push_back({first, std::string(chars, size)});
  }
  std::ranges::stable_sort(sections, {}, &MenuRailSection::first);
  sections.erase(std::unique(sections.begin(), sections.end(),
      [](const auto& a, const auto& b) { return a.first == b.first; }), sections.end());
  return sections;
}

void RefreshMobileSongLoading(PPCContext& ctx, uint8_t* base, uint32_t panel) {
  if (!panel || !PanelDirectoryFromPanel(panel, [base](uint32_t at) { return U32(base, at); }) ||
      !ui::DynamicViewportLayoutActive()) return;
  const auto version = ui::CurrentPortraitViewport().geometry_version;
  const bool portrait = settings::InterfacePortraitEnabled();
  static thread_local uint64_t last_version = 0;
  static thread_local uint32_t last_panel = 0;
  static thread_local bool last_portrait = false;
  if (last_panel == panel && last_version == version && last_portrait == portrait) return;

  // UIPanel::Handle receives its Hmx::Object view and a two-node Message.
  // Use the regular dispatcher so the authored method runs with the panel's
  // type definition and its loaded directory as the script context.
  const auto object = ObjectBase(base, panel);
  const auto handler = object ? rex::ppc::ResolveFunction(U32(base, U32(base, object) + 20)) : nullptr;
  if (!handler) return;
  GuestCall call(ctx, base);
  const auto message = rex::ppc::Call<uint32_t>(call.ctx, base, sub_82457F50, uint32_t(16), uint32_t(16));
  if (!message) return;
  rex::ppc::Call<void>(call.ctx, base, sub_823FB260, message, uint32_t(2));
  constexpr char name[] = "rbbz_mobile_startup_update";
  const uint32_t result = call.scratch + 64;
  std::memcpy(base + call.scratch, name, sizeof(name));
  const auto nodes = U32(base, message);
  rex::ppc::Call<void>(call.ctx, base, sub_8245C878, nodes + 8, call.scratch);
  rex::memory::store_and_swap<uint32_t>(base + nodes + 12, ui::dtb::kSymbol);
  last_panel = panel;
  last_version = version;
  last_portrait = portrait;
  rex::ppc::Call<void>(call.ctx, base, *handler, result, object, message, uint32_t(0));
  const auto result_type = U32(base, result + 4);
  if (result_type == ui::dtb::kInt && U32(base, result) == 1) {
    REXLOG_INFO("mobile_geometry: loading layout version={} portrait={}", version, portrait);
  } else {
    REXLOG_WARN("mobile_geometry: loading layout unavailable version={} result_type={}", version, result_type);
  }
  if (result_type & 0x10) rex::ppc::Call<void>(call.ctx, base, sub_82190510, U32(base, result));
  rex::ppc::Call<void>(call.ctx, base, sub_82190510, message);
}

void UpdatePortraitPanelTranslation(PPCContext& ctx, uint8_t* base, uint32_t transform) {
  if (drawing_panel_screen.empty()) return;
  for (unsigned depth = 0; transform && depth < 16; ++depth) {
    if (ObjectName(base, ObjectBase(base, transform)) == "Parent.trans") {
      const auto world = rex::ppc::Call<uint32_t>(ctx, base, sub_821F13D0, transform);
      const auto fit = hooks::PortraitDrawFit();
      drawing_panel_translation = {F32(base, world + 48) - fit.X(0),
                                   F32(base, world + 56) - fit.Z(0)};
      return;
    }
    const auto parent = U32(base, transform + 0x94);
    if (parent == transform) break;
    transform = parent;
  }
}

uint32_t Focus(PPCContext& ctx, uint8_t* base, uint32_t manager) {
  GuestCall call(ctx, base); call.ctx.r3.u32 = manager;
  sub_824B1980(call.ctx, base);
  return call.ctx.r3.u32;
}
struct RailMap {
  bool known = false;
  uint32_t list = 0;
  int max_first = 0;
};
thread_local RailMap rail_map;
// Resolve how far the focused list can scroll: provider NumData minus the visible row
// count, using the list's own virtual dispatch. Providers and their contents can change
// without changing the focused component (search results, sorting, store refreshes).
bool EnsureRailMap(PPCContext& ctx, uint8_t* base, uint32_t list) {
  GuestCall call(ctx, base);
  call.ctx.r3.u32 = list;
  sub_824C0C08(call.ctx, base);
  const int rows = call.ctx.r3.s32, display = int(U32(base, list + 180));
  if (rows <= 0 || display <= 0) { rail_map = {}; return false; }
  const bool changed = !rail_map.known || rail_map.list != list || rail_map.max_first != std::max(0, rows - display);
  rail_map = {true, list, std::max(0, rows - display)};
  if (changed && rb_blitz::settings::title::mouse_native_trace.Get())
    REXLOG_INFO("native_mouse: scroll rail rows={} numDisplay={} maxFirst={}", rows, display, rail_map.max_first);
  return true;
}
void Context(PPCContext& ctx, uint8_t* base, uint32_t manager) {
  const auto pointer_version = MobilePointerGeometryVersion();
  static thread_local std::optional<uint64_t> last_pointer_geometry{0};
  static thread_local uint32_t pointer_geometry_frame = 0;
  const bool changed_geometry = std::exchange(last_pointer_geometry, pointer_version) != pointer_version;
  if (changed_geometry) pointer_geometry_frame = frame_number;
  const uint32_t screen = U32(base, manager + 44);
  const uint32_t focus = screen ? Focus(ctx, base, manager) : 0;
  const uint32_t panel = screen ? U32(base, screen + 52) : 0;
  const std::string name = ObjectName(base, screen);
  const std::string panel_name = ObjectName(base, ObjectBase(base, panel));
  if (name == "loading_screen" && panel_name == "loading_panel") RefreshMobileSongLoading(ctx, base, panel);
  const std::string focus_name = ObjectName(base, ObjectBase(base, focus));
  if (panel_name != current_panel_name)
    current_panel_scene = ui::screen::PanelScene(panel_name);
  const auto scope = DialogScopeFor(panel_name, focus_name,
      settings::AuthoredInterfacePortraitEnabled() && graphics::GraphicsLoadingPending());
  const bool graphics_preparing = scope == MenuDialogScope::kGraphicsPreparation;
  const uint32_t input_scope = scope == MenuDialogScope::kShortcuts ? focus :
                               scope == MenuDialogScope::kPanel || graphics_preparing ? panel : 0;
  rb_blitz::hooks::PublishActionHints();
  // game_screen owns pause_panel too; its focused panel distinguishes a live song
  // from pause and its nested menus. A transition is never an input destination.
  const bool allowed = screen && U32(base, manager + 16) == 0 &&
      (name != "game_screen" || panel_name == "pause_panel" || scope == MenuDialogScope::kPanel);
  const bool in_song = screen != 0 && name == "game_screen" && panel_name != "pause_panel" &&
      scope != MenuDialogScope::kPanel;
  const bool download_menu = name == "splash_screen" || name == "song_select_screen" ||
      name == "inbox_screen" || name == "recommendation_screen" ||
      name == "powerup_select_screen" || name.starts_with("store_") ||
      name == "prep_offer_for_store_screen" ||
      name.starts_with("results_") || name == "career_results_screen" ||
      name.starts_with("settings_") || name == ui::screen::kDownloadRefreshScreen;
  const bool show_downloads = allowed && download_menu && !name.starts_with("store_info_enum");
  const bool header_transition = ui::PortraitLibraryTransition(name);
  using DownloadView = ui::download_prompt::View;
  ui::download_prompt::Observe(screen,
      show_downloads ? DownloadView::kSafe :
          (download_menu || header_transition) ? DownloadView::kShellTransition : DownloadView::kUnsafe,
      show_downloads && window_focused && scope == MenuDialogScope::kNone &&
          !name.starts_with("settings_") && name != ui::screen::kDownloadRefreshScreen &&
          !SystemUIActive() && !ui::achievements::Active());
  rb_blitz::loading::ObserveRecoveryScreen(name, allowed);
  rb_blitz::content_progress::ObserveScreen(name, panel_name, allowed);
  rb_blitz::diag::shader_trace::ObserveScreen(name, panel_name, focus_name,
                                             U32(base, manager + 16) != 0);
  const bool changed_context = screen != current_screen || focus != current_focus || panel != current_panel ||
      input_scope != current_input_scope || allowed != menu_available;
  // Screen and focus changes clear held gameplay actions without creating an
  // input edge for the new context.
  if (changed_context) InvalidateGameplayInput();
  if (changed_context || changed_geometry) {
    if (input_scope != current_input_scope)
      REXLOG_INFO("native_mouse: dialog context panel={} focus={} scope={:08X}", panel_name,
                  ObjectName(base, ObjectBase(base, focus)), input_scope);
    // A panel-entry refresh may replace the splash provider's row array before
    // its first draw. Never hit-test or dispatch against indices captured from
    // the preceding screen or list generation.
    geometry = {};
    powerup_info_targets = {};
    powerup_info_screen = powerup_info_frame = 0;
    header_geometry = {};
    hint_targets.clear();
    footer_touch_press.Reset();
    clicked_header = -1;
    MenuRail stale; PublishRail(stale);
    last_selected_row = -1;
    rail_map = {};
    rail_drag.Reset();
    song_rail_gesture = {};
    mouse_highlight.Reset();
    touch_highlight.Reset();
    scroll_follow.Reset();
    touch_draw_list = 0;
    if (rb_blitz::settings::title::mouse_native_trace.Get())
      REXLOG_INFO("native_mouse: screen={} panel={} scene={} focus={:08X} available={}",
                  name, panel_name, current_panel_scene, focus, allowed);
  }
  std::lock_guard lock(mutex);
  observed_pointer_geometry = pointer_version;
  pointer_geometry_ready = pointer_version.has_value() &&
      (*pointer_version == 0 || pointer_geometry_frame != frame_number);
  if (changed_context) {
    ResetTouchScroll();
    powerup_categories = {};
    ResetTutorialPointer();
  }
  if (changed_geometry) {
    // Preserve the guest selection and reader position. Discard hit regions
    // and queued pointer actions until the guest has redrawn the same panel.
    queue.Reset();
    menu_pointer.reset();
    touch_target = {};
    ResetListTouch();
    reading_target.bounds = {};
    reading_target.frame = 0;
    reading_target.pitch = 0;
    reading_target.scroll.Reset();
    reading_target.captured = false;
    audio_slider_target = {};
    audio_slider_touch.Reset();
    results_target = {};
    results_press.reset();
    results_pager.CancelDrag(TouchTime());
    powerup_categories = {};
    powerup_category_touch.reset();
    powerup_switch.reset();
    slider_pending.Reset();
    slider_button_click.reset();
    slider_geometries = {};
    slider_buttons_geometry = {};
    slider_drag = -1;
    dialog_target_state.Context({}, frame_number);
    ResetTutorialPointer();
    if (pointer_version && *pointer_version)
      REXLOG_INFO("mobile_geometry: input version={} rebuilding native hit regions", *pointer_version);
  }
  if (scope != dialog_scope && (graphics_preparing || dialog_scope == MenuDialogScope::kGraphicsPreparation))
    queue.Reset();
  if (screen != current_screen) {
    ++screen_generation;
    results_pager = {};
  }
  current_screen = screen; current_focus = focus; menu_available = allowed;
  current_panel = panel;
  const auto& ultimate_provider = ultimate::Provider();
  song_search_shortcut_available = allowed && !PortraitLayoutForScreen(name) &&
      ultimate_provider.active_target && ultimate_provider.payload_present &&
      name == "song_select_screen" && panel_name == "song_select_panel" &&
      (focus_name == "songs.lst" || focus_name == "song_search.lst");
  if (changed_context || !song_search_shortcut_available) song_search_shortcut_polls = 0;
  current_panel_dir = panel ? U32(base, panel + 52) : 0;
  // The overlay observes the UIPanel's loaded directory without changing the
  // directory selection used by the established menu fitting path.
  const auto loaded_panel_dir = PanelDirectoryFromPanel(panel,
      [base](uint32_t address) { return U32(base, address); });
  // The action widgets for Manage and graphics preparation belong to the loaded PanelDir.
  current_dialog_dir = IsSongManagementPanel(panel_name) || graphics_preparing ||
      panel_name == kDownloadQueuePanel ? loaded_panel_dir : current_panel_dir;
  ui::portrait_dialog::Observe(screen, panel, loaded_panel_dir,
      allowed && panel_name == "error_popup_panel");
  current_input_scope = input_scope;
  results_touch_active = !input_scope && PortraitLayoutForScreen(name) &&
      ui::PortraitResultsBreakdown(name);
  dialog_scope = scope;
  observed_menu_frame = frame_number;
  if (current_screen_name != name) current_screen_name = name;
  if (game_screen_active && !in_song) tutorial_paused = false;
  game_screen_active = in_song;
  tutorial_pad.Context(screen, focus, in_song && tutorial_paused &&
      window_focused && pointer_geometry_ready && !SystemUIActive() &&
      !ui::achievements::Active(), panel);
  tutorial_pad.NextFrame();
#if defined(RB_BLITZ_IOS)
  // Start a fresh power sample when entering or leaving timing-sensitive play.
  platform::SetIOSFrameTimingSensitive(in_song || name.starts_with("cal_"));
#endif
  gameplay_resolution_active = GameplayResolutionScreen(name, panel_name, focus_name);
  portrait_splash_active = ui::PortraitSplashScreen(name, panel_name, current_panel_scene) &&
      (!ui::PortraitStoreScreen(name) || ui::screen::CurrentMenuConfiguration().rhythmverse_row);
  portrait_panel_state.Publish((ui::PortraitLibraryScreen(name) || ui::PortraitStoreScreen(name) ||
                                ui::PortraitResultsBreakdown(name) ||
                                name == "career_leaderboard_screen")
                                   ? loaded_panel_dir : current_panel_dir,
                               portrait_splash_active, name);
  current_panel_name = panel_name;
  // The store modal focuses the panel without a UIComponent. Its action
  // labels live in the loaded PanelDir, independent of the focus directory.
  const bool store_dialog = panel_name == kDownloadQueuePanel ||
      ((settings::AuthoredInterfacePortraitEnabled() || ui::screen::CurrentMenuConfiguration().DynamicWindowLayout()) &&
      (panel_name == "rbbz_search_loading_panel" || panel_name == "rbbz_download_panel" ||
       panel_name == "rbbz_library_panel"));
  dialog_target_state.Context({screen, focus, panel, store_dialog ? loaded_panel_dir : current_dialog_dir, input_scope,
      allowed && scope == MenuDialogScope::kPanel, panel_name == "error_popup_panel"}, frame_number);
  download_queue_stick.Context(panel_name == kDownloadQueuePanel);
  download_queue_pad.Context(panel_name == kDownloadQueuePanel);
  queue.Context(screen, focus, allowed && window_focused && pointer_geometry_ready && MouseSupportEnabled() &&
                !SystemUIActive() && !ui::achievements::Active(), panel);
}
// UIListState::Selected - the list's live selection - read with isolated registers like
// every other side call (the same read the hit test's ordering uses).
int SelectedRow(PPCContext& ctx, uint8_t* base, uint32_t list) {
  GuestCall call(ctx, base);
  call.ctx.r3.u32 = list + 176;
  sub_824E3008(call.ctx, base);
  return call.ctx.r3.s32;
}
void SelectMenuRow(PPCContext& ctx, uint8_t* base, uint32_t list, int row) {
  const int selected = SelectedRow(ctx, base, list);
  if (selected == row) return;
  const int direction = row > selected ? 1 : -1;
  GuestCall call(ctx, base);
  auto& c = call.ctx;
  c.r3.u32 = list; c.r4.s32 = row; c.r5.u32 = U32(base, list + 224);
  sub_824C1938(c, base);
  // Refresh providers and send scroll-complete without animating intermediate rows.
  c.r3.u32 = list + 84; c.r4.u32 = list + 176;
  c.r5.s32 = direction; c.r6.u32 = 0;
  sub_824C1DE8(c, base);
  c.r3.u32 = list + 84; c.r4.u32 = list + 176;
  sub_824C1F08(c, base);
  if (rb_blitz::settings::title::mouse_native_trace.Get())
    REXLOG_INFO("native_mouse: selected row={} list={:08X}", row, list);
}
// Returns whether the point named a row of the focused list. When it did not, the mouse's
// own hover ends: a click that does not land on an element cannot press anything, and the
// highlight leaves the frame while the list still shows the row the mouse set (owner rule,
// 2026-10-16 - MouseHighlight in native_menu.h). The guest's selected row itself is never
// written, so the album panel and the controller keep their anchor.
bool Select(PPCContext& ctx, uint8_t* base, MenuPoint point, bool press = false) {
  // The pointer from the last draw is valid only for the same focused component
  // in the immediately preceding frame. Never dereference a retired screen's list.
  if (!geometry.list || geometry.frame + 1 != frame_number ||
      current_focus != geometry.list) return false;
  const int row = HitMenuRow(point, geometry.bounds, geometry.rows);
  if (last_device::Current().using_touch) {
    mouse_highlight.Reset();
    if (press && row >= 0) touch_highlight.Press(geometry.list, row);
    else touch_highlight.Move(geometry.list, row);
  }
  if (rb_blitz::settings::title::mouse_native_trace.Get()) REXLOG_INFO("native_mouse: hit={},{} row={} bounds={},{},{},{}", point.x, point.y, row, geometry.bounds.left, geometry.bounds.top, geometry.bounds.right, geometry.bounds.bottom);
  if (row < 0) {
    const auto left = mouse_highlight.PointerLeft(geometry.list, SelectedRow(ctx, base, geometry.list));
    if (left != MouseHighlight::Leave::kIgnored && rb_blitz::settings::title::mouse_native_trace.Get())
      REXLOG_INFO("native_mouse: unhover list={:08X} highlight={}", geometry.list,
                  left == MouseHighlight::Leave::kLifted ? "off" : "kept");
    return false;
  }
  if (!last_device::Current().using_touch) mouse_highlight.Hover(geometry.list, row);
  SelectMenuRow(ctx, base, geometry.list, row);
  return true;
}
// Move only the viewport, keep the guest's selection row, then notify the providers the
// way the guest's own scroll does. `first` is clamped to the list's own last page; an
// applied scroll ends the hover it owned and arms the scroll-aware catch under `pointer`
// (MouseHighlight/MouseScrollFollow in native_menu.h): the row the pointer was on is
// sliding away, so the highlight lifts and then lands wherever the rows stop.
bool ScrollListTo(PPCContext& ctx, uint8_t* base, uint32_t list, int first,
                  std::optional<MenuPoint> pointer = std::nullopt) {
  const int row = geometry.selected >= 0 ? geometry.selected : last_selected_row;
  if (row < 0) return false;
  if (rail_map.known && rail_map.list == list) first = std::clamp(first, 0, rail_map.max_first);
  else first = std::max(0, first);
  const uint32_t current = U32(base, list + 224);
  if (uint32_t(first) == current) return false;
  const auto left = mouse_highlight.PointerLeft(list, row);
  if (left != MouseHighlight::Leave::kIgnored && rb_blitz::settings::title::mouse_native_trace.Get())
    REXLOG_INFO("native_mouse: unhover list={:08X} highlight={} (scroll)", list,
                left == MouseHighlight::Leave::kLifted ? "off" : "kept");
  if (pointer) scroll_follow.Arm(*pointer);
  else scroll_follow.Reset();
  const int direction = first > int(current) ? 1 : -1;
  GuestCall call(ctx, base);
  auto& c = call.ctx;
  c.r3.u32 = list; c.r4.s32 = row; c.r5.u32 = uint32_t(first);
  sub_824C1938(c, base);
  c.r3.u32 = list + 84; c.r4.u32 = list + 176; c.r5.s32 = direction; c.r6.u32 = 0;
  sub_824C1DE8(c, base);
  c.r3.u32 = list + 84; c.r4.u32 = list + 176;
  sub_824C1F08(c, base);
  if (rb_blitz::settings::title::mouse_native_trace.Get())
    REXLOG_INFO("native_mouse: scrollbar first={} target={} row={} dir={}", current, first, row, direction);
  return true;
}
std::optional<MouseAction> LandscapePresetArrowAt(PPCContext& ctx, uint8_t* base, MenuPoint point);
}

bool MouseSupportEnabled() { return true; }
std::optional<uint64_t> MobilePointerGeometryVersion() {
  if (!settings::schema::CurrentReleaseUsesMobileWindowOrientation()) return 0;
  const auto presented = platform::CurrentPresentedMobileGeometry();
  const auto window = platform::CurrentMobileWindowGeometry();
  if (window.version && window.active && presented.active && window.version == presented.version)
    return window.version;
  return std::nullopt;
}
MenuPoint MenuWindowPointer(float x, float y, int width, int height) {
  const auto geometry = settings::schema::CurrentReleaseUsesMobileWindowOrientation()
      ? platform::CurrentPresentedMobileGeometry() : platform::MobileWindowGeometry{};
  if (geometry.version && width > 0 && height > 0) {
    // Raw fingers arrive in logical coordinates, while the presenter rounds
    // its destination rectangle in drawable pixels.
    x *= float(geometry.drawable_width) / width;
    y *= float(geometry.drawable_height) / height;
    width = geometry.drawable_width;
    height = geometry.drawable_height;
  }
  const bool source_aspect = settings::ReadSdkSetting<bool>("gpu.xenos.present_source_aspect");
  const int frame_height = settings::BootRenderHeight();
  const int frame_width = settings::BootRenderWidth();
  int aspect_width = source_aspect ? (frame_width ? frame_width : frame_height * 16 / 9)
                                  : settings::ReadSdkSetting<int32_t>("ui.video_mode_width");
  int aspect_height = source_aspect ? frame_height : settings::ReadSdkSetting<int32_t>("ui.video_mode_height");
  if (geometry.version) {
    aspect_width = geometry.drawable_width;
    aspect_height = geometry.drawable_height;
  }
  return MenuPointer(x, y, width, height, aspect_width, aspect_height,
      settings::ReadSdkSetting<bool>("gpu.xenos.present_letterbox"),
      settings::ReadSdkSetting<bool>("gpu.xenos.present_allow_overscan_cutoff"),
      settings::ReadSdkSetting<int32_t>("gpu.xenos.present_safe_area_x"),
      settings::ReadSdkSetting<int32_t>("gpu.xenos.present_safe_area_y"));
}

void PreserveMobileList(PPCContext& ctx, uint8_t* base, bool capture) {
  struct Cursor { uint32_t screen, panel, list, first; int selected; };
  static thread_local std::optional<Cursor> saved;
  uint32_t screen, panel, list;
  {
    std::lock_guard lock(mutex);
    screen = current_screen;
    panel = current_panel;
    list = current_focus;
  }
  if (capture) {
    saved.reset();
    if (!list || !UsesMobileListLayout(current_panel_name)) return;
    const auto name = ObjectName(base, ObjectBase(base, list));
    if (name.empty() || !UsesMobileListLayout(current_panel_name, name)) return;
    // First-visible row and logical selection belong to the live UIListState.
    // The list resource can change its display elements without changing its provider.
    const int selected = SelectedRow(ctx, base, list);
    if (selected >= 0) saved = Cursor{screen, panel, list, U32(base, list + 224), selected};
    return;
  }
  const auto previous = std::exchange(saved, std::nullopt);
  if (!previous || previous->screen != screen || previous->panel != panel || previous->list != list) return;
  GuestCall call(ctx, base);
  const auto count = rex::ppc::Call<int32_t>(call.ctx, base, sub_824C0C08, list);
  if (count <= previous->selected) return;
  const int capacity = int(U32(base, list + 180));
  // The compact reader and carousel each show one item. Their visible item
  // must follow the selection when the landscape list previously showed both.
  const auto single_item_list = current_panel_name == "inbox_panel" ? "songs.lst" :
      current_panel_name == "recommendation_panel" ? "recommendations.lst" : nullptr;
  const bool single_item = capacity == 1 && single_item_list &&
      ObjectName(base, ObjectBase(base, list)) == single_item_list;
  const auto first = single_item ? uint32_t(previous->selected)
      : std::min(previous->first, uint32_t(std::max(0, count - capacity)));
  if (SelectedRow(ctx, base, list) == previous->selected && U32(base, list + 224) == first) return;
  rex::ppc::Call<void>(call.ctx, base, sub_824C1938, list, previous->selected, first);
}
bool AnswerMenuHeaderQuery(std::string_view path, bool* answer) {
  constexpr std::string_view prefix = "rbbz-mouse/header/";
  if (!path.starts_with(prefix)) return false;
  *answer = false;
  const auto suffix = path.substr(prefix.size());
  const auto slash = suffix.rfind('/');
  if (slash == std::string_view::npos || slash + 2 != suffix.size() ||
      suffix.back() < '0' || suffix.back() > '3') return true;
  const int target = suffix.back() - '0';
  const auto visibility = rb_blitz::menu_filter::SnapshotRuntimeVisibility();
  if ((target == 1 && !store::Settings()->enabled) ||
      (target == 2 && !visibility.messages) ||
      (target == 3 && !visibility.recommendations)) return true;
  std::lock_guard lock(mutex);
  if (queue.enabled() && PointerGeometryUsable() && MouseSupportEnabled() && header_click_frame == frame_number &&
      suffix.substr(0, slash) == current_panel_name && clicked_header == suffix.back() - '0') {
    *answer = true;
    clicked_header = -1;
  }
  return true;
}
bool MouseMenuAvailable() {
  std::lock_guard lock(mutex);
  return MouseSupportEnabled() && menu_available && window_focused && PointerGeometryUsable();
}
void MouseMenuFocus(bool focused) {
  std::lock_guard lock(mutex);
  if (!HostInputFocused()) song_search_shortcut_polls = 0;
  if (focused != window_focused) ++window_focus_revision;
  if (focused != window_focused && rb_blitz::settings::title::mouse_native_trace.Get())
    REXLOG_INFO("native_mouse: window focus={} queue={}", focused, focused && menu_available && MouseSupportEnabled());
  window_focused = focused;
  if (!focused) {
    ResetTutorialPointer();
    menu_pointer.reset();
    ResetTouchScroll();
    download_queue_stick.Suspend();
  }
  queue.Context(current_screen, current_focus, focused && menu_available &&
                PointerGeometryUsable() && MouseSupportEnabled() &&
                !SystemUIActive() && !ui::achievements::Active(), current_panel);
  // P2 (plan D5): losing the window drops every gameplay hold. The physical layer already
  // reports nothing while unfocused; this makes the *edge* disappear too, so a key released
  // behind another window cannot be delivered as one the guest acted on.
  if (!focused) InvalidateGameplayInput();
}
void QueueMenuMouse(MouseAction action, MenuPoint point) {
  std::lock_guard lock(mutex);
  if (!PointerGeometryUsable()) return;
  ResetListTouch();
  if (action == MouseAction::kMove || action == MouseAction::kAccept) menu_pointer = point;
  if (MouseSupportEnabled()) queue.Push(action, point);
}
void QueueMenuWheel(int delta, MenuPoint point) {
  std::lock_guard lock(mutex);
  if (!PointerGeometryUsable()) return;
  ResetListTouch();
  reading_target.scroll.Reset(); reading_target.captured = false;
  menu_pointer = point;
  if (MouseSupportEnabled()) queue.Wheel(delta, point);
}
void QueueMenuScrollbar(MouseAction action, MenuPoint point) {
  std::lock_guard lock(mutex);
  if (!PointerGeometryUsable()) return;
  ResetListTouch();
  reading_target.scroll.Reset(); reading_target.captured = false;
  if (MouseSupportEnabled()) queue.Scrollbar(action, point);
}
void CancelMenuTouch() {
  std::lock_guard lock(mutex);
  tutorial_press.Reset();
  ResetListTouch();
  reading_target.scroll.Reset(); reading_target.captured = false;
  audio_slider_target = {};
  audio_slider_touch.Reset();
  results_press.reset();
  results_pager.CancelDrag(TouchTime());
  powerup_category_touch.reset();
}
bool QueueMenuTouch(MenuTouchPhase phase, MenuPoint point, float x, float y, double age_seconds) {
  std::lock_guard lock(mutex);
  if (!PointerGeometryUsable()) return true;
  if (tutorial_paused && game_screen_active) {
    const bool on_button = window_focused && tutorial_pad.enabled() && tutorial_target &&
        !SystemUIActive() && !ui::achievements::Active() &&
        tutorial_target_frame + 1 >= observed_menu_frame && tutorial_target->Contains(point);
    menu_pointer = phase == MenuTouchPhase::kCancel ? std::optional<MenuPoint>{} : point;
    if (tutorial_press.Observe(phase, {x, y}, on_button) && tutorial_pad.CanPulse())
      tutorial_pad.PulseButton(MenuHintButton(4));
    return true;
  }
  const double now = TouchTime() - std::max(0.0, age_seconds);
  if (phase == MenuTouchPhase::kCancel || !queue.enabled()) {
    const bool slider_captured = audio_slider_touch.Reset();
    const bool consumed = touch_captured || reading_target.captured || slider_captured ||
                          results_press.has_value() || powerup_category_touch.has_value();
    powerup_category_touch.reset();
    ResetListTouch();
    reading_target.scroll.Reset(); reading_target.captured = false;
    results_press.reset();
    results_pager.CancelDrag(now);
    return consumed;
  }
  const bool slider_touch = phase == MenuTouchPhase::kDown
      ? audio_slider_touch.Begin(point, audio_slider_target.bounds,
          audio_slider_target.frame + 1 >= observed_menu_frame ? audio_slider_target.intervals : -1)
      : audio_slider_touch.Update(point, phase == MenuTouchPhase::kUp);
  if (slider_touch) {
    menu_pointer = point;
    return true;
  }
  if (results_touch_active) {
    const bool fresh = results_target.frame + 1 >= observed_menu_frame;
    if (phase == MenuTouchPhase::kDown) {
      results_press = ResultsTouchPress{point, x, y, fresh && results_target.swipe_area &&
                                                   results_target.swipe_area->Contains(point)};
    }
    menu_pointer = point;
    if (!results_press) return true;
    const float dx = x - results_press->x, dy = y - results_press->y;
    results_press->moved |= std::max(std::abs(dx), std::abs(dy)) > 12;
    if (phase == MenuTouchPhase::kMove && fresh && results_press->in_swipe_area) {
      results_press->dragging |= PortraitResultsPager::Horizontal(dx, dy, 12.f);
      if (results_press->dragging) results_pager.Drag(point.x - results_press->start.x, now);
    }
    if (phase == MenuTouchPhase::kUp) {
      const auto press = *results_press;
      results_press.reset();
      if (!fresh) {
        results_pager.CancelDrag(now);
        return true;
      }
      if (press.in_swipe_area && (press.moved || press.dragging)) {
        results_pager.Release(dx, dy, now);
      } else if (!press.moved) {
        for (size_t i = 0; i < results_target.footer.size(); ++i) {
          const auto& footer = results_target.footer[i];
          if (footer && footer->bounds.Contains(press.start) && footer->bounds.Contains(point)) {
            queue.Push(MouseAction::kAccept, point);
            break;
          }
          const auto& indicator = results_target.indicators[i];
          if (indicator && indicator->Contains(press.start) && indicator->Contains(point)) {
            results_pager.Select(i != 0, now);
            break;
          }
        }
      }
    }
    return true;
  }
  // Portrait category taps carry the row through release so they can open the
  // choices directly, including taps on captions outside the icon bounds.
  const int category = (powerup_categories.portrait || powerup_categories.inner_open) &&
      powerup_categories.frame + 1 >= observed_menu_frame
      ? powerup_categories.Hit(point) : -1;
  if (phase == MenuTouchPhase::kDown) {
    powerup_category_touch.reset();
    if (category >= 0) {
      ResetListTouch();
      powerup_category_touch = PowerupCategoryTouch{category, x, y};
      menu_pointer = point;
      return true;
    }
  }
  if (powerup_category_touch) {
    const float dx = x - powerup_category_touch->x, dy = y - powerup_category_touch->y;
    powerup_category_touch->moved |= std::max(std::abs(dx), std::abs(dy)) > 12;
    menu_pointer = point;
    if (phase == MenuTouchPhase::kUp) {
      const auto press = *powerup_category_touch;
      powerup_category_touch.reset();
      if (!press.moved && press.row == category) {
        if (powerup_categories.portrait) queue.Push(MouseAction::kPowerupCategory, point, category);
        else queue.Push(MouseAction::kAccept, point);
      }
    }
    return true;
  }
  const bool reading_fresh = reading_target.screen == current_screen &&
      reading_target.focus == current_focus && reading_target.frame + 1 >= observed_menu_frame;
  if (phase == MenuTouchPhase::kDown) reading_target.captured = false;
  if (phase == MenuTouchPhase::kDown && reading_fresh && reading_target.pitch > 0 &&
      reading_target.bounds.Contains(point)) {
    ResetListTouch();
    reading_target.scroll.Begin({x, y, point.y / reading_target.pitch},
        reading_target.offset / kReadingLineStep, reading_target.maximum / kReadingLineStep, now);
    reading_target.captured = true;
    menu_pointer = point;
    return true;
  }
  if (reading_target.captured) {
    const TouchScrollPoint at{x, y, point.y / reading_target.pitch};
    if (phase == MenuTouchPhase::kMove) reading_target.scroll.Move(at, now);
    else if (phase == MenuTouchPhase::kUp) {
      reading_target.scroll.End(at, now);
      reading_target.captured = false;
    }
    menu_pointer = point;
    return true;
  }
  if (phase == MenuTouchPhase::kDown) {
    reading_target.scroll.Reset();
    if (!touch_target.list || touch_target.list != current_focus ||
        touch_target.frame + 1 < observed_menu_frame ||
        !touch_target.bounds.Contains(point)) {
      ResetListTouch();
      return false;
    }
    touch_hold_row = touch_target.HoldRow(point);
    if (!(touch_target.pitch > 0) && touch_hold_row < 0) {
      ResetListTouch();
      return false;
    }
    touch_scroll.Begin(touch_target.At(point, x, y), touch_target.first,
                       touch_target.maximum, now, touch_target.axis);
    touch_captured = true;
    menu_pointer = point;
    return true;
  }
  if (!touch_captured) return phase == MenuTouchPhase::kMove && touch_scroll.OwnsView();
  const auto at = touch_target.At(point, x, y);
  menu_pointer = point;
  CheckTouchHoldRow(point);
  if (phase == MenuTouchPhase::kMove) touch_scroll.Move(at, now);
  else if (phase == MenuTouchPhase::kUp) {
    // A release can arrive before the guest polls the hold threshold.
    if (touch_hold_row >= 0) {
      touch_scroll.Move(at, now);
      if (touch_scroll.TakeHold(now)) queue.Push(MouseAction::kFocusRow, point, touch_hold_row);
    }
    if (touch_scroll.End(at, now)) {
      if (touch_target.axis == TouchScrollAxis::kHorizontal) touch_scroll.Reset();
      if (touch_target.bounds.Contains(point)) queue.Push(MouseAction::kAccept, point);
    }
    if (!(touch_target.pitch > 0)) touch_scroll.Reset();
    touch_captured = false;
    touch_hold_row = -1;
  }
  return true;
}
bool MouseMenuRailHit(MenuPoint point) {
  const auto rail = RailSnapshot();
  return MouseSupportEnabled() && rail.valid &&
      MenuBounds{rail.left, rail.top, rail.right, rail.bottom}.Contains(point);
}
bool MouseMenuScrollZone(MenuPoint point) {
  // The rail plus a small margin: a click here belongs to the scrollbar even when it
  // misses the strip, so it must not fall through to the A press (a rail-adjacent click
  // used to start the selected song).
  const auto rail = RailSnapshot();
  if (!MouseSupportEnabled() || !rail.valid) return false;
  if (rail.exact_hit) return MenuBounds{rail.left, rail.top, rail.right, rail.bottom}.Contains(point);
  return MenuBounds{rail.left - .022f, rail.top - .025f, rail.right + .020f, rail.bottom + .025f}.Contains(point);
}
uint16_t MenuMousePadState() {
  std::lock_guard lock(mutex);
  return MouseSupportEnabled() && PointerGeometryUsable() ? queue.pulse() : 0;
}
uint16_t SampleMenuMousePadState() {
  std::lock_guard lock(mutex);
  if (!PointerGeometryUsable()) queue.Reset();
  const auto pulse = queue.SamplePad();
  return MouseSupportEnabled() ? pulse : 0;
}
void FilterDownloadQueuePad(uint16_t& buttons, int16_t& right_y, bool available) {
  std::lock_guard lock(mutex);
  buttons = download_queue_pad.Sample(buttons);
  if (download_queue_stick.Sample(right_y, available)) right_y = 0;
}

uint32_t CurrentScreen() {
  std::lock_guard lock(mutex);
  return current_screen;
}
uint32_t CurrentFocus() {
  std::lock_guard lock(mutex);
  return current_focus;
}
uint32_t FocusedListDrawn() {
  std::lock_guard lock(mutex);
  return focused_list_drawn;
}
bool MenuAvailable() {
  std::lock_guard lock(mutex);
  return menu_available;
}
uint64_t MenuScreenGeneration() {
  std::lock_guard lock(mutex);
  return screen_generation;
}
bool MenuScreenIs(std::string_view name) {
  std::lock_guard lock(mutex);
  return DrawScreenName() == name;
}
bool SongSearchShortcutAvailable() {
  std::lock_guard lock(mutex);
  return song_search_shortcut_available;
}
bool QueueSongSearchShortcut() {
  std::lock_guard lock(mutex);
  if (!song_search_shortcut_available || !HostInputFocused() || SystemUIActive() ||
      ui::achievements::Active()) return false;
  song_search_shortcut_polls = 2;
  return true;
}
bool TakeSongSearchShortcut() {
  std::lock_guard lock(mutex);
  if (song_search_shortcut_polls == 0) return false;
  --song_search_shortcut_polls;
  return true;
}
bool MobileListReady() {
  std::lock_guard lock(mutex);
  return UsesMobileListLayout(current_panel_name) && focused_list_drawn &&
         focused_list_drawn == current_focus && music_list_screen == current_screen &&
         music_list_frame + 1 >= observed_menu_frame;
}
bool MainMenuMusicInputAvailable() {
  std::lock_guard lock(mutex);
  return menu_available && current_screen_name == "splash_screen" &&
         focused_list_drawn != 0 && focused_list_drawn == current_focus &&
         music_list_screen == current_screen &&
         (music_list_frame == observed_menu_frame || music_list_frame + 1 == observed_menu_frame);
}
bool GameScreenActive() {
  std::lock_guard lock(mutex);
  return game_screen_active;
}
bool TutorialDialogActive() {
  std::lock_guard lock(mutex);
  return tutorial_paused && game_screen_active;
}
uint16_t SampleTutorialDialogPad() {
  std::lock_guard lock(mutex);
  const auto buttons = tutorial_pad.SamplePad();
  return tutorial_paused && window_focused && PointerGeometryUsable() ? buttons : 0;
}

void SetTutorialPaused(bool paused) {
  {
    std::lock_guard lock(mutex);
    if (tutorial_paused == paused) return;
    tutorial_paused = paused;
    ResetTutorialPointer();
  }
  // A contact already held when the lesson opens or closes cannot act in the
  // next context. Pending touch notes and swipes are released by the song tick.
  touch::CancelGameplay();
}
bool GameplayResolutionActive() {
  std::lock_guard lock(mutex);
  return gameplay_resolution_active;
}
bool PortraitSplashActive() {
  std::lock_guard lock(mutex);
  return portrait_splash_active;
}
bool PortraitInterfaceCropActive(bool compact, bool already_cropped) {
  std::lock_guard lock(mutex);
  return ui::CropPortraitInterface(current_screen_name, portrait_splash_active, compact,
                                   already_cropped);
}
bool PortraitLibraryActive() {
  const auto panel = portrait_panel_state.Snapshot();
  return PortraitLayoutForScreen(panel.screen) && panel.active &&
      (ui::PortraitLibraryScreen(panel.screen) || ui::PortraitLibraryTransition(panel.screen) ||
       panel.screen == "messages_update_screen" || IsSongManagementPanel(current_panel_name));
}
bool PortraitSettingsActive() {
  std::lock_guard lock(mutex);
  return PortraitLayoutForScreen(DrawScreenName()) &&
         (ui::PortraitSettingsScene(current_panel_scene) || ui::PortraitControlsPanel(current_panel_name) ||
          current_panel_name == "av_options_panel" || current_panel_name == "credits_panel" ||
          current_panel_name == "tutorials_panel");
}
bool PortraitConnectionActive() {
  std::lock_guard lock(mutex);
  if (current_panel_name != "server_connect_panel") return false;
  return ui::DynamicViewportLayoutActive() ? settings::InterfacePortraitEnabled()
                                    : settings::AuthoredInterfacePortraitEnabled();
}
bool PortraitCalibrationActive() {
  std::lock_guard lock(mutex);
  return PortraitLayoutForScreen(DrawScreenName()) &&
         (current_panel_name == "cal_audio_panel" || current_panel_name == "cal_visuals_panel" ||
          current_panel_name == "cal_hw_audio_panel" || current_panel_name == "cal_hw_visuals_panel");
}
bool CalibrationMenuActive() {
  std::lock_guard lock(mutex);
  return current_screen_name.rfind("cal_", 0) == 0;
}

void PollMouse(PPCContext& ctx, uint8_t* base, uint32_t manager) {
  ++frame_number;
  clicked_header = -1;
  Context(ctx, base, manager);
  std::optional<MenuMouseEvent> event;
  const bool download_queue = current_panel_name == kDownloadQueuePanel;
  const bool fixed_dialog_list = download_queue ||
      (settings::AuthoredInterfacePortraitEnabled() && IsSongManagementPanel(current_panel_name));
  const bool fresh = geometry.list && geometry.list == current_focus && geometry.frame + 1 == frame_number;
  if (download_queue && !fresh) PublishRail({});
  const auto rail = RailSnapshot();
  const bool railed = fresh && !geometry.horizontal && rail.valid;
  // Retail UIListState rejects another directional input while the viewport is
  // animating (firstShowing != targetShowing). Keep that detent queued instead - except
  // on a railed list, where the wheel advances a plain target and needs no hold.
  const bool can_scroll = !fresh || railed || download_queue ||
      U32(base, current_focus + 224) == U32(base, current_focus + 228);
  const int touch_row = touch_highlight.list == current_focus && current_focus
      ? SelectedRow(ctx, base, current_focus) : -1;
  bool idle = false, enabled = false;
  bool can_pulse = false;
  uint64_t focus_revision = 0;
  int clicked_category = -1;
  bool touching_view = false;
  int stick_step = 0;
  std::optional<float> touch_position;
  std::optional<int> audio_slider_step;
  {
    std::lock_guard lock(mutex);
    if (!PointerGeometryUsable()) queue.Context(current_screen, current_focus, false, current_panel);
    const double now = TouchTime();
    results_page_position = results_pager.Position(now);
    if (!queue.enabled() || !last_device::Current().using_touch ||
        reading_target.frame + 1 < frame_number) {
      reading_target.scroll.Reset(); reading_target.captured = false;
    }
    reading_target.scroll.Advance(now);
    if (reading_target.scroll.OwnsView())
      reading_target.offset = reading_target.scroll.Position() * kReadingLineStep;
    if (!queue.enabled() || !last_device::Current().using_touch || !fresh ||
        touch_target.list != current_focus) {
      ResetListTouch();
    }
    if (download_queue && fresh && queue.enabled()) {
      stick_step = download_queue_stick.TakeStep(now);
      if (stick_step) ResetListTouch();
    }
    if (menu_pointer) {
      CheckTouchHoldRow(*menu_pointer);
      if (touch_hold_row >= 0 && touch_scroll.TakeHold(now))
        queue.Push(MouseAction::kFocusRow, *menu_pointer, touch_hold_row);
    }
    touch_hold_down = touch_hold_row >= 0 && touch_scroll.Holding();
    touch_scroll.Advance(now);
    if (touch_scroll.OwnsView()) {
      touching_view = touch_scroll.Pressed() || touch_scroll.Velocity() != 0;
      if (touching_view && !touch_hold_down) touch_highlight.Reset();
      if (touch_target.pitch > 0) {
        touch_position = touch_scroll.Position();
        if (!touching_view && (fixed_dialog_list || touch_target.axis == TouchScrollAxis::kHorizontal)) {
          // Snap to complete rows and return control to the guest.
          touch_position = std::round(*touch_position);
          touch_scroll.Reset();
        }
      }
    }
    // Focus may be lost and regained while the guest is suspended. Do not
    // turn the release of that abandoned touch into a click on resume.
    static thread_local uint64_t touch_focus_revision = 0;
    if (touch_focus_revision != window_focus_revision) {
      touch_highlight.Reset();
      touch_focus_revision = window_focus_revision;
    }
    if (touch_highlight.list) {
      if (!fresh || !menu_pointer) touch_highlight.Reset();
      else touch_highlight.Move(geometry.list, HitMenuRow(*menu_pointer, geometry.bounds, geometry.rows));
    }
    if (queue.enabled() && !download_queue &&
        touch_highlight.TakeAccept(last_device::Current().using_touch,
        current_focus, touch_row, touch_highlight.activate ? (HostMouseButtons() & 1) != 0
                                                          : touch_hold_down))
      queue.Pulse(MouseAction::kAccept);
    if (const auto button = footer_touch_press.Poll(queue.enabled(), (HostMouseButtons() & 1) != 0))
      queue.PulseButton(button);
    event = queue.NextFrame(can_scroll);
    idle = !queue.Pending();
    enabled = queue.enabled();
    can_pulse = queue.CanPulse();
    focus_revision = window_focus_revision;
    if (event && event->action == MouseAction::kPowerupCategory)
      clicked_category = event->row;
    else if (event && event->action == MouseAction::kAccept && powerup_categories.inner_open &&
             powerup_categories.frame + 1 == frame_number)
      clicked_category = powerup_categories.Hit(event->point);
    if (enabled) audio_slider_step = audio_slider_touch.TakeStep();
    else audio_slider_touch.Reset();
  }
  // Update the native value before it handles Confirm (save) or Cancel (restore).
  if (audio_slider_step)
    rex::ppc::Call<void>(ctx, base, sub_824DC0B0, current_focus, *audio_slider_step);
  // Keep fixed dialog chrome clear of partially visible edge rows.
  touch_draw_list = touch_position && !fixed_dialog_list ? current_focus : 0;
  if (touch_position) {
    touch_draw_position = *touch_position;
    const float first = fixed_dialog_list ? std::round(*touch_position) : std::floor(*touch_position);
    ScrollListTo(ctx, base, current_focus, int(first));
  }
  if (stick_step && EnsureRailMap(ctx, base, current_focus))
    ScrollListTo(ctx, base, current_focus, int(U32(base, current_focus + 228)) + stick_step);
  if (!enabled) {
    rail_drag.Reset();
    song_rail_gesture = {};
    touch_highlight.Reset();
  }
  if (!enabled || !(HostMouseButtons() & 1) || slider_drag_screen != current_screen)
    slider_drag = -1;
  // The scroll-aware hover's landing (MouseScrollFollow in native_menu.h): the scroll has been
  // applied and drawn (a fresh frame carries the new view), the burst has drained and the
  // viewport is at rest, so the row under the pointer is caught - or the hover stays empty (the
  // lift the scroll started keeps it that way when no row landed there). A disabled queue means
  // discarded input, so the catch is dropped instead of landing late.
  if (!event && idle && fresh &&
      U32(base, current_focus + 224) == U32(base, current_focus + 228)) {
    if (auto point = scroll_follow.Take()) {
      if (enabled) {
        if (rb_blitz::settings::title::mouse_native_trace.Get())
          REXLOG_INFO("native_mouse: scroll follow point={},{}", point->x, point->y);
        Select(ctx, base, *point);
      }
    }
  }
  if (!enabled) {
    slider_pending.Reset();
    slider_button_click.reset();
  }
  if (const auto step = slider_pending.Take(current_screen, current_focus)) {
    const auto count = U32(base, current_focus + 132);
    if (count > 0 && count <= 10)
      rex::memory::store_and_swap<uint32_t>(base + current_focus + 128,
          uint32_t(std::clamp(*step, 0, int(count) - 1)));
  }
  if (slider_button_click && slider_button_screen != current_screen) slider_button_click.reset();
  if (slider_button_click && fresh && enabled) {
    // The wheel's Cancel has returned focus to the buttons. Re-run the click
    // against their new draw instead of keeping a guest pointer across focus.
    event = MenuMouseEvent{MouseAction::kAccept, *slider_button_click};
    slider_button_click.reset();
  }
  if (event && event->action == MouseAction::kFocusRow) {
    if (fresh && last_device::Current().using_touch &&
        HitMenuRow(event->point, geometry.bounds, geometry.rows) == event->row) {
      mouse_highlight.Reset();
      scroll_follow.Reset();
      touch_highlight.Press(current_focus, event->row, false);
      SelectMenuRow(ctx, base, current_focus, event->row);
    }
    return;
  }
  if (!event && !powerup_switch) return;
  const bool powerup_panel = !current_input_scope && dialog_scope == MenuDialogScope::kNone &&
      current_screen_name == "powerup_select_screen" && current_panel_name == "powerup_select_panel";
  const auto focus_name = ObjectName(base, ObjectBase(base, current_focus));
  const auto open_category = powerup_panel ? PowerupChoiceCategory(focus_name) : -1;
  if (powerup_switch) {
    const auto pending = *powerup_switch;
    if (!enabled || !powerup_panel || pending.screen != current_screen || pending.panel != current_panel ||
        pending.focus_revision != focus_revision || frame_number - pending.first_frame > 60 ||
        (current_focus != pending.source_list && focus_name != "powerup_select.lst") ||
        (event && event->action != MouseAction::kMove)) {
      powerup_switch.reset();
    } else if (focus_name == "powerup_select.lst" && fresh && can_pulse) {
      // When switching from an inner list, wait for Cancel to restore the
      // equipped items and for the pad filter to deliver its release.
      powerup_switch.reset();
      if (std::ranges::any_of(geometry.rows, [&](const MenuRow& row) {
            return row.index == pending.row && row.enabled;
          })) {
        const auto category_list = current_focus;
        SelectMenuRow(ctx, base, category_list, pending.row);
        Context(ctx, base, manager);
        std::lock_guard lock(mutex);
        if (current_screen == pending.screen && current_panel == pending.panel &&
            current_focus == category_list &&
            window_focus_revision == pending.focus_revision && queue.CanPulse())
          queue.Pulse(MouseAction::kAccept);
      }
      return;
    }
  }
  if (!event) return;
  if (dialog_scope == MenuDialogScope::kGraphicsPreparation) {
    if (event->action == MouseAction::kAccept) {
      const auto button = HitMenuHint(event->point, hint_targets, current_screen, current_focus,
                                      frame_number, current_input_scope);
      std::lock_guard lock(mutex);
      if (button && queue.enabled()) queue.PulseButton(button);
    }
    return;
  }
  const bool portrait_page = !current_input_scope && PortraitLayoutForScreen(current_screen_name);
  if (portrait_page && ui::PortraitResultsTransition(current_screen_name)) return;
  if (portrait_page && ui::PortraitResultsScreen(current_screen_name)) {
    if (event->action != MouseAction::kAccept) return;
    std::lock_guard lock(mutex);
    if (ui::PortraitResultsBreakdown(current_screen_name)) {
      if (results_target.frame + 1 != frame_number) return;
      for (size_t i = 0; i < results_target.indicators.size(); ++i) {
        const auto& indicator = results_target.indicators[i];
        if (indicator && indicator->Contains(event->point)) {
          const double now = TouchTime();
          results_pager.Select(i != 0, now);
          results_page_position = results_pager.Position(now);
          return;
        }
        const auto& footer = results_target.footer[i];
        if (queue.enabled() && footer && footer->bounds.Contains(event->point)) {
          queue.PulseButton(footer->button);
          return;
        }
      }
      return;
    }
    const auto button = HitMenuHint(event->point, hint_targets, current_screen, current_focus,
                                    frame_number, current_input_scope);
    // An empty click must never fall through to the mouse-to-Confirm mapping.
    if (queue.enabled() && (button == MenuHintButton(1) || button == MenuHintButton(3)))
      queue.PulseButton(button);
    return;
  }
  if (event->action == MouseAction::kUp || event->action == MouseAction::kDown) {
    std::lock_guard lock(mutex);
    if (reading_target.screen == current_screen && reading_target.focus == current_focus &&
        reading_target.frame + 1 == frame_number && reading_target.bounds.Contains(event->point)) {
      reading_target.offset = std::clamp(reading_target.offset +
          (event->action == MouseAction::kDown ? 1 : -1) * 2 * kReadingLineStep,
          0.f, reading_target.maximum);
      return;
    }
  }
  const bool powerup_info = powerup_info_screen == current_screen &&
      powerup_info_frame + 1 == frame_number;
  const bool controller_presets = ControllerPresetScreen(current_screen_name);
  // Footer labels act on the existing selection. Handle them before row hit
  // testing, which would otherwise reject a footer click as empty space.
  // Touch-generated left presses use this same queue as physical mouse clicks.
  if (event->action == MouseAction::kAccept) {
    if (!powerup_info) for (const auto& target : powerup_info_targets) {
      if (target.screen != current_screen || target.focus != current_focus ||
          target.frame + 1 != frame_number || !target.bounds.Contains(event->point)) continue;
      if (Select(ctx, base, target.row)) {
        touch_highlight.Reset();
        scroll_follow.Reset();
        std::lock_guard lock(mutex);
        if (queue.enabled()) queue.PulseButton(0x8000);
      }
      return;
    }
    const auto modal_button = dialog_target_state.Hit(event->point, current_screen, current_focus,
                                                       current_input_scope, frame_number);
    if (const auto button = modal_button ? modal_button : HitMenuHint(event->point, hint_targets,
                                        current_screen, current_focus, frame_number, current_input_scope)) {
      scroll_follow.Reset();
      REXLOG_INFO("native_mouse: legend click screen={} point={:.4f},{:.4f} button={:04X}",
                  current_screen_name, event->point.x, event->point.y, button);
      if (last_device::Current().using_touch && PortraitSettingsActive()) {
        footer_touch_press.Begin(event->point, button);
        return;
      }
      std::lock_guard lock(mutex);
      if (queue.enabled()) queue.PulseButton(button);
      return;
    }
    // On the portrait preset page, only the rendered arrows and footer
    // buttons can activate an action.
    if (controller_presets && PortraitLayoutForScreen(DrawScreenName()) && !current_input_scope) return;
    // One line per press, bounded to the first 24 misses in a screen. This is
    // useful on devices where we cannot attach a debugger to inspect hit areas.
    static thread_local uint32_t traced_screen = 0;
    static thread_local unsigned misses = 0;
    if (traced_screen != current_screen) { traced_screen = current_screen; misses = 0; }
    if (event->point.y > .8f && misses++ < 24)
      REXLOG_INFO("native_mouse: legend miss screen={} point={:.4f},{:.4f} targets={} drawn_frame={} poll_frame={}",
                  current_screen_name, event->point.x, event->point.y, hint_targets.size(),
                  hint_targets.empty() ? 0 : hint_targets.back().frame, frame_number);
  }
  if (powerup_info) return;
  const bool category_touch = event->action == MouseAction::kPowerupCategory;
  if (category_touch || (clicked_category >= 0 && open_category >= 0)) {
    const bool category_focused = powerup_panel && focus_name == "powerup_select.lst";
    if (clicked_category >= 0 && clicked_category != open_category &&
        (open_category >= 0 || (category_touch && portrait_page && category_focused))) {
      touch_highlight.Reset();
      scroll_follow.Reset();
      std::lock_guard lock(mutex);
      if (window_focus_revision == focus_revision && queue.CanPulse()) {
        powerup_switch = PowerupCategorySwitch{current_screen, current_panel, current_focus, frame_number,
                                               focus_revision, clicked_category};
        if (open_category >= 0) queue.Pulse(MouseAction::kBack);
      }
    }
    return;
  }
  // Sliders are UIComponents, with no UIListState to select or scroll.
  const bool scale_page = ui::screen::UsesRenderScaleWheel(current_panel_name);
  if (scale_page && (event->action == MouseAction::kAccept ||
      event->action == MouseAction::kUp || event->action == MouseAction::kDown ||
      (event->action == MouseAction::kMove && (HostMouseButtons() & 1)))) {
    if (event->action == MouseAction::kAccept) slider_drag = -1;
    // Render Scale uses one bottom wheel; the buttons select its active profile.
    const auto& slider = slider_geometries[1];
    if (slider.focus && slider.screen == current_screen && slider.frame + 1 == frame_number) {
      const auto bounds = SliderTouchBounds(slider.bounds, ui::CurrentPortraitViewport().height);
      const int count = int(U32(base, slider.focus + 132));
      const bool dragging = event->action == MouseAction::kMove && slider_drag == 1;
      const bool scrolling = event->action == MouseAction::kUp || event->action == MouseAction::kDown;
      if (count > 0 && count <= 10 && (dragging || bounds.Contains(event->point))) {
        const int step = scrolling
            ? std::clamp(int(U32(base, slider.focus + 128)) +
                (event->action == MouseAction::kUp ? 1 : -1), 0, count - 1)
            : dragging ? SliderDragStepAt(event->point, bounds, count - 1)
                       : SliderStepAt(event->point, bounds, count - 1);
        if (step >= 0) {
          if (!scrolling) { slider_drag = 1; slider_drag_screen = current_screen; }
          // UISlider's normal draw updates the pod. The authored panel commits
          // changed current values once per poll, including pointer drags.
          if (slider.focus == current_focus)
            rex::memory::store_and_swap<uint32_t>(base + slider.focus + 128, uint32_t(step));
          else {
            const bool opening = slider_pending.screen != current_screen ||
                                 slider_pending.slider != slider.focus;
            slider_pending.Begin(current_screen, slider.focus, step);
            std::lock_guard lock(mutex);
            // Finger motion may arrive before Confirm has transferred focus.
            // Retain its latest stop without queuing another Confirm to close it.
            if (opening && queue.enabled()) queue.Pulse(MouseAction::kAccept);
          }
          return;
        }
      }
    }
    if (event->action == MouseAction::kAccept && IsSettingsWheel(focus_name) &&
        slider_buttons_screen == current_screen && slider_buttons_geometry.frame + 1 == frame_number &&
        HitMenuRow(event->point, slider_buttons_geometry.bounds, slider_buttons_geometry.rows) >= 0) {
      slider_button_click = event->point;
      slider_button_screen = current_screen;
      std::lock_guard lock(mutex);
      if (queue.enabled()) queue.Pulse(MouseAction::kBack);
      return;
    }
    // Missed wheel events must still reach the buttons' ordinary row hit test.
  }
  if (IsSettingsWheel(focus_name)) {
    if (event->action == MouseAction::kUp) event->action = MouseAction::kRight;
    else if (event->action == MouseAction::kDown) event->action = MouseAction::kLeft;
    else if (event->action == MouseAction::kAccept) {
      if (scale_page || last_device::Current().using_touch) return;
      // The guest's audio scene places the endpoints at these normalized
      // coordinates; MenuPointer accounts for window size, crop and overscan.
      const auto& slider = slider_geometries[focus_name == "sound_effects_slider.sld" ? 0 : 1];
      const auto bounds = slider.focus == current_focus && slider.screen == current_screen &&
          slider.frame + 1 == frame_number ? slider.bounds : MenuBounds{.284f, .86f, .716f, .97f};
      const int count = int(U32(base, current_focus + 132));
      if (count > 0) {
        const int step = SliderStepAt(event->point, bounds, count - 1);
        if (step >= 0) rex::ppc::Call<void>(ctx, base, sub_824DC0B0, current_focus, step);
      }
      return;
    }
    if (event->action == MouseAction::kMove) return;
    std::lock_guard lock(mutex);
    if (queue.enabled()) queue.Pulse(event->action);
    return;
  }
  // Header clicks precede the focused list's hit test and never become A.
  // Only a label actually drawn in the last frame can receive the click.
  if (!current_input_scope && event->action == MouseAction::kAccept &&
      LibraryHeaderForScreen(current_screen_name) >= 0) {
    for (int i = 0; i < int(header_geometry.size()); ++i) {
      const auto& header = header_geometry[i];
      if (header.screen != current_screen || header.focus != current_focus ||
          header.frame + 1 != frame_number || !header.bounds.Contains(event->point)) continue;
      Select(ctx, base, event->point); // retire the list's mouse hover
      scroll_follow.Reset();
      if (i != LibraryHeaderForScreen(current_screen_name)) {
        clicked_header = i;
        header_click_frame = frame_number;
        if (rb_blitz::settings::title::mouse_native_trace.Get())
          REXLOG_INFO("native_mouse: header click screen={} panel={} target={}",
                      current_screen_name, current_panel_name, i);
      }
      return;
    }
  }
  if (!current_input_scope && event->action == MouseAction::kAccept) {
    if (fresh && current_screen_name == "powerup_select_screen") {
      if (const auto arrow = HitMenuArrow(event->point, geometry.left_arrow, geometry.right_arrow)) {
        // The guest only draws arrows when more icons are available. Page the
        // viewport independently of the hovered/equipped item; never send A.
        if (can_scroll && EnsureRailMap(ctx, base, current_focus)) {
          const int first = int(U32(base, current_focus + 228));
          const int display = int(U32(base, current_focus + 180));
          ScrollListTo(ctx, base, current_focus,
                       MenuArrowPage(first, display, rail_map.max_first, *arrow), event->point);
        }
        return;
      }
    }
    if (controller_presets) {
      if (const auto arrow = LandscapePresetArrowAt(ctx, base, event->point)) {
        Select(ctx, base, event->point);
        scroll_follow.Reset();
        event->action = *arrow;
      }
    }
  }
  // A dialog consumes empty-space clicks. Its own captured list still supports
  // direct row selection; a dialog with no list never falls through to Confirm.
  if (current_input_scope && !fresh && event->action != MouseAction::kBack) return;
  // Scrollbar traffic drives the list's view directly (no pad pulse, no horizontal
  // remap), so it is handled before the directional path below.
  if (event->action == MouseAction::kScrollbarDown || event->action == MouseAction::kScrollbarDrag ||
      event->action == MouseAction::kScrollbarUp) {
    const bool shortcuts = settings::title::scrollbar_shortcuts.Get() && !current_input_scope &&
        current_panel_name == "song_select_panel" && focus_name == "songs.lst";
    if (event->action == MouseAction::kScrollbarDown) {
      rail_drag.Reset();
      song_rail_gesture = {};
      const int anchor = geometry.selected >= 0 ? geometry.selected : last_selected_row;
      if (railed && anchor >= 0 && EnsureRailMap(ctx, base, current_focus)) {
        const int origin = int(U32(base, current_focus + 228));
        const int target = rail_drag.Begin(current_focus, event->point.y, rail, origin, rail_map.max_first);
        if (rail_drag.active && shortcuts) {
          const float height = ui::CurrentPortraitViewport().height;
          constexpr float kMinBandFraction = .025f;
          const float min_band = height > 0 ? std::max(kMinBandFraction, 16.f / height) : kMinBandFraction;
          if (rail.bottom - rail.top - rail.thumb_height >= min_band) {
            song_rail_gesture = {ReadSongRailSections(ctx, base, current_focus), origin,
                                 rail_map.max_first, target, event->point.y, min_band};
          }
        }
        if (rail_drag.active) ScrollListTo(ctx, base, current_focus, target,
            download_queue ? std::nullopt : std::optional(event->point));
      }
      if (rb_blitz::settings::title::mouse_native_trace.Get())
        REXLOG_INFO("native_mouse: gutter press y={:.3f} armed={}", event->point.y, rail_drag.active);
    } else {
      // Apply the release position too: a fast drag may finish between guest frames.
      if (rail_drag.active && rail_drag.list == current_focus && railed &&
          std::isfinite(event->point.y) && EnsureRailMap(ctx, base, current_focus)) {
        int target = rail_drag.Target(event->point.y, rail, rail_map.max_first);
        if (shortcuts && song_rail_gesture.max_first == rail_map.max_first) {
          song_rail_gesture.target = target;
          song_rail_gesture.pointer_y = event->point.y;
          if (event->action == MouseAction::kScrollbarUp && target < rail_map.max_first) {
            const int section_start = RailSectionRelease(song_rail_gesture.Section(target, rail),
                song_rail_gesture.Section(song_rail_gesture.origin, rail), target);
            // A sort or library refresh can reuse the list and leave its row count intact.
            if (section_start != target &&
                ReadSongRailSections(ctx, base, current_focus) == song_rail_gesture.sections)
              target = section_start;
          }
        }
        ScrollListTo(ctx, base, rail_drag.list, target,
                     download_queue ? std::nullopt : std::optional(event->point));
      }
      if (event->action == MouseAction::kScrollbarUp) {
        rail_drag.Reset();
        song_rail_gesture = {};
      }
    }
    return;
  }
  if (download_queue && (event->action == MouseAction::kUp || event->action == MouseAction::kDown)) {
    if (fresh && geometry.download_viewport.value_or(geometry.bounds).Contains(event->point) &&
        EnsureRailMap(ctx, base, current_focus)) {
      const int step = event->action == MouseAction::kDown ? 1 : -1;
      ScrollListTo(ctx, base, current_focus, int(U32(base, current_focus + 228)) + step);
    }
    return;
  }
  // The wheel scrolls a railed list's view instead of stepping its selection (owner
  // rule, 2026-10-16): a scrollbar moves the view; selection is a controller behaviour.
  // Large song libraries advance farther per notch, up to one visible page.
  if ((event->action == MouseAction::kUp || event->action == MouseAction::kDown) && railed &&
      EnsureRailMap(ctx, base, current_focus) && rail_map.max_first > 0) {
    const int base_first = int(U32(base, current_focus + 228));
    const int display = int(U32(base, current_focus + 180));
    const int step = current_screen_name == "song_select_screen" ?
        LibraryWheelRows(rail_map.max_first + display, display) : 1;
    ScrollListTo(ctx, base, current_focus, base_first + (event->action == MouseAction::kDown ? step : -step),
                 event->point);
    return;
  }
  const auto screen = current_screen, focus = current_focus;
  if (geometry.list == focus && geometry.frame + 1 == frame_number && geometry.horizontal) {
    if (event->action == MouseAction::kUp) event->action = MouseAction::kLeft;
    if (event->action == MouseAction::kDown) event->action = MouseAction::kRight;
  }
  if (event->action == MouseAction::kMove || event->action == MouseAction::kAccept) {
    if (download_queue && fresh && event->action == MouseAction::kAccept) {
      for (const auto& target : geometry.download_actions) {
        if (!target.bounds.Contains(event->point)) continue;
        SelectMenuRow(ctx, base, current_focus, target.index);
        const char* command = target.action == DownloadQueueRowAction::kPause ? "pause/" :
            target.action == DownloadQueueRowAction::kResume ? "resume/" : "cancel/";
        store::HandleDownloadWrite(std::string("rbbz-store/queue/") + command + target.token);
        touch_highlight.Reset();
        scroll_follow.Reset();
        return;
      }
    }
    // A later pointer event is where a pending scroll catch must land (MouseScrollFollow).
    scroll_follow.Pointer(event->point);
    const bool on_row = Select(ctx, base, event->point, event->action == MouseAction::kAccept);
    if (event->action == MouseAction::kAccept && download_queue) {
      touch_highlight.Reset();
      return;
    }
    // A click only presses what the mouse is on: on a screen whose list tracks the mouse,
    // an unhovered click (empty space, or a scroll-gutter miss) must not press A (owner
    // rule, 2026-10-16). Screens without a captured list - the title's own prompt, for
    // one - keep their at-principle A, which is how they are started.
    if (event->action == MouseAction::kAccept && !on_row && geometry.list == current_focus &&
        geometry.frame + 1 == frame_number)
      return;
    // Touch activates on release after a visible pressed frame. A move off the
    // original row cancels the press instead of activating a different option.
    if (event->action == MouseAction::kAccept && on_row && last_device::Current().using_touch)
      return;
  }
  // A selection notification can itself replace a screen, so recheck before A.
  Context(ctx, base, manager);
  std::lock_guard lock(mutex);
  if (queue.enabled() && screen == current_screen && focus == current_focus) queue.Pulse(event->action);
}

struct DrawCapture {
  struct SongRow { float height, offset = 0; };
  uint32_t resource = 0, widget = 0;
  uint32_t download_queue_directory = 0;
  uint32_t song_widgets = 0;
  uint32_t song_display_rows = 0;
  std::vector<SongRow> song_rows;
  bool song_rows_measured = false;
  std::unordered_set<uint32_t> painted_rows;
  Geometry result;
  uint32_t first = 0, end = 0, row = 0;
  int selected = -1;
  std::optional<MenuBounds> highlight;
  // A mouse leave or idle touch draws active rows without the shared highlight.
  bool suppress = false;
  bool touch = false;
  bool store_rows = false;
  bool song_ratings = false;
  float marquee_width = 0;
};
thread_local DrawCapture* drawing = nullptr;

void CaptureDownloadQueueRowAction(MenuBounds bounds, int index, DownloadQueueRowAction action,
                                   std::string_view token) {
  if (!drawing || current_panel_name != kDownloadQueuePanel || token.empty()) return;
  drawing->result.download_actions.push_back({bounds, index, action, std::string(token)});
}

bool SettingsMenuPanel() {
  return ui::PortraitSettingsScene(current_panel_scene) ||
         ui::PortraitControlsPanel(current_panel_name) ||
         current_panel_name == "options_panel" || current_panel_name == "av_options_panel" ||
         current_panel_name == "tutorials_panel";
}

float MenuRowMarqueeWidth(uint8_t* base, uint32_t list, uint32_t list_header,
                          std::string_view list_name, bool portrait) {
  if (list_name == "options.lst" && list_header) {
    const auto directory = U32(base, list_header + 36);
    if ((list == current_focus && ui::ConfirmationPromptScene(current_panel_scene)) ||
        ui::ConfirmationPromptScene(ObjectName(base, ObjectBase(base, directory))))
      return ui::ConfirmationPromptButtonTextWidth(portrait);
  }
  const bool main_menu = DrawScreenName() == "splash_screen" &&
      current_panel_name == "splash_panel" && list_name == "start.lst";
  const bool settings = (SettingsMenuPanel() || current_panel_name == "pause_panel") &&
      (list_name == "options.lst" || list_name == "checkbox.lst" ||
       (portrait && list_name == "cal_mode.lst"));
  if (!main_menu && !settings) return 0;
  // The portrait button is 364.5 local units wide, with room for ink bearings
  // and a gap to its border. Landscape uses the native text slots.
  return portrait ? ui::kPortraitMenuButtonWidth - 32 : main_menu ? 380 : 240;
}

thread_local bool retain_marquee_vertices = false;
constexpr uint32_t kKeepMeshVertices = 0x200;

struct MenuMarqueeState {
  ui::TextMarquee marquee;
  std::string text;
  uint32_t screen = 0, surface = 0;
  uint64_t row = 0;
  uint32_t frame = 0;
  bool clipped = false;
};
thread_local std::unordered_map<uint32_t, MenuMarqueeState> menu_marquees;

void UploadMenuGlyphs(PPCContext& ctx, uint8_t* base, uint32_t mesh) {
  GuestCall call(ctx, base);
  // Upload the native vertex fields and keep the CPU copy for later layout.
  rex::ppc::Call<void>(call.ctx, base, sub_8220DB30, mesh, kKeepMeshVertices | 0x1F);
}

void RestoreMenuGlyphUpload(PPCContext& ctx, uint8_t* base, uint32_t label, bool owns_label) {
  if (menu_marquees.empty() || !label) return;
  const auto found = menu_marquees.find(label);
  if (found == menu_marquees.end()) return;
  // A secondary draw pass can visit the same label outside the captured list.
  // Let the owning menu draw keep the animation and its current upload.
  if (!owns_label && found->second.screen == current_screen) return;
  if (found->second.clipped) {
    uint32_t uploaded = 0;
    VisitLabelGlyphQuads(label, [base](uint32_t at) { return U32(base, at); },
        [&](uint32_t mesh, uint32_t) {
          if (mesh != uploaded) UploadMenuGlyphs(ctx, base, mesh);
          uploaded = mesh;
          return true;
        });
  }
  menu_marquees.erase(found);
}

std::string_view MarqueeLabelText(uint8_t* base, uint32_t label) {
  const auto address = U32(base, label + 80);
  if (!address) return {};
  const auto* chars = reinterpret_cast<const char*>(base + address);
  const std::string_view text(chars, strnlen(chars, 1024));
  return text.size() == 1024 ? std::string_view{} : text;
}

void UpdateMarqueeLabel(PPCContext& ctx, uint8_t* base, uint32_t label, bool keep_vertices) {
  const bool previous = retain_marquee_vertices;
  retain_marquee_vertices = keep_vertices;
  rex::ScopeGuard restore([&] { retain_marquee_vertices = previous; });
  GuestCall call(ctx, base);
  rex::ppc::Call<void>(call.ctx, base, sub_824BAF98, label, uint32_t(0));
}

void RetainMarqueeGlyphs(PPCContext& ctx, uint8_t* base, uint32_t label) {
  // RndText normally releases its CPU vertices after uploading them.
  if (!VisitLabelGlyphQuads(label, [base](uint32_t at) { return U32(base, at); },
                           [](uint32_t, uint32_t) { return true; }))
    UpdateMarqueeLabel(ctx, base, label, true);
}

std::string_view PrepareMarqueeLabel(PPCContext& ctx, uint8_t* base, uint32_t label, float width) {
  const auto text = MarqueeLabelText(base, label);
  if (text.empty() || text.find_first_of("\r\n") != text.npos) return {};
  // The guest auto-fit width shrinks letters before the draw hook can measure
  // them. Clear that constraint on the live label and retain its height fit.
  if (U32(base, label + 84)) {
    Float(base, label + 84, 0);
    base[label + 178] = 1;
  }
  if (base[label + 178]) UpdateMarqueeLabel(ctx, base, label, false);
  if (F32(base, label + 152) > width) RetainMarqueeGlyphs(ctx, base, label);
  return text;
}

bool DrawMarqueeLabel(PPCContext& ctx, uint8_t* base, uint32_t label, std::string_view text,
                      const std::array<float, 4>& ink, float center, float extent,
                      uint32_t surface, uint64_t row, void (*draw_label)(PPCContext&, uint8_t*),
                      GlyphScrollAxis axis = GlyphScrollAxis::kHorizontal) {
  const bool vertical = axis == GlyphScrollAxis::kVertical;
  const float ink_extent = vertical ? ink[3] - ink[1] : ink[2] - ink[0];
  if (text.empty() || !(extent > 0 && ink_extent > extent + .01f)) return false;

  if (menu_marquees.size() >= 128 && !menu_marquees.contains(label)) menu_marquees.clear();
  auto& state = menu_marquees[label];
  if (state.screen != current_screen || state.surface != surface || state.row != row ||
      frame_number - state.frame > 1 || state.text != text) {
    state = {{}, std::string(text), current_screen, surface, row, frame_number, state.clipped};
  }
  state.frame = frame_number;
  const float scale = vertical ? 1.f : (ink[3] - ink[1]) / 16.f;
  const float offset = state.marquee.Offset(ink_extent, extent, scale, TouchTime());
  const float low = center - extent / 2, high = center + extent / 2;
  const float shift = vertical ? high - ink[3] + offset : low - ink[0] - offset;
  const uint32_t position_offset = vertical ? 8 : 0;  // Z or X
  const uint32_t texture_offset = vertical ? 68 : 64;  // V or U
  struct Edit {
    uint32_t mesh, vertices;
    std::array<GlyphEdgeVertex, 4> original, clipped;
  };
  std::vector<Edit> edits;
  edits.reserve(text.size());
  const bool valid = VisitLabelGlyphQuads(label, [base](uint32_t at) { return U32(base, at); },
      [&](uint32_t mesh, uint32_t vertices) {
        Edit edit{mesh, vertices, {}, {}};
        for (uint32_t corner = 0; corner < 4; ++corner) {
          const auto at = vertices + corner * kLabelVertexStride;
          edit.original[corner] = {F32(base, at + position_offset), F32(base, at + texture_offset)};
          if (!std::isfinite(edit.original[corner].texture)) return false;
        }
        const unsigned opposite = vertical ? 1 : 3;
        if (edit.original[0].position == edit.original[opposite].position &&
            edit.original[2].position == edit.original[2 ^ opposite].position) return true;
        edit.clipped = ClipMenuGlyph(edit.original, shift, low, high, axis);
        edits.push_back(edit);
        return true;
      });
  if (!valid || edits.empty()) return false;

  const auto write_quad = [&](uint32_t vertices, const auto& quad) {
    for (uint32_t corner = 0; corner < 4; ++corner) {
      const auto at = vertices + corner * kLabelVertexStride;
      Float(base, at + position_offset, quad[corner].position);
      Float(base, at + texture_offset, quad[corner].texture);
    }
  };
  // Restore the CPU geometry immediately. The graphics thread can consume
  // this draw later, so keep its clipped upload until the next native draw.
  rex::ScopeGuard restore([&] {
    for (const auto& edit : edits) write_quad(edit.vertices, edit.original);
  });
  uint32_t mesh = 0;
  for (const auto& edit : edits) {
    if (mesh && edit.mesh != mesh) UploadMenuGlyphs(ctx, base, mesh);
    mesh = edit.mesh;
    write_quad(edit.vertices, edit.clipped);
  }
  UploadMenuGlyphs(ctx, base, mesh);
  state.clipped = true;
  draw_label(ctx, base);
  return true;
}

bool DrawConfirmationMessage(PPCContext& ctx, uint8_t* base, uint32_t label, std::string_view name) {
  if (name != "pause.lbl") return false;
  const auto header = ObjectBase(base, label);
  const auto directory = header ? U32(base, header + 36) : 0;
  if (!ui::ConfirmationPromptScene(ObjectName(base, ObjectBase(base, directory)))) return false;

  // The scene centers its wrapped body above the actions in both orientations.
  // Keep that center for fitting text and clip only the overflowing glyphs.
  if (base[label + 178]) UpdateMarqueeLabel(ctx, base, label, false);
  constexpr float height = ui::kConfirmationPromptBodyHeight;
  if (std::abs(F32(base, label + 156)) > height) {
    const auto text = MarqueeLabelText(base, label);
    if (!text.empty()) {
      RetainMarqueeGlyphs(ctx, base, label);
      const auto ink = InlineHelpGlyphBounds(label,
          [base](uint32_t at) { return U32(base, at); },
          [base](uint32_t at) { return F32(base, at); });
      if (ink && DrawMarqueeLabel(ctx, base, label, text, *ink, 0, height, directory, 0,
                                  __imp__sub_824BC668, GlyphScrollAxis::kVertical)) return true;
    }
  }
  RestoreMenuGlyphUpload(ctx, base, label, true);
  return false;
}

bool PortraitPowerupFooterRow(uint8_t* base) {
  return drawing && drawing->row && current_screen_name == "powerup_select_screen" &&
      PortraitLayoutForScreen(current_screen_name) &&
      ObjectName(base, ObjectBase(base, drawing->result.list)) == "powerup_select.lst" &&
      U32(base, drawing->row + 36) == 3;
}


uint32_t SceneObject(PPCContext& ctx, uint8_t* base, uint32_t dir, const char* name) {
  GuestCall call(ctx, base);
  std::memcpy(base + call.scratch, name, std::strlen(name) + 1);
  auto& c = call.ctx;
  c.r3.u32 = dir; c.r4.u32 = call.scratch; c.r5.u32 = 0; c.r6.u32 = 0;
  sub_82402DE8(c, base);
  return c.r3.u32;
}

uint32_t DownloadQueueDrawable(PPCContext& ctx, uint8_t* base, uint32_t directory,
                               std::string_view name, bool mesh) {
  const auto prefix = ui::input_font::kMobileQueuePortraitPrefix;
  std::array<char, 96> key;
  if (prefix.size() + name.size() >= key.size()) return 0;
  std::memcpy(key.data() + prefix.size(), name.data(), name.size());
  key[prefix.size() + name.size()] = 0;
  const auto find = [&](const char* object) {
    return mesh ? SceneMesh(ctx, base, directory, object) : SceneObject(ctx, base, directory, object);
  };
  if (ui::screen::CurrentMenuConfiguration().DynamicWindowLayout() &&
      PortraitLayoutForScreen(DrawScreenName())) {
    std::memcpy(key.data(), prefix.data(), prefix.size());
    if (const auto compact = find(key.data())) return compact;
  }
  return find(key.data() + prefix.size());
}

bool PortraitMenuHintsAvailable(PPCContext& ctx, uint8_t* base, uint32_t owner) {
  if (!PortraitLayoutForScreen(DrawScreenName())) return false;
  if (drawing_results_panel == ResultsPanel::kShared)
    return ObjectName(base, ObjectBase(base, owner)) == "InlineHelp.ihp";
  if (!drawing_panel_screen.empty())
    UpdatePortraitPanelTranslation(ctx, base, owner + 4 + U32(base, U32(base, owner + 4) + 16));
  const auto header = ObjectBase(base, owner);
  const auto name = ObjectName(base, header);
  if (name == "pop_up_help.ihp" && DrawScreenName() == "song_select_screen") return false;
  if (name == "continue.ihp" || name == "back.ihp" || name == "skip.ihp") return false;
  const auto dir = header ? U32(base, header + 36) : 0;
  return dir && SceneObject(ctx, base, dir, "portrait_caption_black.color");
}

bool RecommendationFooter(PPCContext& ctx, uint8_t* base, uint32_t dir) {
  return DrawScreenName() == "recommendation_screen" && dir &&
      SceneObject(ctx, base, dir, "portrait_recommendations.color");
}

ui::PortraitCalibrationAction PortraitFooterSlot(PPCContext& ctx, uint8_t* base, uint32_t dir,
                                                size_t index, size_t count) {
  const auto aspect = ui::screen::CurrentMenuConfiguration().portrait_aspect;
  return PortraitStoreActive() || SceneObject(ctx, base, dir, "portrait_songs.color")
      ? ui::PortraitLibraryFooter(aspect, index, count) : ui::PortraitFooterAction(aspect, index, count);
}

ui::PortraitCalibrationAction PortraitMenuHintSlot(PPCContext& ctx, uint8_t* base, uint32_t owner,
                                                  size_t index, size_t count) {
  if (drawing_results_panel == ResultsPanel::kShared)
    return ui::PortraitResults(ui::screen::CurrentMenuConfiguration().portrait_aspect).Footer(index, count);
  const auto header = ObjectBase(base, owner);
  return PortraitFooterSlot(ctx, base, header ? U32(base, header + 36) : 0, index, count);
}

std::string_view MenuHintCaption(uint8_t* base, const InlineHelpEntry& entry) {
  return InlineHelpCaptionToken(entry, [base](uint32_t address) { return U32(base, address); },
      [base](uint32_t address) {
        const char* token = address ? reinterpret_cast<const char*>(base + address) : "";
        return std::string_view(token, strnlen(token, 64));
      });
}

std::vector<InlineHelpEntry> VisibleMenuHintEntries(PPCContext& ctx, uint8_t* base, uint32_t owner) {
  auto entries = ReadInlineHelpEntries(owner,
      [base](uint32_t address) { return U32(base, address); });
  if (entries.empty()) return entries;
  const auto screen = DrawScreenName();
  const auto header = ObjectBase(base, owner);
  const auto hint = ObjectName(base, header);
  if (!current_input_scope && ui::screen::CurrentMenuConfiguration().DynamicWindowLayout() &&
      last_device::Current().using_touch &&
      TouchFooterHasDirectRows(screen, hint, ObjectName(base, ObjectBase(base, current_focus)))) {
    std::erase_if(entries, [base, screen](const auto& entry) {
      if (entry.action != 1) return false;
      const auto caption = MenuHintCaption(base, entry);
      return caption == "select" || (screen == "store_menu_screen" && caption == "inline_help_continue");
    });
  }
  if (!PortraitLayoutForScreen(screen)) return entries;
  const auto dir = header ? U32(base, header + 36) : 0;
  if (drawing_results_panel == ResultsPanel::kShared && hint == "InlineHelp.ihp") {
    std::vector<InlineHelpEntry> visible;
    for (const auto action : {1u, 3u})
      for (const auto& entry : entries) if (entry.action == action) visible.push_back(entry);
    return visible;
  }
  if (RecommendationFooter(ctx, base, dir)) return RecommendationFooterEntries(entries);
  if (screen == "inbox_screen" && hint == "InlineHelp.ihp" &&
      ui::screen::CurrentMenuConfiguration().DynamicWindowLayout()) {
    std::vector<InlineHelpEntry> visible;
    for (const auto action : {2u, 4u, 1u, 3u, 14u})
      for (const auto& entry : entries)
        if (entry.action == action && visible.size() < 3) visible.push_back(entry);
    return visible;
  }
  if (PortraitStoreActive() && screen == "store_menu_screen" && hint == "InlineHelp.ihp") {
    std::vector<InlineHelpEntry> visible;
    for (const auto action : {2u, 4u})  // Cancel (Back), Start (Filters).
      for (const auto& entry : entries) if (entry.action == action) visible.push_back(entry);
    return visible;
  }
  if (PortraitStoreActive() && screen == "store_info_screen" && hint == "store_info.ihp")
    return RecommendationFooterEntries(entries);
  if (dir && SceneObject(ctx, base, dir, "portrait_powerups.color") &&
      (hint == "help.ihp" || hint == "portrait_powerup_help.ihp")) {
    auto ordered = entries;
    std::stable_sort(ordered.begin(), ordered.end(), [](const auto& a, const auto& b) {
      return a.action == 2 && b.action != 2;
    });
    return ordered;
  }
  if (dir && SceneObject(ctx, base, dir, "portrait_songs.color") &&
      hint == "InlineHelp.ihp" && screen == "song_select_screen") {
    std::vector<InlineHelpEntry> visible;
    for (const auto action : {2u, 14u, 1u})
      for (const auto& entry : entries) if (entry.action == action) visible.push_back(entry);
    return visible;
  }
  if (!dir || !SceneObject(ctx, base, dir, "portrait_calibration_footer.color")) return entries;
  return CalibrationFooterEntries(entries, [base](const auto& entry) { return MenuHintCaption(base, entry); });
}

InlineHelpPlacement PortraitMenuHintPlacement(PPCContext& ctx, uint8_t* base, uint32_t owner,
                                             const InlineHelpEntry& entry, size_t index, size_t count) {
  const auto header = ObjectBase(base, owner);
  const auto dir = header ? U32(base, header + 36) : 0;
  const bool calibration = dir && SceneObject(ctx, base, dir, "portrait_calibration_footer.color");
  return CalibrationFooterPlacement(calibration, MenuHintCaption(base, entry), index, count);
}

void DrawMenuHints(PPCContext& ctx, uint8_t* base, uint32_t owner, size_t index, size_t count,
                    void (*draw)(PPCContext&, uint8_t*)) {
  const FooterDraw footer{owner, ReadInlineHelpEntries(owner,
      [base](uint32_t address) { return U32(base, address); }), index, count};
  const auto previous = drawing_footer;
  drawing_footer = &footer;
  rex::ScopeGuard restore([&] { drawing_footer = previous; });
  draw(ctx, base);
}

void CaptureHintTarget(MenuBounds bounds, uint16_t button) {
  // The first target drawn in a frame replaces the prior frame's geometry.
  if (!hint_targets.empty() && hint_targets.back().frame != frame_number)
    hint_targets.clear();
  hint_targets.push_back({current_screen, current_focus, frame_number, bounds, button, current_input_scope});
}

bool DrawPortraitFooterSurface(PPCContext& ctx, uint8_t* base, uint32_t dir,
                               const std::string& stem, size_t index, size_t count, bool reflow,
                               bool visible = true,
                               std::optional<ui::PortraitCalibrationAction> placement = {},
                               std::optional<MenuBounds>* hit_bounds = nullptr, bool selected = false,
                               bool enabled = true) {
  const auto portrait_draw_fit = hooks::PortraitDrawFit();
  bool hovered = false;
  for (bool border : {true, false}) {
    const auto name = std::string(stem) + (border ? "_border.mesh" : ".mesh");
    const auto mesh = SceneMesh(ctx, base, dir, name.c_str());
    if (!mesh) continue;
    const bool hub_arrow = !reflow && stem.starts_with("portrait_header_");
    const bool song_control = !reflow && (hub_arrow || stem == "portrait_sort" || stem == "portrait_search");
    if (reflow || song_control || placement) {
      const auto aspect = ui::screen::CurrentMenuConfiguration().portrait_aspect;
      ui::PortraitCalibrationAction slot{};
      if (placement) {
        slot = *placement;
      } else if (song_control) {
        const auto layout = ui::PortraitSongs(aspect);
        slot = hub_arrow ? ui::PortraitHubArrowTarget(layout, stem == "portrait_header_next") :
            ui::PortraitSongTool(aspect, stem == "portrait_search");
      } else slot = PortraitFooterSlot(ctx, base, dir, index, count);
      // Hub arrows belong to the unfitted background marquee, like its title.
      const auto fit = hub_arrow ? ui::PortraitFit{} : portrait_draw_fit;
      const auto world = rex::ppc::Call<uint32_t>(ctx, base, sub_821F13D0, mesh + 64);
      const float width = (slot.width + (border ? 1.4f : 0)) * fit.scale;
      const float height = (slot.height + (border ? 1.4f : 0)) * fit.scale;
      Float(base, world, width / 300);
      Float(base, world + 24, height / 30);
      const bool moving_content = !hub_arrow;
      Float(base, world + 48, fit.X(slot.x) - width / 2 +
          (moving_content ? drawing_panel_translation.x : 0));
      Float(base, world + 52, border ? .2f : .1f);
      Float(base, world + 56, fit.Z(slot.z) + height / 2 +
          (moving_content ? drawing_panel_translation.y : 0));
    }
    if (const auto bounds = ProjectMesh(ctx, base, mesh)) {
      std::lock_guard lock(mutex);
      hovered = MenuFooterHovered(menu_pointer, *bounds, queue.enabled(),
          HostPointerIsTouch(), (HostMouseButtons() & 1) != 0);
      if (queue.enabled() && footer_touch_press.Draw(*bounds)) hovered = true;
      if (results_touch_active && results_press && !results_press->moved &&
          bounds->Contains(results_press->start)) hovered = true;
      hovered = enabled && hovered;
      if (!border && hit_bounds) *hit_bounds = bounds;
    }
    // Header meshes only define a generous hit region; the native arrows draw themselves.
    if (!visible) continue;
    const auto material = U32(base, mesh + 292);
    std::array<uint32_t, 4> prior{};
    const auto dirty = [&] {
      rex::memory::store_and_swap<uint32_t>(base + material + 520, U32(base, material + 520) | 1);
    };
    const bool highlight = (hovered || selected) && !border && material;
    if (highlight) {
      for (size_t i = 0; i < prior.size(); ++i) prior[i] = U32(base, material + 44 + uint32_t(i) * 4);
      const auto color = SceneObject(ctx, base, dir, "portrait_action.color")
          ? ui::LoadingButtonColor(false, true) : ui::FooterButtonColor(false, true);
      for (size_t i = 0; i < color.size(); ++i) Float(base, material + 44 + uint32_t(i) * 4, color[i]);
      dirty();
    }
    rex::ScopeGuard restore([&] {
      if (highlight) {
        for (size_t i = 0; i < prior.size(); ++i)
          rex::memory::store_and_swap<uint32_t>(base + material + 44 + uint32_t(i) * 4, prior[i]);
        dirty();
      }
    });
    if (auto* draw = rex::ppc::ResolveFunction(U32(base, U32(base, mesh) + 24)))
      rex::ppc::Call<void>(ctx, base, *draw, mesh);
  }
  return hovered;
}

void DrawPresetArrows(PPCContext& ctx, uint8_t* base, uint32_t label) {
  const bool store = PortraitStoreActive() && DrawScreenName() != "store_info_screen";
  const bool messages = DrawScreenName() == "inbox_screen";
  const bool recommendations = DrawScreenName() == "recommendation_screen";
  const bool songs = DrawScreenName() == "song_select_screen" || store || messages || recommendations;
  if (!PortraitLayoutForScreen(DrawScreenName()) ||
      (!ControllerPresetScreen(DrawScreenName()) && !songs)) return;
  const auto header = ObjectBase(base, label);
  if (ObjectName(base, header) != (songs ? (recommendations ? "portrait_tab_recs.lbl" : messages ? "portrait_tab_messages.lbl" :
      store ? "portrait_tab_store.lbl" : "portrait_tab_songs.lbl") : "IndexNum.lbl")) return;
  const auto dir = U32(base, header + 36);
  if (!songs && !SceneObject(ctx, base, dir, "portrait_preset_arrows.grp")) return;
  for (bool left : {true, false}) {
    const std::string stem = songs ? (left ? "portrait_header_previous" : "portrait_header_next") :
                                    (left ? "portrait_previous" : "portrait_next");
    const bool hovered = DrawPortraitFooterSurface(ctx, base, dir, stem, 0, 0, false, !songs);
    if ((songs || menu_available) && !current_input_scope) {
      const auto mesh = SceneMesh(ctx, base, dir, (stem + ".mesh").c_str());
      if (const auto bounds = mesh ? ProjectMesh(ctx, base, mesh) : std::nullopt)
        CaptureHintTarget(*bounds, songs ? (left ? 0x0100 : 0x0200) : (left ? 0x0004 : 0x0008));
    }
    if (songs) continue; // The background panel draws and animates the retail header arrows.
    for (bool glow : {false, true}) {
      const auto name = std::string(left ? "arrow_lt" : "arrow_rt") + (glow ? "_glow.mesh" : ".mesh");
      const auto mesh = SceneMesh(ctx, base, dir, name.c_str());
      if (!mesh) continue;
      const auto material = U32(base, mesh + 292);
      std::array<uint32_t, 3> prior{};
      const auto dirty = [&] {
        rex::memory::store_and_swap<uint32_t>(base + material + 520, U32(base, material + 520) | 1);
      };
      if (hovered && material) {
        for (size_t i = 0; i < prior.size(); ++i) {
          prior[i] = U32(base, material + 44 + uint32_t(i) * 4);
          Float(base, material + 44 + uint32_t(i) * 4, 0);
        }
        dirty();
      }
      rex::ScopeGuard restore([&] {
        if (hovered && material) {
          for (size_t i = 0; i < prior.size(); ++i)
            rex::memory::store_and_swap<uint32_t>(base + material + 44 + uint32_t(i) * 4, prior[i]);
          dirty();
        }
      });
      if (auto* draw = rex::ppc::ResolveFunction(U32(base, U32(base, mesh) + 24)))
        rex::ppc::Call<void>(ctx, base, *draw, mesh);
    }
  }
}

void CaptureSlider(PPCContext& ctx, uint8_t* base, uint32_t slider) {
  const auto name = ObjectName(base, ObjectBase(base, slider));
  if (!IsSettingsWheel(name)) return;
  const auto resource = U32(base, slider + 92);
  if (!resource) return;
  const auto mesh = SceneMesh(ctx, base, resource, "slider.mesh");
  if (!mesh) return;
  const auto bounds = ProjectMesh(ctx, base, mesh);
  if (!bounds || bounds->right <= bounds->left || bounds->bottom <= bounds->top) return;
  slider_geometries[name == "sound_effects_slider.sld" ? 0 : 1] = {slider, current_screen, frame_number, *bounds};
  if (current_panel_name == "av_options_panel" && slider == current_focus && !current_input_scope) {
    const int count = int(U32(base, slider + 132));
    const auto touch_bounds = SliderTouchBounds(*bounds, ui::CurrentPortraitViewport().height);
    std::lock_guard lock(mutex);
    if (queue.enabled() && count > 0)
      audio_slider_target = {frame_number, touch_bounds, count - 1};
  }
}


namespace {
std::optional<MouseAction> LandscapePresetArrowAt(PPCContext& ctx, uint8_t* base, MenuPoint point) {
  const uint32_t panel = U32(base, current_screen + 52);
  const uint32_t dir = panel ? U32(base, panel + 52) : 0;
  const uint32_t left = dir ? SceneMesh(ctx, base, dir, "arrow_lt.mesh") : 0;
  const uint32_t right = dir ? SceneMesh(ctx, base, dir, "arrow_rt.mesh") : 0;
  const auto left_bounds = left ? ProjectMesh(ctx, base, left) : std::nullopt;
  const auto right_bounds = right ? ProjectMesh(ctx, base, right) : std::nullopt;
  if (const auto hit = HitMenuArrow(point, left_bounds, right_bounds)) return hit;
  // The landscape meshes can lack projected bounds. Use their authored
  // positions as a fallback, mapped through the presentation rectangle.
  return HitMenuArrow(point, MenuBounds{.365f, .31f, .378f, .35f},
                      MenuBounds{.622f, .31f, .635f, .35f});
}
}

MenuRail MeasureRail(PPCContext& ctx, uint8_t* base, uint32_t list, const Geometry& rows) {
  if (rows.horizontal || rows.rows.empty()) return {};
  const auto object = ObjectBase(base, list);
  const auto dir = object ? U32(base, object + 36) : 0;
  if (!dir) return {};
  const bool queue = current_panel_name == kDownloadQueuePanel;
  const auto track_mesh = queue ? DownloadQueueDrawable(ctx, base, dir, "rail.mesh", true)
                                : SceneMesh(ctx, base, dir, "rail.mesh");
  const auto thumb_mesh = queue ? DownloadQueueDrawable(ctx, base, dir, "scroller.mesh", true)
                                : SceneMesh(ctx, base, dir, "scroller.mesh");
  if (!track_mesh || !thumb_mesh) return {};
  const auto track = ProjectMesh(ctx, base, track_mesh);
  const auto thumb = ProjectMesh(ctx, base, thumb_mesh);
  if (!track || !thumb) return {};
  // A panel may also contain another focused list (shortcuts, leaderboards). Its
  // sibling scrollbar belongs only to the row band immediately to its left.
  // Text can occupy much less than the full row when its highlight is lifted, so
  // don't impose a maximum gap based on the current labels' right edge.
  if ((!rows.download_viewport && track->left < rows.bounds.right - .025f) ||
      track->bottom < rows.bounds.top || track->top > rows.bounds.bottom ||
      !EnsureRailMap(ctx, base, list) || rail_map.max_first <= 0) return {};
  const float height = thumb->bottom - thumb->top;
  if (!(height > 0) || track->bottom - track->top <= height) return {};
  // Keep a narrow native rail easy to grab, using both rendered meshes' widths.
  const float center = (thumb->left + thumb->right) * .5f;
  return {std::min({track->left, thumb->left, center - .006f}), track->top,
          std::max({track->right, thumb->right, center + .006f}), track->bottom,
          true, height, thumb->top, rows.download_viewport.has_value()};
}

MenuRail DrawPortraitSongRail(PPCContext& ctx, uint8_t* base, uint32_t list, uint32_t dir,
                             uint32_t transform) {
  if (!EnsureRailMap(ctx, base, list) || rail_map.max_first <= 0) return {};
  const auto rail = SceneMesh(ctx, base, dir, "rail.mesh");
  const auto thumb = SceneMesh(ctx, base, dir, "scroller.mesh");
  if (!rail || !thumb) return {};

  const auto layout = ui::PortraitSongs(ui::screen::CurrentMenuConfiguration().portrait_aspect);
  const float height = (layout.list_top - layout.list_bottom) / layout.list_scale;
  const float display = float(U32(base, list + 180));
  const float thumb_height = height * std::max(.10f, display / (display + rail_map.max_first));
  const float first = touch_draw_list == list ? touch_draw_position :
      std::lerp(float(U32(base, list + 224)), float(U32(base, list + 228)),
                std::clamp(F32(base, list + 236), 0.f, 1.f));
  const float fraction = std::clamp(first / float(rail_map.max_first), 0.f, 1.f);
  const float top = ui::kPortraitSongRowHeight / 2;
  constexpr float rail_x = ui::kPortraitSongRowWidth / 2;  // Center of the gutter.
  GuestCall call(ctx, base);
  const auto paint = [&](uint32_t mesh, float z, float length, float stock_height) {
    const auto world = rex::ppc::Call<uint32_t>(call.ctx, base, sub_821F13D0, mesh + 64);
    std::array<uint8_t, 64> prior;
    std::memcpy(prior.data(), base + world, prior.size());
    std::memcpy(base + world, base + transform, prior.size());
    rex::ScopeGuard restore([&] { std::memcpy(base + world, prior.data(), prior.size()); });
    // Both retail scrollbar meshes are 6 units wide with their origin at the top.
    for (uint32_t axis = 0; axis < 3; ++axis) {
      const float x_basis = F32(base, transform + axis * 4);
      const float z_basis = F32(base, transform + 32 + axis * 4);
      Float(base, world + axis * 4, x_basis * 14.f / 6);
      Float(base, world + 32 + axis * 4, z_basis * length / stock_height);
      Float(base, world + 48 + axis * 4,
            F32(base, transform + 48 + axis * 4) + rail_x * x_basis + z * z_basis);
    }
    if (auto* draw = rex::ppc::ResolveFunction(U32(base, U32(base, mesh) + 24)))
      rex::ppc::Call<void>(call.ctx, base, *draw, mesh);
    return ProjectMesh(call.ctx, base, mesh);
  };
  const auto track_bounds = paint(rail, top, height, 295.f);
  const auto thumb_bounds = paint(thumb, top - (height - thumb_height) * fraction, thumb_height, 30.f);
  if (!track_bounds || !thumb_bounds) return {};
  // The gutter and the margin on its right let a finger grab the thumb
  // without taking any space from the song rows' touch targets.
  const float gutter_padding = (track_bounds->right - track_bounds->left) / 7.f;
  return {track_bounds->left - gutter_padding, track_bounds->top, 1.f, track_bounds->bottom,
          true, thumb_bounds->bottom - thumb_bounds->top, thumb_bounds->top, true};
}

void CaptureRow(uint8_t* base, MenuBounds bounds) {
  if (!drawing || !drawing->row) return;
  const auto row = drawing->row;
  if (F32(base, row + 20) < .5f) return;
  auto& result = drawing->result;
  const int index = U32(base, row + 36);
  auto it = std::find_if(result.rows.begin(), result.rows.end(), [index](const MenuRow& r) { return r.index == index; });
  if (it == result.rows.end()) {
    result.rows.push_back({{}, index, U32(base, row + 24) != 2 && U32(base, row + 28) != 2, bounds});
  } else {
    bounds.left = std::min(bounds.left, it->bounds->left); bounds.right = std::max(bounds.right, it->bounds->right);
    bounds.top = std::min(bounds.top, it->bounds->top); bounds.bottom = std::max(bounds.bottom, it->bounds->bottom);
    it->bounds = bounds;
  }
}

void PrepareWrappedSongLabel(PPCContext& ctx, uint8_t* base, uint32_t label, float height) {
  if (U32(base, label + 96) != 0 || F32(base, label + 88) != height) {
    rex::memory::store_and_swap<uint32_t>(base + label + 96, 0);
    Float(base, label + 88, height);
    base[label + 178] = 1;
  }
  if (base[label + 178]) UpdateMarqueeLabel(ctx, base, label, false);
}

void MeasurePortraitSongRows(PPCContext& ctx, uint8_t* base, DrawCapture& capture) {
  capture.song_rows_measured = true;
  if (!capture.first || capture.end <= capture.first || (capture.end - capture.first) % 44) return;
  const auto count = (capture.end - capture.first) / 44;
  const auto widgets = U32(base, capture.song_widgets);
  const auto end = U32(base, capture.song_widgets + 4);
  if (!widgets || end <= widgets || end - widgets > 256 || (end - widgets) % 4 || count > 32) return;

  const bool grouped = ObjectName(base, ObjectBase(base, capture.result.list)) == "songs.lst";
  constexpr float maximum = ui::kPortraitLibraryMaxRowHeight;
  constexpr float padding = ui::kPortraitLibraryRowPadding;
  constexpr float base_height = ui::kPortraitSongRowHeight;
  constexpr float step = ui::kPortraitSongRowStep;
  const auto layout = ui::PortraitSongs(ui::screen::CurrentMenuConfiguration().portrait_aspect);
  const float viewport_height = (layout.list_top - layout.list_bottom) / layout.list_scale;
  capture.song_rows.resize(count, {base_height});
  std::array<float, 32> minimums{};
  for (uint32_t i = 0; i < count; ++i) {
    const auto row = capture.first + 44 * i;
    const bool heading = U32(base, row + 24) == 2 || U32(base, row + 28) == 2;
    auto& height = capture.song_rows[i].height;
    if (heading) height = grouped ? ui::kPortraitSongHeadingHeight : 30.f;
    minimums[i] = height;
    if (!base[row]) continue;
    for (auto at = widgets; at < end; at += 4) {
      const auto widget = U32(base, at);
      if (!widget || U32(base, U32(base, widget) + 100) != 0x824EA558) continue;
      // UIListLabel's Draw visits its UILabel elements in the draw-state
      // order, with the native spare already attached during a scroll.
      const auto elements = U32(base, widget + 92), limit = U32(base, widget + 96);
      if (!elements || limit < elements || (limit - elements) / 4 <= i) continue;
      const auto element = U32(base, elements + 4 * i);
      if (!element || U32(base, U32(base, element) + 8) != 0x824E9A90) continue;
      const auto label = U32(base, element + 8);
      if (!label || MarqueeLabelText(base, label).empty()) continue;
      PrepareWrappedSongLabel(ctx, base, label, 0);
      const float measured = std::abs(F32(base, label + 156));
      if (std::isfinite(measured)) height = std::max(height, std::min(maximum, measured + padding));
    }
  }
  // The native list owns its display count and scroll state. Allocate
  // remaining viewport space to wrapped titles, including during a scroll
  // when either edge row can become part of the settled viewport.
  const auto display = std::clamp(capture.song_display_rows, 1u, count);
  float expansion = 1.f;
  for (uint32_t start = 0; start + display <= count; ++start) {
    float reserved = (display - 1) * (step - base_height), extra = 0;
    for (uint32_t i = start; i < start + display; ++i) {
      reserved += minimums[i];
      extra += capture.song_rows[i].height - minimums[i];
    }
    if (extra > 0) expansion = std::min(expansion, std::clamp((viewport_height - reserved) / extra, 0.f, 1.f));
  }
  for (uint32_t i = 0; i < count; ++i)
    capture.song_rows[i].height = std::lerp(minimums[i], capture.song_rows[i].height, expansion);

  // Convert the native fractional slot motion to the first row's actual
  // travel, then apply the measured height difference at each slot.
  const float fraction = std::clamp(F32(base, capture.first + 12) / step, 0.f, 1.f);
  float removed = -fraction * (base_height - capture.song_rows.front().height);
  for (auto& row : capture.song_rows) {
    row.offset = removed + (base_height - row.height) / 2;
    removed += base_height - row.height;
  }
}

const DrawCapture::SongRow* CurrentPortraitSongRow() {
  if (!drawing || !drawing->row) return nullptr;
  const auto index = (drawing->row - drawing->first) / 44;
  return index < drawing->song_rows.size() ? &drawing->song_rows[index] : nullptr;
}

void SetListMaterialAlpha(uint8_t* base, uint32_t material, float alpha) {
  Float(base, material + 56, alpha);
  rex::memory::store_and_swap<uint32_t>(base + material + 520, U32(base, material + 520) | 1);
}

void DrawPortraitSongRow(PPCContext& ctx, uint8_t* base) {
  const auto screen = DrawScreenName();
  if (!drawing || !drawing->row || ctx.r7.u32 ||
      !PortraitLayoutForScreen(screen) ||
      (screen != "song_select_screen" && screen != "inbox_screen" && !PortraitStoreActive())) return;
  const auto label = U32(base, ctx.r3.u32 + 8);
  const bool messages = screen == "inbox_screen";
  const auto inbox = ui::PortraitMessages(ui::screen::CurrentMenuConfiguration().portrait_aspect);
  // The authored store lists draw title fields before their ownership and
  // count fields. Their UIListLabel instances do not expose a provider name.
  if (!drawing->store_rows) {
    const auto widget = U32(base, ctx.r3.u32 + 4);
    if (!PortraitListRowField(screen, ObjectName(base, widget)) &&
        !PortraitListRowField(screen, ObjectName(base, ObjectBase(base, widget)))) return;
  }
  if (!label || drawing->painted_rows.contains(drawing->row)) return;
  const auto text = U32(base, label + 80);
  if (!text || !base[text]) return;
  const bool selected = !drawing->suppress && U32(base, drawing->row + 24) == 1;
  const bool heading = U32(base, drawing->row + 24) == 2 || U32(base, drawing->row + 28) == 2;
  const auto dir = drawing->resource;
  const auto mesh = SceneMesh(ctx, base, dir, heading ? "portrait_header.mesh" :
                              selected ? "portrait_selected.mesh" : "portrait_row.mesh");
  if (!mesh) {
    static thread_local std::unordered_set<uint32_t> missing;
    if (settings::title::mouse_native_trace.Get() && missing.insert(dir).second)
      REXLOG_INFO("native_mouse: portrait row mesh unavailable dir={:08X} widget={:08X} label={:08X}",
                  dir, drawing->widget, label);
    return;
  }
  const bool grouped_songs = screen == "song_select_screen" &&
      ObjectName(base, ObjectBase(base, drawing->result.list)) == "songs.lst";
  const auto* song = CurrentPortraitSongRow();
  const float height = song ? song->height : heading ? (grouped_songs ? ui::kPortraitSongHeadingHeight : 30.f)
      : messages ? inbox.row_height : ui::kPortraitSongRowHeight;
  PrepareWrappedSongLabel(ctx, base, label, song ? 0 : messages ? inbox.row_height - 2 :
                                      ui::kPortraitSongRowHeight - 5);
  drawing->painted_rows.insert(drawing->row);
  // UIListLabelElement receives the label's final transform after provider
  // spacing, animation and portrait fitting. Derive the row rectangle from
  // that same transform, retaining the guest's own mesh, material and draw.
  std::array<float, 16> matrix{};
  for (size_t i = 0; i < matrix.size(); ++i) matrix[i] = F32(base, ctx.r4.u32 + uint32_t(i * 4));
  GuestCall call(ctx, base);
  const float row_width = messages ? inbox.width : song ? ui::kPortraitSongRowWidth : 420.f;
  const float text_inset = messages ? inbox.text_inset : 14.f;
  const auto paint = [&](uint32_t surface, float rim) {
    const auto world = rex::ppc::Call<uint32_t>(call.ctx, base, sub_821F13D0, surface + 64);
    std::array<uint8_t, 64> prior{};
    std::memcpy(prior.data(), base + world, prior.size());
    // The button template's vertices lie in XY, while labels lie in XZ.
    for (uint32_t axis = 0; axis < 3; ++axis) {
      Float(base, world + axis * 4, matrix[axis] * (row_width + 2 * rim) / 300);
      Float(base, world + 16 + axis * 4, matrix[8 + axis] * (height + 2 * rim) / 30);
      Float(base, world + 32 + axis * 4, -matrix[4 + axis]);
      Float(base, world + 48 + axis * 4,
            matrix[12 + axis] - (text_inset + rim) * matrix[axis] + (height / 2 + rim) * matrix[8 + axis]);
    }
    const auto material = U32(base, surface + 292);
    const float alpha = material ? F32(base, material + 56) : 1.f;
    if (material) SetListMaterialAlpha(base, material, alpha * float(ctx.f1.f64));
    rex::ScopeGuard restore([&] {
      std::memcpy(base + world, prior.data(), prior.size());
      if (material) SetListMaterialAlpha(base, material, alpha);
    });
    if (auto* draw = rex::ppc::ResolveFunction(U32(base, U32(base, surface) + 24)))
      rex::ppc::Call<void>(call.ctx, base, *draw, surface);
    if (rim == 0)
      if (const auto bounds = ProjectMesh(call.ctx, base, surface)) CaptureRow(base, *bounds);
  };
  if (drawing->store_rows && !heading)
    if (const auto border = SceneMesh(ctx, base, dir, "portrait_row_border.mesh")) paint(border, 1.25f);
  paint(mesh, 0);
}

void CaptureLabel(PPCContext& ctx, uint8_t* base, float marquee_width) {
  if (!drawing || !drawing->row || ctx.r7.u32) return;
  const auto row = drawing->row;
  const auto label = U32(base, ctx.r3.u32 + 8);
  const auto camera = U32(base, 0x8284A108);
  if (!label || !camera || F32(base, row + 20) < .5f) return;
  // Retail UILabel stores its current text rectangle at +144. The stock
  // UIList bounding-box path omits the final slot transform; the rendering
  // path provides that exact transform in r4, including provider adjustments.
  const float text_width = F32(base, label + 152), height = F32(base, label + 156);
  const bool overflow = marquee_width > 0 && text_width > marquee_width;
  const float x = overflow ? -marquee_width / 2 : F32(base, label + 144);
  const float width = overflow ? marquee_width : text_width;
  const float z = F32(base, label + 148);
  if (!(width > 0) || height == 0) return;
  GuestCall call(ctx, base); auto& c = call.ctx;
  const auto local = call.scratch, world = local + 16, projected = local + 32;
  MenuBounds bounds{1e10f, 1e10f, -1e10f, -1e10f};
  for (unsigned corner = 0; corner < 4; ++corner) {
    Float(base, local, x + (corner & 1 ? width : 0));
    Float(base, local + 4, 0);
    Float(base, local + 8, z + (corner & 2 ? height : 0));
    c.r3.u32 = local; c.r4.u32 = ctx.r4.u32; c.r5.u32 = world;
    sub_821E14A8(c, base);
    c.r3.u32 = camera; c.r4.u32 = world; c.r5.u32 = projected;
    sub_821FF4A0(c, base);
    const auto px = F32(base, projected), py = F32(base, projected + 4);
    if (!std::isfinite(px) || !std::isfinite(py)) return;
    bounds.left = std::min(bounds.left, px); bounds.right = std::max(bounds.right, px);
    bounds.top = std::min(bounds.top, py); bounds.bottom = std::max(bounds.bottom, py);
  }
  CaptureRow(base, bounds);
}

std::optional<MenuBounds> ProjectMenuBox(PPCContext& ctx, uint8_t* base, float x, float y,
                                         float z, float width, float height, uint32_t transform);

bool DrawDownloadQueueRow(PPCContext& ctx, uint8_t* base) {
  using namespace ui::download_queue;
  if (!drawing || !drawing->download_queue_directory) return false;
  if (!drawing->row || ctx.r7.u32) return true;
  const uint32_t index = U32(base, drawing->row + 36);
  const auto& view = CurrentView();
  if (index >= view.rows.size() || !drawing->painted_rows.insert(drawing->row).second) return true;
  const auto& row = view.rows[index];
  const auto dir = drawing->download_queue_directory;
  const auto layout = ui::download_queue::Geometry(PortraitLayoutForScreen(DrawScreenName()),
                                                  ui::screen::CurrentMenuConfiguration().portrait_aspect);
  const auto bounds = ProjectMenuBox(ctx, base, layout.Left(), 0, -layout.row_height / 2 + 1,
                                     layout.RowWidth(), layout.row_height - 2, ctx.r4.u32);
  if (!bounds) return true;
  if (const auto& viewport = drawing->result.download_viewport;
      viewport && (bounds->top < viewport->top - .002f || bounds->bottom > viewport->bottom + .002f))
    return true;
  CaptureRow(base, *bounds);

  std::array<float, 16> matrix{};
  for (uint32_t i = 0; i < matrix.size(); ++i) matrix[i] = F32(base, ctx.r4.u32 + i * 4);
  GuestCall call(ctx, base);
  const auto offset = [&](uint32_t transform, float x, float z) {
    for (uint32_t axis = 0; axis < 3; ++axis)
      Float(base, transform + 48 + axis * 4,
            matrix[12 + axis] + x * matrix[axis] + z * matrix[8 + axis]);
  };
  const auto mesh = [&](const char* name, float x = 0, float scale = 1, bool accent = false) {
    const auto part = DownloadQueueDrawable(ctx, base, dir, name, true);
    if (!part) return;
    const auto world = rex::ppc::Call<uint32_t>(call.ctx, base, sub_821F13D0, part + 64);
    std::array<uint8_t, 64> prior{};
    std::memcpy(prior.data(), base + world, prior.size());
    std::memcpy(base + world, base + ctx.r4.u32, prior.size());
    for (uint32_t axis = 0; axis < 3; ++axis) {
      Float(base, world + axis * 4, matrix[axis] * scale);
      Float(base, world + 16 + axis * 4, matrix[8 + axis]);
      Float(base, world + 32 + axis * 4, -matrix[4 + axis]);
    }
    offset(world, x, 0);
    const uint32_t material = accent ? U32(base, part + 292) : 0;
    const auto paint_rgb = [&](std::array<float, 3> color) {
      for (uint32_t axis = 0; axis < color.size(); ++axis)
        Float(base, material + 44 + axis * 4, color[axis]);
      rex::memory::store_and_swap<uint32_t>(base + material + 520, U32(base, material + 520) | 1);
    };
    std::array<float, 3> prior_rgb{};
    if (material) {
      for (uint32_t axis = 0; axis < prior_rgb.size(); ++axis)
        prior_rgb[axis] = F32(base, material + 44 + axis * 4);
      paint_rgb({.025f, .52f, 1});
    }
    rex::ScopeGuard restore([&] {
      std::memcpy(base + world, prior.data(), prior.size());
      if (material) paint_rgb(prior_rgb);
    });
    if (auto* draw = rex::ppc::ResolveFunction(U32(base, U32(base, part) + 24)))
      rex::ppc::Call<void>(call.ctx, base, *draw, part);
  };
  const auto label = [&](std::string_view field, const std::string& content, float x, float z,
                         float max_width = 0, float max_height = 0, float marquee_width = 0) {
    if (content.empty()) return 0.f;
    const auto anchor = U32(base, ctx.r3.u32 + 8);
    if (!anchor) return 0.f;
    const auto name = "queue_row_" + std::string(field) + "_" +
                      std::to_string(index % kVisibleRows) + ".lbl";
    const auto object = DownloadQueueDrawable(ctx, base, dir, name, false);
    if (!object) return 0.f;
    const auto widget = object - (ObjectBase(base, anchor) - anchor);
    const auto set_text = [&](const std::string& text) {
      const auto prior_text = U32(base, widget + 80);
      if (!prior_text || text != reinterpret_cast<const char*>(base + prior_text)) {
        GuestCall update(ctx, base, uint32_t(256 + text.size()));
        std::memcpy(base + update.scratch, text.c_str(), text.size() + 1);
        rex::ppc::Call<void>(update.ctx, base, __imp__sub_824BC7D0, widget, update.scratch, uint32_t(0));
      }
      if (base[widget + 178])
        rex::ppc::Call<void>(call.ctx, base, sub_824BAF98, widget, uint32_t(0));
    };
    const auto text_height = [&] { return std::abs(F32(base, widget + 156)); };
    if (max_height > 0) {
      struct FittedText {
        std::string source;
        std::string text;
        float width = 0;
        float height = 0;
      };
      static thread_local std::unordered_map<uint32_t, FittedText> fitted_labels;
      if (fitted_labels.size() >= 64 && !fitted_labels.contains(widget)) fitted_labels.clear();
      auto& fitted = fitted_labels[widget];
      if (fitted.source != content || fitted.width != max_width || fitted.height != max_height) {
        fitted = {content, ui::help::FitCaption(content, [&](const std::string& candidate) {
          set_text(candidate);
          return F32(base, widget + 152) <= max_width && text_height() <= max_height;
        }), max_width, max_height};
      }
      if (fitted.text.empty()) return 0.f;
      set_text(fitted.text);
    } else {
      set_text(content);
    }
    const auto transform = widget + 72 + U32(base, U32(base, widget + 72) + 16);
    const auto world = WorldTransformForDraw(transform, [base](uint32_t at) { return base[at]; },
        [&](uint32_t at) { return rex::ppc::Call<uint32_t>(call.ctx, base, sub_821F13D0, at); });
    std::array<uint8_t, 64> prior{};
    std::memcpy(prior.data(), base + world, prior.size());
    std::memcpy(base + world, base + ctx.r4.u32, prior.size());
    offset(world, x, z);
    rex::ScopeGuard restore([&] { std::memcpy(base + world, prior.data(), prior.size()); });
    if (marquee_width > 0) {
      if (F32(base, widget + 152) > marquee_width) {
        RetainMarqueeGlyphs(ctx, base, widget);
        const auto ink = InlineHelpGlyphBounds(widget,
            [base](uint32_t at) { return U32(base, at); },
            [base](uint32_t at) { return F32(base, at); });
        // The label is left-aligned at the slot origin. Its guest glyphs and
        // clip width share the row transform at every render scale.
        call.ctx.r3.u32 = widget + 260;
        if (ink && DrawMarqueeLabel(call.ctx, base, widget, content, *ink,
                                    marquee_width / 2, marquee_width, dir, row.id,
                                    __imp__sub_824BC668)) return text_height();
      }
      RestoreMenuGlyphUpload(ctx, base, widget, true);
    }
    rex::ppc::Call<void>(call.ctx, base, __imp__sub_824BC668, widget + 260);
    return text_height();
  };

  if (!drawing->suppress && drawing->selected == int(index)) mesh("queue_row_selected.mesh");
  if (index + 1 < view.rows.size()) mesh("queue_row_divider.mesh");
  const auto text_x = layout.TitleX();
  std::string caption = row.status;
  if (view.history) {
    const float x = layout.Left() + 15;
    const float width = layout.RowWidth() - 28;
    label("history_title", row.title, x, layout.portrait ? 15 : 10, 0, 0, width);
    if (!layout.portrait && !row.timestamp.empty()) caption += "  ·  " + row.timestamp;
    if (!row.artist.empty()) caption += "  ·  " + row.artist;
    label("history_status", caption, x, layout.portrait ? -3 : -13, width,
          layout.portrait ? 15.f : 0.f);
    if (layout.portrait) label("history_time", row.timestamp, x, -18, width, 14.f);
    return true;
  }

  if (row.active && !layout.portrait) mesh("queue_row_active.mesh");
  mesh("queue_row_track.mesh");
  const std::string percent = row.percent >= 0 ? std::to_string(row.percent) + "%" : "";
  if (layout.portrait) {
    if (row.percent > 0) {
      const int step = std::clamp((row.percent * kRingSteps + 50) / 100, 1, kRingSteps);
      const auto name = "queue_row_arc_" + std::to_string(step) + ".mesh";
      mesh(name.c_str(), 0, 1, row.active);
    }
    if (row.downloading && !percent.empty()) caption = percent;
    const float width = layout.TitleWidth();
    label("title", row.title, text_x, 16, 0, 0, width);
    constexpr float detail_top = 6;
    const float artist_height = label("artist", row.artist, text_x, detail_top,
                                      width, kPortraitArtistLine);
    label("status", caption, text_x, detail_top - (artist_height > 0 ? kPortraitArtistLine : 0),
          width, kPortraitArtistLine);
  } else {
    if (row.percent > 0) mesh("queue_row_fill.mesh", layout.ProgressX(), row.percent / 100.f, row.active);
    mesh("queue_row_separator_one.mesh");
    mesh("queue_row_separator_two.mesh");
    label("title", row.title, text_x, 10, 0, 0, layout.TitleWidth());
    if (!row.artist.empty()) caption += "  ·  " + row.artist;
    label("status", caption, text_x, -13);
    label("percent", percent, layout.ProgressX() + layout.ProgressWidth() + 23, 0);
  }
  mesh(row.active ? "queue_row_pause.mesh" : "queue_row_play.mesh");
  mesh("queue_row_cancel.mesh");

  const std::string id = std::to_string(row.id);
  const auto action = [&](float x, DownloadQueueRowAction kind) {
    const float width = layout.portrait ? layout.RowActionSize() : 60.f;
    const float height = layout.portrait ? layout.RowActionSize() : 49.f;
    if (const auto hit = ProjectMenuBox(ctx, base, x - width / 2, 0, -height / 2,
                                       width, height, ctx.r4.u32))
      CaptureDownloadQueueRowAction(*hit, int(index), kind, id);
  };
  action(layout.ToggleX(), row.active ? DownloadQueueRowAction::kPause : DownloadQueueRowAction::kResume);
  action(layout.CancelX(), DownloadQueueRowAction::kCancel);
  return true;
}

void DrawListLabel(PPCContext& ctx, uint8_t* base) {
  if (DrawDownloadQueueRow(ctx, base)) return;
  const float width = drawing && drawing->row && !ctx.r7.u32 ? drawing->marquee_width : 0;
  const auto label = !ctx.r7.u32 ? U32(base, ctx.r3.u32 + 8) : 0;
  const auto* song = CurrentPortraitSongRow();
  if (label && song) {
    const float height = song->height - ui::kPortraitLibraryRowPadding;
    if (std::abs(F32(base, label + 156)) > height) {
      RetainMarqueeGlyphs(ctx, base, label);
      const auto ink = InlineHelpGlyphBounds(label,
          [base](uint32_t at) { return U32(base, at); },
          [base](uint32_t at) { return F32(base, at); });
      if (ink && DrawMarqueeLabel(ctx, base, label, MarqueeLabelText(base, label), *ink, 0,
          height, drawing->result.list, U32(base, drawing->row + 36), __imp__sub_824E9A90,
          GlyphScrollAxis::kVertical)) return;
    }
  }
  const auto text = label && width > 0 ? PrepareMarqueeLabel(ctx, base, label, width) : std::string_view{};
  CaptureLabel(ctx, base, text.empty() ? 0 : width);
  if (!text.empty()) {
    const auto ink = InlineHelpGlyphBounds(label,
        [base](uint32_t at) { return U32(base, at); },
        [base](uint32_t at) { return F32(base, at); });
    if (ink && DrawMarqueeLabel(ctx, base, label, text, *ink, 0, width,
                                drawing->result.list, U32(base, drawing->row + 36),
                                __imp__sub_824E9A90)) return;
  }
  RestoreMenuGlyphUpload(ctx, base, label, width > 0 || song);
  __imp__sub_824E9A90(ctx, base);
}

std::optional<MenuBounds> ProjectMenuBox(PPCContext& ctx, uint8_t* base,
                                         float x, float y, float z, float width, float height,
                                         uint32_t transform = 0) {
  const auto camera = U32(base, 0x8284A108);
  if (!camera || !(width > 0) || height == 0) return {};
  GuestCall call(ctx, base); auto& c = call.ctx;
  const auto local = call.scratch, world = local + 16, projected = local + 32;
  MenuBounds bounds{INFINITY, INFINITY, -INFINITY, -INFINITY};
  for (unsigned corner = 0; corner < 4; ++corner) {
    Float(base, local, x + (corner & 1 ? width : 0));
    Float(base, local + 4, y);
    Float(base, local + 8, z + (corner & 2 ? height : 0));
    if (transform) {
      c.r3.u32 = local; c.r4.u32 = transform; c.r5.u32 = world;
      sub_821E14A8(c, base);
    }
    c.r3.u32 = camera; c.r4.u32 = transform ? world : local; c.r5.u32 = projected;
    sub_821FF4A0(c, base);
    const float px = F32(base, projected), py = F32(base, projected + 4);
    if (!std::isfinite(px) || !std::isfinite(py)) return {};
    bounds.left = std::min(bounds.left, px); bounds.right = std::max(bounds.right, px);
    bounds.top = std::min(bounds.top, py); bounds.bottom = std::max(bounds.bottom, py);
  }
  return bounds;
}

namespace {
struct TutorialPaneDraw {
  uint32_t directory;
  uint64_t geometry;
  bool portrait;
};
thread_local const TutorialPaneDraw* tutorial_draw = nullptr;

void DrawTutorialNativeMesh(PPCContext& ctx, uint8_t* base, uint32_t mesh) {
  if (auto* draw = rex::ppc::ResolveFunction(U32(base, U32(base, mesh) + 24)))
    rex::ppc::Call<void>(ctx, base, *draw, mesh);
}
}  // namespace

bool DrawTutorialPane(PPCContext& ctx, uint8_t* base, uint32_t header,
                      void (*draw)(PPCContext&, uint8_t*)) {
  const auto directory = U32(base, header + 36);
  const auto shade = SceneMesh(ctx, base, directory, "tutorial_shade.mesh");
  const auto projected = shade ? ProjectMenuBox(ctx, base, 0, 0, 0, 100, 100) : std::nullopt;
  if (!projected || !(projected->right > projected->left && projected->bottom > projected->top))
    return false;

  const auto viewport = ui::CurrentPortraitViewport();
  const bool portrait = viewport.geometry_version ? viewport.width < viewport.height
                                                 : settings::GameplayPortraitEnabled();
  const auto layout = portrait ? ui::kPortraitTutorialDialog : ui::kLandscapeTutorialDialog;
  // Use the live HUD camera to fit the authored scene. Its render dimensions
  // can change independently of the logical size and safe area of the window.
  const float width = 100 / (projected->right - projected->left);
  const float height = 100 / (projected->bottom - projected->top);
  const float left = -projected->left * width, top = projected->bottom * height;
  const bool safe = viewport.width > 0 && viewport.height > 0 &&
                    viewport.safe_width > 0 && viewport.safe_height > 0;
  const float usable_w = safe ? width * viewport.safe_width / viewport.width : width;
  const float usable_h = safe ? height * viewport.safe_height / viewport.height : height;
  const float safe_x = left + (safe ? (viewport.safe_x + viewport.safe_width / 2) /
                                     viewport.width : .5f) * width;
  const float safe_z = top - (safe ? (viewport.safe_y + viewport.safe_height / 2) /
                                    viewport.height : .5f) * height;
  const float fit = std::min({1.f, usable_w * .92f / layout.width, usable_h * .92f / layout.height});

  // Shade uses its own transform and fills the viewport, including the cutouts.
  const auto shade_world = rex::ppc::Call<uint32_t>(ctx, base, sub_821F13D0, shade + 64);
  std::array<uint8_t, 64> shade_prior{};
  std::memcpy(shade_prior.data(), base + shade_world, shade_prior.size());
  Float(base, shade_world, width / 300);
  Float(base, shade_world + 24, height / 30);
  Float(base, shade_world + 48, left);
  Float(base, shade_world + 56, top);
  DrawTutorialNativeMesh(ctx, base, shade);
  std::memcpy(base + shade_world, shade_prior.data(), shade_prior.size());

  // Keep the lesson's pop animation, clipping its overshoot at the available
  // viewport. The guest group owns both the text and the frame geometry.
  const auto transform = header - 0x108;
  const auto local = transform + 8;
  std::array<uint8_t, 64> prior{};
  std::memcpy(prior.data(), base + local, prior.size());
  const float pop = std::clamp(F32(base, local), 0.f, 1.f);
  Float(base, local, fit * pop);
  Float(base, local + 40, fit * pop);
  Float(base, local + 48, safe_x);
  Float(base, local + 56, safe_z);
  rex::ppc::Call<void>(ctx, base, sub_821F0300, transform);
  const TutorialPaneDraw pane{directory, viewport.geometry_version, portrait};
  const auto previous = std::exchange(tutorial_draw, &pane);
  rex::ScopeGuard restore([&] {
    tutorial_draw = previous;
    std::memcpy(base + local, prior.data(), prior.size());
    rex::ppc::Call<void>(ctx, base, sub_821F0300, transform);
  });
  const std::string prefix = portrait ? "tutorial_portrait_" : "tutorial_landscape_";
  for (const char* part : {"panel.mesh", "rail_0.mesh", "rail_1.mesh", "rail_2.mesh"}) {
    if (const auto mesh = SceneMesh(ctx, base, directory, (prefix + part).c_str()))
      DrawTutorialNativeMesh(ctx, base, mesh);
  }
  draw(ctx, base);
  return true;
}

void DrawMenuCaptionColor(PPCContext& ctx, uint8_t* base, uint32_t label, uint32_t color,
                          float brightness);

namespace {
void UpdateTutorialLabel(PPCContext& ctx, uint8_t* base, uint32_t label, bool action) {
  struct LabelText {
    uint32_t label = 0, token = 0;
    std::string original, displayed;
  };
  static thread_local std::array<LabelText, 2> labels;
  auto& last = labels[action];
  const auto token = U32(base, label + 164);
  const auto* key = token ? reinterpret_cast<const char*>(base + token) : "";
  const auto actual = MarqueeLabelText(base, label);
  if (last.label != label || last.token != token || last.displayed != actual)
    last = {label, token, std::string(actual), std::string(actual)};
  std::string desired;
  if (last_device::Current().using_touch) {
    if (action) {
      desired = localization::Text("recomp.loading.continue");
    } else {
      const auto motion = touch::MotionAvailable()
          ? touch::ParseMotionMode(settings::title::touch_motion_deploy.Get()) : touch::MotionMode::kNone;
      desired = TouchTutorialText({key, strnlen(key, 64)},
          settings::title::touch_lane_swipe.Get() == "inverted", motion);
    }
  }
  if (desired.empty()) desired = last.original;
  if (desired == actual) return;
  GuestCall call(ctx, base, uint32_t(256 + desired.size()));
  std::memcpy(base + call.scratch, desired.c_str(), desired.size() + 1);
  rex::ppc::Call<void>(call.ctx, base, __imp__sub_824BC7D0, label, call.scratch, uint32_t(0));
  last.displayed = std::move(desired);
}

bool DrawTutorialLabel(PPCContext& ctx, uint8_t* base, uint32_t label) {
  if (!tutorial_draw) return false;
  const auto header = ObjectBase(base, label);
  if (!header || U32(base, header + 36) != tutorial_draw->directory) return false;
  const auto name = ObjectName(base, header);
  const bool action = name == "tutorial_continue.lbl";
  if (!action && name != "tutorial_instructions.lbl") return false;
  const auto layout = tutorial_draw->portrait ? ui::kPortraitTutorialDialog : ui::kLandscapeTutorialDialog;
  const float text_width = layout.TextWidth() - (action ? 16 : 0);
  if (F32(base, label + 84) != text_width) {
    Float(base, label + 84, text_width);
    base[label + 178] = 1;
  }
  UpdateTutorialLabel(ctx, base, label, action);
  if (base[label + 178]) UpdateMarqueeLabel(ctx, base, label, true);
  else RetainMarqueeGlyphs(ctx, base, label);
  const auto ink = InlineHelpGlyphBounds(label,
      [base](uint32_t at) { return U32(base, at); },
      [base](uint32_t at) { return F32(base, at); });

  bool pressed = false;
  bool enabled = false;
  if (action) {
    {
      std::lock_guard lock(mutex);
      enabled = tutorial_pad.enabled();
      pressed = enabled && tutorial_press.held();
      pressed |= tutorial_target && MenuFooterHovered(menu_pointer, *tutorial_target, enabled,
          HostPointerIsTouch());
    }
    const auto stem = tutorial_draw->portrait ? "tutorial_portrait_action" : "tutorial_landscape_action";
    std::optional<MenuBounds> bounds;
    DrawPortraitFooterSurface(ctx, base, tutorial_draw->directory, stem, 0, 1, false,
                              true, {}, &bounds, pressed, enabled);
    // Include only the button surface captured with this camera and viewport.
    std::lock_guard lock(mutex);
    if (enabled && tutorial_paused && PointerGeometryUsable() &&
        observed_pointer_geometry == tutorial_draw->geometry) {
      tutorial_target = bounds;
      tutorial_target_frame = frame_number;
    }
  }

  if (!ink) {
    __imp__sub_824BC668(ctx, base);
    return true;
  }
  const auto transformable = label + 72 + U32(base, U32(base, label + 72) + 16);
  const auto world = WorldTransformForDraw(transformable,
      [base](uint32_t at) { return base[at]; },
      [&](uint32_t object) { return rex::ppc::Call<uint32_t>(ctx, base, sub_821F13D0, object); });
  std::array<uint8_t, 64> prior{};
  std::memcpy(prior.data(), base + world, prior.size());
  rex::ScopeGuard restore([&] { std::memcpy(base + world, prior.data(), prior.size()); });
  const float height = action ? layout.action_height - 12 : layout.body_top - layout.body_bottom;
  const float scale = CalibrationTextFit((*ink)[2] - (*ink)[0], (*ink)[3] - (*ink)[1],
                                         text_width, height);
  const float sx = F32(base, world) * scale, sz = F32(base, world + 40) * scale;
  const float body_center = (layout.body_top + layout.body_bottom) / 2;
  Float(base, world + 56, F32(base, world + 56) + (action ? 0 : body_center * F32(base, world + 40)) -
          ((*ink)[1] + (*ink)[3]) / 2 * sz);
  Float(base, world + 48, F32(base, world + 48) - ((*ink)[0] + (*ink)[2]) / 2 * sx);
  for (uint32_t row = 0; row < 3; ++row)
    for (uint32_t column = 0; column < 3; ++column)
      Float(base, world + row * 16 + column * 4, F32(base, world + row * 16 + column * 4) * scale);
  const auto black = pressed ? SceneObject(ctx, base, tutorial_draw->directory,
                                           "portrait_caption_black.color") : 0;
  if (black) DrawMenuCaptionColor(ctx, base, label, black, 0);
  else __imp__sub_824BC668(ctx, base);
  return true;
}
}  // namespace

std::optional<MenuBounds> ProjectLabel(PPCContext& ctx, uint8_t* base, uint32_t label) {
  const auto style = rex::ppc::Call<uint32_t>(ctx, base, sub_824BA9F8, label, uint32_t(0));
  // DrawShowing skips fully transparent label styles.
  if (!style || !(F32(base, style + 36) > 0)) return {};
  const auto transformable = label + 72 + U32(base, U32(base, label + 72) + 16);
  const auto transform = WorldTransformForDraw(transformable,
      [base](uint32_t address) { return base[address]; },
      [&](uint32_t object) { return rex::ppc::Call<uint32_t>(ctx, base, sub_821F13D0, object); });
  return ProjectMenuBox(ctx, base, F32(base, label + 144), 0, F32(base, label + 148),
                        F32(base, label + 152), F32(base, label + 156), transform);
}

void DrawSongRailPreview(PPCContext& ctx, uint8_t* base, uint32_t label) {
  if (DrawScreenName() != "song_select_screen" || current_panel_name != "song_select_panel" ||
      !rail_drag.active || rail_drag.list != current_focus || current_input_scope ||
      !settings::title::scrollbar_shortcuts.Get() || song_rail_gesture.sections.empty()) return;
  const auto rail = RailSnapshot();
  if (!rail.valid) return;
  const auto* section = song_rail_gesture.Section(song_rail_gesture.target, rail);
  if (!section) return;

  const auto directory = U32(base, ObjectBase(base, label) + 36);
  const auto mesh = SceneMesh(ctx, base, directory, "song_rail_preview.mesh");
  const auto projected = ProjectMenuBox(ctx, base, 0, 0, 0, 100, 100);
  if (!mesh || !projected) return;
  const float px = (projected->right - projected->left) / 100;
  const float py = (projected->bottom - projected->top) / 100;
  if (!(px > 0 && py > 0)) return;

  GuestCall call(ctx, base, uint32_t(256 + section->label.size()));
  const auto text = U32(base, label + 80);
  if (!text || section->label != reinterpret_cast<const char*>(base + text)) {
    std::memcpy(base + call.scratch, section->label.c_str(), section->label.size() + 1);
    rex::ppc::Call<void>(call.ctx, base, __imp__sub_824BC7D0, label, call.scratch, uint32_t(0));
  }
  if (base[label + 178]) UpdateMarqueeLabel(ctx, base, label, true);
  else RetainMarqueeGlyphs(ctx, base, label);
  const auto style = rex::ppc::Call<uint32_t>(call.ctx, base, sub_824BA9F8, label, uint32_t(0));
  if (!style || !(F32(base, style + 36) > 0)) return;
  const auto ink = InlineHelpGlyphBounds(label, [base](uint32_t at) { return U32(base, at); },
      [base](uint32_t at) { return F32(base, at); });
  if (!ink) return;

  // Keep the callout on the list side of the rail. Size the body to the glyphs
  // and use the pointer for its vertical anchor, clamped within the track.
  constexpr float box_height = 32;
  const float max_width = std::min(126.f, (rail.left - .02f) / px - 14);
  if (max_width < 36 || rail.bottom - rail.top < box_height * py) return;
  const float ink_width = (*ink)[2] - (*ink)[0], ink_height = (*ink)[3] - (*ink)[1];
  const float scale = std::min({1.f, (max_width - 18) / std::max(ink_width, 1.f),
                                20.f / std::max(ink_height, 1.f)});
  const float width = std::clamp(ink_width * scale + 18, 36.f, max_width);
  const float x = (rail.left - projected->left) / px - width * .57f - 3;
  const float y = std::clamp(song_rail_gesture.pointer_y,
      rail.top + box_height * py / 2, rail.bottom - box_height * py / 2);
  const float z = (projected->bottom - y) / py;

  const auto mesh_world = rex::ppc::Call<uint32_t>(call.ctx, base, sub_821F13D0, mesh + 64);
  const auto label_transform = label + 72 + U32(base, U32(base, label + 72) + 16);
  const auto label_world = WorldTransformForDraw(label_transform,
      [base](uint32_t at) { return base[at]; },
      [&](uint32_t at) { return rex::ppc::Call<uint32_t>(call.ctx, base, sub_821F13D0, at); });
  std::array<uint8_t, 64> saved_mesh, saved_label;
  std::memcpy(saved_mesh.data(), base + mesh_world, saved_mesh.size());
  std::memcpy(saved_label.data(), base + label_world, saved_label.size());
  // SetWorldXfm invalidates the text's child meshes as well as placing the label.
  // Their cached transforms otherwise leave the letters at the authored origin.
  const auto apply_label_pose = [&] {
    rex::ppc::Call<void>(call.ctx, base, sub_821F12C8, label_transform, call.scratch);
  };
  rex::ScopeGuard restore([&] {
    std::memcpy(base + mesh_world, saved_mesh.data(), saved_mesh.size());
    std::memcpy(base + call.scratch, saved_label.data(), saved_label.size());
    apply_label_pose();
  });
  std::memcpy(base + call.scratch, saved_label.data(), saved_label.size());
  for (uint32_t row = 0; row < 3; ++row) {
    for (uint32_t col = 0; col < 3; ++col) {
      Float(base, call.scratch + row * 16 + col * 4, row == col ? scale : 0.f);
      Float(base, mesh_world + row * 16 + col * 4, 0.f);
    }
  }
  Float(base, mesh_world, width / 100);
  Float(base, mesh_world + 24, 1.f);
  Float(base, mesh_world + 36, -1.f);
  Float(base, mesh_world + 48, x);
  Float(base, mesh_world + 52, .2f);
  Float(base, mesh_world + 56, z);
  Float(base, call.scratch + 48, x - scale * ((*ink)[0] + (*ink)[2]) / 2);
  Float(base, call.scratch + 52, .1f);
  Float(base, call.scratch + 56, z - scale * ((*ink)[1] + (*ink)[3]) / 2);
  apply_label_pose();
  if (auto* draw = rex::ppc::ResolveFunction(U32(base, U32(base, mesh) + 24)))
    rex::ppc::Call<void>(call.ctx, base, *draw, mesh);
  __imp__sub_824BC668(ctx, base);
}

void CapturePowerupCategoryCaption(PPCContext& ctx, uint8_t* base, uint32_t label) {
  if (current_screen_name != "powerup_select_screen" || current_panel_name != "powerup_select_panel" ||
      current_input_scope || !menu_available) return;
  constexpr std::array<std::string_view, 3> names{
      "title_deployed.lbl", "title_seeded.lbl", "title_automatic.lbl"};
  const auto name = ObjectName(base, ObjectBase(base, label));
  const auto category = std::ranges::find(names, name);
  if (category == names.end()) return;
  if (const auto bounds = ProjectLabel(ctx, base, label)) {
    std::lock_guard lock(mutex);
    powerup_categories.captions[category - names.begin()] = {frame_number, *bounds};
  }
}

void DrawMenuCaptionColor(PPCContext& ctx, uint8_t* base, uint32_t label, uint32_t color,
                          float brightness = 0) {
  const auto styles = U32(base, label + 180), styles_end = U32(base, label + 184);
  if (!color || !styles || styles_end < styles || styles_end - styles < 44) {
    __imp__sub_824BC668(ctx, base); return;
  }
  // Only the primary caption changes color. Its alternate icon style keeps
  // the controller/key artwork's original colors, including while hovered.
  const auto prior_color = U32(base, styles + 12);
  const auto text_style = rex::ppc::Call<uint32_t>(ctx, base, sub_824BA9F8, label, uint32_t(0));
  std::array<uint32_t, 3> prior_rgb{};
  for (size_t i = 0; i < prior_rgb.size(); ++i) {
    prior_rgb[i] = U32(base, text_style + 24 + uint32_t(i) * 4);
    Float(base, text_style + 24 + uint32_t(i) * 4, brightness);
  }
  rex::memory::store_and_swap<uint32_t>(base + styles + 12, color);
  rex::ScopeGuard restore([&] {
    rex::memory::store_and_swap<uint32_t>(base + styles + 12, prior_color);
    for (size_t i = 0; i < prior_rgb.size(); ++i)
      rex::memory::store_and_swap<uint32_t>(base + text_style + 24 + uint32_t(i) * 4, prior_rgb[i]);
  });
  __imp__sub_824BC668(ctx, base);
}

bool PortraitManageHintDisabled(uint8_t* base, uint32_t label) {
  if (DrawScreenName() != "song_select_screen" || !PortraitLayoutForScreen(DrawScreenName())) return false;
  const auto token = U32(base, label + 164);
  if (!token) return false;
  const auto* chars = reinterpret_cast<const char*>(base + token);
  return std::string_view(chars, strnlen(chars, 64)) == "rbbz_manage_unavailable";
}

void DrawMenuHintLabel(PPCContext& ctx, uint8_t* base, uint32_t label) {
  const auto screen = DrawScreenName();
  if ((screen == "song_select_screen" || screen == "inbox_screen" || screen == "recommendation_screen" ||
       screen == "powerup_select_screen" || ui::PortraitStoreScreen(screen) ||
       ui::PortraitResultsScreen(screen) || ui::PortraitResultsTransition(screen) ||
       MobileSettingsScreen(screen)) &&
      !PortraitLayoutForScreen(screen)) {
    __imp__sub_824BC668(ctx, base);
    return;
  }
  const auto* footer = drawing_footer;
  const auto entry = footer ? std::find_if(footer->entries.begin(), footer->entries.end(),
      [label](const auto& e) { return e.label == label; }) : std::vector<InlineHelpEntry>::const_iterator{};
  if (!footer || entry == footer->entries.end()) { __imp__sub_824BC668(ctx, base); return; }
  const auto header = ObjectBase(base, footer->owner);
  const auto dir = header ? U32(base, header + 36) : 0;
  const auto black_color = dir ? SceneObject(ctx, base, dir, "portrait_caption_black.color") : 0;
  if (!black_color) { __imp__sub_824BC668(ctx, base); return; }
  const auto index = footer->index + size_t(entry - footer->entries.begin());
  const auto name = ObjectName(base, header);
  if (name == "pop_up_help.ihp") {
    __imp__sub_824BC668(ctx, base);
    return;
  }
  const bool independent = name == "continue.ihp" || name == "back.ihp" || name == "skip.ihp";
  const std::string stem = independent ? "portrait_" + name.substr(0, name.size() - 4) :
      RecommendationFooter(ctx, base, dir) ? ui::PortraitRecommendationFooterSurface(index) :
      ui::PortraitFooterSurface(index, footer->count);
  const bool disabled = PortraitManageHintDisabled(base, label);
  const bool hovered = DrawPortraitFooterSurface(ctx, base, dir, stem, index, footer->count,
                                                  !independent, true, {}, nullptr, false, !disabled);
  if (disabled) {
    DrawMenuCaptionColor(ctx, base, label, black_color, .55f);
    return;
  }
  const bool black = hovered || (DrawScreenName() == "song_select_screen" && index == 2) ||
      (DrawScreenName() == "powerup_select_screen" && index == 1 &&
       (name == "help.ihp" || name == "portrait_powerup_help.ihp")) ||
      DrawScreenName() == "splash_screen" ||
      current_panel_name == "server_connect_panel" || DrawScreenName() == "loading_screen";
  if (black) DrawMenuCaptionColor(ctx, base, label, black_color);
  else __imp__sub_824BC668(ctx, base);
}

std::string_view CalibrationToken(uint8_t* base, uint32_t label) {
  const auto address = U32(base, label + 164);
  if (!address) return {};
  const char* token = reinterpret_cast<const char*>(base + address);
  return {token, strnlen(token, 64)};
}

void UpdateCalibrationText(PPCContext& ctx, uint8_t* base, uint32_t label) {
  if (DrawScreenName().rfind("cal_", 0) != 0) return;
  const auto token = CalibrationToken(base, label);
  const bool result = token == "lag_success";
  if (!result && token != "cal_audio_desc_pad" && token != "cal_video_desc_pad") return;
  const auto address = U32(base, label + 80);
  if (!address) return;
  const char* chars = reinterpret_cast<const char*>(base + address);
  const std::string_view actual(chars, strnlen(chars, 1024));
  if (actual.size() == 1024) return;
  thread_local std::unordered_map<std::string, CalibrationPromptText> prompts;
  const bool touch = last_device::Current().using_touch;
  const bool portrait = PortraitLayoutForScreen(DrawScreenName());
  const auto desired = prompts[std::string(token)].Update(actual,
      touch && (!result || portrait), result);
  if (desired == actual || desired.size() >= 1024) return;
  GuestCall call(ctx, base, 1280);
  const auto text = call.ctx.r1.u32 + 128;
  std::memcpy(base + text, desired.c_str(), desired.size() + 1);
  call.ctx.r3.u32 = label; call.ctx.r4.u32 = text; call.ctx.r5.u32 = 0;
  __imp__sub_824BC7D0(call.ctx, base);
}

bool DrawPortraitReadingText(PPCContext& ctx, uint8_t* base, uint32_t label, std::string_view name) {
  const auto screen = DrawScreenName();
  const bool manage_body = name == "portrait_manage_prompt_body.lbl";
  const bool manage_prompt = manage_body || name == "portrait_manage_prompt_title.lbl";
  if (!manage_prompt && !(screen == "inbox_screen" || screen == "recommendation_screen" || ui::PortraitStoreScreen(screen) ?
        PortraitLayoutForScreen(screen) : settings::AuthoredInterfacePortraitEnabled())) return false;
  float x = 0, z = 0, available_width = 0, available_height = 0;
  bool align_right = false, centered = false;
  const auto aspect = ui::screen::CurrentMenuConfiguration().portrait_aspect;
  const auto header = ObjectBase(base, label);
  const auto dir = header ? U32(base, header + 36) : 0;
  const bool store_dialog = name == "error.lbl" && dir &&
      SceneObject(ctx, base, dir, "portrait_dialog_panel.mesh");
  if (store_dialog) {
    const auto dialog = ui::PortraitStoreDialog(aspect);
    z = dialog.text_top;
    available_width = dialog.TextWidth(); available_height = dialog.text_height;
    centered = true;
  } else if (manage_prompt) {
    const bool portrait = settings::InterfacePortraitEnabled();
    const auto layout = ui::PortraitSongManage(aspect);
    z = portrait ? (manage_body ? layout.ConfirmationBodyTop() : layout.ConfirmationTitleTop())
                 : (manage_body ? 65.f : 102.f);
    available_width = portrait ? layout.PromptContentWidth() : 350.f;
    available_height = manage_body ? (portrait ? layout.ConfirmationBodyHeight() : 76.f) : 30.f;
    if (F32(base, label + 84) != available_width) {
      Float(base, label + 84, available_width);
      base[label + 178] = 1;
    }
    centered = true;
  } else if (name == "portrait_manage_sources_title.lbl" || name == "portrait_manage_sources_body.lbl") {
    const auto layout = ui::PortraitSongManage(aspect);
    const bool title = name == "portrait_manage_sources_title.lbl";
    z = title ? layout.prompt_title_top : layout.prompt_body_top;
    available_width = layout.PromptContentWidth();
    available_height = title ? 34.f : layout.prompt_body_height;
    centered = true;
  } else if ((name == "song.lbl" || name == "drm.lbl") && dir &&
             IsSongManagementPanel(current_panel_name) && dir == current_dialog_dir) {
    const auto layout = ui::PortraitSongManage(aspect);
    const bool title = name == "song.lbl";
    x = layout.offer.Left();
    z = title ? layout.song_title_top : layout.BodyTop();
    available_width = layout.offer.TextWidth();
    available_height = title ? layout.song_title_height : layout.BodyHeight();
  } else if (PortraitStoreActive() && DrawScreenName() == "store_info_screen" && dir &&
             SceneObject(ctx, base, dir, "portrait_store_info.mesh")) {
    const auto offer = ui::PortraitStoreOffer(aspect);
    const auto labels = ui::PortraitStoreOfferLabels(offer);
    const auto text = std::find_if(labels.begin(), labels.end(),
                                   [name](const auto& item) { return item.name == name; });
    if (text == labels.end()) return false;
    x = offer.Left(); z = text->top;
    available_width = offer.TextWidth(); available_height = text->height;
  } else if (DrawScreenName() == "inbox_screen" && (name == "subject.lbl" || name == "message.lbl")) {
    const auto layout = ui::PortraitMessages(aspect);
    const bool subject = name == "subject.lbl";
    x = -layout.width / 2 + ui::kPortraitLibraryInset; z = subject ? layout.subject_top : layout.body_top;
    available_width = layout.width - 2 * ui::kPortraitLibraryInset;
    available_height = subject ? layout.subject_height : layout.body_height;
  } else if (DrawScreenName() == "recommendation_screen") {
    // UIList draws a cloned label. Its provider field keeps the authored name.
    const bool category = name == "rec_type.lbl" || (drawing && drawing->row &&
        ObjectName(base, ObjectBase(base, drawing->widget)) == "rec_type");
    if (!category && !RecommendationFooter(ctx, base, dir)) return false;
    const auto layout = ui::PortraitRecommendations(aspect);
    x = layout.Left(); available_width = layout.TextWidth();
    if (category) { z = layout.TypeTop(); available_height = layout.type_height; }
    else if (name == "song_title.lbl") { z = layout.TitleTop(); available_height = layout.title_height; }
    else if (name == "song_artist.lbl") { z = layout.ArtistTop(); available_height = layout.artist_height; }
    else if (name == "song_info.lbl") { z = layout.InfoTop(); available_height = layout.info_height; }
    else if (name == "description.lbl") { z = layout.ReasonTop(); available_height = layout.reason_height; }
    else if (name == "lb_title.lbl") { z = layout.leaderboard_title_top; available_height = 12; }
    else if (name == "rank_first.lbl" || name == "unavailablel.lbl") { z = layout.leaderboard_z; available_height = 24; }
    else if (name == "portrait_rec_empty.lbl") { z = 90; available_height = 48; }
    else if (name == "portrait_rec_position.lbl") {
      x = -layout.Left(); z = layout.position_top;
      available_width = layout.PositionWidth(); available_height = layout.position_height;
      align_right = true;
    }
    else return false;
  } else return false;
  // The guest can discard the CPU quads after uploading a dynamic label.
  // Keep them available to center the visible ink and clip long modal copy.
  if (base[label + 178]) {
    UpdateMarqueeLabel(ctx, base, label, centered);
  } else if (centered) {
    RetainMarqueeGlyphs(ctx, base, label);
  }
  const auto ink = InlineHelpGlyphBounds(label,
      [base](uint32_t at) { return U32(base, at); },
      [base](uint32_t at) { return F32(base, at); });
  const float left = ink ? (*ink)[0] : F32(base, label + 144);
  const float rect_height = F32(base, label + 156);
  // The fallback rectangle starts at either edge depending on the height sign.
  const float top = ink ? (*ink)[3] : F32(base, label + 148) + std::max(0.f, rect_height);
  const float width = ink ? (*ink)[2] - left : F32(base, label + 152);
  const float height = ink ? top - (*ink)[1] : std::abs(rect_height);
  if (!(width > 0 && height > 0)) { __imp__sub_824BC668(ctx, base); return true; }
  const auto transformable = label + 72 + U32(base, U32(base, label + 72) + 16);
  const auto world = WorldTransformForDraw(transformable,
      [base](uint32_t at) { return base[at]; },
      [&](uint32_t object) { return rex::ppc::Call<uint32_t>(ctx, base, sub_821F13D0, object); });
  std::array<uint8_t, 64> prior{};
  std::memcpy(prior.data(), base + world, prior.size());
  rex::ScopeGuard restore([&] { std::memcpy(base + world, prior.data(), prior.size()); });
  const auto fit = hooks::PortraitDrawFit();
  const bool inbox_body = DrawScreenName() == "inbox_screen" && name == "message.lbl";
  const bool reading = inbox_body || manage_body;
  const float scale = reading ? std::min(1.f, available_width * fit.scale /
      std::max(std::abs(F32(base, world)) * width, 1.f)) :
      CalibrationTextFit(std::abs(F32(base, world)) * width,
          std::abs(F32(base, world + 40)) * height, available_width * fit.scale, available_height * fit.scale);
  for (uint32_t row = 0; row < 3; ++row)
    for (uint32_t column = 0; column < 3; ++column)
      Float(base, world + row * 16 + column * 4, F32(base, world + row * 16 + column * 4) * scale);
  if (store_dialog || manage_body)
    z -= std::max(0.f, available_height - std::abs(F32(base, world + 40)) * height / fit.scale) / 2;
  // Center-aligned UILabels lay out around local X=0. The fallback rectangle
  // reports the wrap area and can include unequal blank space around the ink.
  const float anchor_x = centered ? (ink ? left + width / 2 : 0.f)
                                  : align_right ? left + width : left;
  Float(base, world + 48, fit.X(x) + drawing_panel_translation.x -
      F32(base, world) * anchor_x - F32(base, world + 32) * top);
  Float(base, world + 56, fit.Z(z) + drawing_panel_translation.y -
      F32(base, world + 8) * anchor_x - F32(base, world + 40) * top);
  if (reading && ink) {
    const float text_scale = std::abs(F32(base, world + 40)) / fit.scale;
    if (!(text_scale > 0)) { __imp__sub_824BC668(ctx, base); return true; }
    const float maximum = std::max(0.f, height * text_scale - available_height);
    float offset = 0;
    // Project the fixed reading strip before translating its overflowing text.
    const auto rectangle = label + 144;
    std::array<uint8_t, 16> prior_rectangle{};
    std::memcpy(prior_rectangle.data(), base + rectangle, prior_rectangle.size());
    Float(base, rectangle, left);
    Float(base, rectangle + 4, top - available_height / text_scale);
    Float(base, rectangle + 8, available_width / text_scale);
    Float(base, rectangle + 12, available_height / text_scale);
    const auto bounds = ProjectLabel(ctx, base, label);
    std::memcpy(base + rectangle, prior_rectangle.data(), prior_rectangle.size());
    const bool reading_inbox = inbox_body && current_screen_name == "inbox_screen" &&
        current_panel_name == "inbox_panel" && !current_input_scope;
    const bool reading_manage = manage_body && maximum > 0 && dir == current_dialog_dir &&
        IsSongManagementPanel(current_panel_name);
    if (bounds && (reading_inbox || reading_manage)) {
      static thread_local std::string previous_text;
      const auto chars = U32(base, label + 80);
      const std::string text = chars ? std::string(reinterpret_cast<char*>(base + chars),
          strnlen(reinterpret_cast<char*>(base + chars), 2048)) : std::string{};
      const int selection = reading_inbox && current_focus ? SelectedRow(ctx, base, current_focus) : -1;
      std::lock_guard lock(mutex);
      if (text != previous_text || reading_target.screen != current_screen ||
          reading_target.focus != current_focus || reading_target.selection != selection) {
        reading_target = {};
        previous_text = text;
      }
      reading_target.screen = current_screen; reading_target.focus = current_focus;
      reading_target.selection = selection;
      reading_target.frame = frame_number; reading_target.bounds = *bounds;
      reading_target.maximum = maximum;
      reading_target.offset = std::clamp(reading_target.offset, 0.f, maximum);
      reading_target.pitch = (bounds->bottom - bounds->top) * kReadingLineStep / available_height;
      reading_target.scroll.Limit(maximum / kReadingLineStep);
      offset = reading_target.offset;
    }
    Float(base, world + 56, F32(base, world + 56) + offset * fit.scale);
    if (maximum > 0) {
      const auto clipped = ReadingGlyphsOutside(label, top - (offset + available_height) / text_scale,
          top - offset / text_scale,
          [base](uint32_t at) { return U32(base, at); },
          [base](uint32_t at) { return F32(base, at); });
      if (clipped) {
        std::unordered_set<uint32_t> meshes;
        for (const auto& glyph : *clipped) {
          for (uint32_t corner = 0; corner < 4; ++corner)
            Float(base, glyph.vertices + corner * 96, glyph.x[0]);
          meshes.insert(glyph.mesh);
        }
        const auto sync = [&] {
          for (const auto mesh : meshes) {
            GuestCall call(ctx, base);
            // Sync positions while retaining the CPU vertices used for restoration.
            rex::ppc::Call<void>(call.ctx, base, sub_8220DB30, mesh, uint32_t(0x201));
          }
        };
        sync();
        rex::ScopeGuard restore_glyphs([&] {
          for (const auto& glyph : *clipped)
            for (uint32_t corner = 0; corner < 4; ++corner)
              Float(base, glyph.vertices + corner * 96, glyph.x[corner]);
          sync();
        });
        __imp__sub_824BC668(ctx, base);
        return true;
      }
    }
  }
  __imp__sub_824BC668(ctx, base);
  return true;
}

bool DrawPortraitStoreDialogControl(PPCContext& ctx, uint8_t* base, uint32_t label,
                                    std::string_view name) {
  if (!PortraitLayoutForScreen(DrawScreenName()) ||
      (name != "continue.lbl" && name != "portrait_dialog_close.lbl")) return false;
  const auto header = ObjectBase(base, label);
  const auto dir = header ? U32(base, header + 36) : 0;
  if (!dir || !SceneObject(ctx, base, dir, "portrait_dialog_panel.mesh")) return false;
  const auto style = rex::ppc::Call<uint32_t>(ctx, base, sub_824BA9F8, label, uint32_t(0));
  if (!(F32(base, style + 36) > 0)) return true;
  const auto text = U32(base, label + 80);
  if (!text || !base[text]) return true;
  if (base[label + 178])
    rex::ppc::Call<void>(ctx, base, sub_824BAF98, label, uint32_t(0));
  const auto ink = InlineHelpGlyphBounds(label,
      [base](uint32_t at) { return U32(base, at); },
      [base](uint32_t at) { return F32(base, at); });
  if (!ink) return true;
  const bool close = name == "portrait_dialog_close.lbl";
  // Directory lookup returns the Hmx::Object base. Both labels use the same
  // UILabel layout, so recover the component before reading its RndText.
  const auto primary_object = close ? SceneObject(ctx, base, dir, "continue.lbl") : header;
  const auto primary = primary_object ? primary_object - (header - label) : 0;
  const auto primary_text = primary ? U32(base, primary + 80) : 0;
  const bool single = close && (!primary_text || !base[primary_text]);
  const std::string stem = single ? "portrait_dialog_single" :
      close ? "portrait_dialog_close" : "portrait_dialog_action";
  const bool hovered = DrawPortraitFooterSurface(ctx, base, dir, stem, 0, 0, false);
  const auto mesh = SceneMesh(ctx, base, dir, (stem + ".mesh").c_str());
  const auto dialog_context = dialog_target_state.Snapshot();
  if (dialog_context.available && dir == dialog_context.directory)
    if (const auto bounds = mesh ? ProjectMesh(ctx, base, mesh) : std::nullopt)
      dialog_target_state.Capture(dialog_context, *bounds, MenuHintButton(close ? 2 : 1));
  const auto dialog = ui::PortraitStoreDialog(ui::screen::CurrentMenuConfiguration().portrait_aspect);
  const auto fit = hooks::PortraitDrawFit();
  const auto transform = label + 72 + U32(base, U32(base, label + 72) + 16);
  const auto world = WorldTransformForDraw(transform,
      [base](uint32_t at) { return base[at]; },
      [&](uint32_t object) { return rex::ppc::Call<uint32_t>(ctx, base, sub_821F13D0, object); });
  std::array<uint8_t, 64> prior{};
  std::memcpy(prior.data(), base + world, prior.size());
  rex::ScopeGuard restore([&] { std::memcpy(base + world, prior.data(), prior.size()); });
  const float action_width = single ? dialog.SingleWidth() : dialog.ActionWidth();
  const float action_x = single ? 0.f : close ? -dialog.ActionX() : dialog.ActionX();
  const float scale = std::min({1.f,
      (action_width - 8) * fit.scale /
          std::max(std::abs(F32(base, world)) * ((*ink)[2] - (*ink)[0]), 1.f),
      20 * fit.scale / std::max(std::abs(F32(base, world + 40)) * ((*ink)[3] - (*ink)[1]), 1.f)});
  for (uint32_t row = 0; row < 3; ++row)
    for (uint32_t column = 0; column < 3; ++column)
      Float(base, world + row * 16 + column * 4, F32(base, world + row * 16 + column * 4) * scale);
  const float cx = ((*ink)[0] + (*ink)[2]) / 2, cz = ((*ink)[1] + (*ink)[3]) / 2;
  Float(base, world + 48, fit.X(action_x) - F32(base, world) * cx - F32(base, world + 32) * cz);
  Float(base, world + 56, fit.Z(dialog.action_z) - F32(base, world + 8) * cx - F32(base, world + 40) * cz);
  if (hovered) DrawMenuCaptionColor(ctx, base, label, SceneObject(ctx, base, dir, "portrait_caption_black.color"));
  else __imp__sub_824BC668(ctx, base);
  return true;
}

bool DrawPortraitManageControl(PPCContext& ctx, uint8_t* base, uint32_t label, std::string_view name) {
  if (!name.starts_with("portrait_manage_") || !name.ends_with(".lbl")) return false;
  const auto stem = name.substr(0, name.size() - 4);
  const bool cancel = stem == "portrait_manage_prompt_cancel";
  const bool prompt = cancel || stem == "portrait_manage_prompt_accept";
  if (!prompt && !PortraitLayoutForScreen(DrawScreenName())) return false;
  const auto control = std::ranges::find_if(ui::kPortraitManageControls,
      [stem](const auto& item) { return stem == item.name; });
  if (!prompt && control == ui::kPortraitManageControls.end()) return false;
  const auto dir = U32(base, ObjectBase(base, label) + 36);
  const unsigned index = prompt ? unsigned(cancel) : unsigned(control - ui::kPortraitManageControls.begin());
  const auto aspect = ui::screen::CurrentMenuConfiguration().portrait_aspect;
  const unsigned prompt_actions = prompt ? library::guest::PortraitPromptActions() : 0;
  if (prompt && prompt_actions <= index) return true;
  const bool portrait = !prompt || settings::InterfacePortraitEnabled();
  const auto slot = prompt
      ? ui::PortraitManagePromptAction(aspect, cancel, prompt_actions == 1, portrait)
      : ui::PortraitManageAction(aspect, index);
  const bool enabled = prompt || library::guest::PortraitActionEnabled(index);
  const bool focused = enabled && !last_device::Current().using_touch &&
      library::guest::FocusIndex() == index;
  std::optional<MenuBounds> bounds;
  const bool hovered = DrawPortraitFooterSurface(ctx, base, dir, std::string(stem), 0, 0, false,
                                                 portrait || focused, slot, &bounds, focused, enabled);
  if (!portrait && hovered && !focused)
    DrawPortraitFooterSurface(ctx, base, dir, std::string(stem), 0, 0, false,
                              true, slot, nullptr, true, enabled);
  const auto dialog = dialog_target_state.Snapshot();
  if (bounds && enabled && dialog.available && dir == dialog.directory)
    dialog_target_state.Capture(dialog, *bounds, MenuHintButton(prompt ? (cancel ? 2 : 4) : control->hint));

  if (base[label + 178]) UpdateMarqueeLabel(ctx, base, label, true);
  else RetainMarqueeGlyphs(ctx, base, label);
  const auto ink = InlineHelpGlyphBounds(label, [base](uint32_t at) { return U32(base, at); },
      [base](uint32_t at) { return F32(base, at); });
  if (!ink) return true;
  const auto fit = hooks::PortraitDrawFit();
  const auto transform = label + 72 + U32(base, U32(base, label + 72) + 16);
  const auto world = rex::ppc::Call<uint32_t>(ctx, base, sub_821F13D0, transform);
  std::array<uint8_t, 64> prior{};
  std::memcpy(prior.data(), base + world, prior.size());
  rex::ScopeGuard restore([&] { std::memcpy(base + world, prior.data(), prior.size()); });
  const float scale = CalibrationTextFit((*ink)[2] - (*ink)[0], (*ink)[3] - (*ink)[1],
                                        slot.width - 8, slot.height - 8) * fit.scale;
  for (uint32_t row = 0; row < 3; ++row)
    for (uint32_t column = 0; column < 3; ++column)
      Float(base, world + row * 16 + column * 4, row == column ? scale : 0);
  Float(base, world + 48, fit.X(slot.x) + drawing_panel_translation.x - scale * ((*ink)[0] + (*ink)[2]) / 2);
  Float(base, world + 56, fit.Z(slot.z) + drawing_panel_translation.y - scale * ((*ink)[1] + (*ink)[3]) / 2);
  if (hovered || focused || !enabled)
    DrawMenuCaptionColor(ctx, base, label, SceneObject(ctx, base, dir, "portrait_caption_black.color"),
                         enabled ? 0.f : .55f);
  else
    __imp__sub_824BC668(ctx, base);
  return true;
}

bool DrawPortraitResultsLabel(PPCContext& ctx, uint8_t* base, uint32_t label, std::string_view name) {
  if (drawing_results_panel == ResultsPanel::kNone) return false;
  const auto layout = ui::PortraitResults(ui::screen::CurrentMenuConfiguration().portrait_aspect);
  float x = 0, z = 0, width = layout.width - 16, height = 0;
  // The ink anchor is the left edge, center, or right edge of the rendered text.
  float anchor = .5f;
  std::optional<ui::PortraitCalibrationAction> action_slot;
  uint16_t button = 0;
  if (drawing_results_panel == ResultsPanel::kShared) {
    if (drawing_footer && drawing_footer->entries.size() == 1 &&
        drawing_footer->entries.front().label == label) {
      action_slot = layout.Footer(drawing_footer->index, drawing_footer->count);
      x = action_slot->x; z = action_slot->z;
      width = action_slot->width - 12; height = 16;
      button = MenuHintButton(drawing_footer->entries.front().action);
    } else if (name == "song_title.lbl") {
      z = layout.title_z; height = layout.title_height;
    } else if (name == "song_score.lbl") {
      z = layout.score_z; height = 34;
    } else if (name == "challenge_title.lbl") {
      z = 214; height = 14;
    }
  } else {
    constexpr std::array rows{"base", "blitz", "solo", "finale"};
    for (size_t i = 0; i < rows.size(); ++i) {
      const std::string_view prefix = rows[i];
      if (!name.starts_with(prefix)) continue;
      const auto suffix = name.substr(prefix.size());
      if (suffix != "_label.lbl" && suffix != "_value.lbl") continue;
      const bool value = suffix == "_value.lbl";
      x = (layout.width / 2 - 10) * (value ? 1 : -1);
      z = layout.RowZ(i);
      width = layout.width * (value ? .39f : .55f) - 10;
      height = 15;
      anchor = value ? 1 : 0;
      break;
    }
    if (name.starts_with("powerup") && name.size() > 8 && name[7] >= '1' && name[7] <= '3') {
      const auto suffix = name.substr(8);
      if (suffix == "_label.lbl" || suffix == "_value.lbl") {
        const bool value = suffix == "_value.lbl";
        x = layout.PowerupX(size_t(name[7] - '1'));
        z = value ? layout.powerup_score_z : layout.powerup_name_z;
        width = layout.width / 3 - 8;
        height = value ? 15 : 18;
      }
    }
  }
  if (!height) return false;

  const bool scrolling_title = drawing_results_panel == ResultsPanel::kShared &&
      name == "song_title.lbl";
  if (base[label + 178]) UpdateMarqueeLabel(ctx, base, label, false);
  if (scrolling_title) RetainMarqueeGlyphs(ctx, base, label);
  const auto ink = InlineHelpGlyphBounds(label,
      [base](uint32_t at) { return U32(base, at); },
      [base](uint32_t at) { return F32(base, at); });
  const float rect_height = F32(base, label + 156);
  const float left = ink ? (*ink)[0] : F32(base, label + 144);
  const float bottom = ink ? (*ink)[1] : F32(base, label + 148) + std::min(0.f, rect_height);
  const float ink_width = ink ? (*ink)[2] - left : F32(base, label + 152);
  const float ink_height = ink ? (*ink)[3] - bottom : std::abs(rect_height);
  if (!(ink_width > 0 && ink_height > 0)) return false;

  const auto transformable = label + 72 + U32(base, U32(base, label + 72) + 16);
  const auto world = WorldTransformForDraw(transformable,
      [base](uint32_t at) { return base[at]; },
      [&](uint32_t object) { return rex::ppc::Call<uint32_t>(ctx, base, sub_821F13D0, object); });
  std::array<uint8_t, 64> prior;
  std::memcpy(prior.data(), base + world, prior.size());
  rex::ScopeGuard restore([&] { std::memcpy(base + world, prior.data(), prior.size()); });
  const auto fit = hooks::PortraitDrawFit();
  const float scale = scrolling_title ? 1.f : std::min({1.5f,
      width * fit.scale / std::max(1.f, std::abs(F32(base, world)) * ink_width),
      height * fit.scale / std::max(1.f, std::abs(F32(base, world + 40)) * ink_height)});
  for (uint32_t row = 0; row < 3; ++row)
    for (uint32_t column = 0; column < 3; ++column) {
      const auto address = world + row * 16 + column * 4;
      Float(base, address, F32(base, address) * scale);
    }
  const auto position = PortraitDrawPoint(x, z);
  const float ink_x = scrolling_title ? 0.f : left + anchor * ink_width;
  const float ink_z = bottom + ink_height / 2;
  Float(base, world + 48, position.x - F32(base, world) * ink_x - F32(base, world + 32) * ink_z);
  Float(base, world + 56, position.y - F32(base, world + 8) * ink_x - F32(base, world + 40) * ink_z);
  if (scrolling_title) {
    const float z_scale = std::abs(F32(base, world + 40));
    const float visible_height = z_scale > 0 ? height * fit.scale / z_scale : 0;
    const auto directory = U32(base, ObjectBase(base, label) + 36);
    if (ink && DrawMarqueeLabel(ctx, base, label, MarqueeLabelText(base, label), *ink, ink_z,
        visible_height, directory, 0, __imp__sub_824BC668, GlyphScrollAxis::kVertical)) return true;
    RestoreMenuGlyphUpload(ctx, base, label, true);
  }
  if (action_slot) {
    const auto header = ObjectBase(base, drawing_footer->owner);
    const auto dir = U32(base, header + 36);
    const auto index = drawing_footer->index;
    if (index == 0) {
      ResultsTouchTarget target;
      target.frame = frame_number;
      target.swipe_area = ProjectMenuBox(ctx, base, fit.X(-layout.width / 2), 0,
          fit.Z(layout.rail_bottom), layout.width * fit.scale,
          (layout.rail_top - layout.rail_bottom) * fit.scale);
      if (target.swipe_area) {
        // The backdrop spans the presented frame, including the gutters outside the safe fit.
        target.swipe_area->left = 0;
        target.swipe_area->right = 1;
      }
      for (size_t i = 0; i < target.indicators.size(); ++i) {
        const auto indicator = layout.Indicator(i);
        target.indicators[i] = ProjectMenuBox(ctx, base, fit.X(indicator.x - 14), 0,
            fit.Z(indicator.z - 7), 28 * fit.scale, 14 * fit.scale);
      }
      std::lock_guard lock(mutex);
      results_target = target;
    }
    std::optional<MenuBounds> bounds;
    const bool hovered = DrawPortraitFooterSurface(ctx, base, dir,
        ui::PortraitFooterSurface(index, drawing_footer->count), index, drawing_footer->count,
        false, true, action_slot, &bounds);
    if (bounds && button && menu_available && !current_input_scope) {
      const auto style = rex::ppc::Call<uint32_t>(ctx, base, sub_824BA9F8, label, uint32_t(0));
      if (style && F32(base, style + 36) > 0) {
        std::lock_guard lock(mutex);
        if (index < results_target.footer.size() && results_target.frame == frame_number)
          results_target.footer[index] = ResultsFooterHit{*bounds, button};
      }
    }
    if (hovered) {
      DrawMenuCaptionColor(ctx, base, label, SceneObject(ctx, base, dir, "portrait_caption_black.color"));
      return true;
    }
  }
  __imp__sub_824BC668(ctx, base);
  return true;
}

void DrawPortraitSongDetail(PPCContext& ctx, uint8_t* base, uint32_t label, float width) {
  if (base[label + 178]) UpdateMarqueeLabel(ctx, base, label, false);
  const float right = F32(base, label + 144) + F32(base, label + 152);
  if (right > width) {
    RetainMarqueeGlyphs(ctx, base, label);
    const auto ink = InlineHelpGlyphBounds(label,
        [base](uint32_t at) { return U32(base, at); },
        [base](uint32_t at) { return F32(base, at); });
    const auto directory = U32(base, ObjectBase(base, label) + 36);
    if (ink && DrawMarqueeLabel(ctx, base, label, MarqueeLabelText(base, label), *ink,
                                width / 2, width, directory, 0, __imp__sub_824BC668)) return;
    RestoreMenuGlyphUpload(ctx, base, label, true);
    // Keep the line inside the slot if a font does not expose editable glyphs.
    const auto transform = label + 72 + U32(base, U32(base, label + 72) + 16);
    const auto world = rex::ppc::Call<uint32_t>(ctx, base, sub_821F13D0, transform);
    std::array<uint8_t, 12> prior;
    std::memcpy(prior.data(), base + world, prior.size());
    rex::ScopeGuard restore([&] { std::memcpy(base + world, prior.data(), prior.size()); });
    const float scale = width / std::max(right, ink ? (*ink)[2] : right);
    for (uint32_t axis = 0; axis < 3; ++axis)
      Float(base, world + axis * 4, F32(base, world + axis * 4) * scale);
    __imp__sub_824BC668(ctx, base);
    return;
  }
  RestoreMenuGlyphUpload(ctx, base, label, true);
  __imp__sub_824BC668(ctx, base);
}

void DrawAlignedMenuLabel(PPCContext& ctx, uint8_t* base, uint32_t label) {
  const auto name = ObjectName(base, ObjectBase(base, label));
  if (name == "song_rail_preview.lbl") {
    DrawSongRailPreview(ctx, base, label);
    return;
  }
  // The stock marquee slides its own labels while the portrait panels draw
  // their localized titles. Only the latter belong in the portrait marquee.
  if (ui::PortraitLibraryBackgroundTitle(name) && PortraitLibraryActive()) return;
  if (!drawing_panel_screen.empty())
    UpdatePortraitPanelTranslation(ctx, base, label + 72 + U32(base, U32(base, label + 72) + 16));
  DrawPresetArrows(ctx, base, label);
  const bool portrait = PortraitLayoutForScreen(DrawScreenName());
  const bool song_detail = name == "portrait_song_title.lbl" || name == "artist.lbl" ||
      name == "album.lbl" || name == "genre_year.lbl";
  if (song_detail && DrawScreenName() == "song_select_screen") {
    // A shared scene can draw during orientation changes before its DTA
    // applies the portrait layout. A zero width identifies the marquee label.
    if (portrait && !U32(base, label + 84)) {
      const auto layout = ui::PortraitSongs(ui::screen::CurrentMenuConfiguration().portrait_aspect);
      const float width = name == "genre_year.lbl" ? layout.GenreYearWidth() : layout.DetailTextWidth();
      DrawPortraitSongDetail(ctx, base, label, width);
      return;
    }
    RestoreMenuGlyphUpload(ctx, base, label, true);
  }
  const bool settings_title = name == "header.lbl" && SettingsMenuPanel();
  if (DrawConfirmationMessage(ctx, base, label, name)) return;
  if (!settings_title) RestoreMenuGlyphUpload(ctx, base, label, false);
  else if (!portrait) RestoreMenuGlyphUpload(ctx, base, label, true);
  if (DrawPortraitResultsLabel(ctx, base, label, name)) return;
  if (DrawPortraitManageControl(ctx, base, label, name)) return;
  if (DrawPortraitStoreDialogControl(ctx, base, label, name)) return;
  if (DrawPortraitReadingText(ctx, base, label, name)) return;
  if (drawing && drawing->store_rows && drawing->row && !drawing->suppress &&
      U32(base, drawing->row + 24) == 1 && drawing->painted_rows.contains(drawing->row)) {
    DrawMenuCaptionColor(ctx, base, label,
        SceneObject(ctx, base, drawing->resource, "portrait_caption_black.color"));
    return;
  }
  const bool messages = portrait && DrawScreenName() == "inbox_screen";
  const bool recommendations = portrait && DrawScreenName() == "recommendation_screen";
  const bool songs = portrait && (DrawScreenName() == "song_select_screen" || PortraitStoreActive() || messages || recommendations);
  const bool powerups = portrait && DrawScreenName() == "powerup_select_screen";
  if (powerups && (name == "selection_title.lbl" || name == "selection_artist.lbl")) {
    const auto directory = U32(base, ObjectBase(base, label) + 36);
    DrawMenuCaptionColor(ctx, base, label, SceneObject(ctx, base, directory, "portrait_powerup_ink.color"));
    return;
  }
  const bool powerup_info_control = powerups && name.starts_with("portrait_powerup_info_") &&
      name.ends_with(".lbl");
  const bool powerup_name = powerups && name == "name.lbl";
  const bool rec_navigation = recommendations &&
      (name == "portrait_rec_previous.lbl" || name == "portrait_rec_next.lbl");
  if (rec_navigation) {
    const auto dir = U32(base, ObjectBase(base, label) + 36);
    const auto stem = name.substr(0, name.size() - 4);
    DrawPortraitFooterSurface(ctx, base, dir, stem, 0, 0, false, false);
    if (current_panel_name == "recommendation_panel" && !current_input_scope && current_focus &&
        U32(base, current_focus + 224) == U32(base, current_focus + 228)) {
      const auto mesh = SceneMesh(ctx, base, dir, (stem + ".mesh").c_str());
      if (const auto bounds = mesh ? ProjectMesh(ctx, base, mesh) : std::nullopt)
        CaptureHintTarget(*bounds, name == "portrait_rec_previous.lbl" ? 0x0004 : 0x0008);
    }
    const auto mesh = SceneMesh(ctx, base, dir, (stem + "_arrow.mesh").c_str());
    if (mesh) if (auto* draw = rex::ppc::ResolveFunction(U32(base, U32(base, mesh) + 24)))
      rex::ppc::Call<void>(ctx, base, *draw, mesh);
    return;
  }
  uint32_t powerup_hover_color = 0;
  if (powerup_name) { powerup_info_screen = current_screen; powerup_info_frame = frame_number; }
  if (powerup_info_control) {
    const auto dir = U32(base, ObjectBase(base, label) + 36);
    const auto stem = name.substr(0, name.size() - 4);
    const auto index = size_t(name[name.size() - 5] - '0');
    if (DrawPortraitFooterSurface(ctx, base, dir, stem, 0, 0, false))
      powerup_hover_color = SceneObject(ctx, base, dir, "portrait_caption_black.color");
    const bool interpolating = touch_draw_list == current_focus &&
        touch_draw_position != std::floor(touch_draw_position);
    if (!interpolating && index < powerup_info_targets.size() && geometry.list == current_focus &&
        geometry.frame == frame_number && U32(base, current_focus + 224) == U32(base, current_focus + 228)) {
      auto rows = geometry.rows;
      std::sort(rows.begin(), rows.end(), [](const auto& a, const auto& b) { return a.center.x < b.center.x; });
      const auto mesh = SceneMesh(ctx, base, dir, (stem + ".mesh").c_str());
      if (const auto bounds = mesh ? ProjectMesh(ctx, base, mesh) : std::nullopt; bounds && index < rows.size())
        powerup_info_targets[index] = {current_screen, current_focus, frame_number, *bounds, rows[index].center};
    }
  }
  if (portrait && (songs || ui::PortraitLibraryTransition(DrawScreenName())) &&
      last_device::Current().using_touch && (name == "shell_arrow_left.lbl" || name == "shell_arrow_rt.lbl")) return;
  const bool song_tool = songs && DrawScreenName() == "song_select_screen" && (name == "sorting.lbl" || name == "portrait_search.lbl");
  const int song_tab = songs ? LibraryHeaderForLabel(name) : -1;
  if (song_tab >= 0 && !SceneObject(ctx, base, U32(base, ObjectBase(base, label) + 36),
                                   "portrait_songs.color")) return;
  if (song_tab >= 0 && song_tab != (recommendations ? 3 : messages ? 2 : PortraitStoreActive() ? 1 : 0)) return;
  if (song_tool) {
    const auto dir = U32(base, ObjectBase(base, label) + 36);
    const std::string stem = name == "sorting.lbl" ? "portrait_sort" : "portrait_search";
    DrawPortraitFooterSurface(ctx, base, dir, stem, 0, 0, false);
    if (!current_input_scope) {
      const auto mesh = SceneMesh(ctx, base, dir, (stem + ".mesh").c_str());
      if (const auto bounds = mesh ? ProjectMesh(ctx, base, mesh) : std::nullopt)
        CaptureHintTarget(*bounds, name == "sorting.lbl" ? 0x20 : 0x10);
    }
  }
  const bool calibration = portrait && DrawScreenName().starts_with("cal_");
  const bool calibration_title = calibration && (name == "audio_title.lbl" || name == "video_title.lbl");
  const bool title = calibration_title || (portrait && name == "header.lbl" &&
      ui::PortraitSplashScreen(DrawScreenName(), current_panel_name, current_panel_scene));
  const bool fit_title = title && (calibration || ControllerPresetScreen(DrawScreenName()));
  const bool manual_offset = calibration && name == "current_offset.lbl";
  constexpr float kLandscapeTitleWidth = 480.f;
  const float title_width = title && settings_title
      ? ui::PortraitSplash(ui::screen::CurrentMenuConfiguration().portrait_aspect).width * .94f
      : kLandscapeTitleWidth;
  const auto title_text = settings_title ? PrepareMarqueeLabel(ctx, base, label, title_width)
                                         : std::string_view{};
  if (settings_title && !title) {
    if (!title_text.empty()) {
      const auto ink = InlineHelpGlyphBounds(label,
          [base](uint32_t at) { return U32(base, at); },
          [base](uint32_t at) { return F32(base, at); });
      if (ink && DrawMarqueeLabel(ctx, base, label, title_text, *ink, ((*ink)[0] + (*ink)[2]) / 2,
                                  title_width, current_panel, 0, __imp__sub_824BC668)) return;
    }
    RestoreMenuGlyphUpload(ctx, base, label, true);
  }
  const bool success = calibration && CalibrationToken(base, label) == "lag_success";
  const bool instruction = calibration &&
      (name == "cal_audio_instructions.lbl" || name == "cal_video_instructions.lbl");
  const bool powerup_description = portrait && DrawScreenName() == "powerup_select_screen" &&
      name == "powerup_desc.lbl";
  std::optional<float> calibration_z;
  if (calibration) {
    for (const auto& [label_name, anchor] : {
        std::pair{"cal_instructions.lbl", ui::kPortraitCalibrationStatusZ},
        {"cal_reps.lbl", ui::kPortraitCalibrationHitCountZ},
        {"cal_setting.lbl", ui::kPortraitCalibrationOffsetZ},
        {"cal_countdown.lbl", ui::kPortraitCalibrationSpeakerZ},
        {"failed.lbl", -112.f}}) {
      if (name == label_name) { calibration_z = anchor; break; }
    }
  }
  const auto* footer = portrait ? drawing_footer : nullptr;
  const auto entry = footer ? std::find_if(footer->entries.begin(), footer->entries.end(),
      [label](const auto& e) { return e.label == label; }) : std::vector<InlineHelpEntry>::const_iterator{};
  const auto owner_name = footer ? ObjectName(base, ObjectBase(base, footer->owner)) : std::string{};
  const bool action = footer && entry != footer->entries.end();
  if (!title && !success && !instruction && !manual_offset && !powerup_description && !powerup_name && !powerup_info_control && !rec_navigation && !calibration_z && !action && !song_tool && song_tab < 0) {
    const auto field = messages && drawing
        ? ObjectName(base, ObjectBase(base, drawing->widget)) : std::string{};
    if (messages && drawing && drawing->row && !drawing->suppress &&
        U32(base, drawing->row + 24) == 1 && (field == "subject_line" || field == "new")) {
      DrawMenuCaptionColor(ctx, base, label,
          SceneObject(ctx, base, drawing->resource, "portrait_caption_black.color"));
      return;
    }
    DrawMenuHintLabel(ctx, base, label); return;
  }
  if (base[label + 178])
    rex::ppc::Call<void>(ctx, base, sub_824BAF98, label, uint32_t(0));
  const float width = F32(base, label + 152), height = F32(base, label + 156);
  if (!(width > 0) || !std::isfinite(height)) {
    if (settings_title) RestoreMenuGlyphUpload(ctx, base, label, true);
    DrawMenuHintLabel(ctx, base, label);
    return;
  }
  const auto ink = InlineHelpGlyphBounds(label,
      [base](uint32_t address) { return U32(base, address); },
      [base](uint32_t address) { return F32(base, address); });
  const float visible_width = ink ? (*ink)[2] - (*ink)[0] : width;
  const float visible_height = ink ? (*ink)[3] - (*ink)[1] : std::abs(height);
  const auto transformable = label + 72 + U32(base, U32(base, label + 72) + 16);
  const auto world = WorldTransformForDraw(transformable,
      [base](uint32_t address) { return base[address]; },
      [&](uint32_t object) { return rex::ppc::Call<uint32_t>(ctx, base, sub_821F13D0, object); });
  std::array<uint8_t, 64> prior;
  std::memcpy(prior.data(), base + world, prior.size());
  rex::ScopeGuard restore([&] { std::memcpy(base + world, prior.data(), prior.size()); });
  float x = F32(base, world + 48), z = F32(base, world + 56);
  const auto portrait_draw_fit = hooks::PortraitDrawFit();
  if (song_tool || song_tab >= 0) {
    const auto aspect = ui::screen::CurrentMenuConfiguration().portrait_aspect;
    const auto layout = ui::PortraitSongs(aspect);
    const auto fit = song_tool ? portrait_draw_fit : ui::PortraitFit{};
    float available = 0;
    float desired_height = 12;
    if (song_tool) {
      const auto slot = ui::PortraitSongTool(aspect, name == "portrait_search.lbl");
      x = fit.X(slot.x);
      z = fit.Z(slot.z);
      available = slot.width - 8;
    } else {
      // The shared background panel draws the marquee outside the content's
      // safe-area transform. Keep its title at that same screen-space anchor.
      x = 0;
      z = layout.tabs_z;
      available = layout.width - 76; desired_height = 17;
    }
    const float scale = std::min(available * fit.scale / std::max(visible_width, 1.f),
                                  desired_height * fit.scale / std::max(visible_height, 1.f));
    for (uint32_t row = 0; row < 3; ++row)
      for (uint32_t column = 0; column < 3; ++column)
        Float(base, world + row * 16 + column * 4, row == column ? scale : 0);
  }
  if (calibration_z) { x = portrait_draw_fit.X(0); z = portrait_draw_fit.Z(*calibration_z); }
  if (title) {
    x = portrait_draw_fit.X(0);
    z = portrait_draw_fit.Z(DrawScreenName() == "powerup_select_screen"
        ? ui::PortraitPowerups(ui::screen::CurrentMenuConfiguration().portrait_aspect).title_z
        : ui::kPortraitTitleCenter);
  }
  if (instruction || fit_title || manual_offset) {
    if (instruction) {
      x = portrait_draw_fit.X(0);
      z = portrait_draw_fit.Z(ui::kPortraitCalibrationInstructionsZ);
    }
    if (manual_offset) x = portrait_draw_fit.X(0);
    const float width_proportion = manual_offset ? .76f : instruction ? .84f : .94f;
    const float scale = CalibrationTextFit(std::abs(F32(base, world)) * visible_width,
        std::abs(F32(base, world + 40)) * visible_height,
        ui::PortraitSplash(ui::screen::CurrentMenuConfiguration().portrait_aspect).width *
            width_proportion * portrait_draw_fit.scale,
        (instruction ? ui::kPortraitCalibrationInstructionsHeight : 30.f) * portrait_draw_fit.scale);
    for (uint32_t row = 0; row < 3; ++row)
      for (uint32_t column = 0; column < 3; ++column)
        Float(base, world + row * 16 + column * 4, F32(base, world + row * 16 + column * 4) * scale);
  }
  if (powerup_description || powerup_name || powerup_info_control) {
    const auto layout = ui::PortraitPowerups(ui::screen::CurrentMenuConfiguration().portrait_aspect);
    if (!powerup_info_control) {
      x = portrait_draw_fit.X(0);
      z = portrait_draw_fit.Z(powerup_name ? layout.name_z : layout.description_z);
    }
    const float scale = CalibrationTextFit(std::abs(F32(base, world)) * visible_width,
        std::abs(F32(base, world + 40)) * visible_height,
        (powerup_info_control ? 56 * layout.choices_scale : layout.width - 20) * portrait_draw_fit.scale,
        (powerup_name ? 30 : powerup_info_control ? 14 : layout.description_height) * portrait_draw_fit.scale);
    for (uint32_t row = 0; row < 3; ++row)
      for (uint32_t column = 0; column < 3; ++column)
        Float(base, world + row * 16 + column * 4, F32(base, world + row * 16 + column * 4) * scale);
  }
  if (success) {
    x = portrait_draw_fit.X(0); z = portrait_draw_fit.Z(0);
    const float available = ui::PortraitSplash(ui::screen::CurrentMenuConfiguration().portrait_aspect).width *
                            .84f * portrait_draw_fit.scale;
    const float measured = std::abs(F32(base, world)) * visible_width;
    const float scale = std::min(last_device::Current().using_touch ? 2.f : 1.65f,
                                 available / std::max(measured, 1.f));
    for (uint32_t row = 0; row < 3; ++row)
      for (uint32_t column = 0; column < 3; ++column)
        Float(base, world + row * 16 + column * 4, F32(base, world + row * 16 + column * 4) * scale);
  }
  if (action) {
    const auto header = ObjectBase(base, footer->owner);
    const auto dir = header ? U32(base, header + 36) : 0;
    // Apply only to scenes with authored button surfaces. Other InlineHelp
    // widgets retain their original placement and text layout.
    if (!dir || !SceneObject(ctx, base, dir, "portrait_caption_black.color")) {
      DrawMenuHintLabel(ctx, base, label); return;
    }
    if (owner_name == "continue.ihp" || owner_name == "back.ihp" || owner_name == "skip.ihp") {
      const auto owner_transform = footer->owner + 4 + U32(base, U32(base, footer->owner + 4) + 16);
      const auto owner_world = rex::ppc::Call<uint32_t>(ctx, base, sub_821F13D0, owner_transform);
      x = F32(base, owner_world + 48); z = F32(base, owner_world + 56);

    } else {
      const auto index = footer->index + size_t(entry - footer->entries.begin());
      const bool song_footer = SceneObject(ctx, base, dir, "portrait_songs.color") != 0;
      const auto slot = PortraitFooterSlot(ctx, base, dir, index, footer->count);
      x = portrait_draw_fit.X(slot.x); z = portrait_draw_fit.Z(slot.z);
      if (song_footer) {
        const float scale = std::min(1.f, slot.width * .92f * portrait_draw_fit.scale /
            std::max(std::abs(F32(base, world)) * visible_width, 1.f));
        for (uint32_t row = 0; row < 3; ++row)
          for (uint32_t column = 0; column < 3; ++column)
            Float(base, world + row * 16 + column * 4, F32(base, world + row * 16 + column * 4) * scale);
      }
    }
  }
  // UILabel's alignment includes font bearings and mixed icon baselines. Center
  // its measured rectangle through the live basis, including multiline text.
  if (song_tool || song_tab >= 0 || rec_navigation || action) {
    x += drawing_panel_translation.x;
    z += drawing_panel_translation.y;
  }
  float cx = F32(base, label + 144) + width / 2;
  float cz = F32(base, label + 148) + height / 2;
  if (ink) {
    cx = ((*ink)[0] + (*ink)[2]) / 2;
    cz = ((*ink)[1] + (*ink)[3]) / 2;
  }
  // The description's wrapped lines share the guest's centered paragraph
  // origin. A glyph bounding box can shift that origin with the line breaks.
  if (instruction || powerup_description) cx = 0;
  Float(base, world + 48, x - F32(base, world) * cx - F32(base, world + 32) * cz);
  Float(base, world + 56, z - F32(base, world + 8) * cx - F32(base, world + 40) * cz);
  if (title && settings_title && ink &&
      DrawMarqueeLabel(ctx, base, label, title_text, *ink, cx, title_width,
                       current_panel, 0, __imp__sub_824BC668)) return;
  if (title && settings_title) RestoreMenuGlyphUpload(ctx, base, label, true);
  if (song_tab >= 0 && menu_available && !current_input_scope)
    if (const auto bounds = ProjectLabel(ctx, base, label))
      header_geometry[song_tab] = {current_screen, current_focus, frame_number, *bounds};
  if (powerup_hover_color) DrawMenuCaptionColor(ctx, base, label, powerup_hover_color);
  else DrawMenuHintLabel(ctx, base, label);
}

void CaptureHeader(PPCContext& ctx, uint8_t* base, uint32_t label) {
  if (PortraitLayoutForScreen(DrawScreenName()) &&
      (DrawScreenName() == "song_select_screen" || DrawScreenName() == "inbox_screen" ||
       DrawScreenName() == "recommendation_screen" || PortraitStoreActive())) return;
  if (!menu_available || current_input_scope || LibraryHeaderForScreen(DrawScreenName()) < 0) return;
  const int index = LibraryHeaderForLabel(ObjectName(base, ObjectBase(base, label)));
  if (index < 0) return;
  if (const auto bounds = ProjectLabel(ctx, base, label))
    header_geometry[index] = {current_screen, current_focus, frame_number, *bounds};
}
void CaptureMenuHint(PPCContext& ctx, uint8_t* base, uint32_t label, uint32_t action,
                     uint32_t owner) {
  if (!menu_available || drawing_results_panel == ResultsPanel::kShared) return;
  const auto header = ObjectBase(base, owner);
  const auto name = ObjectName(base, header);
  if (dialog_scope == MenuDialogScope::kShortcuts && name != "pop_up_help.ihp") return;
  const bool graphics_preparing = dialog_scope == MenuDialogScope::kGraphicsPreparation;
  if ((dialog_scope == MenuDialogScope::kPanel || graphics_preparing) &&
      (!header || U32(base, header + 36) != current_dialog_dir)) return;
  if (graphics_preparing && !(action == 1 && name == "continue.ihp") &&
      !(action == 2 && name == "back.ihp")) return;
  const uint16_t button = MenuHintButton(action);
  if (!button) return;
  if (PortraitManageHintDisabled(base, label)) return;
  const bool mobile = ui::DynamicViewportLayoutActive();
  const bool mobile_connection = mobile && current_panel_name == "server_connect_panel";
  auto bounds = graphics_preparing && !mobile_connection ? std::nullopt : ProjectLabel(ctx, base, label);
  // The portrait settings footer is a full native button. Its mesh supplies
  // the hit area, so tapping beside the Back text also sends Cancel.
  if (bounds && PortraitMenuHintsAvailable(ctx, base, owner)) {
    const auto dir = header ? U32(base, header + 36) : 0;
    std::string name;
    {
      const auto entries = VisibleMenuHintEntries(ctx, base, owner);
      const auto entry = std::find_if(entries.begin(), entries.end(),
          [label](const auto& entry) { return entry.label == label; });
      if (entry == entries.end()) return;
      const auto index = size_t(entry - entries.begin());
      const auto placement = PortraitMenuHintPlacement(ctx, base, owner, *entry, index, entries.size());
      name = std::string(RecommendationFooter(ctx, base, dir)
          ? ui::PortraitRecommendationFooterSurface(placement.index)
          : ui::PortraitFooterSurface(placement.index, placement.count)) + ".mesh";
    }
    const auto mesh = !name.empty() && dir ? SceneMesh(ctx, base, dir, name.c_str()) : 0;
    if (mesh) {
      if (const auto button_bounds = ProjectMesh(ctx, base, mesh)) bounds = button_bounds;
    }
  }
  if (mobile_connection ? settings::InterfacePortraitEnabled() : graphics_preparing || (bounds &&
      (current_panel_name == "server_connect_panel" || current_panel_name == "splash_panel") &&
      settings::AuthoredInterfacePortraitEnabled())) {
    const char* name = action == 1 ? "portrait_continue.mesh" :
                       action == 2 ? "portrait_back.mesh" :
                       action == 3 ? "portrait_skip.mesh" : nullptr;
    const auto dir = header ? U32(base, header + 36) : 0;
    const auto mesh = name && dir ? SceneMesh(ctx, base, dir, name) : 0;
    if (mesh) {
      if (const auto button_bounds = ProjectMesh(ctx, base, mesh)) bounds = button_bounds;
    }
  }
  if (!bounds) {
    static thread_local std::unordered_map<uint32_t, uint32_t> rejected;
    if (rejected.size() > 128) rejected.clear();
    if (rejected[label] != current_screen) {
      rejected[label] = current_screen;
      REXLOG_INFO("native_mouse: legend has no bounds screen={} action={} label={:08X} rect={},{},{},{} camera={:08X}",
                  DrawScreenName(), action, label, F32(base, label + 144),
                  F32(base, label + 148), F32(base, label + 152), F32(base, label + 156),
                  U32(base, 0x8284A108));
    }
    return;
  }
  if (mobile_connection) {
    const auto viewport = ui::CurrentPortraitViewport();
    *bounds = SliderTouchBounds(*bounds, viewport.height);
    if (viewport.width > 0) {
      const float center = (bounds->left + bounds->right) / 2;
      bounds->left = std::min(bounds->left, center - 22 / viewport.width);
      bounds->right = std::max(bounds->right, center + 22 / viewport.width);
    }
  }
  CaptureHintTarget(*bounds, button);
  static thread_local std::unordered_map<uint32_t, uint32_t> traced;
  if (traced.size() > 128) traced.clear();
  if (traced[label] != current_screen) {
    traced[label] = current_screen;
    REXLOG_INFO("native_mouse: legend target screen={} action={} label={:08X} bounds={:.4f},{:.4f},{:.4f},{:.4f}",
                DrawScreenName(), action, label, bounds->left, bounds->top, bounds->right, bounds->bottom);
  }
}
void CaptureDialogPrompt(PPCContext& ctx, uint8_t* base, uint32_t label) {
  const auto context = dialog_target_state.Snapshot();
  if (!context.available) return;
  const auto header = ObjectBase(base, label);
  if (!header || U32(base, header + 36) != context.directory) return;
  const auto object_name = ObjectName(base, header);
  std::string_view name = object_name;
  if (current_panel_name == kDownloadQueuePanel) {
    const bool portrait = PortraitLayoutForScreen(DrawScreenName());
    const auto prefix = ui::input_font::kMobileQueuePortraitPrefix;
    if (name.starts_with(prefix)) name.remove_prefix(prefix.size());
    constexpr std::pair<std::string_view, uint32_t> actions[] = {
        {"download_queue_pause_all", 4}, {"download_queue_cancel_all", 5},
        {"download_queue_history", 3}, {"download_queue_back", 2}};
    for (const auto& [stem, action] : actions) {
      const std::string id(stem);
      if (name != id + ".lbl") continue;
      const std::string mesh_name = id + (portrait && action != 3 ? "_border.mesh" : ".mesh");
      const auto mesh = DownloadQueueDrawable(ctx, base, context.directory, mesh_name, true);
      if (const auto bounds = mesh ? ProjectMesh(ctx, base, mesh) : ProjectLabel(ctx, base, label))
        dialog_target_state.Capture(context, *bounds, MenuHintButton(action));
      break;
    }
    return;
  }
  if (name != "continue.lbl") return;
  const auto bounds = ProjectLabel(ctx, base, label);
  if (!bounds) return;
  const auto it = dialog_prompts.find(label);
  if (it == dialog_prompts.end() || it->second.empty()) {
    // The native error panel has exactly one Confirm action. Touch wording
    // deliberately removes its controller glyph; the action stays the same.
    const auto text = U32(base, label + 80);
    if (context.error_popup && text && base[text])
      dialog_target_state.Capture(context, *bounds, MenuHintButton(1));
    return;
  }
  for (const auto& span : it->second) {
    const float width = bounds->right - bounds->left;
    const MenuBounds part{bounds->left + width * span.left, bounds->top,
                          bounds->left + width * span.right, bounds->bottom};
    dialog_target_state.Capture(context, part, MenuHintButton(span.action));
  }
}
void UpdateCalibrationSideLabel(PPCContext& ctx, uint8_t* base, uint32_t label) {
  // Both labels flank the metronome and use the same private hint font.
  if (!DrawScreenName().starts_with("cal_")) return;
  const auto name = ObjectName(base, ObjectBase(base, label));
  if ((name != "green02.lbl" && name != "green1.lbl") ||
      !ui::screen::CurrentMenuConfiguration().controller_layout_enabled ||
      !assets::InputIconsAvailable()) return;
  namespace font = ui::input_font;
  const auto* registry = assets::ControllerSchemeRegistry();
  const bool tap = PortraitLayoutForScreen(DrawScreenName()) && last_device::Current().using_touch &&
      registry && registry->has_touch && registry->touch.InputFor("touch:tap");
  const auto code = tap ? font::kCalibrationTapGlyphCode : font::GlyphCode(1);
  const uint8_t first = uint8_t(0xC0 | (code >> 6)), second = uint8_t(0x80 | (code & 0x3F));
  const auto current = U32(base, label + 80);
  if (current && base[current] == first && base[current + 1] == second && !base[current + 2]) return;
  GuestCall call(ctx, base);
  const auto chars = call.scratch;
  base[chars] = first;
  base[chars + 1] = second;
  base[chars + 2] = 0;
  call.ctx.r3.u32 = label;
  call.ctx.r4.u32 = chars;
  call.ctx.r5.u32 = 0;
  sub_824BC7D0(call.ctx, base);
}

std::string LoadingGlyph(uint32_t code) {
  std::string glyph("<alt1>");
  if (code >= 0x80) glyph += static_cast<char>(0xC0 | (code >> 6));
  glyph += static_cast<char>(code < 0x80 ? code : 0x80 | (code & 0x3F));
  return glyph + "</alt1>";
}

std::string LoadingTipInput(loading::text::Field field, const icons::View& view, bool hint_slots,
                            const ui::input_icon_rows::Catalog* source_slots) {
  namespace font = ui::input_font;
  using Field = loading::text::Field;
  using GameplayAction = profile::gameplay_remap::Action;
  const auto format = [&](const icons::Icon& icon, uint32_t slot) -> std::string {
    if (icon.art == icons::Art::kUnbound || icon.art == icons::Art::kUnsupported) return {};
    std::optional<uint32_t> code;
    if (hint_slots) {
      code = font::GlyphCode(slot);
    } else if (source_slots) {
      const auto index = source_slots->Find(icon);
      // The hint font aliases the first kHintCount codes. Remaining row
      // glyphs reference stable source tiles that are shared by all families.
      if (index >= font::kHintCount && index < source_slots->icons.size())
        code = font::GlyphCode(font::RowGlyphIndex(static_cast<uint32_t>(index)));
    }
    if (!code) {
      return icon.legend.find_first_of("<>") == std::string::npos ? icon.legend : std::string{};
    }
    return LoadingGlyph(*code);
  };
  const auto interface_action = [&](const char* target, uint32_t slot) {
    return format(icons::Hint(view, {profile::InputRowKind::kGeneralBinding, target}), slot);
  };
  const auto gameplay_action = [&](GameplayAction action, uint32_t slot) {
    return format(icons::First(view, action), slot);
  };
  switch (field) {
    case Field::kInterfaceConfirm: return interface_action("a", 1);
    case Field::kInterfaceCancel: return interface_action("b", 2);
    case Field::kInterfaceStart: return interface_action("start", font::kInterfaceStartHint);
    case Field::kGameplayPowerup:
      return gameplay_action(GameplayAction::kPowerup, font::kGameplayPowerupHint);
    case Field::kGameplayLeft:
      return gameplay_action(GameplayAction::kMoveLaneLeft, font::kGameplayMoveLeftHint);
    case Field::kGameplayRight:
      return gameplay_action(GameplayAction::kMoveLaneRight, font::kGameplayMoveRightHint);
    case Field::kGameplayNoteFirst:
      return gameplay_action(GameplayAction::kFirstNote, font::kGameplayFirstNoteHint);
    case Field::kGameplayNoteSecond:
      return gameplay_action(GameplayAction::kSecondNote, font::kGameplaySecondNoteHint);
    case Field::kTouchOverdrive:
    case Field::kCurrent:
    case Field::kTotal: return {};
  }
  return {};
}

bool UpdateLoadingTip(PPCContext& ctx, uint8_t* base, uint32_t label) {
  using loading::text::Mode;
  struct DrawnTip {
    uint64_t load = 0;
    uint32_t directory = 0, label = 0, token = 0;
    std::string_view locale;
    uint64_t bindings = 0, device = 0;
    Mode mode = Mode::kDefault;
    bool atlas_available = false;
    char overdrive_glyph = 0;
    std::string original;
    std::string text;
  };
  static thread_local DrawnTip last;
  const auto directory = drawing_loading_directory;
  if (!directory) return false;
  const auto object = ObjectBase(base, label);
  if (!object || U32(base, object + 36) != directory ||
      ObjectName(base, object) != "tip.lbl") return false;

  // The dynamic-controller setter keeps the chosen Symbol at +164.
  // The draw callback itself guarantees the object is the native UILabel.
  const uint32_t token = U32(base, label + 164);
  const char* symbol = token ? reinterpret_cast<const char*>(base + token) : "";
  const auto* override = loading::text::OverrideForToken({symbol, strnlen(symbol, 64)});
  if (!override) {
    last = {};
    return false;
  }
  const auto locale = localization::ActiveLocale();
  const auto catalog_default = loading::text::Template(locale, override->catalog, Mode::kDefault);
  const uint32_t text_address = U32(base, label + 80);
  const char* chars = text_address ? reinterpret_cast<const char*>(base + text_address) : "";
  const std::string_view actual(chars, strnlen(chars, 4096));
  const auto load = loading::SongLoadGeneration();
  const bool same_tip = last.load == load && last.directory == directory &&
                        last.label == label && last.token == token;
  const bool previously_rendered = same_tip && actual == last.text;
  const auto device = last_device::Current();
  // A catalog default reaches this label through the validated locale record.
  // A refused payload override leaves the effective native text here.
  if (override->touch_only ? actual.empty() || (!device.using_touch && !previously_rendered) :
      catalog_default.empty() || (actual != catalog_default && !previously_rendered)) {
    last = {};
    return false;
  }

  using Family = last_device::Family;
  const auto mode = device.using_touch ? loading::text::TouchMode(override->token,
      settings::title::touch_lane_swipe.Get() == "inverted",
      touch::MotionAvailable() ? settings::title::touch_motion_deploy.Get() : "none") :
      device.loading_family == Family::kMouse ? Mode::kMouse :
      device.loading_family == Family::kKeyboard ? Mode::kKeyboard : Mode::kController;
  const auto family = device.loading_family == Family::kMouse ? icons::Family::kMouse :
      device.loading_family == Family::kKeyboard ? icons::Family::kKeyboard : icons::Family::kController;
  const auto view = icons::Capture(device.scheme, family, assets::ControllerSchemeRegistry());
  const bool private_font = ui::screen::CurrentMenuConfiguration().controller_layout_enabled;
  const bool atlas_available = !device.using_touch && private_font && assets::InputIconsAvailable();
  char overdrive_glyph = 0;
  if (device.using_touch && override->token == loading::text::kPowerupTipToken && private_font) {
    const auto index = loading::SongLoadOverdriveIcon();
    if (index && assets::LoadingOverdriveIconReady(*index))
      overdrive_glyph = loading::kOverdriveIcons[*index].glyph;
  }
  if (previously_rendered && last.locale == locale && last.mode == mode &&
      last.bindings == view.revision && last.device == device.revision &&
      last.atlas_available == atlas_available && last.overdrive_glyph == overdrive_glyph) return true;

  const bool hint_slots = atlas_available && device.family == device.loading_family;
  std::shared_ptr<const ui::input_icon_rows::Catalog> source_slots;
  if (hint_slots) {
    auto atlas = view;
    atlas.device_revision = device.revision;
    hooks::PublishActionHints(atlas);
  } else if (atlas_available) {
    source_slots = hooks::EnsureInputCatalog(view);
  }
  const auto original = override->touch_only ?
      std::string(previously_rendered ? std::string_view(last.original) : actual) :
      std::string(catalog_default);
  auto desired = loading::text::Resolve(locale, override->catalog, mode, original,
      [&](loading::text::Field field) {
        if (device.using_touch && field == loading::text::Field::kTouchOverdrive) {
          if (overdrive_glyph) return LoadingGlyph(overdrive_glyph);
          return std::string(localization::Text(locale, "recomp.loading.overdrive_icon"));
        }
        return device.using_touch ? std::string{} :
            LoadingTipInput(field, view, hint_slots, source_slots.get());
      });
  if (desired != actual && desired.size() < 4096) {
    GuestCall call(ctx, base, uint32_t(256 + desired.size()));
    std::memcpy(base + call.scratch, desired.c_str(), desired.size() + 1);
    call.ctx.r3.u32 = label;
    call.ctx.r4.u32 = call.scratch;
    call.ctx.r5.u32 = 0;
    __imp__sub_824BC7D0(call.ctx, base);
  }
  last = {load, directory, label, token, locale, view.revision, device.revision,
          mode, atlas_available, overdrive_glyph, original, std::move(desired)};
  return true;
}

void UpdateTouchPrompt(PPCContext& ctx, uint8_t* base, uint32_t label) {
  // UILabel keeps its locale Symbol at +164 and its RndText UTF-8 string
  // at +80 (RndText +8). SetText(clear_token=false) preserves that Symbol.
  const uint32_t token_address = U32(base, label + 164);
  if (!token_address) return;
  const char* token = reinterpret_cast<const char*>(base + token_address);
  const std::string_view name(token, strnlen(token, 64));
  if (name.size() == 64) return;
  const uint32_t text_address = U32(base, label + 80);
  if (!text_address) return;
  const char* text = reinterpret_cast<const char*>(base + text_address);
  const std::string_view actual(text, strnlen(text, 4096));
  if (actual.size() == 4096) return;
  // Any localized button instruction can appear outside the start screens,
  // including powerup descriptions. Preserve each token's physical wording.
  thread_local std::unordered_map<std::string, StartPromptText> prompts;
  auto found = prompts.find(std::string(name));
  if (found == prompts.end()) {
    if (TouchStartPrompt(actual) == actual) return;
    found = prompts.emplace(std::string(name), StartPromptText{}).first;
  }
  auto& prompt = found->second;
  const bool touch = last_device::Current().using_touch;
  std::string_view touch_source;
  if (touch && actual != prompt.touch_text && name == "loading_press_button" &&
      settings::AuthoredInterfacePortraitEnabled()) {
    // Use the title's localized action for touch while retaining the loading token.
    GuestCall lookup(ctx, base);
    constexpr char start_token[] = "splash_press_start";
    const uint32_t symbol_slot = lookup.scratch + 32;
    std::memcpy(base + lookup.scratch, start_token, sizeof(start_token));
    rex::ppc::Call<void>(lookup.ctx, base, sub_8245C878, symbol_slot, lookup.scratch);
    constexpr uint32_t locale = 0x8298D810;
    const auto translated = rex::ppc::Call<uint32_t>(lookup.ctx, base, sub_82462FA0,
        U32(base, symbol_slot), uint32_t(0), locale);
    if (translated) {
      const auto* caption = reinterpret_cast<const char*>(base + translated);
      const auto length = strnlen(caption, 4096);
      if (length < 4096) touch_source = {caption, length};
    }
  }
  const auto desired = prompt.Update(actual, touch, touch_source);
  if (desired == actual || desired.size() >= 4096) return;
  GuestCall call(ctx, base, uint32_t(256 + desired.size()));
  const uint32_t chars = call.ctx.r1.u32 + 128;
  std::memcpy(base + chars, desired.c_str(), desired.size() + 1);
  call.ctx.r3.u32 = label;
  call.ctx.r4.u32 = chars;
  call.ctx.r5.u32 = 0;
  __imp__sub_824BC7D0(call.ctx, base);
}

void PublishPortraitDialogLabel(uint8_t* base, uint32_t label) {
  if (!settings::AuthoredInterfacePortraitEnabled()) return;
  const auto header = ObjectBase(base, label);
  const auto name = ObjectName(base, header);
  if (name != "error.lbl" && name != "continue.lbl") return;
  const auto directory = header ? U32(base, header + 36) : 0;
  if (!directory || ObjectName(base, ObjectBase(base, directory)) != "error_general") return;
  const auto text = U32(base, label + 80);
  if (!text) return;
  const auto* chars = reinterpret_cast<const char*>(base + text);
  const auto length = strnlen(chars, 16385);
  if (length <= 16384) ui::portrait_dialog::PublishLabel(directory, name == "error.lbl", {chars, length});
}
// Defined after DrawList; declared here because the draw is what discovers a new list.
void DrawList(PPCContext& ctx, uint8_t* base) {
  const uint32_t list = ctx.r5.u32 - 176;
  // Record the focused list's identity for the help caption observer (src/hooks/help_observer.cpp)
  // before the mouse-specific early-outs: this is the only place a list is *positively* identified
  // as the focused component by the engine itself, and the observer must not depend on the mouse
  // navigation being enabled.
  if (!ctx.r9.u32 && list != 0 && list == current_focus && menu_available) {
    std::lock_guard lock(mutex);
    focused_list_drawn = list;
    music_list_screen = current_screen;
    music_list_frame = frame_number;
  }
  // The capture runs whatever the mouse preference says: the mouse hit test needs it, and so does
  // the settings overlay's row text (P1), which must work on a pad-only machine too. Only the
  // mouse-specific use of the result (Select, the hover lift, the wheel's rail) reads the
  // preference - the queue is disabled when it is off, so none of those ever runs.
  const auto list_header = ObjectBase(base, list);
  const auto list_name = ObjectName(base, list_header);
  // Orientation reflow still needs the focused list observation above.
  // In portrait the footer draws the actions from that same list.
  if (list_name == "buttons.lst" && DrawScreenName() == "store_info_screen" &&
      PortraitStoreActive() && PortraitLayoutForScreen(DrawScreenName())) return;
  const bool belongs = dialog_scope != MenuDialogScope::kPanel ||
      (list_header && U32(base, list_header + 36) == current_dialog_dir);
  const bool focused = list == current_focus && menu_available && belongs;
  const bool download_rows = current_panel_name == kDownloadQueuePanel && belongs &&
                             list_name == "buttons.lst";
  const bool scale_buttons = menu_available && belongs &&
      ui::screen::UsesRenderScaleWheel(current_panel_name) &&
      list_name == "checkbox.lst";
  const bool touch = last_device::Current().using_touch;
  const bool portrait = PortraitLayoutForScreen(DrawScreenName());
  const bool management_rows = portrait && belongs && IsSongManagementPanel(current_panel_name) &&
                               list_name == "buttons.lst";
  const bool portrait_songs = portrait &&
      (DrawScreenName() == "song_select_screen" || DrawScreenName() == "inbox_screen" ||
       DrawScreenName() == "recommendation_screen" || PortraitStoreActive());
  const bool portrait_powerups = portrait && DrawScreenName() == "powerup_select_screen";
  const bool powerup_category_list = menu_available && !current_input_scope &&
      current_panel_name == "powerup_select_panel" && current_screen_name == "powerup_select_screen" &&
      list_name == "powerup_select.lst";
  const float marquee_width = belongs
      ? MenuRowMarqueeWidth(base, list, list_header, list_name, portrait) : 0;
  if (ctx.r9.u32 || !list ||
      (!focused && !download_rows && !scale_buttons && !touch && !portrait_songs && !portrait_powerups &&
       !powerup_category_list &&
       !marquee_width)) {
    DrawNativeList(ctx, base); return;
  }
  DrawCapture capture;
  capture.resource = ctx.r3.u32;
  const bool portrait_song_list = portrait && DrawScreenName() == "song_select_screen" &&
      (list_name == "songs.lst" || list_name == "song_search.lst");
  const auto list_transform = ctx.r7.u32;
  if (portrait_song_list) {
    capture.song_widgets = ctx.r6.u32;
    capture.song_display_rows = U32(base, ctx.r5.u32 + 4);
    capture.song_ratings = list_name == "songs.lst";
  }
  if (download_rows) {
    capture.download_queue_directory = U32(base, list_header + 36);
    if (const auto window = DownloadQueueDrawable(ctx, base, capture.download_queue_directory,
                                                   "download_queue_viewport.mesh", true))
      capture.result.download_viewport = ProjectMesh(ctx, base, window);
  }
  capture.marquee_width = marquee_width;
  if (portrait_songs && PortraitStoreActive()) {
    capture.store_rows = list_name == "filter.lst" || list_name == "song.lst";
  }
  if (management_rows) capture.store_rows = true;
  capture.touch = touch;
  capture.result.list = list; capture.result.frame = frame_number;
  capture.first = U32(base, ctx.r4.u32 + 56); capture.end = U32(base, ctx.r4.u32 + 60);
  const auto display = U32(base, ctx.r4.u32 + 48);
  for (auto row = capture.first; row < capture.end; row += 44)
    if (U32(base, row + 32) == display) capture.selected = U32(base, row + 36);
  // The mouse's unhover (owner rule, 2026-10-16; MouseHighlight in native_menu.h) is
  // cosmetic and per-draw: while the list still shows the row the pointer left, this
  // frame draws without a highlight. The element records are a per-draw local the caller
  // frees right after DrawWidgets, so nothing here survives the frame, and the captured
  // row geometry above was read from the real selected slot. A selection change the mouse
  // did not make ends the lift instead, so a controller's own highlight is never hidden.
  // Touch uses the same draw-only suppression without inheriting mouse hover;
  // only the row pressed on this page may light, until its release.
  if (touch) mouse_highlight.Reset();
  const bool touch_pressed = touch_highlight.activate ? (HostMouseButtons() & 1) != 0 : touch_hold_down;
  bool suppress = focused ? !touch_highlight.Draw(touch, list, SelectedRow(ctx, base, list), touch_pressed)
                          : !powerup_category_list;
  if (!touch && mouse_highlight.lifted_list == list) {
    if (!mouse_highlight.Lifted(list, SelectedRow(ctx, base, list))) {
      if (rb_blitz::settings::title::mouse_native_trace.Get())
        REXLOG_INFO("native_mouse: highlight back list={:08X}", list);
    } else suppress = true;
  }
  if (suppress) {
    // The element the engine marked highlighted drops to active (+24: 1 -> 0), and the
    // draw-state's highlight display slot reads -1, which makes highlight-only slots
    // (drawstate +48) skip. The shared highlight mesh is skipped in the DrawMesh hook
    // via capture.suppress. Nothing else in the draw uses these fields.
    for (auto row = capture.first; row < capture.end; row += 44)
      if (U32(base, row + 24) == 1)
        rex::memory::store_and_swap<uint32_t>(base + row + 24, 0);
    rex::memory::store_and_swap<uint32_t>(base + ctx.r4.u32 + 48, uint32_t(-1));
    capture.suppress = true;
  }
  auto previous = drawing; drawing = &capture;
  DrawNativeList(ctx, base);
  drawing = previous;
  const auto song_rail = portrait_song_list && !capture.painted_rows.empty()
      ? DrawPortraitSongRail(ctx, base, list, U32(base, list_header + 36), list_transform) : MenuRail{};
  if (!focused && !scale_buttons && !powerup_category_list) return;
  auto& result = capture.result;
  // The native highlight supplies the full button width, even when its text is
  // short. Translate its cell along the row axis; no screen-specific pitches.
  const auto selected = std::find_if(result.rows.begin(), result.rows.end(), [&](const MenuRow& r) { return r.index == capture.selected; });
  if (capture.highlight && selected != result.rows.end() && !portrait_powerups) {
    float min_x = 1e10f, max_x = -1e10f, min_y = 1e10f, max_y = -1e10f;
    for (const auto& row : result.rows) {
      const auto& b = *row.bounds;
      min_x = std::min(min_x, (b.left+b.right)*.5f); max_x = std::max(max_x, (b.left+b.right)*.5f);
      min_y = std::min(min_y, (b.top+b.bottom)*.5f); max_y = std::max(max_y, (b.top+b.bottom)*.5f);
    }
    const bool horizontal = max_x - min_x > max_y - min_y;
    const auto origin = *selected->bounds;
    for (auto& row : result.rows) {
      auto& b = *row.bounds;
      auto cell = *capture.highlight;
      if (horizontal) {
        const auto offset = (b.left + b.right - origin.left - origin.right) * .5f;
        cell.left += offset; cell.right += offset;
      } else {
        const auto offset = (b.top + b.bottom - origin.top - origin.bottom) * .5f;
        cell.top += offset; cell.bottom += offset;
      }
      b.left = std::min(b.left, cell.left); b.right = std::max(b.right, cell.right);
      b.top = std::min(b.top, cell.top); b.bottom = std::max(b.bottom, cell.bottom);
    }
  }
  result.bounds = {1e10f, 1e10f, -1e10f, -1e10f};
  // Entrance animations and window resizing can move rows after their first
  // draw. Publish a complete changed table so diagnostic consumers see the
  // same current bounds as the live hit test.
  const bool trace_geometry = rb_blitz::settings::title::mouse_native_trace.Get() &&
      (geometry.list != list || geometry.rows.size() != result.rows.size() ||
       !std::equal(result.rows.begin(), result.rows.end(), geometry.rows.begin(),
           [](const MenuRow& a, const MenuRow& b) {
             if (a.index != b.index || a.enabled != b.enabled || !a.bounds || !b.bounds)
               return false;
             constexpr float epsilon = .0001f;
             return std::abs(a.bounds->left - b.bounds->left) < epsilon &&
                    std::abs(a.bounds->top - b.bounds->top) < epsilon &&
                    std::abs(a.bounds->right - b.bounds->right) < epsilon &&
                    std::abs(a.bounds->bottom - b.bounds->bottom) < epsilon;
           }));
  for (auto& row : result.rows) {
    const auto& b = *row.bounds;
    row.center = {(b.left + b.right) * .5f, (b.top + b.bottom) * .5f};
    result.bounds.left = std::min(result.bounds.left, b.left); result.bounds.right = std::max(result.bounds.right, b.right);
    result.bounds.top = std::min(result.bounds.top, b.top); result.bounds.bottom = std::max(result.bounds.bottom, b.bottom);
    if (trace_geometry)
      REXLOG_INFO("native_mouse: row={} bounds={},{},{},{} enabled={}", row.index, b.left,b.top,b.right,b.bottom,row.enabled);
  }
  if (result.rows.size() > 1) {
    float min_x = INFINITY, max_x = -INFINITY, min_y = INFINITY, max_y = -INFINITY;
    for (const auto& row : result.rows) {
      min_x = std::min(min_x, row.center.x); max_x = std::max(max_x, row.center.x);
      min_y = std::min(min_y, row.center.y); max_y = std::max(max_y, row.center.y);
    }
    result.horizontal = max_x - min_x > max_y - min_y;
  }
  // A single visible card still belongs to a horizontal carousel; wheel
  // remapping cannot infer its axis from two row centers in this layout.
  if (portrait && DrawScreenName() == "recommendation_screen" &&
      ObjectName(base, list_header) == "recommendations.lst") result.horizontal = true;
  if (powerup_category_list) {
    const bool inner_open = !focused &&
        PowerupChoiceCategory(ObjectName(base, ObjectBase(base, current_focus))) >= 0;
    if (inner_open || (focused && portrait_powerups)) {
      std::lock_guard lock(mutex);
      powerup_categories.frame = frame_number;
      powerup_categories.inner_open = inner_open;
      powerup_categories.portrait = portrait_powerups;
      powerup_categories.bounds = result.bounds;
      if (focused)
        powerup_categories.rows.assign(result.rows.begin(), result.rows.end());
      else
        powerup_categories.rows = std::move(result.rows);
    }
  }
  if (scale_buttons) {
    slider_buttons_geometry = result;
    slider_buttons_geometry.selected = capture.selected;
    slider_buttons_screen = current_screen;
  }
  if (!focused) return;
  geometry = std::move(result);
  geometry.selected = capture.selected;
  if (capture.selected >= 0) last_selected_row = capture.selected;
  const bool download_queue = current_panel_name == kDownloadQueuePanel && list_name == "buttons.lst";
  PublishRail(portrait && DrawScreenName() == "song_select_screen"
      ? song_rail : MeasureRail(ctx, base, list, geometry));
  // Library, RhythmVerse and power-up choices scroll the viewport of the focused list.
  const bool powerup_choices = geometry.horizontal && dialog_scope == MenuDialogScope::kNone &&
      DrawScreenName() == "powerup_select_screen" && PowerupChoiceCategory(list_name) >= 0;
  const bool touch_list = MenuTouchScrollEligible(DrawScreenName(), dialog_scope, geometry.horizontal) ||
      download_queue || management_rows;
  TouchTarget target;
  if ((touch_list || powerup_choices) && EnsureRailMap(ctx, base, list) &&
      (download_queue || rail_map.max_first > 0)) {
    float pitch = 0;
    if (powerup_choices) {
      const auto [left, right] = std::minmax_element(geometry.rows.begin(), geometry.rows.end(),
          [](const MenuRow& a, const MenuRow& b) { return a.center.x < b.center.x; });
      if (right->index > left->index)
        pitch = (right->center.x - left->center.x) / (right->index - left->index);
    } else {
      pitch = RailPitch(geometry.rows);
    }
    if (!(pitch > 0) && PortraitLayoutForScreen(DrawScreenName()) && DrawScreenName() == "inbox_screen") {
      const auto layout = ui::PortraitMessages(ui::screen::CurrentMenuConfiguration().portrait_aspect);
      pitch = (geometry.bounds.bottom - geometry.bounds.top) * layout.row_step / layout.row_height;
    }
    if (!(pitch > 0) && geometry.download_viewport) {
      const auto& bounds = *geometry.download_viewport;
      pitch = (bounds.bottom - bounds.top) / float(U32(base, list + 180));
    }
    if (pitch > 0) {
      auto bounds = geometry.download_viewport.value_or(geometry.bounds);
      const bool song_viewport = portrait && ((DrawScreenName() == "song_select_screen" &&
          (list_name == "songs.lst" || list_name == "song_search.lst")) ||
          (DrawScreenName() == "store_browser_screen" && list_name == "song.lst"));
      const auto dir = list_header ? U32(base, list_header + 36) : 0;
      if (song_viewport && dir) {
        const auto mesh = SceneMesh(ctx, base, dir, "portrait_song_viewport.mesh");
        if (const auto viewport = mesh ? ProjectMesh(ctx, base, mesh) : std::nullopt) bounds = *viewport;
      }
      if (song_rail.valid) bounds.right = std::min(bounds.right, song_rail.left);
      target = {list, frame_number, bounds, pitch,
                int(U32(base, list + 224)), rail_map.max_first,
                powerup_choices ? TouchScrollAxis::kHorizontal : TouchScrollAxis::kVertical, {}};
    }
  }
  const bool song_hold = DrawScreenName() == "song_select_screen" &&
      current_panel_name == "song_select_panel" &&
      (list_name == "songs.lst" || list_name == "song_search.lst");
  const bool settings_hold = (list_name == "options.lst" || list_name == "checkbox.lst") &&
      ((current_panel_name.starts_with("settings_") && !ui::ConfirmationPromptScene(current_panel_scene)) ||
       current_panel_name == "av_options_panel" || current_panel_name == "pause_panel" ||
       current_panel_name == "tutorials_panel");
  if (dialog_scope == MenuDialogScope::kNone && (song_hold || settings_hold) && !geometry.rows.empty()) {
    // Short libraries and fixed settings lists can select on hold without a scroll range.
    if (!target.list) {
      target.list = list;
      target.frame = frame_number;
      target.bounds = geometry.bounds;
    }
    target.hold_rows = geometry.rows;
  }
  {
    std::lock_guard lock(mutex);
    // Keep the pitch fixed for a held finger: edge fades can temporarily omit
    // a row from hit geometry while the native draw state is interpolating.
    if (touch_captured && target.list == touch_target.list) target.pitch = touch_target.pitch;
    if (target.list != touch_target.list) ResetListTouch();
    touch_target = std::move(target);
    touch_scroll.Limit(touch_target.maximum);
  }
}
static ResultsPanel PortraitResultsPanel(PPCContext& ctx, uint8_t* base, uint32_t dir,
                                         const PortraitPanelState& panel) {
  if (!dir || !ui::PortraitResultsBreakdownVisible(panel.screen)) return ResultsPanel::kNone;
  const auto object = ObjectBase(base, dir);
  const auto name = ObjectName(base, object);
  if (name == "SharedResults") return ResultsPanel::kShared;
  if (ui::PortraitResultsBreakdown(panel.screen)) {
    if (panel.directory && object == ObjectBase(base, panel.directory)) return ResultsPanel::kBreakdown;
  } else if (name == "PanelDir" && SceneObject(ctx, base, dir, "breakdown.ep")) {
    // Native transition screens draw both panels before the breakdown owns focus.
    return ResultsPanel::kBreakdown;
  }
  return ResultsPanel::kNone;
}

std::optional<ui::PortraitFit> PortraitPanelDrawFit(PPCContext& ctx, uint8_t* base, uint32_t drawable) {
  const auto panel = portrait_panel_state.Snapshot();
  if (!panel.active || !PortraitLayoutForScreen(panel.screen)) return {};
  const auto object = ObjectBase(base, drawable);
  const auto name = ObjectName(base, object);
  if (ui::screen::CurrentMenuConfiguration().DynamicWindowLayout() &&
      (name == "splash" || name == "server_connect" || name == "loading" ||
       panel.screen == "autosave_warning_screen")) return {};
  const float aspect = ui::screen::CurrentMenuConfiguration().portrait_aspect;
  const auto viewport = ui::CurrentPortraitViewport();
  const float canvas_aspect = ui::PortraitSplash(aspect).width / 480;
  if (name == "error_general" && ui::PortraitStoreScreen(panel.screen) &&
      ui::screen::CurrentMenuConfiguration().DynamicWindowLayout()) {
    const auto directory = PanelDirectoryFromDrawable(drawable,
        [base](uint32_t address) { return U32(base, address); });
    if (directory && SceneObject(ctx, base, directory, "portrait_queue_frame_panel.mesh")) {
      const auto queue = ui::download_queue::Geometry(true, aspect);
      constexpr float rim = 3;
      return ui::FitPortraitViewport(canvas_aspect, viewport, ui::PortraitContentBounds{
          queue.FrameWidth() / 2 + rim, queue.FrameHeight() / 2 + rim, -queue.FrameHeight() / 2 - rim});
    }
  }
  if (ui::PortraitResultsBreakdownVisible(panel.screen)) {
    const auto dir = PanelDirectoryFromDrawable(drawable,
        [base](uint32_t address) { return U32(base, address); });
    if (PortraitResultsPanel(ctx, base, dir, panel) == ResultsPanel::kNone) return {};
    const auto layout = ui::PortraitResults(aspect);
    return ui::FitPortraitViewport(canvas_aspect, viewport,
        ui::PortraitContentBounds{layout.width / 2, layout.top, layout.bottom});
  }
  const bool store_panel = ui::screen::CurrentMenuConfiguration().rhythmverse_row &&
      ui::PortraitStoreScreen(panel.screen) &&
      (name == "StoreMainPanel" || name == "StoreMenuPanel" || name == "songselect" || name == "storedetails" || name == "error_general");
  const bool transition_panel = (ui::PortraitLibraryTransition(panel.screen) ||
                                 panel.screen == "messages_update_screen") &&
      !ui::PortraitLibraryPanelScreen(name).empty();
  if (IsSongManagementPanel(current_panel_name)) {
    const auto dir = PanelDirectoryFromDrawable(drawable,
        [base](uint32_t address) { return U32(base, address); });
    if (dir && (dir == panel.directory || SceneObject(ctx, base, dir, "portrait_manage_cover.mesh")))
      return ui::FitPortraitViewport(canvas_aspect, viewport, ui::PortraitContentBounds{
          ui::PortraitLibraryWidth(aspect) / 2 + 2, ui::PortraitStoreOfferLayout::top + 2,
          ui::kPortraitLibraryFooterZ - ui::PortraitSongManageLayout::footer_height / 2 - 2});
  }
  if (!store_panel && !transition_panel &&
      (!panel.directory || object != ObjectBase(base, panel.directory))) return {};
  const bool library_panel = transition_panel || store_panel || ui::PortraitLibraryScreen(panel.screen);
  constexpr float border = 2;  // Includes the row and footer mesh rims.
  const float top = panel.screen == "store_info_screen" ? ui::PortraitStoreOfferLayout::top :
                                                          ui::kPortraitLibraryContentTop;
  const bool fit_content = library_panel && name != "error_general";
  const auto fit = fit_content ? ui::FitPortraitViewport(canvas_aspect, viewport, ui::PortraitContentBounds{
      ui::PortraitLibraryWidth(aspect) / 2 + border, top + border,
      ui::kPortraitLibraryFooterZ - ui::kPortraitLibraryButtonHeight / 2 - border}) :
      ui::FitPortraitViewport(canvas_aspect, viewport);
  // RhythmVerse can draw a library panel and a separate native panel in one frame.
  static thread_local std::array<ui::PortraitFit, 2> logged_fits;
  auto& logged = logged_fits[fit_content];
  if (logged.scale != fit.scale || logged.x != fit.x || logged.z != fit.z) {
    REXLOG_INFO("portrait: panel canvas aspect {}, fit scale {} offset {},{}", canvas_aspect, fit.scale, fit.x, fit.z);
    logged = fit;
  }
  return fit;
}

static void DrawPortraitResultsPanel(PPCContext& ctx, uint8_t* base, uint32_t dir,
                                     void (*draw)(PPCContext&, uint8_t*)) {
  const auto layout = ui::PortraitResults(ui::screen::CurrentMenuConfiguration().portrait_aspect);
  const auto fit = hooks::PortraitDrawFit();
  drawing_panel_translation = {};
  // Use the native local transforms for this draw only. The same header and
  // frame are reused by the other results pages, and Flow owns their animation.
  constexpr uint32_t kLocalMatrix = 8;
  constexpr uint32_t kMatrixScaleZ = 40;
  struct SavedTransform { uint32_t object; std::array<uint8_t, 64> local; };
  std::array<SavedTransform, 5> saved;
  size_t changed = 0;
  std::array<std::pair<uint32_t, uint8_t>, 4> visibility;
  size_t visibility_changed = 0;
  rex::ScopeGuard restore([&] {
    for (size_t i = 0; i < visibility_changed; ++i)
      base[visibility[i].first] = visibility[i].second;
    while (changed) {
      const auto& entry = saved[--changed];
      std::memcpy(base + entry.object + kLocalMatrix, entry.local.data(), entry.local.size());
      rex::ppc::Call<void>(ctx, base, sub_821F0300, entry.object);
    }
  });
  const auto place = [&](uint32_t transform, float x, float z, float sx, float sz) {
    if (!transform) return;
    auto& entry = saved[changed++];
    entry.object = transform;
    auto* local = base + transform + kLocalMatrix;
    std::memcpy(entry.local.data(), local, entry.local.size());
    for (uint32_t row = 0; row < 3; ++row) {
      const auto address = transform + kLocalMatrix + row * 16;
      Float(base, address, F32(base, address) * sx);
      Float(base, address + 8, F32(base, address + 8) * sz);
    }
    Float(base, transform + 56, x);
    Float(base, transform + 64, z);
    rex::ppc::Call<void>(ctx, base, sub_821F0300, transform);
  };
  const auto group = [&](const char* name) {
    const auto object = SceneObject(ctx, base, dir, name);
    // ObjectDir returns Hmx::Object. RndGroup's transformable view is at -0x108.
    if (!object || U32(base, object) != 0x82024C4C) return uint32_t(0);
    return object - 0x108;
  };
  const auto showing = [&](uint32_t transform, bool visible) {
    if (!transform) return;
    // RndGroup's RndDrawable view is 64 bytes before its transform; Draw
    // reads the showing byte 8 bytes into that view (82226F78).
    const auto address = transform - 64 + 8;
    visibility[visibility_changed++] = {address, base[address]};
    base[address] = visible;
  };
  const auto mesh_transform = [&](const char* name) {
    const auto mesh = SceneMesh(ctx, base, dir, name);
    return mesh ? mesh + 64 : 0;
  };
  if (drawing_results_panel == ResultsPanel::kShared) {
    const auto cropped_dots = group("portrait_dots.grp");
    if (cropped_dots) {
      showing(group("dots.grp"), false);
      showing(cropped_dots, true);
    }
    const auto song = group("SongText.grp");
    const auto stars = group("Stars.grp");
    if (song && stars) {
      const auto parent = rex::ppc::Call<uint32_t>(ctx, base, sub_821F13D0, song);
      const float parent_scale = F32(base, parent + kMatrixScaleZ);
      if (std::abs(parent_scale) > .001f) {
        // The star proxies sit about 76.5 units above Stars.grp in local space.
        const float scale = layout.StarsScale();
        const float pivot = 76.4968f * F32(base, stars + kLocalMatrix + kMatrixScaleZ) * scale;
        const float z = (fit.Z(layout.stars_z) - F32(base, parent + 56)) / parent_scale - pivot;
        place(stars, 0, z, scale, scale);
      }
    }
    // Keep the native frame's gradient and extend its edges behind the lamps.
    if (const auto frame = mesh_transform("neon_panel.mesh")) {
      const float sx = std::abs(F32(base, frame + kLocalMatrix));
      const float sz = std::abs(F32(base, frame + kLocalMatrix + kMatrixScaleZ));
      if (sx > 0 && sz > 0) {
        constexpr float lamp_half_height = 13;
        const float top = layout.rail_top + lamp_half_height;
        const float bottom = layout.rail_bottom - lamp_half_height;
        // Keep the backdrop edge to edge even when the content uses a safe-area fit.
        place(frame, -fit.x / fit.scale, (top + bottom) / 2,
              layout.BackdropWidth(ui::CurrentPortraitViewport()) / (545 * sx * fit.scale),
              (top - bottom) / (203 * sz));
      }
    }
    const auto show_indicator = [&](const char* group_name, const char* mesh_name, float active) {
      showing(group(group_name), true);
      const auto mesh = SceneMesh(ctx, base, dir, mesh_name);
      const auto material = mesh ? U32(base, mesh + 292) : 0;
      if (!material) return;
      constexpr std::array inactive{.48f, .48f, .48f, 1.f};
      for (size_t i = 0; i < inactive.size(); ++i)
        Float(base, material + 44 + uint32_t(i) * 4, std::lerp(inactive[i], ui::kMenuButtonHover[i], active));
      rex::memory::store_and_swap<uint32_t>(base + material + 520, U32(base, material + 520) | 1);
    };
    show_indicator("portrait_score_page_surface.grp", "portrait_score_page.mesh", 1 - results_page_position);
    show_indicator("portrait_accuracy_page_surface.grp", "portrait_accuracy_page.mesh", results_page_position);
    draw(ctx, base);
    return;
  }

  const auto all = group("all.grp");
  const auto accuracy = results_page_position > 0 ? group("portrait_accuracy.grp") : 0;
  const float page = accuracy ? results_page_position : 0;
  if (accuracy) {
    showing(accuracy, true);
    if (page == 1.f) showing(all, false);
    else {
      // Move the two guest groups side by side across one screen width.
      const auto viewport = ui::CurrentPortraitViewport();
      const float width = viewport.height > 0 ? 480 * viewport.width / viewport.height : layout.canvas_width;
      const float travel = width / fit.scale;
      const auto slide = [&](uint32_t transform, float offset) {
        if (transform) place(transform, F32(base, transform + 56) + offset,
                             F32(base, transform + 64), 1, 1);
      };
      slide(all, -page * travel);
      slide(accuracy, (1 - page) * travel);
    }
  }
  if (all && page < 1.f) {
    // Parent.trans carries the native entrance/exit motion. Its settled
    // translation is +50 Z in transition.anim.
    const float settled_z = F32(base, all + 64) + 50;
    const auto world = rex::ppc::Call<uint32_t>(ctx, base, sub_821F13D0, all);
    drawing_panel_translation = {F32(base, world + 48) - fit.X(0),
                                 F32(base, world + 56) - fit.Z(settled_z)};
    constexpr std::array names{"pup1.grp", "pup2.grp", "pup3.grp"};
    for (size_t i = 0; i < names.size(); ++i)
      place(group(names[i]), layout.PowerupX(i), layout.powerup_icon_z - settled_z,
            layout.PowerupScale(), layout.PowerupScale());
  }
  draw(ctx, base);
}

void DrawPortraitPanel(PPCContext& ctx, uint8_t* base, uint32_t drawable,
                       void (*draw)(PPCContext&, uint8_t*)) {
  const auto previous = drawing_panel_screen;
  const auto previous_translation = drawing_panel_translation;
  const auto previous_results = drawing_results_panel;
  const auto panel = portrait_panel_state.Snapshot();
  rex::ScopeGuard restore([&] {
    drawing_panel_screen = previous;
    drawing_panel_translation = previous_translation;
    drawing_results_panel = previous_results;
  });
  if (ui::PortraitResultsBreakdownVisible(panel.screen)) {
    const auto dir = PanelDirectoryFromDrawable(drawable,
        [base](uint32_t address) { return U32(base, address); });
    drawing_results_panel = PortraitResultsPanel(ctx, base, dir, panel);
    if (drawing_results_panel != ResultsPanel::kNone) {
      DrawPortraitResultsPanel(ctx, base, dir, draw);
      return;
    }
  }
  if ((settings::AuthoredInterfacePortraitEnabled() ||
       ui::screen::CurrentMenuConfiguration().DynamicWindowLayout()) &&
      (ui::PortraitLibraryTransition(panel.screen) || panel.screen == "messages_update_screen")) {
    const auto dir = PanelDirectoryFromDrawable(drawable,
        [base](uint32_t address) { return U32(base, address); });
    if (!dir) { draw(ctx, base); return; }
    const auto name = ObjectName(base, ObjectBase(base, dir));
    drawing_panel_screen = ui::PortraitLibraryPanelScreen(name,
        name == "songselect" && !SceneObject(ctx, base, dir, "portrait_tab_songs.lbl"));
    drawing_panel_translation = {};
  }
  draw(ctx, base);
}

bool DrawMobileDialogPanel(PPCContext& ctx, uint8_t* base, uint32_t directory,
                           void (*draw)(PPCContext&, uint8_t*)) {
  const auto name = ObjectName(base, ObjectBase(base, directory));
  const bool pause = name == "pause" || name == "pause_mobile";
  const bool confirmation = ui::ConfirmationPromptScene(name);
  const bool retail_error = name == "error_general" && !settings::AuthoredInterfacePortraitEnabled();
  if (!pause && !confirmation && !retail_error) return false;
  if (retail_error) {
    const auto modal = dialog_target_state.Snapshot();
    if (!modal.error_popup || modal.directory != directory) return false;
  }

  const auto group = SceneObject(ctx, base, directory, retail_error ? "all.grp" : "Group.grp");
  if (!group || U32(base, group) != 0x82024C4C) return false;
  const auto viewport = ui::CurrentPortraitViewport();
  if (viewport.width <= 0 || viewport.height <= 0) return false;

  // The verified group parents include the native frame and its controls.
  // These extents come from the frame meshes in pause.milo, confirmation_message.milo
  // and error_general.milo. The confirmation shade is outside that group.
  ui::PortraitContentBounds bounds{200, 200, -200};
  if (pause) bounds = {247, 247, -247};
  if (retail_error) bounds = {256, 128, -128};
  const bool mobile_pause = !retail_error &&
      SceneObject(ctx, base, directory, "portrait_mobile_pause.grp");
  const bool portrait = mobile_pause || confirmation ? settings::InterfacePortraitEnabled()
                                                     : settings::AuthoredInterfacePortraitEnabled();
  const bool wide_shade = viewport.width > viewport.height * (1000.f / 480);
  if (confirmation && !portrait && !wide_shade) return false;
  if (portrait) {
    const auto aspect = ui::screen::CurrentMenuConfiguration().portrait_aspect;
    if (pause) {
      const auto layout = ui::PortraitPause(aspect);
      const float glow = mobile_pause ? 0 : 4;
      bounds = {layout.width / 2 + glow, layout.height / 2 + glow, -layout.height / 2 - glow};
    } else if (confirmation) {
      // The portrait record already wraps its message and sizes its action
      // list. Fit those bounds so rotating does not shrink a second time.
      const auto layout = ui::PortraitConfirmationLayout(aspect);
      bounds = {layout.width / 2, 126, -114};
    }
  }
  const auto fit = confirmation && !portrait ? ui::PortraitFit{} :
      ui::FitPortraitViewport(viewport.width / viewport.height, viewport, bounds);
  static thread_local std::array<uint64_t, 3> logged_versions{};
  auto& logged_version = logged_versions[retail_error ? 2 : unsigned(confirmation)];
  if (std::exchange(logged_version, viewport.geometry_version) != viewport.geometry_version)
    REXLOG_INFO("mobile_geometry: {} version={} fit={} offset={},{}", name, viewport.geometry_version,
                fit.scale, fit.x, fit.z);

  // RndGroup's transformable is 0x108 bytes before its Hmx::Object view.
  const uint32_t transform = group - 0x108;
  constexpr uint32_t local_offset = 8;
  std::array<uint8_t, 64> prior_group{};
  std::memcpy(prior_group.data(), base + transform + local_offset, prior_group.size());
  std::array<float, 16> matrix{};
  for (uint32_t i = 0; i < matrix.size(); ++i)
    matrix[i] = F32(base, transform + local_offset + i * 4);
  matrix = ui::FitPortraitTransform(matrix, fit);
  for (uint32_t i = 0; i < matrix.size(); ++i)
    Float(base, transform + local_offset + i * 4, matrix[i]);
  rex::ppc::Call<void>(ctx, base, sub_821F0300, transform);

  // The native shade quad spans 1,000 × 500 units. Extra-wide geometry can
  // expose its sides. Widen that quad alone and retain its native draw order.
  const uint32_t shade = confirmation ? SceneMesh(ctx, base, directory, "Shade.mesh") : 0;
  const uint32_t shade_material = shade && portrait ? U32(base, shade + 292) : 0;
  const float shade_alpha = shade_material ? F32(base, shade_material + 56) : 0;
  if (shade_material) SetListMaterialAlpha(base, shade_material, ui::kPromptShadeOpacity);
  const bool widen = shade && wide_shade;
  const uint32_t shade_transform = shade + 64;
  float shade_x = 0;
  if (widen) {
    shade_x = F32(base, shade_transform + local_offset);
    Float(base, shade_transform + local_offset, shade_x * (viewport.width / viewport.height) * (480.f / 1000));
    rex::ppc::Call<void>(ctx, base, sub_821F0300, shade_transform);
  }
  rex::ScopeGuard restore([&] {
    if (shade_material) SetListMaterialAlpha(base, shade_material, shade_alpha);
    if (widen) {
      Float(base, shade_transform + local_offset, shade_x);
      rex::ppc::Call<void>(ctx, base, sub_821F0300, shade_transform);
    }
    std::memcpy(base + transform + local_offset, prior_group.data(), prior_group.size());
    rex::ppc::Call<void>(ctx, base, sub_821F0300, transform);
  });
  draw(ctx, base);
  return true;
}

void DrawDownloadQueuePanel(PPCContext& ctx, uint8_t* base, void (*draw)(PPCContext&, uint8_t*)) {
  if (current_panel_name != kDownloadQueuePanel) { draw(ctx, base); return; }
  const auto dir = PanelDirectoryFromDrawable(ctx.r3.u32,
      [base](uint32_t address) { return U32(base, address); });
  if (!dir || dir != current_dialog_dir ||
      !current_focus || !EnsureRailMap(ctx, base, current_focus) || rail_map.max_first <= 0) {
    draw(ctx, base);
    return;
  }
  const auto thumb = DownloadQueueDrawable(ctx, base, dir, "scroller.mesh", true);
  if (!thumb) { draw(ctx, base); return; }

  // The authored track and thumb share a top-edge origin. Resize the thumb in
  // local Z, then shift that top edge along the remaining track length.
  const uint32_t transform = thumb + 64;
  constexpr uint32_t kLocalMatrix = 8, kLocalZ = 64;
  std::array<uint8_t, 64> saved;
  std::memcpy(saved.data(), base + transform + kLocalMatrix, saved.size());
  const int display = int(U32(base, current_focus + 180));
  const float fraction = float(std::clamp(int(U32(base, current_focus + 224)),
      0, rail_map.max_first)) / float(rail_map.max_first);
  const float scale = std::max(.15f, float(display) / float(display + rail_map.max_first));
  const auto menu = ui::screen::CurrentMenuConfiguration();
  const float height = ui::download_queue::Geometry(PortraitLayoutForScreen(DrawScreenName()),
                                                    menu.portrait_aspect).RailHeight();
  for (uint32_t row = 0; row < 3; ++row) {
    const auto address = transform + kLocalMatrix + row * 16 + 8;
    Float(base, address, F32(base, address) * scale);
  }
  Float(base, transform + kLocalZ, F32(base, transform + kLocalZ) - height * (1 - scale) * fraction);
  rex::ppc::Call<void>(ctx, base, sub_821F0300, transform);
  rex::ScopeGuard restore([&] {
    std::memcpy(base + transform + kLocalMatrix, saved.data(), saved.size());
    rex::ppc::Call<void>(ctx, base, sub_821F0300, transform);
  });
  draw(ctx, base);
}

MenuPoint PortraitPanelTranslation() { return drawing_panel_translation; }

LoadingPanelDrawScope::LoadingPanelDrawScope(uint8_t* base, uint32_t directory)
    : previous_(drawing_loading_directory) {
  // Scope the label update to the drawn loading.milo PanelDir. Song loading
  // can draw while the ordinary menu poll has no active input destination.
  drawing_loading_directory = 0;
  if (!directory) return;
  const bool owns_active_panel = current_screen_name == "loading_screen" &&
      current_panel_name == "loading_panel" &&
      directory == PanelDirectoryFromPanel(current_panel,
          [base](uint32_t address) { return U32(base, address); });
  if (owns_active_panel || ObjectName(base, ObjectBase(base, directory)) == "loading")
    drawing_loading_directory = directory;
}

LoadingPanelDrawScope::~LoadingPanelDrawScope() {
  drawing_loading_directory = previous_;
}

} // namespace rb_blitz::input

REX_HOOK_RAW(sub_824B2958) {
  rex::diagnostics::compile_trace::Scope trace_poll(
      rex::diagnostics::compile_trace::Event::kGuestWork, "guest.ui_poll", 0x824B2958);
  const auto manager = ctx.r3.u32;
  rb_blitz::input::PollMouse(ctx, base, manager);
  __imp__sub_824B2958(ctx, base);
  rb_blitz::content_progress::Tick(ctx, base);
  rb_blitz::loading::ObserveLoadFrame(base, manager);
  rb_blitz::input::Context(ctx, base, manager);
  if (auto* boot = rb_blitz::settings::boot::SettingsBoot::Current()) boot->ObserveAntiAliasingReceipt();
  if (rb_blitz::input::GameScreenActive()) rb_blitz::note_precision::AcknowledgeFromGameplayPoll();
  // The help captions' observer (owner request, 2026-10-13): the frame's input has been
  // dispatched by now, so a selection that moved this frame is already visible and the observer
  // can publish its row's description - or retire a caption when the surface was left.
  rb_blitz::hooks::HelpObserverTick(ctx, base,
                                    {rb_blitz::input::CurrentScreen(),
                                     rb_blitz::input::CurrentFocus(),
                                     rb_blitz::input::FocusedListDrawn(),
                                     rb_blitz::input::MenuAvailable()});
  trace_poll.Success();
}
REX_HOOK_RAW(sub_824DC1E8) {
  const auto slider = ctx.r3.u32 - 204;
  rb_blitz::hooks::PrepareHudSlider(ctx, base, slider);
  __imp__sub_824DC1E8(ctx, base);
  rb_blitz::input::CaptureSlider(ctx, base, slider);
}
REX_HOOK_RAW(sub_824E5020) {
  rb_blitz::input::DrawList(ctx, base);
}
REX_HOOK_RAW(sub_824E6DC8) {
  using namespace rb_blitz::input;
  const auto state = ctx.r5.u32;
  const float fraction = touch_draw_position - std::floor(touch_draw_position);
  if (!touch_draw_list || state != touch_draw_list + 176 || fraction <= 0) {
    __imp__sub_824E6DC8(ctx, base);
    return;
  }
  // UIListState +48/+52/+60 are firstShowing, targetShowing and progress.
  // Let the native builder supply its extra edge row, provider spacing and
  // fades at this fractional position. Restore navigation state before poll.
  const auto draw_state = ctx.r4.u32;
  const int selected = SelectedRow(ctx, base, touch_draw_list);
  const int anchor = selected >= 0 ? selected : last_selected_row;
  const auto target = U32(base, state + 52), progress = U32(base, state + 60);
  rex::ScopeGuard restore([&] {
    rex::memory::store_and_swap<uint32_t>(base + state + 52, target);
    rex::memory::store_and_swap<uint32_t>(base + state + 60, progress);
  });
  rex::memory::store_and_swap<uint32_t>(base + state + 52, U32(base, state + 48) + 1);
  Float(base, state + 60, fraction);
  __imp__sub_824E6DC8(ctx, base);
  // Retail interpolation advances the selected display slot at its midpoint.
  // A finger moves only the view: retain the logical selection and its draw
  // slot instead, including while it sits outside the visible band.
  rex::memory::store_and_swap<uint32_t>(base + draw_state + 48, uint32_t(-1));
  const auto first = U32(base, draw_state + 56), end = U32(base, draw_state + 60);
  for (auto row = first; row < end; row += 44) {
    const auto row_state = U32(base, row + 24);
    if (row_state == 1) rex::memory::store_and_swap<uint32_t>(base + row + 24, 0);
    if (anchor >= 0 && U32(base, row + 36) == uint32_t(anchor)) {
      rex::memory::store_and_swap<uint32_t>(base + draw_state + 48, U32(base, row + 32));
      if (row_state != 2) rex::memory::store_and_swap<uint32_t>(base + row + 24, 1);
    }
  }
}
REX_HOOK_RAW(sub_824E07A8) {
  using namespace rb_blitz::input;
  if (drawing) {
    drawing->widget = ctx.r3.u32;
    const auto row = ctx.r5.u32 - 4;
    drawing->row = row >= drawing->first && row < drawing->end && (row - drawing->first) % 44 == 0 ? row : 0;
    if (drawing->song_widgets && drawing->row) {
      if (!drawing->song_rows_measured) MeasurePortraitSongRows(ctx, base, *drawing);
      if (const auto* song = CurrentPortraitSongRow()) {
        const auto z = row + 12;
        const float prior = F32(base, z);
        Float(base, z, prior + song->offset);
        __imp__sub_824E07A8(ctx, base);
        Float(base, z, prior);
        return;
      }
    }
  }
  __imp__sub_824E07A8(ctx, base);
}
REX_HOOK_RAW(sub_824E9A90) {
  // The native fourth category remains keyboard/controller reachable, while
  // its launch action is drawn and targeted by the portrait Start footer.
  using namespace rb_blitz::input;
  if (PortraitPowerupFooterRow(base)) return;
  rb_blitz::input::DrawPortraitSongRow(ctx, base);
  rb_blitz::input::DrawListLabel(ctx, base);
}
REX_HOOK_RAW(sub_824E8920) {
  using namespace rb_blitz::input;
  const float opacity = float(ctx.f1.f64);
  if (!drawing || !drawing->song_ratings || ctx.r7.u32 ||
      !(opacity >= 0.f && opacity < 1.f)) {
    __imp__sub_824E8920(ctx, base);
    return;
  }
  // The five ratings are this list's custom elements. Their mesh clones use
  // the provider's selected star material, while the native element forwards
  // the row opacity only to objects implementing UIListCustomTemplate.
  const auto transform = U32(base, ctx.r3.u32 + 12);
  const auto material = transform ? U32(base, transform - 64 + 292) : 0;
  if (!material) {
    __imp__sub_824E8920(ctx, base);
    return;
  }
  const float alpha = F32(base, material + 56);
  SetListMaterialAlpha(base, material, alpha * opacity);
  rex::ScopeGuard restore([&] { SetListMaterialAlpha(base, material, alpha); });
  __imp__sub_824E8920(ctx, base);
}
REX_HOOK_RAW(sub_824BC668) {
  const auto label = ctx.r3.u32 - 260;
  if (rb_blitz::input::DrawTutorialLabel(ctx, base, label)) return;
  if (rb_blitz::hooks::HidePortraitHudLabel(base, label)) return;
  if (!rb_blitz::input::UpdateLoadingTip(ctx, base, label))
    rb_blitz::input::UpdateTouchPrompt(ctx, base, label);
  rb_blitz::input::PublishPortraitDialogLabel(base, label);
  rb_blitz::hooks::PrepareHudLabel(ctx, base, label);
  rb_blitz::input::UpdateCalibrationSideLabel(ctx, base, label);
  rb_blitz::input::UpdateCalibrationText(ctx, base, label);
  rb_blitz::input::DrawAlignedMenuLabel(ctx, base, label);
  rb_blitz::input::CaptureDialogPrompt(ctx, base, label);
  rb_blitz::input::CaptureHeader(ctx, base, label);
  rb_blitz::input::CapturePowerupCategoryCaption(ctx, base, label);
}

REX_HOOK_RAW(sub_8239E110) {
  const bool paused = ctx.r4.u8 != 0;
  rb_blitz::input::SetTutorialPaused(paused);
  __imp__sub_8239E110(ctx, base);
}

REX_HOOK_RAW(sub_824BC7D0) {
  using namespace rb_blitz::input;
  const uint32_t label = ctx.r3.u32;
  const auto previous = setting_prompt_label;
  setting_prompt_label = ObjectName(base, ObjectBase(base, label)) == "continue.lbl" ? label : 0;
  if (setting_prompt_label) dialog_prompts.erase(label);
  __imp__sub_824BC7D0(ctx, base);
  PublishPortraitDialogLabel(base, label);
  setting_prompt_label = previous;
}

REX_HOOK_RAW(sub_8229FD60) {
  using namespace rb_blitz::input;
  const uint32_t label = setting_prompt_label;
  const uint32_t text_address = ctx.r4.u32, advances_address = ctx.r5.u32;
  std::u16string text;
  if (label && ctx.r3.u32 == label + 72) {
    for (size_t i = 0; i < 1024; ++i) {
      const auto code = rex::memory::load_and_swap<uint16_t>(base + text_address + i * 2);
      if (!code) break;
      text.push_back(char16_t(code));
    }
  }
  __imp__sub_8229FD60(ctx, base);
  if (text.empty() || text.size() == 1024) return;
  std::vector<float> advances;
  for (size_t i = 0; i <= text.size(); ++i)
    advances.push_back(F32(base, advances_address + uint32_t(i * 4)));
  if (dialog_prompts.size() > 128) dialog_prompts.clear();
  dialog_prompts[label] = DialogPromptSpans(text, advances);
}
REX_HOOK_RAW(sub_8220DB30) {
  using namespace rb_blitz::input;
  // This return address belongs to the upload of RndText's generated glyphs.
  if (retain_marquee_vertices && ctx.lr == 0x822A1194)
    ctx.r4.u32 |= kKeepMeshVertices;
  __imp__sub_8220DB30(ctx, base);
}
REX_HOOK_RAW(sub_824E0900) {
  using namespace rb_blitz::input;
  const auto mesh = ctx.r4.u32;
  const auto transform = ctx.r7.u32;
  if (PortraitPowerupFooterRow(base)) return;
  const bool bar = drawing && !ctx.r8.u32 && U32(base, U32(base, ctx.r3.u32) + 100) == 0x824E9098;
  // The mouse's unhover frame draws no bar and captures no cell: the cell would be the
  // bar's own projection, and the hover that selects a row again restores both in the same
  // frame the pointer lands (`UIListHighlight::Draw`, at vtable +100). The mesh's transform
  // is left at its resting value; UIListHighlight::Draw restores it after every draw anyway.
  if (bar && drawing->suppress) {
    // DrawMesh would apply r7 to the shared bar. Project with that same final
    // transform so invisible touch highlights retain their full hit width.
    if (drawing->touch) drawing->highlight = ProjectMesh(ctx, base, mesh, ctx.r7.u32);
    return;
  }
  __imp__sub_824E0900(ctx, base);
  if (bar) drawing->highlight = ProjectMesh(ctx, base, mesh);
  // UIListArrow::Draw calls DrawMesh only for a visible scroll arrow, with
  // its final slot transform applied. Capture here before its caller restores
  // the mesh transform, using the camera that actually drew the list.
  if (drawing && current_screen_name == "powerup_select_screen") {
    const auto name = ObjectName(base, ObjectBase(base, mesh));
    if (name == "arrow_lt.mesh") drawing->result.left_arrow = ProjectMesh(ctx, base, mesh, transform);
    if (name == "arrow_rt.mesh") drawing->result.right_arrow = ProjectMesh(ctx, base, mesh, transform);
  }
}

REX_HOOK_RAW(sub_824BFEF0) {
  using namespace rb_blitz::input;
  const auto mesh = drawing && drawing->row && !ctx.r7.u32 && U32(base, ctx.r3.u32 + 8)
      ? U32(base, U32(base, ctx.r3.u32 + 4) + 132) : 0;
  __imp__sub_824BFEF0(ctx, base);
  if (mesh && !PortraitPowerupFooterRow(base))
    if (auto bounds = ProjectMesh(ctx, base, mesh)) CaptureRow(base, *bounds);
}
