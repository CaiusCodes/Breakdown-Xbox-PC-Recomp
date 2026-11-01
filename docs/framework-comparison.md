# Framework comparison: original Xbox static recompilation for Breakdown

Date: 2026-11-01. Upstream revisions inspected (shallow clones, source read directly, not just READMEs):

| Project | Commit | Licence | Language |
|---|---|---|---|
| TGP482/XboxXBE-Recomp ("TGP SDK") | `f7b13fd` (2026-10-31) | MIT | C++20, Zydis, toml++, SDL3, ImGui |
| TGP482/BLACK-XBERecomp (game built on TGP SDK) | `10b8464` (2026-10-29) | none stated in repo | C++20 |
| sp00nznet/xboxrecomp ("xboxrecomp") | `f0f8a46` v0.16.0 (2026-10-20) | MIT + LGPL-2.1+ (xemu-derived APU/NV2A parts) | Python 3 + Capstone lifter, C runtime |
| apexJCL/blinx2-recomp (game built on apexJCL's xboxrecomp fork + xboxrecomp-cli) | `f29d16f` (2026-10-30) | MIT | C + Python CLI |
| Cxbx-Reloaded/XbSymbolDatabase (helper, not a recompiler) | `20eced5` | MIT | C |

Legend: **V** = verified by reading or building the source here. **C** = claimed by the README/changelog, not independently verified.

## Architecture in one line each

- **TGP SDK**: Zydis-based x86 to C++ lifter (`tools/recomp`, ~2.4 kLOC), one `void f(X86Context&, uint8_t* base)` per guest function, game code built into a DLL. The XDK libraries (D3D8, DSOUND, XAPI, XNet, Bink) are found by **byte signatures** and replaced at API level (HLE) with a native **D3D12** renderer and **XAudio2**. (V)
- **xboxrecomp**: Python/Capstone lifter (~22 kLOC incl. ~90 unit test files) emitting C with global/thread-local registers. Recompiles the *whole* XBE including the statically linked XDK, then either runs D3D8 calls through a D3D8 to D3D11 layer, or (for titles whose D3D is linked statically, LTCG) executes the **NV2A pushbuffer** the game's own D3D code writes, with xemu-derived NV2A/APU models. (V for structure, C for per-title results.)
- **blinx2-recomp**: a game repo on apexJCL's fork of xboxrecomp; adds a build wizard, golden-frame regression tests and Metal/D3D11 backends. (V structure, C results.)

## Feature comparison

| Area | TGP SDK | xboxrecomp (sp00nznet / apexJCL fork) |
|---|---|---|
| **x86 lifting** | Zydis decode, per-function C++; flags kept in locals within a function, in context only across tail calls (V `x86_context.h`). Instruction hooks and per-function overrides (`X86_FUNC`) without touching generated code (V). | Capstone decode, C output. Large unit test suite plus a **differential conformance harness** that runs lifted C against the real CPU (V tests exist; README claims 936 pass). Strongest evidence of lifter correctness of the two. |
| **Function discovery** | Direct calls, code pointers, gaps between known functions; jump tables of all MSVC forms; manual `[[function]]`, `[[switch]]`, `data_ranges` overrides (V README + config template). | disasm + func_id + abi_analysis stages, ICALL feedback loop from runtime logs (`icall_feedback.py`, V). |
| **Indirect calls / vtables** | One host function pointer slot per code byte (`g_table`, V `dispatch.cpp`), so any guest address that is a recovered function entry or continuation resolves in O(1). | `RECOMP_ICALL` dispatch through generated `recomp_lookup` plus manual table; docs call ICALLs "the hardest 10%" of bring-up. |
| **XBE parsing** | `runtime/xbe/xbe.h`, `xbe_symbols` prints library versions and writes the config (V, built on Linux). | `tools/xbe_parser` (Python), JSON analysis output. |
| **XDK replacement** | HLE: kernel ordinals plus XDK functions located by signatures. **Signatures and layouts exist only for XDK 4831 and 5849** (V `xdk/`). A new XDK build needs a new `signatures.toml` and `layout.toml`. | Recompiles the XDK code itself; only kernel ordinals (all 371 routed, C) and hardware MMIO are replaced. Largely **independent of XDK build**. |
| **Direct3D 8 / NV2A** | D3D8 implemented "as the XDK does it", vertex programs and pixel combiners translated to HLSL, native D3D12, render thread (V source, ~6 kLOC GPU). No pushbuffer executor: a game writing raw NV2A pushbuffers itself would need work. | Both a D3D8 to D3D11 layer and a pushbuffer executor with NV2A register combiner / vertex program translation. OpenGL 3.3 on Linux/macOS; blinx2 adds Metal. |
| **Renderer API** | D3D12 only (Windows). Headless CPU reference renderer for Linux testing (V `harness/`). | D3D11 (Windows), GL 3.3, Metal (fork). |
| **Audio** | DirectSound HLE, software mixer to XAudio2, Xbox ADPCM, streams, mix bins, DSP effects image (V `dsound.cpp`, 1.2 kLOC). | DirectSound software mixer **plus** an xemu-derived MCPX APU (LGPL-2.1+). |
| **Input** | SDL3 controllers (Xbox/PS/Switch), hot plug, rumble (V). Game repos add raw-input mouse/keyboard (BLACK, V). | XInput, keyboard as pad 0; fork adds SDL GameController. |
| **Threads / timing / memory** | Real host threads per guest thread with per-thread `X86Context` (V `threads.cpp`), 733 MHz RDTSC and PIII CPUID emulated (C). Guest memory is a flat 4 GB-style base pointer (`uint8_t* base`). | Thread-local registers, `CreateFileMapping` + 28 mirror views reproducing the Xbox physical/virtual aliasing (docs, V). Burnout 3 docs flag a "threading gate" as unfinished. |
| **x87 / SIMD** | x87 stack as `double st[8]` with run-time top; honours the game's precision control word; CRT math done on host (V header). 80-bit extended precision is **not** modelled. | Also double-backed x87, but with explicit modelling of precision control, RC rounding on integer stores, and bit-exact FSIN/FCOS reduction (V `recomp_types.h` comments). More rigorous. |
| **C++ exceptions / SEH** | Supported, try/catch as on Xbox (C). | SEH prolog/epilog detection per title (docs, V). |
| **Movies** | Bink HLE with timing fixes (V `bink.cpp`). | Media Foundation decode for WMV/XMV-type video (C). |
| **First-run build on player PC** | **Built in**: release ships the runtime exe plus bundled `xbe_recomp`, `clang.exe`, `lld-link.exe`; first start compiles `<exe>.dll` from the player's XBE behind a progress window (V `XbeRecomp.cmake`, `app/game_code.cpp`). No game code shipped. | Not in core. apexJCL's `xboxrecomp-cli` / blinx2 wizard builds a private bundle on the user's machine with pinned toolchains via `uv` (C). |
| **Linux testing** | Headless harness builds and runs the game on Linux with clang (V scripts). This is what makes testing possible in this cloud container. | Runtime builds on Linux natively (SDL2/GL), so also testable. |
| **Shipped / claimed results** | Splinter Cell Double Agent, BLACK, 007 From Russia With Love, 007 Nightfire released as ports (C). BLACK has FOV, render scale, MSAA/SMAA, uncapped frame rate, mouse+keyboard, gyro (V source tree). | Burnout 3: playable claim **retired** by the author, currently reaches RenderWare init (C, README). DOA3 (third party) claims fully playable (C). BLiNX 2 (fork) claims every stage reachable with golden-frame checks (C). Many titles at "boots / logos". |
| **Maintainability** | Small, dense codebase, one author, ~70 commits, very active. Easy to read end to end. | Larger, many contributors, 376 commits, extensive docs and tests; Python pipeline is slower but transparent. Upstream had a regression blocking its own flagship (README). |

## What favours one framework for Breakdown

Breakdown is a 2004 first-person brawler/shooter. Facts that matter, and how sure we are:

1. **Genre match (V for the SDK, hypothesis for Breakdown's engine)**: the TGP SDK's two most polished ports (BLACK, Nightfire) are first-person games, and the game-side code in BLACK shows exactly the enhancements requested: FOV and viewmodel FOV, render resolution, MSAA, uncapped frame rate replacing a 30 FPS limiter, raw mouse.
2. **XDK build (unknown until the XBE is inspected)**: if Breakdown links XDK 5849 the TGP SDK's signatures apply directly. If it is 5558, 5659 or 5788 (plausible for an early 2004 Namco title), the TGP route needs a new signature/layout set. XbSymbolDatabase (MIT, covers every XDK build from 3911 to 5849) can bootstrap the symbol addresses for that. xboxrecomp does not care about XDK build.
3. **D3D usage (unknown)**: if Breakdown uses the D3D8 API normally, HLE (TGP) gives the cleanest path to resolution/widescreen/MSAA. If it builds its own pushbuffers (D3D8LTCG with heavy inlining), xboxrecomp's pushbuffer executor is the safer route.
4. **Distribution model (V)**: the TGP SDK already implements the "small launcher, user supplies XBE, game code built locally with bundled clang/lld" model the brief asks for in Phase 6.

## Recommendation

**Primary: TGP482/XboxXBE-Recomp**, with a dedicated Breakdown game repo created from `templates/game`, the SDK as `sdk/`, and Breakdown-specific code in `src/`. Reasons: proven end to end on four shipped titles including two first-person games, HLE D3D12 renderer that suits the Phase 5 enhancements, built-in first-run build that matches Phase 6, and a headless Linux harness that lets the pipeline run and boot be verified in this environment.

**Fallback: sp00nznet/xboxrecomp (or apexJCL's fork)** if either (a) Breakdown's XDK build cannot be signed for the TGP SDK with reasonable effort, or (b) Breakdown drives the NV2A pushbuffer directly. Its lifter is also the better-tested reference, so its conformance suite is worth using to cross-check TGP lifter output on any instruction pattern that misbehaves.

Gaps in the TGP SDK that this project will likely have to fill (to be confirmed against the XBE): signatures/layout for Breakdown's XDK build if not 5849; possibly XMV/WMV video if Breakdown does not use Bink; x87 80-bit precision only if a gameplay system turns out to depend on it.

## Other projects surveyed

- **parkerallan/doa3-recomp**: DOA3 on xboxrecomp, claims all modes playable (README, not verified).
- **MrMilenko/OXDK**: open Xbox development kit, not a recompiler.
- **Cxbx-Reloaded / xemu**: emulators; behavioural references only. xemu is the comparison target for Phase 4.
- **XbSymbolDatabase**: XDK symbol scanner. Built locally with the user's OK and used as an analysis tool only (not linked into the runtime); MIT.
- Microsoft's Xbox One backward-compatibility layer (Fission) runs Breakdown, which is weak evidence the title has no pathological self-modifying code, since that layer is also a recompiler. Hypothesis only.

## Breakdown outcome (2026-11-01)

The TGP SDK choice held up. What Breakdown needed beyond it:

- **XDK 5659.** The 5849 signatures matched with validation, plus 11 hand-checked symbols.
- **Push buffers.** Breakdown records D3D API calls into push buffers and chains them with jumps it writes itself. TGP's HLE renderer has no push buffer executor, so a capture/replay layer was added. This is the case where xboxrecomp's NV2A executor would have helped. The HLE route still got there with a contained patch.
- **XMV.** The movies are XMV, not Bink. They needed no HLE, because the statically linked XMV library recompiles and runs as ordinary code.
- **Raw NV2A state.** The game writes NV2A state directly (current vertex attributes), so the HLE layer had to model that hardware detail.
