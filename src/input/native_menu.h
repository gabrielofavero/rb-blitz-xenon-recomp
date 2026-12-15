// SPDX-License-Identifier: GPL-2.0-only
#pragma once

#include "ui/portrait_viewport.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <deque>
#include <limits>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

struct PPCContext;
namespace rb_blitz::ui { struct PortraitCalibrationAction; }

namespace rb_blitz::input {

// Called while the lane icon's native group owns the current render camera.
void CaptureLanePowerup(PPCContext& ctx, uint8_t* base, uint32_t dir);

struct MenuPoint { float x = 0, y = 0; };
MenuPoint MenuWindowPointer(float x, float y, int width, int height);
// Zero denotes the desktop mapping. No value means that the window has yet to
// present a complete frame for its current geometry.
std::optional<uint64_t> MobilePointerGeometryVersion();
void PreserveMobileList(PPCContext& ctx, uint8_t* base, bool capture);
// Absolute guest UI positions authored by draw hooks share the panel's safe fit.
MenuPoint PortraitDrawPoint(float x, float z);
MenuPoint PortraitPanelTranslation();
std::optional<ui::PortraitFit> PortraitPanelDrawFit(PPCContext& ctx, uint8_t* base, uint32_t drawable);
// Transition screens draw both library panels; each retains its own layout identity.
void DrawPortraitPanel(PPCContext& ctx, uint8_t* base, uint32_t drawable,
                       void (*draw)(PPCContext&, uint8_t*));
void DrawDownloadQueuePanel(PPCContext& ctx, uint8_t* base, void (*draw)(PPCContext&, uint8_t*));
bool DrawMobileDialogPanel(PPCContext& ctx, uint8_t* base, uint32_t directory,
                           void (*draw)(PPCContext&, uint8_t*));
class LoadingPanelDrawScope {
 public:
  LoadingPanelDrawScope(uint8_t* base, uint32_t directory);
  ~LoadingPanelDrawScope();
  LoadingPanelDrawScope(const LoadingPanelDrawScope&) = delete;
  LoadingPanelDrawScope& operator=(const LoadingPanelDrawScope&) = delete;

