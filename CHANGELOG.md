# Changelog

Item numbers refer to docs/progress.md, which has the full detail and the test evidence for each.

## v0.7 (2026-11-13)

The first public release. Player-facing notes: docs/releases/v0.7.md.

- Setup: Frame rate, Mouse look (on by default), Infinite health and Delete the compiler left the setup (all but the last are in F1); a Game saves row keeps saves and user data in resources\saves unless the player browses to another folder (71).
- F8 marks a bug while playing: a picture of the moment, the area, position and facing and the last few seconds of input go into logs\bugs and the log. F1 has a "What happened?" box; Report a problem zips both with the logs (70).
- The setup accepts a known mod-pack copy of Breakdown (USA): region-free, any media, title "Breakdown", and one code byte patched to skip the media check (0x1AD5D6). "Check my Breakdown copy.bat" (in the release) reports a copy's region, version, build date, fingerprints and the parts that differ from the supported release.
- Menu mouse: the highlight no longer flicks between items next to a greyed-out one (LOAD GAME without saves); clicks no longer get lost; ON, OFF and the arrows click as they look; the pause menu's own pages (options, game options, controller, adjust screen, sound) take the mouse too. The keyboard prompt icons are round grey buttons that fit where the game draws them (69).
- Mouse turning is direct while walking: the view turns exactly as far and as fast as the mouse moves, with no cap and no catching up (it used to go through the right stick, capped at about 257 degrees a second) (68).
- The setup accepts a Breakdown (USA) copy whose default.xbe header was patched by a dump or region tool (region-free, HDD-ready, re-signed), checked by the game code it holds; a copy whose code differs is still refused.
- Logs for remote testing. A release log now keeps warnings (at most 500 a session) and writes every line to disk at once, so a hard crash or a killed game still leaves it complete. It lists each controller plugged in with its USB ids and type, the graphics driver version, video memory and D3D12 feature level, and a lost GPU device with its reason (hung, reset, driver error). A crash logs the exception, its address as module+offset, the registers and the host call stack, then the dump's path, and a message box tells the player where the log is and to run "Make a problem report.bat", new in the release folder, which saves the report zip without the game running.
- F1 > Game > Level select (testing): New Game starts in any of the 22 areas, in story order, at its entrance (the test mode's `area` option). Not saved, off again at the next start.

- Problem reports and updates (67). F1 > Report a problem saves a zip on the Desktop with the logs, the newest crash dumps, settings.toml and an info.txt, shows it in Explorer and opens the issues page. F1 > Check for updates looks for a newer GitHub release and installs it through the setup, leaving the game, saves, settings and logs alone. The F1 panel shows the version faint in its bottom left corner. The log now keeps the last five sessions (breakdown.log to breakdown.4.log) and opens with the version and every display's mode and refresh rate; CrashDumps keeps the newest five.
- The title screen and main menu show the build number, small and faint in the bottom right corner, so screenshots and bug reports say which build they came from (66).
- The F1 menu is redesigned and simpler: a panel down the left of the screen in Breakdown's style (black with the icon's red, hexagon page markers, a faint honeycomb), four pages (Display, Graphics, Game, Controls) instead of one long list, each setting a short name and its control, and one line at the bottom that explains the setting under the mouse or selected with a pad. Clearer names (Window mode, Render resolution, Texture filtering, Texture detail, FPS limit, FPS counter, HUD position, Unlock all extras); key bindings listed movement first without pad button names. Segoe UI, sharp at any resolution. Window size is now Resolution; Render resolution offers 1x (original), 1.5x, 2x, 3x and Auto. Aspect ratio 16:9 no longer stretches the picture. LB and RB change the page on a controller. Frame timing in the log is now only in settings.toml.

## v0.4 (2026-11-03)

The first tagged checkpoint. A native Windows x64 static recompilation of Breakdown (Namco, original Xbox), built on TGP482/XboxXBE-Recomp. This repo holds source only: no game files, no generated code. Players need their own copy of the game, and the game DLL is built on their PC (docs/distribution.md).

### State of the port
- Boots, renders and plays on Windows. Play was tested from the opening into the first mission areas (26), and every one of the 21 areas loads and runs in the background test sweep.
- 30 fps by default, with 60, 120 and 144 fps options that keep cutscene timing (29, 34, 58).
- Pad, keyboard and mouse, rebindable; mouse look in play and in the menus (22, 31, 36, 44, 46, 63).
- Video options: render scale, true widescreen, aspect ratio, FXAA and SMAA, sharpening, texture sharpness (38-41).
- Extras: HUD at the screen edges in widescreen, 100% completion, skip intro videos, infinite health, game language (47-52).
- Portable package with icon and installer-style setup (17, 33).
- Test tools: level select and a background test mode that runs areas unattended in a corner window (53, 54, 57, 62).

### Since the last check-in
- The first mission room was too dark, with a dark floor and one lit patch. Shadow-map taps off the map counted as "in shadow"; they now read the border as the console does (64).
- The mouse can look up while walking (63).
- The title bar icon matches the taskbar: the small sizes now draw the same honeycomb.
- Distance fog reads the real depth, so there is no more solid teal up close in hill (61).
- The red screen after New Game is fixed (59).
- Light glows no longer show through walls, and the band across the top of 3D scenes is gone (56).
- The crash entering the annex (bettou) is fixed (55).
- Level select starts are fixed for hon_hon, labo1, park, axis and silo2 (62).

### Known open issues
- park3: a teal tint near the portal (parked).
- hon_hon: black chunks on the skyline seen from the roof. Those blocks load only as the hero walks on.
- docs/known-issues.md lists the rest.
