// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include <functional>
#include <memory>
#include "input/touch_gestures.h"
namespace rex::ui { class IDialog; class IUISystem; }

namespace rb_blitz::input::touch {
bool PreviewEnabled();
Actions SampleGameplay(bool active);
void CancelGameplay();
std::vector<GameplayEvent> DrainGameplay();
void PublishCalibrationTarget(uint32_t target);
std::vector<uint64_t> DrainCalibrationTaps(uint32_t target);
bool ConsumeMouse(bool is_touch, Phase phase, bool gameplay);
// Physical mouse coordinates normalized to the presented guest frame.
bool ConsumeLanePointer(Phase phase, float guest_x, float guest_y);
bool LanePowerupAvailable();
// Input uses the last presented geometry, while the draw uses the geometry of
// its guest frame. Both use the same safe-area layout calculation.
Layout CurrentLayout();
Layout GuestLayout();
bool ControlsVisible();
bool TouchInputActive();
bool MotionAvailable();
bool ButtonsEnabled();
// Published by the guest's powerup_can_deploy property setter, not its help timer.
void PublishPowerupReady(bool ready);
bool PowerupReady();
// Normalized guest bounds from the native lane icon's current draw.
// Empty bounds mark a native draw whose mesh could not be projected.
void PublishLanePowerup(Rect rect);
std::unique_ptr<rex::ui::IDialog> CreateControls(rex::ui::IUISystem& ui);
}  // namespace rb_blitz::input::touch
