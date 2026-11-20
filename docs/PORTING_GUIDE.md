# Porting guide: bringing another original Xbox title into the pipeline

The steps Breakdown went through, in order, written so the next title (Blinx, MechAssault, or any other) can follow
them. Each step has a check that says whether it is done. Use the milestone words strictly: parses, recompiles,
links, boots, renders, playable.

## 0. Ground rules

- Work from the user's own disc. Keep their original files untouched; copy into a workspace.
- Never commit the XBE, game files, generated C++ or captures of game frames. `.gitignore` covers `assets/`,
  `generated/`, `build/`, `runs/`.
- Fix the toolchain or runtime when the problem is general (an XDK function, an NV2A feature). Put only what is
  truly title-specific in the game layer. Never hand-edit generated code.

## 1. Profile the XBE (parses)

1. Hash the XBE (SHA-1 and SHA-256) and record the title ID, region, version and certificate name
   (`scripts/` has helpers; `core/game_import` reads the certificate too).
2. List the library versions in the XBE header. They decide which `sdk/xdk/<build>` set applies.
3. List the kernel imports (ordinals). Check each against `sdk/runtime/kernel/exports.h`.

Done when: the XBE's sections, libraries and imports are written down in `docs/<title>-technical-analysis.md`.

## 2. Symbols (recompiles)

1. If the XDK build has no folder in `sdk/xdk/`, start from the nearest build (Breakdown's 5659 began as a copy of
   5849) and verify every signature that matters against the XBE. XbSymbolDatabase is useful as a local analysis tool;
   do not vendor its data without checking its licence.
2. Run `xbe_symbols` to write `config/game.toml`. Add hand-verified addresses to `config/<title>.toml`, each with a
   comment giving the evidence (call sites, strings, structure use).
3. Fill `layout.toml` offsets the HLE requires (for D3D: `CDevice_*` fields). Each offset needs evidence from the
   disassembly.
4. Run `xbe_recomp`. It must finish without unresolved indirect-jump warnings in hot code.

Done when: `generated/` is produced and every function the runtime requires (`XDK_REQUIRE`) resolves.

## 3. Build (links)

1. Copy `sdk/templates/game` for the game layer: CMake, presets, `build.bat`, `release.bat`, `src/common/game_info.cpp`.
2. Name the image and executable in `CMakeLists.txt` (`add_xbe_image`) and `game_info.cpp`.
3. Linux: `sdk/harness/build.sh`. Windows: `build.bat` (VS 2022 C++ workload, clang, CMake, Ninja).

Done when: the harness binary and `<Title>.exe` + `<Title>.dll` link.

## 4. Boot

Run the harness on the extracted game. Each stop is one missing or wrong piece: an unimplemented kernel export, an XDK
function not found by signature, a structure offset, a file path. Fix one at a time and keep a log of each in
`docs/progress.md`. Useful switches: `XBE_PUSHDUMP`, `XBE_FMTDUMP` (push buffer methods), `XBE_DRAW_STACK=<texture data address>` (the guest code that drew it), F3 thread dumps on Windows.

Done when: the title runs its main loop without stopping.

## 5. Render

1. Compare harness reference frames (`REF=300`) with what the title should show. For each wrong frame use `DRAWDBG=1`
   and `TRACE` on the harness, and the F3 capture on Windows (`XBE_CAPTURE_DIR`), which lists every draw with its
   targets, textures, shaders and constants.
2. Typical gaps found so far: push buffers recorded while raw commands are issued, NV2A current vertex attributes,
   raw vertex arrays in precompiled push buffers, textures that alias part of a render target.
3. Check the D3D12 backend separately from the reference renderer: the reference writes into guest memory, so it
   hides render-target aliasing problems that the GPU backend shows.

Done when: logos, movies, menus and the first in-game scene match the console, on both backends.

## 6. Playable

1. Measure the title's pacing (frames per second in menus and play) in the harness log (`frames:` lines with
   `XBE_PERF=1`). Find what the simulation is tied to (vertical blank, a clock) before touching frame rates.
2. Verify input with a controlled A/B harness run: identical scripts, one with movement added; the views must differ.
3. Play through on Windows; log crashes with the guest stack the crash handler writes.
4. Expect races the console never showed. The Xbox has one CPU core and a priority scheduler; the recompiled title's
   threads run in parallel here and disc reads finish instantly. Boot the same script 8 or more times in the harness
   (it prints the fault address, thread and host backtrace on a crash). A crash that comes and goes is usually a
   worker finishing before the thread that queued the work has stored its result. Prove it by forcing a short delay
   at the suspected point (it should then crash every time), then fix it with a hook in `src/<game>/` that restores
   the console's ordering at that one site. Breakdown's case: `docs/known-issues.md`, the load completion race.

Done when: a person can play the first level start to end on Windows.

## 7. PC layer

- Game profile for the setup screen: title ID, accepted XBE hashes, required files and folders.
- Video settings through the shared overlay; only expose what works.
- Input mapping: reverse the title's pad handling first (`docs/input-plan.md` shows the method).
- Widescreen, higher frame rates and similar changes are title-specific hooks, each behind an option that defaults to
  the original behaviour.

## 8. Second-title checklist

Before calling the pipeline reusable for a title, confirm: no `sdk/` change mentions the title; its XDK build has a
verified `sdk/xdk/<build>` set; the harness boots it; `COMPATIBILITY.md` lists it with its milestone.
