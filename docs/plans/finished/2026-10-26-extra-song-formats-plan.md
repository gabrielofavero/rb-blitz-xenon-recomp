# Extra song formats as Blitz DLC

The baseline SDK links below are historical references. See §3.2 for the public
content-source and filesystem interfaces used by the current build.

**Finished 2026-11-29.** Automatic discovery, expanded PC audio and chart
support, and the PS3 package and asset paths passed Windows validation.
The final in-game retest passed the release-year, playback gain, quit
transition, and Landslide discovery checks. Section 11 records the host
and guest results. Sections 9 and 10 retain the remaining platform, format,
and performance coverage.

## 1. Recommendation and scope

**Support compatible song formats automatically.** Adding PC or PS3 songs to
a configured DLC folder is enough to request import. Detect them during
startup and Refresh Songs. Discovery uses the existing Xbox STFS and
extracted-pack paths alongside the new providers.

Continue the PC chart and audio work from the verified folder and archive
pilots. Bring up genuine extracted PS3 Rock Band DLC, then add direct custom
PS3 `.pkg` discovery through the same song preparation path. Evaluate owned
retail DLC once the custom path has a verified package and asset contract.
Each tier earns its own playback and performance evidence.

The critical distinction is **source reader versus playable Blitz content**.
YARG parses sources into its own chart, audio mixer and renderer. Blitz runs an
Xbox guest expecting Rock Band DTA, MIDI, MOGG and platform assets. Recognizing
a folder or mounting an archive does not establish playback.

| Id | Success requirement |
| --- | --- |
| R1 | Sources appear in Your Songs through normal DLC enumeration. No CON creation, player-run converter or separate browser. Internal derived files are allowed. |
| R2 | Preserve timing and authored compatible guitar, bass, drums, vocals and keys. Derive availability from events, not only difficulty metadata. Do not invent missing notes or silently map rhythm/co-op/GHL/pro parts to standard rails. |
| R3 | Keep normal guest loading, scoring, powerups, pause, replay and results. Stereo mixes are acceptable with an explicit loss of stem isolation. |
| R4 | Keep stable package/song identities, mixed-library enumeration, guest songcache, Refresh Songs, Downloaded and menu music consistent. |
| R5 | External sources are read-only, including low-level guest file opens. A failed item must not block healthy neighbors. |
| R6 | No whole-library media decode, encode or chart generation on each boot. Bound workers, memory and I/O; keep preparation off render/audio threads. |
| R7 | Discover compatible sources on startup and Refresh Songs through existing loading routes. |
| R8 | Publish a tested format/codec/part matrix; do not promise all YARG content or all PS3 DLC. |

## 2. Reproducible upstream evidence

Inspected on 2026-11-13 using shallow source checkouts outside the repository.
No upstream code/assets were added. Pin the parent and its Core submodule rather
than comparing unrelated branch heads:

