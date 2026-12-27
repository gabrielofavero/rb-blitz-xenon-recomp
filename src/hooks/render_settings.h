// SPDX-License-Identifier: GPL-2.0-only
#pragma once

#include <cstdint>
#include <map>
#include <string>
#include "settings/mobile_render_budget.h"
#include "settings/mobile_render_scale_policy.h"
#include "settings/model.h"

struct PPCContext;

namespace rb_blitz::settings {
// The guest's own screen size, set by the host before the guest starts.
//
// Two facts measured on the pinned retail image decide the shape of this seam
// (docs/settings/graphics.md (part 1, resolution), docs/settings/graphics.md (part 3, custom resolutions)):
//
//   * `sub_823F3698` chooses the height itself - 720, or 540 when bit 0 of its own +796 is
//     set - and then *derives* the width from that height, as `height * 16 / 9` or
//     `height * 4 / 3`. The aspect is therefore not a parameter the title has: a width that
//     is not 16:9 (or 4:3) of the height only exists if the host puts it there.
//   * The frame the title allocates, and the layout it builds on top of it, both come out of
//     that one function, so the values have to be in registers while it runs - poking the
//     fields afterwards does not move the frame (measured, P2).
//
// `SetBootRenderFrame` is the product seam: the boot computes the guest size for the
// requested render size and hands it over once, before the title builds its screen object.
// Both values are plain atomics the hooks read; nothing here touches the cvar registry, the
// store or a file, because the hooks run on the guest thread.
//
// A width of 0 means "the guest derives it" - the shipping behaviour for the 16:9 sizes, and
// the reason the mechanism can be added without changing an existing boot.
void SetBootRenderFrame(uint32_t width, uint32_t height);
void SetBootRenderHeight(uint32_t height);
uint32_t BootRenderWidth();
uint32_t BootRenderHeight();
// The visible portrait frame; zero outside portrait mode. Compact routes render it directly.
void ConfigureOrientations(bool interface_portrait, bool gameplay_portrait);
void SetDesktopOrientationRouteReady(bool ready);
bool DesktopOrientationRouteReady();
bool InterfacePortraitEnabled();
bool AuthoredInterfacePortraitEnabled();
bool GameplayPortraitEnabled();
void SetBootPortraitFrame(uint32_t width, uint32_t height);
uint32_t BootPortraitWidth();
uint32_t BootPortraitHeight();
uint32_t GameplayPortraitWidth();
uint32_t GameplayPortraitHeight();
// A compact portrait target retains the original landscape camera's vertical
// coverage, with a narrower native projection and no presenter-side crop.
float PortraitRenderTargetProjectionScale();
bool CompactPortraitRenderTargetActive();
void RefreshPortraitRenderTargetCamera(PPCContext& ctx, uint8_t* base, uint32_t camera);

// The other half of a non-16:9 frame: the space the title lays its UI out in.
//
// The title does not derive that space from the frame. Two 9/16 floats in its own image (guest
// 0x8201E4CC and 0x8201E4D0, the literal pool of the screen-space mapping) are what maps a layout
// x into the 16:9-shaped space, so a wider frame is drawn *stretched* into it. Measured
// 2026-10-12, one boot each way, frame 1680x720: with the pair left alone a UI disc came out
// 1.381x as wide as it is tall (58x42 capture pixels) - exactly the 1680/1280 the frame grew by -
// and with the pair at 1/2.3333 the same disc is round (44x42, the 16:9 reference's 44x42).
//
// Profiles keep the boot-selected aspect across live resolution changes. Force
// 16:9 changes that aspect on restart, before scenes build their projections.
// Legacy frame overrides still derive the ratio from their active dimensions.
void WriteGuestLayoutAspect(uint8_t* base);
void ConfigureResolutionProfiles(DisplayMode native, int draw_scale, bool mobile,
                                 const std::map<SettingId, Value>& values, bool device,
                                 MobileRenderScaleMode mode, MobileModeCeiling ceiling,
                                 bool native_msaa, bool d3d12);
DisplayMode CurrentInternalRenderSize();
#if defined(RB_BLITZ_IOS) || defined(RB_BLITZ_ANDROID) || defined(RB_BLITZ_XBOX_UWP)
bool ApplyMobileGraphicsMode(MobileRenderScaleMode mode, std::string* error);
MobileRenderScaleMode CurrentMobileGraphicsMode();
#else
bool ApplyDesktopGraphicsMode(MobileRenderScaleMode mode, std::string* error);
#endif
bool QueueResolutionProfile(SettingId id, const Value& value, std::string* error);
bool QueueDesktopDisplaySetting(SettingId id, const Value& value, DisplayMode basis,
                                const std::map<SettingId, Value>& profiles, std::string* error);
void UpdateResolutionProfile(PPCContext& ctx, uint8_t* base, uint32_t renderer);
}
