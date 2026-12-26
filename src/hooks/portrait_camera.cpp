// SPDX-License-Identifier: GPL-2.0-only
#include "hooks/render_settings.h"
#include "hooks/startup_splasher.h"
#include "settings/portrait_render_target.h"
#include "ui/portrait_viewport.h"

#include <algorithm>
#include <cmath>
#include <mutex>
#include <unordered_map>
#include <rex/logging/log_category.h>
#include <rex/memory/endian.h>
#include <rex/ppc/call.h>
#include <rex/ppc/hook.h>
#include <rex/utility.h>

REX_EXTERN(__imp__sub_82191980);  // Splasher: draw the current startup logo.
REX_EXTERN(__imp__sub_821FF728);  // RndCam: rebuild projection and inverse.
REX_EXTERN(__imp__sub_821FFBC8);  // RndCam: select the current camera.
REX_EXTERN(sub_821FF8E8);        // Rebuild world/screen matrices from projection.
REX_EXTERN(sub_821FF728);
REX_EXTERN(__imp__sub_821FFD30);  // RndCam destructor, virtual object view +900.
REX_EXTERN(sub_821FFBC8);
REX_EXTERN(__imp__sub_8238A258);  // Game::Draw, draws the venue followed by the HUD.
REX_EXTERN(__imp__sub_82392318);  // Draw the gameplay venue directory.
REX_EXTERN(sub_8240B9E8);         // TaskMgr clock used by Game::Poll.

namespace {
struct ProjectionFit {
  float x = 1.f, z = 1.f;
  bool operator==(const ProjectionFit&) const = default;
};
struct FinaleZoom {
  const uint8_t* base = nullptr;
  uint32_t player = 0;
  float start_seconds = 0.f;
  float progress = 0.f;
};
constexpr uint32_t kTaskManager = 0x8298C1C0;
constexpr float kFinaleZoomSeconds = .6f;
constexpr float kFinaleMagnification = 1.78f;
std::mutex camera_mutex;
std::unordered_map<uint32_t, ProjectionFit> camera_fits;
thread_local uint32_t startup_logo_camera = 0;
thread_local bool ultimate_logo = false;
thread_local FinaleZoom finale_zoom;
thread_local float game_zoom_progress = 0.f;
thread_local float venue_zoom_progress = 0.f;

float UpdateFinaleZoom(PPCContext& ctx, uint8_t* base, uint32_t player) {
  // Player +289 latches when sub_82398978 sends end_song to the finale flows.
  // The player clears it when starting a song, including quick restarts.
  if (!player || !base[player + 289]) {
    finale_zoom = {};
    return 0.f;
  }
  const bool new_finale = finale_zoom.base != base || finale_zoom.player != player;
  if (!new_finale && finale_zoom.progress == 1.f) return 1.f;
  const float seconds = rex::ppc::Call<float>(ctx, base, sub_8240B9E8, kTaskManager, 1u);
  if (!std::isfinite(seconds)) return new_finale ? 0.f : finale_zoom.progress;
  if (new_finale) finale_zoom = {base, player, seconds, 0.f};
  const float fraction = std::clamp((seconds - finale_zoom.start_seconds) / kFinaleZoomSeconds,
                                    0.f, 1.f);
  const float eased = fraction * fraction * (3.f - 2.f * fraction);
  finale_zoom.progress = std::max(finale_zoom.progress, eased);
  return finale_zoom.progress;
}

bool IsUltimateLogo(uint8_t* base, uint32_t splasher) {
  if (!rb_blitz::hooks::startup_splasher::ultimate_logo_playlist_installed) return false;
  const auto load = [base](uint32_t address) {
    return rex::memory::load_and_swap<uint32_t>(base + address);
  };
  // Advance removes the old head before loading the next entry. The installed
  // two-logo playlist ends with Ultimate Mods in the replacement rating scene.
  const uint32_t sentinel = splasher + 184;
  const uint32_t head = load(sentinel);
  return head && head != sentinel && load(head) == sentinel &&
         load(head + 8) == load(splasher + 72);
}

ProjectionFit CameraFit(uint8_t* base, uint32_t camera) {
  if (!base || !camera) return {};
  const auto word = [&](uint32_t offset) {
    return rex::memory::load_and_swap<uint32_t>(base + camera + offset);
  };
  const auto number = [&](uint32_t offset) {
    return rex::memory::load_and_swap<float>(base + camera + offset);
  };
  if (!rb_blitz::settings::PortraitTargetCameraEligible(
          word(756), number(728), number(732), number(736), number(740))) return {};
  const float crop = rb_blitz::settings::PortraitRenderTargetProjectionScale();
  // The compact projection normally preserves vertical coverage and crops X.
  // Scale that projected image uniformly to fit the entire native logo scene
  // inside the portrait width. Its black background supplies the letterbox.
  if (startup_logo_camera == camera && crop > 1.f && rb_blitz::ui::DynamicViewportLayoutActive()) {
    const float zoom = ultimate_logo ? 1.5f : .85f;
    return {zoom, zoom / crop};
  }
  if (venue_zoom_progress > 0.f && crop > 1.f && number(712) > 0.f) {
    // Keep the finish marquee prominent while easing out from gameplay.
    // Wide portrait views can start closer to the final framing.
    const float finish = std::min(crop, kFinaleMagnification);
    const float x = finish * std::pow(crop / finish, 1.f - venue_zoom_progress);
    return {x, x / crop};
  }
  return {crop, 1.f};
}
}  // namespace

