# Gameplay settings

[← Back to the README](../README.md)

The GAMEPLAY tab of the in-game PC OPTIONS page holds settings that change how the game plays.
Open PC OPTIONS (**F6**, **BACK + START** held together on a controller, or Play Career → My
Profile → Options → PC OPTIONS) and press **RB** (the menu's RB key on the keyboard, **E** by
default) until **GAMEPLAY** is shown; **LB** goes back, and clicking a tab's name works too.

## Start on the main menu

**START ON THE MAIN MENU** is off by default. Turn it **ON** and select **SAVE & APPLY**
to pass the title screen automatically on the next start. Your profile and career load as
if you had pressed A. Turn it **OFF** to restore the title screen next time.
Either way, Back on the main menu asks to [exit to the desktop](controls.md#the-main-menu).

This choice is shared with **SETTINGS → START ON THE MAIN MENU** in the launcher and saved
in `config\gameplay.toml`. A change in the game appears in the launcher after exit.
An explicit `--fm4_skip_title_screen=true` or `--fm4_skip_title_screen=false` in COMMAND-LINE
OPTIONS changes only that launch; the GAMEPLAY row still shows the saved choice for the next start.

## Online menu items

Some menu items need Xbox LIVE or the Forza servers, so here they only say the service is
unavailable: COMMUNITY and MARKETPLACE on the main menu, RIVALS under GO RACE, BUY TUNING SETUPS
under UPGRADE and BUY DESIGNS under PAINT. **ONLINE MENU ITEMS** defaults to **HIDDEN**, leaving
these entries off the menus. With **ONLINE PLAY** off, the main menu shows PLAY CAREER, AUTOVISTA
and FREE PLAY. To restore the online entries, choose **SHOWN** and select **SAVE & APPLY**. Each
menu updates the next time it opens. For the main menu, open another screen such as PLAY CAREER
and return, or restart the game.

## World Tour narrator

**WORLD TOUR NARRATOR** set to **MUTED** silences the voice that introduces each World Tour event
and track in the career menus, in every language. Jeremy Clarkson's Autovista commentary is not
affected. On by default. Choose ON or MUTED, then SAVE & APPLY: the next narrator line follows
that choice without restarting the game. A line already playing finishes normally. The choice
is saved to `config\gameplay.toml` for the next start too.

Both [Fast post-race](#fast-post-race) modes set this row to **MUTED** and grey it out.
Set **FAST POST-RACE** to **OFF** and select **SAVE & APPLY** to restore your previous narrator choice.

The switch skips narrator playback requests. It does not rewrite voice files or loaded audio
banks, and ordinary menu sounds and music keep playing.
## Quick restart

**QUICK RESTART** restarts the race from the track with one button, without the pause menu:
the screen fades to black, the game's loading screen shows while the race reloads, and the race
comes back on a short start sequence (3, 2, 1, GO in about three seconds instead of the full
intro). It has been played in Free Play races, World Tour events and Hot Lap; a pause menu
without a RESTART is closed again and nothing else happens. Off by default; SAVE & APPLY switches it at once, no restart needed.

- **QUICK RESTART BUTTON**: **D-PAD LEFT** or **D-PAD RIGHT**. No controller layout uses
  them while driving, so the button does nothing else. A spare button on your pad (a back
  paddle) mapped to one of them in its own software makes a dedicated restart button.
- **QUICK RESTART TRIGGER**: **HOLD** (the default) restarts after holding the button for two
  seconds. Let go early to cancel. **TAP** restarts on one press, with no cancel.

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

## Quick Race laps (experimental)

**QUICK RACE LAPS** sets the number of laps of every Quick Race, from 1
to 99, on every track; DEFAULT keeps each track's own count. It is saved to
`config\gameplay.toml` and takes effect the next time track select opens: its LAPS box
shows the new count. Kinect races keep their own count
([#75](https://github.com/i2kiselev/fm4-static-recomp/issues/75)).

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
