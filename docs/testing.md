# Testing in the background

Breakdown.exe has a test mode for checking areas without taking over the PC. A test run plays the game by itself in a
small window in the bottom-right corner of the screen:

- The window never takes the focus and starts behind other windows. Typing and clicking stay with whatever you are
  doing.
- No keyboard, mouse or controller input reaches the game. Pad 1 plays the presses written in the test file; the other
  ports are unplugged.
- The sound is muted and controllers never rumble.
- The display mode is never changed. The F1 menu is off.
- Settings are the defaults and are never saved, and the run has its own console hard disk (`hdd` in its output
  folder), so your settings and saves are untouched.
- The game runs at below normal priority.
- The run saves pictures and a `result.txt`, then closes itself. If no frame comes for 60 seconds (`stuck`), it writes
  the result and ends.

A release must have imported the game once (its installer); a test run never opens the installer and ends at once with
"not set up" instead. Game code that is missing or out of date (after an update or a rebuild) is built by the test run
itself, without a window, at below normal priority, before the game starts. No message box ever opens: a failure ends
the run with its reason in `result.txt`.

## Running one test

```
Breakdown.exe --test tests\look_around.txt --test-set area=plant
```

`--test-set key=value` sets an option over the file's own; it can be given any number of times. The output goes to
`resources\tests\<test>-<area>-<date>-<time>\` (or `tests\` beside the logs in the development layout) unless `out` is
set:

- `pictures\frame_NNNNNN.png`: the frames the file asked for, at the render resolution, after anti-aliasing and
  sharpening but before the game's gamma ramp and F1 > Graphics > Brightness, so they look brighter than the window
  (labo2 standing still: mean 76 in the picture, 43.5 on screen, at any frame rate). A `screen` picture is the window
  as the player sees it.
- `result.txt`: the test, its options, frames presented, pictures saved, and how it ended (`finished`, `crashed`,
  `stuck`, `closed before the end`, `not set up`, or why the game could not start).
- The run's log (`breakdown-test.log`) and a crash dump if it crashed.
- `hdd\`: the run's own console hard disk.

## Every area: tests\sweep.ps1

```
powershell -ExecutionPolicy Bypass -File tests\sweep.ps1
powershell -ExecutionPolicy Bypass -File tests\sweep.ps1 -Areas bettou,plant
powershell -ExecutionPolicy Bypass -File tests\sweep.ps1 -Gpu low-power
```

The sweep runs `look_around.txt` once per area, one area after another, into `resources\tests\sweep-<date>-<time>\<area>`,
and writes `summary.txt` with each area's ending, picture count and time. `-Exe` points at another build (default
`out\build\release\Breakdown.exe`). `-Gpu low-power` uses the integrated graphics on a PC that has them, which leaves
the fast GPU free.

## The test file

```
# comment
area plant          # an option: key value
shots 1900 100 2700 # pictures at frame 1900 and every 100 frames up to 2700
1070 A 6            # a press: frame, buttons, frames held (default 1)
1920 RSR 15
```

Frames count the frames the game presented since boot (about 60 a second). Buttons are the harness pad script's names
(`sdk/harness/pad_script.cpp`): `A B X Y BLACK WHITE START BACK UP DOWN LEFT RIGHT LT RT LSB RSB`, the sticks as `LS LSD
LSL LSR` and `RS RSD RSL RSR` (up, down, left, right at full tilt; in a test file `LS:40` tilts it 40 percent of the
way), joined with `+` to press together.

Options the runtime reads:

| Option | Meaning |
|---|---|
| `quit F` | Close at frame F (default 3000). |
| `shots F N [U]` | A picture at frame F and every N frames after, up to frame U. |
| `shot F` | One picture at frame F (any number of lines). |
| `out folder` | Where everything goes. |
| `gpu low-power` | The integrated graphics. |
| `stuck S` | Give up when no frame came for S seconds (default 60; 240 more before the first frame). |
| `capture F` | The F3 frame capture of frame F (every draw with its targets, textures, shaders and constants), into the folder `XBE_CAPTURE_DIR` names; it must be set for the run. |
| `render_scale`, `anisotropic_filtering`, `anti_aliasing`, `sharpening`, `texture_detail`, `aspect_ratio` | The picture options, as `settings.toml` names them, to compare them (`--test-set sharpening=12`); every other setting stays at its default. `aspect_ratio 2` (16:9) suits a 16:9 `window`; `1` takes the shape of the display, not the window. |
| `window WxH` | The window's inside size (default 480x360), still in the corner and behind other windows. |
| `screen F[,F...]` | A picture of the whole window at those frames (`pictures\screen_NNNNNN.png`): what the player sees, F1 menu included, at the window's size. |
| `menu F:P[,F:P...]` | Opens the F1 menu on page P (0 Display, 1 Graphics, 2 Gameplay, 3 Controls, 4 Speedrun, 5 Textures, 6 Camera; 2026-12-27) at frame F; P -1 closes it. With `screen`, for pictures of the menu (the README's were taken so). |
| `pad_hook 1` | The test file's pad goes through the game's own pad hook (`KeyboardPad`), as a real controller does: its buttons as bound in F1 > Controls, and its use noted for the prompts. Without it the file's presses reach the game untouched. |

Options Breakdown reads (`src/common/game_info.cpp`):

| Option | Meaning |
|---|---|
| `area name` | New Game starts in this area (level select, below). `opening` or none: the normal start. |
| `spot x,y,z[,turn[,block]]` | The spot in the area, the turn in degrees, the first block's letter. Default: found from the area's event data. |
| `skip_intro 1` | Skip the intro movies (default on; `0` keeps them). |
| `infinite_health 1` | The hero never dies. |
| `completion_100 1` | The 100% completion extras. |
| `frame_rate 2` | Play at 120 fps (0 30, 1 60, 2 120, 3 144; the default is 0). |
| `mouse dx,dy,from,to[;...]` | Mouse counts fed each frame from frame from to before frame to (a test run otherwise ignores the mouse); `mouse_log 1` logs each frame's pitch, what the mouse wrote and the view controller's step; `pitch_probe down,up` sets the walking probe values; `watch off,len,from,to` (hex offset and length from the player object) records every host code address that writes there in those frames, with guest return addresses, logged at frame to: the generated function is the nearest `__imp__sub_` export of Breakdown.dll at or below the logged offset (`dumpbin /exports`) (`src/game/mouse_look.cpp`; `tests\mouse_yaw.txt` turns and logs the yaw each frame). |
| `menuptr frame:x,y[,L|R];...` | The menu mouse: moves the pointer (the game's 640x480) and clicks left or right at those frames (`src/game/menu_mouse.cpp`; `tests\menu_mouse.txt` the front end, `tests\pause_mouse.txt` the pause menu, `tests\menus.txt` pictures of every options page). `prompt_icons 1` shows the keyboard prompt icons instead of the console's, `prompt_icons 2` the controller's as bound (with `controller_bindings` and `controller_icons`; a test run otherwise keeps the console's); `key_bindings control=Key,...` and `controller_bindings control=button,...` bind as F1 > Controls would (the control and button names `settings.toml` uses in `[bindings]` and `[controller]`, e.g. `key_bindings x=Space` or `controller_bindings a=x,right_trigger=black`: the A control on the X button, Attack 1 on Black, RB on a modern pad; a binding swaps with the control that had it); `controller_icons N` picks the controller's icons (0 automatic, 1 original Xbox, 2 Xbox, 3 PlayStation, 4 Nintendo, 5 Steam Deck) and `button_prompts N` the prompts' device (0 the one used last, 1 keyboard and mouse, 2 controller); `dump_textures 1` dumps the game's textures into `textures\dumps` beside the executable; `dump_all_textures F` (with `dump_textures 1`) also dumps, at frame F, every 2D texture whose header is in guest memory, drawn or not (a P8 one with the palette header nearest its own); `bug_mark F[,F...]` presses F8 (a bug mark, into the run's `bugs` folder) at those frames. `no_clip 1` turns no clipping on, `no_clip_until F` off again at frame F. `all_key_items 1` turns F1 > Cheats > All items and weapons on; `unlimited_ammo 1` turns Unlimited ammo on; `infinite_energy 1` turns Infinite energy on; `give_weapons 1` gives every weapon at its slot once the hero walks (and logs each one's ammunition); `old_cheat_weapons 1` gives them as v0.8.2's cheat did (launcher at slot 6, laser at 4; repaired at once, GitHub issue #7); `weapon_log 1` logs the weapon list (slots, ids, magazine, chamber and spare) each time it changes; `all_key_items_until F` turns the test's All items and weapons off at frame F; `no_clip_goto x,y,z[;x,y,z...]` flies the hero (with `no_clip 1`) straight through those points, e.g. shaft's launchers `421,-330,-10;533,-272,-731` with `no_clip_until 2150` (`tests\weapon_slots.txt`, GitHub issue #7); `give_items 0x86,0x229,130-139` gives those item ids once the hero walks, into the key item list (or the list `give_list 5634`, hex offset from the player: the weapons), to read their names off the pause INVENTORY page. `mem_dump F[,F...]` writes guest memory (0 to 64 MB) at those frames into the run's folder as mem-F.bin. `native_log from,to` logs every script native call in those frames (each with its native's address, the arguments it reads and what it returns; tens of thousands of lines a frame with every character's script, so keep the range short). Overnight audit (2026-12-06): `speedrun_timer 1` shows the speedrun timer (`src/game/speedrun_timer.cpp`; its pictures need window grabs, as test pictures are taken before ImGui) and `speedrun_timing 1` times it in real time, and `speedrun_size N` (0 small, the default, 1 medium, 2 large), `speedrun_split_rows N` (areas listed, 0 none, default 5), `speedrun_split_times 1` (each area's time alone) and `speedrun_compare N` (0 personal best, 1 best areas, 2 nothing) set its F1 > Speedrun options; a test run keeps its best times and run history in its `out` folder (none without one). `speedrun_end F` stops the run at frame F as the ending movie would; `speedrun_pick N` opens the Nth newest finished run on F1 > Speedrun (page 4) and `menu_scroll F` scrolls that page to its foot from frame F.`pose_log MS` logs game time, wall time, frame, the frame's dt and the hero's position, yaw and pitch every MS of game time (`no hero` while none walks), to compare speeds between frame rates; `fps N` (60 to 1000) runs fast pacing at N fps instead of a menu rate, and `vsync 0` turns vsync off so rates above the display's are real; `field_of_view 90`, `brightness 150` and `glow_strength 0` set those options (`gun_smoke 0`, 2026-12-08, turns the gun smoke off); `upscaling 1` sets F1 > Graphics > Upscaling to FSR 1, and `picture_at F:key=N[;F:key=N...]` sets `upscaling`, `sharpening` (0 to 20) or `anti_aliasing` (0 to 2) at frame F (2026-12-20): before and after pictures of one paused photo mode frame, as separate runs differ in camera timing; `watch_abs addr,len,from,to` (hex guest address) logs which code wrote those bytes between test frames from and to, with guest return addresses; `peek ptr,off,count,every` logs count dwords (hex) at [ptr]+off every that many frames. The New Game loading screen waits for a button press once the area is in (0x118F0 from the loader at 0x11F70), so at a high `fps` keep pressing A for a few seconds after the last menu press or the run seems stuck there. |

Frames in a test file count presented frames, and only play runs at the chosen frame rate: menus, the title and the
loading screen stay at 60. So a test made for 30 fps can't be moved to 120 or 240 fps by multiplying all its frame
numbers: the area starts at about the same frame as before (labo2: about 1725 at 60 fps, 2545 at 120, 5070 at 240),
and only frames after that come faster. Scale only the frames after the area is in, or time pictures from its start.
(2026-12-15: 120 and 240 fps pictures looked much darker than 30 and 60 fps ones for exactly this reason. labo2 opens
with a white flash that fades out over its first 12 seconds; the 60 fps pictures caught the fade and the 120 and 240
fps ones the normal look after it. Pictures every half second at 30, 60, 120 and 240 fps showed the same fade speed in
seconds and the same settled brightness at every rate: no frame-rate dependent lighting, glow or fade.)

## Level select

`area` makes New Game start in another area instead of the hospital. The areas, in story order: `opening hon_under
bettou hon_hon plant labo1 labo2 shaft kyodo1 gesui tunnel2 park hill silo future future2 park2 hill2 silo2 axis park3
ending` (the game's own table at 0x2439D8).

All areas share one world coordinate system, and the game loads an area's blocks as the hero walks through trigger
volumes. The level select (`src/game/level_select.cpp`) finds where the hero would arrive from the area before: where the
doorway in another area's event data moves the hero (a lift or a scripted move), else the nearest walk point to that doorway
or to the area's first trigger. It puts the hero there standing, so the hero does not fall out of the world. The spot is a guess
from the event data: the story's state (doors, enemies, items already met) is the New Game state, so an area can look
emptier or different than when reached in play. Glitches seen this way are worth checking against a real playthrough
before calling them a bug.

## Camera comfort tests

F1 > Camera > Comfort (`src/game/camera_comfort.cpp`, progress entry 151) has the test options `head_bob N`
(percent), `combat_camera N`, `interaction_camera N` and `camera_shake N` (0 Original, 1 Reduced, 2 Off),
`lock_on_turn N` (0 Original, 1 Smooth) and `centre_dot 1` (the dot is drawn by the overlay, so it shows only in `screen`
pictures, not `shots`; `menu 1470:0` with `menu_scroll 1480` and `screen` takes the page with all its rows).
`cam_log from,to` logs the hero's view each frame in those frames (`camlog f=...`: view mode, movement mode, move id, the
view as shown, `vpos vr vu vb`, and as the game built it, `gpos gr gu gb`, in the player's own space; `cr cu cb cp` the
renderer's camera, which keeps the game's own; `kind` 1 an attack, 2 an interaction; `w` how much of the steadied view
is shown; `shaken` 1 when the camera shake was taken out of that frame, `raw` the game's forward before that; `hp` the
hero's health, `lock` his lock). With `cam_log`, `camdraw f=...` lines give the forward the render drew against the
game's own, in the world, each frame (`ease` the lock-on turn's easing, 1 just after a lock): count frame-to-frame steps
over half a degree to measure shake and turn speed. These lines say what the code asked to draw, not what the picture shows: check the pictures too (2026-12-17: the first version logged a steady view while the picture still shook, as the slot was put back before the draws read it). The way used: the background's shift between consecutive `shots` pictures, by normalised correlation on the green channel (the hurt flash is red) in two patches the soldier never covers, counted only where both patches agree. `cam_hp F` keeps
the hero alive from frame F without stopping hits (Infinite health skips them, and their shake with them), and
`cam_blur F blur,zoom,alpha` holds the drugged-burger screen blur (`10,1,0`) or zoom blur (`0,0.9,0.6`) from frame F
anywhere. Being shot at: GAME 05 (j's saves, title 270 START, 770 START, RIGHT x4, A, UP, A), `infinite_health 0`,
`cam_hp 1300`, `cam_pin 1300 414,-1580 2` (the soldier, who fires every few frames); lock-on: `infinite_health 1`,
`cam_pin 1300 420.6,-1563.9 2` (60 degrees to the left at 20 units) and `1700 A 4`. `cam_chars F` lists the characters near the hero every 90 frames from frame F (friend or foe as the game's
targeting sees them) and `cam_pin F x,z [i]` holds the first hostile one (or character i) at that spot from frame F, to
punch something. `cam_head from,to,turn` turns the hero's head (65536 a turn) in those frames, with Mouse look off.
Test pads need `pad_hook 1`, as the attack and Access buttons are read from the pad as the game saw it. The opening's
routes (`area hon_under`): walking `1900 LS:45 200` from the level-select spot; punches `1880 RSR 20` then `RT` or `LT`
presses; the vest `teleport 2000:1947.1,240,-2230,94` and X at 2100, 2140 and 2180; the burger
`teleport 2000:1931.2,240,-2208.6,115;2010:1939,240,-2212,105;2020:1947.2,240,-2215.8,85` and the same X presses (the
bed, the soldiers' attack and Alex's scene follow by themselves until about frame 3300). Eating waits up to four
seconds between bites for Access: a run whose X at 2180 lands early (frame timing varies a little from run to run)
shows that pause at any setting, so compare eating times only between runs without it.

## Modern Combat tests

F1 > Gameplay > Combat style (`src/game/modern_combat.cpp`, progress entry 152) has the test options `modern_combat 1`,
`aim_assist N` (percent), `lock_on_hold 1` and `crosshair 0` or `1` (the crosshair is drawn by the overlay, so it shows
only in `screen` pictures, not `shots`). `combat_log 1` logs, every 30 frames (`combat_log_every from,to`: each frame in
those frames), the hero (spot, move id, weapon slot, locked, target, the view's forward), his body's facing and each
hostile character (spot, distance, degrees off the screen's centre, health, move id); and as they happen, each shot
(`SHOT modern`: slot, kind, speed, life, the point aimed at and whether it is on an enemy or the aim assist's, the
angles before and after, the spread drawn; `SHOT original` in Original), each first-target choice (every candidate with
its distance, angle and the line of sight result), the lock button's check of each candidate, `switch left` or `right`,
`lock let go (why)` and `lock 0 -> 1`. Test aids: `combat_pin F x,z x,z ...[|F2 x,z ...]` holds the hostile characters (in
the game's order) at those spots from frame F; `combat_probe F` logs how far the first wall is every 15 degrees around
the camera at frame F; `no_clip_spot x,y,z` (cheats.cpp, with `no_clip_from F`) puts the hero at a spot and holds him
there. Hits knock the view, so give the hero `infinite_health 1` (hits are then left out) or pin enemies out of reach.

Fights used (j's saves copied into the run's `hdd`; title presses `270 START`, `770 START`, `RIGHT` once per slot
past the first from frame 1000 every 60 frames, `1350 A`, `1550 UP`, `1650 A`): GAME 05
(hon_under_F): `no_clip_from 1700`, `no_clip_spot 468,240,-1470`; the game's first hostile character there is Alex
(health 400, never accepted by the lock button), the second the soldier (health 19, hurt by every gun). GAME 06 (bettou
7F save station): `1900 LS 50` walks into the room, `no_clip_from 1990`, `no_clip_spot -1462,240,-2106`; two T'lan clones
(health 56, hurt only by the anti-T'lan laser), both lockable once pinned in front within the lock's reach of 35 units,
for example `combat_pin 2000 -1460.2,-2131.9 -1445.2,-2130.9` (one 8 degrees left, one 22 right). With
`give_weapons 1` (All items and weapons) Y once takes the handgun, twice the sub-machine gun, three times the rocket
launcher and four times the anti-T'lan laser; the first Y after a save loads must come at frame 1780 or later. The laser
fires on the second trigger pull (`RT 40` twice). Higher frame rates: `frame_rate N` with the frame numbers up to the
save's load doubled and later ones times the rate over 30, plus 600 frames of slack for the load.

## The look-around test

`tests\look_around.txt` presses through the title (Start, then A through New Game and the difficulty), takes a picture
once the area is up, turns the camera right in steps with a picture each, walks forward, and turns again. Each area takes
about a minute and a half, so all 21 take about half an hour.

## Updates and problem reports without the menu

F1 > Check for updates and F1 > Report a problem (`sdk/runtime/app/update.cpp`, `report.cpp`) have switches that run
them with no window and exit, logging into `breakdown-update.log` (the player's `breakdown.log` is not rotated):

```
Breakdown.exe --check-updates
Breakdown.exe --check-updates --install-update
Breakdown.exe --save-report
```

- `--check-updates` checks the version comparison against a fixed list, then the latest release, and exits with 0 (up to
  date, or no releases: a 404, as while the repository is private), 10 (a newer release), or 1 (failed, the reason in
  the log).
- `--install-update` (portable releases only) also installs a newer release: download, unpack, Breakdown.exe renamed
  Breakdown.old.exe and the new one copied in, but the new one is not started (that opens the setup window). Exit 20
  when installed. The next start removes Breakdown.old.exe and `resources\runtime\update`.
- `BREAKDOWN_UPDATE_URL` replaces the GitHub API address, so a local server can stand in for a release: a folder with
  `releases\latest` (JSON with `tag_name` and an asset `browser_download_url` ending in `/Breakdown-Windows-x64.zip` or `/Breakdown.zip`) and the zip,
  served with `python -m http.server 8765`, and `BREAKDOWN_UPDATE_URL=http://127.0.0.1:8765/releases/latest`.
