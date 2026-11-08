# Planned enhancement: keyboard and mouse controls

Status: **mouse look implemented (2026-11-01, see "Mouse look as built"); keys and mouse buttons rebindable per pad control (2026-11-02, see "Buttons as built"), not yet tested on Windows.** Requested by j on 2026-11-01. Implementation waits until the game boots
into gameplay and the existing controller inputs work correctly (Phase 5 rule: original behaviour first).

The current `src/common/keyboard_pad.cpp` is a *test aid* only (Enter START, Space A, arrows d-pad) so menus
can be reached without a pad. It is replaced by this scheme when it is built.

## Requested scheme (defaults, all rebindable)

| Action | Default | Xbox control (to verify) |
|---|---|---|
| Move | W A S D | left stick |
| Camera / aim | raw mouse | right stick |
| Left punch | Left mouse | TBD |
| Right punch | Right mouse | TBD |
| Left kick | Mouse 4 | TBD |
| Right kick | Mouse 5 | TBD |
| Interact | E | TBD |
| Guard | Shift | TBD |
| Evasive roll | Alt | TBD |
| Switch hands / weapon | Q | TBD |
| Reload | R | TBD |
| Target / lock-on | Middle mouse | TBD |
| Pause | Escape | START |

"TBD" entries are deliberately blank: no binding is claimed until it is verified against the original game.

## Before implementing (verification)

1. Recover the game's input path: XInputGetState callers, the per-frame pad snapshot, and the
   button/trigger to action table (names from the Xbox manual are not enough; the code is the reference).
2. Record for every action: which control(s), digital vs analog thresholds (triggers are analog 0-255 on Xbox),
   hold vs press, combos/chords (e.g. two buttons together), context (combat, guns, menus, vehicles/cutscenes),
   and whether the same button changes meaning by context.
3. Correct any default above that does not match the game's real action set (e.g. if guard or roll is a chord,
   or if punch/kick sides are not independent buttons) and note it in this file.
4. Measure stick response: dead zone, curve, max turn rate, so mouse look maps onto it without changing
   movement or combat timing.

## Design constraints

- Buttons and movement: inject at the controller level (synthesize the Xbox pad state the game already reads),
  so combat timing, combos, animations and movement stay the original code's.
- Mouse look: **direct camera hook, not stick emulation.** j's experience on the Perfect Dark (Xbox 360) port is
  that stick emulation is too coarse. Plan: find the camera/aim yaw and pitch update, add raw mouse deltas to the
  angles there (scaled by sensitivity), respecting the game's own pitch limits and any aim-assist/lock-on state.
  The right stick path stays intact for controllers.
- Real controller always works; keyboard/mouse merges with it.
- Settings in `settings.toml`: full rebinding (keys and mouse buttons), mouse sensitivity (X/Y), invert Y,
  and alternatives for mice without side buttons (kicks default to keys, e.g. F and G, when Mouse 4/5 are absent;
  user can rebind).
- Raw input (WM_INPUT) for mouse, cursor captured only while the game window has focus.

## Findings so far (from the game's code and data, 2026-11-01; not yet confirmed in play)

- The game polls the pad once per frame into a 16-bit button word: the 8 digital buttons, plus A B X Y Black
  White LT RT each counted as pressed above 30/255. It keeps held / just pressed / released per frame; sticks
  are kept at reduced precision (value / 128).
- Pause > CONTROLLER has Button type, Stick type A-D, Invert, Auto Lock-on and Vibration, and draws each
  layout: that screen is the authoritative source for the original mapping.
- Player moves are scripts testing buttons by number (e.g. "BTN13" for guard).
- Melee as found so far: a Punch chain (3 hits), a Kick chain (3 hits), Guard (stamina), a charged kick with a
  gauge. No separate left/right punch or kick inputs found yet (HighKickL, JumpUpperR look like animation
  variants). Lock-on exists, including next target.
- Also present: jump, crouch, grab/throw, grenades, reload, Look (inspect item in hand), use (buttons, doors,
  ladders, eating, drinking).

### Corrections to the requested defaults (provisional)

