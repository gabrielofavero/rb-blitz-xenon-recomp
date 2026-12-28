#pragma once
#include <rex/module.h>

namespace rex::ui {
/** Services only the framework overlay frame requests during synchronous startup.
 * Normal posted tasks, input and application lifecycle callbacks remain queued for RunFrame.
 */
REX_DECLARE_INTERFACE(IStartupPaint, 1)
  /** UI thread only. Returns false before start, after stop or during recursive pumping. */
  [[nodiscard]] virtual bool PumpStartupPaint() = 0;
};
}  // namespace rex::ui
