// SPDX-License-Identifier: GPL-2.0-only
#include "hooks/note_precision.h"

#include <atomic>
#include <mutex>
#include <optional>

#include <rex/memory/endian.h>
#include <rex/ppc/context.h>
#include <rex/ppc/hook.h>

#include "settings/boot.h"
#include "settings/menu_payload.h"

REX_EXTERN(__imp__sub_823A45C8);

namespace rb_blitz::note_precision {
namespace {

enum class Mode { kLoose, kDefault, kPrecise };

std::optional<Mode> ParseMode(std::string_view token) {
  if (token == "loose") return Mode::kLoose;
  if (token == "default") return Mode::kDefault;
  if (token == "precise") return Mode::kPrecise;
  return std::nullopt;
}

std::mutex window_mutex;
std::optional<settings::NotePrecisionWindows> windows;
Mode requested_mode = Mode::kDefault;
uint64_t requested_revision = 0;
std::atomic<uint64_t> consumed_revision = 0;

void ApplyWindow(uint8_t* base, uint32_t config, uint32_t difficulty) {
  constexpr uint32_t kSlopWindowOffset = 0x4c;
  const std::lock_guard lock(window_mutex);
  if (!windows || !config || difficulty >= windows->default_ms.size()) return;

  float milliseconds = settings::NotePrecisionWindows::kLooseMs;
  if (requested_mode == Mode::kDefault) milliseconds = windows->default_ms[difficulty];
  if (requested_mode == Mode::kPrecise) milliseconds = windows->precise_ms[difficulty];
  rex::memory::store_and_swap<float>(base + config + kSlopWindowOffset, milliseconds);
  consumed_revision.store(requested_revision, std::memory_order_release);
}

}  // namespace

bool Configure(const std::vector<uint8_t>& source, std::string_view initial_mode, std::string* why) {
  settings::NotePrecisionWindows parsed;
  const auto mode = ParseMode(initial_mode);
  const bool ready = mode && settings::ReadNotePrecisionWindows(source, &parsed, why);
  if (!mode && why) *why = "invalid note precision mode";

  const std::lock_guard lock(window_mutex);
  windows.reset();
  if (ready) {
    windows = parsed;
    requested_mode = *mode;
  }
  requested_revision = 0;
  consumed_revision.store(0, std::memory_order_release);
  return ready;
}

bool Ready() {
  const std::lock_guard lock(window_mutex);
  return windows.has_value();
}

bool Queue(std::string_view token, uint64_t revision) {
  const auto mode = ParseMode(token);
  const std::lock_guard lock(window_mutex);
  if (!windows || !mode) return false;
  requested_mode = *mode;
  requested_revision = revision;
  return true;
}

void AcknowledgeFromGameplayPoll() {
  if (!consumed_revision.load(std::memory_order_acquire)) return;
  if (auto* boot = settings::boot::SettingsBoot::Current()) {
    const auto revision = consumed_revision.exchange(0, std::memory_order_acq_rel);
    if (revision) boot->AcknowledgeNextSongSetting(settings::SettingId::kNotePrecision, revision);
  }
}

}  // namespace rb_blitz::note_precision

REX_HOOK_RAW(sub_823A45C8) {
  // Beatmatcher construction loads per_difficulty/beatmatch/slop_window_ms into the
  // song's config. Set the window before the caller finishes creating the beatmatcher.
  const uint32_t config = ctx.r3.u32;
  const uint32_t difficulty = ctx.r4.u32;
  __imp__sub_823A45C8(ctx, base);
  rb_blitz::note_precision::ApplyWindow(base, config, difficulty);
}