- Four independent left/right punch/kick actions: likely not how the game works. Provisional: Punch on left
  mouse, Kick on right mouse (hold to charge); Mouse 4/5 spare and bindable. Final only after a combat test
  shows whether hands are chosen by input or alternate automatically.
- Evasive roll (Alt): only found in enemy AI so far, not for the player. Dropped unless found.
- Switch hands / weapon (Q): not confirmed yet.
- Confirmed to exist: Reload (R), Interact (E), Guard (Shift), Lock-on (middle mouse), Pause (Esc).
- Added: Jump (Space), Crouch (C), Look/inspect (F), Throw (G), next lock-on target (mouse wheel),
  walk modifier (Ctrl), BACK (Tab).

### Order of work, once gameplay boots with a controller

1. Screenshot every layout on Pause > CONTROLLER.
2. Log which button bits the player scripts read.
3. Combat test: do hands alternate on their own?
4. Finalise bindings here.
5. Virtual pad merge, then rebinding/settings UI, then the direct camera hook for mouse look.

## Mouse look as built (src/game/mouse_look.cpp)

Settings in `settings.toml`: `mouse_look` (default true), `mouse_sensitivity` (percent, 100 = 0.04 degrees per
raw count), `mouse_invert_y`. Raw input (WM_INPUT); the cursor is held in the window from the first mouse movement
while the window is in front and the F1 menu is closed, and let go on alt-tab, minimise or F1.

**Why not a direct angle hook.** The plan above asked for one. The camera has no yaw or pitch angle in memory to
add to: the view is rebuilt each frame from matrices, and the turning is done by the game's scripts, which read the
right stick through natives (0x889F0 and siblings, value x 1/220). Writing the rebuilt matrices is undone the next
frame (tested). What made stick turning coarse is the controller code (0x53CA0), which cuts the stick to multiples
of 32 before storing it. The mouse writes the stored value after that cut, solving the measured response for the
angle asked, and carries what could not be turned this frame into the next:

- Yaw is continuous in the stored value (0.06 degrees per unit from 96 to the cap of 8.56 degrees per frame at
  220, a ramp from 72 to 96), so turning follows the mouse finely. Harness: 30 degrees asked over 30 frames gave
  31.2; a 90 degree flick in one frame gave 89.96 within 12 frames (0.4 s, the game's turn-rate cap).
- Pitch moves in the game's own fixed steps (1.17 to 10.37 degrees per frame by band), so small vertical movements
  land in 1.17 degree steps. Harness: 30 degrees asked gave 30.4. A positive stored value tilts the view down (fixed after the first Windows test, which found mouse up looking down).
- The first frame of a turn moves about 68% of the steady rate; this is modelled.
- A real pad's right stick wins over the mouse in the same frame.
- **The tables do not hold everywhere** (2026-11-02, after j said the mouse "doesn't quite feel natural"). Lying on
  the bed in the first room, any stored value past the dead zone turns the view at least about 1.5 degrees a frame
  (pitch 1.9), and the view only turns so far. The table model asked for 0.12 degrees and got 1.5 every frame, so
  slow movements spun the view about 12 times too fast and then turned it back. The pad has the same floor there.
  Since then the backlog is kept against what the camera really turned (its forward vector at 0x29BC50; yaw from
  x and z, pitch from y, which rises as the view tilts down), and the tables only choose the value to write:
  - below the game's smallest step (learned from the turns it makes, forgotten slowly) the mouse waits until it has
    asked for half a step, then writes the smallest value, so the view turns in the game's steps at the mouse's
    speed;
  - a turn past what was asked is paid off by further movement that way and never turned back; movement the other
    way starts afresh;
  - when a written value turns nothing two frames running (the view at its limit) the backlog is dropped;
  - 133 ms after the mouse stops, a leftover under half a step and any overshoot are dropped, so the view never
    moves by itself after the hand stops.

  Harness, on the bed at 30 fps (asked, then turned): yaw 0.12 degrees a frame for 120 frames, 14.4 then 15.2 (one
  step at the end, within 133 ms of the stop); pitch 0.32 a frame for 90 frames, 28.8 then 28.8; yaw 0.48 and pitch
  -0.24 together for 40 frames, 19.2 and -9.6 then 18.6 and -9.3; a 30 degree flick right, 30.3 in 8 frames;
  20 left and 10 down in one frame, 21.1 and 10.7; nothing moved after the mouse stopped. At 60 fps (BD_FPS60=1, the
  bed at frame 11000) the game's smallest step halves (yaw 0.73, pitch 0.95): yaw 0.12 a frame for 500 frames, 60
  then 60.1; pitch 0.32 a frame for 175 frames, 56 then 56.4; both then stopped at the bed's 60 degree limit.

  Walking (the next room, through the first door: scripts/pad_walk.txt, tests from frame 9300), at
  30 fps: the game's smallest yaw step there is about 0.11 degrees, so a slow mouse turns every frame; yaw 0.12 a frame
  for 120 frames, 14.4 then 14.4; pitch down 0.24 a frame for 40 frames, 9.6 then 9.3 (1.17 degree steps); yaw 0.8
  and pitch 2.4 a frame together for 40 frames, yaw 32 then 32.1 while pitch reached the game's limit of 90 (looking
  at the feet); a 30 degree flick, 30.1 in 5 frames. The view does not look up past level there (the pad's right
  stick does not either). Yaw is read from the camera's right row (0x29BC30), which stays level: the forward row's
  yaw is lost looking straight down. Where the
  tables hold (walking) the loop takes what the tables predict, so it behaves as before. Windows check pending.

