// SPDX-License-Identifier: GPL-2.0-only
// Apply the HUD edge rule while WorldXfm is resolving a live transform, before
// its caller consumes the result. See docs/settings/graphics.md part 3 Ã‚Â§9.2.7.
#include "hooks/hud_layout_runtime.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <cmath>
#include <cstring>
#include <string_view>

#if defined(_WIN32)
#include <windows.h>
#endif

#include "settings/runtime_settings.h"
#include <rex/ppc/hook.h>
#include <rex/logging/log_category.h>
#include <rex/memory/endian.h>
#include <rex/memory/mapped_ptr.h>

#include "hooks/hud_layout.h"
#include "hooks/render_settings.h"
#include "platform/guest_memory.h"
#include "input/touch_controls.h"
#include "input/native_menu.h"
#include "ui/portrait_viewport.h"

REX_EXTERN(__imp__sub_821F13D0);  // RndTransformable::WorldXfm
REX_EXTERN(sub_821F13D0);
REX_EXTERN(sub_821F0300);        // SetWorldDirty, propagates to transform children
REX_EXTERN(__imp__sub_821F65C8); // RndDir::DrawShowing (RndDrawable view)
REX_EXTERN(__imp__sub_82226CD8); // RndGroup child draw traversal (RndDrawable view)
REX_EXTERN(__imp__sub_823FF258); // Hmx::Object::SetProperty(Symbol, DataNode)
REX_EXTERN(sub_82402DE8);        // ObjectDir::FindObject
REX_EXTERN(sub_824EC398);        // guest RTTI cast





// Accept old configuration/command-line flags without restoring a heap sweep.


