# Progress log

Milestone words are used strictly: parses, recompiles, links, boots, renders, playable.

## Current state (2026-11-01)

| Stage | Linux headless harness | Windows x64 D3D12 (user's PC) |
|---|---|---|
| Parses | yes | yes |
| Recompiles | yes (13,050 functions) | yes |
| Links | yes | yes (`Breakdown.exe` + `Breakdown.dll`, 60 s clean build) |
| Boots | yes | yes |
| Renders: Namco logo, Dolby, opening movie (XMV) | yes | yes |
| Renders: title screen, main menu | yes | yes (run at e0a7597) |
| Renders: difficulty screen | yes | highlighted label missing |
| Renders: in-engine opening credits | yes | yes, some credit text fragmented |
| Renders: first 3D scene and level (opening, hon_under) | yes, with artifacts (see known-issues) | **no: black screen, memory grows ~18 MB/s** |
| Audio | not audible headless | yes (confirmed by ear) |
| Input | pad scripts | SDL3 controllers, plus a test keyboard mapping |
| Gameplay: player moves and turns under pad control | **yes** (controlled A/B run, 2026-11-01) | blocked by the black 3D screen |
| Playable | no (harness only, reference renderer is slow) | no |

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


## 2026-11-01 overnight session (from 17:02 UTC)

11. **Raw NV2A vertex arrays.** The level data contains precompiled push buffers that set vertex array offsets and formats (0x1720/0x1760) directly and draw with ARRAY_ELEMENT16/32 or DRAW_ARRAYS. These are now decoded from guest memory (all array types, including the 11:11:10 packed normals). Fixed a crash in `SetVertexShaderConstantNotInlineFast` (its count is in dwords). Result on Linux: the opening 3D room and the main character render, then the first level.
12. **Gameplay timing measured.** In the harness, play runs at exactly 30.0 frames per second (the game presents every second vertical blank); menus and movies run at 60. The game has no clock of its own for simulation (no KeQueryPerformanceCounter import; the RDTSC and KeTickCount reads are in XDK library code), so its speed is tied to the emulated vertical blank.
13. **Player control verified** (Linux). Two runs with the same script to frame 6000; one then holds the left stick forward, turns right and strafes. The idle run keeps the same view; the other walks to the wall and turns to the other side of the room (bed, monitors). Captures: frames 6000-6900 of runs r23a/r23b.
14. **Windows run of e0a7597.** Builds in 60 s with no errors. Movies, title, main menu and the credits render; the 3D scene after the credits is black except one green half-disc, and the process grows by ~18 MB/s up to 6 GB. Under investigation with a per-draw D3D12 frame capture.
15. **PC runtime work** (shared SDK layer, committed 7721bf6, not yet run on Windows): frame timing statistics, FPS counter and diagnostics overlay, F1 settings menu, frame timing log, and the vertical blank locked to the display refresh.

