# Roadmap

Ordered by what blocks a person playing the game. Each item ends at a measurable check.

## Now: Breakdown playable on Windows

1. Done: first 3D scene on D3D12 (render target read at an offset), verified on the user's PC.
2. Done: memory growth during play (push buffer captures never reused), flat on Windows over 3.5 minutes; check a
   30-minute session.
3. Play the first level on Windows from start to end; fix each crash or wrong frame.
4. Rendering artefacts seen in the harness (dithered panels, large translucent grey polygons, black disc in the
   overhead shot): find each with a frame capture and compare with console footage.

## Next: PC release basics

1. Setup screen in the executable: choose or drop a disc image or folder, validate, import with progress, launch.
2. Release layout `Breakdown/Breakdown.exe` + `resources/{game,settings,saves,logs,runtime}` + `README.txt` +
   `licenses/`; host built with the static C runtime so the root holds one executable.
3. Frame pacing on 60, 59.94, 120, 144 Hz displays, with and without VRR: measure 1% lows and stalls with the
   diagnostics overlay, keep the display-locked vertical blank only where it measures better.
4. Settings menu reachable with a controller (Back + Start), not only F1.

## Then: enhancements (each off by default unless it changes nothing the player can notice)

1. Keyboard and mouse: reverse the game's action mapping, then map keys at the pad level and the mouse to a camera
   hook (docs/input-plan.md), with rebinding in the settings menu.
2. Widescreen 16:9 and 21:9: projection hook plus HUD, menu and cutscene placement; verify each screen. Built (progress.md 41), harness-verified to the first room; Windows (progress.md 42): 3D, movies and menus right, the HUD fix and the width-based Auto render scale awaiting a re-test; the rest of the game pending.
3. Anti-aliasing (MSAA with resolves before the title reads its targets) and FSR upscaling; measure the cost.
4. Higher frame rates only if the simulation can be decoupled from the vertical blank without changing timing.

## Framework

1. Second title: profile one of Blinx, Blinx 2, MechAssault or MechAssault 2 (PORTING_GUIDE.md steps 1 to 4) to prove
   the shared layers carry no Breakdown assumptions.
2. Game profiles as data: move title ID, accepted releases and required files from code into a profile file the
   setup screen reads.
3. Upstream the general SDK fixes (push buffer recording, current vertex attributes, raw vertex arrays, offset
   render-target textures, capture reuse) to TGP482/XboxXBE-Recomp, with the user's agreement.
