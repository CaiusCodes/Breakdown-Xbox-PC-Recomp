# Compatibility

What the pipeline supports today, measured rather than assumed. Milestone words: parses, recompiles, links, boots,
renders, playable. "Untested" means nobody has tried it.

## Titles

| Title | Release (default.xbe SHA-1) | XDK | Milestone | Notes |
|---|---|---|---|---|
| Breakdown (USA) | `58ad8f363f20962e7f672c99d3826b33a4958b23`, title ID 4E4D0009, version 3 | 5659 | Linux harness: in-game, player moves and turns. Windows D3D12: boots, renders logos, movies, menus, credits and the first 3D scene at 30 fps; play not yet tested by hand | See progress.md and known-issues.md |
| Breakdown (other regions) | unknown | | untested | The setup screen rejects other releases with a clear message; each needs its own symbols check. |
| Blinx: The Time Sweeper | | read from the XBE | untested | Planned second title. |
| Blinx 2: Masters of Time and Space | | read from the XBE | untested | |
| MechAssault | | read from the XBE | untested | Xbox Live features out of scope at first. |
| MechAssault 2: Lone Wolf | | read from the XBE | untested | |

## XDK builds (`sdk/xdk/<build>`)

| Build | Origin | Verified against |
|---|---|---|
| 4831 | upstream SDK | upstream titles |
| 5659 | added here: a copy of 5849 with every signature and layout offset Breakdown uses checked against its XBE (124 functions reconciled with XbSymbolDatabase, 0 disagreements) | Breakdown |
| 5849 | upstream SDK | upstream titles |

A title on another build needs a new folder: start from the nearest build and verify (PORTING_GUIDE.md, step 2).

## Disc formats (setup screen and `core/game_import`)

| Input | Supported | Tested |
|---|---|---|
| Full original disc image (.iso, game partition at 0x18300000) | yes, read directly or extracted | unit test with a synthetic full-disc layout |
| Game partition image (xiso, including trimmed xisos) | yes | unit test with a synthetic xiso |
| Extracted folder with default.xbe | yes | unit test with real Breakdown files |
| .zip, .7z, CSO, CCI | no: the setup screen says to unpack or convert first | message tested |

## Platforms

| Platform | Status |
|---|---|
| Windows 10/11 x64, D3D12 (feature level 12_0) | target; tested on Windows 11 with an RTX 4070 Ti (user's PC) |
| Linux x64 headless harness | development and test only (no window, no audio output) |
| Linux/Steam Deck via Proton | untested |

## Runtime features

| Feature | State |
|---|---|
| D3D8 HLE, push buffers (recorded, raw, precompiled vertex arrays) | working for Breakdown so far |
| NV2A vertex programs and register combiners to HLSL | working for what Breakdown has used so far |
| Render targets read as textures, including at an offset | working (verified on Windows) |
| DirectSound HLE with the DSP image, XAudio2 output | working (sound confirmed by ear); some reverb effects not reproduced |
| XMV movies | working (the title's own recompiled decoder) |
| Controllers (SDL3) | working; keyboard test mapping in the game layer |
| FPS counter, diagnostics overlay, F1 settings | working (verified on Windows) |
| Display-locked vertical blank | implemented; falls back to the timer on displays that are not a multiple of 60 Hz (measured on 100 Hz only) |