| Reference | Inspected commit |
| --- | --- |
| YARG `master` | [`f5bfbe6996b4af35722d4204a93c6cc5c8f52a45`](https://github.com/YARC-Official/YARG/tree/f5bfbe6996b4af35722d4204a93c6cc5c8f52a45) |
| Its Core submodule, primary evidence | [`3beb94e526558134145bcd3e409428f759001a40`](https://github.com/YARC-Official/YARG.Core/tree/3beb94e526558134145bcd3e409428f759001a40) |
| YARG `dev`, cross-check | [`3e229311482b0ec8031eff1df875b7ad38e87159`](https://github.com/YARC-Official/YARG/tree/3e229311482b0ec8031eff1df875b7ad38e87159) |
| Its Core submodule | [`2f3900cf91aa141149d60cb122e88876e1709abb`](https://github.com/YARC-Official/YARG.Core/tree/2f3900cf91aa141149d60cb122e88876e1709abb) |

### 2.1 What YARG actually reads

| Source | Observed reader behavior | Consequence for Blitz |
| --- | --- | --- |
| PC folders | [IniBase](https://github.com/YARC-Official/YARG.Core/blob/3beb94e526558134145bcd3e409428f759001a40/YARG.Core/Song/Entries/Ini/SongEntry.IniBase.cs) lists `notes.mid`, `notes.midi`, `notes.chart`, and UltraStar `notes.txt`. Standard stem extensions are Opus, Ogg, MP3, WAV and AIFF. | Start with INI + standard MIDI + Ogg. Neither a MIDI extension nor YARG codec support proves guest compatibility. UltraStar is deferred. |
| Discovery | [CacheHandler.ScanDirectory/ScanFile](https://github.com/YARC-Official/YARG.Core/blob/3beb94e526558134145bcd3e409428f759001a40/YARG.Core/Song/Cache/CacheHandler.cs#L636) classifies folders, extracted `songs/songs.dta`, updates/upgrades, SNG/YARGSONG and otherwise tries CON. Recognized song folders stop further descent. | Classify sources deterministically instead of treating every stem/art file as a DLC candidate. Preserve our existing STFS reader. |
| Xbox packages | [CONFile](https://github.com/YARC-Official/YARG.Core/blob/3beb94e526558134145bcd3e409428f759001a40/YARG.Core/IO/ConHandler/CONFile.cs) recognizes CON/LIVE/PIRS and reads STFS listings; extracted packages have separate entry groups. | Already covered by our SDK; use it as the control. |
| Extracted PS3 | [UnpackedConsolePackageEntryGroup](https://github.com/YARC-Official/YARG.Core/blob/3beb94e526558134145bcd3e409428f759001a40/YARG.Core/Song/Cache/CacheGroups/UnpackedConsolePackageEntryGroup.cs) chooses PS3 from `.mid.edat` beneath an extracted songs tree. [UnpackedRBPKGEntry](https://github.com/YARC-Official/YARG.Core/blob/3beb94e526558134145bcd3e409428f759001a40/YARG.Core/Song/Entries/RBCON/SongEntry.UnpackedRBPKG.cs) rejects NPD-marked encrypted MIDI, parses decrypted MIDI bytes, and requires MOGG. | Its class name does not imply an encrypted PKG reader or EDAT decrypter. Support extracted/decrypted sources first. |
| MOGG | [RBCONEntry.ValidateMoggHeader/LoadAudio](https://github.com/YARC-Official/YARG.Core/blob/3beb94e526558134145bcd3e409428f759001a40/YARG.Core/Song/Entries/RBCON/SongEntry.RBCON.cs#L166) admits versions `0x0A` and YARG-specific `0xF0`; other versions fail its support test. | Do not infer retail encrypted PS3 audio support. Prove guest header, channel and seek compatibility separately. |
| SNG | [SngFile](https://github.com/YARC-Official/YARG.Core/blob/3beb94e526558134145bcd3e409428f759001a40/YARG.Core/IO/SngHandler/SngFile.cs) reads SNGPKG, version, metadata, offset/length listings and a mask. [SngFileStream](https://github.com/YARC-Official/YARG.Core/blob/3beb94e526558134145bcd3e409428f759001a40/YARG.Core/IO/SngHandler/SngFileStream.cs) exposes seekable subfiles. | Add an indexed provider feeding the PC adapter. Do not assume ZIP or unpack all audio into memory. |
| YARGSONG | [YARGSongFileStream](https://github.com/YARC-Official/YARG.Core/blob/3beb94e526558134145bcd3e409428f759001a40/YARG.Core/IO/YARGSongFileStream.cs) handles a YARGSONG wrapper before the SNG reader. | Needs a separate seek-correct stream layer and fixtures. Renaming to SNG is insufficient. |
| PS3 art | [YARGImage.LoadPS3DXT](https://github.com/YARC-Official/YARG.Core/blob/3beb94e526558134145bcd3e409428f759001a40/YARG.Core/IO/Images/YARGImage.cs#L55) swaps pairs in the payload after a 32-byte header before interpreting DXT. | Useful converter evidence, not proof that a renamed PS3 texture works in the Xbox guest. |

The dev cross-check retains encrypted-EDAT rejection and the MOGG version gate.
Its file dispatcher still selects SNG/YARGSONG or CON. **No raw PS3 `.pkg`
reader was found in the inspected branches.** Dev expands adjacent features
including UltraStar; those do not expand this plan's initial scope. These are
conclusions about the pinned source, not every launcher tool or future release.

### 2.2 Architecture worth reproducing, and reuse limits

YARG separates quick cache restore from full validation/discovery, and records
bad-song reasons. Our cache must additionally coordinate with the guest and
detect relevant edits. Do not import YARG's serialized cache or assume its
lightly validated quick restore meets this plan's requirements. See
[CacheHandler](https://github.com/YARC-Official/YARG.Core/blob/3beb94e526558134145bcd3e409428f759001a40/YARG.Core/Song/Cache/CacheHandler.cs).

[UnpackedIniEntry.LoadAudio](https://github.com/YARC-Official/YARG.Core/blob/3beb94e526558134145bcd3e409428f759001a40/YARG.Core/Song/Entries/Ini/SongEntry.UnpackedIni.cs)
loads separate stems into a host mixer. The Unity
[BassAudioManager](https://github.com/YARC-Official/YARG/blob/f5bfbe6996b4af35722d4204a93c6cc5c8f52a45/Assets/Script/Audio/Bass/BassAudioManager.cs)
uses BASS and an Opus plugin. That does not replace Blitz's guest MOGG decoder.
Prefer guest-compatible assets over another playback clock/mixer whose pause,
seek, muting and powerups would need reimplementation.

Core is C# targeting netstandard2.1
([project](https://github.com/YARC-Official/YARG.Core/blob/3beb94e526558134145bcd3e409428f759001a40/YARG.Core/YARG.Core.csproj));
this project is C++. Upstream
[Core's license](https://github.com/YARC-Official/YARG.Core/blob/3beb94e526558134145bcd3e409428f759001a40/LICENSE)
is LGPLv3, while local source headers specify GPL-2.0-only. Resolve license and
dependency compatibility before copying, translating or linking upstream code;
none is imported here. Prefer native readers based on documented formats and
explicit fixtures, with provenance recorded. A translated parser still needs
that review. Do not add Unity/.NET/BASS solely to obtain the readers.

### 2.3 Onyx source review (2026-11-29)

Inspected Onyx at [commit `033b4be7a26c967de28119cc5ebfb0733d4e112d`](https://github.com/mtolly/onyx/commit/033b4be7a26c967de28119cc5ebfb0733d4e112d).
The source snapshot and tree index are in `out/native-song-folders/onyx-study/`.
The implementation and fixture results are recorded in §11.

| Layer | What Onyx does | Consequence for Blitz |
| --- | --- | --- |
| PKG container | Dispatches on PS3 package magic. The reader has separate finalized and debug paths, decodes the item table, and exposes entries as files. Opening a finalized entry materializes its decrypted bytes. [Import dispatch](https://github.com/mtolly/onyx/blob/033b4be7a26c967de28119cc5ebfb0733d4e112d/haskell/packages/onyx-lib/src/Onyx/Import.hs#L262-L292), [PKG reader](https://github.com/mtolly/onyx/blob/033b4be7a26c967de28119cc5ebfb0733d4e112d/haskell/packages/onyx-lib/src/Onyx/PlayStation/PKG.hs#L269-L329) | A direct source provider is feasible. Validate sizes, offsets, counts, paths and supported revisions independently. Read only the selected assets in bounded chunks. |
| Rock Band layout | The import route prepares `USRDIR`, finds `songs/songs.dta` under its child groups, and passes each Rock Band group to the same song reader used for extracted Xbox content. That reader accepts plaintext MIDI under a `.mid.edat` name and treats encrypted folder input as unsupported. [Group dispatch](https://github.com/mtolly/onyx/blob/033b4be7a26c967de28119cc5ebfb0733d4e112d/haskell/packages/onyx-lib/src/Onyx/Import.hs#L272-L287), [Rock Band reader](https://github.com/mtolly/onyx/blob/033b4be7a26c967de28119cc5ebfb0733d4e112d/haskell/packages/onyx-lib/src/Onyx/Import/RockBand.hs#L129-L221) | Refactor the existing PS3 song adapter to consume a bounded folder or package view. Preserve each DTA group and isolate a bad record from its neighbors. |
| MIDI and license | The package path handles NPD/EDAT separately from the container, selects a game-specific profile from the embedded content ID, and invokes the bundled NPData codec. It derives the Rock Band profile from the package group and checks for a matching RAP. Its license-type-2 branch reports a missing RAP and leaves that EDAT unreadable. The title allowlist includes RB1 and RB3 IDs. [EDAT selection and dispatch](https://github.com/mtolly/onyx/blob/033b4be7a26c967de28119cc5ebfb0733d4e112d/haskell/packages/onyx-lib/src/Onyx/PlayStation/PKG.hs#L332-L468), [NPData interface](https://github.com/mtolly/onyx/blob/033b4be7a26c967de28119cc5ebfb0733d4e112d/haskell/packages/onyx-npdata/src/Onyx/PlayStation/NPData.hs#L215-L244) | Start with plaintext custom MIDI, then prove the custom EDAT profiles seen in fixtures. For protected retail content, test with the owner's matching local license where required. A readable PKG establishes container access. Song access still depends on the inner files. |
| Audio and platform assets | Quick Convert can decrypt or retain MOGG, converts PS3 art for Xbox, and renames MILO. Its full importer can parse MILO data. The RB build can retain suitable MOGG or produce it from decoded and merged audio. The importer also has a Bink route. [Quick Convert Xbox output](https://github.com/mtolly/onyx/blob/033b4be7a26c967de28119cc5ebfb0733d4e112d/haskell/packages/onyx-lib/src/Onyx/QuickConvert/RockBand.hs#L513-L533), [MILO import](https://github.com/mtolly/onyx/blob/033b4be7a26c967de28119cc5ebfb0733d4e112d/haskell/packages/onyx-lib/src/Onyx/Import/RockBand.hs#L306-L315), [Rock Band audio build](https://github.com/mtolly/onyx/blob/033b4be7a26c967de28119cc5ebfb0733d4e112d/haskell/packages/onyx-lib/src/Onyx/Build/RockBand.hs#L546-L585) | Classify audio independently of EDAT. For each encountered variant, compare preserving bytes through Blitz's existing guest path with preparing a validated compatible MOGG. Keep native channel assignments. Use actual MILO, lip-sync, art and Bink fixtures to decide which paths are needed. |
| PC stems, codecs and charts | Folder import selects named stems and accepts Ogg, Opus, MP3 and WAV inputs. Quick Convert also transcodes FLAC. Its general audio layer uses FFmpeg readers and a Vorbis encoder. The chart tools have explicit tap-to-HOPO and open-note removal transformations. [Stem importer](https://github.com/mtolly/onyx/blob/033b4be7a26c967de28119cc5ebfb0733d4e112d/haskell/packages/onyx-lib/src/Onyx/Import/FretsOnFire.hs#L277-L335), [Audio layer](https://github.com/mtolly/onyx/blob/033b4be7a26c967de28119cc5ebfb0733d4e112d/haskell/packages/onyx-lib/src/Onyx/Audio.hs#L509-L552), [Quick Convert audio and chart transforms](https://github.com/mtolly/onyx/blob/033b4be7a26c967de28119cc5ebfb0733d4e112d/haskell/packages/onyx-lib/src/Onyx/QuickConvert/FretsOnFire.hs#L183-L305) | Added codecs and stems have a concrete preparation route. Chart import and gameplay fidelity need separate verdicts. Admit a semantic mapping after a guest comparison and keep lossy remaps explicit. |

The [RhythmVerse RB3 PS3 catalog](https://rhythmverse.co/songfiles/game/rb3ps3)
is a source of candidate custom fixtures. Inspect the actual package and
nested file signatures for each sample. Onyx's [PKG writer](https://github.com/mtolly/onyx/blob/033b4be7a26c967de28119cc5ebfb0733d4e112d/haskell/packages/onyx-lib/src/Onyx/PlayStation/PKG.hs#L548-L598)
emits the debug revision. Track container revision and inner license type
independently. Onyx's [release history](https://github.com/mtolly/onyx/blob/033b4be7a26c967de28119cc5ebfb0733d4e112d/haskell/CHANGES.md)
records imports of custom and official PKGs. The observed allowlist and
license checks make some retail Rock Band song DLC a credible pilot, with
coverage determined per title, region and asset variant. Blitz-specific PS3
content IDs are absent from that allowlist. The [Blitz base-game package record](2026-10-19-button-layout-hotswap-plan.md)
identifies an application package, a different fixture from Rock Band song DLC.

Use Onyx as an independent fixture and output comparator. Its [README](https://github.com/mtolly/onyx/blob/033b4be7a26c967de28119cc5ebfb0733d4e112d/README.md#licensing)
identifies the toolkit as GPLv3. This project's native source uses GPL-2.0-only
headers. A linked or bundled dependency choice requires provenance and
distribution review. The implementation route remains a native provider
and shared asset preparation, with no required toolkit installation for play.

## 3. Current Blitz seams and changes needed

The table records the working tree inspected on 2026-11-13. See §3.2 for the
current SDK mount and write-protection behavior.

| Seam | Current implementation | Expansion work |
| --- | --- | --- |
| Discovery | [dlc_library.h](../../../src/fs/dlc_library.h) scans STFS identities; [dlc_layout.h](../../../src/fs/dlc_layout.h) admits directory packages in structured roots. | Add directory classification and source manifests; retain grouping/staging exclusions. Sources without Xbox headers need synthetic identities. |
| Mounting | SDK [ContentPackage](https://github.com/rexglue/rexglue-sdk/blob/c94f5ebdcb3c9d1a460ca48e04f9758448f8d518/src/system/xam/content_manager.cpp) chooses HostPathDevice for directories and STFS for files. [ExtraContentItem](https://github.com/rexglue/rexglue-sdk/blob/c94f5ebdcb3c9d1a460ca48e04f9758448f8d518/include/rex/system/xam/content_manager.h) carries host path, guest name, title and content type. | Raw folders lack guest assets; SNG files currently go to STFS and fail. Add an explicit source/device factory or prepared-directory mount. Scanner-only changes are insufficient. |
| Source protection | Content-manager mutation APIs avoid external paths. The metadata helper mounts directories read-only, but ContentPackage constructs its directory HostPathDevice with read_only=false. | Protect adapter file devices themselves against write/rename/delete, without changing legitimate save mounts. Content-API protection alone is insufficient. |
| Metadata/validation | [MountPackage, IsSafeSongContent, ReadDeviceSongMetadata](../../../src/fs/dlc_song_metadata.cpp) assume STFS/host directories and static bounded DTA/DTB. | Route all consumers through the same adapter factory/view; preserve static metadata validation and reject executable DTA expressions/unsafe paths. |
| Refresh | [dlc.cpp](../../../src/hooks/dlc.cpp) runs worker scans and publishes on the guest thread; [dlc_refresh.cpp](../../../src/hooks/dlc_refresh.cpp) waits before enumeration resumes. | Capture settings/roots, prepare immutable complete generations and publish once before snapshots. Cancel superseded work; retain mounted generations. |
| Caches | Boot currently uses ScanDlcLibrariesCached and dlc-library-identities.cache; refresh uses ScanDlcLibraries. Guest and menu music have separate caches. | Preserve these distinct layers; generated chart/audio validity needs its own versioned dependency manifest. |
| Other consumers | [shell_music.cpp](../../../src/hooks/shell_music.cpp) finds MOGG and mounts through the shared helper; [store_library.cpp](../../../src/store/store_library.cpp) reads package metadata. | Supply identical DTA, stream paths and identities to Your Songs, Downloaded, menu music and Play Current Song. Invalidate path-keyed catalogs by source generation. |
| Audio | [crypto.cpp](../../../src/hooks/crypto.cpp) repairs Xbox guest MOGG crypto imports; guest MOGG/Vorbis still consumes the bytes. | Xbox support does not prove PS3 EDAT or every PS3 MOGG variant. Trace unencrypted guest acceptance before choosing output headers. |
| SDK delivery | SDK changes are carried in [patches](https://github.com/gabrielofavero/rb-blitz-xenon-recomp/blob/c84757c93c715efb9c73584d80ae333e43a4ae9a/patches/README.md). | A new factory/device/protection change must reproduce from a clean pinned SDK plus patches, not remain a checkout-only edit. |

### 3.1 Proposed data flow

```text
Configured DLC roots
    -> bounded classifier / source provider (folder, SNG, YARGSONG, PS3 PKG)
    -> source manifest (identity, metadata, chart, stems, art, dependencies)
    -> compatibility validation + normalized chart/timing model
    -> guest DTA / RB MIDI / audio / Xbox art as required
    -> immutable read-only package view (original streams + derived cache)
    -> ContentSourceItem + shared mount factory
    -> guest discovery/songcache/playback + store/menu-music consumers
```

These are proposed types. Providers need bounded listing/stat/open/read-at
access. Views need truthful lengths, arbitrary reads, EOF, seek/reopen and
concurrent handles. Keep provenance separate from generated paths. A private
prepared-directory prototype can prove the guest contract before virtualizing;
the shipping path should avoid copying unchanged large assets. Do not hardlink
a source into a writable cache.

### 3.2 Current SDK integration (2026-11-29)

The production ReXGlue pin is `a3e1d826`. Its
[`IContentSources::ReplaceContentSources`](../../../rexglue-sdk/include/rex/xam/content_sources.h)
publishes the structured root and flat `ContentSourceItem` records together.
[The title's boot and refresh hooks](../../../src/hooks/dlc.cpp) both call it.
The current [content manager](../../../rexglue-sdk/src/xam/content_manager.cpp)
passes external sources to the mount as read-only and omits the writable flag
for their directories. The [filesystem](../../../rexglue-sdk/src/filesystem/file_system.cpp) can downgrade
a write-requesting open to read access on an existing node. The
[host provider](../../../rexglue-sdk/src/filesystem/host_provider.cpp) and
[node operations](../../../rexglue-sdk/src/filesystem/node.cpp) enforce read-only
access for data writes, creation, truncation, renames and deletion. This supersedes
the historical writable-directory observation in §3. Reuse the prepared
directory path for the first control, then verify protection through guest
opens and mutations. Check the existing content-source patch before extending
the SDK for any additional ownership or provider work.

[MountPackage](../../../src/fs/dlc_song_metadata.cpp) already opens directories
and STFS for metadata consumers. Preserve that common contract when the
prepared view is introduced. The SDK's [FFmpeg codec list](../../../rexglue-sdk/thirdparty/ffmpeg-overlay/codec_list.c)
has no Vorbis decoder or encoder. Test Ogg/Vorbis passthrough before selecting an
encoder. Develop native parsers from format descriptions and fixture evidence.
The YARG source remains a research reference.

## 4. Compatibility work by format

### 4.1 PC charts and metadata

Recognize song.ini plus selected notes.mid/notes.midi/notes.chart and usable
audio. Prefer those chart names in that order and diagnose alternatives; never
select an unrelated template MIDI. Normalize case across Windows/Linux/macOS;
reject ambiguous case-duplicate files instead of depending on directory order.

Write guest-compatible songs/songs.dta and MIDI; do not forward INI or .chart
to the guest. Establish the following rules from guest traces and fixtures:

| Area | Required implementation/proof |
| --- | --- |
| Timing | Preserve tempo, time signatures, note positions and same-tick order while expressing positions at the verified 480 PPQ required by Blitz. Apply INI delay and chart offset once. Extend the positive/negative offset tests to representative tempo changes and nonzero first notes. |
| Parts | Allowlist standard tracks/note ranges, including drum kicks/cymbal flags, vocals/phrases and keys. Diagnose dropped GHL/pro/dance/LIPSYNC and unsupported tracks. |
| GH/CH semantics | Follow §4.6 for forced and tap markers. Test extended sustains, drum authoring, overdrive and section events against guest output. Keep lossy note conversions explicit and diagnose inputs whose notes cannot be preserved. |
| Guest structure | Determine required BEAT/EVENTS/end markers, difficulties, rank fields, duration/preview, art/MILO/venue paths and safe missing-part representation. Generate structural events only when required; never invent playable notes. |
| Identity | Persist source IDs and source-relative song keys; collision-check guest package names within 42 bytes and persistent song IDs. Preserve IDs across edits; artist/title alone are not identity. Keep existing score/content behavior. |

### 4.2 PC audio: likely the largest preparation cost

| Input | Preferred route | Risk/exit condition |
| --- | --- | --- |
| Compatible Ogg Vorbis | Use the version-10 MOGG wrapper for compatible Vorbis streams. Encode PC charts with the channel layout below. | The Windows pilot covers continuous playback and pause/resume. Prove in-song seeks and broaden channel/sample-rate coverage from fixtures. Identify the codec from the stream. |
| Separate stems | Generate one correctly mapped multichannel MOGG, preserving instrument/crowd channels, pans, gains, alignment and lengths. | Independent compressed streams cannot simply be concatenated into multichannel Vorbis. Expect one-time decode/resample/encode; prove guest channel limits and powerup/mute behavior. |
| Opus/MP3/WAV/FLAC | Pilot a portable decoder and multichannel Vorbis encoder. Use Onyx's FFmpeg and Vorbis path as a comparison and include Ogg carrying Opus in the input matrix. | Handle codec priming/padding, resampling and duration. The bundled SDK FFmpeg is configured for XMA decoding. Verify the actual decoder and encoder availability per platform. Evaluate AIFF when a representative fixture is available. |
| Single stereo mix | Put the full mix on the backing pair and assign each charted lane a silent pair. | Verify backing gain during hits, misses and powerups. Independent instrument muting requires source stems. |

Use bounded streaming preparation, explicit encoder settings, cancellation and
atomic output. Never decode a whole song into memory. Preserve genuine stems
when supported; do not silently downmix them to avoid mapping work. Test unequal
stem lengths, silence, mono/stereo mixtures and 44.1/48 kHz. Avoid encoding
already compatible audio. Generated lossy audio has a quality tradeoff; cache
keys must include its encoder/format/settings version.

### 4.3 Extracted PS3 Rock Band songs

The current folder reader accepts static `songs/songs.dta`, plaintext SMF under
`.mid` or `.mid.edat`, eligible version-10 MOGG, and compatible DXT1 artwork.
The current path rejects NPD-marked MIDI and unsupported platform assets with
record-level diagnostics. Begin guest validation with genuine extracted
single-song and pack fixtures. Add encrypted MIDI and other audio variants
through the provider work below once the plaintext contract is verified.

Normalize DTA platform paths, expose the verified MIDI under a guest .mid path,
validate or prepare MOGG and convert artwork. The host DXT1 control passed
texture decoding. Verify presentation and guest loading with the PS3 songs.
Onyx's Quick Convert changes the MILO suffix. Its general importer parses MILO
contents. Use fixtures to prove which MILO and lip-sync data Blitz needs,
whether its guest defaults suffice, and which assets need conversion.

Preserve pack grouping: one DTA can declare many songs. Validate records
independently and publish a complete set containing only accepted records.
Test a bad song beside a good song inside one pack. Do not hand invalid
mandatory references to guest discovery or allow duplicate source keys.

### 4.4 Archives and deferred formats

SNG/YARGSONG version 1 already feed the shared PC preparation path. Extend
coverage with a loose `.chart` control, equivalent complete MIDI/Ogg playback,
and the expanded audio matrix. Measure odd-offset reads, EOF/short reads and
concurrent stem preparation using bounded chunks. Keep source archives read-only
and temporary staging limited to selected assets.

UltraStar, venue/video/YARG backgrounds, six-fret/pro parts, separate Rock Band
upgrades, and arbitrary GH/Wii/other archives are deferred. See §4.6 for the
YARG-specific MOGG follow-up.

### 4.5 Direct PS3 PKG and protected retail DLC

1. Inventory one author-distributed RhythmVerse RB3 PS3 custom and one
   multigroup or multisong control. Record PKG revision, content ID,
   `USRDIR` layout, MIDI magic and EDAT type, audio format and version, and art
   and MILO presence. Compare Onyx's prepared asset inventory with the sample.
   Include a package with plaintext MIDI and one representative custom EDAT.
2. Add a bounded PS3 PKG reader that feeds the same P4 song preparation path
   as an extracted group. Admit package revisions from fixtures. Index the
   container once, read only assets referenced by validated song records, and
   stage them under the existing atomic read-only cache scheme. Verify
   truncated tables, bad offsets, duplicate/path aliases and independent song
   failures. Publish only gameplay assets from recognized Rock Band groups.
3. Support the observed custom EDAT profile and verify decoded SMF before
   preparation. Test each encountered MOGG variant independently of the MIDI
   profile. Prefer original audio bytes when the Xbox guest can use them.
   Where that fails, compare a version-10 MOGG preparation path against the
   source's duration, seeks and channel assignments.
4. Expand to owner-provided retail Rock Band song DLC and matching local RAP
   where required. Record a matrix by content ID, region and EDAT/audio
   variant. Exercise an absent or mismatched license and damaged inner data
   beside a playable record. Use the failed stage to report a useful reason.
   Include Blitz-branded or other title families only after their own fixtures
   establish the package and asset contract.
5. Add a local RAP library under each configured DLC root. Players can place
   content-ID-named RAPs directly in that root or in its `raps/` directory,
   including files supplied through their own Onyx setup that they have
   permission to use. PKGs and extracted folders share the same library.
   Try the sidecars beside the PKG or the `songs/` directory first. For an
   extracted folder, accept a single local RAP under any name or match the
   content ID, the DLC folder name, or the internal song folder name. Next,
   look up the embedded content ID in the containing DLC root, then in
   `raps/`. Match extracted-folder and shared RAP names case insensitively.
   Authenticate each candidate before use and keep the files local and
   read-only. Include the relevant candidates, including absent paths, in cache
   validation so Refresh Songs picks up additions, replacements and removals.
   Test nested PKGs, conflicting candidates, and a valid song beside an
   unmatched one. Keep the library in the player's DLC folders.

Direct `.pkg` support means discovery of compatible Rock Band song assets from
the original file. Other PS3 game installers, PS4 packages and unrelated song
engines are outside this route. Both the custom and retail tiers require
end-to-end Blitz evidence before release claims.

Songs exported by Onyx use the existing discovery route for their output
format, such as Xbox STFS or a supported Rock Band PS3 PKG.

### 4.6 Follow-up compatibility

- **PC audio first.** Accept numbered drum and vocal stems in loose folders,
  SNG and YARGSONG. Combine them into the existing drum and vocal mixes while
  keeping both separate from the backing audio. Keep `rhythm` audio audible
  when it appears alone or alongside guitar and bass. Check alignment, gain,
  and instrument muting.
- **Four-lane drums in `.chart`.** Convert drum events to the Rock Band MIDI
  part Blitz already reads. Check timing, kicks, lanes and difficulty coverage.
- **Forced and tap markers.** In five-fret guitar and bass charts, `N 0`
  through `N 4` are playable frets. Preserve their timing, sustains and
  chords. Let Blitz's existing MIDI mapping choose the first or second
  button. Ignore `N 5` (forced) and `N 6` (tap), even when either appears
  alone. A marked chart and an otherwise identical chart with the markers
  removed must produce the same notes and button assignments. `N 7` is a
  playable open note. Keep open notes and five-lane drums deferred until
  there is a faithful mapping.
  [YARG chart event mapping](https://github.com/YARC-Official/YARG.Core/blob/3beb94e526558134145bcd3e409428f759001a40/YARG.Core/MoonscraperChartParser/IO/Chart/ChartReader.ProcessLists.cs#L19-L29)
- **AIFF and previews are lower priority.** Add AIFF audio when a representative
  fixture is available. Use the authored preview timing and separate preview
  audio where provided.
- **PS3 MOGG v11, v12, v13 and v16.** Retain and verify the existing v11 path.
  Add v12 and v13 first. A read-only library scan found 9 v12 and 122 v13
  entries across 1,427 PS3 PKGs. Add v16 using *Landslide* and its Onyx-decoded
  Vorbis as the comparison. Feed decoded Ogg into the existing v10 writer and
  keep v14 as a regression control. Check audio, channel order and seeks in
  direct PKGs and extracted folders.
- **YARG-specific MOGG (`0xF0`).** Inspect a genuine fixture before adding
  support. YARG reads the payload offset and sends the stream from that point
  to its normal audio decoder. If the payload is compatible Vorbis, validate
  the offset and reuse the v10 writer while preserving channel order. If the
  fixture is Xbox DLC, check how to route just that audio through preparation.
  Ordinary Xbox DLC goes straight to the guest.
  [YARG MOGG loader](https://github.com/YARC-Official/YARG.Core/blob/3beb94e526558134145bcd3e409428f759001a40/YARG.Core/Song/Entries/RBCON/SongEntry.RBCON.cs#L194)
  · [YARG audio stream](https://github.com/YARC-Official/YARG/blob/f5bfbe6996b4af35722d4204a93c6cc5c8f52a45/Assets/Script/Audio/Bass/BassStreamProcedures.cs)

## 5. Discovery, caches and lifecycle

Use one deterministic root walk where practical. Classify recognized folders
or extracted packs before descending into sidecars, while preserving separate
child songs in ordinary directories. Retain .rbbz-store-staging exclusions and
skip generated caches to avoid self-import. Detect extra-format candidates
with cheap filename and layout checks before reading charts or audio.
Xbox-only roots should incur classification work only. Reuse prepared assets
for unchanged PC and PS3 sources.

Search the configured DLC roots for all supported formats. Preserve
structured-root registration while also classifying eligible sources in its
selected tree. HasStructuredLayout
must not silently suppress extra formats. Deduplicate adapter sources across
overlapping roots/aliases with cycle/depth limits; avoid changing established
STFS root multiplicity as a side effect.

After a completed startup scan or Refresh Songs, write `badsongs.txt` in
each DLC root with failed imports. List the path relative to the root and
a short reason, with the song name or key for failures inside a pack. Use
current rejections, including cached failures, so a fixed song disappears
from the report on the next scan. Clear a stale report after a clean scan.
Exclude the report and unrelated files from discovery. If the DLC root is
read-only or the report cannot be written, keep the failure details in the
game log and finish loading the healthy songs.

Keep three separate validity concepts:

1. **Source identity:** persisted ID, root-relative location, provider/format and
   chosen files. Preserve IDs on edits; relocation needs an explicit reconnect
   or migration policy rather than accidentally creating new score identities.
2. **Derived assets:** dependencies include INI/DTA, chart, every used stem, art,
   updates/upgrades if supported, encoder settings and adapter version. Cheap
   size/mtime checks reuse stored preparation hashes; explicit deep refresh
   handles edits preserving timestamps. Parent-directory mtime is insufficient.
3. **Guest/consumer generation:** additions, removal and relevant edits
   invalidate affected songcache/menu-music/store views. Unchanged generations
   must not trigger whole-library guest cache invalidation on every boot.

Warm hits check manifests and bounded metadata, not whole-audio hashes or MIDI
parses. Refresh discovers additions/removals and prepares only affected outputs;
deep validation is explicit. Recheck dependencies before publication to catch
source edits during generation. Write complete generations atomically: crash,
full disk and corrupt cache must not expose partial songs. Cache negative
results with dependency/reason information, retrying after edits, adapter
upgrades or explicit retry.

Set a generated-asset disk budget and clean only unpinned generations. Preserve
open song/menu-music handles through refresh. If cache assets disappear, rebuild
or omit with a clear reason rather than serve missing paths. During preparation
retain the last usable library and use existing guest discovery/loading status.
Publish newly playable records at a coherent discovery boundary; never encode
from a guest file-read callback or stall selection on unbounded conversion.

Detect RB update/upgrade directories but defer merges until base support works.
Later support requires explicit precedence, dependency and identity rules;
YARG pro-upgrade semantics cannot be copied blindly. Coordinate read-only
Hide/Unhide with the [song-management plan](2026-10-26-in-game-song-management-plan.md).
Delete must not remove originals or shared archive contents.

## 6. Loading and performance assessment

These are engineering expectations, not measured new-format performance.

| Stage | Possible downside | Mitigation/evidence |
| --- | --- | --- |
| Discovery | PC sidecars multiply directory/stat/antivirus work versus one CON per song, especially on HDD/network/removable roots. | Classify once, stop at source boundaries, bound concurrency; report files/directories/bytes, not just songs. |
| First scan | Chart parsing/normalization, archive indexes, art and missing-duration probes cost CPU/I/O. | Cache dependencies/outputs; prefer bounded header/index probes. Time stages separately. |
| Audio preparation | Stems/non-Vorbis conversion can dominate first use, saturate cores/disk and consume generated storage. | Bounded streaming workers and disk budget; reuse outputs. Do not invent seconds-per-song forecasts before pilots. |
| Warm boot | Dependency checks scale with sources, and additional playable songs still increase guest discovery. | Preserve generations and measure host work versus guest enumeration/mount/DTA work independently. Conversion caching cannot eliminate the latter. |
| Song start/menu music | Layered archive seeks, missing indexes or deferred media work delay first sound. | Prepare mandatory assets before publication; reuse indexes. Art can be lazy only with a proven safe guest default. |
| In-song | Archive transformations, cold seeks or background preparation contend with streaming. | Bounded buffers, read-at access and pause/throttle preparation during songs; compare underruns and frame-time tails. No per-frame scans/conversion. |
| Refresh | Incorrect invalidation rebuilds everything, duplicates songs or forces a fresh guest scan every boot. | Stable IDs, local dependency rebuilds and atomic generation publication; test unchanged refresh followed by boot. |

### 6.1 Existing measurements are not adapter predictions

The [2026-10-27 comparison](../../performance/dlc-cache-comparison-2026-10-27.md)
measured 1,777 Xbox packages. Warm cache-off host scans were about 94 ms. Matched
game runs reduced the host step from 110.9 ms to 4.8 ms with a cache hit while
guest dlc_load stayed around 24.5 s. One first-access host scan took 20.75 s
without controlled OS-cache flushing. These numbers separate host, OS-cache and
guest costs; they do not establish native-format overhead or general boot gains.

That report records cache retirement on 2026-10-28. **Current code has an
identity cache again**, as described in §3. Keep the report historical; do not
call the current implementation uncached or reuse older boot claims as adapter
benchmarks. The earlier 1,402-package/390-second discovery in the DLC guide also
cannot size this feature.

### 6.2 Benchmark matrix and gates

Use matched release builds, settings, machine, profile and library; collect at
least three warm repetitions. Label application/guest/OS/shader-cache states.
A missing app cache is not cold disk. Record source count, duration, codec,
channels, bytes, storage/hardware, median/range and frame-time percentiles.

| Case | Required measurement / provisional gate |
| --- | --- |
| Xbox-only baseline | Compare automatic discovery with the old Off path on matched Xbox-only roots. Stay within normal baseline variation. No extra chart or media reads, empty packages, or guest-cache invalidation. |
| Mixed roots | Measure classification separately from first-time preparation. Reuse cached assets on unchanged scans. |
| Three original PC samples | First preparation, unchanged boot, chart edit, audio edit, deletion and refresh. Target under 100 ms added host warm-scan work on test SSD, provisional and unmeasured. |
| Scaled libraries | 100/1,000 songs; MIDI/Ogg, chart, stems and PS3 separately and mixed with STFS. Synthetic trees prove discovery only; real representative media is needed for conversion/playback claims. Include slow storage when available. |
| Archives/packs | Compare folders with equivalent SNG/YARGSONG or PS3 PKGs. Record first sound, seek reads, handles, peak RSS and bytes for single songs and packs. For PKGs, separate index, selected asset preparation and cache-hit costs. |
| Cache/failure | One edit rebuilds only dependent outputs; truncation, deletion, full disk and interruption preserve healthy sources. No full-library conversion. |
| Guest cold/warm | Continuous boot-to-usable-menu timing plus separate scan/preparation/guest discovery stages; record songcache changes and actual songs versus enumeration records. |
| Playback | First sound/ready-to-play versus matched guest-compatible control; full-song sync, seek/restart, pause/replay/results and menu music. No attributable underruns or repeatable frame-time regression beyond baseline variation. |

Set concrete preparation/disk/start-latency budgets from pilot evidence before
scaling. Fix Xbox-only scan regressions and expensive repeat preparation before
release. One proven format tier can ship while others remain experimental or
excluded.

## 7. Automatic discovery and release

Automatic discovery replaces the Extra Song Formats row, confirmation, and
setting-specific restart. Legacy profile and launch values no longer control
discovery. The source identity scheme is unchanged. Prepared assets are
reused unless their dependencies or preparation rules change.

Use the normal startup and Refresh Songs loading screens. Verify that adding
and removing PC and PS3 sources updates the library, that failed imports appear
in `badsongs.txt`, and that Xbox-only libraries pass the §6.2 comparison.
Update the settings reference when the toggle is retired. The quick guide
should explain that the first scan of new songs can take longer and that Blitz
saves the prepared files in its cache.

## 8. Retained fixtures and missing evidence

This is the 2026-10-26 recorded static inspection, not revalidated by the spike.
P0 must recover owner-approved locations and fingerprints; do not infer a host
path from the old placeholder sample root.

| Original folder | Recorded chart/parts | Acceptance |
| --- | --- | --- |
| Bon Jovi - I Want to Be Loved (PhaseShift) | notes.mid, six tracks; guitar/bass/drums/keys, no vocals. Guitar notes exist despite diff_guitar=0. | Event-derived four-part availability; aligned source chart/audio. |
| Dio - Dont Talk To Strangers (Clone Hero) | ExpertSingle/ExpertDoubleBass in chart, additional ExpertDoubleRhythm; no other standard parts/lower difficulties. | Prove Expert-only sparse-part behavior, skip rhythm with reason; reject if required parts are unavailable rather than fabricate notes. |
| Unholy Orpheus - Undeveloped Land (RhythmVerse) | Selected notes.mid, 32 tracks, five standard parts plus GHL/pro/dance/harmony/LIPSYNC; separate template MIDI is not selected. | Safe allowlist, no metadata overflow; standard timing and authored vocal/lyric behavior. |

Recorded audio was stereo Ogg Vorbis, with 44.1/48 kHz mentioned in the earlier
plan; recapture exact per-file values. Existing optional-LIPSYNC handling in
[midi_tracks.cpp](../../../src/hooks/midi_tracks.cpp) is not a general validator.

Section 11 records the Windows Xbox, PC MIDI/Ogg and archive controls. The
remaining fixture set is a loose `.chart` folder, mixed-rate/stem audio, and
genuine extracted PS3 DLC as a single and a pack. Add one RhythmVerse custom
PKG and one multigroup or multisong package, including a verified custom EDAT
case. For the retail pilot use owner-provided Rock Band song DLC and its
matching local license where required. Retain sample provenance, format
signatures and expected failures with the evidence. Keep licensed assets and
license contents out of the repository and logs.

## 9. Package evidence and follow-up coverage

The YARG and Onyx source reviews and the Windows playback pilots in §11
establish the delivered format coverage. The table records the evidence
and the additional checks that would extend coverage beyond those runs.

| Package | Evidence | Additional coverage |
| --- | --- | --- |
| P0 — guest contract | The original and extracted Xbox controls reached Results. The Windows retail loose chart completed Quick Restart and replay. Ultimate activated Point Doubler and reached Results. | Complete the independent gameplay timing and seek checks. |
| P1 — package/device seam | The shared SDK read-only mount, source immutability and handle release have host coverage. Recheck the seam for PKG entries, resident playback during edit/removal, and affected non-Windows builds. | Playback, open/reopen and write/rename/delete checks pass for every published source provider. |
| P2 — MIDI/Ogg slice | The Windows four-lane folder pilot and pause/resume reached Results. The final in-game retest passed with lane gain isolated from the stereo backing. | Measure sync and seeking independently and exercise sparse parts and difficulty variants. |
| P3 — PC expansion | Host probes cover numbered stems, rhythm backing, WAV/MP3/Opus/FLAC/PCM AIFF, and four-lane `.chart` drums. The loose drum chart reached retail and Ultimate Results. The 12-channel mixed-rate stem fixture reached Ultimate Results. | Complete the independent gameplay sync, seek and stem-muting checks. |
| P4 — extracted PS3 | Genuine extracted v11 custom and licensed v16 songs reached Windows retail Results. The v11 fixture displayed its artwork and played in the default venue. Multi-song packing and rejected-neighbor isolation have host coverage. | Exercise a multi-song extracted pack with genuine assets in the guest. |
| P5 — source lifecycle | Host tests cover same-stat edits on explicit Refresh Songs, recovery and diagnostics for a partially usable pack, same-path identity restoration, and cross-process cache leases. The Windows retail shortcut cleared the bad-song report, updated Your Songs after removal, and published the restored chart. | Complete guest refresh checks across Store and menu music, and cover cancellation during playback. |
| P6 — archives | SNG and YARGSONG `.chart` fixtures reached Results. Stem and alternate-codec sidecars are wired into both wrapper paths. Equivalent loose/archive MIDI playthrough and mixed-stem archive check remain open. | Both wrapper paths agree on prepared streams and timings. Malformed archives stay isolated, and measured memory remains bounded. |
| P7 — automatic discovery/release | Windows retail and Ultimate discovered native sources automatically and the retail Refresh Songs shortcut applied a live library update. The retired false launch flag was accepted, the Xbox-only host comparison retained all identities, and the compatibility guide records the supported fixture matrix. | Complete matched guest cache and performance comparisons and non-Windows builds. |
| P8 — custom PS3 PKG | The original RhythmVerse v11 PKG for All My Only Dreams and its equivalent extracted tree both reached Windows retail Results. Two-group identity, byte preservation, and malformed-neighbor isolation have host coverage. | Exercise the multi-group package and remaining rejection cases in the guest. |
| P9 — protected retail PS3 DLC | Prayer of the Refugee reached Windows retail Results from the US finalized PKG with EDAT v2 license type 2, v14 MOGG, and a matching local RAP. The licensed extracted Landslide v16 profile also reached Results, and shared RAP lookup passed the final Landslide retest. | Verify channel timing independently and exercise additional license layouts in the guest. |

Before any game/UI navigation in P0–P9,
follow AGENTS.md: ask whether the owner wants to perform the test, wait, and
build latest changes first with `cmake --build --preset win-amd64-release`.
Autonomous UI driving requires owner authorization for that scope. On Windows
run payload test executables through
`out/build/win-amd64-release/rb_blitz_windows_test_runner.exe`; the specified
existing CTest payload registrations already use it.

## 10. Delivery decisions and coverage limits

1. The PC audio adapter uses portable decoders and an uncoupled Vorbis
   encoder to put the backing mix and playable lanes on separate channels.
   Release builds and packaged size and licensing checks on other platforms
   remain follow-up coverage.
2. The `.chart` adapter ignores forced and tap modifiers while preserving
   the underlying notes. It rejects open notes and five-lane drum charts.
   Exercise the modifier rules, sparse parts and difficulties in the guest.
3. The observed PS3 songs played in the default venue. Prepare DXT1 cover
   art or fall back to stock artwork. The Windows checks include custom v11
   and licensed v14 and v16 playback. Validate Bink and other variants as
   suitable fixtures become available.
4. The direct PKG adapter supports the custom and licensed profiles in
   §4.5. RAP lookup uses the embedded content ID for the shared library and
   authenticates every candidate. Cache validation tracks candidate changes.
   Exercise the remaining guest license profiles and multi-song packs.
5. Source identity uses the canonical path and the song record within it.
   Restoring the original path restores its identity. Reconnecting a moved
   library at a different path remains a separate compatibility decision.
6. Section 11 records Windows host timings. The 100 ms small-library warm
   target stays provisional until the matched boot, gameplay timing and
   representative large-media runs pass.

## 11. Guest contract evidence

### 2026-11-29 fixture inventory and host baseline

The original three PC folders were recovered. Read-only SHA-256 fingerprints,
file sizes and `ffprobe` stream results are in
`out/native-song-folders/p0/pc-fixtures.json`. The configured DLC library and
structured game root yielded STFS packages. The targeted fixture search
yielded no extracted/decrypted PS3 song tree or PC song archive.

| Fixture | Stream evidence | Source structure |
| --- | --- | --- |
| Bon Jovi | Stereo Vorbis, 44,100 Hz, 233.634830 s | SMF 1, 480 PPQ, 6 tracks. Guitar, bass, drums and keys have positive note-on events in all four conventional difficulty bands. The chart has no vocals, BEAT or EVENTS. The `album.png` bytes are JPEG. |
| Dio | Stereo Vorbis, 44,100 Hz, 294.740522 s | Chart resolution 192 and offset 0. Standard guitar and bass are Expert-only. The chart also has rhythm, open-note and modifier events. The original artwork is 640 × 641 PNG. |
| Unholy Orpheus | Stereo Vorbis, 48,000 Hz, 221.413333 s | SMF 1, 480 PPQ, 32 tracks. All five standard parts are authored, including vocals with lyric events. BEAT, EVENTS and VENUE are present alongside extra tracks. The INI length is 222,885 ms. |

The bundled retail `songs.dtb` and the corresponding charts establish the
authored shape. The `song/name` field points to an extensionless asset base.
Instrument track indices reference channels in matching `pans`, `vols` and
`cores` arrays. The DTA has a numeric song ID, rank, preview bounds and duration
in milliseconds. These Days omits its keys lane and declares rank keys 0.
The three bundled controls have BEAT and EVENTS tracks. Their EVENTS track
contains `[music_start]`, `[music_end]` and `[end]`. Each authored directory
includes Xbox artwork and MILO files. Sparse Expert-only song selection,
generated structural events and default or omitted platform assets need
guest trials.

The local Can't Hold Us STFS matches SHA-256
`e736c981e1ec87577a3d13d37f90efce281c8cb2211327d2c5bd5e630e28d983`.
The [historical playback record](2026-10-13-load-guard.md)
covers the original package. Its archived unencrypted MOGG has ten Vorbis
channels at 44,100 Hz and a SHA-256 of
`9814594a71e50cc307f528e48e9e79381bf4837db6bde4565eeaead015a833c5`.
The first five little-endian words are `10, 4660, 16, 20000, 580`. The 580
seek pairs occupy the rest of the header and `OggS` starts at byte 4,660.
`VorbisReader_CheckHmxHeader` at guest address `0x82768C88` reads the seek map
and seeks to the declared payload offset. The current guest code and historical
playback provide a version-10 control. Stereo mapping, 48 kHz and seek accuracy
remain open for generated files. The Can't Hold Us DTA contains an executable
expression, so use the static 155 record for the prepared-directory trial.

The [155 STFS control](../../tech-guides/dlc.md) carries a
static `songs/songs.dta` with song key `44155` and asset base
`songs/44155/44155`. Its header names title `45410914` and saved-game type
`00000001`. The existing flat-library option presents the test package as
marketplace DLC type `00000002`. The isolated STFS copy is under
`out/native-song-folders/p0/control-stfs/` and its SHA-256 is
`ef4242fced6b88ff24104b4c1b64672c25cc8783a8d66fa78851b07de395fd4b`.
The current SDK's `IContainerImage::Extract` staged all five files
under `out/native-song-folders/p0/sdk-extracted/`, including the MILO and
Xbox art. File fingerprints are in `sdk-extracted-hashes.json` beside the
probe log. The installer reader yielded different MIDI and MOGG bytes and
an incomplete directory in the local probe. Use the SDK result for the
extracted control. The SDK MOGG has a version-10 header with 506 seek pairs
and an Ogg payload at byte 4,068. Its Vorbis identification packet declares
12 channels at 48,000 Hz. The host metadata and artwork probe returned
song key `44155`, the same stream path and decoded 256 × 256 art for both
mounts. The file lease returned from one open handle to zero in each run.
The prior STFS playback record covers this authored chart and mix.

On project revision `444833ef`, `cmake --build --preset win-amd64-release`
passed with the pinned Windows toolchain. The 14 focused CTest cases for DLC
layout and identity, refresh, static metadata, MIDI, load tracing, menu music
and the store library passed. The test log is
`out/native-song-folders/p0/host-tests.log`.

The isolated Windows playback launcher is
`out/native-song-folders/p0/launch-stfs-control.ps1`. It selects the retail
title, this single library package, an isolated profile and guest file-open
tracing. A full play of 155 through Results with the guest path and license
trace is still pending on the current release. The prepared-directory
trial follows that control. The format adapters and their guest acceptance
remain open.

### 2026-11-29 prepared content and playback attempt

The Windows retail control launched with isolated DLC, a separate profile and
guest file-open tracing. The title submitted frames, but the acceptance driver
reported no foreground window. The run ended before the first title-screen
input. The log is `out/native-song-folders/p0/playback/run01.log`. A current
full-song STFS run, followed by the extracted-directory run, remains required.

The [folder adapter](../../../src/fs/native_song_folders.cpp) prepares
generations on the existing boot and refresh workers. It derives package and
song IDs from canonical source paths and uses asset sizes and timestamps for
dependency generations. Normal file edits reuse the song ID and build a new
directory. A new absolute source path receives a new identity. Atomic directory
rename commits a complete generation, and the old directory stays available
to existing mounts. A 4 GiB cap limits prepared files during library scans.
When it fills, further preparation defers. Automatic reclamation needs
mount-lifetime coordination. A failed chart is cached for unchanged sources
and retried by Refresh Songs.

[The chart reader](../../../src/fs/native_song_chart.cpp) normalizes the two
source MIDIs and retains authored standard lanes and absolute timing. In the
independent SMF check, Bon Jovi guitar onsets at 4,210.520, 88,495.368 and
213,551.076 ms matched the source, and the generated end was 233,633.283 ms.
Unholy Orpheus retained the authored end at 219,585.349 ms, 234 lead lyrics,
and all three harmony tracks. The complete record is
`out/native-song-folders/chart-timing-checkpoints.json`. Five-fret .chart
conversion covers compatible guitar and bass events. Dio's chart fails
explicitly on its vocal phrase events and also contains unsupported
open, forced and tap note markers.

[The audio wrapper](../../../src/fs/native_song_audio.cpp) streams a single
stereo Vorbis mix into a version-10 MOGG. The independent Ogg check recovered
identical payload bytes and verified all 516, 650 and 532 seek entries
for Bon Jovi, Dio and Unholy Orpheus respectively. This validates host
serialization and the original sample counts. Guest playback needs to
exercise the master backing pair, sparse parts, and in-song seeks. Instrument
isolation needs separately authored stems and a multi-channel output path.
Multiple audio files and alternate codecs fail classification.

[The archive reader](../../../src/fs/native_song_archive.cpp) accepts a bounded
version-1 SNG index and YARGSONG wrapper. It materializes only the selected
chart, mix, artwork and metadata into private scratch space for preparation.
The source bytes were preserved in host tests. The parser follows the
[SNG format description](https://github.com/mdsitton/SngFileFormat) and the
pinned wrapper reference from §2.1. No upstream implementation is included.

The pilot used an **Extra Song Formats** row under **Game > Library & Store >
Advanced**. It defaulted to Off and used a native confirmation to save the
choice for the next restart. The pilot's CLI option was
`--enhancements_extra_song_formats=true`. The host caption measurement is
`out/native-song-folders/settings-caption-layout.txt`.

The [extracted PS3 reader](../../../src/fs/native_song_ps3.cpp) validates
static records independently, checks plaintext MIDI even when the file has
an EDAT extension, checks version-10 audio, and converts eligible DXT art.
The prepared DTA groups accepted records from one pack. The local control
uses the 155 plaintext MIDI and MOGG plus genuine PS3 DXT1 art. The probe
prepared the valid record, rejected an NPD neighbor and an executable DTA
neighbor, recovered the original Vorbis bytes, and decoded the converted
256 × 256 art through the SDK. Evidence is in
`out/native-song-folders/ps3/`. The synthetic layout is a host control.
Extracted PS3 DLC playback and compatible MILO defaults remain open.

The native-path publication feeds the store and menu-music consumers.
When a source edit replaces a prepared path, menu music retires the old
index from new selections and keeps the active stream on its original
lease. Interrupted host scans retain prior publication, and the native
adapter checks cancellation between source units.

A mixed host scan returned six packages. It included one existing STFS
control, two PC folders, the two equivalent Bon Jovi archives, and one
synthetic PS3 pack. Three warm scans reused the same paths. Editing one
copied source rebuilt only its generation with the same package identity.
Truncating the derived MOGG repaired the cache beside the earlier path.
Removing the source omitted the corresponding package and retained the old
generation. Source hashes matched throughout except for the explicit edit
and removal of fixtures. The host scan reported 1.60 s for native initial
preparation and 73.68–159.79 ms for three warm passes (101.19 ms median)
with a concurrent build and game control. The provisional 100 ms target
needs an isolated run. See `out/native-song-folders/lifecycle-final/report.json`.

A second synthetic PS3 probe prepared two valid records into one package
while rejecting the encrypted and executable neighbors. It verified two MIDI
assets under the shared DTA. See `out/native-song-folders/ps3/pack-grouping.log`.

The Windows release preset passed. All 24 focused DLC, parser, streaming,
menu music, refresh, store, and payload CTest cases passed. Three settings
cases also passed, including persistence and restore. See
`out/native-song-folders/feature-ctest.log` and
`out/native-song-folders/settings-ctest.log`. The read-only package test
confirmed that write, truncate, create, overwrite, rename, and delete
requests leave the original metadata readable. The SDK metadata/art probe
mounted six prepared package directories, resolved seven song records and
decoded their 256 × 256 art. Each tested file lease returned to zero after
close. See `out/native-song-folders/sdk-prepared-content.log`.

### 2026-11-29 Windows guest controls and cache measurements

The process-scoped controller reached the named 155 Results from the original
STFS, then from the SDK-extracted directory on the new release. Both runs
observed pause and resume and shut down cleanly. See
`out/shader-run/runs/native-song-stfs-155-full/checkpoints.jsonl` and
`out/shader-run/runs/native-song-extracted-155/trace.json`. The original
run's shader-run summary is partial. Its DLC route exited zero with the
named Results capture.

The first Bon Jovi run published one prepared package at native discovery.
The guest showed I Want to Be Loved in its loadout. It faulted before the
song loader could complete. The guest call site at `0x824317E8` falls in the
`lighting` to `section_type` fallback. The generated MIDI now supplies a
neutral lighting cue and a practice-section marker for a source without
sections. These are structural MIDI events. The cache version changed so
the guest opens newly prepared output. The first run also exposed a
264-character absolute artwork path on Windows. The private cache root
uses a shorter name in the rebuilt runtime. Evidence is under
`out/shader-run/runs/native-song-pc-bonjovi/`.

With those changes, the same PC song completed loading in 1.03 s. Starting
gameplay then faulted in `current_track_type`. That query reads a per-track
row from the guest's DTA audio metadata. A second control with named tracks
and empty channel lists faulted during loading while reading another field
from the same table. This establishes that authored lanes need channel-backed
track rows even when the source audio is one stereo mix. See
`out/shader-run/runs/native-song-pc-bonjovi-retest/` and
`out/shader-run/runs/native-song-pc-descriptor-pilot/`.

A private control assigned the same stereo pair to all four authored parts
and set both DTA miss-mute gains to 0 dB. The guest reached active gameplay,
paused and resumed, then showed the named I Want to Be Loved Results. The
original stereo stream stayed byte-identical in that control. The adapter
now generates that channel layout for the parts detected in each PC chart.
The PS3 path requires nonempty, nonoverlapping channel assignments for
its authored parts. See
`out/shader-run/runs/native-song-pc-shared-pilot/checkpoints.jsonl`.

The updated PS3 probe prepared the healthy synthetic control and rejected
variants with a missing guitar row or an empty guitar channel list. The
encrypted and executable neighbors still failed independently. See
`out/native-song-folders/ps3/authored-channel-validation.log`.

Warm cache hits now validate each generation once and defer whole-cache
accounting until a preparation miss. The mixed-fixture lifecycle
retest again passed edit, repair, removal and read-only source checks.
The three original PC samples took 494.58 ms on the initial host pass and
10.97–11.72 ms on three warm passes (11.70 ms median). On 100 synthetic
2.5-second `.chart`/Ogg folders, median warm time fell from 731 to 375 ms.
At 1,000 synthetic folders it fell from 10.49 to 6.17 s. These measurements
are host scans on Windows while a guest control was in progress. They
size the host discovery work and cache reuse for these samples. The
matched game boot and representative large-library media tests remain
open. See `out/native-song-folders/synthetic-scale/optimized-comparison.json`.

### 2026-11-29 Windows PC MIDI/Ogg pilot

The rebuilt release discovered I Want to Be Loved from the original
`song.ini`, MIDI, Ogg, and artwork in a PC folder. A fresh application cache
reported 123.87 ms for the native scan and the guest song loader returned
in 995 ms. The gameplay capture shows drums, bass, guitar, and keys. The
route paused and resumed, captured the named Results, and closed with exit
code zero. The audio driver reported zero starved frames for the run. The
prepared MOGG contains the original Ogg payload byte for byte, and all four
source hashes matched before and after the run. See
`out/shader-run/runs/native-song-pc-production/` and
`out/native-song-folders/pc-production-validation.log`.

The Windows release preset rebuilt successfully. All 27 focused CTest
cases passed in a serial run. The two settings service registrations use the
same scratch directory and interfered with each other in the parallel run.
See `out/native-song-folders/guest-layout-release.log` and
`out/native-song-folders/guest-layout-ctest-serial.log`.

Guest playback for genuine extracted PS3 DLC remains open. Independent
audio sync, replay, power-up behavior, live
Refresh Songs and menu-music transitions still need guest acceptance.
Separate stems and alternate codecs need a portable preparation path.
Cache coverage still needs deep refresh, safe eviction, matched boot and
playback benchmarks, and non-Windows validation.

### 2026-11-29 PC chart and archive guest checks

The initial synthetic guitar/bass `.chart` was discovered from both bare
SNG and YARGSONG archives. The wrapped fixture faulted during stage loading.
A native practice marker and a second lighting cue each reproduced the
fault. The retail MIDI parser at `0x824A8918` requires format 1 with 480
ticks per quarter note. It rejected the 192-PPQ fixture before the guest
could read its section and lighting events. See
`out/shader-run/runs/native-song-chart-archive/`,
`out/shader-run/runs/native-song-archive-retest/`, and
`out/shader-run/runs/native-song-lighting-control/`.

The converter now scales absolute positions to 480 PPQ while preserving
event order, tempo and time signature values. It generates structural
cues and beat events at that resolution. The cache version supersedes the
incompatible experimental generations. The tests check the emitted header,
authored section text, the native practice marker, and note positions
under positive and negative audio offsets. The Windows release build and
all 27 focused tests passed. See `out/native-song-folders/ppq-release.log`
and `out/native-song-folders/ppq-ctest.log`.

A Windows check of the MIDI/Ogg YARGSONG source reached active gameplay,
pause and resume and closed cleanly. The archive produced the same MIDI and
MOGG bytes as the PC folder that reached Results. See
`out/shader-run/runs/native-midi-archive/`.

On the rebuilt release, the same 32-second five-fret guitar/bass YARGSONG
fixture completed loading, paused and resumed, reached the named Results,
and exited cleanly. The guest loader returned in 972 ms and the audio driver
reported zero starved frames. Both archives retained their source hashes and
produced 480-PPQ MIDI with the authored sections and unmodified Vorbis audio.
See `out/shader-run/runs/native-chart-480/` and
`out/native-song-folders/wrapped-chart-validation.log`.

The equivalent bare SNG fixture also completed loading, pause, resume,
and named Results on the same release. The loader returned in 973 ms, the
process exited cleanly, and the audio driver reported zero starved frames.
See `out/shader-run/runs/native-sng-verified/` and
`out/native-song-folders/bare-chart-validation.log`.

### 2026-11-29 audio and PS3 adapter delivery checks

The PC adapter uses pinned in-process Xiph and miniaudio codecs. Prepared mixes
and named stems use a v10 Vorbis MOGG with an explicit channel map. A compatible
stereo Vorbis backing stream keeps its original payload. The same sidecar
selection applies to loose sources, SNG and YARGSONG. The dependency bundle
includes the codecs' license notices. The Windows codec probe passed 56 checks.
Nine 32-second test cases at 44.1 or 48 kHz retained their expected sample count
and source hashes. A mixed-rate FLAC, mono Vorbis and Opus fixture produced six
channels at 48 kHz. The measured process-inclusive preparation times were
525–1,115 ms for the stereo cases and 1,476 ms for the mixed stems. See
`out/native-song-folders/codec-harness/tests.log` and
`out/native-song-folders/codec-fixtures/report.json`.

The PKG provider bounds its index, validates lengths and portable relative paths,
and opens original packages read-only. The song adapter selects Rock Band
groups from `USRDIR`, prepares them through the extracted PS3 adapter and uses
Blitz's neutral venue. Original platform MILO and lip-sync do not enter the
guest mount. The Windows container test passed 98 checks. Three RhythmVerse
debug originals and one finalized retail original retained their input SHA-256.
Selected bytes matched the independent extraction. A two-group debug test
package assembled from unchanged RhythmVerse assets preserved both original
group names and all ten file hashes. See `out/native-song-folders/ps3/` and
the `pkg-provider-fixtures.log`, `pkg-multigroup-verification.log`, and
`multigroup-debug-provenance.json` records there.

The custom samples use EDAT v2 license type 3 and v11 MOGG. The protected retail
sample is the US Rock Band DLC Prayer of the Refugee with EDAT v2 license type 2,
compressed EDAT blocks and v14 MOGG. Its local matching RAP is required. The
decoder rejects a missing or mismatched license and authenticates the MIDI
before use. The private cache key changes when the selected license changes.
The Windows asset test passed 37 checks. The host probe verified the custom
All My Only Dreams stream at ten channels and 180.656 s, and Prayer of the
Refugee at twelve channels and 205.513 s. Both ran at 44.1 kHz and kept their
decoded Vorbis packets via the v10 seek-map path. See `ps3-assets-tests.log`
and `asset-decoding-validation.log` in the same evidence directory.

The current cache registers a shared process lease before using prepared
generations. A subsequent startup can reclaim old, unpinned generations when
pressure was recorded and no other process holds the cache. A running refresh
keeps its mounted generations. This implementation still needs cache-pressure
and concurrent-process acceptance. Source identity follows the original path,
plus the group and song key for a PS3 PKG. Moving a source creates a new identity.

Direct PKGs accept both `<content-ID>.rap` and a same-base-name `.rap` beside
the original package. The EDAT header authenticates the chosen license. The
cache fingerprints both candidates, including absent files, so a subsequent
scan can pick up a newly added or changed sidecar. Playback with each name
remains an acceptance check.

### 2026-11-29 shared RAP lookup and local DLC examples

The shared lookup now indexes RAP names in the containing configured DLC root
and its `raps/` directory. It runs only for protected PKG MIDI and matches
shared filenames without ASCII case sensitivity. The lookup order preserves
both adjacent sidecars. The cache fingerprint includes the paths and availability
of the relevant local licenses. See the
[quick DLC guide](../../user-guides/dlc-compatibility.md).

The Windows release build passed. An isolated host scan prepared the retail
Prayer of the Refugee PKG from a nested directory with only a content-ID RAP
under the root's `raps/` directory, using a lowercase ID and uppercase `.RAP`.
A second host scan prepared all eleven native song examples in the local DLC
tree, including the extracted Rolling in the Deep with authenticated MIDI
and twelve channels of 44.1 kHz v11 MOGG. The SNG *Reckless* and YARGSONG
*Hearts of the Innocent* samples use the charts and Vorbis from their
RhythmVerse downloads in locally written wrappers. A synthetic guitar/bass
folder covers the supported loose `.chart` subset. Evidence is in
`out/native-song-folders/shared-rap-release.log` and the `shared-rap-scan.log`,
`example-scan.log`, and `format-examples-rhythmverse.json` files under
`out/native-song-folders/delivery-fixtures/`. Guest playback remains open.

### 2026-11-29 loose extracted Xbox packs

The Xbox library scanner now accepts loose extracted packs with Rock Band
song metadata and matching MIDI/MOGG assets. It registers one read-only
directory per pack and leaves the existing title/content tree to the
structured mount. The same scanner runs on boot and Refresh Songs with Extra
Song Formats either way. The 155 extracted control was discovered both as a
standalone folder and as a loose pack beside structured content. The Windows
release build and six focused DLC, store, metadata, and refresh tests passed. See
`out/native-song-folders/loose-xbox-release.log`,
`out/native-song-folders/loose-xbox-verification/host-scan.log` and
`out/native-song-folders/loose-xbox-ctest.log`. Guest playback from the loose
path remains open.

### 2026-11-29 release integration and host checks

Startup and Refresh Songs now scan for compatible extra formats automatically.
The settings row and confirmation are gone. Profile migration drops the
retired setting, and boot argument normalization accepts its old spelling and
values. Completed host scans write a relative-path `badsongs.txt` report and
clear it when the corresponding root has no failures.

The chart adapter converts standard four-lane drum kick and pad events
to Rock Band MIDI. Five-fret tap and forced markers leave the playable note
stream unchanged. The chart CTest passed checks for matching marked/unmarked
MIDI, drum chords, sparse difficulties, open-note rejection and a fifth-pad
rejection. See `out/native-song-folders/closeout-chart-build.log`. The loose
adapter already rejects the `five_lane_drums` INI declaration.

On the external drive containing 1,777 Xbox packages, automatic and previous Off scans
returned the same identities without rejected or prepared native items. The
warm host medians were about 1,204 ms with automatic discovery and 1,156 ms
with Off, within the measured Off range of about 997–1,388 ms. The added
native classification walk took 128–232 ms. A first application-cache-miss
pass took 64.3 s with uncontrolled OS disk state. See
`out/native-song-folders/host-matrix/xbox-*.log`. These are host scans.

Genuine host audio probes prepared v12 Beautiful Soul and Remember the Name,
v13 Handle a Rope and Infected, and v16 Landslide. Landslide's prepared Ogg
payload matched the independently decoded reference byte for byte, as did
the v14 Prayer of the Refugee regression control. See
`out/native-song-folders/host-matrix/mogg-comparison.json`. Windows guest
playback of the added PS3 versions is a separate check.

The synthetic mixed-rate set produced byte-identical 480-PPQ MIDI and
12-channel, 48 kHz v10 MOGG from its loose, SNG and YARGSONG inputs. The
32-second output retained authored preview bounds of 5,100–21,400 ms.
A concurrent Windows host run prepared all three routes in 22.95 s total
and measured 17.66–30.87 ms warm scans and 10.2 MB peak RSS. Standalone
Windows tests passed 90 audio checks and 70 archive checks. The audio tests
caught the six-channel encoder's LFE filter and verified energy on all
six full-range channels after switching to uncoupled encoding. See
`out/native-song-folders/pc-stem-validation/host-report.json`.

The lifecycle host test detected an equal-size edit with its original mtime
restored on explicit deep refresh. The new generation kept the same package
ID. An already open stream survived the edit and removal. Cached partial-pack
diagnostics survived a new boot, and explicit retry recovered the repaired
record. Cache reclamation under pressure waited for the final process lease.
Moving an input to another canonical path gives it a new identity. Restoring
the original path reconnects the original identity. See
`out/native-song-folders/lifecycle-delivery/report.json`.

The mixed 27-package host scan used 22 Xbox controls and five native
sources, including direct PS3 v12/v13 PKGs and an authenticated extracted
v16 song. Initial native preparation took 6.47 s. Three warm processes
spent 83.43–98.99 ms in the native scan, with an 89.12 ms median.
Fresh-process peak working set was 9.81 MB. See
`out/native-song-folders/host-matrix/mixed-current-{0,1,2,3}.log`.

The PS3 adapter converts DXT5 art to 256×256 Xbox DXT1 and uses the stock
artwork for a malformed or missing cover. Wall Of Glass and Hometown
prepared from their original PKGs and equivalent extracted trees with
identical MIDI and MOGG bytes. Wall Of Glass's converted cover measured
47.46 dB RGB PSNR against the independent DXT5 decode. See
`out/native-song-folders/host-matrix/ps3-route-comparison.json` and
`art-comparison.json` in the same directory.

### 2026-11-29 Windows release guest checks

Retail Blitz discovered the loose four-lane drum chart with the retired
launch option set to `false`. The malformed SNG beside it produced a
relative path and reason in `badsongs.txt`. The healthy song completed
loading in 3,129 ms, paused and resumed, reached the named Results and
exited cleanly. See `out/shader-run/runs/dlc-final-drums/`.
This functional run used the loading screen's Skip action for graphics
preparation. Shader readiness and matched frame-time measurements are
separate acceptance checks.

The licensed extracted v16 Landslide fixture displayed its artwork,
paused and resumed, and reached the named Windows retail Results. The
guest rendered 5,686 gameplay frames over 584.4 s for the 201.7 s audio
fixture. This desktop session ran at about 10 fps. See
`out/shader-run/runs/dlc-final-landslide/`.

Ultimate played the 12-channel mixed-stem fixture through pause, resume
and its named Results. The guest loader returned in 3,588 ms. Also on
the rebuilt release, retail Blitz reached the named Results from the
bare SNG guitar/bass control. See `out/shader-run/runs/dlc-final-stems/`
and `out/shader-run/runs/dlc-final-archive/`.

All My Only Dreams displayed its cover, entered gameplay and paused and
resumed from both its original custom PKG and its equivalent extracted
tree. Both initial runs ended at the route timeout at about 8–9 fps.
An independent timing check confirmed that preparation retained all 39
tempo changes and the 178.557 s MIDI end marker. See
`out/native-song-folders/closeout-ps3-timing.json` and the
`dlc-final-custom` and `dlc-final-extracted` runs.

The original finalized Prayer of the Refugee PKG prepared with the
matching local RAP and reached its named Windows retail Results. Its
guest loader returned in 3,730 ms. The v14 playthrough ran continuously.
The extracted v16 playthrough provided the separate pause/resume check.
The first v14 route stopped because OCR joined the loadout title's words.
The retry matched the displayed title and exited cleanly. See
`out/shader-run/runs/dlc-final-protected-retry/`.

The longer v11 retests of All My Only Dreams reached the named Windows
retail Results after pause and resume from both the original PKG and
its equivalent extracted tree. See `out/shader-run/runs/dlc-final-custom-retry/`
and `out/shader-run/runs/dlc-final-extracted-retry/`.

The loose five-fret chart from the first smoke run reached the named
Results on the release rebuild. The four-lane drum chart also reached
Ultimate Results with Point Doubler activated through the existing
diagnostic controller route. See `out/shader-run/runs/dlc-final-loose-retry/`
and `out/shader-run/runs/dlc-final-powerup/`.

Quick Restart remounted and reloaded the loose drum chart from the pause
menu in Windows retail. The route finished the restarted playthrough,
returned to Your Songs, selected the same chart and reached Results again
in the same process. See `out/shader-run/runs/dlc-final-replay/`.

Refresh Songs scanned the live retail library after the loose chart and
malformed SNG were removed. The guest received zero DLC packages from
the test roots, `badsongs.txt` cleared, and the updated Your Songs view
displayed the stock tracks. Restoring the chart to its original path and
choosing Refresh Songs again published one package to the same process.
See `out/shader-run/runs/dlc-final-refresh-final/`.

The runtime summary records clean exits, the route checkpoints and SHA-256
checks of 50 fixture copies. All 50 matched their starting bytes. The
Refresh Songs runs deliberately moved test inputs and are excluded from
the hash comparison. See
`out/native-song-folders/closeout-runtime-summary.json`.

The Windows release preset completed and all 26 focused CTest cases
passed after the settings screen count was updated for the retired pages.
The earlier full suite passed 143 of 147. Its settings screen case passed
after the count fix. The path-policy case passed outside the sandbox.
The PCM timing stress in `audio_stability` passed in an isolated retest.
The Windows Bash path spelling in `dev_commands` failed in the full run.
See `out/native-song-folders/closeout-audio-stability-retest.log` and
`out/native-song-folders/closeout-final-build.log`, `closeout-focused-ctest.log`,
`closeout-ctest.log`, and `closeout-path-policy-host.log`.

Linux build validation is blocked on this machine. The installed Ubuntu
WSL VM failed to start twice with `HCS_E_CONNECTION_TIMEOUT`. macOS and
iOS build environments were unavailable. The checked Ultimate song list
calls its preview object with a song name, and no alternate preview-audio
path contract was established. The PC adapter uses the authored INI times
for previews of its prepared main audio.

### 2026-11-29 release years, backing gain, and quit transition

The Windows Ultimate run in `out/build/win-amd64-release/logs/rb_blitz_072.log`
showed invalid release years across loose PC songs, both archive formats,
and prepared PS3 DLC. The cached DTA omitted the field in all six checked
records. The new cache generation carries the source year through to
`year_released`. A host scan regenerated the eleven native packages and
verified the six reported years and the zero fallback for Loose Chart.
The guest read its warm song cache without opening song metadata in the
reported run. Only the prepared packages receive a revised discovery name
so the guest can load the new records while song keys and score IDs stay
stable.

I Want to Be Loved and Reckless each contain a stereo mix and no vocal
stem or playable vocals. Their previous MOGGs matched the source Vorbis
payloads byte for byte and assigned the same pair to every charted part.
The replacement layouts put the mix on the backing pair and give each
charted lane a silent pair. Host decoding verified the original sample
counts and two audible channels for both songs. The Windows host evidence
is in `out/native-song-folders/user-test-review/verification.json`.

Loose Chart entered gameplay at 14:04:21. The quit transition began at
14:04:44 with eight menu-music mounts resident and never reached the song
list before shutdown. The mount-root lookup used by eviction removed the
trailing separator before matching the registered prefix. Menu music now
registers the canonical root. The runtime regression test opens a file
through its mount alias, verifies that the open file pins the mount, and
retires the mount after the file closes. All 22 focused Windows CTest
cases passed. The final in-game retest is recorded below.

### 2026-11-29 RAP discovery for extracted folders

The Landslide RAP in the configured DLC root's `raps/` directory
authenticated its extracted EDAT. The shared search had only run for PKGs.
The Windows release scanner now publishes Landslide from that same layout
and still publishes the protected Prayer of the Refugee PKG. A separate
scan checked a renamed RAP beside `songs/`, both folder naming conventions,
shared placement, and recovery from cached rejection. Missing and mismatched
licenses still prevent publication. See
`out/native-song-folders/user-test-review/landslide-license-checks.log`.

### 2026-11-29 final Windows retest

The manual in-game retest passed for the reported release-year values,
note-hit volume in I Want to Be Loved and Reckless, returning from Loose
Chart, and Landslide discovery with its RAP in the shared library.
The Windows release build and six focused RAP and discovery CTest cases
passed after the license lookup change.

The retest log, `out/build/win-amd64-release/logs/rb_blitz_074.log`, records
12 native packages from one DLC root. Native discovery completed with 28
successful entries, 24 metadata reads, and zero enumeration failures. Loose
Chart's quit transition began at 14:35:48, retired a cold menu-music mount,
and returned to the song list at 14:35:49. The run shut down cleanly.
