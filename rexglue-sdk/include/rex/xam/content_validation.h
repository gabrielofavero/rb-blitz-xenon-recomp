// SPDX-License-Identifier: BSD-3-Clause
#pragma once

#include <rex/filesystem/mount_validation.h>
#include <rex/module.h>
#include <rex/result.h>

namespace rex::xam {

/** Optional title-owned validation for primary and external content packages.
 * A fresh title has no validator. Calls must be serialized with title attach/detach.
 */
REX_DECLARE_INTERFACE(IContentValidation, 1)
  /** Replaces the callback for subsequent opens and creates; empty removes it.
   * Validation reads the exact provider before any mount or guest link is published.
   * An open in progress retains its callback snapshot. Returns kNotFound without a title.
   */
  [[nodiscard]] virtual Result<void> SetContentValidator(filesystem::MountValidator validator) = 0;
};

}  // namespace rex::xam
