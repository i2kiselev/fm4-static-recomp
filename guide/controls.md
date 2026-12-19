# Keyboard

[← Back to the README](../README.md)

The keyboard plays beside a gamepad, with a layout after Forza Horizon 6's. While the
keyboard is the last device you used, the game's button prompts show keycaps of the bound
keys, and English prompt sentences ("PRESS THE BACK BUTTON...") name them too; touching the
pad brings the controller buttons back. **Alt+Enter** switches between a window and fullscreen
at any moment ([Playing in a window](windowed.md)). Other keys that always work: **F3** shows
and hides the frame rate, **F6** opens PC OPTIONS, **F11** works like Alt+Enter.

## Driving

| Action | Keys |
|---|---|
| Throttle / brake | W / S |
| Steer | A / D |
| Handbrake | Space |
| Gear up / down | E / Q |
| Clutch | Shift |
| Camera | Tab |
| Rewind | R |
| Look around (back: Down) | Arrow keys |
| Look straight back | C |
| Telemetry | T, G |
| Telemetry pages | , / . |
| Pause | Esc |

Driving keys apply while the car is on track and the game is not paused. Steering, pedals
and looking around ramp up while a key is held and ease back on release.

**T** and **G** still open telemetry when your profile has **D-PAD STEERING** on. This
applies to the keyboard only. The controller keeps the game's D-pad behaviour.

## Menus

The pre-race screen, pause menu, replays and results use these keys too.

| Button | Keys |
|---|---|
| Move | W A S D, arrow keys |
| Select (A) | Enter, Space |
| Back (B) | Esc, Backspace |
| X / Y | X / Y |
| LB / RB | Q / E |
| LT / RT | Z / C |
| Left stick | Numpad 8 4 2 6 |
| Right stick | I J K L |
| BACK / START | Tab / P |

In photo mode, as on a controller, **Numpad 8 4 2 6** (left stick) move the camera, **I J K L**
(right stick) pan it, and **W A S D** or the arrow keys (D-pad) rotate and zoom it.

### Free camera on Windows

