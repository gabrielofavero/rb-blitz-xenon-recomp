// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include <functional>
namespace rex::kernel { class TitleRuntime; }
namespace rb_blitz::fs { class MenuArchiveCache; }
namespace rb_blitz::settings {
bool InstallMenuPayload(rex::kernel::TitleRuntime* runtime, fs::MenuArchiveCache& cache,
                        bool settings_restart_boot, const std::function<void()>& pump_startup_window);
}