namespace {
constexpr uint32_t kImageBegin = 0x82000000;
constexpr uint32_t kImageEnd = 0x82A40000;
constexpr uint32_t kHeapBegin = 0x40000000;
constexpr uint32_t kHeapEnd = 0x7F000000;
constexpr uint32_t kLocalX = 0x38;
constexpr uint32_t kWorldBasis = 0x48;
constexpr uint32_t kWorldX = 0x78;
constexpr uint32_t kParent = 0x94;
constexpr uint32_t kConstraint = 0xB8;
constexpr int kMaxParents = 32;

uint32_t U32(const uint8_t* base, uint32_t address) {
  return rex::memory::load_and_swap<uint32_t>(base + address);
}

bool HeapRange(uint32_t address, uint32_t bytes) {
  return address >= kHeapBegin && uint64_t(address) + bytes <= kHeapEnd;
}

// These are live objects supplied by WorldXfm, not speculative heap candidates.
// Follow the same virtual-base conversion as the guest constructors: the table
// at +4 gives the displacement from +4 to Hmx::Object. No heap/page-state cache
// survives an unload, and no heap allocation query is made on this path.
uint32_t ObjectBase(const uint8_t* base, uint32_t object) {
  if (!HeapRange(object, 8)) return 0;
  const uint32_t table = U32(base, object + 4);
  if (table < kImageBegin || table > kImageEnd - 8) return 0;
  const int32_t adjust = int32_t(U32(base, table + 4));
  if (adjust < -0x1000 || adjust > 0x1000) return 0;
  const int64_t header = int64_t(object) + 4 + adjust;
  return header >= kHeapBegin && header + 40 <= kHeapEnd ? uint32_t(header) : 0;
}

bool StringRange(uint32_t address, size_t bytes) {
  return HeapRange(address, uint32_t(bytes)) ||
         (address >= kImageBegin && uint64_t(address) + bytes <= kImageEnd);
}

bool NameIs(const uint8_t* base, uint32_t address, std::string_view expected) {
  if (!StringRange(address, expected.size() + 1)) return false;
  // The name is an owned string of a live Hmx::Object; stop at a mismatch/NUL.
  return std::strncmp(reinterpret_cast<const char*>(base + address),
                      expected.data(), expected.size() + 1) == 0;
}

bool HudPath(const uint8_t* base, uint32_t address) {
  constexpr char path[] = "track/hud.milo";
  if (!StringRange(address, sizeof(path))) return false;
  // +0x64/+0x6C are file-path fields only on PanelDir. For other ObjectDirs
  // these words can be unrelated data: validate this speculative string with
  // VirtualQuery directly, never the expensive guest heap QueryRegionInfo.
  // There is no permanent positive/negative page cache to go stale on reload.
#if defined(_WIN32)
  MEMORY_BASIC_INFORMATION info{};
  if (!VirtualQuery(base + address, &info, sizeof(info)) || info.State != MEM_COMMIT ||
      (info.Protect & (PAGE_NOACCESS | PAGE_GUARD)) != 0 ||
      base + address + sizeof(path) >
          static_cast<const uint8_t*>(info.BaseAddress) + info.RegionSize) return false;
#else
  if (!rb_blitz::platform::GuestRangeReadable(base + address, sizeof(path))) return false;
#endif
  return std::memcmp(base + address, path, sizeof(path)) == 0;
}

uint32_t HudDirectory(const uint8_t* base, uint32_t header) {
  uint32_t dir = U32(base, header + 36);
  for (int depth = 0; depth < kMaxParents && HeapRange(dir, 0x70); ++depth) {
    const uint32_t object = ObjectBase(base, dir);
    if (object == 0) return 0;
    if (HudPath(base, U32(base, dir + 0x64)) || HudPath(base, U32(base, dir + 0x6C)) ||
        (HeapRange(object, 0x70) &&
         (HudPath(base, U32(base, object + 0x64)) ||
          HudPath(base, U32(base, object + 0x6C))))) {
      return dir;
    }
    const uint32_t parent = U32(base, object + 36);
    if (parent == dir) return 0;
    dir = parent;
  }
  return 0;
}

bool InHud(const uint8_t* base, uint32_t header) { return HudDirectory(base, header) != 0; }

struct Anchor {
  std::string_view name;
  uint32_t vtable;
  int32_t transform_offset;  // from Hmx::Object, measured in Ã‚Â§9.2.5
  int side;
  bool portrait_only = false;
  bool star_part = false;
};
constexpr auto kAnchors = std::to_array<Anchor>({
    {"star_board",          0x8201C784, -0x114,  1},
    {"star0",               0x8201C784, -0x114,  1, true, true},
    {"star1",               0x8201C784, -0x114,  1, true, true},
    {"star2",               0x8201C784, -0x114,  1, true, true},
    {"star3",               0x8201C784, -0x114,  1, true, true},
    {"star4",               0x8201C784, -0x114,  1, true, true},
    {"band_meter_hud",      0x8201C784, -0x114, -1},
    {"letter_collect_hud",  0x8201C784, -0x114, -1},
    {"remedial_help.grp",   0x82024C4C, -0x108, -1},
    {"dynamic_leaderboard", 0x82018EA4, -0x1B4,  1},
    {"score.lbl",           0x8203A95C,  0x07C,  1},
    {"timer.lbl",           0x8203A95C,  0x07C,  0, true},
    {"streak.lbl",          0x8203A95C,  0x07C,  0, true},
    {"inputs.lbl",          0x8203A95C,  0x07C,  0, true},
    {"pb.lbl",              0x8203A95C,  0x07C,  0, true},
    {"progress_bar.sld",     0,           0,      0, true},
    {"portrait_top_hud.grp", 0x82024C4C, -0x108,  0, true},
#if defined(RB_BLITZ_IOS) || defined(RB_BLITZ_TOUCH_HUD)
    {"touch_pause.grp",     0x82024C4C, -0x108, -1},
#endif
});

bool TouchAnchor(const Anchor& anchor) {
#if defined(RB_BLITZ_IOS) || defined(RB_BLITZ_TOUCH_HUD)
  return anchor.name == "touch_pause.grp";
#else
  return false;
#endif
}
bool TouchHudEnabled() {
#if defined(RB_BLITZ_IOS) || defined(RB_BLITZ_ANDROID)
  return true;
#elif defined(RB_BLITZ_TOUCH_HUD)
  return rb_blitz::input::touch::PreviewEnabled();
#else
  return false;
#endif
}

bool PortraitHud();
constexpr float kPortraitScoreZ = 228;
constexpr float kPortraitScoreLift = 10.f;
constexpr float kProgressBarScale = .54f;
constexpr float kProgressBarHalfWidth = 100.f;
constexpr float kProgressBarFrameCenterZ = -8.37249f;  // slider.mesh local translation
constexpr float kScoreEdgePadding = 10.f;
constexpr float kStarEdgePadding = 4.f;
constexpr float kStarRightExtent = 17.f;

const Anchor* AnchorFor(const uint8_t* base, uint32_t transformable,
                        uint32_t* hud_directory = nullptr) {
  const uint32_t header = ObjectBase(base, transformable);
  if (!header) return nullptr;
  const uint32_t vtable = U32(base, header);
  const uint32_t name = U32(base, header + 32);
  for (const auto& anchor : kAnchors) {
    // Script-created slider subclasses share the live WorldXfm ABI but do not
    // share AppLabel's object offset. Its owned name and HUD ancestry identify
    // it here; no speculative conversion from a header is attempted.
    if (anchor.vtable && (vtable != anchor.vtable ||
        int64_t(header) + anchor.transform_offset != transformable)) continue;
    if (!NameIs(base, name, anchor.name)) continue;
    if (anchor.portrait_only && !PortraitHud() && !rb_blitz::ui::DynamicViewportLayoutActive()) continue;
    if (anchor.star_part) {
      const auto owner = ObjectBase(base, U32(base, header + 36));
      if (!owner) continue;
      const auto owner_name = U32(base, owner + 32);
      if (!NameIs(base, owner_name, "star_board") && !NameIs(base, owner_name, "star_board1")) continue;
    }
    const uint32_t directory = HudDirectory(base, header);
    if (!directory) continue;
    if (hud_directory) *hud_directory = directory;
    return &anchor;
  }
  return nullptr;
}

uint32_t HudWidth() {
  const auto width = rb_blitz::settings::GameplayPortraitWidth();
  return width ? width : rb_blitz::settings::BootRenderWidth();
}
uint32_t HudHeight() {
  const auto height = rb_blitz::settings::GameplayPortraitHeight();
  return height ? height : rb_blitz::settings::BootRenderHeight();
}
// Portrait uses compact, separate HUD slots in the guest's 480-unit scene.
// Resolve from the fresh authored world matrix, so animations/reloads never
// accumulate a scale or translation. Named children inherit the parent's scale.
bool PortraitHud() {
  const auto width = HudWidth();
  return width != 0 && width < HudHeight();
}
const Anchor* InheritedAnchor(const uint8_t* base, uint32_t transformable) {
  uint32_t current = transformable;
  for (int depth = 0; depth < kMaxParents; ++depth) {
    const auto constraint = U32(base, current + kConstraint);
    if (constraint != 0 && constraint != 1 && constraint != 2 && constraint != 10) break;
    const auto parent = U32(base, current + kParent);
    if (!HeapRange(parent, 0xC0) || parent == current || parent == transformable) break;
    if (const auto* anchor = AnchorFor(base, parent)) return anchor;
    current = parent;
  }
  return nullptr;
}
bool ScoreOrStars(const Anchor& anchor) {
  return anchor.name == "score.lbl" || anchor.name == "star_board";
}

bool ProgressBarShowing(PPCContext& ctx, uint8_t* base, uint32_t hud_directory) {
  // Ultimate registers the slider in the HUD directory even when hidden.
  // Read its current drawable flag so stock HUDs and reloaded songs naturally
  // use the larger sizes. No guest pointer persists outside this lookup.
  constexpr char kName[] = "progress_bar.sld";
  PPCContext call = ctx;
  rex::ppc::OpenCallFrame(call, base, 256);
  const uint32_t name = call.r1.u32 + 128;
  std::memcpy(base + name, kName, sizeof(kName));
  const auto object = rex::ppc::Call<uint32_t>(call, base, sub_82402DE8,
                                              hud_directory, name, 0u, 0u);
  if (!object) return false;
  constexpr uint32_t kObjectType = 0x8280056C;
  constexpr uint32_t kDrawableType = 0x82805FFC;
  const auto drawable = rex::ppc::Call<uint32_t>(call, base, sub_824EC398,
      object, 0u, kObjectType, kDrawableType, 0u);
  return HeapRange(drawable, 9) && base[drawable + 8] != 0;
}

float PortraitScale(const Anchor& anchor, float half_width, bool progress_showing) {
  if (anchor.name == "portrait_top_hud.grp") return 1;
  const float width_factor = std::min(1.f, half_width / 120.f);
  if (progress_showing && ScoreOrStars(anchor)) {
    // Use the space beside the bar so the score and stars can sit close to
    // the top. Fit the widest score and the full animated five-star row.
    const bool stars = anchor.name == "star_board";
    const float edge_padding = stars ? kStarEdgePadding : kScoreEdgePadding;
    const float occupied = (kProgressBarHalfWidth * kProgressBarScale + 4 + edge_padding) * width_factor;
    const float authored_width = stars ? 176.f : 156.f;
    return std::min(.5f * width_factor, (half_width - occupied) / authored_width);
  }
  float scale = .5f;
  if (anchor.name == "band_meter_hud") scale = .55f;
  if (anchor.name == "dynamic_leaderboard") scale = .65f;
  if (anchor.name == "progress_bar.sld") scale = kProgressBarScale;
  if (anchor.name == "streak.lbl" || anchor.name == "timer.lbl") scale = 1.2f;
  if (anchor.name == "inputs.lbl") scale = .7f;
  return scale * width_factor;
}
float PortraitTopInset() {
  const auto viewport = rb_blitz::ui::CurrentPortraitViewport();
  if (!std::isfinite(viewport.height) || !std::isfinite(viewport.safe_y) ||
      viewport.height <= 0) return 0;
  return std::clamp(viewport.safe_y / viewport.height, 0.f, .25f) * 480;
}
float PortraitProgressBarZ(float scale, float top_inset) {
  // The moving pod reaches ten units above the slider pivot.
  float z = 234 - 10 * scale - top_inset;
#if defined(RB_BLITZ_IOS)
  // Use the padding under the cutout to clear the animated Blitz logo.
  // Cap the lift at the inset to keep the pod inside the display edge.
  constexpr float kProgressBarLift = 11.f;
  z += std::min(kProgressBarLift, top_inset);
#endif
  return z;
}
float PortraitBottomInset() {
  if (!TouchHudEnabled()) return 0;
  const auto viewport = rb_blitz::ui::CurrentPortraitViewport();
  if (!std::isfinite(viewport.height) || !std::isfinite(viewport.safe_y) ||
      !std::isfinite(viewport.safe_height) || viewport.height <= 0 ||
      viewport.safe_height <= 0) return 0;
  const float bottom = viewport.height - viewport.safe_y - viewport.safe_height;
  return std::clamp(bottom / viewport.height, 0.f, .25f) * 480;
}
float MobileHudSideInset(int side, const rb_blitz::ui::PortraitViewport& viewport) {
  if (!side || !viewport.geometry_version || viewport.height <= 0 || viewport.safe_width <= 0) return 0;
  const float inset = side < 0 ? viewport.safe_x : viewport.width - viewport.safe_x - viewport.safe_width;
  return std::clamp(inset, 0.f, viewport.width / 2) * (480 / viewport.height);
}
bool PlacePortraitStar(uint8_t* base, uint32_t transformable, const Anchor& anchor) {
  const uint32_t parent = U32(base, transformable + kParent);
  if (!HeapRange(parent, 0xC0)) return false;
  const uint32_t constraint = U32(base, transformable + kConstraint);
  if (constraint != 0 && constraint != 1 && constraint != 2 && constraint != 10) return false;
  // when_stars_align.anim supplies the native interpolated offsets. Keep the
  // first star at the pivot and reverse each subsequent step in the chain.
  // Correct the resolved translation without changing the live animation keys.
  const float local_x = std::bit_cast<float>(U32(base, transformable + kLocalX));
  const float shift = anchor.name == "star0" ? -local_x : -2 * local_x;
  if (!std::isfinite(shift)) return false;
  if (shift == 0) return true;
  for (uint32_t axis = 0; axis < 12; axis += 4) {
    const auto address = transformable + kWorldX + axis;
    const float world = std::bit_cast<float>(U32(base, address));
    const float basis = constraint == 10 ? float(axis == 0)
        : std::bit_cast<float>(U32(base, parent + kWorldBasis + axis));
    rex::memory::store_and_swap<uint32_t>(base + address,
        std::bit_cast<uint32_t>(world + basis * shift));
  }
  return true;
}
void PlacePortraitHud(PPCContext& ctx, uint8_t* base, uint32_t transformable,
                      const Anchor& anchor, uint32_t hud_directory) {
  const auto viewport = rb_blitz::ui::CurrentPortraitViewport();
  const float left = MobileHudSideInset(-1, viewport);
  const float right = MobileHudSideInset(1, viewport);
  const float aspect = viewport.drawable_height > 0 ? float(viewport.drawable_width) / viewport.drawable_height
                                                    : float(HudWidth()) / HudHeight();
  const float half_width = std::max(1.f, 240.f * aspect - (left + right) / 2);
  const auto* inherited = InheritedAnchor(base, transformable);
  const bool progress_showing = (ScoreOrStars(anchor) || (inherited && ScoreOrStars(*inherited))) &&
                               ProgressBarShowing(ctx, base, hud_directory);
  const float scale = PortraitScale(anchor, half_width, progress_showing);
  const float relative_scale = inherited && !TouchAnchor(*inherited)
      ? scale / PortraitScale(*inherited, half_width, progress_showing) : scale;
  for (uint32_t row = 0; row < 3; ++row)
    for (uint32_t column = 0; column < 3; ++column) {
      const auto address = transformable + 72 + row * 16 + column * 4;
      const float value = std::bit_cast<float>(U32(base, address));
      rex::memory::store_and_swap<uint32_t>(base + address,
          std::bit_cast<uint32_t>(value * relative_scale));
    }
  float x = 0, z = 0;
  if (anchor.name == "portrait_top_hud.grp") { x = 0; z = 16 - PortraitTopInset(); }
  else if (ScoreOrStars(anchor)) {
    const float width_factor = std::min(1.f, half_width / 120.f);
    // The first star stays at the pivot as the row fills in to its left.
    x = anchor.name == "star_board"
        ? half_width - kStarRightExtent * scale - kStarEdgePadding * width_factor
        : -half_width + kScoreEdgePadding * width_factor;
    const float top_inset = PortraitTopInset();
    const float bar_scale = kProgressBarScale * width_factor;
    // Use the padding below the cutout to clear the animated Blitz logo.
    // Keep the full row on screen when the top inset is small or absent.
    z = progress_showing
        ? PortraitProgressBarZ(bar_scale, top_inset) + kProgressBarFrameCenterZ * bar_scale
        : kPortraitScoreZ - top_inset + std::min(kPortraitScoreLift, top_inset);
  }
  else if (anchor.name == "band_meter_hud") {
    // The backing mesh reaches 103 authored units left of the pivot, past
    // the fully stacked instrument badges. Leave two HUD units at the edge.
    constexpr float kBackingLeftExtent = 103.f;
    constexpr float kEdgePadding = 2.f;
    x = -half_width + kBackingLeftExtent * scale + kEdgePadding;
    z = 0;
  }
  else if (anchor.name == "letter_collect_hud") { x = 0; z = 110; }
  else if (anchor.name == "dynamic_leaderboard") {
    // Reserve room for the curve and both animated markers at the right edge.
    x = half_width - 12 * scale - 4;
  }
  else if (anchor.name == "timer.lbl") {
    // Allow 12 units for the glyphs and padding above the bottom safe edge.
    z = -228 + PortraitBottomInset();
  }
  else if (anchor.name == "streak.lbl") { x = -half_width + 12; z = -80; }
  else if (anchor.name == "inputs.lbl") { x = -half_width + 12; z = -160; }
  else if (anchor.name == "pb.lbl") {
    // Ultimate parks this animated label at local x=900 when it is hidden.
    // Preserve that state rather than dragging the offscreen key into view.
    const float local_x = std::bit_cast<float>(U32(base, transformable + 0x38));
    bool preview = false;
#if defined(RB_BLITZ_TOUCH_HUD) && !defined(RB_BLITZ_IOS)
    preview = rb_blitz::input::touch::PreviewEnabled();
#endif
    x = local_x > 100 && !preview ? half_width + 900 : half_width - 12;
    z = 70;
  }
  else if (anchor.name == "progress_bar.sld") {
    // Undo Ultimate's -90 degree Y rotation in the resolved world basis.
    // The native slider then advances along +X, with its original animation.
    for (uint32_t row = 0; row < 3; ++row) {
      const auto offset = transformable + 72 + row * 16;
      const float basis_x = std::bit_cast<float>(U32(base, offset));
      rex::memory::store_and_swap<uint32_t>(base + offset, U32(base, offset + 8));
      rex::memory::store_and_swap<uint32_t>(base + offset + 8, std::bit_cast<uint32_t>(-basis_x));
    }
    // The slider frame spans [-14, 186] horizontally.
    x = -86.f * scale;
    z = PortraitProgressBarZ(scale, PortraitTopInset());
  }
  else if (anchor.name == "remedial_help.grp") { x = 0; z = -190; }
  x += (left - right) / 2;
  rex::memory::store_and_swap<uint32_t>(base + transformable + kWorldX,
                                       std::bit_cast<uint32_t>(x));
  rex::memory::store_and_swap<uint32_t>(base + transformable + kWorldX + 8,
                                       std::bit_cast<uint32_t>(z));
}

// Ordinary transform constraints compose the parent's world translation. Avoid
// shifting a named child twice when it already inherits a placed HUD anchor.
// Stop when the guest no longer uses that parent (billboard/target constraints).
int InheritedSide(const uint8_t* base, uint32_t transformable) {
  uint32_t current = transformable;
  for (int depth = 0; depth < kMaxParents; ++depth) {
    const uint32_t constraint = U32(base, current + kConstraint);
    if (constraint != 0 && constraint != 1 && constraint != 2 && constraint != 10) return 0;
    const uint32_t parent = U32(base, current + kParent);
    if (!HeapRange(parent, 0xC0) || parent == current || parent == transformable) return 0;
    if (const auto* anchor = AnchorFor(base, parent)) return anchor->side;
    current = parent;
  }
  return 0;
}
double ActiveDelta(uint32_t width = 0, uint32_t height = 0) {
  if (!rb_blitz::settings::title::hud_reanchor.Get() || !rb_blitz::settings::title::hud_reanchor_apply.Get()) return 0.0;
  if (!height) {
    width = HudWidth();
    height = HudHeight();
  }
  const double delta = rb_blitz::settings::HudShiftUnits(width, height) *
      rb_blitz::settings::title::hud_reanchor_hud_half_height.Get();
  return std::isfinite(delta) ? delta : 0.0;
}

// A drawn group can be submitted independently of its owning ObjectDir (the
// Ultimate personal-best path adds dynamic_leaderboard's draw.grp to hud.grp).
// Identify the live transformable using the same measured class offsets; the
// group itself need not have an anchor name.
uint32_t TransformForHeader(const uint8_t* base, uint32_t header) {
  if (!header) return 0;
  const uint32_t vtable = U32(base, header);
  for (const auto& known : kAnchors) {
    if (vtable != known.vtable) continue;
    const uint32_t transformable = uint32_t(int64_t(header) + known.transform_offset);
    return HeapRange(transformable, 0xC0) && ObjectBase(base, transformable) == header
               ? transformable : 0;
  }
  return 0;
}

void PrepareAnchorDraw(PPCContext& ctx, uint8_t* base, uint32_t transformable,
                       const Anchor& anchor, uint32_t hud_directory) {
  // A group and each of its descendants may submit the same owning anchor.
  // WorldXfm is an evaluator, not a clean-cache getter: even with +189 clear it
  // recomputes the matrix and calls the class's virtual world-update method.
  // Do that once for unchanged live state, rather than at every child draw.
  // Never trust an address alone across an unload/reload. Compare the current
  // transform (including local/world matrices, parent, constraint and dirty byte)
  // and its parent's world cache against the exact result we prepared.
  struct Prepared {
    const uint8_t* base = nullptr;
    uint32_t transformable = 0;
    double delta = 0;
    uint32_t width = 0, height = 0;
    uint64_t geometry_version = 0;
    float safe_inset = 0;
    bool progress_showing = false;
    std::array<uint8_t, 0xC0> state{};
    std::array<uint8_t, 64> parent_world{};
#if defined(RB_BLITZ_IOS) || defined(RB_BLITZ_TOUCH_HUD)
    bool touch_mode = false;
    rb_blitz::input::touch::Layout touch_layout;
#endif
  };
  static thread_local std::array<Prepared, 16> prepared{};
  static thread_local size_t next_prepared = 0;
  const auto viewport = rb_blitz::ui::CurrentPortraitViewport();
  const auto width = viewport.drawable_width > 0 ? uint32_t(viewport.drawable_width) : HudWidth();
  const auto height = viewport.drawable_height > 0 ? uint32_t(viewport.drawable_height) : HudHeight();
  const double delta = ActiveDelta(width, height);
  const auto geometry_version = viewport.geometry_version;
  const bool portrait = PortraitHud();
  const float safe_inset = portrait
      ? (anchor.name == "timer.lbl" ? PortraitBottomInset() : PortraitTopInset())
      : 0;
  const bool progress_showing = portrait && ScoreOrStars(anchor) &&
                               ProgressBarShowing(ctx, base, hud_directory);
  const uint32_t parent = U32(base, transformable + kParent);
  const bool has_parent = HeapRange(parent, 0xC0);
#if defined(RB_BLITZ_IOS) || defined(RB_BLITZ_TOUCH_HUD)
  const bool touch_mode = TouchAnchor(anchor) && rb_blitz::input::touch::TouchInputActive() &&
                          rb_blitz::input::touch::ButtonsEnabled();
  const auto touch_layout = touch_mode ? rb_blitz::input::touch::GuestLayout()
                                       : rb_blitz::input::touch::Layout{};
#endif
  Prepared* previous = nullptr;
  for (auto& entry : prepared) {
    if (entry.base != base || entry.transformable != transformable) continue;
    previous = &entry;
    if (
#if defined(RB_BLITZ_IOS) || defined(RB_BLITZ_TOUCH_HUD)
        entry.touch_mode == touch_mode && entry.touch_layout == touch_layout &&
#endif
        !base[transformable + 189] &&
        (!has_parent || !base[parent + 189]) &&
        entry.delta == delta && entry.width == width && entry.height == height &&
        entry.geometry_version == geometry_version && entry.safe_inset == safe_inset &&
        entry.progress_showing == progress_showing &&
        std::memcmp(entry.state.data(), base + transformable, entry.state.size()) == 0 &&
        (!has_parent || std::memcmp(entry.parent_world.data(), base + parent + 72,
                                   entry.parent_world.size()) == 0)) return;
    break;
  }
  // These bits affect logging only.
  static thread_local std::array<bool, kAnchors.size()> reported{};
  bool& seen = reported[size_t(&anchor - kAnchors.data())];
  const uint32_t before = seen ? 0 : U32(base, transformable + kWorldX);
  rex::ppc::Call<void>(ctx,base,sub_821F13D0,transformable);
  if (!previous) previous = &prepared[next_prepared++ % prepared.size()];
  previous->base = base;
  previous->transformable = transformable;
  previous->delta = delta;
  previous->width = width;
  previous->height = height;
  previous->geometry_version = geometry_version;
  previous->safe_inset = safe_inset;
  previous->progress_showing = progress_showing;
#if defined(RB_BLITZ_IOS) || defined(RB_BLITZ_TOUCH_HUD)
  previous->touch_mode = touch_mode;
  previous->touch_layout = touch_layout;
#endif
  std::memcpy(previous->state.data(), base + transformable, previous->state.size());
  const uint32_t resolved_parent = U32(base, transformable + kParent);
  if (HeapRange(resolved_parent, 0xC0))
    std::memcpy(previous->parent_world.data(), base + resolved_parent + 72,
                previous->parent_world.size());
  if (!seen) {
    seen = true;
    const uint32_t after = U32(base, transformable + kWorldX);
    float from, to;
    std::memcpy(&from, &before, sizeof(from));
    std::memcpy(&to, &after, sizeof(to));
    REXLOG_INFO("hud_reanchor: pre-draw '{}' world x {:.3f} -> {:.3f} ({:08X})",
                anchor.name, from, to, transformable);
  }
}

// Clean matrices bypass WorldXfm in the guest's draw paths. Prepare every HUD
// anchor in the drawn group's transform ancestry, from parent to child. This
// also covers separately submitted comparison art whose anchor dir never draws.
// Only eligible anchors' live parent chains are visited; repeated preparations
// reuse the content-validated snapshots above.
void PrepareTransformAncestry(PPCContext& ctx, uint8_t* base, uint32_t current) {
  std::array<uint32_t, kMaxParents> chain{};
  size_t count = 0;
  while (HeapRange(current, 0xC0) && count < chain.size()) {
    for (size_t i = 0; i < count; ++i) {
      if (chain[i] == current) return; // malformed cycle, never resolve it recursively
    }
    chain[count++] = current;
    const uint32_t constraint = U32(base, current + kConstraint);
    if (constraint != 0 && constraint != 1 && constraint != 2 && constraint != 10) break;
    current = U32(base, current + kParent);
  }
  while (count != 0) {
    const uint32_t transformable = chain[--count];
    uint32_t hud_directory = 0;
    if (const Anchor* anchor = AnchorFor(base, transformable, &hud_directory)) {
      PrepareAnchorDraw(ctx, base, transformable, *anchor, hud_directory);
    }
  }
}

bool HideRunComparisonDraw(const uint8_t* base, uint32_t drawable) {
  if (rb_blitz::settings::title::show_run_comparison.Get()) return false;
  const uint32_t header = ObjectBase(base, drawable);
  if (!header) return false;
  const auto comparison = [&](uint32_t object) {
    return object && U32(base, object) == 0x82018EA4 &&
        NameIs(base, U32(base, object + 32), "dynamic_leaderboard") && InHud(base, object);
  };
  if (comparison(header)) return true;
  // Ultimate can attach the comparison's draw.grp directly to hud.grp,
  // bypassing the native directory's DrawShowing. Check both ownership routes.
  if (U32(base, header) != 0x82024C4C ||
      !NameIs(base, U32(base, header + 32), "draw.grp")) return false;
  if (comparison(ObjectBase(base, U32(base, header + 36)))) return true;
  const uint32_t transformable = TransformForHeader(base, header);
  return transformable && comparison(ObjectBase(base, U32(base, transformable + kParent)));
}

// A draw group's ownership and transform parent are independent. Its members
// can belong to the comparison dir and inherit that dir's transform even when
// draw.grp itself has no transform parent. Prepare named owning dirs as well.
void PrepareHudDraw(PPCContext& ctx, uint8_t* base) {
  if (ActiveDelta() == 0.0 && !TouchHudEnabled() && !rb_blitz::ui::DynamicViewportLayoutActive()) return;
  const uint32_t header = ObjectBase(base, ctx.r3.u32);
  if (!header) return;
  // These hooks also see the entire 3D venue. Only the named HUD entry points
  // and Ultimate's explicitly submitted comparison draw.grp need preparation.
  // In particular, don't walk every model group's ObjectDir ancestry looking
  // for a HUD that isn't there.
  const uint32_t vtable = U32(base, header);
  const uint32_t name = U32(base, header + 32);
  bool named_anchor = false;
  for (const auto& anchor : kAnchors) {
    if (vtable == anchor.vtable && NameIs(base, name, anchor.name)) {
      named_anchor = true;
      break;
    }
  }
  if (!named_anchor &&
      (vtable != 0x82024C4C || !NameIs(base, name, "draw.grp"))) return;
  const uint32_t transformable = TransformForHeader(base, header);
  if (named_anchor) {
    PrepareTransformAncestry(ctx, base, transformable);
    return;
  }
  // The authored comparison route supplies either its named owning directory
  // or a direct transform parent. Unrelated draw.grp objects must also take a
  // constant-time rejection path, without a scene-wide ancestry walk.
  const uint32_t dir = U32(base, header + 36);
  const uint32_t owner = HeapRange(dir, 8) ? TransformForHeader(base, ObjectBase(base, dir)) : 0;
  if (owner && AnchorFor(base, owner)) PrepareTransformAncestry(ctx, base, owner);
  const uint32_t parent = transformable ? U32(base, transformable + kParent) : 0;
  if (HeapRange(parent, 0xC0) && AnchorFor(base, parent))
    PrepareTransformAncestry(ctx, base, parent);
}
}  // namespace