- **Exact pitch while walking** (2026-11-02). The pitch is a whole-number angle (65536 a turn) in the player's view
  controller at player + 0x3A0, field +0x14 (found by write-watching it in the harness: written by 0x5C610, copied to
  +0x10 by 0x5C910). 0x5C610 adds a velocity (+0xF8) that the scripts accelerate (+0xFC) from the stick, which is
  what makes the 1.17 degree steps. While the player's controller is in its walking mode (+0x0C == 0; 3 on the bed)
  the mouse writes the smallest stick value (100) the way it moves, every frame it has anything to turn, so the
  scripts still decide whether the view may move that way; when they accelerate it, a hook on 0x5C610 replaces the
  step with the exact angle asked, inside the controller's limits (+0x108, +0x10C, and +-0x471C). When they do not,
  the backlog is dropped: in the first walking room they never let the view look up, by mouse or pad. The player's
  controller is the one whose owner stands nearest the camera (0x29BC60). Harness: pitch 0.12 a frame for 60
  frames, 7.2 then 7.2 in even 0.12 steps; with yaw 0.48 and pitch 0.24 for 40 frames, yaw 19.2 then 18.9, pitch 9.6
  then 9.6; the bed is unchanged (19.2 and -9.6 then 18.5 and -9.5 in the game's steps).

- **Exact yaw while walking** (2026-11-08, progress.md 68). The stick path capped a turn at about 8.5 degrees a game
  frame, so fast flicks lagged. The player's facing is a quaternion about the vertical axis at player + 0x10, which
  0x60D50 turns into the player's matrix; the 0x5C610 hook adds the mouse's yaw to it every walking step, any speed.

Open: the bed's 1.5 degree floor is the game's own (the pad turns no finer); the bed still uses the stick model.

## Buttons as built (2026-11-02, not yet tested on Windows)

The game's own layout, read in the harness from pause > Options > Controller Settings (Buttons type A, the
default; types B to D move the face-button actions around):

| Pad control | Action (type A) | Default key or button |
|---|---|---|
| Right trigger | Attack 1 | Left mouse |
| Left trigger | Attack 2 | Right mouse |
| A | Lock-on | Middle mouse, Enter (menus confirm with A) |
| B | Cancel | Backspace |
| X | Access | E |
| Y | Change weapon | Q |
| Black | Jump | Space |
| White | Grenade | G |
| Left stick click | Guard | Left Shift |
| Right stick click | Crouch | C, Left Ctrl |
| D-pad | Change weapon (menus: move) | arrow keys; wheel up and down |
| Start | Pause | Escape |
| Back | (not labelled) | Tab |
| Left stick | Move | W A S D |
| Right stick | Look | mouse; I J K L |