 private:
  uint32_t previous_;
};
// UIPanel owns its loaded PanelDir at +8. This is the UIPanel view returned
// by UIScreen's focus-panel field, rather than the shared Hmx::Object base.
template <class ReadWord>
uint32_t PanelDirectoryFromPanel(uint32_t panel, ReadWord word) {
  return panel ? word(panel + 8) : 0;
}

// PanelDir::DrawShowing receives the RndDrawable view at ObjectDir +156.
// FindObject requires ObjectDir, while names belong to its virtual Hmx::Object.
// The native draw caller (8247E224) checks the same shared virtual base.
template <class ReadWord>
uint32_t PanelDirectoryFromDrawable(uint32_t drawable, ReadWord word) {
  if (drawable < 156) return 0;
  const auto directory = drawable - 156;
  const auto object_base = [&](uint32_t view) {
    const auto table = word(view + 4);
    return table ? view + 4 + word(table + 4) : 0;
  };
  const auto object = object_base(drawable);
  return object && object_base(directory) == object ? directory : 0;
}
// The presented rectangle inside a `w` x `h` frame: the part of the window the guest's frame
// occupies once the presenter has applied the video mode's aspect and (optionally) the overscan
// safe area. MenuPointer and MenuPointToWindow share it, so a pointer and an overlay drawn from
// the same guest coordinates can never disagree about where the guest's frame is.
struct MenuPresentRect { int width = 0, height = 0; };
inline MenuPresentRect MenuPresentedRect(int w, int h, int aspect_w, int aspect_h,
                                         bool letterbox, bool overscan, int safe_x, int safe_y) {
  if (w <= 0 || h <= 0 || aspect_w <= 0 || aspect_h <= 0) return {};
  auto scale = [](int value, int numerator, int denominator) {
    return int((int64_t(value) * numerator + denominator / 2) / denominator);
  };
  int pw = w, ph = h;
  if (int64_t(w) * aspect_h > int64_t(h) * aspect_w) {
    int safe = overscan && safe_y > 0 && safe_y < 100 ? safe_y : 100;
    ph = scale(w, aspect_h, aspect_w);
    if (int64_t(ph) * safe > int64_t(h) * 100) {
      ph = scale(h, 100, safe);
      if (letterbox) pw = scale(h * 100, aspect_w, aspect_h * safe);
    }
  } else {
    int safe = overscan && safe_x > 0 && safe_x < 100 ? safe_x : 100;
    pw = scale(h, aspect_w, aspect_h);
    if (int64_t(pw) * safe > int64_t(w) * 100) {
      pw = scale(w, 100, safe);
      if (letterbox) ph = scale(w * 100, aspect_h, aspect_w * safe);
    }
  }
  return {pw, ph};
}
// Invert the presenter's centered aspect/overscan rectangle in physical pixels.
inline MenuPoint MenuPointer(float x, float y, int w, int h, int aspect_w, int aspect_h,
                             bool letterbox, bool overscan, int safe_x, int safe_y) {
  const MenuPresentRect rect =
      MenuPresentedRect(w, h, aspect_w, aspect_h, letterbox, overscan, safe_x, safe_y);
  if (rect.width <= 0 || rect.height <= 0) return {NAN, NAN};
  return {(x - (w - rect.width) / 2) / rect.width,
          (y - (h - rect.height) / 2) / rect.height};
}
// The forward mapping, for a host overlay that draws *over* the guest's own UI: the window point
// a normalized guest point lands on, in whatever units the caller passes as `w`/`h` (ImGui's
// `DisplaySize`, so the result is usable with a draw list directly). Same rectangle as
// MenuPointer; `MenuPointer(MenuPointToWindow(p, ...), ...)` returns `p` within a pixel.
inline MenuPoint MenuPointToWindow(MenuPoint point, int w, int h, int aspect_w, int aspect_h,
                                   bool letterbox, bool overscan, int safe_x, int safe_y) {
  const MenuPresentRect rect =
      MenuPresentedRect(w, h, aspect_w, aspect_h, letterbox, overscan, safe_x, safe_y);
  if (rect.width <= 0 || rect.height <= 0) return {NAN, NAN};
  return {point.x * float(rect.width) + (w - rect.width) * .5f,
          point.y * float(rect.height) + (h - rect.height) * .5f};
}
struct MenuBounds {
  float left = 0, top = 0, right = 0, bottom = 0;
  bool Contains(MenuPoint p) const {
    return std::isfinite(p.x) && std::isfinite(p.y) &&
           p.x >= left && p.x <= right && p.y >= top && p.y <= bottom;
  }
};

inline bool MenuFooterHovered(const std::optional<MenuPoint>& pointer, const MenuBounds& bounds,
                               bool enabled, bool touch_pointer, bool pressed = false) {
  return enabled && (!touch_pointer || pressed) && pointer && bounds.Contains(*pointer);
}

// Give a touch footer at least one highlighted draw before sending its action.
// Waiting for release also keeps a held Back button visible beneath the finger.
struct MenuFooterTouchPress {
  std::optional<MenuPoint> point;
  uint16_t button = 0;
  bool drawn = false;
  void Reset() { point.reset(); button = 0; drawn = false; }
  void Begin(MenuPoint at, uint16_t action) { point = at; button = action; drawn = false; }
  bool Draw(const MenuBounds& bounds) {
    if (!point || !bounds.Contains(*point)) return false;
    drawn = true;
    return true;
  }
  uint16_t Poll(bool enabled, bool pressed) {
    if (!enabled) { Reset(); return 0; }
    if (!drawn || pressed) return 0;
    const auto action = button;
    Reset();
    return action;
  }
};

// Audio and render scale share the native slider resource. Its number of
// stops comes from the active control. Points use guest presentation space.
inline int SliderStepAt(MenuPoint point, const MenuBounds& bounds, int intervals = 5) {
  if (!bounds.Contains(point) || intervals < 0 || bounds.right <= bounds.left) return -1;
  return std::clamp(int(std::floor((point.x - bounds.left) /
                                 (bounds.right - bounds.left) * intervals + .500001f)), 0, intervals);
}

inline MenuBounds SliderTouchBounds(MenuBounds bounds, float window_height) {
  if (std::isfinite(window_height) && window_height > 0) {
    const float center = (bounds.top + bounds.bottom) / 2;
    bounds.top = std::min(bounds.top, center - 22 / window_height);
    bounds.bottom = std::max(bounds.bottom, center + 22 / window_height);
  }
  return bounds;
}

// Once a press catches a wheel, vertical finger drift keeps that wheel and
// dragging past either endpoint clamps to its stop.
inline int SliderDragStepAt(MenuPoint point, const MenuBounds& bounds, int intervals = 5) {
  if (!std::isfinite(point.x) || !std::isfinite(point.y)) return -1;
  return SliderStepAt({std::clamp(point.x, bounds.left, bounds.right),
                       (bounds.top + bounds.bottom) / 2}, bounds, intervals);
}

// Keep the latest stop until the guest polls, even if the entire drag finished
// between polls. A context change or cancellation discards any pending stop.
class SliderTouchDrag {
 public:
  bool Begin(MenuPoint point, MenuBounds bounds, int intervals) {
    const int step = SliderStepAt(point, bounds, intervals);
    intervals_ = -1;
    if (step < 0) return false;
    bounds_ = bounds;
    intervals_ = intervals;
    step_ = step;
    return true;
  }
  bool Update(MenuPoint point, bool released) {
    if (intervals_ < 0) return false;
    const int step = SliderDragStepAt(point, bounds_, intervals_);
    if (step >= 0) step_ = step;
    if (released) intervals_ = -1;
    return true;
  }
  std::optional<int> TakeStep() { return std::exchange(step_, std::nullopt); }
  bool Reset() {
    const bool captured = intervals_ >= 0;
    intervals_ = -1;
    step_.reset();
    return captured;
  }