void rb_blitz::hooks::PrepareHudLabel(PPCContext& ctx, uint8_t* base, uint32_t label) {
  if (!PortraitHud() && !ui::DynamicViewportLayoutActive()) return;
  const uint32_t header = ObjectBase(base, label);
  if (!header) return;
  const uint32_t transformable = TransformForHeader(base, header);
  if (transformable && AnchorFor(base, transformable))
    PrepareTransformAncestry(ctx, base, transformable);
}

bool rb_blitz::hooks::HidePortraitHudLabel(const uint8_t* base, uint32_t label) {
  // UILabel stores the original locale symbol at +164, independent of the
  // rendered translation. Only the personal-best comparison caption uses it.
  if (!PortraitHud() || !HeapRange(label, 168) ||
      !NameIs(base, U32(base, label + 164), "your_best")) return false;
  const uint32_t header = ObjectBase(base, label);
  return header && NameIs(base, U32(base, header + 32), "name.lbl") && InHud(base, header);
}

void rb_blitz::hooks::PrepareHudSlider(PPCContext& ctx, uint8_t* base, uint32_t slider) {
  if (!PortraitHud() && !ui::DynamicViewportLayoutActive()) return;
  const uint32_t header = ObjectBase(base, slider);
  if (!header || !NameIs(base, U32(base, header + 32), "progress_bar.sld")) return;
  // UISlider::Update uses this virtual base conversion before reading the
  // world matrix, and takes the clean-cache path when the slider is stationary.
  const uint32_t table = U32(base, slider + 4);
  if (table > kImageEnd - 20) return;
  const uint32_t transformable = slider + 4 + U32(base, table + 16);
  if (HeapRange(transformable, 0xC0) && AnchorFor(base, transformable))
    PrepareTransformAncestry(ctx, base, transformable);
}

