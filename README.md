<div align="center">

# Breakdown Xbox PC Recomp

<img src="docs/screenshots/title-16x9.jpg" alt="Breakdown title screen in 16:9" width="100%">

A native Windows and Linux PC port of **Breakdown**, Namco's 2004 first-person action game for the original Xbox.

Widescreen, higher resolutions, **up to 144 FPS** and full keyboard and mouse controls.

### [Download&nbsp;for&nbsp;Windows](https://github.com/CaiusCodes/Breakdown-Xbox-PC-Recomp/releases/latest/download/Breakdown-Windows-x64.zip) &nbsp;·&nbsp; [Download&nbsp;for&nbsp;Linux](https://github.com/CaiusCodes/Breakdown-Xbox-PC-Recomp/releases/latest/download/Breakdown-Linux-x64.tar.gz)

<em>Requires your own copy of Breakdown for the original Xbox.<br>No original game files or assets are included.</em>

Free and open-source.

[![Support me on Ko-fi](https://ko-fi.com/img/githubbutton_sm.svg)](https://ko-fi.com/caiuscodes)

</div>

## What's New in v0.8.4

- **A new F1 menu:** seven pages with headings (Display, Graphics, Camera, Gameplay, Controls, Speedrun, Textures), so every setting is easier to find, with or without a controller.
- **Checkpoint select:** New Game can resume at any checkpoint you have reached, with the story, weapons and items you had there.
- **Iron sights (Modern Combat):** hold aim with a gun to raise it to Derrick's eye and zoom in.
- **Smoother play:** the park boss fight runs lighter, less stutter on a busy PC, and no freeze when the level select starts a later area.
- **Fixes:** weapon repair never loses the rocket launcher, Unlimited ammo and Infinite energy stay on after an update, shots land on the crosshair with camera shake off, close-ups after firing keep the game's view, and Breakdown folders with non-English names start on Windows.

See the [full release notes](https://github.com/CaiusCodes/Breakdown-Xbox-PC-Recomp/releases/tag/v0.8.4).

## Features

### Graphics & Performance

- **Widescreen and ultrawide support:** 16:9, 21:9 and 32:9, or fit your screen without stretching, up to 32:9
- **Render scaling:** 1.5x, 2x or 3x the original resolution, or Auto to match your display
- **High frame rates:** 30, 60, 120, 144, 165 or 240 FPS, or your display's refresh rate, at the game's normal speed
- **Anti-aliasing:** FXAA, SMAA or MSAA (2x, 4x or 8x)
- **Image quality:** FSR 1 upscaling, sharpening, anisotropic filtering with smooth distant textures, and enhanced texture detail
- **Display options:** fullscreen, borderless or windowed (Alt+Enter or F11), field of view (close-ups can keep the game's own view), V-Sync and FPS counter
- **Visual options:** glow, motion blur, the game's ghost image, gun smoke and black bars can be turned off and adjustable HUD
- **Texture packs:** load replacement textures, import a pack from a .zip, or dump the game's textures to make your own
- **AI texture upscaling (experimental):** 2x or 4x, done on your own PC from your own game files

### Controls & Quality of Life

- **Remappable controls:** keys, mouse buttons and controller buttons, with conflicts sorted out for you
- **Precise mouse aiming:** adjustable sensitivity and invert Y
- **Camera comfort:** less head bob, less camera shake, a gentler lock-on turn and a centre dot, for players who get motion sick
- **Modern Combat (optional):** guns fire where the crosshair is without locking on, lock-on picks the enemy in the middle of the screen, a flick of the mouse or right stick switches targets, hold or toggle lock-on, adjustable aim assist, and iron sights
- **Mouse menu navigation:** in the title menus, pause menu, inventory, options, gallery and music player
- **Dynamic input prompts:** on-screen prompts show your own bindings and switch between keyboard and controller as you play, with Xbox, PlayStation, Nintendo or Steam Deck buttons
- **Controller support:** any XInput or SDL controller, with the original console layout
- **Built-in update checker**
- **Portable installation:** saves and settings stay in the game folder

### Extras

- **Unlock all extras:** every gallery picture, sound room track and the bonus movie, without changing your saves
- **Skip intro:** start straight at the title screen
- **Six languages:** subtitles and menus in English (US), English (UK), Deutsch, Français, Español and Italiano
- **Cheats:** infinite health, infinite energy, unlimited ammo, all items and weapons, and no clipping
- **Level selection:** start a new game in any of the 22 areas
- **Checkpoint select:** start a new game at any checkpoint you have reached, with the story, weapons and items you had there
- **Photo mode:** pause, fly the camera around Derrick, pose him and save pictures (P, or View + X)
- **Speedrun timer:** splits for every area, time without loads, personal bests and run history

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

1. Download the [Windows](https://github.com/CaiusCodes/Breakdown-Xbox-PC-Recomp/releases/latest/download/Breakdown-Windows-x64.zip) or [Linux](https://github.com/CaiusCodes/Breakdown-Xbox-PC-Recomp/releases/latest/download/Breakdown-Linux-x64.tar.gz) release and extract the **Breakdown** folder anywhere you can write to (not Program Files).
2. Run `Breakdown.exe` on Windows or `Breakdown` on Linux.
3. Select your copy of the game: a disc image (`.iso`) or a folder of game files. A copy placed next to the Breakdown folder is found automatically.
4. Choose your options and click **Play** (on Linux, click **Import**; all options are in the in-game settings).

The first launch prepares the game for your PC. It takes a few minutes at most and only happens once. Your original copy is never changed and isn't needed afterwards.

**To reopen setup:** on Windows, hold **Shift** while launching `Breakdown.exe`. On Linux, setup only imports the game; to import a different copy, delete `resources/game` and launch again.

Playing on a Steam Deck? See [Steam Deck setup](docs/steam-deck.md).

### System Requirements

- **Windows:** Windows 10 or 11 (64-bit) with a DirectX 12 compatible graphics card
- **Linux:** 64-bit (x86-64) with Vulkan 1.3 drivers and glibc 2.39 or newer
- Your own copy of **Breakdown (USA)** for the original Xbox. Region-free and HDD-ready copies work; the Japanese release isn't supported yet

## Controls

Press **F1** at any time to open the PC settings, or on a controller hold **View** (Back) and press **Menu** (Start). Keys, mouse buttons and controller buttons can be customised under **F1 → Controls**. Controllers use the original console controls by default.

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
| P | Photo mode |
| Tab | Back |
| F1 | Settings |
| F2 | FPS counter |
| F8 | Mark a bug |

</details>

## Updates

Use **F1 → Check for updates**. Updates install in a click on Windows and Linux, and keep your game, saves and settings.

## Known Limitations

- The Linux version has mostly been tested on the Steam Deck.
- The first launch after each update prepares the game again.
- Areas started from level select can look emptier than when you reach them by playing.
- A few sound effects sound slightly different from the Xbox.
- Windows SmartScreen may warn about the unsigned executable.

## Reporting Issues

Press **F8** the moment a bug happens. It saves a screenshot and a note of where you were and what you were doing. Then close the game and:

- **Windows:** run **Make a problem report.bat** in the Breakdown folder. It saves a ZIP of your logs and bug marks on your Desktop.
- **Linux:** zip the `resources/logs` folder.

[Open a GitHub Issue](https://github.com/CaiusCodes/Breakdown-Xbox-PC-Recomp/issues), describe what happened and attach the ZIP. Nothing is ever sent automatically.

Setup won't accept your copy, or something else isn't working? See [Troubleshooting](docs/troubleshooting.md).

## Building from Source

**Windows:** you'll need Visual Studio 2022 and your own copy of the game. Put the game files in `assets\`, run `build.bat`, then `release.bat`.

**Linux:** the native version builds with CMake and clang through `sdk/cmake/XbeRecompLinux.cmake`, which lists what it needs.

More detail is in the [docs](docs/) folder.

## Development & Credits

- [XboxXBE-Recomp](https://github.com/TGP482/XboxXBE-Recomp) by TGP482 – Original Xbox static recompilation framework.
- [XbSymbolDatabase](https://github.com/Cxbx-Reloaded/XbSymbolDatabase) by the Cxbx-Reloaded team – Xbox library symbol data.
- [LLVM](https://llvm.org) – Builds the game on your PC.
- [vkd3d-proton](https://github.com/HansKristian-Work/vkd3d-proton) and [vkd3d](https://gitlab.winehq.org/wine/vkd3d) – DirectX 12 on Vulkan for the Linux version.
- [Input Prompts](https://kenney.nl/assets/input-prompts) by Kenney (CC0) – Key, mouse and controller button icons.
- [ncnn](https://github.com/Tencent/ncnn) by Tencent and [PBRify SPAN](https://github.com/Kim2091/PBRify_Remix) by Kim2091 (CC0) – AI texture upscaling.
- [miniz](https://github.com/richgel999/miniz) – Reads texture pack zips.
- [SDL3](https://www.libsdl.org), [Dear ImGui](https://github.com/ocornut/imgui), [toml++](https://github.com/marzer/tomlplusplus), [Zydis](https://github.com/zyantific/zydis) and [SMAA](https://github.com/iryoku/smaa).

Third-party components keep their own licences; see the `licenses` folder in the release.

---

*Breakdown is a trademark of Bandai Namco Entertainment. Xbox is a trademark of Microsoft. This is an independent fan project and is not affiliated with or endorsed by Bandai Namco or Microsoft.*
