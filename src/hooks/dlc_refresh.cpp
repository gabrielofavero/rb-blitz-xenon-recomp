// SPDX-License-Identifier: GPL-2.0-only
// The guest's native content discovery route. An uncached first boot scans the
// flat library here; later visits refresh it before enumerators snapshot it.
#include "hooks/dlc_refresh.h"

#include <atomic>
#include <cstdint>
#include <optional>
#include <set>
#include <utility>
#include <vector>

#include <rex/ppc/hook.h>
#include <rex/logging/log_category.h>
#include <rex/types.h>

#include "diag/dlc_timing.h"
#include "hooks/dlc.h"
#include "graphics/preparation_loading.h"
#include "library/song_management.h"
#include "store/store_download_service.h"

REX_EXTERN(__imp__sub_822CA460);
REX_EXTERN(__imp__sub_822CB618);
REX_EXTERN(__imp__sub_824B5F68);

namespace {
using rb_blitz::store::PendingDownload;
namespace timing = rb_blitz::diag::dlc_timing;

std::atomic<bool> g_seen_discovery{false};
thread_local bool g_state28_started = false;
thread_local std::optional<timing::Clock::time_point> g_gate_start;
thread_local std::optional<timing::Clock::time_point> g_catalog_wait_start;
thread_local std::optional<std::vector<PendingDownload>> g_download_intent;
thread_local std::vector<PendingDownload> g_discovery_candidates;
thread_local std::uint64_t g_enumerating_deletion = 0;
thread_local std::vector<std::uint64_t> g_enumerating_downloads;

uint32_t Be32(const uint8_t* p) {
  return (uint32_t(p[0]) << 24) | (uint32_t(p[1]) << 16) | (uint32_t(p[2]) << 8) | uint32_t(p[3]);
}

void ClearDiscoveryStart() {
  g_state28_started = false;
  g_gate_start.reset();
  g_discovery_candidates.clear();
}

void PollAuthoredPanel(const PPCContext& ctx, uint8_t* base, uint32_t panel) {
  // ServerConnectPanel's native poll omits UIPanel::Poll, which dispatches the
  // authored progress and graphics poll and updates the directory's Flow.
  PPCContext call = ctx;
  call.r1.u32 -= 256;
  call.r3.u32 = panel;
  __imp__sub_824B5F68(call, base);
}

void ObserveDiscoveryStart(bool enumerating) {
  if (!enumerating) {
    ClearDiscoveryStart();
    return;
  }
  if (g_state28_started) return;
  g_state28_started = true;
  if (timing::Enabled()) {
    g_gate_start = timing::Clock::now();
    REXLOG_INFO("dlc_timing: gate_started");
  }
  g_enumerating_deletion = 0;
  g_enumerating_downloads.clear();
  const bool store_discovery = g_download_intent.has_value();
  g_discovery_candidates = g_download_intent ? std::move(*g_download_intent) :
                                              rb_blitz::store::PendingDownloads();
  g_download_intent.reset();
  if (g_seen_discovery.exchange(true)) {
    // The first pass may still be waiting for its initial header scan. Later
    // passes refresh the host list before creating aggregate enumerators.
    rb_blitz::dlc::RefreshConfigured(!store_discovery);
  }
}

void CaptureEnumeration() {
  g_enumerating_deletion = rb_blitz::dlc::DeletionRevisionForDiscovery();
  g_enumerating_downloads.clear();
  if (g_discovery_candidates.empty()) return;
  std::set<std::filesystem::path> published;
  for (const auto& path : rb_blitz::dlc::LibraryPackagePaths())
    published.insert(path.lexically_normal());
  for (const auto& job : g_discovery_candidates) {
    if (!published.contains(job.path.lexically_normal())) continue;
    const auto package = rb_blitz::library::FindCataloguedPackage(job.path);
    if (package && !package->songs.empty()) g_enumerating_downloads.push_back(job.id);
  }
}

void StartEnumeration() {
  CaptureEnumeration();
  g_catalog_wait_start.reset();
  REXLOG_INFO("dlc: native discovery started; catalog_ready={}",
              rb_blitz::library::CatalogReady());
  if (const auto started = std::exchange(g_gate_start, std::nullopt)) {
    REXLOG_INFO("dlc_timing: gate_ready elapsed_ms={:.3f}",
                timing::Milliseconds(timing::Clock::now() - *started));
  }
}
}  // namespace