bool rb_blitz::hooks::HudReanchorWorld(PPCContext& ctx, uint8_t* base, uint32_t transformable) {
  const double delta = ActiveDelta();
  if (delta == 0.0 && !TouchHudEnabled() && !ui::DynamicViewportLayoutActive()) return false;
  uint32_t hud_directory = 0;
  const Anchor* anchor = AnchorFor(base, transformable, &hud_directory);
  if (!anchor) return false;
  // Landscape uses the authored world matrix even when the same star object
  // was resolved in portrait earlier in the song.
  if (anchor->star_part)
    return !PortraitHud() || PlacePortraitStar(base, transformable, *anchor);
  const auto viewport = ui::DynamicViewportLayoutActive() ? ui::CurrentPortraitViewport() : ui::PortraitViewport{};
#if defined(RB_BLITZ_IOS) || defined(RB_BLITZ_TOUCH_HUD)
  if (TouchAnchor(*anchor) && rb_blitz::input::touch::TouchInputActive() &&
      rb_blitz::input::touch::ButtonsEnabled()) {
    const auto layout = rb_blitz::input::touch::GuestLayout();
    if (layout.width > 0 && layout.height > 0) {
      const auto& rect = layout.pause;
      const float height = viewport.drawable_height > 0 ? float(viewport.drawable_height) : float(HudHeight());
      const float width = viewport.drawable_width > 0 ? float(viewport.drawable_width) : float(HudWidth());
      const float aspect = width > 0 && height > 0 ? width / height : 16.f / 9.f;
      const float x = ((rect.x + rect.width / 2) / layout.width - .5f) * aspect * 480;
      const float z = (.5f - (rect.y + rect.height / 2) / layout.height) * 480;
      const float scale = rect.height * 480 / (layout.height * 54);
      // Preserve the native group transform and all animated children; only
      // map the disc's centre and diameter to the same safe-area hit rectangle.
      for (uint32_t row = 0; row < 3; ++row)
        for (uint32_t column = 0; column < 3; ++column) {
          const auto address = transformable + 72 + row * 16 + column * 4;
          const auto value = std::bit_cast<float>(U32(base, address));
          rex::memory::store_and_swap<uint32_t>(base + address,
              std::bit_cast<uint32_t>(value * scale));
        }
      rex::memory::store_and_swap<uint32_t>(base + transformable + kWorldX,
                                           std::bit_cast<uint32_t>(x));
      rex::memory::store_and_swap<uint32_t>(base + transformable + kWorldX + 8,
                                           std::bit_cast<uint32_t>(z));
      return true;
    }
  }
#endif
  if (PortraitHud() && !TouchAnchor(*anchor)) {
    PlacePortraitHud(ctx, base, transformable, *anchor, hud_directory);
    return true;
  }
  const auto inherited_side = InheritedSide(base, transformable);
  const double layout_delta = viewport.drawable_width > 0 && viewport.drawable_height > 0
      ? ActiveDelta(uint32_t(viewport.drawable_width), uint32_t(viewport.drawable_height)) : delta;
  double correction = double(anchor->side - inherited_side) * layout_delta;
  if (viewport.geometry_version && inherited_side != anchor->side) {
    correction += inherited_side * MobileHudSideInset(inherited_side, viewport) -
                  anchor->side * MobileHudSideInset(anchor->side, viewport);
  }
  if (correction == 0.0) return true;
  const uint32_t bits = U32(base, transformable + kWorldX);
  float authored;
  std::memcpy(&authored, &bits, sizeof(authored));
  if (!std::isfinite(authored)) return false;
  const float placed = float(double(authored) + correction);
  if (!std::isfinite(placed)) return false;
  uint32_t placed_bits;
  std::memcpy(&placed_bits, &placed, sizeof(placed_bits));
  rex::memory::store_and_swap<uint32_t>(base + transformable + kWorldX, placed_bits);
  if (rb_blitz::settings::title::hud_reanchor_probe.Get()) {
    // Diagnostic counters affect logging only; placement keeps no instance state.
    static thread_local std::array<unsigned, kAnchors.size()> samples{};
    if (samples[size_t(anchor - kAnchors.data())]++ < 8) {
      REXLOG_INFO("hud_reanchor: '{}' world x {:.3f} -> {:.3f} during WorldXfm ({:08X})",
                  anchor->name, authored, placed, transformable);
    }
  }
  return true;
}

