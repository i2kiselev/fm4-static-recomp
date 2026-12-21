# Ultrawide and 16:10

[← Back to the README](../README.md)

**For fullscreen, leave GRAPHICS → ASPECT RATIO on Auto.** The game uses your screen's own
shape from 16:10 to 32:9. On a 3440×1440 monitor you see more of the track on both sides
of the car. On a 1280×800 Steam Deck screen you see more above and below.

## Choosing a shape

In the launcher, open **GRAPHICS**, choose **ASPECT RATIO** and click **SAVE**. While
playing, press **F6** or hold **BACK + START** together, change the same row in **GRAPHICS**
and press **Y** for **SAVE & APPLY**. The picture changes straight away.

| What you want | What to choose |
|---|---|
| Fill the screen when racing | **Auto** in fullscreen |
| Race in the original console framing | **16:9**. On an ultrawide monitor this leaves black bars at the sides. |
| Fill the screen with a fixed shape | Choose the shape and turn on **STRETCH TO FILL**. Cars may look wider or taller. |
| Try a wider view on a 16:9 monitor | **21:9** or **32:9**. In fullscreen the bars go above and below the picture. |
| Play in a wide or tall window | Turn on **WINDOWED** in the launcher, choose **21:9**, **32:9** or **16:10**, then pick **WINDOW SIZE**. Auto starts with a 16:9 window. |

With **STRETCH TO FILL** off (the default), the game fits the chosen shape inside the screen and leaves the rest black.
**RESOLUTION SCALE** and **UPSCALER** go by the size of that picture. For example, a 21:9
picture on a 2560×1440 screen has fewer than 1440 lines, so a 2x render (2560×1440) no
longer fits for [upscaling](upscalers.md#quick-start). Choose 1x to use the upscaler.
Turning on **STRETCH TO FILL** uses the full screen or window for upscaling. It keeps the
same view of the track and stretches the picture to the edges. Remove any
`--present_letterbox` launch option to use the saved setting at startup.

See [Playing in a window](windowed.md) for window sizes and resizing.

## Which views change

With **Auto** and **STRETCH TO FILL** off, the game adapts these views to your display.

- **Races and replays** show more of the scene. The car keeps its proportions. The race
  displays move towards the edges of the picture.
- **Quick Race, the garage and Autovista** use the extra width for the showroom and the
  lists of cars and tracks. In Career, the World Tour map, Event List, upgrades, tuning
  and paint screens also use the extra space.
- **Split-screen** also uses the extra width in races, the lobby and car selection.
  The two players keep their separate views.
- **16:10** uses the full height in Career, World Tour, the Upgrade Shop and Replay Theater.
  The title screen, main menu and World Tour posters trim the sides of the artwork to fit.
- **Movies** keep their original framing. Some menus still use 16:9, so black bars can
  appear on those screens even when the race fills your display. The first World Tour
  introduction uses a centred 16:9 picture while its opening message is on screen.

On a 16:10 screen you may see thin black bands across the grid when choosing a car.
If they get in the way, choose **16:9** and switch back to **Auto** for the race.

## Photo Mode

**Choose 16:9 before taking a photo you want to keep.** The game still saves a full-size
photo at 1280×720. An ultrawide shot is squeezed into that file. If an older photo looks
stretched in **View Photos**, switch back to 16:9 to view it.

For a picture as wide as your monitor, use your computer's screenshot shortcut while the
shot is on screen.
