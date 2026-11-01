# Feasibility: native Windows x64 static recompilation of Breakdown (Xbox, 2004)

Status (2026-11-01): **feasible, demonstrated.** Breakdown recompiles, links, boots and renders its movies, title and main menu natively (Linux harness; Windows D3D12 confirmed up to the menu). The table below is kept for history with answers filled in.

## Short answer

Static recompilation of original Xbox titles to native Windows x64 is now demonstrated in public: the TGP482 SDK has released ports of four retail titles, two of them first-person games, and the xboxrecomp family has several titles at boot or playable stages (see framework-comparison.md). Nothing found so far makes Breakdown look harder than those titles, but the deciding facts live in its XBE and are unknown until it is inspected:

| Question | Why it matters | Status |
|---|---|---|
| XDK build of the linked libraries | TGP SDK has signatures only for 4831 and 5849 | **5659**; 5849 signatures matched with validation |
| D3D8 API vs raw pushbuffer use | HLE renderer vs pushbuffer executor | **Both**: D3D8 API recorded into push buffers plus raw BeginPush commands; handled by a capture/replay patch |
| Movie codec (Bink, XMV, WMV) | TGP SDK has Bink HLE only | **XMV**, runs as recompiled library code, no HLE needed |
| Code size, thread count, demand-loaded sections | Effort and risk | 1.7 MB .text, 13,050 functions, no demand-loaded code |
| Self-modifying or generated code | Would break static recompilation | Unlikely (hypothesis: title runs under Xbox One backward compatibility, itself a recompiler) |

## Plan

1. Profile the XBE (hashes, headers, library versions, sections, kernel imports) with the TGP SDK's `xbe_symbols` and a small independent parser, so findings are cross-checked.
2. If XDK 5849: generate the config directly. Otherwise build a Breakdown signature/layout set for its XDK build, bootstrapping addresses with XbSymbolDatabase and verifying each against the code.
3. Recompile, build the headless Linux harness here, boot, and fix the earliest failure each iteration. Windows D3D12 builds are produced on your PC with `build.bat`.
4. Milestones are reported as parses / recompiles / links / boots / renders / playable, strictly.

## Environment

- This cloud container: Linux x86-64, 4 cores, 15 GB RAM, clang, cmake. The TGP SDK's `xbe_recomp` and `xbe_symbols` build here (verified 2026-11-01). No Windows SDK, so the D3D12 executable cannot be built or run here; the headless harness is the test vehicle.
- Your PC: Visual Studio 2022 with Clang tools and CMake is what the TGP SDK's `build.bat` expects.
