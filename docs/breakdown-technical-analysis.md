# Breakdown technical analysis

Source: the user's own retail disc (USA), extracted on their PC, 647 files, 1.96 GiB. Nothing downloaded.
**V** = verified against the binary or by running it here. **H** = hypothesis.

## Executable (V)

| | |
|---|---|
| File | `default.xbe`, 2,715,648 bytes |
| SHA-256 | `e18a893f69226950909e371fb42cf543ee5f37ea49d3a3f2d4d0c764aeb8705d` |
| SHA-1 | `58ad8f363f20962e7f672c99d3826b33a4958b23` (matched again on the user's PC by the Windows runtime) |
| Title | BREAKDOWN, title ID 0x4E4D0009, region 1 (North America), version 3 |
| Built | XBE timestamp 0x401769FA; PE debug path `e:\master2\MAIN\prog\main.exe` |
| Key | retail (entry and thunk XOR keys of retail) |
| Base / entry | 0x10000 / 0x1A7FE6 |
| Image size | 0x450D60 |
| Kernel imports | 165 ordinals |

Libraries (all XDK **5659**): XAPILIB 5659 (QFE 1), D3D8 5659 (QFE 4), D3DX8 5659 (QFE 1), XGRAPHC 5659 (QFE 1), DSOUND 5659 (QFE 1), XMV 5659 (QFE 1), LIBCMT 5659 (QFE 1), XBOXKRNL 5659 (QFE 1).

| Section | VA | Size | Flags | SHA-256 |
|---|---|---|---|---|
| .text | 0x11000 | 0x1AC82C | -XP | `c0a599650f3068ee…` |
| D3D | 0x1BD840 | 0x13328 | WXP | `0021dab7708a2645…` |
| D3DX | 0x1D0B80 | 0x330 | WXP | `db709b05bfeac505…` |
| XGRPH | 0x1D0EC0 | 0x3E8 | WXP | `110b3c151b243c48…` |
| DSOUND | 0x1D12C0 | 0xAA34 | WXP | `7e7e708044f15bf1…` |
| XMV | 0x1DBD00 | 0x2801C | WXP | `21d2063efea45e5f…` |
| XPP | 0x203D20 | 0x7E68 | WXP | `3c9207cf85916bc1…` |
| .rdata | 0x20BBA0 | 0x1BAE0 | -XP | `010db03424720178…` |
| .data | 0x227680 | 0x22E7D8 | WXP | `ec303b63750a4214…` |
| DOLBY | 0x455E60 | 0x7180 | -XP | `f0a884e7a36c81d3…` |
| $$XTIMAGE | 0x45CFE0 | 0x2800 | --- | `10812c1715f29448…` |
| $$XSIMAGE | 0x45F7E0 | 0x1000 | --- | `31c83c42d4e9efd7…` |
| .XTLID | 0x4607E0 | 0x578 | --- | `33b4840d7c2a5e1c…` |

Notes:
- The XDK libraries sit in their own sections (D3D, D3DX, XGRPH, DSOUND, XMV, XPP, DOLBY); `.XTLID` maps XDK export IDs to addresses and was used to confirm several symbols.
- No demand-loaded code sections were seen; all code sections are preload. (V)
- The TGP recompiler found 13,050 functions, 554,643 instructions and 627 jump tables (Windows build log). A few "unimplemented" opcodes (les, bound, aam, arpl) are data decoded as code. (V for counts; H that they are data)

## XDK 5659 symbols (V)

The TGP SDK ships signatures for 4831 and 5849 only. Using the 5849 set against this XBE: 124 symbols agree with XbSymbolDatabase, 0 disagree. Fifteen more were found only by the SDK and checked by hand. Three were taken from XbSymbolDatabase and checked against the code: BeginPush 0x1C0900, EndPush 0x1C0920, SetPalette 0x1BE370. Eight more symbols are in `config/breakdown.toml`, each with its source. Full list: `analysis/xbsdb/reconcile.md`.

CDevice layout (`sdk/xdk/5659/layout.toml`, copied from 5849): 32 of 45 keys checked against the functions that use them. Three were checked by hand: FrontBuffer 0x1A18, GammaRamps 0x1E04 and GammaPending 0x2404. The other 13, among them TextureState_Stage, are **unverified**.

## Engine behaviour that matters for the recompilation (V unless marked)

- **Recorded push buffers.** Each frame the game records many D3D push buffers (`BeginPushBuffer`/`EndPushBuffer`).
  - It keeps them in a begin list at 0x194860 and an end list at 0x194A80, sorted by a float depth key.
  - At 0x1949C0 it chains them by writing a jump or NOP into each buffer's last dword (0x194900, using fixups 0x1C32E0/0x1C3310). It then sets the first buffer's Size to cover the whole chain and runs it with one `RunPushBuffer`.
  - Inside a recording, the game also writes raw NV2A commands with `BeginPush`/`EndPush`, e.g. full-screen passes at 0x192560.
- **Frame pacing.** `InsertCallback` callbacks at 0x18E870 and 0x18E8C0 count frames in flight. The main loop spins at 0x18EA30 on global 0x43517C until they fire.
- **Current vertex attributes.** `SetVertexDataColor(D3DVSDE_DIFFUSE, ...)` sets the blend amount of a full-screen pass that blends the previous frame over the new one (vertex shader at 0x1D08E8, which writes v3 to oD0). The pass samples the other swap buffer as a 640x448 linear texture and gives the title and menus a ghosting effect.
- **Render targets.** The back buffer is A8R8G8B8 linear, 640x480. Most 2D is drawn with a 640x448 viewport at y=16. There are 256x128 off-screen targets for glow/blur passes.
- **Video.** Every movie is XMV, decoded by the statically linked XMV library running as recompiled code. Examples: `romdata/movie/namcologo.xmv`, the Dolby logo and the opening movie. No Bink.
- **Audio.** DirectSound with a DSP effects image (reverb). `IDirectSoundBuffer_SetLFO` is called; there is no host equivalent, so it is stubbed. Music streams from `stream/bgm.stw` (488 MB) with an index in `bgm.sth`. Sound confirmed by ear on Windows.
- **Input.** The pad is read once per frame into a 16-bit word: 8 digital buttons, plus A B X Y Black White LT RT above 30/255. The game keeps held, pressed and released states, and stores the sticks at value/128. Player moves are scripts that test button numbers. See input-plan.md.

## File layout (V)

- `romdata/common`: shared packs (`*.pak`), scripts/audio banks (`*.asb`, `*.ast`).
- `romdata/area/<level>/`: per-level `*.pak`, `*.nut`, `*.evd` (events). The title uses `r_BD00_USA.ast/asb` and `title.pak`.
- `romdata/movie/*.xmv`, `romdata/extras/`.
- `stream/bgm.stw` + `bgm.sth`: streamed music.
- During the attract loop the game probes `Z:\area\hon_under_chk` and opens `D:\romdata\area\hon_under` as a directory. Effect unknown, not blocking. (H: a cache check on the utility partition)

## Obstacles met so far

See known-issues.md for status. In order of discovery:
1. XDK 5659 versus the SDK's 5849 signatures.
2. Push buffers recorded with real D3D calls.
3. Device fields read by library code the host does not replace (the FVF shader pointer at CDevice+0x794).
4. `SetViewport(NULL)`.
5. Frame-in-flight callbacks.
6. The DirectSound LFO.
7. BeginPush inside a recording.
8. NV2A current vertex attributes.