Add `--fm4_free_camera=true` to the launcher's
[COMMAND-LINE OPTIONS](launch-options.md#with-the-launcher-command-line-options), click
**SAVE** and start the game. Pause a race and enter Photo Mode. Press **F8** to take over
the camera.

Use **W A S D** to move, **R** and **F** to go up and down and the arrow keys to look around.
Hold **Shift** to move faster or **Ctrl** for fine adjustments. Press **F8** again to
return to the game's camera. See also [Photo Mode on ultrawide](aspect-ratio.md#photo-mode).

### The main menu

**START ON THE MAIN MENU** is off by default. Changing it in PC OPTIONS → GAMEPLAY
or the launcher's SETTINGS saves the same choice for the next start. The launch option
`--fm4_skip_title_screen=true` changes only the current launch. With it on, the title screen
("Press A to start the game") is passed on its own, with your profile and career loaded as if you had pressed A.

On the main menu, **Esc** or the controller's **BACK** button always opens **EXIT TO DESKTOP**.
**YES** closes the game. **NO**, **B** or **Esc** closes the prompt and leaves you on the same menu item.
**B** alone does nothing on the main menu. In FREE PLAY, Back returns to the main menu.

## Looking around with the mouse

In a race, hold the **right mouse button** and move the mouse left or right: the camera turns
around your car and stays where you leave it. Let go of the button and the camera goes back
behind the car. The mouse pointer is hidden while you drive.

To turn this off or change how fast the camera turns (**MOUSE LOOK SENSITIVITY**, 10 to 100,
25 by default), open the **MOUSE** tab next to KEYBOARD in the game's PC OPTIONS (see
[Rebinding keys](#rebinding-keys) below for how to get there), or the **MOUSE** tab in the
launcher's **CONTROLS** page. Fast flicks swing the camera round smoothly; releasing the
button after a large turn jumps it back behind the car, as releasing a controller's stick does.

Outside races the mouse is not used.

## Rebinding keys

### In the game

1. Open PC OPTIONS (**F6**, **BACK + START** held together on a controller, or Play
   Career → My Profile → Options → PC OPTIONS) and press **RB** (the menu's RB key on the
   keyboard, **E** by default) to reach **KEYBOARD**; **LB** goes back, and clicking a tab's
   name works too. The list has a **DRIVING** section (on the track) and a **MENUS** section.
   The page moves with your menu keys (**W A S D** by default), and always with the arrow keys,
   Enter and Esc.
2. Each row is one controller button with its primary and secondary key. In DRIVING the row
   says what the button does in the controller layout chosen in the game's options, so another
   layout renames the rows.
3. Pick the key with **LEFT** / **RIGHT**, press **A** (Enter, or click it), then press the new
   key. Esc is a key like any other here: **B** on a controller, a click, or five seconds
   without a key backs out. The function keys stay shortcuts and cannot be bound. Shift, Ctrl
   and Alt bind on their own; a combination such as Shift+W only through the file (below).
4. **X** (the menu's X key) clears a secondary key, or on a primary key you set puts the button
   back to its default keys. **RESET ALL** at the bottom sets every key and ramp time back.
5. When you give a button a key another button has by default, the other row shows the key the
   game gives it instead and says why. Two buttons you set to the same key both say "Also used
   by".
6. **SAVE & APPLY** (**Y**) writes `config\controls.toml` and the keys work at once, button
   prompts included. Leaving with unsaved keys asks once more; leaving again discards them.

DRIVING also has the ramp times (see SMOOTHING below), in steps of 0.01 s.

### In the launcher

1. Open the launcher and click **CONTROLS** under Play.
2. Choose **DRIVING** (on the track) or **MENUS**.
3. Click the key you want to change, then press the new key. Each action has a primary key
   and an optional secondary key (**NOT SET** until you click it); the **✕** beside a
   secondary key clears it. **RESET** puts one action back to its default, **RESET ALL** the
   whole list.
4. If you give an action a key that another action has by default, the game takes that key
   off the other action when it starts (it keeps its other key if it has one, otherwise it gets
   a new key), and the panel says so under it, with the lost key dimmed. If you set two
   actions to the same key yourself, both show "Also used by". Nothing stops you: change one
   of them if that is not what you meant.
5. Esc is a key like any other, so it does not back out of a rebind: click **CANCEL** or
   anywhere else instead.
6. The small button names under each action (A, RT and so on) are the game's default
   controller layout. If you chose another layout in the game's options, an action may be on
   a different button than the one named; the in-game tabs follow your layout.
7. Click **SAVE** and start the game. Changes apply at the next launch.

**SMOOTHING** sets how many seconds steering, the pedals and looking around take to reach
full and to return to rest; lower is snappier.

### In the file

Or create `config\controls.toml` in the state folder and add `menu_<button>` or
`driving_<button>` lines. The launcher reads it and leaves the lines of actions you do not
change as they are; changing an action rewrites its line (or removes it when you put the
keys back to the default). A value lists keys separated by commas:

```toml
driving_x = "Q,Numpad1"
```

Changes apply at the next launch.

A key you bind leaves the button it had by default, so it does not do two things (unless you
bind it to two buttons yourself; `Shift+C` counts as C). A button left with no key gets a new
one: the old key of the button you moved there, or else a free key. The button prompts in the
game show where it went, and `runtime.log` lists every move
(`Controls: driving_right_shoulder C -> F`). Bind it yourself to pick a different key.

**Buttons:** `a`, `b`, `x`, `y`, `left_shoulder`, `right_shoulder`, `left_trigger`,
`right_trigger`, `lstick_up`, `lstick_down`, `lstick_left`, `lstick_right`, `lstick_press`,
the same five for `rstick_`, `dpad_up`, `dpad_down`, `dpad_left`, `dpad_right`, `back`,
`start`.

**Key names:** `A`..`Z`, `0`..`9`, `F1`..`F24`, `Up`, `Down`, `Left`, `Right`, `Space`,
`Return`, `Escape`, `Backspace`, `Tab`, `Shift`, `Control`, `Alt`, `Numpad0`..`Numpad9` and
the like.

**Ramps**, in seconds from rest to full and back:

| Key | Default |
|---|---|
| `ramp_steer_seconds` | 0.17 |
| `ramp_steer_return_seconds` | 0.10 |
| `ramp_pedal_seconds` | 0.10 |
| `ramp_pedal_return_seconds` | 0.08 |
| `ramp_look_seconds` | 0.15 |
