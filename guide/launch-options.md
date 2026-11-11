# Launch options

[← Back to the README](../README.md)

Pass these after `tools\run.ps1`'s own parameters (see the [manual install](manual-install.md#4-play)),
or in the launcher's SETTINGS.

| Option | Meaning |
|---|---|
| `--resolution_scale=1..4` | Internal resolution, a multiple of 1280x720 |
| `--fm4_frame_rate=60..240` | Frame rate of races, menus and the showroom (down to 30 for [testing a slow processor](high-frame-rate.md#testing-a-slow-processor)) |
| `--vulkan_present_mode=immediate\|fifo` | VSYNC off or on |
| `--swap_post_effect=none\|fxaa\|fxaa_extreme` | Post-process anti-aliasing |
| `--present_effect=bilinear\|fsr\|fsr2\|fsr3\|fsr4\|dlss` | UPSCALER: off, FSR 1, FSR 2, FSR 3, FSR 4 or DLSS |
| `--present_upscaler_sharpness=0..100` | SHARPNESS after the upscaler, in percent |
| `--fh1_native_hud=true` | Draw the HUD and menus at higher resolution with DLSS, FSR 2, 3 or 4 |
| `--present_dlss_preset=auto\|k\|m\|j\|l\|default` | DLSS PRESET |
| `--fm4_disc2_packages=<folder>` | Install the Disc 2 packages from this folder |
| `--fm4_dlc_packages=<folder>` | Install every DLC package under this folder |
| `--fm4_skip_intro=true` | Skip the startup disclaimer and studio videos |
| `--fm4_skip_title_screen=true` | Passes the title screen automatically. Off by default, so the game waits for A. Back on the main menu always opens [EXIT TO DESKTOP](controls.md#the-main-menu). In the game: PC OPTIONS → GAMEPLAY → START ON THE MAIN MENU; in the launcher: SETTINGS → START ON THE MAIN MENU. Both save the same choice for the next start; an explicit launch option applies only to this launch |
| `--fm4_menu_mouse=false` | Turns off the [mouse in menus](controls.md#the-mouse-in-menus) (clicks, the wheel and the mouse prompts) |
| `--fm4_show_fps=true` | Show the [frame rate overlay](../DEBUG_OPTIONS.md#reading-the-fps-overlay) from the start (F3 shows and hides it). In the launcher: SETTINGS → ADVANCED → SHOW FPS |
| `--controller_vibration=false` | Turns all controller vibration off (VIBRATION STRENGTH keeps its value). In the launcher: SETTINGS → CONTROLLER VIBRATION |
| `--fm4_audio_compatibility=true` | Opt-in audio mixer path for repeated or slowed race audio, most of all on processors without FMA instructions (most made before 2013, and some Celeron and Pentium models). Off by default. In the launcher: SETTINGS → ADVANCED → AUDIO FOR OLDER CPUS. Restart the game after changing it |
| `--fm4_audio_pop_fix=false` | AUDIO POP FIX off: the engine sounds pop where their loops start over and click when revving and shifting, as on a console. In the launcher: SETTINGS → ADVANCED → AUDIO POP FIX |
| `--fm4_keep_music_on_crash=true` | The race music, your own music folder too, keeps playing when you crash hard; by default it stops for a few seconds, as on a console. In the launcher: SETTINGS → ADVANCED → MUSIC ON CRASH. Restart the game after changing it |
| `--fm4_music_filter=light` | On some parts of each track the game thins out the bass of its own soundtrack (`default`); `light` keeps more of it. Your own music folders are not filtered. In the launcher: SETTINGS → ADVANCED → MUSIC FILTER. Restart the game after changing it |
| `--fm4_hide_online_items=false` | Shows menu items that need Xbox LIVE or the Forza servers for this session. These entries are hidden by default. In the game, go to PC OPTIONS → GAMEPLAY → [ONLINE MENU ITEMS](gameplay.md#online-menu-items) to save your preference. |
| `--fm4_mute_narrator=true` | Silences World Tour event and track introductions in every language. Autovista commentary stays on. Off by default. Both fast post-race modes mute the narrator even when this option is false. In PC OPTIONS → GAMEPLAY → [WORLD TOUR NARRATOR](gameplay.md#world-tour-narrator), SAVE & APPLY takes effect from the next line. |
| `--fm4_quick_race_grid_position=<1-16>` | Starting place in a standard Quick Race. `0` (default) keeps the original order. `-2` orders all cars, including yours, from lowest to highest PI. `-1` draws a random place on every start and restart. A number above the grid size puts you last. See [GRID POSITION](gameplay.md#quick-race-grid-position). |
| `--fm4_quick_race_grid_size=<2-16>` | Total cars in a standard Quick Race, including yours. `0` (default) keeps the original grid. Drag races keep their own limits. See [GRID SIZE](gameplay.md#quick-race-grid-size). |
| `--fm4_quick_race_laps=<1-99>` | Sets the number of laps for every Quick Race. `0` (default) keeps each track’s own count. On TRACK SELECT in Quick Race, open RACE SETTINGS → [QUICK RACE LAPS](gameplay.md#quick-race-laps-experimental). |
| `--fm4_fast_post_race=globe` | Speeds up the World Tour globe. `all` also speeds up the post-race XP bars. Both modes mute the World Tour narrator. The default is `off`. See PC OPTIONS → GAMEPLAY → [FAST POST-RACE](gameplay.md#fast-post-race). |
| `--fm4_quick_restart=<button>` | QUICK RESTART: `dpad_left` or `dpad_right` restarts the race while driving, without the pause menu; `off` (default) leaves the D-pad alone. In the game: PC OPTIONS → GAMEPLAY → QUICK RESTART ([Quick restart](gameplay.md#quick-restart)) |
| `--fm4_auto_restart_dirty_lap=hot_lap` | With QUICK RESTART on, a lap the game marks dirty restarts at once: `hot_lap` alone on track, `races` in races against AI cars, `all` both, `off` never. In the game: PC OPTIONS → GAMEPLAY → AUTO RESTART ON DIRTY LAP ([Auto restart on a dirty lap](gameplay.md#auto-restart-on-a-dirty-lap)) |
| `--fm4_quick_restart_trigger=tap` | QUICK RESTART on one press; `hold` (default) restarts after two seconds. Let go early to cancel. In the game: PC OPTIONS → GAMEPLAY → QUICK RESTART TRIGGER |
| `--fm4_menu_music_folder=<folder>` | Shuffled menu MP3/WAV playlist; empty uses original music. See [Custom soundtrack](#custom-soundtrack) |
| `--fm4_race_music_folder=<folder>` | Shuffled race MP3/WAV playlist; empty uses original music |
| `--fm4_language=<code>` | The game's language (see [Languages](#languages)) |
| `--fm4_config_root=<folder>` | Where `graphics.toml`, `controls.toml`, `gameplay.toml` and `wheel.toml` live (default: the state folder's `config`) |
| `--fh1_async_readbacks=false` | Turn off asynchronous readbacks, if you ever see a corrupted texture |
| `--fullscreen=false` | Start in a window; **Alt+Enter** switches while you play. In the launcher: [WINDOWED](windowed.md) |
| `--fm4_aspect_ratio=auto` | Auto follows the screen in fullscreen and the window when windowed. Choose `16:9`, `16:10`, `21:9` or `32:9` to fit that shape inside the screen or start a window of that shape. See [Ultrawide and 16:10](aspect-ratio.md). |
| `--window_width=<n>`, `--window_height=<n>` | The window's size, multiplied by Windows' display scale (at 150 %, 1600 opens 2400 pixels wide). In the launcher, WINDOW SIZE is in real pixels |
| `--present_letterbox=false` | Turn on STRETCH TO FILL. The default is `true`, which keeps the picture in proportion. |
| `--window_aspect_ratio=16:9` | The shape the window keeps while resized and at its start (the default); `free` lets you resize it freely. It overrides the shape ASPECT RATIO gives the window |
| `--vulkan_present_via_dxgi=true` | Present through DXGI, for [frame generation tools](#frame-generation); Windows only |
| `--pad_rumble_strength=0..200` | Controller vibration in percent of the game's own (`100`); above 100 each motor tops out at full speed, `0` turns it off. In the launcher: SETTINGS → VIBRATION STRENGTH |
| `--wheel_enabled=true` | Play with a racing wheel. In the launcher: WHEEL → Use a racing wheel ([Racing wheels](wheels.md)) |
| `--wheel_ffb_strength=0..100` | Force feedback strength in percent (`85`). In the game: PC OPTIONS → WHEEL → STRENGTH |
| `--wheel_ffb_constant=0..200` | The steering force in percent (`100`). In the game: PC OPTIONS → WHEEL → STEERING WEIGHT |
| `--wheel_ffb_centre=0..100` | Makes small steering forces stronger, so the wheel does not feel empty around the centre (`0` off). In the game: PC OPTIONS → WHEEL → CENTRE FEEL |
| `--wheel_ffb_jolt=0..100` | Softens sudden jumps of the steering force, such as gear changes (`0` off). In the game: PC OPTIONS → WHEEL → SMOOTH JOLTS |
| `--wheel_handbrake=axisN` | The handbrake's axis, as the launcher's WHEEL set-up stores it (`[device\|][+\|-]axisN`); empty for none |
| `--pad_chord_game_menu=BACK+START` | Controller buttons held together that open PC OPTIONS (`A`, `B`, `X`, `Y`, `LB`, `RB`, `LS`, `RS`, `BACK`, `START`, `UP`, `DOWN`, `LEFT`, `RIGHT` joined by `+`); empty turns it off |

## Custom soundtrack

Open launcher SETTINGS → CUSTOM SOUNDTRACK and choose separate **MENU MUSIC FOLDER**
and **RACE MUSIC FOLDER** locations, then SAVE and restart the game. Each folder is shuffled,
including its subfolders. MP3 and WAV (16-bit PCM or 32-bit float) are supported.

The game controls music timing, activity fades and music volume. Starting or restarting a race,
or switching between menus and racing, chooses a fresh shuffled track. Between songs, music
fades out for 2 seconds, stays silent for 0.5 seconds, then fades in for 2 seconds. Engine
sounds and other effects keep playing normally. Choose **ORIGINAL MUSIC** for either folder
to restore that part of the original soundtrack. An empty or unreadable folder also uses
the original soundtrack.

The equivalent command-line options are `--fm4_menu_music_folder="D:\Music\Menus"` and
`--fm4_race_music_folder="D:\Music\Racing"`. Leave an option unset or empty for original music.

## Languages

`--fm4_language` takes `en-US` (default), `en-GB`, `fr`, `de`, `it`, `es`, `es-MX`, `pl`,
`ru`, `ja`, `ko`, `zh-TW`, `pt-BR`, `cs`, `hu` or `nl`.

The game shows every language on Disc 1. Korean, Traditional Chinese, Brazilian Portuguese,
Czech, Hungarian and Dutch have no voice-over of their own and keep the English one. With the
keyboard, some prompts keep the controller's wording in languages other than English.

## `-Compat`

`tools\run.ps1 -Compat` turns off every rendering shortcut of this project and uses the
console's graphics settings. If something looks wrong, compare with a `-Compat` launch: if it
looks the same there, it is most likely the game's own look.

## Frame generation

Lossless Scaling and NVIDIA Smooth Motion do not see frames presented through the Vulkan
swapchain. `--vulkan_present_via_dxgi=true` presents through DXGI instead, and both tools then
work; in the launcher it is SETTINGS → ADVANCED → **PRESENT THROUGH DXGI**. It is off by default
because Smooth Motion's frame pacing does not look right with it yet. Windows only: the macOS
and Linux launchers do not offer **PRESENT THROUGH DXGI**.

**Debug and A/B options**: switches of individual rendering fixes, debug views of the
upscaler's inputs and renderer diagnostics are listed in [DEBUG_OPTIONS.md](../DEBUG_OPTIONS.md).

## Setting options and debugging

Every option above and in [DEBUG_OPTIONS.md](../DEBUG_OPTIONS.md) is a setting of the game's
executable, written `--name=value`; an on/off option also takes `--name` for true and
`--no-name` for false (`--no-fm4_skip_intro`). There are four ways to set one; the examples set
`present_upscaler_view` (a debug view of the upscaler's motion input) and
`present_upscaler_object_motion`.

### With the launcher: COMMAND-LINE OPTIONS

SETTINGS → ADVANCED → **COMMAND-LINE OPTIONS** takes options as you would type them after the game on
a command line, separated by spaces; quote a value with spaces (`--fm4_dlc_packages="D:\My DLC"`):

```text
--present_upscaler_view=motion --present_upscaler_object_motion=false
```

SAVE keeps them for every start, until you clear the field. They are added to the game's command
line, so they beat every other way below; an option the launcher passes itself (a SETTINGS row,
COMPAT MODE's list, even a path) is replaced by yours, not repeated. `data\logs\launcher.log`
lists them at each start.

### With the launcher: environment variables

The game the launcher starts inherits its environment, and the
game reads every option from a variable named `REX_` plus the option's name in capitals:
`present_upscaler_view` is `REX_PRESENT_UPSCALER_VIEW`. Save this as `debug.bat` beside
`FM4StaticRecompLauncher.exe`, **close the launcher**, and start `debug.bat`:

```bat
@echo off
set "REX_PRESENT_UPSCALER_VIEW=motion"
set "REX_PRESENT_UPSCALER_OBJECT_MOTION=false"
start "" "%~dp0FM4StaticRecompLauncher.exe"
```

The variables reach only the launcher that `debug.bat` starts, and the games it starts; a
launcher that is already open keeps its own environment. To go back, close the launcher and
start it as usual. From PowerShell the same is:

```powershell
$env:REX_PRESENT_UPSCALER_VIEW = 'motion'
& D:\FM4\FM4StaticRecompLauncher.exe
```

### A config file: `fm4_static_recomp.toml`

The game reads `fm4_static_recomp.toml` from the folder of `fm4_static_recomp.exe`, one
`name = value` per line, strings in quotes:

```toml
present_upscaler_view = "motion"
present_upscaler_object_motion = false
```

That folder is `out\build\win-amd64-release` in a manual install, and
`data\source\<version>\out\build\win-amd64-release` under the launcher, where each update
builds a new version folder without the file: copy it over after an update.

### The command line (manual install)

`tools\run.ps1` passes everything after its own parameters to the game:

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File tools\run.ps1 -GameRoot D:\FM4\disc1 `
    --present_upscaler_view=motion --present_upscaler_object_motion=false
```

`run.ps1` also works in a launcher install, from `data\source\<version>` with
`-GameRoot ..\..\game`, but it then plays with its own save, settings and shader cache in
`.local\state` there, not with a launcher profile.

### Which value wins

From lowest to highest: the built-in default, `fm4_static_recomp.toml`, an environment variable,
the command line. Two exceptions:

- **GRAPHICS page settings** (`present_effect`, `resolution_scale`, `fm4_race_msaa` and the
  other rows) are saved to `graphics.toml`, which is applied after all three and beats the
  file and environment variables; only the command line beats it. Change those on the
  GRAPHICS page or in the launcher's GRAPHICS. `graphics.toml` (`data\config\graphics.toml`
  under the launcher, `.local\state\config\graphics.toml` in a manual install) belongs to that
  page, not to the options above: do not add other options to it.
- **The launcher's own options** are passed on its command line and beat environment
  variables: the paths, `user_name`, `fm4_language`, `fm4_skip_intro`, `fh1_async_readbacks`,
  `vulkan_present_via_dxgi`, `fm4_frame_rate` (30 FPS (DIAGNOSTIC)), `fm4_show_fps`,
  `controller_vibration`, `pad_rumble_strength`,
  `fm4_audio_compatibility`, `fm4_audio_pop_fix`, `fm4_keep_music_on_crash`, `fm4_skip_title_screen`, `fm4_music_filter`, the two music folders, `fullscreen`, `window_width`,
  `window_height`, `fm4_car_min_substeps` on Project Forza Plus 4, and COMPAT MODE's list. Set those in its SETTINGS, or replace one in COMMAND-LINE OPTIONS.

### Checking that an option took effect

Most options log nothing when set, and **a misspelt name is ignored without a message**
everywhere, so copy names from the tables and check the effect itself. The game's log (below)
shows some:

- an option the game sets to its own value at start logs `Built-in default: <name> = <value>`;
  when your value is in effect, that line is missing for it;
- a GRAPHICS page setting given on the command line logs
  `Graphics settings: <name> comes from the command line`, and its row says
  "Set by a launch option for this session."

### Logs and crash reports

| | Launcher | Manual install |
|---|---|---|
| Game log | `data\logs\runtime.log` (LOGS opens the folder) | `.local\state\logs\runtime.log` |
| Launcher log | `data\logs\launcher.log` | - |
| Setup log | `data\source\<version>\.local\logs` | `.local\logs` (`setup-error.json`) |
| Crash report | `data\reports` | - |

`run.ps1` starts `runtime.log` afresh at each launch; the launcher appends to it, so the
newest launch is at its end. Past 5 MB the older lines move to `runtime.1.log`,
`runtime.2.log` and so on beside it. On Windows, when the game stops abnormally, the launcher offers
REPORT CRASH: it packs the end of that launch's log, with folder paths, your Windows user name
and gamertag removed, into a ZIP in `data\reports` (REPORT FOLDER opens it) and opens a
prefilled GitHub issue to attach it to (see [Reporting issues](reporting-issues.md)).