namespace rb_blitz::dlc {
void CaptureDownloadDiscoveryIntent() {
  g_download_intent = store::PendingDownloads();
}

void ClearDownloadDiscoveryIntent() {
  g_download_intent.reset();
  ClearDiscoveryStart();
  g_catalog_wait_start.reset();
}
}  // namespace rb_blitz::dlc

// Native state 28 is kServerConnectPanel_StartEnumeratingContent (+56).
// Its advance at 0x822CA754 calls ContentMgr::Refresh through vtable +100,
// creating enumerators that snapshot the host library, then sets state 29.
// Defer that one side effect until the worker result is published. The rest of
// the UI keeps polling/drawing; no guest stack or panel pointer is retained.
extern "C" REX_FUNC(sub_822CA460) {
  const bool enumerating = Be32(base + ctx.r3.u32 + 56) == 28;
  ObserveDiscoveryStart(enumerating);
  if (enumerating && !rb_blitz::dlc::RefreshReadyForDiscovery(!g_discovery_candidates.empty())) {
    REXLOG_INFO("dlc: discovery is waiting for the library scan; yielding to the next frame");
    return;
  }
  if (enumerating) StartEnumeration();
  __imp__sub_822CA460(ctx, base);
}
extern "C" REX_FUNC(sub_822CB618) {
  const uint32_t panel = ctx.r3.u32;
  const bool enumerating = Be32(base + panel + 56) == 28;
  ObserveDiscoveryStart(enumerating);
  // Retail has no poll branch for state 28: advance normally runs synchronously
  // from set_state. Retry it here, only while this very panel is still in 28.
  // Leaving/unloading the screen therefore cancels the continuation naturally.
  if (enumerating && rb_blitz::dlc::RefreshReadyForDiscovery(!g_discovery_candidates.empty())) {
    // Resume as this frame's native operation on the live guest context. A
    // CallFrame copies only r1/r13/FPSCR: its uninitialized nonvolatile registers
    // and LR must not enter this native continuation or its callbacks. Returning
    // here also avoids polling the state we just entered in the same frame.
    REXLOG_INFO("dlc: the fresh library is ready; resuming native discovery");
    StartEnumeration();
    __imp__sub_822CA460(ctx, base);
    return;
  }
  // P6: exactly the content-ready predicate the native state-29 poll uses,
  // after the required save/global-options sequence. Enumeration totals are
  // insufficient. Latch before native advance can reenter R3's continuation.
  rb_blitz::graphics::ObserveContentLoading(base,panel);
  const bool content_ready = Be32(base + panel + 56) == 29 &&
                             rb_blitz::dlc::NativeContentEnumerationReady(base);
  if (content_ready && !rb_blitz::dlc::DiscoveryCatalogReady()) {
    // Ordinary discovery can enumerate and mount while the worker runs. Wait
    // here before the guest can open a library or store with unfinished data.
    if (!g_catalog_wait_start) {
      g_catalog_wait_start = timing::Clock::now();
      REXLOG_INFO("dlc: native content is ready; waiting for the song catalog");
    }
    PollAuthoredPanel(ctx, base, panel);
    return;
  }
  if (content_ready && g_catalog_wait_start) {
    REXLOG_INFO("dlc: song catalog ready after native content; wait_ms={:.3f}",
                timing::Milliseconds(timing::Clock::now() - *g_catalog_wait_start));
    g_catalog_wait_start.reset();
  }
  const bool finish = content_ready &&
                      (g_enumerating_deletion || !g_enumerating_downloads.empty());
  __imp__sub_822CB618(ctx, base);
  if (finish && Be32(base + panel + 56) != 29) {
    rb_blitz::dlc::CompleteDeletionDiscovery(g_enumerating_deletion);
    g_enumerating_deletion = 0;
    if (!g_enumerating_downloads.empty()) {
      rb_blitz::store::AcknowledgeDownloads(g_enumerating_downloads);
      g_enumerating_downloads.clear();
    }
  }
  rb_blitz::graphics::PollLoading();
  const auto state = Be32(base + panel + 56);
  if (state == 28 || state == 29 || rb_blitz::graphics::GraphicsLoadingPending())
    PollAuthoredPanel(ctx, base, panel);
}