extern "C" REX_FUNC(sub_821F13D0) {
  const uint32_t transformable = ctx.r3.u32;
  const bool active = ActiveDelta() != 0.0 || TouchHudEnabled() || rb_blitz::ui::DynamicViewportLayoutActive();
  std::array<uint8_t, 64> previous{};
  if (active) std::memcpy(previous.data(), base + transformable + 72, previous.size());
  __imp__sub_821F13D0(ctx, base);
  if (!rb_blitz::hooks::HudReanchorWorld(ctx, base, transformable)) return;
  // Children may already have clean world caches from loading. If the parent's
  // resolved world changed, invalidate those caches before any child consumes
  // them. Clear only this parent's dirty flag: its matrix is already resolved,
  // so a child's WorldXfm must not recursively resolve the parent again.
  bool changed = false;
  if (active) {
    // Transform has three floats in each 16-byte row; ignore padding bytes.
    for (size_t row = 0; row < 4; ++row) {
      changed |= std::memcmp(previous.data() + row * 16,
                             base + transformable + 72 + row * 16, 12) != 0;
    }
  }
  if (changed) {
    rex::ppc::Call<void>(ctx,base,sub_821F0300,transformable);
    base[transformable + 189] = 0;
  }
}

extern "C" REX_FUNC(sub_821F65C8) {
  if (HideRunComparisonDraw(base, ctx.r3.u32)) return;
  PrepareHudDraw(ctx, base);
  __imp__sub_821F65C8(ctx, base);
}

