# Keyboard and mouse: bindings, layout, mouse speed

Owner decision 2026-10-27: full keyboard and mouse support with rebinding, on a separate launcher
page; fix the mouse camera feeling too slow (player feedback). Two-step plan for the mouse:
retune the stick emulation first, then a time-boxed spike on direct camera control.

## How input reaches the game

The game reads a DualShock 4 (`scePadReadState`, `src/runtime_pad.c`). Gamepads are polled by
SDL in bb-probe; the window, its keyboard and the mouse are in bbgpu-host, which publishes them
in the shared block (`host/bbgpu_shared.h`: `keys[512]`, `mouse_vx/vy`, `mouse_buttons`,
`mouse_captured`, `mouse_wheel_up/down`). Keyboard and mouse add to the gamepad's state.

## Bindings (done, branch `input-bindings`)

- **Actions** = pad inputs, labelled for Bloodborne: movement (4 directions + walk), camera
  (4 directions), Cross, Circle, Square, Triangle, R1, R2, L1, L2, R3, L3, d-pad (4), Options,
  touchpad left/right. `src/runtime_bindings.c` and `launcher/Model/Bindings.swift` list the same
  actions, ini keys and defaults; `tests/test_pad.c` checks they match.
- **Storage:** `bbport.ini` `bind_<action>=Name,Name` (up to 4). Names are SDL scancode names
  (key positions: other layouts keep the shape; the launcher shows the printed label via
  `UCKeyTranslate`) or `Mouse Left/Right/Middle/Back/Forward`, `Wheel Up/Down`. Absent key =
  default, empty = unbound. The launcher writes only changed actions. Cmd is reserved.
  The in-game menu's Save keeps these keys (not owned).
- **Defaults = the 0.5.9 layout** plus Left Alt = walk (movement keys at half deflection).
- `camera_keys_dpad` (default 1): while the mouse has the camera, keys bound to the camera press
  the d-pad (the 0.5.7 arrow-key behaviour, now for whatever keys are bound there).
- **Wheel:** the host counts whole steps (physical direction, trackpad fractions accumulated);
  the game turns each step into a 50 ms press + 50 ms release, at most 8 queued.
- Mouse buttons and the wheel reach the game only while the window holds the cursor (Mouse
  camera on, after a click), as before.
