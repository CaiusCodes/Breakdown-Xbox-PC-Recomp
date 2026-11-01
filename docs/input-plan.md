# Planned enhancement: keyboard and mouse controls

Status: **planned, not started.** Requested by j on 2026-11-01. Implementation waits until the game boots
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