- `--save-report` writes the report zip without opening Explorer or the browser; `BREAKDOWN_REPORT_DIR` puts it
  somewhere other than the Desktop.

## RenderDoc captures: tests\renderdoc_capture.ps1

RenderDoc (the portable zip from renderdoc.org, unpacked to `out\tools\renderdoc`, not committed) records every D3D12
call of a frame with all its vertex and constant buffers, pixel history and shader debugging: what the F3 capture
cannot show (it lists the console's states and the first four vertices of a draw). The script starts a background test
under RenderDoc, and the test option `renderdoc_capture F[,F...]` asks RenderDoc for those frames (the same frame as
`capture F`, so both can be taken together):

```
powershell -ExecutionPolicy Bypass -File tests\renderdoc_capture.ps1 -Test tests\look_around.txt -Out <folder> -Set "area=bettou","renderdoc_capture=1900"
```

The captures go to `<folder>\rdoc`. Open one in `out\tools\renderdoc\qrenderdoc.exe`, or turn it into XML with
`out\tools\renderdoc\renderdoccmd.exe convert -f <capture>.rdc -o <capture>.zip.xml`. Without RenderDoc loaded the
option does nothing.

## Performance: tests\perf.ps1, XBE_PERF and XBE_PROFILE

`tests\perf.ps1` runs `tests\perf.txt` (a new game in one area at 60 fps: stand, turn, walk) in the background test
mode once per area, with `XBE_PERF=1`, and sums up the last 34 s of play in `<Out>\<Name>\summary.txt`: CPU use
(cores busy, from the process's times) and the busiest threads by name, fps, the renderer's host time a frame, draws,
the title thread's work a frame, the 1% low and frame time spread of the presents, frames 1.5 times the median or
longer, and the last memory line.

```
powershell -ExecutionPolicy Bypass -File tests\perf.ps1 -Name before -Areas hon_under,gesui,park2 -Repeat 2
powershell -ExecutionPolicy Bypass -File tests\perf.ps1 -Name hi -Exe <other build>\Breakdown.exe -Set "render_scale=3","window=1280x720"
```

The runs play at below normal priority, so other heavy work on the PC (builds, other games) shows up as long frames:
compare medians, run each build more than once and interleave them.

What `XBE_PERF=1` adds to the log (all of it off without the variable; the counters it reads are kept anyway):

| Line | Every | What |
|---|---|---|
| `perf: N fps ... host` | second | the renderer thread's time a frame by part (draw, bind, clear, copy, present) |
| `perf: gpu` | second | the GPU's time a frame (timestamp queries around each command list) and cube maps copied from render targets |
| `perf: per frame` | second | draws, vertices, uploads, texture checks and uploads, shaders and pipelines built |
| `perf: frame times` | 10 s | the renderer's presents: average, 1% and 0.1% lows, median, p99, max, spread, frames 1.5 times the median |
| `perf: memory` | 600 frames | working set, private bytes, video memory used and its budget, textures, targets, pipelines, shaders |
| `title thread:` / `title thread HLE:` | 10 s | the title thread's work a frame, its p95 and max, and the HLE calls that took the most |
| `frames:` | 10 s | the title's frames (its Present calls): 1% low, p99, jitter |
| `perf: long frame` | each | a frame over the limit, with what was built in it |

`XBE_PROFILE=1` (Windows) samples the title, render and other named host threads every millisecond and logs, every
`XBE_PROFILE_SECONDS` (10), each thread's share of time running and its busiest functions, by own time and with what
they call (`XBE_PROFILE_TOP`, 15). `XBE_PROFILE=lines` names the call sites by file and line. Recompiled code shows as
`sub_XXXXXXXX` (its guest address).