 private:
  MenuBounds bounds_;
  int intervals_ = -1;
  std::optional<int> step_;
};

// A pointer may open a slider through its button first. Keep the intended stop
// until that focus change completes; never deliver it to another screen.
struct SliderFocusEdit {
  uint32_t screen = 0, slider = 0;
  int step = 0;
  void Begin(uint32_t owner, uint32_t target, int value) {
    screen = owner; slider = target; step = value;
  }
  void Reset() { screen = slider = 0; }
  std::optional<int> Take(uint32_t owner, uint32_t focus) {
    if (owner != screen) Reset();
    if (!slider || focus != slider) return {};
    const int value = step;
    Reset();
    return value;
  }
};

inline bool IsSettingsWheel(std::string_view focus) {
  return focus == "sound_effects_slider.sld" || focus == "track_sound_slider.sld";
}

// Native joypad action IDs from InlineHelp's action_chars table. These are
// destination buttons, so rebinding the displayed source does not change them.
inline uint16_t MenuHintButton(uint32_t action) {
  switch (action) {
    case 1: return 0x1000;  // Confirm / A
    case 2: return 0x2000;  // Cancel / B
    case 3: return 0x8000;  // Option / Y
    case 4: return 0x0010;  // Start (Search, Help & Options, etc.)
    case 5: return 0x0020;  // ViewModify / Back
    case 11: return 0x0200; // PageDown / right shoulder
    case 14: return 0x4000; // ShellOption / X
    default: return 0;
  }
}
struct MenuHintTarget {
  uint32_t screen = 0, focus = 0, frame = 0;
  MenuBounds bounds;
  uint16_t button = 0;
  uint32_t scope = 0; // zero for the ordinary page; otherwise the active dialog owner
};
// Guest-thread draw bridge: the footer supplies its own full UILabel pointer
// and native action after assigning the label's final world transform.
void CaptureMenuHint(PPCContext& ctx, uint8_t* base, uint32_t label, uint32_t action,
                     uint32_t owner);
inline uint16_t HitMenuHint(MenuPoint point, const std::vector<MenuHintTarget>& targets,
                            uint32_t screen, uint32_t focus, uint32_t frame, uint32_t scope = 0) {
  // Reverse draw order gives a later drawn footer priority if labels overlap.
  for (auto it = targets.rbegin(); it != targets.rend(); ++it)
    if (it->screen == screen && it->focus == focus && it->frame + 1 == frame && it->scope == scope &&
        it->bounds.Contains(point)) return it->button;
  return 0;
}
struct MenuRow {
  MenuPoint center;
  int index = -1;
  bool enabled = false;
  std::optional<MenuBounds> bounds;
};

// Coordinates are normalized through the camera that actually drew the list.
// Disabled rows participate in the hit test so hovering one cannot select a neighbor.
inline int HitMenuRow(MenuPoint p, const MenuBounds& bounds,
                      const std::vector<MenuRow>& rows) {
  if (!bounds.Contains(p)) return -1;
  float distance = std::numeric_limits<float>::infinity();
  const MenuRow* closest = nullptr;
  for (const auto& row : rows) {
    if (row.bounds && !row.bounds->Contains(p)) continue;
    float dx = p.x - row.center.x, dy = p.y - row.center.y;
    float d = dx * dx + dy * dy;
    if (d < distance) { distance = d; closest = &row; }
  }
  return closest && closest->enabled ? closest->index : -1;
}

enum class MouseAction { kMove, kFocusRow, kPowerupCategory, kAccept, kBack, kUp, kDown, kLeft, kRight,
                         kScrollbarDown, kScrollbarDrag, kScrollbarUp };
struct MenuMouseEvent { MouseAction action; MenuPoint point; int row = -1; };

// Convert a vertical stick hold into viewport steps. Crossing the modal boundary
// retires the repeat and a consumed deflection stays owned until the stick settles.
class DownloadQueueStickScroll {
 public:
  void Context(bool active) {
    if (active_ == active) return;
    active_ = active;
    ResetRepeat();
  }
  void Suspend() { ResetRepeat(); }
  bool Sample(int16_t axis, bool available) {
    const int magnitude = std::abs(int(axis));
    if (magnitude <= 8000) release_needed_ = false;
    if (!active_) return release_needed_;
    if (magnitude > 8000) release_needed_ = true;
    if (!available) {
      ResetRepeat();
      return true;
    }
    if (magnitude <= 8000) armed_ = true;
    const int direction = axis > 0 ? -1 : 1;
    const int threshold = direction_ == direction ? 10000 : 14000;
    const int next_direction = armed_ && magnitude >= threshold ? direction : 0;
    if (next_direction != direction_) next_ = 0;
    direction_ = next_direction;
    repeat_interval_ = magnitude >= 24576 ? .10 : .20;
    return true;
  }
  int TakeStep(double now) {
    if (!direction_ || now < next_) return 0;
    next_ = now + repeat_interval_;
    return direction_;
  }

