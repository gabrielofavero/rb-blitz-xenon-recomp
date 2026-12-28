#pragma once

#include <rex/hid/pad.h>
#include <rex/module.h>
#include <rex/result.h>
#include <rex/utility.h>

namespace rex::hid {

/** Distinct physical controls outside the Xbox pad layout. Bit order is misc1, misc2,
 * touchpad, left paddle 1/2, right paddle 1/2. */
struct ExtraButtonState {
  u8 available = 0;
  u8 held = 0;
};

/** Optional title input transformations, owned by the HID module. */
REX_DECLARE_INTERFACE(ITitleInput, 1)
  /**
   * Replaces the merged pad transformation before packet accounting and UI suppression.
   * Calls are serialized with input polling. The callback may read physical pads through
   * this interface. Its guard removes it and waits for a poll in progress; the guard must
   * not outlive the input system. Replacing a callback retires the earlier guard.
   */
  [[nodiscard]] virtual ScopeGuard SetStateFilter(MoveOnlyFunction<void(u32, PadState&)> fn) = 0;
  /**
   * Merges physical pads only, deduplicated in driver priority order, before deadzones and
   * title transformations. No pad returns kNotFound. Host UI reads bypass UI suppression;
   * ordinary reads are neutral while unfocused or blocked. Any thread.
   */
  [[nodiscard]] virtual Result<PadState> GetPhysicalState(bool for_host_ui = false) = 0;
  /** Whether a host modal currently suppresses guest pad input. Any thread. */
  virtual bool IsUIBlocked() const = 0;
  [[nodiscard]] virtual ExtraButtonState GetPhysicalExtraButtons(bool for_host_ui = false) = 0;
};

}  // namespace rex::hid