extern "C" REX_FUNC(sub_82226CD8) {
  if (HideRunComparisonDraw(base, ctx.r3.u32)) return;
  const auto header = ObjectBase(base, ctx.r3.u32);
  if (header && U32(base, header) == 0x82024C4C) {
    const auto name = U32(base, header + 32);
    // The background Flow can expose this group while panning between tabs.
    // Skip its draw in the portrait library without editing its Flow state.
    if (NameIs(base, name, "foreground.grp") && rb_blitz::input::PortraitLibraryActive()) return;
    if (NameIs(base, name, "powerup.grp"))
      rb_blitz::input::CaptureLanePowerup(ctx, base, U32(base, header + 36));
    if (NameIs(base, name, "tutorial_pane.grp") && InHud(base, header) &&
        rb_blitz::input::DrawTutorialPane(ctx, base, header, __imp__sub_82226CD8)) return;
#if defined(RB_BLITZ_IOS) || defined(RB_BLITZ_TOUCH_HUD)
    if (NameIs(base, name, "touch_pause.grp") && InHud(base, header) &&
        !rb_blitz::input::touch::ControlsVisible()) return;
#endif
  }
  PrepareHudDraw(ctx, base);
  __imp__sub_82226CD8(ctx, base);
}

extern "C" REX_FUNC(sub_823FF258) {
  // Observe the live provider write used by the native power-up manager
  // (8239139C), including thresholds below a full energy meter. No heap scan,
  // guest side call, or saved pointer survives a song unload.
  const uint32_t object = ctx.r3.u32, symbol = ctx.r4.u32, value = ctx.r5.u32;
  const bool readiness = HeapRange(object, 40) && HeapRange(value, 8) &&
      NameIs(base, symbol, "powerup_can_deploy") &&
      NameIs(base, U32(base, object + 32), "powerups_state.ep") &&
      (U32(base, value + 4) & 0x1F) == 0;
  const bool ready = readiness && U32(base, value) != 0;
  __imp__sub_823FF258(ctx, base);
  if (readiness) rb_blitz::input::touch::PublishPowerupReady(ready);
}
