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

The table shows the default controller layout. For your save’s actions and keys, see
[Rebinding keys](#rebinding-keys). Driving keys apply while the car is on track and the game
is not paused. Steering, pedals and looking around ramp up while a key is held and ease
back on release.

**T** and **G** still open telemetry when your profile has **D-PAD STEERING** on. This
applies to the keyboard only. The controller keeps the game's D-pad behaviour. With that
setting on, the telemetry page keys (comma and period by default) also steer the car,
even while you change pages.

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
| Press left stick | F |
| Right stick | I J K L |
| BACK / START | Tab / P |

In **Paint Car**, use **I J K L** to rotate the car. For **Advanced Camera**, hold **F** while
using **I J K L** to pan or **Numpad 8** and **Numpad 2** to zoom.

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

## The mouse in menus

In menus, move the pointer over an item to highlight it. A
**left click** chooses it. That goes for menu tiles and rows, colour swatches and vinyl shapes, the
button prompts at the bottom (SAVE, COLOR FINE TUNE...), the tab names and their **Q** / **E**
arrows, and the buttons of a message box. A click on nothing does nothing. With the pointer on nothing,
the highlight disappears. The first key or pad press brings it back. **Esc** goes back on the
first press wherever the menu allows it.

**Right click** goes back in menus. In **TUNE SETUP**, it goes back until you make a change.
While **APPLY** is visible, right click leaves your changes in place. Click **BACK** to choose
whether to apply them.

**Esc** or a right click closes an OK-only message.
If a dialog offers a choice, click the button you want. Right click does nothing on the main menu,
on settings pages that require confirmation, on the Autovista and photo cameras, or while placing
a livery layer. In those cases, click the on-screen button instead.

- **Sliders** (TUNE SETUP): click or drag along the bar.
- **Choices with arrows** (AUDIO): a click on the row picks the next choice, the left arrow the one before.
- **Carousels** (PAINT CAR's tiles, CAR SELECT) keep the chosen tile in the middle: a tile lights under the
  pointer, a click brings it to the middle, and a second click opens it, even with the mouse left where it was.
  You can double-click a side tile without waiting for it to slide into place.
  A row cut off at a list's end comes into view and opens with one click.
- The **mouse wheel** moves up and down through lists, and along a row of tiles (the main menu, the
  upgrade shop's strip). In **Change Badge** and **Grid View** for cars and manufacturers, point at the
  grid. Scroll down to move one column right and up to move one column left. Hold **Shift** while
  scrolling to jump between categories. In Manufacturer Select, this jumps to the first or last column.
  In other grids, hold **Shift** to move left and right.
  Turn the wheel one notch at a time for precise selection. After a fast spin, at most one more step
  follows the current one. The selection stays where you scrolled until you move the pointer deliberately or click.
- In **Quick Race**, **Hot Lap**, **Buy Cars** and **Garage** > **View Car**, select **FREE LOOK**
  to rotate the car. Select it again to return to the fixed view.
- In **FREE LOOK**, **Paint Car**, the livery editor and **Upgrade Shop**, look for the mouse with
  a red right button and two curved arrows in the upper left of the car view. Hold the **right mouse
  button** over the car and drag to turn it. The pointer stays inside the window until you let go or
  leave the view. A right click without dragging still works as before.
- **Colours** (livery and paint): the colour under the pointer shows on the car at once; a click picks it.
- **Placing a layer in the livery editor** (MOVE, SIZE, SPIN, SKEW, TRANSPARENCY): drag on the car to
  change the layer the way the tab says (MOVE follows the pointer), turn the **wheel** to size it and
  **Shift** + wheel to spin it. A click on the car does not confirm the layer: OK does.

- In **Replay Theater** and **View Replay** after a race, move the mouse to bring the controls back.
  Click **CAMERA TYPE** or **CHANGE CAR** to open its row. Click the arrows or turn the wheel over the
  row to browse. Click the same icon, click the middle of the row or right-click to apply and close it.
  Changing cars can resume a paused replay.
- **Autovista and photo mode**: left drag walks the camera, right drag turns it, the wheel steps closer or back.

The bottom bar keeps the keys or controller buttons you used last. Move the pointer over an action to
highlight it in red. Click the icon or the text to use it.

Mouse controls follow the game picture at 16:9, 16:10, 21:9 and 32:9, including
[STRETCH TO FILL](aspect-ratio.md). Clicks in the black bars are ignored.
When Rewind stops, click **Resume from Here**, **Rewind Further** or **Cancel** at the bottom of the screen.
A dimmed **Rewind Further** means you’ve reached the earliest available point.
While driving, the right mouse button still controls mouse look.

`--fm4_menu_mouse=false` turns the mouse in menus off for a session ([Launch options](launch-options.md)).

## Rebinding keys

### In the game

1. Open PC OPTIONS (**F6**, **BACK + START** held together on a controller, or Play
   Career → My Profile → Options → PC OPTIONS) and press **RB** (the menu's RB key on the
   keyboard, **E** by default) to reach **KEYBOARD**; **LB** goes back, and clicking a tab's
   name works too. The list has a **DRIVING** section (on the track) and a **MENUS** section.
   The page moves with your menu keys (**W A S D** by default), and always with the arrow keys,
   Enter and Esc.
2. Each row is one controller button with its primary and secondary key. In DRIVING the row
   shows what the button does with your saved layout, including any switches for gears,
   handbrake and clutch, camera, rewind or D-pad steering.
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
   prompts included. If you switch tabs or leave with unsaved keys, choose **YES** to save,
   **CANCEL** to keep editing or **NO** to discard the changes.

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
6. **DRIVING** shows the controller layout and switches last confirmed for the selected save.
   If you see default actions after creating, importing or restoring a save, load it with the
   keyboard or a controller and close the game. The launcher checks the save again when you
   switch profiles or return from play. Look under **OTHER BUTTONS** for unused controls.
7. Click **SAVE** and start the game. Changes apply at the next launch.

Keys are shared across profiles. Both keys stay with the small Xbox button name under the
action. For example, **W** sends **RT** by default. In Layout 1 it accelerates. In Layout 8
it shifts up, or down with **SWITCH GEAR UP/DOWN** on. Changing the layout leaves your keys,
menu controls, mouse and wheel settings alone.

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
