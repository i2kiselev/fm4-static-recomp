# Racing wheels

[← Back to the README](../README.md)

If Windows sees your wheel as a game controller, start with the guided setup below.
You can bind pedals and buttons from other devices too. The launcher and the game both
let you adjust force feedback. The [Windows tests](performance.md#tested) used a MOZA R5.

On Linux, force feedback depends on the wheel's driver. See the
[Linux guide](linux.md#what-is-different-from-windows) for testing status.

## Set up your wheel

1. Plug in the wheel and its pedals, and switch the wheel on.
2. Close your wheel's own control panel (for example Pit House, G HUB or the Thrustmaster
   Control Panel) if it is open. It can hold the wheel and stop the game's forces.
3. Start the launcher and click **WHEEL** (beside **CONTROLS**, under **PLAY**). The game must
   not be running.
4. Tick **Use a racing wheel**. The set-up starts on its own and asks you, one step at a time:
   - turn the wheel all the way to the left;
   - press the throttle all the way down, then the brake;
   - press the clutch, or click **SKIP** if you have none;
   - pull the handbrake, or click **SKIP** if you have none;
   - choose the paddles or buttons for **RB** and **LB**. On the default layout these
     shift up and down. Follow the actions shown for your save.
   - press the button you want for pausing, then for selecting in menus, then for going back;
   - press up, down, left and right on the D-pad as prompted. You can use separate buttons
     instead. **SKIP** leaves that direction unbound.
5. When it says **Set-up done**, click **SAVE**.
6. Check it on the **SETUP** tab: the bars move when you turn the wheel and press each pedal.
   If a bar moves backwards, tick **invert** beside **SET** on that row. Steering, throttle,
   brake, clutch and the analog handbrake each have their own checkbox.
7. In **Wheel rotation**, set the same number of degrees as in your wheel's own software
   (for example, 900°).
8. Open **FORCE FEEDBACK** and click your wheel type: **DIRECT DRIVE**, **BELT** or **GEAR**.
   Your wheel's box or manual says which one it is.
9. Click **SAVE**, then **PLAY**.

To change just one binding, close the game and open **WHEEL**. Click **SET** on the
**SETUP** tab for steering or a pedal, or on **BUTTONS** for a button. Click **SAVE**
afterwards. **RUN SETUP AGAIN** takes you through all the steps.

If the wheel reader stops, click **RETRY** above the bindings. The launcher keeps completed
bindings. If the reader still cannot start, click **CHECK FOR UPDATES** at the bottom of the
launcher.

## Buttons and different saves

Open **WHEEL → BUTTONS** to see the driving actions for the selected save. The small
Xbox names under the actions show what each button sends. **A** still selects in menus
and **B** still goes back.

**All profiles in the same install share the physical bindings.** A paddle bound to **RB**
sends **RB** in every save. On Wheel Layout 1 it shifts up. On Wheel Layout 5 it accelerates.
To keep the same actions across saves, choose the same layout and switches in each save
under **My Profile → Options → Controller**. The launcher follows the gear, handbrake
and clutch, camera and rewind switches there. If you swap the clutch and handbrake,
**SETUP** shows each control’s driving action in parentheses.

For a new, imported or restored save, the launcher may say **Showing default wheel actions**.
Play with your wheel connected, load that save and close the game. Open **WHEEL** again
to see the confirmed layout. Changing profiles updates the labels and cancels any setup
still in progress.

### D-pad and H-shifter

- For the D-pad, click **SET** beside each direction and press the direction or button you
  want. Check that the binding lights up when pressed, then click **SAVE**.
- For an H-shifter, start in neutral. Click **SET** beside **Gear 1** and shift into first.
  Return to neutral and repeat for each gear you have, including reverse. Skip these rows
  if you use paddles.
- **CANCEL** stops listening, **✕** clears one binding and **SAVE** keeps the changes.
  **RESET ALL** restores the defaults for the entire tab, including the D-pad.

## Adjust the force feedback in the game

Press **F6** to open PC OPTIONS and click **WHEEL**. You can also hold **BACK + START**
together and press **RB** to change tabs. The tab appears when **Use a racing wheel** is ticked.

- **WHEEL TYPE** gives you a starting point for the feel of your wheel.
- **STRENGTH**: turn it down if the wheel is too strong to hold.
- **STEERING WEIGHT**: up for a heavier wheel in corners, down for a lighter one.
- **SELF-CENTRING**: up to pull the wheel back to the middle harder.
- **DAMPING**: up to make the wheel slower and heavier to turn.
- **ROAD EFFECTS**: up to feel kerbs, bumps and crashes more.
- **ENGINE VIBRATION**: down if the wheel buzzes all the time.
- **CENTRE FEEL**: up if the wheel feels loose and empty when you drive straight.
- **SMOOTH JOLTS**: up to soften sudden kicks, like gear changes; kerbs stay sharp.
- **STEERING LOCK**: down to steer quicker, with less turning of your wheel for full lock.

Press **Y** (SAVE & APPLY) to keep your changes; they work as soon as you are back on the track.
Changing a row from **STEERING WEIGHT** to **SMOOTH JOLTS** turns the wheel type into **CUSTOM**.
Picking a wheel type again replaces those values: the game asks you to press **Y** a second
time first.

The launcher's **FORCE FEEDBACK** tab has the same strength and feel settings, saved to the same
place; there you click a wheel type a second time to replace **CUSTOM** values. You can change
them while the game runs; they apply at the next start.

If the wheel pushes the wrong way in a race, close the game and open **WHEEL → FORCE FEEDBACK**
in the launcher. Turn on **Invert force feedback**, just below **STRENGTH**, then click **SAVE**
and **PLAY**. It starts off by default. Changing the wheel type keeps your force direction.

## Good to know

- The wheel has no force in menus and in the pause menu; the forces come back on the track.
- If the forces stop in the middle of a race, unplug the wheel and plug it in again.
- Physical H-shifters and separate pedal sets still need testing. If yours does not work,
  [report it](reporting-issues.md) with the model and which bars or buttons light up in the launcher.
