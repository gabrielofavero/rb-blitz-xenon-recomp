// SPDX-License-Identifier: BSD-3-Clause
// Default-on bounded measurements share one base-library clock, phase and budget.
#include <rex/diagnostics/compile_trace.h>
#include "base/core_settings.h"
#include <rex/settings_registry.h>
#include <rex/logging/log_category.h>
#include <cstdio>
#include <format>
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <mutex>

namespace rex {
DiagnosticsSettings& GetDiagnosticsSettings() {
  static DiagnosticsSettings& settings = []() -> DiagnosticsSettings& {
    static DiagnosticsSettings owner;
    if (auto registered = REX_SETTINGS().Register(owner); !registered) {
      std::fprintf(stderr, "diagnostic settings are not registered, %s\n",
                   registered.error().message.c_str());
    }
    return owner;
  }();
  return settings;
}
}  // namespace rex


namespace rex::diagnostics::compile_trace {
namespace {
constexpr size_t kPhases = size_t(Phase::kCount), kEvents = size_t(Event::kCount);
constexpr const char* kPhaseNames[] = {"boot",         "pre_a",       "post_a_loading", "menu",
                                       "song_loading", "active_song", "paused",         "unknown"};
constexpr const char* kEventNames[] = {"translation",     "guest_pipeline", "placeholder",
                                       "helper_graphics", "helper_compute", "compile_drain",
                                       "compile_wait",    "guest_frame",    "gpu_frame",
                                       "gpu_operation", "guest_work", "file_read", "gpu_idle", "present"};
struct Counter {
  uint64_t count = 0, failed = 0, total = 0, worst = 0;
  uint64_t over50 = 0, over100 = 0, over250 = 0, suppressed = 0;
};
std::mutex mutex;
std::array<std::array<Counter, kEvents>, kPhases> counters{};
std::array<uint64_t, kEvents> details{};
std::atomic<Phase> phase{Phase::kBoot};
uint32_t snapshots = 0, snapshot_budget_used = 0, transitions = 0;
// Each producer has its own last-frame timestamp (all guarded by mutex).
uint64_t last_guest = 0, last_gpu = 0;
Phase last_guest_phase = Phase::kBoot, last_gpu_phase = Phase::kBoot;
uint64_t last_snapshot = 0;

void SnapshotLocked(const char* reason) {
  if (snapshot_budget_used >= 256)
    return;
  ++snapshot_budget_used;
  ++snapshots;
  for (size_t p = 0; p < kPhases; ++p) {
    for (size_t e = 0; e < kEvents; ++e) {
      const auto& c = counters[p][e];
      if (!c.count)
        continue;
      REXLOG_INFO(
          "shader_trace: summary snapshot={} reason={} phase={} event={} count={} "
          "failed={} total_us={} max_us={} ge50={} ge100={} ge250={} suppressed={}",
          snapshots, reason, kPhaseNames[p], kEventNames[e], c.count, c.failed, c.total, c.worst,
          c.over50, c.over100, c.over250, c.suppressed);
    }
  }
}
// JSON quoting retains file names containing whitespace, quotes or control bytes.
// It runs only for details that actually fit the logging allowance.
std::string QuoteSite(const char* site) {
  std::string quoted = "\"";
  for (unsigned char c : std::string_view(site)) {
    if (c == '"' || c == '\\') quoted += '\\';
    if (c < 0x20) quoted += std::format("\\u{:04x}", unsigned(c));
    else quoted += char(c);
  }
  quoted += '"';
  return quoted;
}
void RecordLocked(Event event, Phase start_phase, const char* site, uint64_t key, uint64_t begin,
                  uint64_t end, bool success, uint64_t variant = 0) {
  auto e = size_t(event), p = size_t(start_phase);
  if (e >= kEvents || p >= kPhases || end < begin)
    return;
  auto& c = counters[p][e];
  const uint64_t us = end - begin;
  ++c.count;
  c.failed += !success;
  c.total += us;
  c.worst = std::max(c.worst, us);
  c.over50 += us >= 50000;
  c.over100 += us >= 100000;
  c.over250 += us >= 250000;
  const bool frame = event == Event::kGuestFrame || event == Event::kGpuFrame;
  const bool drain = event == Event::kCompileDrain;
  if ((frame && us < 50000) || (drain && us < 1000))
    return;
  // Keep collecting all counters after the detail budget is spent. Never log
  // every draw or every normal frame. Cross-phase operations retain both ends.
  if (details[e]++ < 2048) {
    REXLOG_INFO(
        "shader_trace: event={} phase={} end_phase={} site={} key={:016X} variant={:016X} "
        "begin_us={} end_us={} duration_us={} success={}",
        kEventNames[e], kPhaseNames[p], kPhaseNames[size_t(phase.load())], QuoteSite(site), key, variant,
        begin, end, us, success);
  } else {
    ++c.suppressed;
  }
}
}  // namespace
bool Enabled() {
  // The typed restart setting freezes its active value when the app starts, while
  // allowing a later SDK session to reset its own settings normally.
  return GetDiagnosticsSettings().shader_compile_trace.Get();
}
uint64_t Now() {
  return uint64_t(std::chrono::duration_cast<std::chrono::microseconds>(
                      std::chrono::steady_clock::now().time_since_epoch())
                      .count());
}
Phase CurrentPhase() {
  return phase.load(std::memory_order_relaxed);
}
void SetPhase(Phase value, const char* reason) {
  if (!Enabled() || size_t(value) >= kPhases)
    return;
  if (CurrentPhase() == value)
    return;
  std::lock_guard lock(mutex);
  auto before = phase.exchange(value);
  if (before == value)
    return;
  if (transitions++ < 512) {
    REXLOG_INFO("shader_trace: phase={} previous={} t_us={} reason={}", kPhaseNames[size_t(value)],
                kPhaseNames[size_t(before)], Now(), reason);
  }
  // Later songs retain diagnostic capacity. Identities and counters stay
  // cumulative; only the per-playback logging allowances renew.
  if (value == Phase::kActiveSong) {
    details.fill(0);
    snapshot_budget_used = 0;
  }
  SnapshotLocked("phase_change");
}
void Record(Event event, Phase start_phase, const char* site, uint64_t key, uint64_t begin,
            uint64_t end, bool success, uint64_t variant) {
  if (!Enabled())
    return;
  if (IsLongOperation(event) && (end < begin || end - begin < 50000))
    return;
  std::lock_guard lock(mutex);
  RecordLocked(event, start_phase, site, key, begin, end, success, variant);
}
void Frame(Event event) {
  if (!Enabled() || (event != Event::kGuestFrame && event != Event::kGpuFrame))
    return;
  const uint64_t now = Now();
  std::lock_guard lock(mutex);
  auto& last = event == Event::kGuestFrame ? last_guest : last_gpu;
  auto& previous = event == Event::kGuestFrame ? last_guest_phase : last_gpu_phase;
  const auto current = CurrentPhase();
  // A gap spanning a phase boundary is explicitly unknown rather than charged
  // wholly to gameplay. The endpoints still correlate with compilation details.
  if (last)
    RecordLocked(event, previous == current ? current : Phase::kUnknown, "swap", 0, last, now,
                 true);
  last = now;
  previous = current;
  if (now - last_snapshot >= 10000000) {
    last_snapshot = now;
    SnapshotLocked("periodic");
  }
}
void Snapshot(const char* reason) {
  if (!Enabled())
    return;
  std::lock_guard lock(mutex);
  SnapshotLocked(reason);
}
CounterSnapshot ReadCounter(Phase value, Event event) {
  std::lock_guard lock(mutex);
  if (size_t(value) >= kPhases || size_t(event) >= kEvents)
    return {};
  const auto& c = counters[size_t(value)][size_t(event)];
  return {c.count, c.failed, c.total, c.worst, c.over50, c.over100, c.over250, c.suppressed};
}
}  // namespace rex::diagnostics::compile_trace