 private:
  void ResetRepeat() {
    armed_ = false;
    direction_ = 0;
    next_ = 0;
  }
  bool active_ = false, armed_ = false, release_needed_ = false;
  int direction_ = 0;
  double next_ = 0, repeat_interval_ = .20;
};

class DownloadQueuePadBoundary {
 public:
  void Context(bool active) {
    if (active_ != active) blocked_ |= held_;
    active_ = active;
  }
  uint16_t Sample(uint16_t buttons) {
    held_ = buttons;
    blocked_ &= held_;
    return uint16_t(held_ & ~blocked_);
  }

 private:
  bool active_ = false;
  uint16_t held_ = 0, blocked_ = 0;
};

// Menu arrows are meshes, not focused list rows. Their projected
// rectangles are supplied by the guest scene; a small margin makes the thin
// arrow art practical to click without turning the space between them into a target.
inline std::optional<MouseAction> HitMenuArrow(MenuPoint point,
                                             const std::optional<MenuBounds>& left,
                                             const std::optional<MenuBounds>& right) {
  const auto hit = [point](const std::optional<MenuBounds>& bounds) {
    return bounds && MenuBounds{bounds->left - .012f, bounds->top - .012f,
                                bounds->right + .012f, bounds->bottom + .012f}.Contains(point);
  };
  if (hit(left)) return MouseAction::kLeft;
  if (hit(right)) return MouseAction::kRight;
  return {};
}

// Page the visible icons without accepting or changing the equipped powerup.
inline int MenuArrowPage(int first, int display, int max_first, MouseAction direction) {
  const int step = std::max(1, display);
  return int(std::clamp(int64_t(first) + (direction == MouseAction::kLeft ? -int64_t(step) : step),
                        int64_t(0), int64_t(std::max(0, max_first))));
}

// Small lists retain precise single-row scrolling. Large song libraries scale to
// roughly one percent per notch, capped at one visible page.
inline int LibraryWheelRows(int total, int display) {
  if (total <= 0 || display <= 0) return 1;
  return std::clamp(1 + (total - 1) / 100, 1, display);
}

inline int LibraryHeaderForScreen(std::string_view screen) {
  if (screen == "song_select_screen") return 0;
  if (screen == "store_menu_screen" || screen == "store_browser_screen") return 1;
  if (screen == "inbox_screen") return 2;
  if (screen == "recommendation_screen") return 3;
  return -1;
}

inline int LibraryHeaderForLabel(std::string_view name) {
  if (name == "main_my_songs.lbl" || name == "portrait_tab_songs.lbl") return 0;
  if (name == "main_store.lbl" || name == "portrait_tab_store.lbl") return 1;
  if (name == "main_inbox.lbl" || name == "portrait_tab_messages.lbl") return 2;
  if (name == "main_Home.lbl" || name == "portrait_tab_recs.lbl") return 3;
  return -1;
}

// UIListLabelElement owns an unnamed UILabel clone. Its UIListLabel widget
// retains the provider field name, including when a recycled row is refilled.
inline bool PortraitListRowField(std::string_view screen, std::string_view field) {
  if (screen == "inbox_screen") return field == "subject_line" || field == "header";
  if (screen == "store_menu_screen" || screen == "store_browser_screen" ||
      screen == "store_info_screen")
    return field == "filter" || field == "song" || field == "album" ||
           field == "group" || field == "group_center" || field == "list";
  return screen == "song_select_screen";
}

// Touch owns a highlight only for its pressed row. Activation waits for feedback
// and release; moving away, changing screens, or physical navigation cancels it.
struct MenuTouchHighlight {
  uint32_t list = 0;
  int row = -1;
  bool drawn = false;
  bool activate = true;

  void Reset() { *this = {}; }
  void Press(uint32_t target, int selected, bool activate_on_release = true) {
    *this = {target, selected, false, activate_on_release};
  }
  void Move(uint32_t target, int selected) {
    if (list != target || row != selected) Reset();
  }
  bool TakeAccept(bool touch, uint32_t target, int selected, bool pressed) {
    if (!touch || list != target || row != selected) { Reset(); return false; }
    if (!list || !drawn || pressed) return false;
    const bool accept = activate;
    Reset();
    return accept;
  }
  // A quick tap may be released before the next guest draw. Give it one draw;
  // held touches remain lit, and physical navigation restores normal selection.
  bool Draw(bool touch, uint32_t target, int selected, bool pressed) {
    if (!touch) { Reset(); return true; }
    if (!list || list != target) return false;
    if (row != selected) { Reset(); return false; }
    if (drawn && !pressed) return false;
    drawn = true;
    return true;
  }
};

// Hover ownership and the unhover lift (owner rule, 2026-10-16). Hover selects a row; when the
// pointer leaves the rows the frame the player sees drops the highlight too - but only the hover
// the mouse itself owns. The engine's selected row is never written: the lift strips the
// highlight from the *draw* of the list while it still shows the row the mouse set (see DrawList
// in native_menu.cpp), and it ends the moment a *different* row is positively selected (a
// controller press, a wheel detent on a list whose wheel steps the selection, a screen change),
// so a pad's own highlight is never hidden. A scroll that takes the lifted row out of the band
// reports no selected row at all, which is not a selection change: the lift holds until the
// scroll-aware catch replaces it (MouseScrollFollow below) or another selection arrives. Pure so
// the tests can pin the rule without a guest.
struct MouseHighlight {
  // What a pointer-leave did, for the trace and the tests.
  enum class Leave { kIgnored, kKept, kLifted };
  uint32_t owner_list = 0;   // The list whose selection the mouse set (0 = none).
  int owner_row = -1;        // The row it set it to.
  uint32_t lifted_list = 0;  // The list drawing unhighlighted after the pointer left (0 = none).
  int lifted_row = -1;

