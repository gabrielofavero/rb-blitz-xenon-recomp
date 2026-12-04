# Rock Band Blitz: Xenon Recompilation

Welcome! :)

This project statically recompiles the Xbox 360 version of Rock Band Blitz using [ReXGlue](rexglue-sdk). Target platforms are Windows, Linux, macOS, Xbox One/Series (Dev Mode), iOS, and Android. Meta Quest 3 is planned for a later date.

I haven't planned for a Switch 1/2, Playstation Vita or PS4/PS5 release since I don't own those platforms. I want to be sure that I'm able to test on real hardware for every device I'm porting, so that's a huge no-no I'm afraid. But of course, you are free to fork this project away and make a port out of the codebase. You can also contact me if you with your port to be included here in the official project.

## Enhancements

My goal is to make the game feel native on each platform and add many quality of life features that make the experience way more enjoyable. Almost at the finishing line!

### General

| Feature                             | Type     | Description                                                                                                                                                                                                                                                                                                           |
| ----------------------------------- | -------- | --------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- |
| Custom resolutions                  | Toggle   | Up to 4K, with support for nonstandard aspect ratios, including ultrawide.                                                                                                                                                                                                                                            |
| Ultimate mod compatibility          | Built-in | All enhancements from Ultimate are compatible. Usage is recommended, as It adds features such as offline power-ups and new HUD elements; see the [Rock Band Blitz Ultimate repository](https://github.com/ultimate-mods-rb/blitz-ultimate) for the full list. The installers offer Ultimate as an optional download. |
| Main menu shader precompilation     | Built-in | Precompile shaders to **reduce** stutter when playing for the first time.                                                                                                                                                                                                                                       |
| Multiple game targets               | Toggle   | Switch between standard Rock Band Blitz, Ultimate, and the XBLA demo.                                                                                                                                                                                                                                                 |
| In-game messages and update checker | Built-in | The defunct Messages section now displays project announcements and updates.                                                                                                                                                                                                                                          |
| Offline power-ups without Ultimate  | Toggle   | Add offline power-ups to the base game; Ultimate already supports them.                                                                                                                                                                                                                                               |
| More frame rate options             | Toggle   | Further investigation and testing on more powerful hardware are needed.                                                                                                                                                                                                                                               |
| Portrait mode gameplay              | Toggle   | Play in a touch native way by clicking on the lane and swiping to switch lanes. Overlays also supported.                                                                                                                                                                                                              |

### Input types

| Feature                            | Type     | Description                                                                                                                              |
| ---------------------------------- | -------- | ---------------------------------------------------------------------------------------------------------------------------------------- |
| Mouse, keyboard, and touch support | Built-in | Navigate the interface and play songs.                                                                                                   |
| Custom mappings                    | Toggle   | Customize multiple inputs for gameplay and interface navigation.                                                                         |
| Custom button layouts              | Toggle   | Button icons and controller diagrams for keyboard/mouse, Xbox 360/Series, PlayStation 3/4/5, Switch 1/2, Steam Deck, and Meta Quest 2/3. |

### DLC management

| Feature                                                     | Type     | Description                                                                                                                                                                                                               |
| ----------------------------------------------------------- | -------- | ------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- |
| Download customs from [RhythmVerse](https://rhythmverse.co/) | Toggle   | Download custom songs through an in-game store.                                                                                                                                                                           |
| Multiple DLC format support                                 | Built-in | Automatically detects compatible Rock Band DLCs from Xbox 360, PS3. PC customs also suported (YARG, Clone Hero, Phase Shift, etc.). Check the [quick guide](docs/user-guides/dlc-compatibility.md) for more information. |
| Customizable DLC directory                                  | Built-in | You can place supported DLC packages side by side or use folders and subfolders to organize them however you want.                                                                                                       |
| In-game song manager                                        | Built-in | Delete DLC or hide songs from the library and menu music. For track packs, you can't delete a single song from it, but you can hide.                                                                                      |
| Multithreaded DLC loading                                   | Toggle   | Speed up DLC loading at startup, especially with 1,000 or more packages.                                                                                                                                                  |
| DLC crash fixes                                             | Built-in | Fix some DLC-related crashes during sorting and song loading.                                                                                                                                                             |
| Load Guard                                                  | Built-in | Instead of crashing, he game auto restarts if it fails to load a DLC.                                                                                                                                                    |
| Load Timeout                                                | Toggle   | If a DLC loading is stalling for too long, we can auto stop and restart the game instead of soft locking. You can configure for how long the game will wait.                                                              |
| "Refresh Songs" shortcut                                    | Toggle   | A main menu button to quickly re-scan your library without restarting. Keep in mind you can also simply back out from main menu and start the whole loading process again if yout don't want this shortcut.               |

### Main menu music

| Feature                              | Type   | Description                                                                                                         |
| ------------------------------------ | ------ | ------------------------------------------------------------------------------------------------------------------- |
| Library background music             | Toggle | Play songs from your library on the main menu. Song list picked at random and include both DLCs and built in songs. |
| "Play Current Song" main menu button | Toggle | Start playing the current menu song.                                                                                |
| Music player                         | Toggle | A main menu overlay that lets you browse and control background music.                                              |

### Interface

| Feature                          | Type     | Description                                                                        |
| -------------------------------- | -------- | ---------------------------------------------------------------------------------- |
| Main menu customization          | Built-in | Choose which items to show or hide on the main menu.                               |
| Custom in-game settings          | Built-in | Configure all new toggles in-game.                                                 |
| Achievement overlay              | Built-in | Achievement notifications and menus use custom styling to match the game's design. |
| Ultimate's "Song Search" overlay | Built-in | Adapt the keyboard prompt for controllers and other input devices.                 |
| Settings Labels overlay          | Toggle   | Show an in-game explanation of each setting.                                       |
| Portrait mode interface          | Built-in | Rearrange the interface for touch controls and mobile navigation.                  |

### Platform exclusive features

| Platform           | Feature              | Type     | Description                                                                                                                  |
| ------------------ | -------------------- | -------- | ---------------------------------------------------------------------------------------------------------------------------- |
| Xbox, iOS, Android | In game installer    | Built-in | The game package also installs the game on first boot.                                                                       |
| Xbox               | Custom DLC directory | Built-in | You can pick an outside folder for saving and selecting your DLC. Very useful if you have those in an external drive         |
| Xbox               | App mode protection  | Built-in | If you lauch the game on the wrong mode, you will be prompted to change it isntead of simply crashing                        |
| Xbox               | Advanced menu        | Built-in | On app mode dialog, you have special options to restore settings in case your game soft locked or to change the custom DLC  |

## How to run

Builds for the target platforms will be available on the [Releases page](https://github.com/gabrielofavero/rb-blitz-xenon-recomp/releases). Desktop packages ask you to select the game assets during installation or on first launch. Mobile builds work by importing assets on first launch.

You can also build the game from the terminal, including private mobile builds with verified assets. The Android APK and its release gates are in active bring-up. Meta Quest remains a later target. [Build and run](docs/tech-guides/build-and-run.md) · [Android build and acceptance](installer/android/README.md)

## How is content handled?

The original Xbox 360 executable and retail game archives are not included in the repository or installers. You provide the game package or its extracted contents; the port runs statically recompiled game code with project patches and hooks, and imports the required assets locally. See [content packaging](docs/tech-guides/distributable.md) for details.

* The Windows installer cover adapts existing, publicly available box art.
* New button icons and controller diagrams are adaptations of real human work! The PlayStation 3 glyphs are also recreations, not the original PS3 assets.
* The app icon is the only fully AI-generated artwork: a recreation of the original 64 × 64 Xbox 360 icon. Monochrome and Apple packaging variants are processed exports of supplied icon artwork; see [app icons](assets/icon/README.md).

Artwork credits: Nicolae (XELU) Berbece and Paul Paun (button and controller layouts); [haaldor](https://github.com/haaldor/Xelu_prompts_SVG) (SVG adaptation); zacksly (Switch 1/2 controllers); Valve and Meta (official device artwork adapted for Steam Deck and Quest). See the [attribution record](assets/controller/Attributions.txt).

Thanks to the Onyx Music Game Toolkit project for the Rock Band song format references. [Onyx](https://github.com/mtolly/onyx)

## Project status and future support

This project is in active development. The goal is to be able to make a pre-release for beta testers until the end of 2026.

The game is already in a very good shape. All the main features are already implemented and I've done many adjustments to improve the game performance. 

The challenge now is to make the experience consistent across platforms and find edge cases. I'm testing on every single target platform, looking for edge cases, bugs when combining different settings and so one. The ideia is that, once the pre-reselase is out, I'll be able to collect feedback from people with different specs than mine, but still I rather focus more on this stage to at least cover some of the possible isssues.

Once pre-relase (v0.1.0) is out, please report problems on the [Issues page](https://github.com/gabrielofavero/rb-blitz-xenon-recomp/issues), including your hardware, OS, game build, and steps to reproduce them. I ask you to please leave expectations in check on the pre-releases, because the goal here is not to present the game as a finished product yet, but rather find more peope to help me locating bugs and optimization points.

Once the game is stable enough, I'll release version 1.0.0 and shift the focus to smaller bug fixes. This is a humongous project for a single dev, and I haven't helped myself by making so many platforms compatible, so please provide feedback as this is the only way to ensure a fully stable port in the future!

## Was AI used?

Yes. This is an AI-assisted project. I also make changes manually and apply my own software development skills throughout the process.