`src/common/keyboard_pad.cpp` binds up to two keys or mouse buttons to each pad control and merges them with a real
pad on port 1, so every action keeps the game's own timing. F1 > Controls > Keys and mouse buttons: click a binding
and press a key or mouse button (5 s to cancel), right-click to clear, and a reset button. F1 to F3 cannot be bound.
Saved in settings.toml as `[bindings]`, by control (`a`, `right_trigger`, `move_forward`, ...), each an array of
key names (`"W"`, `"Mouse1"`, `"LShift"`). The pause menu also has Turn Speed 1-5 (default 3), Auto Targeting,
Auto Center and Captions under Game Options; mouse look was measured at the default turn speed.

Changed from the requested scheme: no separate left/right punch and kick (the game has Attack 1 and Attack 2), no
evasive roll, and Mouse 4/5 are left free. The wheel is d-pad up and down (each notch an 80 ms press), which moves
through the game's menus and changes weapon in play.
The controller opens the F1 menu with Back held and Start pressed. A walk modifier is not built (the keys give full stick).

## Mouse in the game's menus (2026-11-03, src/game/menu_mouse.cpp; harness only, Windows check pending)

Pointing at an item highlights it, a left click selects it, a left click on a value (turn speed, on/off, volume and
brightness bars) steps it left or right by which half of the value was clicked, a right click is B (back) on any front
end or pause screen, and a click on the title screen is START. While the title, the front end menus or the pause
menu run, the cursor is shown and free, mouse look and the mouse buttons' bindings rest; they come back a quarter of a
second after the menu closes.

How: each menu module reads its input once a frame through 0x113610 into a block (+0x40 held, +0x44 pressed, +0x48
released, +0x4C pressed or repeating; bits 1 up, 2 down, 4 left, 8 right, 0x10 START, 0x20 BACK, 0x100 A, 0x200 B).
The front end uses block 0x3EA530, the pause menu 0x3EA6B0. The menu waiting for input is a state function called
each frame; the hooked ones add one up or down a frame to the block until their highlighted item is the one under
the pointer, then A or left/right for a click, so the game's own highlight, sounds and rules apply (greyed items such
as LOAD GAME are skipped by the game; the mouse then stops trying). Nothing is sent while the mouse is still.

| Screen | Idle state | Highlighted item | Rows (y on 640x480) |
|---|---|---|---|
| Title (click = START, as a pad press) | 0x11CC70 | | |
| Main menu | 0x11C4C0 | byte 0x3EA594 | 179 216 253 290 |
| New game (difficulty) | 0x119BA0 | 0x3EA595 | 179 216 253 290 |
| Options | 0x11C140 | 0x3EA597 | 141 179 216 253 |
| Game options (values rows 0-3) | 0x11AD70 | 0x3EA598 | 179 216 253 290 327 |
| Controller settings (values 0-3) | 0x119F30 | 0x3EA59B | 140 177 214 251 324 |
| Adjust screen (values 0-1) | 0x11A700 | 0x3EA59A | 179 216 290 |
| Sound settings (values 0-2) | 0x11A450 | 0x3EA599 | 179 216 253 327 |
| Extras | 0x11A960 | 0x3EA59C | 179 216 253 |
| Pause | 0x127090 | object + 0x70 | 125 153 181 209 237 265 |

Not pointed at yet (keyboard, wheel and right click work there): Load Game, the pause menu's inventory, options and
confirmations, Gallery and Music Player. Harness test: `MENUPTR="frame:x,y[,L|R] ..."` moves the pointer (game
coordinates) and clicks at those frames.

## Keyboard and mouse button prompts

With no controller plugged in, the A and B prompt icons in the front end and the pause menu are redrawn as the key
bound to A and B in F1 > Controls (Enter and Backspace by default), or a mouse with the bound button lit when only a
mouse button is bound. They change back to the Xbox buttons a quarter second after a controller is plugged in.
src/game/prompt_icons.cpp draws them with GDI at 8x the console texture (64x32 DXT5, A left, B right; keys
0x8e7a4ccba9f7a60b front end, 0xd58f79063ede2223 pause) and hands them to the renderer through
gpu::texturedumper::Provide, an SDK patch that works with or without a texture pack. Other prompts (X, Y, triggers in
play) are not changed yet.
