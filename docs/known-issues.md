# Known issues

Upstream = gap in the TGP SDK that any title could hit. Game = specific to Breakdown. Status as of 2026-11-01.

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

## Open

| Issue | Kind | Impact |
|---|---|---|
| DirectSound LFO not reproduced | Upstream | some sound effects may lack a wobble (unverified which) |
| Push buffer fixups (D3D's own fixup tables) not applied | Upstream | none seen yet |

| Some 5659 layout keys checked only by description (vblank, display flags, DSound effects image, XPP); TextureState_Stage now verified (0x1BF5AB) | Game | wrong state if one is wrong and used |
| x87 is double precision, not 80-bit | Upstream | none seen yet |
| `Z:\area\hon_under_chk` probe, directory open of `D:\romdata\area\hon_under` | Game | unknown, not blocking |
| Windows runtime has no keyboard; test mapping only | Upstream/Project | real KB+M scheme planned (input-plan.md) |
| First launch after a rebuild compiles the game DLL (~25 s) and asks to start | Upstream (by design) | none |
| Fixed-function draws still use white diffuse when the FVF omits it | Upstream | correct for D3D FVF behaviour as far as known |
