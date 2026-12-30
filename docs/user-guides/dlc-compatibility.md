# DLC Compatibility

This project supports multiple formats, including Xbox 360 DLC, PlayStation 3 DLC, and PC songs. The PC formats are similar to what YARG supports, though there are some exceptions.

In terms of organization, you have many options. You can put all packages directly into the dir or organize them into multiple folders and subfolders. We search up to 32 folders deep, so go nuts.

Blitz looks for compatible songs at startup, when you use **Refresh Songs**, and when you refresh after a store download. The loading panel uses one progress bar and shows how many files or import sources it has checked once the total is known. A pack or archive can contain several songs and counts as one import source. The first scan of new songs can take longer. Blitz saves the prepared files in its cache for later scans.

With **Background Music** set to **Library**, compatible DLC can play regardless of its source format. Blitz can queue imported songs as soon as it prepares them.

Blitz also caches song details for unchanged Xbox 360 packages when it can
verify their file information. Use **Refresh Songs** after editing or replacing
a package. A repacked Xbox 360 DLC file in a flat library can be refreshed even
when it keeps the same name, size, and modification time. Keep the new
modification time when editing a file without repacking it.

If a song fails to import, look for its path and reason in `badsongs.txt` in the DLC folder. Blitz updates this report at startup and after Refresh Songs. If Blitz cannot write the report, it records the failure in the game log. If the format is unsupported, try converting it into a Rock Band 3 Xbox 360 `CON` with [Onyx](https://github.com/mtolly/onyx).

## Accepted formats

### Xbox 360

Drop Rock Band `CON`, `LIVE`, or `PIRS` files into the DLC library. You can also leave each extracted pack in its own folder, as long as the `songs/` folder is still there.

### PlayStation 3

PS3 packages vary in audio format and encryption, so it's not guaranteed that every song will work.

You can either use the `.pkg` file or the original extracted DLC folder from your PS3 or RPCS3 drive. Keep in mind that some retail songs require a matching RAP, even after the package has been installed. If your song needs one, here’s where it goes.

- **PKG file** — Put the RAP beside the PKG with the same base name (like `mysong.pkg` and `mysong.rap`) or name it after the content ID.
- **Extracted folder** — Put the RAP in the original DLC folder, beside `songs/`. A single RAP there can have any filename ending in `.rap`. When several are present, Blitz tries filenames that match the content ID, the DLC folder, or the song's folder inside `songs/`.
- **Shared collection** — Put content-ID-named RAPs in the configured DLC folder or its `raps/` subfolder. Both PKGs and extracted folders can use them.

Blitz verifies that the RAP matches the song before import. After adding a RAP, use **Refresh Songs** or restart Blitz. If you have [Onyx](https://github.com/mtolly/onyx), you can copy matching RAPs from its `onyx-resources/raps/` folder into your shared collection.

### PC (Clone Hero, YARG, etc.)

You can use compatible MIDI (`notes.mid` or `notes.midi`) or a `notes.chart` with five-fret guitar, five-fret bass, or four-lane drums. Some special cases are unsupported (like five-lane drums or karaoke). For taps and forced notes, Blitz plays the fretted notes as usual and ignores the markers.

Keep `song.ini`, the chart, and the audio together in one folder, or drop in an `.sng` or `.yargsong` file directly.

Audio can be WAV, MP3, FLAC, Ogg Vorbis, Opus, or mono/stereo PCM AIFF at 44.1 or 48 kHz. Blitz mixes `rhythm` into the backing and combines numbered stems such as `drums_1.ogg` and `vocals_1.ogg` into their instrument mixes. Song list previews use the authored `preview_start_time` and `preview_end_time` from `song.ini` when valid. A stereo mix plays as backing audio at a steady level through lane changes, hits, and misses. Independent instrument muting requires separate stems.

### Rock Band 4 (extracted PS4 add-ons)

Point the DLC library at RB4PC's `addcont` folder or an individual extracted add-on. Keep each song's files together; you don't need to reorganize the folders.

This support targets RB4PC add-ons. Original PS4, base Rock Band 4 add-ons haven't been tested. Encrypted audio and PS4 `.pkg` files aren't supported.

## What Blitz skips

* Wii and Xbox One Rock Band DLC packages.
* Packages from games other than Rock Band (Guitar Hero, for example).
* Unsupported PS3 audio versions. We cover MOGG versions 10, 11, 12, 13, 14, and 16, but your package might use a different version.
* `.chart` files with open notes, 2× kick, or a fifth drum pad.
* Packages and folders that are still compressed (`.zip`, `.rar`, `.7z`, etc.). Extract them first.

## Sharing the DLC folder with other games

The easiest way to share songs is to point both games at the same folder, as long as both read its layout. Use real subfolders for your songs. Blitz skips linked folders during discovery.

## Group Song Versions

Your Songs groups likely versions of the same song when the artist and title match after
normalizing spelling, punctuation, featured credits, and edition labels such as “RB3 Version”
and “Live.” The list prefers the original title. Search can still find a group by one of its
version titles.

- **Select** the group to open its versions. Select a version to continue to play, or use
  **Manage** on that version.
- **Manage** the group to open the same list. Select a version to manage it.

Each version keeps its own scores and song management options. Change **Group Song Versions**
under **Help & Options → Game → Library & Store** to show each version as its own row.
