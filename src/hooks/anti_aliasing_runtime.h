// SPDX-License-Identifier: GPL-2.0-only
#pragma once

#include <atomic>
#include <cstdint>
#include <optional>
#include <string>

#include <rex/gpu/graphics_anti_aliasing.h>

#include "settings/model.h"

namespace rb_blitz::settings {

namespace anti_aliasing_detail {
inline std::atomic<uint64_t> next_ticket{0};
inline std::atomic<uint64_t> queued_ticket{0};

inline std::optional<rex::gpu::AntiAliasingMode> ParseMode(const Value& value) {
  using Mode = rex::gpu::AntiAliasingMode;
  if (value.kind != ValueKind::kEnum) return std::nullopt;
  if (value.text == "none") return Mode::kNone;
  if (value.text == "native") return Mode::kNative2x;
  if (value.text == "fxaa") return Mode::kFxaa;
  if (value.text == "fxaa_extreme") return Mode::kFxaaExtreme;
  return std::nullopt;
}
}  // namespace anti_aliasing_detail

inline bool QueueAntiAliasing(const Value& value, std::string* error) {
  auto mode = anti_aliasing_detail::ParseMode(value);
  if (!mode) {
    if (error) *error = "unknown anti-aliasing mode";
    return false;
  }
  using Result = rex::gpu::AntiAliasingQueueResult;
  auto* graphics = REX_INTERFACE(rex::gpu::IGraphicsAntiAliasing);
  const uint64_t ticket = ++anti_aliasing_detail::next_ticket;
  const auto result = graphics ? graphics->QueueAntiAliasing(*mode, ticket) : Result::kUnavailable;
  if (result != Result::kQueued) {
    if (error) *error = result == Result::kNeedsRestart
        ? "switching Native (2x) changes the renderer's sample layout"
        : "the active renderer cannot change its swap post effect";
    return false;
  }
  anti_aliasing_detail::queued_ticket.store(ticket, std::memory_order_release);
  return true;
}

inline uint64_t RuntimeAntiAliasingTicket() {
  return anti_aliasing_detail::queued_ticket.load(std::memory_order_acquire);
}

using AntiAliasingReceipt = rex::gpu::AntiAliasingReceipt;

inline std::optional<AntiAliasingReceipt> PollAntiAliasingReceipt() {
  if (auto* graphics = REX_INTERFACE(rex::gpu::IGraphicsAntiAliasing)) {
    const auto receipt = graphics->GetAntiAliasingReceipt();
    if (receipt.ticket) return receipt;
  }
  return std::nullopt;
}

}  // namespace rb_blitz::settings
