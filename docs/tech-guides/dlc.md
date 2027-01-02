# DLC

The v0.11 title registers a fresh per-title snapshot through public [IContentSources](../../rexglue-sdk/include/rex/xam/content_sources.h). External structured roots and flat entries remain read-only. [Content validation](../../rexglue-sdk/include/rex/xam/content_validation.h) checks every metadata node before exposure, including duplicate and case-variant names. Private XAM links below explain guest behavior; the title opens isolated package views through the public [filesystem factory](../../rexglue-sdk/include/rex/filesystem/file_system_factory.h), without Device/Entry APIs.

Where downloadable content goes, and what the guest does with it.

Extracted RB4 PS4 add-ons use the native-song adapter as well. Discovery walks
ordinary directories under the configured roots (including
`addcont/CUSA02084/<collection>/<addon>/songs/<song>/`) and pairs
`.songdta_ps4`, `.rbmid_ps4`, `.mogg.dta` and `.mogg` by their case-insensitive
basename. Links and case-duplicate assets are refused. The adapter reads the
fixed song metadata and structurally skips the compiled RBMid tables before
converting its trailing MIDI resource to SMF at 480 ticks per quarter note.
The existing chart validator then prepares guest-compatible tracks.

RB4 audio routing is parsed as static DTA, combines repeated instrument groups,
validates channel ownership/pan/volume limits, and leaves fake/backing channels
outside the playable tracks. Audio uses only the unencrypted version-10 MOGG
reader, accepting source seek-map revisions 14 and 16 and rebuilding revision 16
from the validated Ogg pages. BC1 `.png_ps4` artwork is converted through the
existing texture codec.
Every source dependency participates in generation fingerprints, including the
audio routing sidecar and optional artwork. Prepared generations retain stable
song IDs and use the same atomic publication, cache budget, cancellation and
deep-refresh path as other native songs. No PS4 package installation is involved.

`native_song_rb4` covers synthetic metadata, packed MIDI, artwork and routing
rejections without launching the game. Its executable also accepts
`ADDCONT EMPTY_CACHE EXPECTED_COUNT` for an opt-in read-only source import probe
through cold, warm and deep-refresh discovery. See
[RB4 add-on coverage](../../scripts/acceptance/rb4_addons_coverage.json) for the
separate live library/playback qualification.

## Experimental indexed loader

Launch with `--dlc_yarg_scan=true --dlc_scan_threads=8`. Omit the first flag or
pass `--dlc_yarg_scan=false` to select the default loader on the next launch.
Keep the thread setting the same when comparing loaders. One thread keeps
preparation serial. Zero selects hardware concurrency. Native preparation uses
up to eight workers and catalog inspection uses up to four.

