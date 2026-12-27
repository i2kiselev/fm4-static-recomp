# Gameplay settings

[← Back to the README](../README.md)

Change [grid size](#quick-race-grid-size), [starting place](#quick-race-grid-position) and [laps](#quick-race-laps-experimental) when choosing your Quick Race track.
For the other settings, use the GAMEPLAY tab in PC OPTIONS.
Open PC OPTIONS (**F6**, **BACK + START** held together on a controller, or Play Career → My
Profile → Options → PC OPTIONS) and press **RB** (the menu's RB key on the keyboard, **E** by
default) until **GAMEPLAY** is shown. **LB** goes back. You can also click a tab's name.

| I want to… | Go to |
|---|---|
| Get to my career faster | [Start on the main menu](#start-on-the-main-menu) |
| Put COMMUNITY or MARKETPLACE back on the menu | [Online menu items](#online-menu-items) |
| Turn off the voice before an event | [World Tour narrator](#world-tour-narrator) |
| Try a race again without going through the pause menu | [Quick restart](#quick-restart) |
| Start over as soon as I dirty a lap | [Auto restart on a dirty lap](#auto-restart-on-a-dirty-lap) |
| Race against fewer or more cars | [Quick Race grid size](#quick-race-grid-size) |
| Choose where to start on the grid | [Quick Race grid position](#quick-race-grid-position) |
| Do more laps in Quick Race | [Quick Race laps](#quick-race-laps-experimental) |
| Spend less time watching the globe and XP bars | [Fast post-race](#fast-post-race) |

## Start on the main menu

Turn **START ON THE MAIN MENU** on and select **SAVE & APPLY**. On the next start the
game passes the title screen and loads your profile and career as if you had pressed A.
Choose **OFF** (the default) to restore the title screen. Either way, Back on the main menu
asks to [exit to the desktop](controls.md#the-main-menu).

The studio videos have a separate switch, **SETTINGS → SKIP INTRO VIDEOS** in the launcher.

The launcher's **SETTINGS → START ON THE MAIN MENU** and the in-game row share the same
choice in `config\gameplay.toml`. A change in the game appears in the launcher after exit.
An explicit `--fm4_skip_title_screen=true` or `--fm4_skip_title_screen=false` in COMMAND-LINE
OPTIONS changes only that launch; the GAMEPLAY row still shows the saved choice for the next start.

## Online menu items

**ONLINE MENU ITEMS** defaults to **HIDDEN**. The game leaves out entries that need
Xbox LIVE or the Forza servers. These include COMMUNITY and MARKETPLACE on the main menu,
RIVALS under GO RACE, BUY TUNING SETUPS under UPGRADE and BUY DESIGNS under PAINT.
It also hides LEADERBOARDS in Track Select and after a race. In BUY CARS, you can
buy with credits only. Check the price, then choose BUY WITH CR to confirm or BACK
to cancel. If you have too few credits, the game tells you without offering Car Tokens.

With **ONLINE PLAY** on, COMMUNITY stays on the main menu with RACE ONLINE and MY PROFILE.

To put the entries back, choose **SHOWN** and select **SAVE & APPLY**. Each menu updates
the next time it opens. For the main menu, open PLAY CAREER and return. Showing an entry
does not bring its service back.

## World Tour narrator

Set **WORLD TOUR NARRATOR** to **MUTED** to silence the voice that introduces each World Tour event
and track in the career menus, in every language. Jeremy Clarkson's Autovista commentary is not
affected. The narrator is **ON** by default. Choose **SAVE & APPLY** and the next line
follows your choice. A line already playing finishes normally. The game remembers your choice.

Both [Fast post-race](#fast-post-race) modes set this row to **MUTED** and grey it out.
Set **FAST POST-RACE** to **OFF** and select **SAVE & APPLY** to restore your previous narrator choice.

## Quick restart

1. Turn **QUICK RESTART** from **OFF** to **ON**.
2. Choose **D-PAD LEFT** (the default) or **D-PAD RIGHT** under **QUICK RESTART BUTTON**.
3. Leave **QUICK RESTART TRIGGER** on **HOLD** and choose **SAVE & APPLY**.
4. While driving, hold the button for **two seconds**. Let go during the fade to cancel.
   With **TAP**, one press restarts the race immediately. You cannot cancel it.

You can also map a spare paddle to the chosen D-pad direction in your controller's software.
The race reloads and starts with a short countdown (3, 2, 1, GO in about three seconds).
This works in Free Play races, World Tour events and Hot Lap. If the pause menu has no
RESTART, it closes again and the race continues.

It only works while driving: not in menus, replays or photo mode, and not during a start
sequence until GO has left the screen. Races started from the menus, and restarts from the
pause menu, keep the game's full intro. The keyboard has no quick restart key.

### Auto restart on a dirty lap

**AUTO RESTART ON DIRTY LAP**, under QUICK RESTART's rows, restarts as soon as the game marks
your lap dirty: off the track, into a wall or contact, the moment the warning shows by the lap
time. It restarts as QUICK RESTART does (loading screen, short start sequence), with no button
pressed. Choose where:

| Setting | Restarts |
|---|---|
| OFF (default) | Never |
| HOT LAP | When you are alone on track: Hot Lap |
| RACES | In races against AI cars, in Free Play and the career: the whole race restarts |
| HOT LAP + RACES | Both |

It needs QUICK RESTART on: with QUICK RESTART off the row is greyed out and nothing restarts.
SAVE & APPLY switches it at once.

## Quick Race grid size

1. In **FREE PLAY → QUICK RACE**, choose your car and environment.
2. On **TRACK SELECT**, where you see the track variants, press **Back** on the
   controller, press **Tab** on the keyboard or click **RACE SETTINGS**.
3. Move down to **GRID SIZE**. Use left and right to choose **2 to 16 cars**,
   including yours. Choose **DEFAULT** to restore the original grid.
4. Press **A** or **Enter** to save your settings, or **B** or **Esc** to cancel.

The game remembers your choice across tracks and restarts. It applies to standard
12-car Quick Races. Drag races and events with special fields keep their own rules.
On a large grid, use the right stick to scroll to the last drivers in **STARTING GRID**
and **RACE RESULTS**.

## Quick Race grid position

1. In **FREE PLAY → QUICK RACE**, choose your car and environment.
2. On **TRACK SELECT**, press **Back** on the controller, press **Tab** on the keyboard
   or click **RACE SETTINGS**.
3. Choose your **GRID SIZE** first. Move down to **GRID POSITION** and use left and
   right to choose **DEFAULT**, **REVERSE**, **RANDOM** or a starting place from **1**
   to the size of the grid. The original grid has 12 cars.
4. Press **A** or **Enter** to save. Press **B** or **Esc** to cancel.

**DEFAULT** lets the game decide the order. **REVERSE** puts the cars with the
lowest Performance Index (PI) first on every start and restart. This applies to
everyone, including you. The game uses a more precise value than the PI shown
on the grid, so cars with matching numbers can still change places.

**RANDOM** draws a place each time you start or restart the race, including with
**QUICK RESTART**. You can draw the same place twice. A numbered place stays the
same when you restart.

If you shrink the grid, you keep your place if it still fits. Otherwise you move to
the new last place. For example, 16th becomes 12th on a 12-car grid. Drag races,
Career, Hot Lap and split screen keep their own rules.

## Quick Race laps (experimental)

1. Go to **FREE PLAY → QUICK RACE**. Choose a car and an environment.
2. On **TRACK SELECT**, where you can see the track variants and **LAPS**, press
   **Back** on the controller, press **Tab** on the keyboard or click **RACE SETTINGS**.
3. Use left and right to set **QUICK RACE LAPS** from 1 to 99. Choose **DEFAULT**
   to use each track’s own count.
4. Press **A** or **Enter** to save. Press **B** or **Esc** to cancel.

You return to the same track variant. **LAPS** shows the saved count immediately.
The setting applies to every Quick Race and stays in `config\gameplay.toml` when you
change tracks or restart the game. Kinect races keep their own count
([#75](https://github.com/i2kiselev/fm4-static-recomp/issues/75)).

**Races longer than 10 laps may have incomplete replays.**

Races of up to 55 laps have been played to the finish
([#102](https://github.com/i2kiselev/fm4-static-recomp/issues/102)) with steady frame rate and
memory use; the AI races the whole distance. What to expect on a long race:

- Tyres do not wear and no fuel is used, for you or the AI.
- Cars still on track when you finish keep racing behind the results screen until each one
  completes its laps; with lapped cars this can take many minutes.
- The replay does not cover the whole race: in a 55-lap race it ended at lap 27.
- Rewinding more than about 25 laps back shows a loading screen instead of rewinding on
  screen; it still takes you back.

## Fast post-race

**FAST POST-RACE** speeds up the World Tour transitions. Both modes mute the
[World Tour narrator](#world-tour-narrator) while the setting is active.

- **GLOBE**: the World Tour globe, which spins to the next event and zooms down to its track,
  takes about a second on opening World Tour (instead of about 9) and about two after a
  finished event (instead of about 12).
- **GLOBE + XP BARS**: the post-race XP and car affinity bars also fill in under a second
  (instead of about 6).

Level-up rewards, the championship result, gift cars and every other screen are unchanged.
Off by default. After SAVE & APPLY it works from the next race, with no restart.
