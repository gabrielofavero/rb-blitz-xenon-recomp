// SPDX-License-Identifier: GPL-2.0-only
// rb_blitz - ReXGlue Recompiled Project
//
// DLC content root registration. See src/hooks/dlc.cpp for what the guest does with
// it and docs/tech-guides/dlc.md for where packages go.

#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <map>
#include <string>
#include <vector>

namespace rex::kernel { class TitleRuntime; }
struct PPCContext;

namespace rb_blitz::dlc {
// Start a cached flat-library scan while graphics presentation is set up. A
// first-time scan starts after the guest reaches its native discovery screen.
// Configure() uses the result when ready and otherwise arms that screen's
// nonblocking scan barrier.
void PrepareBootLibraryScan(const std::filesystem::path& game_data_root,
                            const std::filesystem::path& identity_cache_path);

// Paths found before the first guest frame, including candidates whose headers
// are still being scanned. Shell music captures this list once for its catalog;
// the content manager receives only validated packages before discovery starts.
std::vector<std::filesystem::path> BootCandidatePackagePaths();

// Captures the DLC sources as extra read-only content. A cached result is
// registered here; a cold result is registered at the native discovery barrier
// before the title snapshots content. Packages then enumerate and open exactly
// like content installed under Documents\Rock Band Blitz:
//
//   * --dlc_root (default <game_data_root>/dlc), laid out as
//     <title_id>/<content_type>/<package>, mounted in place; and
//   * --dlc_library, ';'-separated folders of STFS packages in any arrangement, each
//     placed under the title id and content type in its own header. A --dlc_root that
//     is not the structured layout is read as a library too, so pointing it at a
//     dumped song folder needs no other configuration.
//
// Call after loading the title, before guest execution: the content manager exists, the
// paths are final and the guest has not started yet. Without any source this logs and
// returns, leaving the content root as the only DLC source. False refuses launch when
// the content validator cannot be installed.
bool Configure(rex::kernel::TitleRuntime* runtime, const std::filesystem::path& game_data_root);

// R7's in-game refresh, asked for by the main menu's last row. This is what the in-game
// native discovery hook calls. It uses the configuration captured at boot.
//
// It *starts* the refresh and returns. The scan reads every package in the library
// (measured 31 s on a 1,402-package library, docs/plans/cancelled/2026-10-10-song-cache-plan.md §9.5), so it
// runs on a worker thread and the frame that asked for it keeps drawing; the result is
// handed to the content manager by PublishPendingRefresh() on a later guest thread.
// One refresh runs at a time. A deep request joins a deep scan or queues one
// successor to an incremental scan so changed packages are reread.
void RefreshConfigured(bool deep_refresh = true);
// A verified store install automatically requests an incremental host scan.
// It returns before the worker scans the configured roots or publishes the result.
void RefreshAfterStoreInstall();
// Serializes the restart barrier with refresh worker creation.
void DrainRefreshForRestart();

// Hands the content manager a refresh a worker has finished, and does nothing at all when
// there is none - so a hook may call it on every frame or every call. Called from a
// *guest* thread on purpose: ContentManager's `extra_content_library_` is a plain
// std::vector with no lock of its own, so writing it from the worker while the guest lists
// or resolves content would be a data race. Configure() writes it from exactly this kind
// of context at boot, and this is the same write at a different time.
//
// Two callers, both guest threads: the main menu's own per-frame music poll
// (src/hooks/shell_music.cpp), which is the only hook that runs every frame while the menu
// - the screen the refresh row lives on - is up; and the native discovery barrier
// (src/hooks/dlc_refresh.cpp). A refresh that finishes while the menu is not
// drawing is published when the connect panel next reaches the barrier.
void PublishPendingRefresh();

// Publish a completed scan before the native enumerators snapshot the sources.
// An install receipt also needs the catalog of that snapshot before enumeration.
bool RefreshReadyForDiscovery(bool needs_install_catalog);
// Keep song management and store data current at the native menu boundary.
bool DiscoveryCatalogReady();
std::uint64_t DeletionRevisionForDiscovery();
bool NativeContentEnumerationReady(const uint8_t* base);
void CompleteDeletionDiscovery(std::uint64_t revision);
void ReleasePackageForDeletion(PPCContext& ctx, uint8_t* base, const std::filesystem::path& path);

// Whether Configure() has run, for callers that may arrive early.
bool RefreshArmed();

// The list has been published to the content service. Before then, the boot
// candidate list can contain files the title has yet to validate or register.
bool LibrarySourcesReady();

// Offer validated songs during splash preparation, before the guest asks for
// its first music stream or starts content enumeration.
void PublishPreparingMusic();

// Registered flat and structured package count, for diagnostics. The progress
// model reads the actual guest enumerators, which also contain writable/user content.
std::size_t ContentItemCount();

// Snapshot of the latest structured and flat package paths. Song management
// and menu music reuse the discovery walk through this list.
std::vector<std::filesystem::path> LibraryPackagePaths();
struct LibraryPackageSource {
  std::string native_name;
  std::filesystem::path original_folder;
};
std::map<std::filesystem::path, LibraryPackageSource> LibraryPackageSources();

}  // namespace rb_blitz::dlc
