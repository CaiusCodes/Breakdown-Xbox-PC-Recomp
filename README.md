# Breakdown Xbox PC Recomp

A native Windows PC port of **Breakdown**, Namco's 2004 first-person action game for the original Xbox, built by static recompilation with [XboxXBE-Recomp](https://github.com/TGP482/XboxXBE-Recomp).

The game's own code runs natively on your PC, so it plays as it did on the Xbox: the same fights, the same story, the same timing. On top of that you get widescreen up to 32:9, higher render resolutions, anti-aliasing, 60 to 144 fps, and full keyboard and mouse controls. No emulator required.

**Free and open-source.**

Like the recomp and want to support future projects? You can tip me on [Ko-fi](https://ko-fi.com/caiuscodes).

[![Support me on Ko-fi](https://ko-fi.com/img/githubbutton_sm.svg)](https://ko-fi.com/caiuscodes)

![Breakdown title screen in 16:9](docs/screenshots/title-16x9.jpg)

> **You must provide your own copy of Breakdown for the original Xbox.** No game files, game code or game assets are distributed with this project. On first start the setup reads your own disc image or game folder and builds the game for your PC from it.

## Download & Installation

**[Download the latest release](https://github.com/CaiusCodes/breakdown-xbox-pc-recomp/releases/latest)**

1. Download `Breakdown.zip` and extract the **Breakdown** folder anywhere you can write to (not Program Files). No installation and no admin rights needed.
2. Run `Breakdown.exe`. The setup window opens.
3. Choose your game, or drop it on the window: a disc image of your original disc (`.iso`, full dump or xiso) or the folder of extracted game files (with `default.xbe`). A copy placed beside the Breakdown folder is found by itself.
4. Tick the extras you want: fullscreen, a desktop shortcut, 100% completion, skip the intro, the game's language, and where to keep your saves.
5. Click **Play**. The first start copies your game into the Breakdown folder and builds the game code for your PC, which takes about a minute and happens once.

After setup, just run `Breakdown.exe` to play. Your original disc image or folder is only read, never changed, and is no longer needed.

**To reopen setup:** hold **Shift** while starting `Breakdown.exe`.

The installation is portable: the imported game, saves, settings and logs all live inside the Breakdown folder. Saves can be kept in another folder instead (another drive or a synced folder) from the setup's **Game saves** row.

### System Requirements

- Windows 10 or 11 (64-bit)
- A DirectX 12 graphics card
- Your own copy of **Breakdown (USA)** for the original Xbox. Copies with a patched header (region-free, HDD-ready) are accepted as long as the game code matches. `Check my Breakdown copy.bat`, in the release, tells you what your copy is if the setup turns it down.

## Features

### Graphics & Performance

- **Native PC rendering** through DirectX 12
- **Widescreen** that shows more of the scene: 16:9, 16:10, 21:9 and 32:9, nothing stretched, with the HUD at the screen's edges or in the middle
- **Render resolution** 1x (the Xbox's own 640 x 480), 1.5x, 2x, 3x or **Auto**, which draws as many pixels as your screen shows
- **Anti-aliasing:** FXAA or SMAA
- **Sharpening** and **texture filtering** for sharper floors and walls
- **30 fps** as on the Xbox, or **60, 120 or 144 fps** at the same game speed, with cutscenes kept in time
- Fullscreen, borderless and windowed, V-Sync, FPS limit and an optional FPS counter
- Starts as the Xbox showed it: 4:3, original resolution, no filtering. Everything else is one press of F1 away

![Breakdown gameplay in 16:9](docs/screenshots/gameplay-1.jpg)

![A fight with a T'lan](docs/screenshots/fight-1.jpg)

### Controls

- Full **keyboard and mouse** support, with every key and mouse button rebindable
- **Direct mouse look:** the view turns exactly as far and as fast as the mouse moves, with adjustable sensitivity and invert Y
- **Mouse in the menus**, including the pause menu, inventory and options pages, with keyboard button icons in the prompts
- Any **XInput or SDL controller**, with the original console controls

### Settings Menu

Press **F1** at any time for the settings, in a panel down the side of the screen: Display, Graphics, Game and Controls. On a controller, hold **Back** and press **Start**.

![F1 settings menu](docs/screenshots/settings-menu.jpg)

### Extras & Cheats

- **Unlock all extras:** every gallery picture, sound room track and the bonus movie, without touching your saves
- **Skip intro** straight to the title screen
- **Language:** English (US), English (UK), Deutsch, Français, Español or Italiano subtitles and menus
- **Cheats:** infinite health, no clipping, all items and weapons, unlimited ammo
- **Level select:** start a new game in any of the 22 areas, in story order

![F1 Game page: extras and cheats](docs/screenshots/settings-game.jpg)

### Quality of Life

- Built-in **update checker** (F1 > Check for updates). Updates keep your imported game, saves and settings
- **F8 bug marks** and **Make a problem report.bat**, so a bug report carries a picture of the moment, where you were and what you pressed
- Portable installation with local saves and settings

## Screenshots

| | |
|---|---|
| ![Title screen, original 4:3](docs/screenshots/title-4x3.jpg) | ![Title screen, 16:9](docs/screenshots/title-16x9.jpg) |
| *Title screen, original 4:3* | *Title screen, 16:9* |
| ![Main menu](docs/screenshots/main-menu.jpg) | ![Pause menu](docs/screenshots/pause-menu.jpg) |
| *Main menu* | *Pause menu* |
| ![Gameplay](docs/screenshots/gameplay-2.jpg) | ![Gameplay](docs/screenshots/gameplay-4.jpg) |
| ![Gameplay](docs/screenshots/gameplay-5.jpg) | ![Fight](docs/screenshots/fight-2.jpg) |
| ![Later level](docs/screenshots/fight-1.jpg) | ![Later level](docs/screenshots/gameplay-6.jpg) |

### The opening

| | |
|---|---|
| ![Opening: the operating table](docs/screenshots/opening-1.jpg) | ![Opening: the doctor](docs/screenshots/opening-2.jpg) |
| ![Opening: Alex](docs/screenshots/opening-3.jpg) | ![Opening: Alex in the hospital room](docs/screenshots/opening-4.jpg) |

### Solus

| | |
|---|---|
| ![Solus](docs/screenshots/solus-1.jpg) | ![Solus](docs/screenshots/solus-3.jpg) |
| ![Solus](docs/screenshots/gameplay-3.jpg) | ![Solus](docs/screenshots/solus-2.jpg) |
| ![Solus up close](docs/screenshots/solus-4.jpg) | ![Solus: "Investigation required."](docs/screenshots/solus-5.jpg) |

### T'lan

![A T'lan up close](docs/screenshots/tlan-closeup.jpg)

| | |
|---|---|
| ![Two T'lans](docs/screenshots/tlan-pair.jpg) | ![A T'lan by a burning door](docs/screenshots/tlan-burning-door.jpg) |

### Artwork

The Extras gallery's artwork, which unlocks as you play (or with F1 > Game > Unlock all extras).

<p align="center"><img src="docs/screenshots/art-poster.jpg" alt="Breakdown poster artwork" width="480"></p>

| | |
|---|---|
| ![Derrick](docs/screenshots/art-derrick.jpg) | ![Alex](docs/screenshots/art-alex.jpg) |
| ![Solus](docs/screenshots/art-solus.jpg) | ![The T'lan](docs/screenshots/art-tlan.jpg) |
| ![Derrick and Alex](docs/screenshots/art-derrick-alex.jpg) | |

## Keyboard & Mouse Controls

| Key | Action |
|---|---|
| W, A, S, D | Move |
| Mouse (or I, J, K, L) | Look |
| Left Click | Attack 1 |
| Right Click | Attack 2 |
| Middle Click / Enter | Lock on |
| Left Shift | Guard |
| Space | Jump |
| C / Left Ctrl | Crouch |
| E | Access / use |
| Q | Change weapon |
| G | Grenade |
| Mouse Wheel / Arrow Keys | D-pad (menus, change weapon) |
| Backspace | Cancel |
| Esc | Pause |
| Tab | Back |
| F1 | Settings |
| F8 | Mark a bug |

Keys and mouse buttons can be changed under **F1 > Controls**.

## Updates

Check for new versions through **F1 > Check for updates**. An update downloads, closes the game and opens the setup, which rebuilds the game code for the new version. Your imported game, saves, settings and logs are left alone.

You can also download the latest release zip and extract it over your existing Breakdown folder.

## Known Limitations

- Windows only.
- Only **Breakdown (USA)** is supported. PAL and Japanese releases are not accepted yet.
- The first start takes about a minute to build the game code, and again after each update.
- Level select starts an area with a new game's story state, so an area can look emptier than when you reach it by playing.
- Some sound effects may lack a slight wobble the Xbox added (DirectSound LFO is not reproduced).
- Windows SmartScreen may warn about the unsigned executable.

## Reporting Issues

Found a bug? Press **F8** the moment it happens: it saves a picture, the area, your position and the last few seconds of buttons. Then close the game and run **Make a problem report.bat** in the Breakdown folder. It saves a zip with your logs and bug marks: open a [new issue](https://github.com/CaiusCodes/breakdown-xbox-pc-recomp/issues), describe what happened and attach the zip. Nothing is sent by itself.


The logs are in `resources\logs\`.

## Building from Source

This repository holds the port's source only. Building it needs your own copy of the game, from which the game code is generated locally (into `generated/`, which is never committed).

Requirements: Visual Studio 2022 with "Desktop development with C++", plus its "C++ Clang tools" and "C++ CMake tools" components (`build.bat` offers to add them), and git.

1. Put your extracted game files (`default.xbe` with the game's folders beside it) in `assets\`.
2. Run `build.bat`. The first build recompiles the game code and takes a while.
3. Run `release.bat` for the portable package in `out\build\release\package\Breakdown`. The `docs` folder covers the technical side: [progress](docs/progress.md), [known issues](docs/known-issues.md), [testing](docs/testing.md) and [distribution](docs/distribution.md).

## Development & Credits

This project builds upon the work of:

- [XboxXBE-Recomp](https://github.com/TGP482/XboxXBE-Recomp) by TGP482 – original Xbox static recompilation framework (MIT), vendored in `sdk/` with Breakdown-driven fixes.
- [XbSymbolDatabase](https://github.com/Cxbx-Reloaded/XbSymbolDatabase) by the Cxbx-Reloaded team – XDK library symbol data (MIT).
- [LLVM](https://llvm.org) clang and lld – build the game code on your PC.
- [SDL3](https://www.libsdl.org), [Dear ImGui](https://github.com/ocornut/imgui), [toml++](https://github.com/marzer/tomlplusplus), [Zydis](https://github.com/zyantific/zydis) and [SMAA](https://github.com/iryoku/smaa).

Third-party components keep their own licences; see the `licenses` folder in the release.

---

*Breakdown is a trademark of Bandai Namco Entertainment. Xbox is a trademark of Microsoft. This is an independent fan project and is not affiliated with or endorsed by Bandai Namco or Microsoft.*
