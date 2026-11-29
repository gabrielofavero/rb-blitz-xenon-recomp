// SPDX-License-Identifier: GPL-2.0-only
#pragma once

#include "settings/runtime_settings.h"

namespace rb_blitz::settings {
inline bool SongManagementSearchIncludesHidden() {
  return title::hidden_songs_in_search.Get();
}
}  // namespace rb_blitz::settings
