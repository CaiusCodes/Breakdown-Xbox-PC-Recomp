# Breakdown Xbox PC Recomp

![Breakdown title screen in 16:9](docs/screenshots/title-16x9.jpg)

A native PC port of **Breakdown**, Namco's 2004 first-person action game for the original Xbox, built using static recompilation.

Play on **Windows, Linux and Steam Deck** in **16:9 widescreen**, at higher resolutions and **up to 144 FPS**, with full keyboard and mouse controls. No emulator required.

**Free and open-source.**

Like the recomp and want to support future projects? You can
tip me on [Ko-fi](https://ko-fi.com/caiuscodes).

[![Support me on Ko-fi](https://ko-fi.com/img/githubbutton_sm.svg)](https://ko-fi.com/caiuscodes)

> **You must provide your own copy of Breakdown for the original Xbox.** No original game files, code or assets are distributed with this project. Setup imports everything it needs from your own copy the first time you play.

## Download & Installation

**[Download for Windows](https://github.com/CaiusCodes/Breakdown-Xbox-PC-Recomp/releases/latest/download/Breakdown-Windows-x64.zip)** · **[Download for Linux and Steam Deck](https://github.com/CaiusCodes/Breakdown-Xbox-PC-Recomp/releases/latest/download/Breakdown-Linux-x64.tar.gz)**

1. Extract the **Breakdown** folder anywhere you can write to (not Program Files).
2. Run `Breakdown.exe` on Windows or `Breakdown` on Linux.
3. Select your copy of the game: a disc image (`.iso`) or a folder of game files. A copy placed next to the Breakdown folder is found automatically.
4. On Windows, choose your options (fullscreen, desktop shortcut, 100% completion, skip intro, language, save folder) and click **Play**. On Linux, click **Import**; every option is in the in-game settings.

The first launch prepares the game for your PC. It takes about a minute (a few minutes on a Steam Deck) and only happens once. After that, Breakdown starts straight into the game, and your original copy is never changed or needed again.

**Steam Deck:** do the first launch in Desktop Mode. Then add it to Steam (**Games > Add a Non-Steam Game > Browse**, and pick `Breakdown` in the folder) to play from Game Mode with the Deck's controls.

**To reopen setup:** on Windows, hold **Shift** while launching `Breakdown.exe`. On Linux, setup only imports the game; to import a different copy, delete the `resources/game` folder and launch again.

Everything lives inside the Breakdown folder, so you can move it anywhere.

![Locked on in the office](docs/screenshots/office-soldiers.jpg)

### System Requirements

- **Windows:** Windows 10 or 11 (64-bit) with a DirectX 12 compatible graphics card
- **Linux:** 64-bit, Vulkan 1.3 drivers and glibc 2.39 or newer (SteamOS 3.7 and later, CachyOS, Arch, Fedora 40, Ubuntu 24.04 and later). No Wine or Proton needed
- Your own copy of **Breakdown (USA)** for the original Xbox. Region-free and HDD-ready copies work too

## Features

### Graphics & Performance

- **Widescreen** in your screen's shape, showing more of the world with nothing stretched. Ultrawide up to 32:9 works but is less tested
- **Higher render resolutions:** 1.5x, 2x or 3x the original, or Auto to match your screen
- **30 FPS** as on the Xbox, or **60, 120 or 144 FPS** with the game running at its normal speed
- Anti-aliasing (FXAA or SMAA), sharpening, texture filtering and sharper distant textures
- Optional glow, motion blur and black bars, and the HUD at the screen edges or in the 4:3 middle
- Fullscreen, borderless or windowed, with V-Sync, an FPS limit and an FPS counter (**F2**)
- Starts out looking exactly like the Xbox version. Everything else is in the settings menu

![The desert outside](docs/screenshots/desert.jpg)

### Controls & Quality of Life

- Full **keyboard and mouse** support with rebindable keys and mouse buttons
- **Precise mouse aiming** with adjustable sensitivity and invert Y
- **Mouse in the menus**, and on-screen prompts that show your own keys
- Any **XInput or SDL controller**, with the original console controls
- Built-in update checker
- Portable, with saves and settings kept in the game folder, or saves in a folder of your choice on Windows

![Solus](docs/screenshots/solus-6.jpg)

### Extras & Cheats

- **Unlock all extras:** every gallery picture, sound room track and the bonus movie, without touching your saves
- **Skip intro** straight to the title screen
- **Languages:** English (US), English (UK), Deutsch, Français, Español or Italiano subtitles and menus
- **Cheats:** infinite health, infinite energy, unlimited ammo, all items and weapons, and no clipping
- **Level select:** start a new game in any of the 22 areas

![A T'lan brute](docs/screenshots/tlan-brute.jpg)

## Controls

Press **F1** at any time to open the PC settings. On a controller or Steam Deck, hold **View** (Back) and press **Menu** (Start). Keys and mouse buttons can be customised under **F1 → Controls**, and controllers use the original console controls.

<details>
<summary>Default keyboard and mouse controls</summary>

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

You can also update by hand on either platform by extracting the latest release over your existing Breakdown folder.

## Known Limitations

- Only **Breakdown (USA)** is supported. The Japanese release is not accepted yet.
- The Linux version has mostly been tested on the Steam Deck.
- The first launch after each update prepares the game again, which takes about a minute.
- Areas started from level select can look emptier than when you reach them by playing.
- A few sound effects sound slightly different from the Xbox.
- Windows SmartScreen may warn about the unsigned executable.

## Reporting Issues

Found a bug? Press **F8** the moment it happens. This saves a screenshot and a note of where you were and what you were doing.

- **Windows:** close the game and run **Make a problem report.bat** in the Breakdown folder. It saves a ZIP of your logs and bug marks on your Desktop.
- **Linux:** close the game and zip the `resources/logs` folder.

Then [open a GitHub Issue](https://github.com/CaiusCodes/Breakdown-Xbox-PC-Recomp/issues), describe what happened and attach the ZIP. Nothing is ever sent automatically.

Setup won't accept your copy, or something else isn't working? See [Troubleshooting](docs/troubleshooting.md).

## Building from Source

Developers who want to build the port themselves will need Visual Studio 2022 and their own copy of the game. Put the game files in `assets\`, run `build.bat`, then `release.bat`. More detail is in the [docs](docs/) folder.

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
