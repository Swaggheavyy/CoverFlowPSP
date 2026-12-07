# Cover Flow PSP

**Your PSP, PS1, Game Boy and NES games on a 3D shelf of real box art, right on your PSP.**

### [⬇ Download Cover Flow PSP v1.0](../../releases/latest) &nbsp;·&nbsp; [☕ Support me on Ko-fi](https://ko-fi.com/swaggheavyy) &nbsp;·&nbsp; [💬 Join the Discord](https://discord.gg/55SW5jUHv7)

Cover Flow PSP will always be free. If you enjoy it, feel free to support me on
[Ko-fi](https://ko-fi.com/swaggheavyy). Made by **SwaggHeavyy**.
Got a PS3 too? Try [Cover Flow Pro](https://github.com/Swaggheavyy/CoverFlowPro).
Show off your setup, share ideas or get help in the
[Swagg Hub Discord](https://discord.gg/55SW5jUHv7).

![The PSP tab](docs/screenshots/psp-tab.png)

| | |
|---|---|
| ![The PS1 tab](docs/screenshots/ps1-tab.png) | ![The Game Boy tab](docs/screenshots/gb-tab.png) |
| ![The NES tab](docs/screenshots/nes-tab.png) | ![Homebrew and games without box art as UMD discs](docs/screenshots/umd-look.png) |

**Cover Flow PSP Setup** (on your PC) finds your games and downloads their box art:

<img src="docs/screenshots/setup.png" alt="Cover Flow PSP Setup" width="460">

**Up and running in two minutes:**

1. Download the zip from [Releases](../../releases/latest) and unzip it.
2. Plug your PSP in with USB (Settings → USB Connection), or put its memory card in your PC.
3. Run **Cover Flow PSP Setup.exe** and press **Install**. It finds your games and downloads their real box art.
4. On the PSP, open Game → Memory Stick → **Cover Flow PSP**. (Needs custom firmware: ARK-4 recommended.)

No Windows PC? Copy the zip's `PSP` folder to your memory card: Cover Flow PSP makes
covers from your games' own XMB pictures. The full guide is the zip's *Read Me.txt*.

---

A cover flow launcher for the PSP, in the spirit of RetroFlow on the Vita and
Cover Flow Pro on the PS3. Your games appear as 3D cases on a lit stage, one tab
per console, shown with the console's logo (only consoles you have games for get
a tab):

| Tab | What it shows | Case |
|---|---|---|
| **PSP** | `.iso` / `.cso` in `ISO/` | UMD keep-case with the black PSP spine |
| **PS1** | PS1 EBOOTs in `PSP/GAME/<game>/EBOOT.PBP` | jewel case with hinge |
| **GAME BOY** | `.gba`, `.gbc`, `.gb` ROMs | cardboard box |
| **NES** | `.nes` ROMs | cardboard box |

The PSP can't download covers, so they are put on the memory card from a PC:
**Cover Flow PSP Setup** reads every game's ID, downloads its real box art and
turns it into ready-to-draw PSP textures. Games with no box art (homebrew, or
everything when there's no internet) get a cover made from their own XMB
pictures, and PSP ones show as UMD discs. Without Setup, the app makes those
covers itself the first time it starts.

This folder is the public release: the app's source, the PC tools and the
download builder. (A personal build with its own cover pack lives outside it.)

In the XMB it has its own logo icon, a title card over the stage background,
and a short, calm music loop that plays while the icon is selected.

## Sound and music

* **Sound effects** for scrolling, switching tabs, opening and closing menus
  and starting a game, in six styles: **XMB** (soft glassy ticks and chimes in
  the spirit of the PSP's menu; made for this app, not copied from Sony's
  firmware), **Alien**, **Computer**, **Aero**, **Imperial** and **Arcade**
  (8-bit). The first four styles are Cover Flow Pro's own designs.
* **Background music:** five calm stations made for this app, about 2½
  minutes each and looping smoothly: **Aqua** (water drops, ocean swell, warm
  pads), **Zen** (singing bowls, plucked strings, wind), **Drift** (soft keys,
  home-screen feel), **Nebula** (wide spacey pads, shimmering bells) and
  **Rain** (rain on the window, mellow keys). Choose *All (Shuffle)* or one
  station; SELECT skips to the next song while shuffling.
* **Your own music:** put `.mp3` files in `PSP/GAME/CoverFlowPSP/data/music`
  and they join the list.
* While music plays the PSP runs at 333 MHz, so the MP3 decoding never makes
  the flow stutter. With music off it stays at the normal 222 MHz.

## Backgrounds

**Stage** (light ribbons, floating glass PlayStation shapes), **Waves** (flowing
XMB-style lines), **Aqua** (light shafts and rising bubbles), **Aurora**
(northern lights over mountains and a lake), **Space** (a nebula with stars
drifting past) and **Plain**. All of them take the UI colour, so every theme
works with every background. To use your own pictures, put `.png` or `.jpg`
files in `PSP/GAME/CoverFlowPSP/data/backgrounds`. They appear after the
built-in ones, cropped to fill the screen.

## Install (what the download's Read Me says)

1. **Custom firmware** on the PSP (ARK-4 recommended; PRO / LME also work). It is
   what starts the ISOs, PSN games and PS1 games.
2. Connect the PSP with USB (Settings → USB Connection) or put its memory card in
   the PC, run **Cover Flow PSP Setup.exe** and press **Install**.
   Or, without Setup, copy the download's `PSP` folder to the root of the card.
3. Games go where the PSP expects them:

   | Games | On the memory card |
   |---|---|
   | PSP games (`.iso` `.cso` `.zso`) | `ISO/` (subfolders are fine, one level) |
   | PSN games, homebrew, PS1 EBOOTs | `PSP/GAME/<folder>/EBOOT.PBP` |
   | GBA / GB / GBC / NES ROMs | `ROMS/` (or the emulator's own folder) |

   On a PSP Go, the internal storage (`ef0:`) is searched too.
4. Start **Cover Flow PSP** from Game → Memory Stick.

## Controls

| Button | In the flow | In a menu |
|---|---|---|
| ← → (or the analogue nub) | Previous / next game (hold to scroll faster) | Change a value |
| ↑ ↓ (or □) | Jump to the previous / next letter | Move between rows |
| L / R | Previous / next tab | |
| ✕ | Launch the game | Select |
| △ | Game info (year, developer, disc ID, size, file, what it opens in) | |
| SELECT | Next song (while music is on shuffle) | |
| START | Settings | Close |
| ○ | | Back |

**Settings:** UI colour (8 themes), background, sound effects and their
volume, music and its volume, 3D cases or flat covers, homebrew look (game case
or UMD disc), reflections, moving background, Find New Games, show all
homebrew / PSN, ignore "The" when sorting, which emulator Game Boy / NES games open
in, the info line, show FPS (the frame rate in the corner), about, and exit to XMB. They are
saved in `PSP/GAME/CoverFlowPSP/settings.ini`, together with the last game on
each tab, so the flow is where you left it when you come back from a game.

## Homebrew, PSN games and the UMD look

Homebrew games (`PSP/GAME/<folder>/EBOOT.PBP`) and PSN downloads are in the
**PSP tab**, mixed in alphabetically with the ISOs. Homebrew has no box art
anywhere, so its cover is made from its own artwork (background picture, logo
and title). Renaming a homebrew folder is fine: it's also recognised by its own
title. A PSP ISO that has its own art but isn't in any game database (a homebrew
port) counts as homebrew too.

* **Homebrew Look** (Settings) shows all homebrew, and every game whose cover was
  made from its XMB pictures, as **UMD discs** (the default on a new install) or as
  **game cases**. The UMD is made to look like the real thing: the white UMD shell with the PSP
  logo and the notch, the printed disc in its window (the game's own background on
  the ring and its logo below the white "UMD" hub), and a name plate underneath with
  the title. Games found with Find New Games get their disc label made on the PSP.
* **Any PSP game** can be a UMD or a case on its own: open its info card (triangle)
  and press **square** (Show as UMD / Show as Case). The choice is remembered
  (`data/looks.txt`). Official games show their XMB pictures on the disc.

## Find New Games

**Settings > Find New Games** searches the whole PSP (Memory Stick, and the internal
storage on a PSP Go) for everything the XMB shows that isn't in the list yet:

* ISOs / CSOs in `ISO/`, PS1 EBOOTs, **PSN downloads** and **homebrew** in `PSP/GAME`.
  Emulators (gpSP, NesterJ, RetroArch), system updates and Cover Flow PSP itself
  are left out.
* Each one gets a cover made **on the PSP** from the game's own icon and background
  picture, with its title (a PS1 one gets a jewel-case front). Covers are saved in
  `data/covers/auto/`, so this happens once.
* With **Show All Homebrew / PSN** on (the default), every PSN and homebrew game
  on the PSP is in the PSP tab, found each time the app starts. Off: only the ones
  in the cover pack.
* A homebrew with ROMs inside it is treated as their emulator, not a game.
* New games get their covers by themselves: at start-up Cover Flow PSP makes one
  for every game without a cover (press O to skip; the rest are made next time).
* PSN downloads start through the custom firmware the same way ARK-4's own menu
  starts them (an installed update, PBOOT.PBP, is used when there is one).

For real box art instead of a made-up cover, run Cover Flow PSP Setup again.

## Game Boy and NES games

* **With RetroArch for PSP installed** (in `PSP/GAME/`, with its `cores/`
  folder), the game boots straight in: Cover Flow PSP hands the ROM to the core
  the same way RetroArch itself does. It picks the fastest core it finds: gpSP,
  then VBA, then mGBA for GBA; Gambatte for GB/GBC; QuickNES, then FCEUmm for NES.
* **Without RetroArch**, GBA games open in **gpSP** and NES games in
  **NesterJ**. They are given the ROM too, but these older emulators may ignore
  it and show their own file list; pick the game there.
* **GB / GBC games need RetroArch** (Gambatte core): gpSP only runs GBA.
  Until it's installed, launching one shows a message saying so.

Settings → *Game Boy / NES Opens In* switches between RetroArch first and your
own emulators first.

## Adding games later

New games show up by themselves, with a cover made on the PSP from their XMB
pictures (PSP ones as UMDs). For real box art, run Setup again: it only updates
what changed and keeps the settings.

Setup reads each game's real ID (the disc serial inside PSP ISOs, PSN and PS1
EBOOTs, the CRC of ROMs) and fetches covers from RetroFlow's cover set first and
libretro-thumbnails second, then by name as a last resort. `Setup report.txt`
in the app folder lists how each one was matched.

The cover builder also has a command line, for game folders on a PC:
`python tools/build_covers.py --sources "my folders.txt" --out <app>\data`
(one `platform  folder` a line: `psp`, `ps1`, `gba`, `nes` or `hb`), or
`--psp-root E:\` for a memory card.

## Public release (v1.0)

Free download, with an optional tip jar (Ko-fi). Everyone's library is different
and the PSP can't download covers, so the release has a PC app:

* **Cover Flow PSP Setup** (`tools/setup_gui.py`, packaged as `Cover Flow PSP
  Setup.exe`): sees the memory card whether the PSP is plugged in with USB or the
  card is in a card reader, installs or updates the app (keeping settings.ini,
  looks.txt, found.txt, your music and backgrounds), scans the card the same way
  the PSP app does, downloads real box art for all four tabs when online, and
  makes the rest from each game's XMB pictures (`x` in games.idx: shown as UMDs).
  It finishes with plain-English notes (no PSP found, no games, no internet, no
  emulator, card full...) and writes `Setup report.txt` into the app folder.
* **No Setup at all** (Mac, Linux, or a hand copy of the PSP folder): the app makes
  every cover on its first start, then shows a one-time note on how to get box art.
* `tools/setup_db.json.gz` is a 1.4 MB snapshot of the game databases and boxart
  lists (`python tools/build_covers.py --snapshot tools/setup_db.json.gz`).
* `python tools/make_release.py` builds `release/Cover Flow PSP v1.0/` and the zip:
  the exe (PyInstaller), a clean `PSP` folder (no personal covers or index), the
  Read Me, credits and licences, and the Setup as Python scripts for Mac and Linux.
  The texts live in `release_files/`.
* The About page's support line comes from `data/support.txt`.

## Files

```
src/, Makefile, build.sh         the PSP app; build with the pspdev SDK: ./build.sh -> EBOOT.PBP
data/                            what every install gets (the release copies it):
  ui/                            font, backgrounds, logos, button and case art
  sounds/*.snd, music/*.mp3      the six sound effect styles, the five music stations
  covers/default/                plain cases for games with no cover yet
  support.txt                    the tip-jar line on the About page
assets/, art/                    XMB icon and pictures; the console logos
tools/                           the PC side (Python 3 + Pillow + numpy; scipy for music):
  build_covers.py                the cover builder (also the engine of the Setup app)
  setup_gui.py, setup_db.json.gz Cover Flow PSP Setup, and its game database snapshot
  make_release.py                builds release/ and the zip
  make_setup_art.py, setup_art/  the Setup's banner and icon
  gen_assets.py                  font, backgrounds, logos, XMB icon, default covers
  gen_music.py, gen_sfx.py       the music stations and XMB loop, the sound effects
  cache/                         the full databases and boxart lists (for the snapshot)
release_files/                   Read Me, credits and the Mac/Linux note for the download
release/                         the built download (Cover Flow PSP v1.0/ and its zip)
```

On the PSP the app keeps `settings.ini`, `data/games.idx` (titles, years and
cover names), `data/covers/<console>/*.cvr` (16-bit PSP textures),
`data/covers/auto/` (covers made on the PSP), `data/looks.txt` (UMD / case
choices) and `data/found.txt`.

`log.txt` next to the EBOOT records what was found and what each launch did,
which is useful if something doesn't start.

## Credits

Inspired by RetroFlow (jimbob4000) and Cover Flow Pro. Covers from the RetroFlow
cover collection and libretro-thumbnails; game data from libretro-database.
Launch calls follow ARK-4's own menu. Font: Inter by Rasmus Andersson (SIL Open Font
License 1.1). Built with the pspdev SDK.