  void Hover(uint32_t list, int row) {
    owner_list = list; owner_row = row;
    lifted_list = 0; lifted_row = -1;
  }
  // The pointer left `list`'s rows, which still show `current`. Only the row the mouse itself
  // set is lifted; ownership ends either way.
  Leave PointerLeft(uint32_t list, int current) {
    if (owner_list != list) return Leave::kIgnored;
    const bool owned = owner_row == current;
    owner_list = 0; owner_row = -1;
    if (!owned) return Leave::kKept;
    lifted_list = list; lifted_row = current;
    return Leave::kLifted;
  }
  // Whether `list` still draws unhighlighted: while the lifted row is still its selection. Any
  // other selection a draw can name (a controller press, a wheel detent where the wheel steps
  // the selection) ends the lift and the highlight returns; a scroll that pushed the lifted row
  // out of the band reports no selected row at all (`current` < 0), which is the same selection -
  // the lift holds until the catch lands or a real selection change arrives.
  bool Lifted(uint32_t list, int current) {
    if (lifted_list != list) return false;
    if (current >= 0 && lifted_row != current) { lifted_list = 0; lifted_row = -1; return false; }
    return true;
  }
  void Reset() { owner_list = 0; owner_row = -1; lifted_list = 0; lifted_row = -1; }
};

// The scroll-aware hover (owner rule, 2026-10-16). A scrolled list's wheel, thumb drag and track
// click move the *view*, so the rows slide under a stationary pointer; the frame the player sees
// must let the highlight go where the pointer now points. The scroll the mouse applied ends the
// hover it owned (the row it set is sliding away from the pointer - the MouseHighlight lift
// keeps the frame unhighlighted), and the row that comes to rest under the pointer is caught
// again exactly as a pointer move would catch it; no row there leaves the hover empty. Armed by
// every applied scroll with that scroll's pointer, re-targeted by any later pointer event, and
// taken once on the first quiet frame whose drawn geometry already shows the new view (one
// detent per frame would otherwise catch a row it is about to scroll away again). Pure so the
// tests can pin the rule without a guest.
struct MouseScrollFollow {
  bool armed = false;
  MenuPoint point;
  void Arm(MenuPoint p) { armed = true; point = p; }
  // A later pointer event is where the catch must land instead.
  void Pointer(MenuPoint p) { if (armed) point = p; }
  // The pending catch, taken once; empty when no scroll is waiting to be followed.
  std::optional<MenuPoint> Take() {
    if (!armed) return {};
    armed = false;
    return point;
  }
  void Reset() { armed = false; }
};

// The scrollbar strip and thumb come from the scene's projected meshes. The thumb
// travels between the rail's ends as the first visible row walks 0..maxFirst.
struct MenuRail {
  float left = 0, top = 0, right = 0, bottom = 0;
  bool valid = false;
  float thumb_height = 0;
  float thumb_top = NAN;
  bool exact_hit = false;
};
inline float RailPitch(const std::vector<MenuRow>& rows) {
  std::vector<float> ys;
  for (const auto& row : rows) if (row.bounds) ys.push_back((row.bounds->top + row.bounds->bottom) * .5f);
  if (ys.size() < 3) return 0;
  std::sort(ys.begin(), ys.end());
  float pitch = 0;
  for (size_t i = 1; i < ys.size(); ++i) pitch = std::max(pitch, ys[i] - ys[i - 1]);
  return pitch > 0 ? pitch : 0;
}
// Thumb travel per unit of firstShowing over a rail of `rail_height` whose thumb is
// `thumb_height` tall: the thumb crosses (rail - thumb) in max_first steps.
inline float RailPerFirst(float rail_height, float thumb_height, int max_first) {
  const float travel = rail_height - thumb_height;
  return max_first > 0 && travel > 0 ? travel / float(max_first) : 0;
}
// The firstShowing whose thumb top sits at `y`.
inline int RailFirstFromY(float y, float rail_top, float per_first, int max_first) {
  if (!std::isfinite(y) || !(per_first > 0) || max_first <= 0) return 0;
  return int(std::lround(std::clamp((y - rail_top) / per_first, 0.0f, float(max_first))));
}
// Whether `y` is on the thumb (with a small grab margin) for a view at `first`.
inline bool RailYOnThumb(float y, float rail_top, float per_first, float thumb_height, int first) {
  const float top = rail_top + per_first * float(first);
  return y >= top - .004f && y <= top + thumb_height + .004f;
}

// A thumb grab preserves the point held inside it. A track press centers the thumb
// at the pointer immediately, and can continue straight into a drag.
struct MenuRailDrag {
  bool active = false;
  uint32_t list = 0;
  float grab = 0;
  void Reset() { *this = {}; }
  int Target(float y, const MenuRail& rail, int max_first) const {
    return RailFirstFromY(y - grab, rail.top,
                         RailPerFirst(rail.bottom - rail.top, rail.thumb_height, max_first), max_first);
  }
  int Begin(uint32_t owner, float y, const MenuRail& rail, int first, int max_first) {
    const float per = RailPerFirst(rail.bottom - rail.top, rail.thumb_height, max_first);
    active = rail.valid && per > 0 && std::isfinite(y);
    list = active ? owner : 0;
    const float thumb_top = rail.top + per * float(first);
    const float drawn_top = std::isfinite(rail.thumb_top) ? rail.thumb_top : thumb_top;
    const bool on_thumb = y >= drawn_top - .004f && y <= drawn_top + rail.thumb_height + .004f;
    grab = on_thumb ? y - thumb_top : rail.thumb_height * .5f;
    return active ? Target(y, rail, max_first) : first;
  }
};

struct MenuRailSection {
  int first;
  std::string label;
  bool operator==(const MenuRailSection&) const = default;
};

inline const MenuRailSection* RailSectionAt(const std::vector<MenuRailSection>& sections,
                                            int first) {
  const auto next = std::ranges::upper_bound(sections, first, {}, &MenuRailSection::first);
  return next == sections.begin() ? nullptr : &*std::prev(next);
}

// Random Song precedes the first group. Preview that group at the top of the rail.
inline const MenuRailSection* RailSectionPreview(const std::vector<MenuRailSection>& sections,
                                                 int first) {
  if (first == 0 && !sections.empty() && sections.front().first == 1) return &sections.front();
  return RailSectionAt(sections, first);
}

// A small section can be previewed at any drag position. Only snap on release
// when its band is wide enough to target deliberately.
inline int RailSectionRelease(const std::vector<MenuRailSection>& sections, int origin, int target,
                              int max_first, float per_first, float min_band) {
  const auto* section = RailSectionAt(sections, target);
  if (!section || target >= max_first || RailSectionPreview(sections, origin) == section) return target;
  const auto* next = section + 1;
  const int end = next == sections.data() + sections.size() ? max_first : std::min(next->first, max_first);
  return (end - section->first) * per_first >= min_band ? section->first : target;
}

// Guest-frame pulses, independent of how many times XInput is polled per frame.
// Both the press and release must reach a pad poll before advancing: UI frames
// can run while the guest's separate input thread is delayed.
// Every screen/focus boundary discards queued input, including partial wheel ticks.
class MenuMouseQueue {
 public:
  void Context(uint32_t screen, uint32_t focus, bool enabled, uint32_t panel = 0) {
    if (screen != screen_ || focus != focus_ || enabled != enabled_ || panel != panel_) Reset();
    screen_ = screen; focus_ = focus; enabled_ = enabled; panel_ = panel;
  }
  void Reset() {
    events_.clear(); scrollbar_.clear(); wheel_ = 0;
    if (pulse_) release_pending_ = true;
    pulse_ = 0; frames_ = 0; sampled_ = false;
  }
  bool enabled() const { return enabled_; }
  // Drag frames coalesce to the latest pointer position; presses and releases are
  // never dropped, so a click that begins and ends inside one UI frame still lands.
  void Scrollbar(MouseAction action, MenuPoint point) {
    if (!enabled_) return;
    if (action == MouseAction::kScrollbarDrag && !scrollbar_.empty() &&
        scrollbar_.back().action == MouseAction::kScrollbarDrag)
      scrollbar_.back().point = point;
    else if (scrollbar_.size() < 8)
      scrollbar_.push_back({action, point});
  }
  void Push(MouseAction action, MenuPoint point = {}, int row = -1) {
    if (!enabled_) return;
    if (action == MouseAction::kMove && !events_.empty() &&
        events_.back().action == MouseAction::kMove) events_.back().point = point;
    else if (events_.size() < 128) events_.push_back({action, point, row});
  }
  void Wheel(int delta, MenuPoint point) {
    if (!enabled_) return;
    // A direction reversal must not pay off the previous fractional detent.
    if ((delta > 0 && wheel_ < 0) || (delta < 0 && wheel_ > 0)) wheel_ = 0;
    wheel_ = std::clamp(wheel_ + delta, -120 * 64, 120 * 64);
    while (wheel_ >= 120) { Push(MouseAction::kUp, point); wheel_ -= 120; }
    while (wheel_ <= -120) { Push(MouseAction::kDown, point); wheel_ += 120; }
  }
  // Whether anything the user queued is still waiting: the scroll-aware hover's catch waits for
  // the drain (a detent applied after a catch would re-anchor on the row it left behind).
  bool Pending() const { return !events_.empty() || !scrollbar_.empty(); }
  bool CanPulse() const { return enabled_ && !pulse_ && !release_pending_; }
  std::optional<MenuMouseEvent> NextFrame(bool can_scroll = true) {
    if (!enabled_) return {};
    // Scrollbar traffic bypasses the pad pulse gates: it drives the list directly
    // and must keep flowing while a press pulse is still waiting for its release.
    if (!scrollbar_.empty()) {
      auto event = scrollbar_.front(); scrollbar_.pop_front();
      return event;
    }
    if (frames_ > 0) { --frames_; return {}; }
    if (pulse_) {
      if (sampled_) { pulse_ = 0; sampled_ = false; release_pending_ = true; }
      return {}; // at least one complete release frame
    }
    if (release_pending_) {
      if (!sampled_) return {};
      release_pending_ = false;
    }
    if (events_.empty()) return {};
    const auto action = events_.front().action;
    if (!can_scroll && (action == MouseAction::kUp || action == MouseAction::kDown)) return {};
    auto event = events_.front(); events_.pop_front();
    return event;
  }
  void Pulse(MouseAction action) {
    // Directions are D-pad bits (up 1, down 2, left 4, right 8) rather than stick
    // travel: the guest steps a list once per press, so one wheel detent is one
    // native step and no analog threshold or repeat rule can drop or multiply it.
    PulseButton(action == MouseAction::kAccept ? 0x1000 :
             action == MouseAction::kBack ? 0x2000 :
             action == MouseAction::kUp ? 1 : action == MouseAction::kDown ? 2 :
             action == MouseAction::kLeft ? 4 : action == MouseAction::kRight ? 8 : 0);
  }
  void PulseButton(uint16_t button) {
    pulse_ = button;
    frames_ = pulse_ ? 1 : 0; // two guest frames down, then one frame released
    sampled_ = false;
  }
  uint16_t pulse() const { return enabled_ ? pulse_ : 0; }
  // Only the final player-one pad filter acknowledges delivery. The synthetic
  // driver's connectivity/packet queries must not consume the pulse.
  uint16_t SamplePad() { sampled_ = true; return pulse(); }
 private:
  uint32_t screen_ = 0, focus_ = 0, panel_ = 0;
  bool enabled_ = false;
  int wheel_ = 0, frames_ = 0;
  uint16_t pulse_ = 0;
  bool sampled_ = false, release_pending_ = false;
  std::deque<MenuMouseEvent> events_, scrollbar_;
};

// Thread-safe bridge. Window events contain no guest pointers; only the UIManager
// hook reads guest objects or calls guest functions.
bool MouseSupportEnabled();
// One-shot header clicks consumed by the active panel's authored poll handler.
bool AnswerMenuHeaderQuery(std::string_view path, bool* answer);
bool MouseMenuAvailable();
void MouseMenuFocus(bool focused);
// The host's raw device state, as the window thread last saw it - for the guest-side physical
// sampler (plan P2), which must not call SDL's mouse/focus queries itself: SDL documents both as
// main-thread only. `HostMouseButtons` is `SDL_GetMouseState()`'s mask bits; `HostInputFocused` is
// the game window's own focus, not the pointer's availability (an ImGui overlay taking the
// pointer must not stop the keyboard from playing).
uint32_t HostMouseButtons();
// Actual pointer-event source, independent of touch interface emulation.
bool HostPointerIsTouch();
// The wheel detents seen since the previous call: positive away from the player (`wheel_up`),
// negative toward (`wheel_down`). Consumes them, so exactly one poll sees each detent.
int32_t HostTakeMouseWheel();
bool HostInputFocused();
// SDL's own keyboard-focus answer, as the window thread last saw it. `HostInputFocused` is the
// game window's Win32 focus (tracked from the window listener); this is what SDL's keyboard state
// array is scoped to. A silent key sample has to be able to tell the two apart.
bool HostSdlKeyboardFocused();
// Whether the key the profile names is physically down, from the window's own key events (the
// latch `mouse_ui.cpp` keeps). This is the sampler's keyboard source: SDL's global state array
// was measured blind in this process (P2, 2026-10-18), while the events keep working.
bool HostKeyDown(std::string_view name);
// True while any key is physically down. P7's capture uses this to wait for the press that opened
// the listening dialog to be released before it captures anything.
bool HostAnyKeyDown();
// The key-down events since `*serial`, by SDL scancode name (`Space`, `Return`, `A`), and the new
// serial. A tap between two polls is still one event; the ring is bounded, and a caller that fell
// behind resumes at the newest event rather than replaying a stale key.
void HostKeyEventsSince(uint64_t* serial, std::vector<std::string>* names);
void QueueMenuMouse(MouseAction action, MenuPoint point);
// The wheel carries the pointer position: a detent scrolls the view under a stationary pointer,
// and the scroll-aware hover catches the row that lands there (MouseScrollFollow).
void QueueMenuWheel(int delta, MenuPoint point);
void QueueMenuScrollbar(MouseAction action, MenuPoint point);
enum class MenuTouchPhase { kDown, kMove, kUp, kCancel };

class TutorialDialogPress {
 public:
  void Reset() { start_.reset(); }
  bool held() const { return start_.has_value(); }
  bool Observe(MenuTouchPhase phase, MenuPoint logical, bool on_button) {
    if (phase == MenuTouchPhase::kDown) {
      start_ = on_button ? std::optional(logical) : std::nullopt;
      return false;
    }
    if (!start_) return false;
    if (!on_button || phase == MenuTouchPhase::kCancel ||
        std::hypot(logical.x - start_->x, logical.y - start_->y) > 12) {
      Reset();
      return false;
    }
    if (phase != MenuTouchPhase::kUp) return false;
    Reset();
    return true;
  }
 private:
  std::optional<MenuPoint> start_;
};
// Primary touch events (including the mouse-as-touch preview) bypass pad repeat.
// Window points determine tap slop; presented coordinates determine row travel.
bool QueueMenuTouch(MenuTouchPhase phase, MenuPoint point, float x, float y, double age_seconds = 0);
void CancelMenuTouch();
// Whether a point is in the focused list's scrollbar gutter, as the last draw left it.
bool MouseMenuRailHit(MenuPoint point);
// The rail plus a small margin: clicks here are swallowed instead of pressing A.
bool MouseMenuScrollZone(MenuPoint point);
uint16_t MenuMousePadState();
uint16_t SampleMenuMousePadState();
void FilterDownloadQueuePad(uint16_t& buttons, int16_t& right_y, bool available);

enum class DownloadQueueRowAction { kPause, kResume, kCancel };
void CaptureDownloadQueueRowAction(MenuBounds bounds, int index, DownloadQueueRowAction action,
                                   std::string_view token);

// The UIManager frame state the help caption observer (src/hooks/help_observer.cpp) reads, as the
// last frame's Context() stored it. `FocusedListDrawn()` is the list the previous frame's draw
// identified as the focused component (0 when none) - the only shape the observer may read a
// selection from, because a slider has no list state at list+176. Recorded regardless of the
// mouse preference, because the captions must not depend on an input setting.
uint32_t CurrentScreen();
uint64_t MenuScreenGeneration();
uint32_t CurrentFocus();
uint32_t FocusedListDrawn();
bool MenuAvailable();
bool MenuScreenIs(std::string_view name);
// The desktop Find shortcut shares the library's native Start action without mouse or pad remaps.
bool SongSearchShortcutAvailable();
bool QueueSongSearchShortcut();
bool TakeSongSearchShortcut();
// One coherent view of the splash option list; pre-press title has no drawn list.
bool MobileListReady();
bool MainMenuMusicInputAvailable();
// Portrait title/main menu, loading panels, and native confirmation/error prompts.
bool PortraitSplashActive();
bool PortraitInterfaceCropActive(bool compact, bool already_cropped);
bool PortraitLibraryActive();
bool PortraitSettingsActive();
bool PortraitConnectionActive();
bool PortraitCalibrationActive();
bool CalibrationMenuActive();
// Resolve authored footer surfaces from the drawing widget's own scene.
bool PortraitMenuHintsAvailable(PPCContext& ctx, uint8_t* base, uint32_t owner);
struct InlineHelpEntry;
struct InlineHelpPlacement;
std::vector<InlineHelpEntry> VisibleMenuHintEntries(PPCContext& ctx, uint8_t* base, uint32_t owner);
InlineHelpPlacement PortraitMenuHintPlacement(PPCContext& ctx, uint8_t* base, uint32_t owner,
                                             const InlineHelpEntry& entry, size_t index, size_t count);
ui::PortraitCalibrationAction PortraitMenuHintSlot(PPCContext& ctx, uint8_t* base, uint32_t owner,
                                                  size_t index, size_t count);
// Keep the footer's live labels associated with their native button surfaces.
void DrawMenuHints(PPCContext& ctx, uint8_t* base, uint32_t owner, size_t index, size_t count,
                    void (*draw)(PPCContext&, uint8_t*));

// A live song: the screen is `game_screen` and the focused panel is not the pause panel
// (the same split `MenuAvailable` uses to let pause take the pad). False on every menu, on
// the title, the loading screens and while paused.
bool GameScreenActive();
bool TutorialDialogActive();
uint16_t SampleTutorialDialogPad();
bool DrawTutorialPane(PPCContext& ctx, uint8_t* base, uint32_t header,
                      void (*draw)(PPCContext&, uint8_t*));

// Pause keeps the song's frame. Its inline options list and separate settings
// screens use the interface frame; native quit/restart confirmations keep gameplay.
inline bool GameplayResolutionScreen(std::string_view screen, std::string_view panel = {},
                                     std::string_view focus = {}) {
  if (screen == "game_screen") return panel != "pause_panel" || focus != "options.lst";
  return screen == "pause_confirm_quit_song_screen" ||
         screen == "pause_confirm_restart_song_screen";
}
bool GameplayResolutionActive();
} // namespace rb_blitz::input
