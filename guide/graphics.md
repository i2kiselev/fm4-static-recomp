# Graphics settings

[← Back to the README](../README.md)

Choose **PC OPTIONS** just below **HUD** on the pre-race screen or in the pause menu.
When you leave PC OPTIONS, you return to the same menu. Choose **START RACE** to begin
or **RESUME** to keep driving.

You can also find **PC OPTIONS** in **Play Career → My Profile → Options**.
Press **F6** or hold **BACK + START** on a controller to open the game's settings screen
from either race menu or My Profile. Elsewhere those shortcuts open the same settings
in an overlay.

Both open on **GRAPHICS**. Click a tab or use **LB** and **RB** (**Q** and **E** by
default). For **FRAME RATE**, click the range or use **LEFT** and **RIGHT** for one frame
per second at a time. In the native menu you can also drag along the range.

Each row explains what the setting does and when changes take effect. An asterisk beside
a setting or a red mark in the overlay means you have a change to save. Choose **SAVE &
APPLY** in the footer (**Y** by default) to save to `config\graphics.toml` in the state folder.
Wait for the game to finish applying the changes. A [launch option](launch-options.md)
overrides a setting's starting value for that session only.

If you switch tabs or leave PC OPTIONS with unsaved changes, the game asks whether to save.
Choose **YES** (**Enter** or **A**) to save and continue, **CANCEL** (**Esc** or **B**) to
keep editing, or **NO** (**X** by default) to discard the changes on this tab and continue.

## Presets

GRAPHICS PRESET sets every row below it; changing one of them makes the preset CUSTOM.
FRAME RATE, FULLSCREEN, ASPECT RATIO, STRETCH TO FILL, RESOLUTION SCALE, UPSCALER and SHARPNESS are not part of a preset.

| Setting | Console | High | Ultra | Experimental |
|---|:---:|:---:|:---:|:---:|
| Showroom MSAA | 4x | 2x | 2x | 4x |
| Race MSAA | 2x | 2x | 2x | 4x |
| Anisotropic filtering | Game | 16x | 16x | 16x |
| Level of detail | Console | High | Ultra | Ultra |
| Scenery shadows | Off | Off | Off | On |
| Reflection updates | Console | Console | Every race | Double |
| Mirror | Console | Console | Full | Full |
| Soft particles | Off | Off | On | On |
| Crowds | Console | Console | Console | Every race |
| Post AA | Off | FXAA | FXAA Extreme | FXAA Extreme |
| Bloom | Console | Full rate | Full rate | Full rate |
| Motion blur | On | On | On | On |
| Depth of field | On | On | On | On |
| Car dirt | On | On | On | On |

## What each setting does

### Display

| Setting | Effect |
|---|---|
| FRAME RATE | Frame rate of races, menus and the showroom, 60 fps up to your display's refresh rate (at most 240). Pick a rate your PC holds (see [Benchmarks](performance.md#benchmarks)). Without G-Sync or FreeSync, pick the refresh rate or a whole fraction of it. How it works: [High frame rates](high-frame-rate.md). |
| FULLSCREEN | Switches between fullscreen and a window when you save in PC OPTIONS. **F11** and **Alt+Enter** switch immediately. The next start follows the launcher's WINDOWED setting. |
| ASPECT RATIO | Auto follows your screen in fullscreen and your window when windowed. Choose 16:9, 16:10, 21:9 or 32:9 to fit that shape inside the screen or start a window of that shape. Applies at once. See [Ultrawide and 16:10](aspect-ratio.md) for black bars, menus and Photo Mode. |
| STRETCH TO FILL | Off by default. Turn it on to stretch the chosen picture to the edges of the screen or window. Cars may look wider or taller. The upscaler uses the full output size. |
| VSYNC | Off by default, which suits G-Sync and FreeSync displays. Turn it on if you see tearing. |
| RESOLUTION SCALE | 1x to 4x of 1280x720 on each axis, up to 5120x2880. |
| WINDOWED, WINDOW SIZE | In the launcher only, at the top of its GRAPHICS: the game starts in a window of this size, in the shape ASPECT RATIO names (16:9 for Auto), and **Alt+Enter** switches between window and fullscreen while you play. RESOLUTION SCALE and UPSCALER then go by the window instead of your screen: with an upscaler chosen, turning WINDOWED on or picking a smaller size lowers a scale it cannot run at, shown as a change before SAVE. From the next start. More in [Playing in a window](windowed.md). |

