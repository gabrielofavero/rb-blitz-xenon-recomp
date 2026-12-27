# Rock Band Blitz: Xenon Recompilation

Welcome! :)

This project statically recompiles the Xbox 360 version of Rock Band Blitz using [ReXGlue](rexglue-sdk). Target platforms are Windows, Linux, macOS, Xbox One/Series (Dev Mode), iOS, and Android. Meta Quest 3 is planned for a later date.

Testing a build? See [how to report a bug and find your logs](docs/tech-guides/build-and-run.md#reporting-a-bug).

I haven't planned for a Switch 1/2, PlayStation Vita, or PS4/PS5 release since I don't own those platforms. I want to be sure that I'm able to test on real hardware for every device I'm porting to, so that's a huge no-no, I'm afraid. But of course, you are free to fork this project away and make a port out of the codebase. You can also contact me if you want your port to be included here in the official project.

## Enhancements

### General

| Feature                             | Type     | Description                                                                                                                                                                                                                                                                                                                                    |
| ----------------------------------- | -------- | ---------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- |
| Custom resolutions                  | Toggle   | Up to 4K, with support for nonstandard aspect ratios on compatible devices (ultrawide for desktop, large phone resolutions for mobile).                                                                                                                                                                                                        |
| Ultimate mod compatibility          | Built-in | All enhancements from Ultimate are compatible. It's optional, but I recommend using the mod as it adds many gameplay customizations. See the [repo](https://github.com/ultimate-mods-rb/blitz-ultimate) for the full list. All installers offer to download it for you automatically.                                                           |
| Main menu shader precompilation     | Built-in | During the main loading screen, we precompile shaders to reduce stutter when playing for the first time. You can skip this step, but doing so can drastically reduce performance.                                                                                                                                                              |
| Multiple game targets               | Toggle   | Up to three different targets are available. Rock Band Blitz is the retail game without Ultimate. Ultimate, if installed, has the mod built in. Demo is the Xbox Live Arcade trial experience.                                                                                                                                                 |
| In-game messages and update checker | Built-in | The defunct Messages section now shows changelogs that I post and checks if your version is up to date. If you are online, this information is fetched dynamically.                                                                                                                                                                            |
| Offline power-ups without Ultimate  | Toggle   | Since the ability to play the game offline with power-ups is a core improvement, I've made my own reimplementation of the feature if you choose to play without Ultimate. If you're on Ultimate, you'll use their implementation, but both give the same results.                                                                              |
| Custom framerates                   | Toggle   | You can lock the game to 30, 60, or 120 fps. You can also leave it unlocked. High framerates don't affect gameplay negatively.                                                                                                                                                                                                                 |
| Touch-optimized gameplay            | Built-in | Play with native touch controls. Tap the first half of the screen to play the first note or the second half to play the second note. Swipe to change lanes. You can deploy a power-up by tapping its icon or tilting or shaking your device, depending on your settings. The How to Play section was also adapted to teach these new controls. |
| Advanced menu                       | Built-in | A special menu for recovery settings that also lets you change the default folders if the game version allows it. Useful in case your game softlocks due to invalid settings or settings your device can't handle. Shouldn't be needed as the game becomes more stable over time.                                                              |

### Controls

| Feature                            | Type     | Description                                                                                                                                                                                                                                                                                                        |
| ---------------------------------- | -------- | ------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------ |
| Mouse, keyboard, and touch support | Built-in | If your device supports any of those input types, you can use it instead of or alongside a controller.                                                                                                                                                                                                             |
| Custom bindings                    | Toggle   | You can customize what buttons do what actions for the controller, mouse, and keyboard. Interface mapping is separated from gameplay, meaning you can have different layouts for gameplay and menu navigation.                                                                                                     |
| Custom button layout images        | Toggle   | We have many button images for different input types and console families: Xbox 360/Series, PlayStation 3/4/5, Switch 1/2, Steam Deck, and Meta Quest 2/3. On most devices, we default to the original (Xbox 360), while some dedicated builds come with their own layout by default (Xbox Dev Mode, for example). |

### Downloadable Content

| Feature                                                     | Type     | Description                                                                                                                                                                                                                                                             |
| ----------------------------------------------------------- | -------- | ----------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- |
| Download customs from [RhythmVerse](https://rhythmverse.co/) | Toggle   | The original music game store was adapted to use RhythmVerse, a free site for custom DLC. This means you can download content directly in-game.                                                                                                                         |
| Download manager and sync prompts                           | Built-in | You can download multiple DLCs at the same time. The game also checks for pending songs to sync to your library when you leave the page.                                                                                                                                |
| Multiple DLC formats                                        | Built-in | Automatically detects compatible Rock Band DLC from Xbox 360 and PS3. PC customs are also covered (YARG, Clone Hero, Phase Shift, etc.). Check the [quick guide](docs/user-guides/dlc-compatibility.md) for more information, as there are some exceptions.              |
| Flexible DLC detection                                      | Built-in | You don't need to structure your DLC dir in a specific way for it to be read by the game. Drag and drop (almost) as you wish. Check the [quick guide](docs/user-guides/dlc-compatibility.md) for more information.                                                       |
| Group Song Versions                                         | Toggle | Shows likely versions of the same song on one row in Your Songs. This helps to organize live versions, RB3 versions etc in a collapsed view |
| Delete DLCs in-game                                         | Built-in | You can delete DLC files directly from the Manage menu. Note that we cannot delete the 3 built-in songs or individual songs from a track pack. If the DLC dir is read-only, the operation is also blocked.                                                              |
| Hide DLCs in-game                                           | Built-in | Song files are still present, but they won't show up in My Songs or play in the background. They can still be accessed using Ultimate's search feature, and you can unhide all songs in settings. Very useful for in-game songs and specific songs inside a track pack. |
| Multithreaded DLC loading                                   | Toggle   | This speeds up DLC loading at startup, especially if you have 1,000+ songs. Useful, but it won't give you insane speeds because loading that many songs is still demanding for the game.                                                                               |
| DLC crash fixes                                             | Built-in | Fixed many issues with custom DLC that made the base game crash. This means some custom songs that don't play in the original game are compatible here.                                                                                                                 |
| Load Guard                                                  | Built-in | If a DLC package has a problem (corruption, invalid charting, etc.), the game will restart automatically instead of simply crashing.                                                                                                                                    |
| Load Timeout                                                | Toggle   | If a DLC package takes too long to load, the game can restart automatically. You can configure how long the game waits or disable the timeout entirely.                                                                                                                 |
| "Refresh Songs" shortcut                                    | Toggle   | A main menu option to quickly rescan your library. Especially useful on touch devices without a built-in Back button, where you can't back out of the main menu to the loading screen.                                                                                  |

### Main menu music

| Feature                  | Type   | Description                                                                                                                    |
| ------------------------ | ------ | ------------------------------------------------------------------------------------------------------------------------------ |
| Library background music | Toggle | Play songs from your library on the main menu. The song list is picked at random and can include both DLC and built-in songs. |
| Play Current Song        | Toggle | If library background music is enabled, clicking on this main menu shortcut will automatically select the song that's playing. |
| Music player             | Toggle | A main menu overlay that lets you browse and control background music.                                                         |

### Interface

| Feature                          | Type     | Description                                                                                                                                                                                                                                                                                                                                    |
| -------------------------------- | -------- | ---------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- |
| Multilingual support             | Built-in | If your device uses one of the supported languages (English, Spanish, French, German, Italian, and Portuguese), the game will automatically select it on boot. English is the default when the language is unsupported or can't be detected. You can also force a language in settings. All new labels from this project are fully translated. |
| Main menu customization          | Built-in | Choose which items to show or hide on the main menu. By default, some defunct options from the retail game are hidden (leaderboards, music store), but you can customize the menu as you wish.                                                                                                                                                 |
| Custom in-game settings          | Built-in | All the toggles for customizing the new features are available in-game under Help & Options. This menu was drastically reorganized to fit every new setting in a category that makes sense. We do not use launchers or in-game overlays for that, as they take away from the experience.                                                       |
| In-game achievements             | Built-in | You can still earn achievements in-game! They're tracked in-game and pop up in a cool style that matches the game's visuals. The Achievements option on the main menu also shows a custom panel with the full list. Note that these aren't linked to Xbox LIVE.                                                                                |
| Achievement customization        | Toggle   | You can resize achievement dialogs or disable them completely.                                                                                                                                                                                                                                                                                 |
| Ultimate's "Song Search" overlay | Built-in | If you use the Ultimate feature for searching a song, there is now a custom panel that makes it easier to use touch controls and virtual keyboards.                                                                                                                                                                                            |
| Settings Labels overlay          | Toggle   | Since it might not be obvious what some of the new settings do, some menu buttons have a short explanation at the bottom of the screen. You can customize the size of these captions or hide them entirely.                                                                                                                                    |
| Custom tips                      | Built-in | Some of the in-game tips that show on the loading screen are no longer useful as they mention defunct online-only features. These are now hidden, and we also have new tips to cover some of this project's features.                                                                                                                          |

### Platform-exclusive features

| Feature                                  | Platform                                            | Type     | Description                                                                                                                                                                                                                                                                                  |
| ---------------------------------------- | --------------------------------------------------- | -------- | -------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- |
| Portrait Mode                            | Windows<br />Linux<br />macOS<br />Android<br />iOS | Built-in | A brand-new portrait interface, optimized for touch devices. Maybe one of the biggest features. I've tried to make it look as close as I could to the original game's design, but keep in mind I've taken some liberties where I thought a change would improve accessibility.               |
| Custom Interface & Gameplay Orientations | Windows<br />Linux<br />macOS<br />Android<br />iOS | Toggle   | You can customize the orientation of the interface and gameplay. You can have a specific orientation for the menus and another one for gameplay. Note that the landscape interface uses the original game's design, so it is not recommended for touch as many options are simply too small. |
| Auto-rotate game orientation             | Android<br />iOS                                    | Toggle   | The game is able to change its orientation between portrait and landscape depending on how you hold your phone. This can be disabled in settings.                                                                                                                                            |
| Custom DLC directory                     | Windows<br />Linux<br />macOS<br />Xbox             | Built-in | You can pick any folder for reading your DLCs, including external devices. If the folder is read-only, any songs downloaded via RhythmVerse will be saved in the default dir.                                                                                                                |
| App Mode protection                      | Xbox                                                | Built-in | In Xbox Dev Mode, the system automatically sets the game to App Mode, which has too little memory to run it. If you start the game in this mode, it asks you to switch to Game Mode instead of crashing.                                                                                     |

## How to run

Builds for the target platforms will be available on the [Releases page](https://github.com/gabrielofavero/rb-blitz-xenon-recomp/releases). For desktop devices, you can choose between an installer and a portable build. For mobile and Xbox, the package opens the installer on your first run and automatically starts the game on later runs if installation was successful.

If you want, you can also get this project's source code and build the game directly. This can be useful if you wish to test unreleased work or automatically create a portable build with the assets already included. Please keep builds with prepackaged assets for personal use. Guides are available at [Build and run](docs/tech-guides/build-and-run.md) · [Android build and acceptance](installer/android/README.md).

## How is content handled?

None of the original game code or assets are included in this project's source code or any of the installers. You'll need to provide the Xbox 360 game package yourself. Only then will the game apply its modifications to make it compatible with the target device.

Some other assets:

* An adapted version of the box art is used during the Windows installer flow.
* An adapted version of the background is used as a cover image for the Xbox build.
* The button icons and controller diagrams for the new control schemes are adaptations of real human work! The PlayStation 3 glyphs were also recreated, meaning we don't import from the PS3
* The app icon is the only fully AI-generated artwork. It's a recreation of the original 64 × 64 Xbox 360 icon and is used on most platforms. Monochrome and Apple packaging variants are processed exports of supplied icon artwork. See [app icons](assets/icon/README.md).

## Project status and future support

This project is in active development, with no ETA so far for a stable release. My goal is to launch a pre-release by the beginning of 2027, but it's not guaranteed. A full stable release will only come once I have enough feedback that the game works well on every platform.

A quick status update of the current work (December 2026):

* The game boots and renders correctly on all the platforms I've tested.
* Most of the main features and improvements are already implemented. I'm now just improving existing features and fixing edge-case bugs.
* I have a working build pipeline on all targeted platforms, but I've only extensively tested the Windows, macOS, and iOS versions so far.
* Performance was already optimized for Windows and Xbox. I'm now trying to improve it on macOS and iOS. It's a heavy game even though it's from the Xbox 360 era, so I'm doing my best to make it use as few resources as possible. Once that's done, I'll move on to Android and Linux. At the moment, this is the biggest part of the remaining work.

Once the pre-release (v0.1.0) is out, please report problems on the [Issues page](https://github.com/gabrielofavero/rb-blitz-xenon-recomp/issues), including your hardware, OS, game build, and steps to reproduce them. I ask you to please keep expectations in check for the pre-releases as the goal is to find more people to help me spot bugs and places where performance could improve.

You can also contact me here or on [Reddit](https://www.reddit.com/user/GabrielXZLIVE/) if you want to alpha test!

## Was AI used?

Yes. This is an AI-assisted project. I also make changes manually and apply my own software development skills throughout the process.

## Credits

Thanks to everyone whose work made this project possible!

* **Harmonix** and the original **Rock Band Blitz** team. Their full credits are in the game's Credits screen.
* **Gabriel Fávero** (me :P) developed the recompilation, and **Synchrony** developed the Ultimate 2.0 mod.
* **ReXGlue Team** for the recompiler, **XenonRecomp** for static recompilation, and the **Xenia Project** for emulation research.
* **band3_recomp** by **ihatecompvir** for Rock Band 3 engine references, **MiloLib** for asset tooling, and **Onyx Music Game Toolkit** for song format references.
* **RhythmVerse** for the custom song store.
* **Nicolae (XELU) Berbece** and **Paul Paun** for the adapted button and controller layouts, and **zacksly** for the adapted Nintendo Switch 1/2 layouts. The Steam Deck and Quest 1/2 layouts are adapted from official public device artwork.