- **Launcher:** third page "Controls" (the page switcher is not a TabView, #47): Mouse
  (camera, sensitivity 0.1–10, vertical speed 0.25–4×, invert), Keyboard (camera keys as d-pad),
  then the bindings by group with two slots (a third/fourth appears when used), a capture sheet
  (any key incl. Esc/Return, mouse buttons and wheel in its box; Clear, Cancel), a warning when
  one input drives several actions, Reset to Defaults. Bindings apply at the next start.

## Mouse speed

Why it feels slow: the mouse emulates the right stick. Speed over the last 33 ms → deflection,
full at 650 points/s (`MOUSE_FULL_SPEED`), never below 24 (dead zone). Above that, faster mouse
movement changes nothing: the camera's top speed is the game's full-stick turn rate. Sensitivity
only reaches the ceiling sooner. The game's own Camera speed option raises the ceiling.

1. **Retune (next; needs one scripted run on the Mac):** measure camera turn rate per stick value
   with the pad file (`BB_PAD_FILE`, `rx=`), build the inverse table so mouse speed maps linearly to
   turn rate up to the ceiling, shorten the speed window, then a test build for players.
2. **Direct camera (spike, ≤ 1 day):** find the camera yaw/pitch in game memory (scan while
   turning with the pad file), hook the camera update (`src/runtime_hooks.c` style) and add the
   mouse counts while the camera is free; stick emulation otherwise (lock-on, cutscenes, menus).
   If it fails, step 1 stands.

## Controller buttons (2026-11-08, released in 0.5.15)

Owner decisions 2026-11-08: controller buttons can be remapped too, on the keyboard's model, and
the launcher listens for the button (a list of names fails players whose pad is not labelled
like a PlayStation one, and misses paddles).
- **Storage:** `bbport.ini` `bind_pad_<input>=Button,Button` (up to 4) for the 17 pad inputs
  (`bind_pad_cross` ... `bind_pad_dpad_right`, `bind_pad_options`, `bind_pad_touchpad`,
  `bind_pad_touch_right`). Buttons
  are named by position as on a PlayStation pad (SDL's layout: South = `Cross`), plus `Select`
  (SDL Back: Share/Create/View), `Paddle 1`-`4` (SDL right paddle 1, right 2, left 1, left 2:
  Xbox Elite P1-P4; DualSense Edge back buttons = Paddle 1 and 3) and `Misc` (SDL Misc1: mic,
  capture, Xbox Share). Absent = default (the same name; Touchpad = `Touchpad,Select`, the
  0.5.14 behaviour), empty = unbound, unknown names logged and ignored. Sticks are not remappable.
- **Touchpad sides (#157):** `bind_pad_touchpad` clicks the left side (Gestures) when the pad has
  no finger on a touch surface; `bind_pad_touch_right` (no button by default) clicks the right
  side (Personal Effects), so pads without a touchpad (Xbox, 8BitDo) can reach that menu. It has
  no PlayStation button of its own (`PAD_TOUCH_RIGHT`, numbered after the buttons). A real finger
  on a DualShock/DualSense touchpad wins over both.
- **Triggers:** pressed past 30/255. A trigger bound to L2/R2 keeps its analog value; any other
  button bound there presses it fully; a trigger bound elsewhere presses that input.
- `remap_buttons` (`src/runtime_pad.c`) applies it to the controller only; keyboard bindings are
  separate. The L3 + R3 menu shortcut (host side) always uses the physical sticks.
- **Launcher:** Controls > Controller > "Controller Buttons…" sheet: rows per input like the
  keyboard's; click a slot, press the button. The launcher reads the controller with Apple's
  GameController (frontmost app only) and names buttons by SDL's positions; Nintendo pads may
  differ there (GameController names A/B by label, SDL by position). `PadBindings` in
  `launcher/Model/Bindings.swift`; `tests/test_pad.c` checks its tables against the C ones and
  tests the mapping on SDL's virtual controller (`test_controller_remap`).

## Keyboard sticks: sprint through direction changes (2026-12, ported from Supermedo/bloodborne_pc)

The game ends a sprint when the left stick reads neutral or its direction jumps 45 degrees or more
between two reads (measured by cassioKenji, bloodborne_pc PR #74). Keys alone did both: A+D summed
to neutral, letting go of one key before pressing the next was a neutral read, and W -> W+A was a
45-degree jump. `src/runtime_pad.c` now shapes the keyboard sticks (controller sticks are never
touched), from these bbport.ini keys (`src/runtime_bindings.c`, no launcher controls yet):

```ini
stick_socd = last              # last (default): opposite keys held together give the newest one;
                               # neutral: they cancel out, as before
stick_release_delay_ms = 60    # 0..200: the left stick keeps its direction this long after release
stick_circular = 0             # 1: W+A on the round gate (lower than the square's corner)
stick_turn_rate = 900          # 0..5000 deg/s, steps of at most 30 degrees; 0: jumps
```

A half turn (A <-> D, W <-> S) goes round through forward. Tests: `tests/test_pad.c`
(`test_keyboard_sticks`). Not yet checked in game: sprinting with A/D strafes and W -> W+A turns.

## Direct mouse camera (2026-12, ported from Supermedo/bloodborne_pc)

`mouse_camera = direct` in bbport.ini (launcher: Controls > Mouse > Turning > Direct (1:1)): the
mouse turns the game's camera itself, 900 counts per radian times the sensitivity, with no stick
dead zone, acceleration or smoothing. `src/runtime_mouse_camera.c` (game process):

- The GPU host adds the mouse's motion to `mouse_x_q8` / `mouse_y_q8` in the shared block (version
  13), with the sensitivity, vertical speed and inversion applied (`gpu/shim/bbport_mouse.cpp`).
- The camera update (image offset 0x143ceaa, camera in r13) jumps to a stub that calls
  `runtime_mouse_camera_apply(camera)` and then runs the two loads it replaced. Four of the update's
  stores are skipped while the direct camera is active (cursor held, menu closed), as the PC does
  with NOPs; otherwise they run, so a controller turns the camera as before.
- Stubs live in two pages right after the image (probe.c allocates them; rel32 jumps), written
  before the game starts. Every site is checked byte for byte; a mismatch logs and keeps the stick
  mode. `BB_MOUSE_CAMERA=stick` turns it off for one launch.
- Locked on (camera +0x154 == 1), the game drives the camera: the pad turns a sweep of
  `mouse_lock_switch` counts (default 60, 0 off) into a 100 ms flick of the right stick, then
  250 ms neutral (target switch, PC dbf61f8).
- The monocular has its own angles (half speed), read through a pointer chain with
  `mach_vm_read_overwrite`, so a stale pointer cannot crash the game.

Tests: `tests/test_mouse_camera.c` runs the hooked sites on a stand-in image under Rosetta;
`tests/test_pad.c` (`test_lock_switch`). Not yet checked in game.

## Not now

Rebinding inside the in-game menu; keyboard glyphs in
the game's prompts (it only has PlayStation ones).