### Anti-aliasing and textures

| Setting | Effect |
|---|---|
| UPSCALER | Off stretches the picture to your display. DLSS (NVIDIA RTX GPUs), FSR 4 (AMD Radeon RX 6000 or later, recent Ryzen APUs; Windows), FSR 2 or FSR 3 (any GPU) upscale it from the resolution scale with the game's depth and motion and smooth edges themselves, so MSAA and post AA are off while one runs. With the output at the render size they work as anti-aliasing alone (DLAA). FSR 1 (any GPU, light on the GPU) upscales and sharpens the finished picture, after MSAA and post AA, which stay on: for a 1080p screen at 1x, e.g. a handheld. They all only upscale: while one is chosen, RESOLUTION SCALE offers the scales up to the screen's size (1x and 2x on a 1440p display), and choosing one over a larger scale lowers the scale with it, shown as a change before SAVE & APPLY. The launcher's GRAPHICS follow the same rule for the display the launcher is on, or for WINDOW SIZE with WINDOWED on. A larger scale saved before, or a game window or screen smaller than that display, is downscaled without the upscaler: the row then reads e.g. `DLSS (OFF AT 3X)` and MSAA and post AA apply again. Applies at once; the MSAA change from the next screen. How they work and which to pick: [Upscalers](upscalers.md). |
| SHARPNESS | Sharpening after the upscaler: Off, or 10 % to 100 %; 30 % by default. FSR 1 always sharpens a little, even at Off; strong sharpening makes fences and fine nets (e.g. the 599 GTO's grille) shimmer, so keep it moderate. Applies at once. |
| DLSS PRESET | In the launcher only, while UPSCALER is DLSS: the DLSS model. Auto takes M where DLSS upscales by more than 1.8x on an RTX 40 or later GPU, else K; K, M, J and L pick one; Default leaves the choice to the DLSS runtime and the NVIDIA app's override. From the next start. |
| SHOWROOM MSAA | The game's own multisampling in the showroom, menus, pre-race, replays and photo mode: 4x as on the console, 2x or off. Fewer samples are faster and leave edge smoothing to the resolution scale. From the next screen. |
| RACE MSAA | The same in races, the countdown and the results: 2x as on the console (4x in races alone on track), 4x (heavy on the GPU) or off. From the next race. |
| POST AA | FXAA or FXAA Extreme over the finished picture; Extreme smooths and softens more. Off while DLSS, FSR 2, FSR 3 or FSR 4 runs; under FSR 1 it applies before the upscale, and its softening is upscaled too. |
| ANISOTROPIC FILTERING | Keeps textures sharp at grazing angles. Game keeps what the game asks for; 2x to 16x force it. |

### Scene detail

| Setting | Effect |
|---|---|
| LEVEL OF DETAIL | How far away, and for how many cars, detailed models stay in use. High moves the switch distances out about 1.4 times, Ultra about twice and keeps your own car on its best model. From the next race load. |
| REFLECTION UPDATES | How often car paint, glass and chrome reflections are redrawn. The console freezes them in 16-car races and split screen; Every race redraws them there too; Double redraws twice as much each frame. |
| MIRROR | Full draws the rear-view mirror every frame with up to 16 cars, where the console halves its rate and shows 6 cars in large races. |
| SCENERY SHADOWS | Experimental, only in the Experimental preset. Shadows of cones, barriers and other scenery in races, otherwise only in replays and photo mode. |
| CROWDS | Every race adds the crowds the console leaves out of 1- and 16-car races. |
| CAR DIRT | The dirt cars gather in a race. Off leaves cars clean. |

> [!WARNING]
> SCENERY SHADOWS has a known bug: a shadow vanishes or flickers as its object nears the edge
> of the screen, most visibly on large objects
> ([#3](https://github.com/i2kiselev/fm4-static-recomp/issues/3)).

### Effects

| Setting | Effect |
|---|---|
| SOFT PARTICLES | Smoke and dust fade into the ground and cars instead of cutting into them. |
| BLOOM | Full rate updates the glow every frame, where the console skips every second one in 16-car races. |
| MOTION BLUR | The speed blur on the road surface. |
| DEPTH OF FIELD | The focus blur of the showroom, pre-race and replay cameras and photo mode. |
