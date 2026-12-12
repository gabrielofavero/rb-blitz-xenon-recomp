# Music library difficulty-sort crash

The owner's 2026-10-24 reproduction is Artist → Song Name → Difficulty, with
Select crashing on the second press before the Difficulty view draws.
`rb_blitz_322.log` records an invalid guest read at `0x72616E6F`.
The diagnostic build's `rb_blitz_323.log` confirms `sort_diff` finishes its native
sort before the same fault occurs while constructing the group headings.

The recorded PC and stack resolve to `DataArray::FindArray` (`0x823FAE00`),
called through `0x821C9550` from the difficulty-heading lookup `0x821D0F30`.
The original rank calculation (`0x821D16A8`) returns 0 for a band rank below
the first threshold (1), including missing/zero ranks. The heading lookup uses
that value directly as an index into `song_groupings` → `rank`.
Slot 0 is the symbol `rank`; the seven tier arrays occupy slots 1 through 7.
Interpreting the symbol text as a DataArray leads to reading the four bytes
`rank` as a pointer, then dereferencing it plus four: `0x72616E6B + 4`.

`src/hooks/song_sort.cpp` overrides only `0x821D0F30`: a nonpositive heading
index uses slot 1, the lowest difficulty heading. Every normal tier still uses
the original lookup. The rank calculation, numerical sorting, metadata and
installed game data are unchanged. This fix is unconditional for both retail
and Ultimate content.

`tests/song_sort_tests.cpp` executes the actual generated retail rank and
heading routines with an isolated synthetic table and the production hook.
`song_sort_guest_fixture.py` extracts the routines from codegen output so the
test does not maintain a second translation. The fixture supplies config lookup
and direct evaluation of its constant DataNodes. It neither launches nor
navigates the game.

The 101 checks reproduce the exact original invalid read with Windows SEH,
verify missing/zero/fractional ranks below 1, exercise both sides of all seven
band thresholds, compare valid headings against the original lookup, and check
the output node type and restored stack pointer. Run after building:

```powershell
ctest --test-dir out/build/win-amd64-release -R '^song_sort$' --output-on-failure
```

The owner's in-game confirmation of the corrected Difficulty view is pending.
The temporary vectored fault logger used for `rb_blitz_323.log` was removed;
it also observed ordinary faults that the runtime subsequently handled.

## Portrait library

The mobile My Songs panel switches layouts while it stays open. In landscape it
shows the original side preview and controls. Portrait moves the preview below
the song list and restores the touch footer. The native list keeps its song
provider and selected row. The Mac preview preserved the selected song through
both landscape sides and the return to portrait. The resized portrait list
accepted a song tap. Evidence is in
`out/_swap/mobile-auto-orientation-live/library-ready/`.

Portrait My Songs uses the installed guest scene and native song providers.
One centered header and the landscape header's animated arrow groups occupy the top; Sort and Search
sit below it with a larger gap. The grouped list keeps its headings, larger
rating stars and filled selection row. Taller rows allow song titles to wrap.
Portrait arrows use larger native art and invisible tap targets. Touch hides
their controller/key images; keyboard and controller input restore those images.
The persistent background panel owns arrow placement, including while library
pages transition. Page exits leave the native arrow press Flows and their
animated children in place. Library transition screens retain portrait cropping;
each departing and arriving panel keeps its own title, reading areas and footer.
Portrait content inherits `Parent.trans`, and horizontal transition keys scale
to the portrait canvas width while retaining the native timing and direction.
Transition-time scene lookups convert the PanelDir drawable view back to its
ObjectDir view and validate their shared virtual base before reading the scene's
object table. The virtual Hmx::Object pointer is used only for object names.
Album art, song title, artist, album, genre/year and difficulty occupy a fixed
card above the Back, Manage and Select actions. Wider portrait layouts reduce
the visible row count to keep the list clear of that card.

Dragging the scrollbar previews the native song group when it occupies enough
of the track to target reliably. Releasing in a different group jumps to the
start of that group. Dragging within the starting group keeps the chosen
position. The mouse wheel scrolls continuously. Landscape also offers the
Shortcuts popup. The Interface setting Scrollbar Shortcuts is on by default.
Search retains its keyboard and result provider, with a separate portrait row resource. The existing
keyboard dialog fills the phone width and uses larger input and action controls,
positioned above the screen center to leave room for the platform keyboard. Mouse and
touch targets use the projected guest geometry and respect modal input ownership.

These changes apply when the interface orientation is portrait, independently
of the gameplay orientation. Scene copies are generated from installed game
records; landscape resources and source archives are preserved. Authoring and
input code are shared across desktop and iOS backends.

Recommended uses a single album card with separate category, title, artist,
genre/year and description bands. Its carousel copies the header's resting
arrow meshes and texture without their animation, with invisible tap targets.
The footer contains Back on the left and Select on the right. Background
leaderboard requests do not draw the landscape loading label or an empty panel;
completed leaderboard states retain their native rows and status text.

## Landscape song management (2026-11-29)

My Songs uses X for Manage when a song row is selected. The guest panel shows
the local title, artist and source, along with the observed DLC date when
available. See Package fills the native Search results list with the catalogued
package membership, including hidden members. Selecting a result opens Manage
for that exact installed source. The normal Search provider and selection are
restored when returning to the library. The grouped provider filters hidden
song IDs before creating headings. Search temporarily builds the provider using Hidden Songs in Search
and restores the ordinary provider when search closes. Play Random filters the
same eligible IDs independently. A successful deletion removes the DLC source
and rebuilds My Songs when returning from Manage. The ordinary list, search,
and Play Random exclude stale rows for the removed package until native discovery
rebuilds the song cache. This filter is separate from saved Hide Song preferences.
If a deletion only partially removes a folder or the target disappears during
removal, the library requires native discovery before another song can launch.
