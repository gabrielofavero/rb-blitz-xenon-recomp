// SPDX-License-Identifier: BSD-3-Clause
#pragma once

#include <rex/module.h>
#include <rex/result.h>
#include <rex/types.h>

namespace rex::xam {

/** The signed-in identity of the attached title, copied by value.
 * Calls are serialized with title attach/detach. The service exists while the
 * XAM module is connected; identity is available only while a title is attached.
 */
REX_DECLARE_INTERFACE(IXAMUserIdentity, 1)
  /** Returns the profile's XUID, or kNotFound before attach and after detach. */
  [[nodiscard]] virtual Result<u64> GetUserXUID() const = 0;
};

}  // namespace rex::xam