The design follows [YARG.Core's cache and scan flow](https://github.com/YARC-Official/YARG.Core/blob/3beb94e526558134145bcd3e409428f759001a40/YARG.Core/Song/Cache/CacheHandler.cs#L42)
and its [source-backed audio streams](https://github.com/YARC-Official/YARG.Core/blob/3beb94e526558134145bcd3e409428f759001a40/YARG.Core/Song/Entries/RBCON/SongEntry.UnpackedConsolePackage.cs#L105).
Blitz still enumerates live roots at boot to detect additions and removals,
checks source stamps and validates the prepared layout. Guest enumeration,
content validation, stable song IDs and the native progress UI remain in use.

All targets accelerate ordinary STFS libraries with the switch off.
Both paths start cold header checks alongside graphics setup. The worker
shares its directory walk with menu music so the saved music catalog can
be used while headers are pending. If that walk is still running, discovery
publishes validated paths later. Catalog, music and validated external
mounts defer STFS chains for members at least 1 MiB until a read or view.
Playback and read-ahead
reuse the resolved chain for the life of that mount. Song IDs still include
chart bytes and the guest mount validates the content independently. When
an STFS mapping fails, the same parser can read from the open file by offset.

During the discovery panel, ContentMgr state 2 can consume up to 32
completed requests per tick with a 2 ms time budget. The aggregate worker
runs on the polling thread for these requests. The original one-record
buffer, overlap completion and end-of-list handling remain intact. The
first requests still dispatch asynchronously. A pending request or a new
manager state ends the batch. Mounts and UI transitions run at normal cadence.
Use `check_xbox_warm_dlc.py` with `--check-aggregate` for a two-pass STFS
fixture. Add `--max-enumeration-ms 3000` for the 2,045-package Series S case.

- Cold discovery starts alongside graphics setup. The container and song scans
  share directory listings when available. Recognized loose assets go directly
  to format adapters. Xbox packages with unknown names, including extensionless
  containers, still receive header checks. Validated paths feed menu discovery.
- Independent RB4, chart folder and archive jobs prepare concurrently and merge
  in source order. PS3 folders and PKGs resolve shared licenses and multi-song
  collisions in order. These and Clone Hero sources retain their converters.
- RB4 still reads and validates the full Vorbis stream on first import. Only
  the rebuilt seek table occupies the prepared MOGG. Read-only menu and XAM
  mounts append the original payload on demand. Keep the original folder
  accessible. If the source changes, refresh before playing it again.
- The experiment uses `dlc-yarg-identities.cache`, `yarg-song-catalog.cache`
  and a separate 4 GiB preparation budget under `ny/`. Its checksummed
  `index.bin` groups immutable completion records. A missing or corrupt index
  falls back to the individual files. Deep refresh bypasses the index and
  promotes initial RB4 stamp fingerprints to full content digests. The first
  deep refresh can therefore create new generations even for unchanged songs.

### Comparison procedure

Use the same staged fixtures, edition, renderer, thread count and storage
for each loader. Keep the original DLC directory untouched because discovery
can update `badsongs.txt`. On Windows desktop, a diagnostic run with
`RBBLITZ_PROBE_READ_ONLY_DLC=1` suppresses creation, replacement and removal of
these reports. For a read-only scan on exFAT, also point `--dlc_root` at an
empty disposable directory and use `--dlc_library` for the source tree. Keep
the profile and cache isolated and avoid install and delete actions.
Start each loader with a separate empty cache, then
reuse its cache for a second run. Compare package counts, rejections,
`scan_ms`, time to usable menu, first advancing DLC stream and cache size.
The indexed log includes `dlc: YARG scan` and `dlc: YARG preparation index hits=`.
Verify rollback against the original profile and check scores and Refresh Songs.

The host import probe accepts `ADDCONT EMPTY_CACHE EXPECTED_COUNT --yarg-scan`
for a read-only cold, warm, corrupt-index and deep-refresh check. For live
Windows testing use a small ten-song fixture with unique titles and an
existing matching binary. The [acceptance route](../../scripts/acceptance/acceptance_rb4_addons.py)
captures menu and library views on both launches and enters gameplay on the second.

```powershell
python scripts/acceptance/acceptance_rb4_addons.py --addons ADDCONT --evidence EVIDENCE --yarg-scan
```

## Default discovery

**Current behavior (2026-10-28):** every boot scans the flat DLC library using
`dlc_scan_threads`. The persisted `dlc_library.cache` and Cache Song Library
setting were retired after matched boots showed no meaningful menu-load gain.
Refresh Songs enters the title's native discovery screen; a later native pass
starts a worker rescan and waits before creating the guest enumerators. Earlier
dated cache measurements below describe historical builds.

Blitz does not read a DLC directory of its own: it enumerates content through the
emulated Xbox content APIs and opens what it found, and the SDK's content manager
serves both halves. A package therefore has to sit where that manager looks, and the
rules below are
[rexglue-sdk/src/system/xam/content_manager.cpp](../../rexglue-sdk/src/xam/content_manager.cpp).
The directory described in §2 is registered by [src/hooks/dlc.cpp](../../src/hooks/dlc.cpp),
and its shape is pinned by [tests/dlc_layout_tests.cpp](../../tests/dlc_layout_tests.cpp).

## 1. What the guest does

- **Enumeration.** The title resolves `XamContentAggregateCreateEnumerator` at boot
  rather than importing it: the import table
  ([generated/default/rb_blitz_init.cpp](../../generated/default/rb_blitz_init.cpp)) lists
  `XamContentCreateEnumerator` and not the aggregate form, which is why RB3DX has to
  force-import it so it stays linked — [rb3-references.md](../reference/rb3-references.md) §4. The
  SDK's
  [xam_content_aggregate.cpp](../../rexglue-sdk/src/xam/xam_content_aggregate.cpp)
  answers with one item per package, for the running title **and for the XEX's
  alternate title ids**: optional header `0x000407FF` of this dump reads
  `45410829, 45410869, 45410914`, i.e. the earlier Rock Band titles and **RB3**. RB3
  DLC is in scope for Blitz because that list says so.
- **Opening.** `XamContentCreateEx` resolves the item by title id + content type +
  file name, mounts it, and exposes it as the guest's own root name (`songcache:`,
  `globaloptions:`, …). The device id (HDD/ODD) is not part of that identity: one of
  the SDK's own comments says it, *"device_id is a virtual storage selector, not a
  content identifier"*.
- **Marketplace content** (`00000002`) always resolves under the common xuid
  `0000000000000000`; every other type resolves under the profile's xuid. The DLC
  root has no xuid level, so one directory covers both.

## 2. Where packages go

```text
<game_data_root>/dlc/<title_id>/<content_type>/<package>
```

| Example (this machine's dump) | What it is |
| --- | --- |
| `dlc/45410914/00000002/65CC8CBB…3109177445` | RB3 DLC: one 803 MB `LIVE` (STFS) container |
| `dlc/5841122D/00009000/0000000818E2A242…5841122D` | Blitz's own packages: 20 `LIVE` containers, 78–230 KB each |

- A package is mounted **where it lies**, the way a console stores it: nothing is
  extracted and nothing is copied. A dumped content directory holds containers, not
  directories, which is what the SDK patch restores (upstream Xenia picks a
  container-backed package for a file and a directory-backed one for a directory) —
  [patches/rexglue-sdk/0006-content-container-packages-and-extra-content-root.patch](https://github.com/gabrielofavero/rb-blitz-xenon-recomp/blob/c84757c93c715efb9c73584d80ae333e43a4ae9a/patches/rexglue-sdk/0006-content-container-packages-and-extra-content-root.patch).
- The structured layout also accepts extracted directories, one per item. Loose
  extracted Xbox song packs can also use the discovery route in §2.1.
- The lookups are exact, and the SDK builds them with `{:08X}`, so the two directory
  levels are **8 upper-case hex digits**. A lower-case spelling, or a 16-digit level
  (the content root's own xuid level, copied in by mistake), is reported at boot and
  enumerates nothing.
- A file is content only when it starts with the STFS magic `CON `, `LIVE` or `PIRS`.
  Anything else in those directories — a readme, a MOGG, an ark — is reported, not
  silently skipped.

## 2.1 A flat library

A dumped song folder is not built like §2. It is thousands of loose `CON`/`LIVE`
containers with no `title_id`/`content_type` levels at all, and it is often on a
volume that cannot hold links (an exFAT drive, typically), so it
cannot be indexed into §2's shape without copying it. `--dlc_library` reads such a
folder where it lies instead, and a `--dlc_root` that is not the §2 layout is read
the same way:

```text
--dlc_library="D:\Songs"               # one or more folders, ';'-separated
```

An extracted Xbox song pack also works in a flat library or outside the
title/content folders of a structured DLC root. Keep `songs/songs.dta` or
`songs/songs.dtb` and the extracted MIDI and MOGG assets together. Blitz detects
the Xbox song tree, registers the directory as read-only Rock Band 3
marketplace content, and assigns a guest name from its path. This uses the Xbox
DLC scanner. Discovery skips directories already served by the structured layout.

The in-game **DLC Location** row (`general.dlc_root`, `docs/settings/plan.md` §3) and the
installer's DLC-folder field accept the same two shapes as the runtime: the
`dlc_layout` rule accepts a structured `<title_id>/<content_type>/<package>` folder
**and** a flat library of loose containers, because a folder that is not the layout
is what the runtime above reads as a library. The rule lives in the game's path code
(`src/settings/paths.cpp`), not in the retired settings application.

- Each container is read for **its own** title id and content type —
  `XContentMetadata::execution_info.title_id` and
  `XContentMetadata::content_type` — and placed under them, so nothing on disk is
  renamed, moved, linked or copied. The format's own spellings of both fields are in
  [stfs_xbox.h](../../rexglue-sdk/include/rex/filesystem/stfs.h), and
  `src/fs/dlc_library.h` reads the same offsets. The title id is used as it is; the
  content type is adapted, which the paragraphs below are about.
- The folder is walked recursively up to 32 subfolder levels per configured root.
  Deeper folders are skipped with a log warning. Directory symlinks are skipped.
  Files such as a readme count toward the scan totals. A `badsongs/` folder can
  sit alongside folders that hold packages.
- The name the guest receives and hands back to open an item must fit
  `XCONTENT_DATA::file_name_raw` — 42 bytes. A file whose own name is longer (most of
  a custom-song library is) keeps a UTF-8-safe prefix plus a short hash of the full
  name, so the same package gets the same name on every boot and two packages never
  collide. The name is only an identity: the songs' own titles come from the packages.
- Both sources are live at once. `--dlc_root` keeps registering §2's packages in
  place, the library adds its own, and the boot log states each. Naming `--dlc_root`
  as a flat folder is the same as naming it in `--dlc_library`, for the case where
  there is no §2 root at all.
- A container that carries the STFS magic but cannot be mounted (shorter than the
  header), or whose header names no title id, is reported with the reason and skipped.
- The library is read-only for the same reason §2's root is: no write path resolves
  into a package's host path. Nothing is installed or modified.

**The content type is adapted, and that is what makes a dumped folder usable.** A
custom-song library is packaged as **saved-game** content (`00000001`) — that is what
C3's RB3 `CON`s are — while the title reads its downloadable songs out of the
**marketplace** enumeration (`00000002`) and does not list a saved game at all.
Measured on this machine: with the packages presented as their own type, the guest
enumerated all 1401 of them, mounted every one, and added **none** to its song list;
presented as marketplace content, the same packages list and play. So a library
package whose header names saved-game content is presented as marketplace content, and
a package of any other type keeps its own.

**A library package with no license entries of its own is treated as licensed.** An
item served from §2's root or from a library has no `.header` file beside it — those
directories hold packages and nothing else — so its license can only be what the
container carries, and a package dumped unsigned (a custom `CON` has no license
entries at all) reads as *not licensed* to a title that asks the license of what it
just opened. That is exactly the gate Blitz used to list such a song and then refuse
to start it; the extra sources now answer with the configured `license_mask` — the
same value `XamContentGetLicenseMask` answers with, `1` by default — when the
container carries nothing. A container that does carry entries keeps them, and an
explicit `--license_mask=0` (the trial path) is returned unchanged.

`IContentSources::ReplaceContentSources()` publishes the structured root and flat library items in one immutable snapshot. The SDK resolves §2 by title id and content type; flat items retain independent host paths. Enumeration and opening consult the same snapshot, and already open packages retain their backing. The host half — the recursive walk, the header
read and the name — is [src/fs/dlc_library.h](../../src/fs/dlc_library.h), pinned by
[tests/dlc_library_tests.cpp](../../tests/dlc_library_tests.cpp). A cold library's
headers are read on a pool, because that read is the whole cost of a scan; the walk and
the merge stay on the calling thread in walk order, so the result does not depend on how
many threads read it (§4.1).

## 2.2 The in-game store writes into the same root

The RhythmVerse store's **Download** row is not a second content system: it installs into the
destination this boot already resolved, so a song it writes is a package like any other and is
discovered on the next start (`docs/plans/finished/2026-10-13-rhythmverse-store-plan.md` §5/P5 and
the P8 record). What that adds to the rules above:

- **The layout is preserved, per root.** A structured root gets the package under
  `45410914/00000002/`; a flat root gets a loose container beside the others, and **no title-id
  directory is invented** in one - a folder that grew a title-id level would be classified
  differently on the next boot, which could exclude the loose packages that were already there
  (`store_install.h`'s `InstallLayout`).
- **The file name is the song's own, made safe** (revised 2026-10-23, owner): the catalogue's
  `Artist - Song`, with every character Windows refuses (`< > : " / \ | ? *`, the control range)
  **and every `.`** removed - a dot would read as an extension, and the package has none -
  whitespace runs collapsed, both ends trimmed, the result cut to the guest's 42-byte field at a
  UTF-8 code-point boundary, and a device name (`CON`, `NUL`, `LPT1`, ...) given a trailing `_`. A
  collision adds `~<n>` (the base gives up the bytes it needs), so a package is never replaced.
  The staged part file keeps `rv_<32 hex>.part` - the SHA-256 of the offer's opaque file id - so a
  partial transfer never carries the song's name, and an offer that carries no usable name
  installs under that hash alone. No `Content-Disposition` name or raw API id ever becomes a
  path. Until 2026-10-23 every install was `rv_<32 hex>.con`; measurements that name such a file
  ([`docs/engine/diagnostics.md`](../engine/diagnostics.md), the plan's P5/P8 records) are runs of
  that older rule, not descriptions of the current one.
- **A transfer is staged outside every enumerator.** `<resolved root>/.rbbz-store-staging/` is
  skipped by the flat walk and the structured scan, so a half-written
  `CON ` cannot be enumerated. The file is flushed,
  its STFS identity checked, then renamed into place; a cancelled or failed transfer leaves
  nothing behind and no receipt row.
- **The Downloaded mark reads the packages, not a receipt.** The store mounts every package
  `dlc::LibraryPackagePaths()` names and reads its `songs/songs.dta`
  ([src/store/store_library.cpp](../../src/store/store_library.cpp)), so a manually installed song,
  or a song inside a multi-song pack, matches without ever having been downloaded here. A receipt
  (`<user_data_root>/store/downloads.tsv`) is transfer history only, and an index that is still
  building answers "unknown", never "not installed".
- **The install's own refresh runs at commit; the toast's A Refresh enters native discovery.**
  `dlc::RefreshAfterStoreInstall()` re-walks the flat roots on a worker and hands the fresh list to
  the title. The details page's installed toast offers **A Refresh**, which enters
  `server_connect_screen`. The native discovery pass waits for the worker rescan before enumerating
  packages, so the new song can be listed without a restart. **B** closes the toast alone, and
  that route's song is listed on the next start
  (the acceptance harness's `Install` leg measures that boot). The popup's sentence never claims
  more than *Downloaded 'Artist - Song'.*; the refresh is what it offers next. *(The shipped payload,
  its tests and the harness's steps landed 2026-10-24; the boot that reads the song on Your Songs
  after A was still owed when this line was written.)*

## 2.3 Native song sources

See the [quick guide to adding songs](../user-guides/dlc-compatibility.md)
for the supported layouts and where each file goes.

Startup and Refresh Songs scan the configured DLC root and library folders for
compatible formats. Initial preparation writes a private cache under the app cache
root. Refresh Songs can retry a rejected source. The retired
`general.extra_song_formats` profile key and `--enhancements_extra_song_formats`
launch option are ignored.

| Source | Host preparation accepts |
| --- | --- |
| PC folder | `song.ini` with `notes.mid`, `notes.midi`, or a `.chart` with five-fret guitar/bass or four-lane drums. Audio at 44.1 or 48 kHz can use mono or stereo WAV, MP3, FLAC, AIFF with signed big-endian PCM, Ogg Vorbis, or Ogg Opus. |
| SNG and YARGSONG | Version-1 song packages carrying the same charts, audio and optional artwork. |
| Extracted PS3 | Rock Band `songs/songs.dta` groups with plaintext MIDI or supported Rock Band EDAT v2 profiles, compatible Vorbis MOGG, and optional DXT1 or DXT5 art. For encrypted custom EDAT, keep the original group directory name. |
| Direct PS3 PKG | Debug and finalized PS3 packages with Rock Band song groups under `USRDIR/<group>/songs`. Host probes cover Vorbis MOGG versions 10, 11, 12, 13, 14 and 16. Protected MIDI requires a matching local `.rap`. |

Use `song` or `rhythm` for backing audio and `drums`, `bass`, `guitar`,
`vocals`, `keys`, or `crowd` for aligned stems. Numbered `drums_1` through
`drums_9` sum into the drum pair, and `vocals_1` through `vocals_9` sum into
the vocal pair. `rhythm` plays through the backing pair and can coexist with
`song`. Mono inputs are duplicated, shorter stems are padded, and mixed
sample rates use a 48 kHz output. A song with backing audio only uses the
same pair for the authored parts and disables miss muting. Set
`preview_start_time` and `preview_end_time` in milliseconds to select the
preview range in the prepared audio. Chart positions are normalized to
Blitz's 480 ticks per quarter note. Five-fret `.chart` tap and forced markers
are ignored, while open notes are rejected.

Prepared PS3 records preserve their validated audio channel assignments and
use Blitz's default venue. The adapter converts DXT5 covers to Xbox DXT1.
Missing or unsupported PS3 covers use the stock album cover. PS3 MILO
and lip-sync are not carried over. For
protected extracted MIDI, place the matching `.rap` in the group directory
beside `songs/`. Supported retail coverage is limited to the documented asset
profiles. Application installers and packages without Rock Band song groups
are skipped.

For a protected PKG, put the matching RAP beside the package. Name it
`<content-ID>.rap` or give it the same base name as the PKG, such as
`My Song.pkg` and `My Song.rap`. The importer tries the content ID first and
tries the same-base-name file next. It then checks content-ID-named files at
the containing configured DLC root and in its `raps/` subdirectory. Shared
RAP filenames match case insensitively. A pack with multiple protected
content IDs can use a separate RAP for each ID.

The host stages complete generations and mounts them read-only. These
Windows fixtures reached the in-game Results screen.

| Fixture | Title variant |
| --- | --- |
| Loose PC MIDI with stereo Vorbis and four authored parts | Retail |
| Loose PC `.chart` with five-fret guitar/bass and four-lane drums | Retail and Ultimate |
| Five-fret guitar/bass `.chart` with Vorbis in SNG and YARGSONG | Retail |
| Loose PC MIDI with mixed-rate stems, signed PCM AIFF and 12-channel prepared audio | Ultimate |
| Original v11 custom PS3 PKG and original finalized v14 PS3 PKG with matching RAP | Retail |
| Extracted custom PS3 v11 song and extracted PS3 v16 song with matching RAP | Retail |

See the [extra song formats plan](../plans/finished/2026-10-26-extra-song-formats-plan.md)
for individual fixtures, host measurements and the remaining validation.

## 3. Configuration

| Setting | Default | Effect |
| --- | --- | --- |
| `--dlc_root`, or `dlc_root` in `rb_blitz.toml` | `<game_data_root>/dlc` | root of the layout in §2; a relative value resolves against the game data root; changing it needs a relaunch |
| `--dlc_library`, or `dlc_library` in `rb_blitz.toml` | *(empty)* | `;`-separated folders of §2.1; a relative value resolves against the game data root; changing it needs a relaunch |
| `--dlc_library_content_type` | *(empty)* | present **every** library package under this 8-hex-digit content type, instead of §2.1's saved-game → marketplace adaptation; changing it needs a relaunch |
| `--dlc_scan_threads` | `1` | threads that read a §2.1 library's package headers on boot and refresh. The settings row offers 1 through the available logical processor count (capped at 32). The scan result is independent of the thread count. Changing it needs a relaunch. |
| `--enhancements_refresh_music_library`, or `[enhancements] refresh_music_library` in `rb_blitz.toml` | off (2026-10-28) | The main menu's refresh entry's own switch: the visible row is Help & Options → Main Menu → Extra Items → *Refresh Songs* (`general.refresh_music_library`). On shows that menu row; off hides it, the boot's scan is unaffected, and the Interface → Main Menu mirror stops offering a visibility row for it too. Changing it needs a relaunch. The retail *Download Content* entry is restored as a separate row, hidden by default (`interface.hide_download_content`). |

The sources are read-only by construction. Enumeration and opening resolve into them,
and every write path in the content manager (create, thumbnail, install, delete)
resolves against the content root instead, so the title cannot damage a package folder
and removing a folder stays a complete uninstall.

The boot log states what was found. The first line is what §2's two title directories
produce; the second is the same shape for a §2.1 library, grouped by the title ids and
content types its packages name; the third is what a misplaced file reports:

```text
[info] dlc: 21 package(s) for title(s) 45410914, 5841122D in D:\…\game\dlc (read-only, mounted in place)
[info] dlc: 1401 saved-game library package(s) presented as content type 00000002 so the title lists and plays them (dlc_library_content_type overrides this)
[info] dlc: 1402 package(s), 0 not a container, in 1402 file(s) walked (45410829/00000002 x252, 45410869/00000002 x214, 45410914/00000002 x936) in D:\Songs by their own headers (read-only, mounted in place)
[warn] dlc: ignoring rhythm/00000002/song.dat (not a content package: no CON/LIVE/PIRS magic)
```

An absent `dlc/` is the normal case and logs one line saying so, with no warning.

## 4. The other place content can live

The content manager's own root is the platform user directory, `Documents\Rock Band Blitz`,
laid out as `<xuid>/<title_id>/<content_type>/<name>/` with optional
`<xuid>/<title_id>/Headers/<content_type>/<name>.header` files beside it. The title's
own saves are there (`B13EBABEBABEBABEBE\5841122D\00000001\songcache`, `\globaloptions`),
it is writable, marketplace content in it belongs under `0000000000000000`, and
`--user_data_root` moves it. The DLC root exists so that game packages share neither
that directory nor its write access.

## 4.1 Current library scan and Refresh Songs

Every boot scans configured flat library roots. The host reuses cached header
identities for files with the same path, size, and modification time. It reads
new and changed package headers using `dlc_scan_threads`.
Refresh Songs is an optional main-menu shortcut, Off by default. When visible,
it sends the title to `server_connect_screen`; a later native discovery pass
starts a host worker scan, waits for the fresh list, and then creates guest
enumerators. Flat STFS packages expose a short guest filename derived from the
source path, size, and modification time. The guest keys its song metadata by
that filename. Refresh Songs rereads the STFS content header, including the top
hash table hash. A replacement header at the same path, size, and time changes
only that package's guest filename. The header cache preserves the new filename
on subsequent boots while unchanged packages retain their filenames. On the
first explicit refresh of an older header cache, existing filenames are reused
where the saved song catalog confirms the package and the source has not changed
since the snapshot. Custom payload edits that retain the STFS header can still
require a new file modification time for guest cache invalidation.
The short name fits the title's playback reopen as well as its enumeration.
Existing flat STFS entries are reread once when upgrading from the old filenames.

Older official DLC can include the fixed `(fake {== $SONG_VERSION 0})` comparison.
If a text DTA fails static validation, the package reader can retry a small
set of complete, recognized fields in a same-length copy. It converts the
legacy fake/downloaded comparisons to static flags for external DLC, quotes
symbolic song IDs ending in `#`, selects the standard source and non-real-guitar
format for known conditional pairs, and drops optional PostProc context
commands for saturation, contrast, hue and bloom intensity. Unknown commands
and malformed fields fail validation. This path does not interpret DTA code.

The entire copy must pass static validation before the mount is published.
The catalog and guest read the same bytes, including partial reads and
reopens. Each duplicate metadata node is checked separately. Source packages
are never edited, and compiled DTB files still use the existing validator.
See the [Series S recovery run](../performance/xbox-dlc-2027-01-02.md#metadata-recovery).
The retail Download Content row remains independently available through its
main-menu visibility setting. See [main-menu.md](../engine/main-menu.md) §7.1.

## Historical cache and discovery measurements (retired host cache)

The rest of §4.1–§4.4 records the old persisted-cache implementation and dated
experiments. Cache flags, cache files, and the file-sentinel refresh action
mentioned below were removed on 2026-10-28. For the retirement measurement, see
the [2026-10-27 comparison](../performance/dlc-cache-comparison-2026-10-27.md).

### Former library enumeration cache (R7)

A §2.1 library is read by opening every regular file and reading the 868-byte STFS
identity prefix out of each container
(`ReadPackageIdentity`, [src/fs/dlc_library.h](../../src/fs/dlc_library.h)). On the
library used here (1,402 packages, 28.4 GB, exFAT) that open-and-read
takes ~0.7 s warm, every boot, before the guest even starts; a stat-only walk of the
same tree takes ~0.18 s. R7 stores the scan's *result* so the second number, plus a
comparison, is all a boot pays.

**A cold read is 500x a warm one, and it is what a scan actually costs.** Measured
2026-10-07 on the same library: a *first* open of each package costs **~16 ms per
file**, the same scan run again costs **~0.03 ms per file**, and the walk between them
is ~2 ms for all 1,402 entries. A 500x gap on the same bytes is not the SSD, and it is
charged *per file* rather than per byte: 2,170 never-touched FFmpeg sources of 10-100 KB
each measured the same 16.7 ms cold against 0.035 ms warm. It is whatever inspects a
file the antivirus has not seen yet — so a single-threaded cold walk of
that library is **~22 s** (measured), and the only ways past it are to not open
the files (the cache, below) or to overlap the opens.

**The scan reads the headers on a pool.** Because the cost is serialized per file and
independent of file size, opening several at once divides it: the production scan
measured **5.6x faster per file cold** (16.1 ms/file on one thread against 2.9 ms/file
on eight, on two disjoint never-touched trees), which is ~4 s for the library above
instead of ~22 s. `dlc_scan_threads` names the count — `1` (the default) keeps the
reads on the calling thread, `0` is the machine's core count capped at 8 — and it
cannot change the answer: the walk and the merge stay on one thread and in walk order,
so items, names, counters and rejections are identical at any count
([tests/dlc_library_tests.cpp](../../tests/dlc_library_tests.cpp) pins that, and a warm
tree is unaffected either way). The same cost disappears outright if the library folder
is excluded from the antivirus's real-time scan; that is the machine's policy, not the
host's, and the pool is what the host can do by itself.

With `enhancements_dlc_cache` on, the resolved library list, the content-type override
and the scan's items are written to `<cache_root>/dlc_library.cache` (`cache_root` is
`<user_data_root>/cache` — the save folder's own cache directory, seen in
[src/rb_blitz_app.h](../../src/rb_blitz_app.h) `OnConfigurePaths`). The next boot
fingerprints the tree — every regular file's root-relative path, size and modification
time, hashed in sorted-path order so directory iteration order cannot change it — and
reuses the cache only when the fingerprint, the roots and the override all match. Any
difference, a missing or damaged file, or an unreadable root is a **miss**: the library
is scanned again. Since P6, only a complete, stable, rejection-free scan is persisted (§4.4). `--refresh_dlc_cache` forces that miss.

The cached items are what the host hands the content manager
(`set_extra_content_library()`); the guest's own enumeration, mounting and `songcache:`
are untouched, which is D8's rule for R7 — the cache is a host-side fast path over the
same answer, never a second authority (docs/engine/toggles.md). The former format was in
`src/fs/dlc_cache.h`; its round trip, fingerprint movement and refusal paths were pinned by
`tests/dlc_cache_tests.cpp`. Both files were removed with the persisted cache on 2026-10-28.

## 4.2 Historical boot costs for a large library (R7)

The host's walk of the library is the smaller half of what a large library costs, and
R7 answers for both halves. Measured 2026-10-06 on that library (1,402
packages), release build, nothing cached:

| Part of the boot | Cost | R7's answer |
| --- | --- | --- |
| boot to the title screen | ~18-21 s | — (unchanged; the title's own startup) |
| the host's walk of the library | 14.5 s cold, ~180 ms for a stat-only walk | the persisted enumeration: 7 ms |
| the title's own discovery — *"Discovering Downloadable Content"*, between the start press and the menu | **662 s** | the mount latency below: 379 s |
| — of which: 2,803 deferred overlapped completions, each sleeping the SDK's fixed 100 ms | **280 s** | `deferred_overlapped_delay_ms = 0` |
| — of which: 2,798 STFS package mounts (2 per package: the title opens each package once per pass) and the guest's own work between them | ~382 s | unchanged — a package is still mounted and read |

The 100 ms is `KernelState::CompleteOverlappedDeferredEx`'s emulated storage latency
(`constexpr kDeferredOverlappedDelayMillis` before patch
[0011](https://github.com/gabrielofavero/rb-blitz-xenon-recomp/blob/c84757c93c715efb9c73584d80ae333e43a4ae9a/patches/README.md)), and `XamContentCreate` — the call a content mount goes
through — defers *the whole mount* through it. At the time of this measurement,
turning on R7 also set `deferred_overlapped_delay_ms=0`: 662 s became 379 s.
The completion still ran on the dispatch thread, set the overlapped and queued
the completion routine. The current build sets this delay to zero on **every**
boot, including Cache Off; the historical 280 s saving is not attributable to
the cache toggle today.

### The title caches this itself, and R7 is what lets it finish

`XamContentAggregateCreateEnumerator` is the guest's enumeration, and the title pays
for it exactly once: after a *complete* discovery it writes its own
`B13EBABEBABEBABE\5841122D\00000001\songcache\songcache` — 18 KB for an install with a
handful of songs, **1.1 MB** for this 1,402-package library. A boot that finds that
cache mounts **no package at all** and reaches the main menu in **57.5 s** (measured;
`0` `Loading STFS header file` lines), against 390 s for the cold boot above.

That cache is only written at the *end* of a discovery, which is what makes the two
halves of R7 matter together: on a 1,402-package library the cold discovery was
11 minutes and a boot that was interrupted never got its cache written, so every boot
paid the cold price again. With the host walk cached and the mount latency gone the
same first boot is ~6.3 minutes and the second is ~1 minute; with the title's cache
warm, R7's remaining contribution is the 14.5 s of host walk per boot (and every other
second of a warm boot is the title's own — §4.3).

## 4.3 Historical warm-boot measurements (R7)

Measured 2026-10-06 back to back, same library, release build, warm `songcache` — so no
package is mounted in any run below — each run a launch → start press → main menu
walk driven through [scripts/diagnostics/drive_ui.ps1](../../scripts/diagnostics/drive_ui.ps1), the probe that also
produced §4.2's numbers (it polls the screen every 3 s, so each figure carries ±3 s):

| Boot | launch → title screen | title screen → main menu | launch → main menu |
| --- | --- | --- | --- |
| `enhancements_dlc_cache=1` — R7's boot | 22.9 s | 54.4 s | **78.8 s** |
| `enhancements_dlc_cache=0` — the same boot, walked again | 39.8 s | 63.5 s | **104.7 s** |

Of that 25.9 s difference the walk itself is 14.5 s (§4.1); the rest is the walk's
pressure on the title's own reads of its `songcache` and the ark, which is why the
title screen alone arrives 16.9 s earlier.

The 54.4 s in the middle of R7's own boot is not host I/O: it is 2,809
`XamAppEnumerateContentAggregate` calls — 2 per package, one per **presented frame**.
With V-Sync on they arrive every 16.67 ms (2,809 × 16.67 ms ≈ 47 s of the phase), and
the host's own share is small — 5.4 µs per call on the app message the item arrives on,
plus the XAM task the item schedules, ~1.6 s of the 47 s — so the wait is the title's
frame, not our walk and not our call. No cache can shorten that, because the title
decides how many items a frame is worth.

**Asking for more items per call does not help, and that is measured rather than assumed**
(2026-10-10). The aggregate enumerator is created with `items_per_enumerate = 1`
(`rexglue-sdk/src/kernel/xam/xam_content_aggregate.cpp`), and the SDK publishes that number
to the guest in `X_KENUMERATOR` — so the guest can be told to expect more. Built for **4**,
the title does read it back (the message's field 5 carries `00000004` where the baseline
boot carries `00000001`) and still hands over **512 bytes** as its reply buffer, in all
2,807 calls, exactly as before. Two items cannot fit in 512 bytes even at the smallest item
this message can carry (2 × 308 > 512), so a host that bounded its own write by the guest's
buffer — the guard a spike added to `WriteItems` — would still hand over one item per call:
the phase came in at **46.7 s and 2,807 calls**, identical to the baseline, with the
enumerator offering four and reporting the true count. One item per call is therefore part
of the protocol as this title uses it, and the host has no way to enlarge a buffer the guest
owns. [song-cache-plan.md](../plans/cancelled/2026-10-10-song-cache-plan.md) §13 has the spike and its measurement.

The lever on it is therefore the frame rate — Controller Settings' own **Graphics ▸ Window ▸ V-Sync**
row (`vsync`, re-read live by the GPU vsync worker): with `--vsync=false` the same 2,809 calls
arrive every **7.0 ms** and the phase takes **19.7 s**, against 47 s.

**R7 can pull that lever for the player, for exactly as long as the phase lasts** (2026-10-10,
[song-cache-plan.md](../plans/cancelled/2026-10-10-song-cache-plan.md) §14). `enhancements_dlc_uncap_enumeration` (off by
default) turns `vsync` down when the discovery's first item is counted and puts the player's own value
back at the first of three signs that the enumeration is over: the last item counted, the engine's own
completion, or a menu frame with no item counted for two seconds. Measured on the same 1,402-package
library, over the same 2,807-item walk: **46.7 s → 15.96 s** (5.68 ms per item), the value read as
`true` and written back as `true` **1 ms** after the last item and 104 ms before the engine's own
completion, so no menu frame is ever presented uncapped. Both the read and the write happen on a host
thread — a guest thread must not touch the cvar registry — and the call count is unchanged at 2,807,
so nothing is skipped: the *title* still enumerates everything. The V-Sync row is still the player's:
nothing sets it at boot and nothing leaves it changed, which is why this is its own option rather than
something R7 does by itself.

Three measured facts, in the order they should weigh.

- **Gameplay timing is not frame-paced.** [scripts/acceptance/acceptance_song.ps1](../../scripts/acceptance/acceptance_song.ps1)
  with `REX_VSYNC=false` played the same song for **226 s** against 225 s with V-Sync on,
  with `Boot`, `SongList`, `Playing`, `Results` and `SongSeen` all true, no `[FATAL]` and a
  clean shutdown — so the title's song clock is its audio clock and a 2.4× faster frame
  rate does not move it. The loading loop and the song clock are two different clocks, and
  only the loop reads the frame.
- **The gain is real but host-dependent.** Repeated warm boots with `--vsync=false` came in
  at 49.3-76.6 s launch-to-menu against 78.8 s with V-Sync on: the phase is shorter every
  time, by how much is an hour-of-the-machine number
  ([known-issues.md](../reference/known-issues.md), "frame pacing" limit 4).
- **The fault that argued against recommending it is fixed** (2026-10-07). V-Sync-off runs
  died in `rex::system::XEvent::Set` with `event_ = -1`, which turned out to be an SDK
  use-after-free reachable in *any* boot but certain in a fast one: `ObDereferenceObject`
  created the object it was dereferencing and then released that creation's only reference,
  so an `XEvent` died while the guest's KEVENT still carried its handle and the slot was
  handed to a thread. [Patch 0012](https://github.com/gabrielofavero/rb-blitz-xenon-recomp/blob/c84757c93c715efb9c73584d80ae333e43a4ae9a/patches/rexglue-sdk/0012-stale-native-object-handles.patch)
  refuses a stashed handle that does not name an object of the type the dispatch header
  claims and no longer creates one in a dereference
  ([bringup-log.md](../history/bringup-log.md) B-016). Since then 13 of 13 V-Sync-off boots are
  clean, and the song acceptance passes with it both off and on. R7 still does not set `vsync` at boot
  and does not recommend a value — the row belongs to the player — and the one place the host moves it
  is the phase-only option above, which puts the player's own value back before the menu is drawn — but
  this page no longer has a reason to warn about it.

**The refresh.** The main menu's last row
([main-menu-flow.md](../engine/main-menu.md) §7.1) asks the host to
re-run the scan and rewrite `<cache_root>/dlc_library.cache`, and `--refresh_dlc_cache`
does the same at boot: both make the persisted enumeration a *fresh* answer for the
boot about to use it. Neither touches the title's own `songcache`, which is the title's
business — a package the scan has just discovered is a package the title has not read
yet, so its own discovery reads it and extends its own cache.

Since 2026-10-15 that entry has a switch of its own: Help & Options → Downloadable Content →
*Refresh Songs* (`general.refresh_music_library`, carrier `enhancements_refresh_music_library`,
**on by default since 2026-10-22**; it was off 2026-10-20 to 2026-10-22 and the row was named
*Refresh Music Library* until the 2026-10-22 rename). On shows the menu row; off hides it - with the hide master on or
off, and whatever the Interface ▸ Hide Items selection says, because the row is this feature's own
entry rather than one of the retail rows that list governs - and the payload stops repainting it.
Nothing else changes: a library whose tree changed is still re-scanned at the next boot, and
`--refresh_dlc_cache` still forces one. With the cache off the row is the title's own online entry and
this switch says nothing about it.

The retail **Download Content** row is restored as its own entry (owner request, 2026-10-20). R7 had
repurposed `splash_dlc` for the refresh, which took the retail label and action away; the payload now
clones that shipped case under `splash_dlc_store` whenever `interface.hide_download_content` is set to
*Visible*. The switch is on Interface → Main Menu and defaults to **Hidden**, so a fresh install keeps
the online-store entry out of the menu while it remains one toggle away. With the cache off the retail
`splash_dlc` row *is* `Download Content`, so the extra switch is not offered.

**The refresh runs on a worker; the press returns immediately (2026-10-24).** Reading every
container is the same per-file cost the cold boot pays, so an in-game refresh of the
1,402-package library is **30.2-31.0 s** — and it used to run on the thread that asked,
which is the frame, so the press froze the game for half a minute
([plans/song-cache-plan.md](../plans/cancelled/2026-10-10-song-cache-plan.md) §9.5). It now runs on a worker, and
two rules bound it ([src/fs/refresh_state.h](../../src/fs/refresh_state.h), pinned by
[tests/refresh_state_tests.cpp](../../tests/refresh_state_tests.cpp)): **one at a time** — a
second press while the scan is in flight rides the first instead of queueing a second
scan — and **published exactly once**, because two guest threads can reach the publish
point together.

The main-menu row and the RhythmVerse download popup both start the worker and
enter the normal connect screen without waiting on the game thread. The native
`StartEnumeratingContent` state (28, panel field `+56`) defers its advance at
`0x822CA460` while the host scan is running. The panel's state poll at `0x822CB618`
retries on each frame, publishes the finished list on the guest thread, and then
runs the original advance, which creates the aggregate enumerators and selects
`EnumeratingContent` (29). Drawing, input polling and audio continue during the scan.
No panel pointer or guest stack is retained between frames; leaving the panel
abandons its continuation. This also covers a pending store-install scan with the
host cache disabled.

Ordinary discovery starts native enumeration as soon as the source list is
published. The song catalog can build during native enumeration and mounting.
If the catalog is still pending when the native content manager becomes ready,
the connect panel keeps polling until it can open the menu with a current song
catalog. The panel preserves the last measured fill during that wait. Store
installs with pending receipts and package deletion retain the catalog check
before enumeration. The store acknowledges only the packages captured for
that attempt after the native poll advances.

Store ownership and song management reuse a persistent index for regular STFS
packages whose path, size, and modification time still match. Xbox uses its
storage provider to obtain those values. Other platforms use regular-file
metadata. The live source list supplies current package paths and guest names.
Explicit Refresh Songs reads packages again to catch edits that retain their
size and modification time, including when an incremental store scan is already
in flight. Missing, damaged or unverifiable records go through
the existing package reader, as do extracted and prepared folder songs. The
menu-music catalog continues to track its own stream and artwork eligibility.
During cold boot it can use those facts from a completed store inspection of
the same regular STFS file. Unavailable facts go through its own inspection.
Playback opens the package through the normal validation and mount route.

To verify warm reuse from saved logs, run
`python scripts/acceptance/check_xbox_warm_dlc.py COLD_LOG WARM_LOG` with the
same executable, profile, and STFS files. A known-good fixture should reread
zero packages. For a stress fixture with known rejections, pass
`--expected-retries N` to require reuse of all accepted packages and retries
for the recorded number of rejected packages. The checker reports discovery
time to menu and any catalog wait after native content is ready.
Use `--menu-music --expected-music-retries N` to verify the independently
measured music cache retries when both catalogs were cold on the first launch.

The deferred advance runs on the poll's live guest context and returns directly;
the newly entered enumeration state is first polled on the following frame. The
initial implementation used a temporary `CallFrame` (which initializes only
`r1`, `r13` and FPSCR) and polled the new state in that same frame. An owner run
crashed shortly after resumption (`rb_blitz_325.log`, guest read `0x00000005`);
the log does not identify the exact faulting instruction. The regression test now
checks live nonvolatile registers/LR and one native state operation per frame.
The generated connect record also labels waiting state 28 with the same content
token as state 29, preserving the genuine connection-state labels and the later
byte-neutral offline-prompt transform.

The old 15-second blocking wait and refresh-specific music teardown/resume are
removed. A slow scan now keeps the loading screen active rather than timing out
into an enumeration of the previous list. Explicit refresh still reads every
container header and rewrites the cache; this change removes the frame stall,
not that I/O.
Build and host-test validation do not establish runtime UI smoothness; both
refresh entry points still need an in-game check on a large library.

**Where the refreshed list lands, and why not on the worker.** The result is handed to the
public content-source service from a *guest* thread after the worker finishes. The worker owns scan output only; the guest poll replaces the SDK snapshot before enumeration. The service protects concurrent listing/opening, while attach/detach remains serialized with publication. The removed implementation used an unlocked `extra_content_library_` vector; that historical restriction no longer describes SDK ownership.
The menu also publishes through its own per-frame music poll
([src/hooks/shell_music.cpp](../../src/hooks/shell_music.cpp), `ShellMusic::Poll` — the hook
R9 already installs), which runs every frame the menu is up **with R9 on or off**, because
it is the title's own music. Measured: the publish lands on the first frame after the scan
finishes, **~10 ms**, in both configurations. The file-call hooks publish too, but the main
menu makes **no file call at all** once the row is pressed, so they are a second point and
not the only one. A refresh that finishes while the menu is not drawing is published when
it next is; the cache file is rewritten on the worker either way, and that is the half the
next boot reads.

**The row the player presses.** The row's action becomes
`{do {file_exists "songcache:/rbbz_dlc_refresh"} "zzz…"}`: the title's own `file_exists`
on a name no file has, padded back to the action it replaces. `songcache:` is the part
that was measured: a name under the game-data mount (`d:/…`) is answered out of the ark
the title already has mapped and never becomes a guest file call at all, while a device
the title owns is asked through `NtCreateFile`/`NtQueryFullAttributesFile` — which is
where [src/hooks/dlc_refresh.cpp](../../src/hooks/dlc_refresh.cpp) hears it and starts the
scan. Measured end to end on 2026-10-06 with the library
above: the press logged `refresh asked for from the main menu
("songcache:\rbbz_dlc_refresh")`, started the scan, and rewrote the
cache file (its modification time moved from the previous boot to the press); ~15 s in
that run, **30.2 s** on the same library on 2026-10-10, and no longer on the frame's
time (the paragraph above).

**What the row and the discovery screen say.** The row's action is what R7 rewrites, and
its *text* is rewritten too. Both labels R7 changes live in the game's own English locale
(`ui/locale/eng/gen/locale_keep.dtb`, 76,726 bytes), which is larger than one 64 KiB
archive read — so for a long time the row kept the label the title ships for it,
`DOWNLOAD CONTENT`, an online-store name for something that now refreshes a library.

Making that edit land took two corrections, both measured 2026-10-10
([plans/song-cache-plan.md](../plans/cancelled/2026-10-10-song-cache-plan.md) §11). **(1) The continuation is an
archive offset, not a guest address.** The rule used to require the second read to land
immediately after the first *in guest memory*; the title reads its archive into a pool of
buffers, and the locale's second block arrived in a buffer **192 KiB away** from the end of
the first, so the file was refused on every boot. It is now identified by the archive offset,
assembled in a host buffer, and written back into the block the second read carries — only
that one, because the guest has already copied the first block out by then, and patching it
produced a file half old and half new (the label's four new bytes became a four-byte hole)
and a guest that dereferenced garbage. **(2) The bytes pay from the *last* `#ifdef HX_PS3`,
not the first.** The locale carries 21 of them; the first sits at byte 130, in the block that
cannot be patched, and the last at 75,628, in the block that can. Every one of them is
equally unused, so which one gives the bytes up costs nothing — only *that* it has not
already been read past.

The read that *completes* the file is the one the edit runs on
([src/hooks/menu_filter.cpp](../../src/hooks/menu_filter.cpp) keeps the read that cut a `.dtb`
short and completes it when the next read resumes at the following archive offset). R7
rewrites:

| Entry | Ships as | R7 draws |
| --- | --- | --- |
| `splash_dlc` — the main menu row the refresh job is given | `Download Content` | `Refresh Song Library` |
| `server_connect_enumerating_content` — the connect panel's status line while it enumerates | `Discovering Downloadable Content` | `Loading Song Cache`, only when this boot's enumeration came out of the cache |

The second is conditional on `dlc: CacheServedThisBoot()`: when the host answered from the
file it wrote last boot there is no discovery happening, and the screen says what it is
really doing. Both edits are byte-neutral like the rest of the module (the label's growth
or shrinkage is paid for, or parked in, the name of an `#ifdef` the loader already skips)
and both retarget the title's content-database row for the file, so a patched locale is
still the file the title knows.

Both are **verified in game (2026-10-10, `out/drive-ui/p3d-*.png`)**: the main menu's last row
reads `REFRESH SONG LIBRARY` — it had read `DOWNLOAD CONTENT` for as long as R7 has existed,
and the boot log carries `relabelled the downloadable-content row "Download Content" to
"Refresh Song Library"` followed by `patched a file spanning two reads at ark offset
315592934` — and a boot whose enumeration came out of the cache draws `Loading Song Cache` on
the discovery screen instead of `Discovering Downloadable Content`.

**The current progress bar.** Startup, Refresh Songs, and discovery after a
store install share the connect panel's native bar. The panel shows a status
while scanning or indexing and keeps the last measured fill while a total is
unavailable. Aggregate enumeration occupies the first 45%, native mounting
occupies the next 45%, and counted graphics preparation can advance the fill to
99%. The usable-menu receipt closes the attempt at 100%. Leaving discovery
with Back ends the attempt at its current progress. Native phase counters and
the panel's offline, retry, and failure actions retain their own state.
[Run and verify DLC-PROGRESS-01](../plans/todo/2026-12-13-end-to-end-testing-plan.md#startup-and-setup-choice-coverage).

**Historical progress implementation, October 2026.** The discovery screen also has a progress bar — on PS3 and on the
360 build alike, it is the same asset: `ui/net/gen/server_connect.milo_xbox` carries
`progress_bar.grp` and `content_percent.lbl`, and a Flow whose own comments read *"How
much content we've enumerated so far"* / *"How much content we need to enumerate, -1 if
we're not enumerating right now"*. Nothing in the DTA sets those two values, so the
engine's own code does — through one small object,
[src/hooks/content_progress.cpp](../../src/hooks/content_progress.cpp) hooks
`SetTotal`/`Increment`/`Complete`. **Measured 2026-10-10
([plans/song-cache-plan.md](../plans/cancelled/2026-10-10-song-cache-plan.md) §9.4, §12):** this build's engine calls
`SetTotal` exactly **once, after** the whole enumeration, with a total of **0** — which the
Flow reads as "not enumerating" and hides the bar for — and `Increment` is **never called at
all**, so the bar could not be drawn while the discovery ran no matter what total the host
substituted at that call. With R7 on the host does the counting instead: the enumeration is
2,807 XAM app messages (`XamAppEnumerateContentAggregate`, message 0x0002000E), the guest
reaches that handler through imports it really has (`XMsgStartIORequestEx`,
`XMsgInProcessCall`, `XMsgSystemProcessCall`), and the host counts them and pushes
`current_content`/`total_content` into the panel with the engine's own push — no SDK source
is touched. The bar then animates: measured, one item per presented frame, 0 → 100% in
46.7 s, and the fill grew 242 → 786 → 1,514 cyan pixels across three captures
(`out/drive-ui/p2-*.png`).

## 4.4 Historical loading pipeline (P6, 2026-10-14)

This section supersedes the cache defaults, status/progress and pacing rules in the dated
2026-10-06/10 measurements above. Those numbers remain historical evidence, not the incremental
benefit of Cache On today. Both cache and loading-phase uncapping default **On**; emulated mount
delay defaults to zero independently of either toggle. Cache Off scans headers on every launch
but keeps accurate progress and the separately selected pacing policy.

The **host cache** stores the flat library's content list. It still fingerprints every file and
does not cache structured-root traversal, guest enumeration, STFS mounts or song metadata. The
former production loader was `src/fs/dlc_cached_library.h`, shared by boot,
refresh and the retired `tools/dlc_cache_benchmark.cpp`. The
[2026-10-27 comparison](../performance/dlc-cache-comparison-2026-10-27.md) separates
warm scans, a first-access scan, cache creation and cache hits. Logs name effective roots,
content type, hit/miss reason, counts, fingerprint/load/scan/verification/write times and write
outcome. Existing enhancement/settings boot logs identify the setting's source; changing the
in-game Cache DLC Library row still requires restart.

Version 2 adds a checksum over the complete cache body. Missing, old-version, truncated, corrupt,
root/type/fingerprint-mismatched caches fall back to scanning. An unreadable root, rejected entry
or tree change during scanning prevents persistence of a partial answer. Writes use the shared
atomic writer: failure preserves the previous destination and leaves the scanned library usable.
The fingerprint remains path/size/mtime based; editing bytes while deliberately preserving all
three is not detected without explicit refresh. The checksum detects cache-file corruption,
not this separate limitation of source fingerprints.

The **guest songcache** is a separate file under
`<user_data_root>/<XUID>/5841122D/00000001/songcache/songcache`. A host hit does not imply that
file exists or contains all current packages. `content_pipeline` logs observed songcache reads,
metadata reads, writes, completed-item results, native subphase completion and usable-menu time.
IO durations are time inside the host read/write call, **not** all guest parsing or mount time.
STFS mount log timestamps bracket work; there is no isolated parser CPU timer.

**Final installed acceptance (2026-10-14: one installer, seven boots, `out/_swap/p6/final-*`).**
The card changes only on a real hit: the same one-package library and settings boot cold as
*Discovering Downloadable Content* (5.286 s pipeline, 2 metadata reads) and warm as **Loading
Cached Content List** with `host_cache_hit=true` and **0** metadata reads — the guest's own file is
what serves it (`songcache_reads=1`). Every content shape (none, one flat package, structured only,
mixed, and 1,773 flat packages) reached a usable menu, and the mixed leg's `YOUR SONGS` capture
draws the library's own rows (`final-mixed/shots/songs.png`).

For the 1,773-package library the **guest's file held 0 packages** — a 16-byte version-11 record —
and stayed there: the warm twin, with the host cache in place, sampled the same file every 2 s for a
60 s settle window and it never changed (30 samples, mtime untouched). The guest still enumerated
3,546 items and still issued 3,546 metadata reads on both boots, so what the host cache removes is
its own header scan and nothing of the guest's. The two large legs also show how much of the boot is
storage, not parsing: same library, same binaries, host I/O inside those reads **6,130.5 ms** cold
against **138.0 ms** warm, and the phase after the last enumeration **336.9 s → 94.1 s**. Always read
"warm" here as *the host cache file*; the OS filesystem cache is uncontrolled, and the warm leg
logged unexplained extra package mounts (5,039 by its menu, 5,261 after the settle) against the cold
one's 3,546. Host-cache On describes the *host's* header scan; it says nothing about the guest's own
cache, and a package count is not a playable song (see
[known-issues.md](../reference/known-issues.md) for the DLC song-start fault).

On an actual host hit, the English locale key `server_connect_enumerating_content` in
`ui/locale/eng/gen/locale_keep.dtb` says **Loading Cached Content List**. Cold, Off and refresh
boots keep **Discovering Downloadable Content**. The installed settings provider edits the
whole generated locale record before archiving it; it no longer relies on a split-read edit
reaching already-consumed bytes. Non-English originals are preserved. The fallback split-read
hook commits checksum changes only after delivering the edited bytes; rejected edits previously
changed the expected digest anyway and could produce `XamShowDirtyDiscErrorUI`.

Progress uses each actual SDK aggregate enumerator's item count, including structured and user
content. Handles can interleave. Only successful completed items count; pending submissions,
terminators and failures do not. Each batch is bounded and monotonic, and a new attempt resets
the model. **The numbers are the title's own loading screen's (2026-10-15, owner request):**
the connect panel's Flow reads `current_content` / `total_content`, and the host pushes the
per-attempt sums through the engine's own push (`sub_82759190`) once per whole percent — no host
overlay is drawn (P6's is retired). Measured with the owner's 1,773-package library
(`out/_swap/dlc-native-bar/bar-2`): 3,546 items in 14.4 s, pushes at 0/25/50/75/100 % and none
after 15:06:19.5, the drawn fill growing 196 → 1,284 counted cyan pixels across shots 02–07. At
the engine's own end-of-enumeration call (`SetTotal`, 3,546 here — 0 in the 2026-10-10
measurement) the host stops pushing; the engine resets the same bar and its own `Increment`
calls refill it through the mounting phase (shots 08 → 114, still climbing when the leg was
killed). Either way the phase's words are the title's own locale entries. Record:
[native-discovery-bar.md](../plans/finished/2026-10-15-native-discovery-bar.md).

Pacing now stays uncapped through enumeration and finalization, restoring the player's value
when UIManager observes `splash_screen` / `splash_panel` available with no transition pending.
Native `Complete` hides the overlay (the connect panel can become an offline/login dialog), but
does not restore pacing early. The former last-item and two-second-idle guesses are removed.
Restoration is asynchronous: this guarantees a request at the verified menu boundary, not that
no menu frame can ever be presented uncapped. Turning uncapping Off leaves V-Sync untouched.

Installed measurements and the controlled trial table are in
[P6's execution record](../plans/finished/2026-10-14-installed-game-fix-prompts.md#p6--execution-record-2026-10-14).
Evidence is under `out/_swap/p6/`. Existing DLC song-start faults remain separately tracked in
[known-issues.md](../reference/known-issues.md); package counts alone do not prove playable songs.

## 5. Historical acceptance results and limits

The dated R7 cache toggles and refresh-file results below describe retired
builds. The title's own `songcache` and native discovery remain relevant.

- **Verified in game: the boot R7 is for (2026-10-06).** With `enhancements_dlc_cache`
  on and the same 1,402-package library: a boot with no title `songcache` mounted all
  1,402 packages and reached the main menu in **390 s** (against **662 s** with the SDK's
  100 ms mount latency left in place, and 11 minutes before R7 existed); the title then
  wrote its own 1.1 MB `songcache`, and the next boot mounted **no** package and reached
  the menu in **57.5 s**, of which R7's host cache saves the 14.5 s the walk would have
  cost. A full acceptance run in that cold state
  (`scripts/acceptance/acceptance_song.ps1 -DlcLibrary` on `155`) reported `Boot`, `SongList`,
  `Playing`, `Results` and `SongSeen` all true with a 225-second playback and no
  `[FATAL]`, and the refresh row's press re-scanned the library and rewrote the cache
  (§4.2). With the toggle off, the delay is the SDK's own default and the enumeration is
  scanned as before, so the faithful boot is the one this project had before R7.
- **Verified in game: R7's frame pacing for the discovery (2026-10-10).** The title's own discovery
  advances one item per *presented* frame, so `enhancements_dlc_uncap_enumeration` (off by default)
  turns the SDK's own `vsync` down for as long as that enumeration lasts and puts the player's value
  back at the last item. Measured on the same 1,402-package library and the same **2,807-item** walk:
  **46.7 s → 15.96 s** (5.68 ms per item), with `the frame rate is free for the discovery (vsync false,
  was true)` 7 ms after the first item and `the frame rate is the player's own again (vsync = true)`
  1 ms after the last — 104 ms before the engine's own completion, so no menu frame is presented
  uncapped. The call count is unchanged, i.e. nothing is skipped, which is the whole point: batching the
  walk instead is closed by measurement ([plans/song-cache-plan.md](../plans/cancelled/2026-10-10-song-cache-plan.md) §13), and
  fast-forwarding it is closed by the absence of any proof that the song list survives
  (§14.5). `scripts\acceptance\acceptance_dlc.ps1 -DlcLibrary <flat library> -ExpectedSong "LYCANTHROPE"
  -Extra "--enhancements_dlc_cache=true;--enhancements_dlc_uncap_enumeration=true"` then passed with the
  pacing armed and restored inside the leg, the library's song on the guest's own list, and that song
  absent from its control leg — the leg needs `-BootTimeoutSec 900 -ScreenTimeoutSec 900`, because a
  fresh `user_data_root` is a cold `songcache` and that boot mounts the whole library before the list
  appears. A **cold** boot is not the measurement of what the option buys: there the frame is busy
  mounting (2,856 `Loading STFS header file` mounts) rather than waiting on the display, which is why
  the warm boot above is the number to quote.
- **Verified in game with a flat library (2026-10-05).** A 1,402-container library —
  1401 of them `CON` saved-game packages (RB3 936, RB2 214, RB1 251) and one a
  `LIVE` marketplace package — joined `game/dlc` as `--dlc_library`. The hook
  reported 1402 library packages (`45410829/00000002 x252, 45410869/00000002 x214,
  45410914/00000002 x936`), the §2.1 adaptation reported 1401 of them presented as
  content type `00000002`, the guest's own enumerator returned all of them (`added 1403
  items (device=0, type=00000002)` — those 1402 plus the RB3 soundtrack), and it then
  opened every one (2806 `Loading STFS header file` mounts) with no `[FATAL]`. Read as
  their own saved-game type instead, the same folder is enumerated and mounted the same
  way and reaches **no** song list, which is what the adaptation is for. A flat
  library's songs list and *play*: `scripts/acceptance/acceptance_song.ps1 -DlcLibrary … -Song 2
  -SongName "155"` reports `SongList`, `Playing`, `Results` and `SongSeen` all true
  with a 225-second playback envelope (a custom `CON` out of the folder, played to its
  results screen), and the screen-driven `scripts/acceptance/acceptance_dlc.ps1 -DlcLibrary …`
  passes with the library's song on the list. Evidence: `out/m8-play5/` (playback),
  `out/m8-harness/` (the acceptance pass) and `out/m8-full/` (the whole folder's logs).
  A folder this large is near the acceptance harness's limit — at 3840x2160 the OCR of
  a frame can exhaust memory while ~2000 containers are mounted, so the whole-folder
  leg is read from the log rather than from the screen. The two host halves are pinned
  by [tests/dlc_library_tests.cpp](../../tests/dlc_library_tests.cpp) (78 checks).

- **Verified in game (2026-10-03).** What is proven host-side: the layout
  ([tests/dlc_layout_tests.cpp](../../tests/dlc_layout_tests.cpp), and the real `game/dlc`
  tree reports 21 packages and 0 rejected entries) and the patch set
  ([patches/rexglue-sdk/0006-content-container-packages-and-extra-content-root.patch](https://github.com/gabrielofavero/rb-blitz-xenon-recomp/blob/c84757c93c715efb9c73584d80ae333e43a4ae9a/patches/rexglue-sdk/0006-content-container-packages-and-extra-content-root.patch),
  which applies to the pinned checkout). The guest's own song list is the only thing
  that proves the enumeration and the mount, and
  [scripts/acceptance/acceptance_dlc.ps1](../../scripts/acceptance/acceptance_dlc.ps1) now drives it:
  `XamContentAggregateCreateEnumerator: added N items` must be non-zero and a song
  only the DLC package carries must be on the song list, read with Windows OCR,
  with a control leg at a `--dlc_root` that does not exist where the song must be
  absent. On this dump the positive leg reports `dlc: 21 package(s)` and `added 1
  items`, and the list carries All-American Rejects' "Kids in the Street"; the
  control leg reports no packages and 0 items, and the list is the three bundled
  songs alone. Evidence: `out/m7-dlc/`. Re-run 2026-10-05 against the
  library-capable harness and hook (§2.1): both legs still pass — 21 packages, one
  aggregate item and the song on the list; the absent-root leg 0 packages, 0 items and
  the song absent. Evidence: `out/m8-default/`.
- **The container probe needs the entry's full path (fixed 2026-10-03).** The first
  cut asked `IsContentPackageFile(file_info.path)`, but
  `rex::filesystem::ListFiles` reports the entry's **parent** in `FileInfo::path`
  and the entry name in `FileInfo::name` (`GetInfo` does the same), so the check
  tested the directory and rejected every STFS package. The hook found the packages
  (21 in this dump) and mounted the root, yet the guest's aggregate enumerator added
  0 items and no song list carried DLC. `file_info.path / file_info.name` is the fix,
  carried in patch 0006 ([patches/README.md](https://github.com/gabrielofavero/rb-blitz-xenon-recomp/blob/c84757c93c715efb9c73584d80ae333e43a4ae9a/patches/README.md)).
- **Only the content API route.** The SDK scans `game:\Content\0000000000000000\…` for
  the enumerator, but opening those items resolves through the content manager's roots
  and not against the game tree, so that directory is not a DLC source. It was not one
  before this change either.
- **One directory, no profile split.** The extra root has no xuid level and no
  `Headers` level: packages dropped there cannot carry a display name or a license
  mask of their own. Their license comes from the container's own license entries
  instead, which is where `InstallContent()` reads the bits it writes into a `.header`.
- **The SDK's `InstallContent()` still has no caller.** Extracting a package into the
  content root is not needed while the packages can be mounted where they lie.

## Manage installed songs in landscape

Open **Play → My Songs**, highlight a song and press **X** on a controller or
**M** on a keyboard. Change the binding under **Help & Options → Controls →
Menu Bindings → Music Library Options → Manage Songs**. An installed
RhythmVerse offer also carries **Manage**. Hide removes that song from ordinary
library rows and background rotation. Unhide All Songs under **Help & Options →
Game → Menus & Prompts → Music Library & Store** restores hidden songs and
keeps existing files and scores.

The Manage page shows the installed cover, album details and five instrument
difficulty meters beside the actions. With Mouse Support enabled, click the
Manage footer or an action row, and use the wheel to move through rows.
**See Package** opens the same song list and detail view used by Search in
Retail and Ultimate. It shows the exact pack membership, including hidden
songs. Select a member to manage it or go back to the original Manage page.
In the Ultimate landscape library, **Ctrl+F** (**Command+F** on macOS) also
opens Search alongside the normal Search binding.

**Hide Song** applies to the selected song. **Delete Song** removes
its single-song DLC source, and **Delete Package** removes all tracks in a
multi-song package, including hidden tracks. Choose
**Refresh** when prompted to run the same in-game library discovery used after
a RhythmVerse download. The game resumes normal song selection after discovery.

An extracted Xbox DLC package is deleted as a folder. For a supported loose
song folder, such as a `song.ini` directory or an extracted PS3 song pack, Delete
removes the original folder and all of its files. Its prepared cache remains
under normal cache cleanup. Built-in songs have a disabled Delete action. The local
`song_management.json` stores hide preferences and observed DLC dates. First
Seen is the first recorded discovery. Installed is a verified store install.
