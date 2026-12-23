# Android host UI fonts

System typography differs by platform. The Android package uses the following unmodified redistributable faces in place of the Windows system fonts for settings captions, status text, the search keyboard, and the related host dialogs and toasts. The guest's authored title fonts have their own texture assets.

| Packaged face | UI role | Upstream source | License |
| --- | --- | --- | --- |
| `Selawik-Regular.ttf` | Segoe UI-compatible caption | [Microsoft fonts, pinned source](https://github.com/microsoft/fonts/blob/3ad5b6bc295a14cabb5a5ff790171655883137fb/Selawik/selawk.ttf) | [OFL 1.1](Selawik-LICENSE.txt) |
| `LiberationSans-Regular.ttf` | Caption fallback glyphs, including Greek and Cyrillic | [Liberation Fonts 2.1.5 TrueType release](https://github.com/liberationfonts/liberation-fonts/files/7261482/liberation-fonts-ttf-2.1.5.tar.gz) | [OFL 1.1](Liberation-LICENSE.txt) |
| `RobotoCondensed-Bold.ttf` | Condensed bold prompts | [Google Roboto, pinned hinted binary](https://github.com/googlefonts/roboto/blob/38062f4b4a0be4346d07a928408da21602545e9e/src/hinted/RobotoCondensed-Bold.ttf) | [Apache 2.0](Roboto-LICENSE.txt) |
| `LiberationSans-Bold.ttf` | Arial Bold-compatible heading | [Liberation Fonts 2.1.5 TrueType release](https://github.com/liberationfonts/liberation-fonts/files/7261482/liberation-fonts-ttf-2.1.5.tar.gz) | [OFL 1.1](Liberation-LICENSE.txt) |

The original binaries total 1,371,840 bytes. The Android packager stages the fonts in `runtime/assets/fonts` and the corresponding notices in `runtime/licenses/fonts` through the runtime license inventory. Other native platforms retain their installed-font policy.

In a Windows metric comparison at 64 pixels on 2026-12-21, the advances of seven representative UI strings differed by at most 1.1% for Selawik against Segoe UI and 3.6% for Roboto Condensed Bold against Arial Narrow Bold. Liberation Sans Bold matched Arial Bold for all seven strings. Android device visual acceptance remains pending.
