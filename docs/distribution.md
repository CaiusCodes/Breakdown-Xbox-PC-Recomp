# Distribution: what a release contains, and why

## Where the game code comes from

The pipeline turns the XBE's x86 code into C++ and compiles it. That output is a translation of the game's
executable, so it is treated as derived from Namco's copyrighted code. Distributing it would be distributing the
game in another form. Whether that is permissible is a legal question this project does not assume an answer to,
so the design avoids it:

- **Development time**: the developer recompiles their own copy to work on the port. Generated code stays in
  `generated/`, which git ignores, and is never committed or uploaded.
- **Release**: contains no generated code. On the player's first launch, the executable recompiles the player's
  own `default.xbe` and links the game DLL on their PC (`sdk/runtime/app/game_code.cpp`), behind a progress window.
  It takes about a minute on a modern CPU (60 s for a full build on the user's Ryzen 7 7700X) and only runs again when
  the XBE or the release changes.

## What a release contains

| Item | Licence | Notes |
|---|---|---|
| `Breakdown.exe` (host runtime) | this project + the SDK's licence (see `sdk/LICENSE`) | no game code |
| Compiler: clang, lld (LLVM) | Apache 2.0 with LLVM exceptions | `licenses/LLVM-LICENSE.txt` |
| `xbe_recomp`, configs, XDK layouts and signatures | SDK licence | signatures are byte patterns of Microsoft's XDK libraries, as in the upstream SDK |
| Third-party libraries: SDL3, Dear ImGui, toml++, Zydis | zlib, MIT, MIT, MIT | `licenses/THIRD_PARTY.txt` |
| Visual C++ runtime DLLs | Microsoft redistributable terms | only beside the compiler, if the host is linked with the static runtime |

Never in a release: the XBE, game files, generated C++, the built game DLL, captures of game frames, saves.

## The player's copy

The setup screen imports the player's disc image or extracted files into `resources/game/`. The original image or
folder is never modified, and an import into a temporary folder replaces the previous one only once it is complete
and checked (title ID, release hash, required files). Players need their own legally obtained copy; the release
cannot run without it.
