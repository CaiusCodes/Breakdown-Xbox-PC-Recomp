<div align="center">

# Breakdown Xbox PC Recomp

<img src="docs/screenshots/title-16x9.jpg" alt="Breakdown title screen in 16:9" width="100%">

A native PC port of **Breakdown**, Namco's 2004 first-person action game for the original Xbox, built using static recompilation.

Widescreen, higher resolutions, **up to 144 FPS** and full keyboard and mouse controls. No emulator required.

[![Windows](https://img.shields.io/badge/Windows-c71a1a?style=flat-square)](#system-requirements) [![Linux](https://img.shields.io/badge/Linux-c71a1a?style=flat-square)](#system-requirements) [![Steam Deck](https://img.shields.io/badge/Steam%20Deck-c71a1a?style=flat-square)](#download--installation)

### [Download&nbsp;for&nbsp;Windows](https://github.com/CaiusCodes/Breakdown-Xbox-PC-Recomp/releases/latest/download/Breakdown-Windows-x64.zip) &nbsp;·&nbsp; [Download&nbsp;for&nbsp;Linux&nbsp;/&nbsp;Steam&nbsp;Deck](https://github.com/CaiusCodes/Breakdown-Xbox-PC-Recomp/releases/latest/download/Breakdown-Linux-x64.tar.gz)

[All releases](https://github.com/CaiusCodes/Breakdown-Xbox-PC-Recomp/releases)

Free and open-source. Like the recomp and want to support future projects? You can tip me on Ko-fi.

[![Support me on Ko-fi](https://ko-fi.com/img/githubbutton_sm.svg)](https://ko-fi.com/caiuscodes)

</div>

> **You must provide your own copy of Breakdown for the original Xbox.** No original game files, code or assets are distributed with this project. Setup imports everything it needs from your own copy the first time you play.

## Features

### Graphics & Performance

- Widescreen in your screen's shape, with nothing stretched (ultrawide up to 32:9, less tested)
- Render resolution up to 3x the original, or Auto to match your screen
- 30 FPS as on the Xbox, or 60, 120 or 144 FPS at the game's normal speed
- FXAA or SMAA anti-aliasing, sharpening, texture filtering and sharper distant textures
- Fullscreen, borderless or windowed, V-Sync, FPS limit and FPS counter
- Optional glow, motion blur and black bars, and a choice of HUD position
- Starts out looking exactly like the Xbox version

### Controls & Quality of Life

- Full keyboard and mouse support, with rebindable keys and mouse buttons
- Precise mouse aiming with adjustable sensitivity and invert Y
- Mouse in the menus, and on-screen prompts that show your own keys
- Any XInput or SDL controller, with the original console controls
- Native Steam Deck support, with no Proton needed
- Built-in update checker
- Portable: saves and settings stay in the game folder

### Extras

- Unlock all extras: every gallery picture, sound room track and the bonus movie, without touching your saves
- Skip intro
- Subtitles and menus in English (US), English (UK), Deutsch, Français, Español or Italiano
- Cheats: infinite health, infinite energy, unlimited ammo, all items and weapons, and no clipping
- Level select for any of the 22 areas

## Screenshots

<table>
  <tr>
    <td width="50%"><img src="docs/screenshots/office-soldiers.jpg" alt="Locked on in the office"></td>
    <td width="50%"><img src="docs/screenshots/desert.jpg" alt="The desert outside"></td>
  </tr>
  <tr>
    <td width="50%"><img src="docs/screenshots/solus-6.jpg" alt="Solus"></td>
    <td width="50%"><img src="docs/screenshots/tlan-brute.jpg" alt="A T'lan brute"></td>
  </tr>
</table>

## Download & Installation

1. Download the [Windows](https://github.com/CaiusCodes/Breakdown-Xbox-PC-Recomp/releases/latest/download/Breakdown-Windows-x64.zip) or [Linux / Steam Deck](https://github.com/CaiusCodes/Breakdown-Xbox-PC-Recomp/releases/latest/download/Breakdown-Linux-x64.tar.gz) release and extract the **Breakdown** folder anywhere you can write to (not Program Files).
2. Run `Breakdown.exe` on Windows or `Breakdown` on Linux.
3. Select your copy of the game: a disc image (`.iso`) or a folder of game files. A copy placed next to the Breakdown folder is found automatically.
4. Choose your options and click **Play** (on Linux, click **Import**; all options are in the in-game settings).

The first launch prepares the game for your PC. It takes about a minute (a few minutes on a Steam Deck) and only happens once. Your original copy is never changed and isn't needed afterwards.

**Steam Deck:** do the first launch in Desktop Mode, then add it to Steam (**Games > Add a Non-Steam Game > Browse**, and pick `Breakdown` in the folder) to play from Game Mode with the Deck's controls.

**To reopen setup:** on Windows, hold **Shift** while launching `Breakdown.exe`. On Linux, setup only imports the game; to import a different copy, delete the `resources/game` folder and launch again.

### System Requirements

- **Windows:** Windows 10 or 11 (64-bit) with a DirectX 12 compatible graphics card
- **Linux:** 64-bit, Vulkan 1.3 drivers and glibc 2.39 or newer (SteamOS 3.7 and later, CachyOS, Arch, Fedora 40, Ubuntu 24.04 and later)
- Your own copy of **Breakdown (USA)** for the original Xbox. Region-free and HDD-ready copies work too

## Controls

Press **F1** at any time to open the PC settings. On a controller or Steam Deck, hold **View** (Back) and press **Menu** (Start). Keys and mouse buttons can be customised under **F1 → Controls**, and controllers use the original console controls.

<details>
<summary><b>Default keyboard and mouse controls</b></summary>

<br>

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
| F2 | FPS counter |
| F8 | Mark a bug |

</details>

## Updates

Use **F1 → Check for updates**. On Windows, the update installs in a click and keeps your game, saves and settings. On Linux, it opens the release page: extract the new download over your Breakdown folder.

## Known Limitations

- Only **Breakdown (USA)** is supported. The Japanese release is not accepted yet.
- The Linux version has mostly been tested on the Steam Deck.
- The first launch after each update prepares the game again, which takes about a minute.
- Areas started from level select can look emptier than when you reach them by playing.
- A few sound effects sound slightly different from the Xbox.
- Windows SmartScreen may warn about the unsigned executable.

## Reporting Issues

Found a bug? Press **F8** the moment it happens. This saves a screenshot and a note of where you were and what you were doing. Then close the game and:

- **Windows:** run **Make a problem report.bat** in the Breakdown folder. It saves a ZIP of your logs and bug marks on your Desktop.
- **Linux:** zip the `resources/logs` folder.

[Open a GitHub Issue](https://github.com/CaiusCodes/Breakdown-Xbox-PC-Recomp/issues), describe what happened and attach the ZIP. Nothing is ever sent automatically.

Setup won't accept your copy, or something else isn't working? See [Troubleshooting](docs/troubleshooting.md).

## Building from Source

**Windows:** you'll need Visual Studio 2022 and your own copy of the game. Put the game files in `assets\`, run `build.bat`, then `release.bat`.

**Linux:** the native version builds with CMake and clang through `sdk/cmake/XbeRecompLinux.cmake`, which lists what it needs.

More detail is in the [docs](docs/) folder.

## Development & Credits

This project builds upon the work of:

- [XboxXBE-Recomp](https://github.com/TGP482/XboxXBE-Recomp) by TGP482 – Original Xbox static recompilation framework.
- [XbSymbolDatabase](https://github.com/Cxbx-Reloaded/XbSymbolDatabase) by the Cxbx-Reloaded team – Xbox library symbol data.
- [LLVM](https://llvm.org) – Builds the game on your PC.
- [vkd3d-proton](https://github.com/HansKristian-Work/vkd3d-proton) and [vkd3d](https://gitlab.winehq.org/wine/vkd3d) – DirectX 12 on Vulkan for the Linux version.
- [SDL3](https://www.libsdl.org), [Dear ImGui](https://github.com/ocornut/imgui), [toml++](https://github.com/marzer/tomlplusplus), [Zydis](https://github.com/zyantific/zydis) and [SMAA](https://github.com/iryoku/smaa).

Third-party components keep their own licences; see the `licenses` folder in the release.

---

*Breakdown is a trademark of Bandai Namco Entertainment. Xbox is a trademark of Microsoft. This is an independent fan project and is not affiliated with or endorsed by Bandai Namco or Microsoft.*