REX_HOOK_RAW(sub_82191980) {
  // The splasher selects this camera just before drawing its current RndDir.
  // Limit the fit to that camera on the splasher's render thread.
  const auto splasher = ctx.r3.u32;
  const auto previous_camera = startup_logo_camera;
  const auto previous_ultimate = ultimate_logo;
  startup_logo_camera = rex::memory::load_and_swap<uint32_t>(base + splasher + 76);
  ultimate_logo = IsUltimateLogo(base, splasher);
  rex::ScopeGuard restore([&] {
    startup_logo_camera = previous_camera;
    ultimate_logo = previous_ultimate;
  });
  __imp__sub_82191980(ctx, base);
}

REX_HOOK_RAW(sub_8238A258) {
  const auto player = rex::memory::load_and_swap<uint32_t>(base + ctx.r3.u32 + 224);
  const float previous = game_zoom_progress;
  game_zoom_progress = UpdateFinaleZoom(ctx, base, player);
  rex::ScopeGuard restore([&] { game_zoom_progress = previous; });
  __imp__sub_8238A258(ctx, base);
}

REX_HOOK_RAW(sub_82392318) {
  // World and track cameras are selected inside the venue draw. The separate
  // HUD draw that follows uses the regular portrait projection.
  const float previous = venue_zoom_progress;
  venue_zoom_progress = game_zoom_progress;
  rex::ScopeGuard restore([&] { venue_zoom_progress = previous; });
  __imp__sub_82392318(ctx, base);
}

void rb_blitz::settings::RefreshPortraitRenderTargetCamera(
    PPCContext& ctx, uint8_t* base, uint32_t camera) {
  if (base && camera) rex::ppc::Call<void>(ctx, base, sub_821FFBC8, camera);
}

REX_HOOK_RAW(sub_821FF728) {
  const auto camera = ctx.r3.u32;
  __imp__sub_821FF728(ctx, base);
  if (!base || !camera) return;
  const auto fit = CameraFit(base, camera);
  const auto scale_axis = [&](float scale, uint32_t projection, uint32_t inverse,
                              uint32_t first_plane, size_t axis) {
    if (scale == 1.f) return;
    const auto scale_field = [&](uint32_t offset, float factor) {
      auto* field = base + camera + offset;
      rex::memory::store_and_swap<float>(field, rex::memory::load_and_swap<float>(field) * factor);
    };
    scale_field(projection, scale);
    scale_field(inverse, 1.f / scale);
    for (const uint32_t offset : {first_plane, first_plane + 16}) {
      std::array<float, 4> plane;
      for (size_t i = 0; i < plane.size(); ++i)
        plane[i] = rex::memory::load_and_swap<float>(base + camera + offset + i * 4);
      plane = rb_blitz::settings::ScaleCameraPlane(plane, scale, axis);
      for (size_t i = 0; i < plane.size(); ++i)
        rex::memory::store_and_swap<float>(base + camera + offset + i * 4, plane[i]);
    }
  };
  if (fit != ProjectionFit{}) {
    scale_axis(fit.x, 256, 320, 544, 0);
    scale_axis(fit.z, 292, 344, 576, 2);
    rex::ppc::Call<void>(ctx, base, sub_821FF8E8, camera);
  }
  bool changed;
  {
    std::lock_guard lock(camera_mutex);
    if (fit == ProjectionFit{}) {
      changed = camera_fits.erase(camera) != 0;
    } else {
      const auto [it, inserted] = camera_fits.try_emplace(camera, fit);
      changed = inserted || it->second != fit;
      if (!inserted && changed) it->second = fit;
    }
  }
  if (changed && (venue_zoom_progress == 0.f || venue_zoom_progress == 1.f))
    REXLOG_DEBUG("portrait: camera {:08X} projection scale X={}, Z={}", camera, fit.x, fit.z);
}

REX_HOOK_RAW(sub_821FFBC8) {
  const auto camera = ctx.r3.u32;
  const auto desired = CameraFit(base, camera);
  ProjectionFit applied;
  {
    std::lock_guard lock(camera_mutex);
    if (const auto it = camera_fits.find(camera); it != camera_fits.end()) applied = it->second;
  }
  if (camera && desired != applied) {
    // Native camera selection otherwise reuses projections after resolution
    // changes. Reconstruct from authored values before applying the new crop;
    // this also restores existing cameras on return to landscape/gameplay.
    rex::ppc::Call<void>(ctx, base, sub_821FF728, camera);
  }
  __imp__sub_821FFBC8(ctx, base);
}

REX_HOOK_RAW(sub_821FFD30) {
  // Native destruction compares this same -900 view with RndCam::sCurrent.
  // Retire host metadata before the guest can reuse the camera's address.
  if (ctx.r3.u32 >= 900) {
    std::lock_guard lock(camera_mutex);
    camera_fits.erase(ctx.r3.u32 - 900);
  }
  __imp__sub_821FFD30(ctx, base);
}
