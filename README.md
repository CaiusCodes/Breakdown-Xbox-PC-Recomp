# Breakdown Xbox PC Recomp

<p align="center"><img src="docs/images/cover.png" alt="Breakdown cover art" width="360"></p>

A native Windows and Linux PC port of **Breakdown**, Namco's 2004 first-person action game for the original Xbox.

It plays just as it did on the Xbox, now with **16:9 widescreen**, higher render resolutions, anti-aliasing, **up to 144 FPS** and full keyboard and mouse controls. No emulator required.

**Free and open-source.**

Like the recomp and want to support future projects? You can
tip me on [Ko-fi](https://ko-fi.com/caiuscodes).

[![Support me on Ko-fi](https://ko-fi.com/img/githubbutton_sm.svg)](https://ko-fi.com/caiuscodes)

![Breakdown title screen in 16:9](docs/screenshots/title-16x9.jpg)

> **You must provide your own copy of Breakdown for the original Xbox.** No original game files, code or assets are distributed with this project. The setup imports everything it needs from your own copy the first time you play.

## Download & Installation

**[Download for Windows](https://github.com/CaiusCodes/Breakdown-Xbox-PC-Recomp/releases/latest/download/Breakdown-Windows-x64.zip)** · **[Download for Linux and Steam Deck](https://github.com/CaiusCodes/Breakdown-Xbox-PC-Recomp/releases/latest/download/Breakdown-Linux-x64.tar.gz)**

### Windows

1. Download `Breakdown-Windows-x64.zip` and extract the **Breakdown** folder anywhere you can write to (not Program Files).
2. Run `Breakdown.exe`.
3. Select your copy of the game, or drag it onto the setup window. A disc image (`.iso`) or a folder of game files both work, and a copy placed next to the Breakdown folder is found automatically.
4. Choose your preferred options, including fullscreen, desktop shortcut, optional 100% completion, skip intro, language and where to keep your saves.
5. Click **Play**. The first start takes about a minute while the game is prepared for your PC. This only happens once.

After setup, simply run `Breakdown.exe` to play. Your original copy is never changed and is no longer needed.

**To reopen setup:** Hold **Shift** while launching `Breakdown.exe`.

Everything lives inside the Breakdown folder, so you can move it anywhere. If you'd rather keep your saves somewhere else, such as another drive or a synced folder, pick a folder under **Game saves** in setup.

### Linux and Steam Deck

A native Linux version, with no Wine or Proton needed.

1. Download `Breakdown-Linux-x64.tar.gz` and extract the **Breakdown** folder anywhere you can write to, for example `~/Games/Breakdown`.
2. Run `./Breakdown`, from your file manager or a terminal.
3. Select your copy of the game in the setup window: a disc image (`.iso`) or a folder of game files.
4. The first start builds the game for your PC. This takes a few minutes on a Steam Deck and only happens once.

**Steam Deck:** do the first start in Desktop Mode. Then add it to Steam (**Games > Add a Non-Steam Game > Browse**, and pick `Breakdown` in the folder) to play from Game Mode with the Deck's controls.

### System Requirements

- Windows 10 or 11 (64-bit) with a DirectX 12 compatible graphics card, or
- 64-bit Linux with Vulkan 1.3 drivers and glibc 2.39 or newer (SteamOS 3.7 and later, CachyOS, Arch, Fedora 40, Ubuntu 24.04 and later)
- Your own copy of **Breakdown (USA)** for the original Xbox

Region-free and HDD-ready copies work too. If setup doesn't accept your copy, run `Check my Breakdown copy.bat` to find out why.

![Locked on in the office](docs/screenshots/office-soldiers.jpg)

## Features

### Graphics & Performance

- **Widescreen:** 16:9, showing more of the world with nothing stretched. Ultrawide (21:9 and wider) also works but is less tested
- **Higher resolutions:** up to 3x the original, or Auto to match your screen
- **Smoother, sharper image** with anti-aliasing, sharpening and texture filtering
- **30 FPS** as on the Xbox, or **60, 120 or 144 FPS** with the game running at its normal speed
- Fullscreen, borderless or windowed, with V-Sync and an optional FPS counter
- Starts out looking exactly like the Xbox version. Everything else is one press of **F1** away

![Solus](docs/screenshots/solus-6.jpg)

### Controls & Quality of Life

- Full **keyboard and mouse** support with rebindable keys and mouse buttons
- **Precise mouse aiming** with adjustable sensitivity and invert Y
- **Mouse in the menus**, including the pause menu, inventory and options, with keyboard prompts
- Any **XInput or SDL controller**, with the original console controls
- A PC settings menu: press **F1** at any time (on a controller or Steam Deck, hold **View**/**Back** and press **Menu**/**Start**)
- Built-in update checker
- Portable, with saves and settings kept in the game folder

![The desert outside](docs/screenshots/desert.jpg)

### Extras & Cheats

- **Unlock all extras:** every gallery picture, sound room track and the bonus movie, without touching your saves
- **Skip intro** straight to the title screen
- **Language:** English (US), English (UK), Deutsch, Français, Español or Italiano subtitles and menus
- **Cheats:** infinite health, no clipping, all items and weapons, unlimited ammo
- **Level select:** start a new game in any of the 22 areas

![A T'lan brute](docs/screenshots/tlan-brute.jpg)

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

Keys and mouse buttons can be customised under **F1 → Controls**.

Controllers use the original console controls.

## Updates

Check for new versions through **F1 → Check for Updates**.

Updates install in a click and keep your game, saves and settings.

Alternatively, download the latest release ZIP and extract it over your existing Breakdown folder.

## Known Limitations

- Windows only.
- Only **Breakdown (USA)** is supported. The Japanese release is not accepted yet.
- The first start, and the first start after each update, takes about a minute.
- Areas started from level select can look emptier than when you reach them by playing.
- A few sound effects sound slightly different from the Xbox.
- Windows SmartScreen may warn about the unsigned executable.

## Reporting Issues

Found a bug? Press **F8** the moment it happens. This saves a snapshot of where you were and what you were doing.

1. Close the game.
2. Run **Make a problem report.bat** in the Breakdown folder. It saves a ZIP with your logs and bug marks.
3. [Open a GitHub Issue](https://github.com/CaiusCodes/Breakdown-Xbox-PC-Recomp/issues), describe what happened and attach the ZIP.

Nothing is ever sent automatically.

## Building from Source

Developers who want to build the port themselves will need Visual Studio 2022 and their own copy of the game. Put the game files in `assets\`, run `build.bat`, then `release.bat`. More detail is in the [docs](docs/) folder.

## Development & Credits

This project builds upon the work of:

- [XboxXBE-Recomp](https://github.com/TGP482/XboxXBE-Recomp) by TGP482 – Original Xbox static recompilation framework.
- [XbSymbolDatabase](https://github.com/Cxbx-Reloaded/XbSymbolDatabase) by the Cxbx-Reloaded team – Xbox library symbol data.
- [LLVM](https://llvm.org) – Builds the game on your PC.
- [SDL3](https://www.libsdl.org), [Dear ImGui](https://github.com/ocornut/imgui), [toml++](https://github.com/marzer/tomlplusplus), [Zydis](https://github.com/zyantific/zydis) and [SMAA](https://github.com/iryoku/smaa).

Third-party components keep their own licences; see the `licenses` folder in the release.

---

*Breakdown is a trademark of Bandai Namco Entertainment. Xbox is a trademark of Microsoft. This is an independent fan project and is not affiliated with or endorsed by Bandai Namco or Microsoft.*
