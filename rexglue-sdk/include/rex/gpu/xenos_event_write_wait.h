// SPDX-License-Identifier: BSD-3-Clause
#pragma once

#include <chrono>

#include <rex/platform.h>
#include <rex/types.h>

namespace rex::gpu {

enum class XenosEventWriteWaitResult { kUnsupported, kAlreadyChanged, kSignaled, kTimeout };

// Enable this optional observer during application configuration, before any
// guest or command processor threads can publish or wait for an event write.
REX_API void EnableXenosEventWriteWaits();

// Wait for an exact guest word to change. A timed-out waiter must run the
// original guest poll again so guest CPU writes and watchdogs still progress.
REX_API XenosEventWriteWaitResult WaitForXenosEventWrite(
    u32 physical_address, const be_u32& observed_word, u32 previous,
    std::chrono::milliseconds timeout = std::chrono::milliseconds(1));

// Publish after the event packet's release store succeeds. The address excludes
// the packet's endian bits. The receipt counts only matching registered waits.
REX_API bool NotifyXenosEventWrite(u32 physical_address);

}  // namespace rex::gpu
