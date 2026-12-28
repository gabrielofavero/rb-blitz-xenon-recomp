#pragma once
#include <rex/module.h>
#include <rex/result.h>
#include <rex/types.h>

namespace rex::xam {
/** Immutable counts of the exact aggregate content snapshot handed to the title. */
REX_DECLARE_INTERFACE(IContentEnumerationInfo, 1)
  /**
   * Returns the original total, unchanged as batches are consumed. Invalid, closed, and
   * non-aggregate handles return kNotFound. Valid only while a title is attached.
   */
  [[nodiscard]] virtual Result<u64> GetAggregateItemCount(u32 handle) const = 0;
};
}  // namespace rex::xam
