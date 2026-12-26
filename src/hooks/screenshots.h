// SPDX-License-Identifier: GPL-2.0-only
#pragma once
namespace rex::kernel { class TitleRuntime; }
namespace rb_blitz::screenshots {
void Configure(rex::kernel::TitleRuntime* runtime);
#if defined(_WIN32) && !defined(RB_BLITZ_XBOX_UWP)
void PollCaptureProbe();
#endif
}
