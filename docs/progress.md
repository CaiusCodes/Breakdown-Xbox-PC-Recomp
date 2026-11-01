# Progress log

Milestone words are used strictly: parses, recompiles, links, boots, renders, playable.

## Current state (2026-11-01)

| Stage | Linux headless harness | Windows x64 D3D12 (user's PC) |
|---|---|---|
| Parses | yes | yes |
| Recompiles | yes (13,050 functions) | yes |
| Links | yes | yes (`Breakdown.exe` + `Breakdown.dll`) |
| Boots | yes | yes |
| Renders: Namco logo, Dolby, opening movie (XMV) | yes | yes |
| Renders: title screen | yes | fix built, not yet run |
| Renders: main menu | yes | fix built, not yet run (before the fix: black except help text) |
| Audio | not audible headless | yes (confirmed by ear) |
| Input | pad scripts | SDL3 controllers, plus a test keyboard mapping |
| Gameplay | not reached | not reached |
| Playable | no | no |

## 2026-11-01

1. Research. I read the source of five candidate projects (framework-comparison.md) and chose the TGP SDK.
2. Extraction and copies. The user extracted their disc. I staged copies into the container, rejoining `bgm.stw` from parts. The originals are untouched.
3. XBE profile. XDK 5659 across all libraries (breakdown-technical-analysis.md).
4. Symbols and recompilation.
   - Built XbSymbolDatabase as a local analysis tool, with the user's approval.
   - Reconciled it against the SDK's 5849 signatures: 124 agree, 0 disagree.
   - Created the `sdk/xdk/5659` set and `config/breakdown.toml`.
   - Recompiles and links on Linux.
5. Boot fixes on Linux, one per failure:
   - HLE for `BeginPushBuffer`, `EndPushBuffer` and `RunPushBuffer`, with call capture and replay.
   - The FVF shader pointer mirror.
   - `SetViewport(NULL)`.
   - `InsertCallback`.
   - `IDirectSoundBuffer_SetLFO`.

   Result: **boots** and runs at about 60 fps with no crash. **Renders** the Namco logo, Dolby logo and opening movie.
6. Repository. The user created the private repo; I pushed to it.
   - Commit 1 is the pristine SDK `f7b13fd`, so `git diff` against it shows every SDK patch.
   - No game code, assets or generated output is committed.
7. **First native Windows run** (Remote Control, `Desktop\Breakdown-Xbox-PC-Recomp`).
   - Toolchain: VS 2022 17.14, clang 22.1.8, CMake 4.4.2, Ninja 1.13.2, Windows SDK 26100.
   - Configure, recompile, compile (380/380) and link all pass.
   - It boots, plays the movies through D3D12 on an RTX 4070 Ti and has working audio. There were no errors in the log.
   - One build fix: the target is now named Breakdown and builds from `main.toml`.
8. Keyboard test mapping, `src/common/keyboard_pad.cpp`: Enter is START, Space is A, the arrow keys are the D-pad.
9. Second Windows run. START reaches the main menu, but it is black apart from the help text.
10. Black title and menu: two fixes, which together give **renders title and main menu** on Linux.
    - (a) Raw `BeginPush` commands issued during a push buffer recording now go into that buffer, so they run at replay in order.
    - (b) NV2A current vertex attributes. `SetVertexDataColor` values now feed program inputs that the vertex format leaves out. The game uses this for its 60% afterimage pass.

Next: run the fixed build on Windows, then go from New Game to the first level.
