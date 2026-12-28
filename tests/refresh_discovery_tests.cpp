// SPDX-License-Identifier: GPL-2.0-only
// Exercise the production native hooks; the scan and retail callees are stand-ins.
#include "check.h"
#include "hooks/dlc.h"
#include "hooks/dlc_refresh.h"
#include "graphics/preparation_loading.h"
#include "library/song_management.h"
#include "store/store_download_service.h"
#include <array>
#include <rex/ppc/hook.h>
#include <rex/memory/endian.h>

REX_EXTERN(sub_822CA460);
REX_EXTERN(sub_822CB618);

namespace {
constexpr uint32_t kPanel = 64;
constexpr uint32_t kStack = 0x10000;
bool ready = false;
bool catalog_ready = true;
bool enumeration_needs_catalog = false;
bool content_ready = false;
bool advance_after_poll = false;
uint64_t deletion_revision = 0;
uint64_t completed_deletion = 0;
unsigned advances = 0, polls = 0, readiness_checks = 0, rescans = 0;
unsigned authored_polls = 0;
bool last_rescan_deep = false;
std::vector<rb_blitz::store::PendingDownload> pending_downloads;
std::vector<std::filesystem::path> published_downloads;
std::vector<uint64_t> acknowledged_downloads;

void State(uint8_t* base, uint32_t state) {
  rex::memory::store_and_swap<uint32_t>(base + kPanel + 56, state);
}
}  // namespace

namespace rb_blitz::dlc {
bool RefreshArmed() { return false; }
void RefreshConfigured(bool deep) {
  ++rescans;
  last_rescan_deep = deep;
}
void PublishPendingRefresh() {}
bool RefreshReadyForDiscovery(bool needs_install_catalog) {
  ++readiness_checks;
  enumeration_needs_catalog = needs_install_catalog;
  return ready && (!needs_install_catalog || catalog_ready);
}
bool DiscoveryCatalogReady() { return catalog_ready; }
uint64_t DeletionRevisionForDiscovery() { return deletion_revision; }
bool NativeContentEnumerationReady(const uint8_t*) { return content_ready; }
void CompleteDeletionDiscovery(uint64_t revision) { completed_deletion = revision; }
std::vector<std::filesystem::path> LibraryPackagePaths() { return published_downloads; }
}  // namespace rb_blitz::dlc

namespace rb_blitz::library {
bool CatalogReady() { return catalog_ready; }
std::shared_ptr<const Package> FindCataloguedPackage(const std::filesystem::path& path) {
  if (path.filename() == "invalid.con") return {};
  auto package = std::make_shared<Package>();
  package->songs.emplace_back();
  return package;
}
}  // namespace rb_blitz::library

namespace rb_blitz::store {
std::vector<PendingDownload> PendingDownloads() { return pending_downloads; }
void AcknowledgeDownloads(const std::vector<uint64_t>& ids) { acknowledged_downloads = ids; }
}

namespace rb_blitz::graphics {
void ObserveContentLoading(uint8_t*, uint32_t panel) { CHECK_EQ(panel,kPanel); }
void PollLoading() {}
bool GraphicsLoadingPending() { return false; }
}
extern "C" REX_FUNC(__imp__sub_824B5F68) {
  CHECK_EQ(ctx.r3.u32, kPanel);
  CHECK_EQ(ctx.r1.u32, kStack - 256);
  ++authored_polls;
  ctx.r4.u32 = 0;
}

extern "C" REX_FUNC(__imp__sub_822CA460) {
  ++advances;
  CHECK_EQ(ctx.r3.u32, kPanel);
  State(base, 29);
  // The continuation needs the caller's live native context, including registers
  // absent from rex::CallFrame. The old deferred side call failed these checks.
  CHECK_EQ(ctx.r31.u64, 0x81234560);
  CHECK_EQ(ctx.lr, 0x824B3000);
  // Native functions may clobber volatile registers; the guest caller reloads
  // arguments before its next poll.
  ctx.r3.u64 = 0;
  ctx.r4.u64 = 0;
}

