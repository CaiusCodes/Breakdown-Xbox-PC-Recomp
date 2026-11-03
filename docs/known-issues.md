# Known issues

Upstream = gap in the TGP SDK that any title could hit. Game = specific to Breakdown. Status as of 2026-11-03.

## Fixed (patches marked `breakdown-recomp patch` in sdk/)

| Issue | Kind | Fix |
|---|---|---|
| Signatures only for XDK 4831/5849 | Upstream | `sdk/xdk/5659` (5849 copy, validated) + `config/breakdown.toml` from XbSymbolDatabase, each checked |
| Push buffers recorded from D3D calls were not supported | Upstream | Capture/replay recorder for Begin/End/RunPushBuffer, GetPushBufferOffset; follows the jumps the game writes |
| Library code read CDevice+0x794 (vertex shader object) left null | Upstream | SetVertexShader mirrors it; `D3D_FvfShader` data symbol |
| SetViewport(NULL) crashed | Upstream | means the full render target |
| InsertCallback not implemented, main loop spun forever | Upstream | HLE runs the callback in order |
| IDirectSoundBuffer_SetLFO crashed in original code | Upstream | HLE no-op (LFO not reproduced, see below) |
| BeginPush inside a push buffer recording ran immediately with not-yet-applied state | Upstream | commands go into the recording buffer |
| Program inputs missing from the vertex format read hard-coded white / (0,0,0,1) | Upstream | NV2A current attribute values (vertex constants 192..207) |
| Vertex array draws (ARRAY_ELEMENT16/32, DRAW_ARRAYS) in raw pushed commands were dropped | Upstream | drawn from the bound streams; the title's 15 strips per frame now draw |
| Template target named "Game", built from game.toml only | Project | target Breakdown from main.toml |
| Precompiled push buffers in level data set vertex arrays with raw methods (0x1720/0x1760); the 3D scene was missing | Upstream | arrays decoded from guest memory, every NV2A array type |
| `SetVertexShaderConstantNotInlineFast` recorded 16 bytes per count (its count is in dwords); crash in the recorder | Upstream | 4 bytes per count |
| D3D12: a texture inside a render target at an offset (back buffer 16 lines down, 640x448) read stale guest memory; the post pass painted the 3D scene black | Upstream | GPU copy of the region at render scale (found with an F3 capture on Windows) |
| Memory grew ~15-20 MB/s in play: captured push buffer calls were never reused | Upstream | slots of re-recorded buffers are reused; verified flat on Windows |
| D3D12 made 2 new render targets a frame when one address was used at two sizes | Upstream | the other size is kept aside and reused; 0 new targets a frame on Windows |
| Setup rejected the real game folder: `romdata/area/vsn` listed as a folder (it is a file) | Project | moved to the required files (cc989b1) |
| Menus ran at 56-58 fps: `BlockUntilVerticalBlank` HLE slept a fixed 16 ms on top of the frame | Upstream | waits for the next emulated blank (37ec08e); 60 fps on Windows |
| Crash about 1 boot in 8 right after `opening.evd` loads (write to guest address 0x10 on the file worker thread): the loader stores the read's buffer only after waking the worker, and the parallel worker finished first | Game (console relies on single-core ordering) | `src/game/hooks.cpp`: the completion waits for the buffer (seen waiting ~120 us in 2 of 4 boots, no crashes) |
| Packaged first run failed to link: release.bat left out the executable's import library `Breakdown.lib` | Project | copied explicitly (839ecd2) |
| XBE_PERF and frame timing lines dropped in release builds (Info level) | Upstream | logged at Report level |
| Green half-disc in front of the door, and no subtitles, health bar or button prompts in play: the HUD quads were culled. The title's own push buffers (RunPushBuffer) switch culling off with the raw CULL_FACE_ENABLE method, and the renderers only looked at the CullMode render state | Upstream | a raw CULL_FACE_ENABLE now overrides the cull mode until the next SetRenderState_CullMode (d3d8.cpp `SetSimple`); harness and Windows (7a450b6) show the full prompt icon, health bar, subtitles and the menu help line |
| Material states Breakdown's engine writes straight into the push buffer (alpha test enable/func/ref, blend enable/factors/equation, depth mask) were skipped by the push walker, so the next draws kept the last library-set state: washed-out white walls and floor, white door lights, missing TV cabinet and cutscene face in the harness | Upstream | Walk applies methods 0x300-0x3A4 as EndPush already did (8432c7a); harness frames much closer to correct, Windows check pending |
| Black triangles and slivers on faces and hair in close-ups: strips the game pushes as index runs mixed with vertex ranges were drawn with the ranges moved to the end, stitching hair strands across the face | Upstream | ranges drawn in the order pushed (progress.md 43); harness close-ups clean, Windows check pending |
| No real-time shadows, and stray translucent grey polygons and lines in the opening rooms: `D3DDevice_SetVertexShaderInput(Direct)` was not implemented, so the shadow casters and receiver passes read the wrong vertex buffers | Upstream | implemented (progress.md 43); shadow maps drawn in the harness, Windows check pending |
| The operating lamp above the bed in the opening drew as a solid black disc (grey under the white fade), with a small black square below it: Breakdown records its objects' draws in push buffers once and runs them each frame, and the recorder kept `SetPixelShader` on the library's own shader object, which `SetPixelShaderProgram` points at whichever definition was set last, so at replay the lamp's glow used the three-light shader with no light colours | Upstream | the recorder keeps a copy of that object and its definition, as the library pushes the registers when it records (progress.md 49); lamp and glow drawn in the harness, Windows check pending |
| Harness reference renderer drew P8 (palettized) textures as grey indices, so HUD glyphs had light boxes | Upstream (harness only) | decoded with the stage palette like the D3D12 backend |
| Harness frames showed dithered lines, bands and panels near the camera, and one frame of the opening was covered in smeared texture: degenerate strip joins with a corner behind the camera clipped into two crossings that rounding set apart, which at w near 0 projected to a long sliver | Upstream (harness only) | degenerate triangles dropped and each crossing computed from the inside corner (progress.md 45); the D3D12 backend leaves clipping to the GPU |
| Stalls of 240-400 ms at scene cuts: the D3D12 backend compiled each new shader with D3DCompile on the render thread | Upstream | compiled shaders cached on disk (e60be88): second run 0 stalls, max 35 ms at the same cuts. The very first run still compiles (78 shaders up to the first room) |
| Crash entering the annex (bettou), by walking through the door or by the level select: the HLE GetRenderTarget2 and GetDepthStencilSurface2 added a reference to the surface but not to its parent texture, so releasing the surface of a texture level dropped the texture's own reference and the library freed a texture header the game had not allocated, corrupting the heap | Upstream | the getters take references as D3DResource_AddRef does (progress.md 55); bettou loads and runs in the harness, Windows check pending |
| Light glows showed through walls on Windows (bettou's office lights behind the partitions): the glow filter tests them against a 256x128 depth buffer it draws as colour from the middle rows of the main depth buffer, and the D3D12 backend did not copy depth from part of a depth buffer | Upstream | depth copied from the rows the texture covers (progress.md 56); Windows check pending |
| A darker (Windows) or blocky (harness) band across the top 28 rows of every 3D scene: the back buffer's scissor (rows 16-464) was kept across SetRenderTarget and cut the top rows off the 256x256 glow texture | Upstream | SetRenderTarget clears the scissors as the library's does (progress.md 56); gone in the harness, Windows check pending |
| Crash (null read at 0x1B4C0) after a block preload pak opens, seen 1 in 4 parallel harness boots: the block preloader stores its read handle only after queueing, and the parallel worker's completion (0x2C980) copied the empty slot | Game (console relies on single-core ordering) | `src/game/hooks.cpp`: that completion waits for the handle too (3b78e50); a forced 2 ms delay crashed the boot without it and 0 of 2 boots with it |

## Open

| Issue | Kind | Impact |
|---|---|---|
| DirectSound LFO not reproduced | Upstream | some sound effects may lack a wobble (unverified which) |
| Push buffer fixups (D3D's own fixup tables) not applied | Upstream | none seen yet |

| Some 5659 layout keys checked only by description (vblank, display flags, DSound effects image, XPP); TextureState_Stage now verified (0x1BF5AB) | Game | wrong state if one is wrong and used |
| x87 is double precision, not 80-bit | Upstream | none seen yet |
| `Z:\area\hon_under_chk` probe, directory open of `D:\romdata\area\hon_under` | Game | unknown, not blocking |
| Keys and mouse buttons rebindable per pad control (F1 > Controls), defaults from the game's Buttons type A layout; not yet tested on Windows | Project | input-plan.md, Buttons as built |
| First launch after a rebuild compiles the game DLL (~25 s) and asks to start | Upstream (by design) | none |
| Fixed-function draws still use white diffuse when the FVF omits it | Upstream | correct for D3D FVF behaviour as far as known |
| Overhead shot before the room scene shows a large black disc | Unknown, may be correct | harness frame 3000: draw 997, a 24-vertex strip (vertex program B006C561) with a DXT1 atlas of ceiling lamps (94% transparent black) and a 6-stage pixel shader whose alpha starts from 1 - t0.blue, alpha test 'not equal 0'. Black texels therefore give alpha 1: the renderer does what the state says, so the disc may be a foreground lamp housing. Needs console footage of the shot to decide |
| 60.000 Hz emulated vertical blank against 59.94/120/144 Hz displays: periodic hitch expected | Upstream | display-locked vertical blank implemented, needs measuring on a 60/120/144 Hz display |
| 30 or 60 fps play on a 100 Hz display cannot have an even cadence (frames alternate 3 and 4, or 1 and 2, refreshes) | Display | use VRR (G-Sync Compatible / FreeSync) or a 60/120 Hz mode |
| On the bed in the first room the game turns the view at least 1.5 degrees a frame (pad too), so slow mouse moves turn in those steps there; walking, yaw turns in 0.11 degree steps and pitch exactly | Game (script response) | input-plan.md, Mouse look as built |
| Light shafts, floor light pools and the Rehab Room ceiling glow drew as solid grey or white shapes with blocky edges once the camera was inside their corridor | Upstream | likely fixed by 8432c7a (render states the title pushes itself were skipped, see the fixed table); Windows check pending. One new tall bright strip at the right edge of a harness frame (4200 of the r77 script) needs a look on Windows |
| HUD at the screen edges in widescreen (progress.md 47) tested in the harness only; 100% game completion (48) checked on Windows except the music player | Project | Windows check pending: the health bar at 16:9 and 21:9, and the music player (29 tracks). Windows 2026-11-03: off, the gallery had 2 of 20 pictures; on, 20 of 20 and Trailer Movie |
| Infinite health (progress.md 51) tested in the harness with a forced hit only; infinite ammo not built | Project | Windows check pending: take hits in the first fight with the cheat on and off. Ammo: find which weapon record field a shot lowers (needs a gun in hand, e.g. NATIVELOG in the harness or a Windows session) |
| Black screen after `title.pak` opened at boot, once in about ten harness boots run five at a time | Unknown | not seen alone or on Windows; may be another loader race like the 0x2C650 and 0x2C980 ones |
| 60 fps play (fbe1e4b) tested in the harness only | Project | Windows check pending: speed of walking, cutscenes and animations against 30 fps |
| Looking down in the first room showed the player's legs semi-transparent with inner faces visible | Upstream | solid in the harness since 8432c7a (pushed render states); Windows check pending |
| X86Context::thread_handle is 0 for every guest thread, so the push buffer recorder's check that a call comes from the recording thread never tells threads apart | Upstream | none in Breakdown: only one thread calls D3D (checked with per-host-thread ids, 2026-11-03) |
| Level select and background test mode (progress.md 53, 54) not yet run on Windows; the level select's start spot is a guess from event data, and the story state is New Game's | Project | run tests\sweep.ps1 on Windows; check a suspected glitch against a real playthrough before calling it a bug |
