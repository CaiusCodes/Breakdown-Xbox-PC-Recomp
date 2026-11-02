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
| Renders: first 3D scene and level (opening, hon_under) | yes, with artifacts (see known-issues) | yes, first room scene (4acdfd7); memory flat (0644f4a) |
| Audio | not audible headless | yes (confirmed by ear) |
| Input | pad scripts | SDL3 controllers, plus a test keyboard mapping |
| Gameplay: player moves and turns under pad control | **yes** (controlled A/B run, 2026-11-01) | not yet tested by hand |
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
16. **Windows run of 4acdfd7 and 0644f4a** (RTX 4070 Ti, Ryzen 7 7700X, Windows 11, windowed 1280x960 on a 100 Hz display). The 3D opening room renders. In play: 30.00 fps, 1% low about 28.5 fps, jitter 0.8-1.0 ms, 0 stalls except at scene changes (max 393 ms at the cut from the credits to the first 3D scene). Host time 1.4-1.6 ms per frame (draw 1.1, present 0.33), about 930 draws, 21k vertices and 1.7 MB of uploads per frame, about 1.1 CPU cores. Memory flat at the menus (376 MB working set over 60 s) and rising only a few MB a minute while new scenes load (398 MB after 3.5 minutes of play); 0 new render targets per frame. Window up 1.6 s after launch.
17. **Portable package** (release.bat): 175.6 MB, of which 169 MB is the bundled compiler. The setup screen opens in 0.2 s, rejects a folder without default.xbe with a clear message, and validated the user's folder (title ID, SHA-1, 647 files) but rejected it: the profile listed `romdata/area/vsn` as a folder, and it is a 92-byte file. Fixed in cc989b1; the import run is being repeated.
18. **Menu pacing.** The title menu ran at 56 fps on Windows (17.86 ms) and 58 fps in the harness. The title calls `D3DDevice_BlockUntilVerticalBlank` once a frame, and its HLE was a fixed 16 ms sleep on top of the frame's own work. It now waits for the next emulated blank (37ec08e): harness title menu 60.01 fps, jitter 0.33 ms; play unchanged at 30.00.
19. **Intermittent crash found and fixed.** About 1 boot in 8 crashed right after `opening.evd` loaded. The new harness crash handler caught it on the file worker thread writing to guest address 0x10. The loader (0x2C3D0, main thread) queues a read, resumes the worker, and only then stores the new buffer at obj+0x1C0, which the completion (0x2C650, worker thread) reads. On the single-core console the worker cannot finish in that gap; here it runs in parallel and the read is instant. A forced 0.5 ms delay after the resume reproduced it every time; a hook in `src/game/hooks.cpp` makes the completion wait for the buffer. With the hook: forced-delay and normal boots pass, and the hook logged waits of about 120 us in 2 of 4 normal boots, each of which would have been a crash.
20. **Windows run of cc989b1/0ff4211.** Portable import of the user's folder: validation 0.1 s, 2,004 MB copied in 25 s (about 80 MB/s), original folder unchanged (676 entries, 0 size or time differences). The packaged first-run build compiled 65 files in about 9 s but failed to link: release.bat left out `Breakdown.lib`, the executable's import library (fixed in 839ecd2, with a Retry button on a failed build). With that file in place: DLL linked in 1.8 s, the ready prompt appeared, and the game reached the title (borderless 3440x1440, 4:3 pillarbox). Second launch: window in 0.32 s, no setup or build. Menu pacing: 60 fps in all three limiter/V-Sync combinations (1% low 54-55, jitter 0.9 ms). Play: 30.00 fps, 1% low 28.5, max 35.3 ms, 0 stalls, 1.03 CPU cores, 399 MB. The test keyboard had no stick keys, so walking was not tried (WASD/IJKL added in 839ecd2).
21. **HUD culling.** The green half-disc was the left half of a mirrored button-prompt quad pair; every normally wound HUD quad (subtitles, health bar, prompt icon) was culled with it. Draw logging showed CullMode = CW at those draws, but the title runs a recorded push buffer just before the HUD that writes CULL_FACE_ENABLE = 0 directly, which the renderers ignored. A raw CULL_FACE_ENABLE now overrides the cull mode (on: the library's last CullMode). Harness frame 6000: the prompt icon, health bar and subtitles render; 0 crashes. Windows (7a450b6): subtitles through the whole opening, the health bar, the full left-stick prompt in front of the door and the main menu's help line, none of which drew before; no new missing or inside-out faces; play 30.00 fps, 1% low 28.5-28.8, max 35.4 ms, 400 MB, clean exit. The player's own legs draw semi-transparent when looking down (seen before this change too; unclear if intended).
22. **Mouse look** (3b78e50, src/game/mouse_look.cpp): raw mouse, cursor capture, sensitivity and invert settings. The view has no angle in memory (rebuilt from matrices each frame by the scripts), so the mouse writes the stick value after the controller code's coarse cut, solving the measured response. Harness: yaw 30 degrees asked, 31.2 turned; a 90 degree flick exact in 0.4 s; pitch 30 asked, 30.4 turned (in the game's 1.17 degree steps). Windows test pending.
23. **Second load race** (block preloader, 0x2C980): crashed 1 of 4 parallel harness boots with a null read after a preload pak opened. Same single-core ordering as item 19; fixed the same way and checked with a forced delay (crash without, none with).
24. **Windows mouse look test (8850296).** Capture on first move, release on alt-tab, no drift, mouse right turns right, a 2250-count flick settles in about 0.35 s and flicking back returns exactly; WASD/IJKL unaffected; menus ignore the mouse; play 30.00 fps, clean exit, no loader waits logged. Found: mouse up looked down (fixed in f6c06fe), the cursor could reappear after closing F1 (fixed: ShowCursor is a counter), and large right/left moves left a 12% net turn to the right: the game turns left at 86.6% of the right rate (measured), now modelled (harness: 30 degrees right 30.3, left 30.05; a 90 degree flick 86.7). The F1 menu gained a Controls section (mouse look, sensitivity, invert Y).
25. **Shader disk cache** (e60be88): compiled shaders are saved beside the game DLL in a shaders folder and loaded on later runs. Windows (6f9d76f): first run compiled 78 shaders (406 KB) with the known stalls at scene cuts (max 400, 287, 242 ms); second run compiled none, and every 10 s window after New Game had 0 stalls and max 34.6-35.2 ms, including the cut into the first 3D room. Mouse yaw now returns within about 1.5% (1000 counts right then left: 14 and 13 px of an 850 px turn); 300/300 within 3 px.
26. **32-minute Windows playtest (6f9d76f).** Started New Game, woke in Rehab Room 1, walked the room, stood in the red ring and looked up at the red light and down on request; the scripts continued to "Time to move on to Room 2" and the door opening. No crash, hang, missing door or prompt that ignored input. 30 fps throughout (1% low 27.3 or better, worst frame 38.9 ms, 0 shader stalls with the warm cache), 418 MB working set, clean exit. The controller layouts are under Pause > Options > Controller Settings (see input-plan.md). Main visible fault: light shafts, floor light pools and the Rehab Room ceiling glow draw as solid grey or white shapes with blocky edges.
27. **Light volume investigation** (4d66f23, still open). In the harness, the wall lightmap layer and the additive shaft draws (pixel shader 001CECA4: four combiner stages, constants written per draw as raw push-buffer commands after SetPixelShader) decode the same in both renderers, and the library's own SetPixelShader reloads the definition's constants every call as ours does. The harness's scripted run never reaches the corridor, so F3 captures on Windows can now save the target after every blended draw (`XBE_CAPTURE_STEPS=1` with `XBE_CAPTURE_DIR`) to find the draw that turns solid. The harness also showed the wall lightmap layer (depth test LEQUAL, no polygon offset, W buffer) losing to the wall in blocky patches that move between runs; whether the D3D12 renderer shows the same is part of the capture.
28. **Light volumes narrowed down** (Windows captures with `XBE_CAPTURE_STEPS`). The solid shafts and pools are complete before the first blended draw: from inside the corridor their meshes are drawn in the opaque pass (blend off, depth write on), while from the first room the same meshes are drawn late with alpha blending and look right. Not fixed yet; see known-issues.md. The same captures show the shadow passes changing no pixels, because their shadow maps are only ever cleared.
29. **60 fps play** (fbe1e4b). The main loop waits for a vertical blank count that scripts set through 0x21C50 (1 in menus, 2 in play), and the game times every frame with RDTSC and steps its simulation by that time (0x29BD3C / 0x434F68, about 600 reads). A setting (F1 > Gameplay > 60 fps, on by default) asks for 1 blank in play. Harness: a held stick turns 4.22 degrees a frame at 30 fps and 2.11 at 60, the same 60 degrees in the same half second; mouse look now scales its per-frame model by the measured frame time (16.1 and 15.6 degrees for the same move). F2 steps the FPS overlay; the keyboard pad no longer reports "unplugged" when the window loses focus. Windows check pending.
30. **Pushed render states** (8432c7a). Breakdown's engine writes some material states straight into the push buffer (alpha test, blend factors, depth write) rather than calling SetRenderState. The push walker only looked at visibility tests, constants and immediate vertices, so those were dropped. Applying them changed the first room a lot in the harness: no more washed-out white walls and floor, red door lights, and a TV cabinet and a cutscene face that were missing now draw. The light shafts now get the game's own additive blend with alpha test. Likely the cause of the solid light shapes on Windows; check pending.
31. **Keyboard and mouse buttons, rebindable.** The game's controller layout read in the harness (pause > Options > Controller Settings, type A). Each pad control takes up to two keys or mouse buttons, set in F1 > Controls; defaults Attack 1/2 on the mouse buttons, WASD, Space jump, Shift guard, C crouch, E access, Q change weapon, G grenade, middle mouse lock-on, Escape pause. Syntax-checked with MinGW and the harness builds; not yet tested on Windows. The same harness runs showed the see-through legs now draw solid after 8432c7a.
32. **No more busy-wait between frames** (52fd923). The main loop spun on the blank count (0x18EAC4) through all of play, a whole core. A hook on 0x19D180 (called just before) now sleeps until the vertical blank callback has counted enough blanks; the runtime has a counter of blanks whose callback has returned, so the wait cannot miss one. Harness, same 140 s script: 115 s of CPU before, 27 s after, identical frame counts at 30 and at 60 fps. Windows check pending.
