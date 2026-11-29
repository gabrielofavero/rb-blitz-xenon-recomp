// SPDX-License-Identifier: GPL-2.0-only
// rb_blitz - ReXGlue Recompiled Project
//
// Gameplay diagnostics share the controller hooks in src/hooks/gameplay_input.cpp.
// A guest address can have only one hook, so the controller lifetime, poll, and
// press/release hooks call these functions inside their production definitions.

#pragma once

#include <cstdint>

#include <rex/ppc/context.h>

namespace rb_blitz::diag::gameplay_probe {

// The factory returned a controller. Kept so the probe's fixtures and its tick can address the
// object the native preset is using.
void ControllerCreated(uint32_t controller, uint32_t config, uint32_t vtable);

// The controller is being destroyed; the probe forgets it. Called before the original runs.
void ControllerDestroyed(uint32_t controller);

// One live per-frame visit (`sub_82443A30`) with the probe's own tick counter. Drives the
// input experiments and the opt-in power-up action for an isolated shader run.
void Frame(PPCContext& ctx, uint8_t* base, uint32_t controller, int tick);

// The action boundary saw a native press/release. Logs it and answers whether the probe's
// `probe_gameplay_block_dispatch` asks for it to be suppressed.
bool PressBoundary(PPCContext& ctx, uint8_t* base);
bool ReleaseBoundary(PPCContext& ctx, uint8_t* base);

}  // namespace rb_blitz::diag::gameplay_probe