extern "C" REX_FUNC(__imp__sub_822CB618) {
  ++polls;
  CHECK_EQ(ctx.r3.u32, kPanel);
  CHECK_EQ(ctx.r4.u32, 1234);
  if (advance_after_poll) {
    State(base, 16);
    rb_blitz::dlc::ClearDownloadDiscoveryIntent();  // The guest exit callback may run inline.
  }
}

int main() {
  using namespace rb_blitz::test;
  std::array<uint8_t, 256> memory{};
  PPCContext ctx{};
  ctx.r1.u32 = kStack;
  ctx.r3.u32 = kPanel;
  ctx.r4.u32 = 1234;
  ctx.r31.u64 = 0x81234560;
  ctx.lr = 0x824B3000;
  State(memory.data(), 28);

  BeginCase("discovery yields every frame while scanning, including a prolonged scan");
  sub_822CA460(ctx, memory.data());
  CHECK_EQ(advances, 0);
  CHECK_EQ(rescans, 0);  // Configure already scanned before the first native pass.
  for (unsigned frame = 0; frame < 2000; ++frame) {
    sub_822CB618(ctx, memory.data());
  }
  CHECK_EQ(advances, 0);
  CHECK_EQ(polls, 2000);
  CHECK_EQ(authored_polls, 2000);
  CHECK_EQ(rex::memory::load_and_swap<uint32_t>(memory.data() + kPanel + 56), 28);

  BeginCase("the ready result resumes with the live context and polls the new state next frame");
  ready = true;
  catalog_ready = false;
  sub_822CB618(ctx, memory.data());
  CHECK_EQ(advances, 1);
  CHECK_FALSE(enumeration_needs_catalog);
  CHECK_EQ(polls, 2000);  // no second native state operation in the resume frame
  ctx.r3.u32 = kPanel;
  ctx.r4.u32 = 1234;
  sub_822CB618(ctx, memory.data());
  CHECK_EQ(advances, 1);
  CHECK_EQ(polls, 2001);

  CHECK_EQ(authored_polls, 2001);
  BeginCase("mounted content waits for the catalog and keeps polling the authored panel");
  content_ready = true;
  advance_after_poll = true;
  sub_822CB618(ctx, memory.data());
  CHECK_EQ(polls, 2001);
  CHECK_EQ(authored_polls, 2002);
  CHECK_EQ(ctx.r4.u32, 1234);
  CHECK_EQ(rex::memory::load_and_swap<uint32_t>(memory.data() + kPanel + 56), 29);
  catalog_ready = true;
  sub_822CB618(ctx, memory.data());
  CHECK_EQ(polls, 2002);
  CHECK_EQ(authored_polls, 2002);
  CHECK_EQ(rex::memory::load_and_swap<uint32_t>(memory.data() + kPanel + 56), 16);
  content_ready = false;
  advance_after_poll = false;

  BeginCase("a later native discovery starts one host rescan before enumeration");
  State(memory.data(), 28);
  ctx.r3.u32 = kPanel;
  ready = false;
  sub_822CA460(ctx, memory.data());
  CHECK_EQ(rescans, 1);
  CHECK_TRUE(last_rescan_deep);
  CHECK_EQ(advances, 1);
  sub_822CB618(ctx, memory.data());
  CHECK_EQ(rescans, 1);
  ready = true;
  sub_822CB618(ctx, memory.data());
  CHECK_EQ(advances, 2);
  ctx.r3.u32 = kPanel;
  ctx.r4.u32 = 1234;
  sub_822CB618(ctx, memory.data());

  BeginCase("leaving the deferred state abandons its continuation");
  ready = false;
  State(memory.data(), 28);
  sub_822CB618(ctx, memory.data());
  State(memory.data(), 0);
  ready = true;
  const auto before = readiness_checks;
  sub_822CB618(ctx, memory.data());
  CHECK_EQ(advances, 2);
  CHECK_EQ(readiness_checks, before);

  BeginCase("unrelated native advances do not wait on a refresh");
  ready = false;
  sub_822CA460(ctx, memory.data());
  CHECK_EQ(advances, 3);
  CHECK_EQ(readiness_checks, before);

  BeginCase("package removal is acknowledged only when native enumeration finishes");
  ready = true;
  deletion_revision = 17;
  State(memory.data(), 28);
  ctx.r3.u32 = kPanel;
  sub_822CA460(ctx, memory.data());
  ctx.r3.u32 = kPanel;
  ctx.r4.u32 = 1234;
  sub_822CB618(ctx, memory.data());
  CHECK_EQ(completed_deletion, 0);
  content_ready = true;
  sub_822CB618(ctx, memory.data());
  CHECK_EQ(completed_deletion, 0);
  advance_after_poll = true;
  sub_822CB618(ctx, memory.data());
  CHECK_EQ(completed_deletion, 17);

  BeginCase("explicit discovery excludes installs after the confirmation even if the scan sees them");
  pending_downloads = {{7, "dlc/first.con"}, {8, "dlc/unpublished.con"}, {10, "dlc/invalid.con"}};
  rb_blitz::dlc::CaptureDownloadDiscoveryIntent();
  pending_downloads.push_back({9, "dlc/before-native-start.con"});
  published_downloads = {"dlc/./first.con", "dlc/invalid.con", "dlc/before-native-start.con"};
  deletion_revision = 0;
  ready = false;
  State(memory.data(), 28);
  ctx.r3.u32 = kPanel;
  sub_822CA460(ctx, memory.data());
  CHECK_FALSE(last_rescan_deep);
  pending_downloads.push_back({11, "dlc/during-scan.con"});
  published_downloads.emplace_back("dlc/during-scan.con");
  ready = true;
  catalog_ready = false;
  advance_after_poll = false;
  ctx.r4.u32 = 1234;
  const auto before_install = advances;
  sub_822CB618(ctx, memory.data());
  CHECK_TRUE(enumeration_needs_catalog);
  CHECK_EQ(advances, before_install);
  catalog_ready = true;
  sub_822CB618(ctx, memory.data());
  ctx.r3.u32 = kPanel;
  ctx.r4.u32 = 1234;
  advance_after_poll = false;
  sub_822CB618(ctx, memory.data());
  CHECK_TRUE(acknowledged_downloads.empty());
  advance_after_poll = true;
  sub_822CB618(ctx, memory.data());
  CHECK_TRUE(acknowledged_downloads == std::vector<uint64_t>{7});

  BeginCase("a fresh native pass captures pending downloads after an abandoned explicit visit");
  acknowledged_downloads.clear();
  pending_downloads = {{12, "dlc/first.con"}};
  published_downloads = {"dlc/first.con", "dlc/second.con", "dlc/third.con"};
  rb_blitz::dlc::CaptureDownloadDiscoveryIntent();
  ready = false;
  State(memory.data(), 28);
  const auto before_abandoned = rescans;
  sub_822CA460(ctx, memory.data());
  CHECK_EQ(rescans, before_abandoned + 1);
  CHECK_FALSE(last_rescan_deep);
  rb_blitz::dlc::ClearDownloadDiscoveryIntent();
  pending_downloads.push_back({13, "dlc/second.con"});
  advance_after_poll = false;
  sub_822CB618(ctx, memory.data());
  CHECK_EQ(rescans, before_abandoned + 2);
  CHECK_TRUE(last_rescan_deep);
  pending_downloads.push_back({14, "dlc/third.con"});
  ready = true;
  sub_822CB618(ctx, memory.data());
  ctx.r3.u32 = kPanel;
  ctx.r4.u32 = 1234;
  advance_after_poll = true;
  sub_822CB618(ctx, memory.data());
  CHECK_TRUE((acknowledged_downloads == std::vector<uint64_t>{12, 13}));

  BeginCase("a captured store intent asks for incremental refresh even without a receipt");
  pending_downloads.clear();
  rb_blitz::dlc::CaptureDownloadDiscoveryIntent();
  State(memory.data(), 28);
  ready = false;
  const auto before_empty = rescans;
  sub_822CA460(ctx, memory.data());
  CHECK_EQ(rescans, before_empty + 1);
  CHECK_FALSE(last_rescan_deep);
  return Finish();
}
