# Experimental Linux support

[← Back to the README](../README.md)

Download **`FM4StaticRecomp.flatpak`** from [Releases](https://github.com/i2kiselev/fm4-static-recomp/releases) for Linux x86-64, including Steam Deck.
The launcher builds the game from your own [supported Disc 1](../README.md#supported-game).
Disc 2 is optional. No game files are included.

## What you need

- A Vulkan GPU and its driver, Flatpak, and an internet connection during setup.
- **21 GiB free** for a first install or if the launcher asks you to choose Disc 1 again.
  This includes 8 GiB to copy Disc 1 and 13 GiB to build the game. If setup has already copied
  Disc 1, it checks for the remaining 13 GiB before building. Allow another 2.7 GiB for Disc 2
  or 9.1 GiB for Project Forza Plus 4 if you still need to install them.
- **5 GiB free** for a launcher update that can reuse your installed game files, including a retry.
  This includes 2 GiB of spare room. The previous version stays available for rollback.
- About 7 GB of free RAM while compiling. Close other apps or reduce the build jobs if memory runs low.

## Installing the Flatpak

Already using a Linux preview? Check [Moving from the old Flatpak](#moving-from-the-old-flatpak)
before opening the new launcher.

1. On Steam Deck, switch to **Desktop Mode**. Save `FM4StaticRecomp.flatpak` in **Downloads**.
2. Open a terminal in **Downloads** and run

   ```sh
   flatpak install --user ./FM4StaticRecomp.flatpak
   ```

   Accept the prompts. The first install downloads the shared Freedesktop SDK from Flathub
   (about 600 MB). The Flatpak includes the compiler and uses the SDK's build tools.
3. Open **FM4 Static Recomp** from the app menu. Choose your Disc 1 folder or ISO and follow
   the launcher prompts. Setup downloads the ShiftGlue SDK (about 200 MB) and other dependencies,
   builds the game and prepares the shader cache. The SDK download can take a while without
   moving the progress bar.
4. Press **PLAY**. On the first start, wait for shader compilation before the title screen.
   The time depends on your hardware and driver.

The Flatpak has read-only access to your discs in your home folder and on removable drives
(`/run/media`, `/media`, `/mnt`). To remove it **and delete all its data, including saves**, run
`flatpak uninstall --user --delete-data io.github.i2kiselev.FM4StaticRecomp`.

The author tested the Flatpak on Fedora 44. Players installed earlier Flatpaks and ran races
on Steam Deck (SteamOS and Bazzite) and a Steam Machine in Desktop Mode.
See [Testing status](#testing-status) for what still needs checking.

A Disc 2 folder chosen through the Flatpak's file chooser can lose its path later (`Disk 2 is no
longer available`). Choose Disc 2's `content` folder instead, or choose the folder again under
CONTENT.

## Advanced alternative without Flatpak

Use the launcher archive if you manage your own build packages. Flatpak users can skip to
[Where the game data goes](#where-the-game-data-goes).

Install the packages for your distribution. Manjaro and EndeavourOS use the Arch list.

  **Fedora:**

  ```sh
  sudo dnf install python3 git clang lld cmake ninja-build vulkan-loader-devel vulkan-headers vulkan-tools libX11-devel libXext-devel libXrandr-devel libXcursor-devel libXi-devel wayland-devel libxkbcommon-devel mesa-libGL-devel libXScrnSaver-devel libXfixes-devel libXtst-devel alsa-lib-devel pulseaudio-libs-devel pipewire-devel pipewire-jack-audio-connection-kit-devel dbus-devel ibus-devel systemd-devel mesa-libEGL-devel mesa-libGLES-devel mesa-libgbm-devel libdrm-devel wayland-protocols-devel libdecor-devel libusb1-devel
  ```

  **Arch:**

  ```sh
  sudo pacman -S --needed python git clang lld cmake ninja pkgconf vulkan-icd-loader vulkan-headers vulkan-tools libx11 libxext libxrandr libxcursor libxi wayland libxkbcommon mesa libxss libxfixes libxtst alsa-lib libpulse pipewire pipewire-jack dbus ibus systemd libdrm wayland-protocols libdecor libusb
  ```

  If Vulkan is missing, install the driver for your GPU. On Arch, use `vulkan-radeon` for AMD or `vulkan-intel` for Intel.

  **Ubuntu** (and Ubuntu-based distributions such as Linux Mint and Pop!_OS):

  ```sh
  sudo apt install python3 git clang lld cmake ninja-build pkg-config libvulkan-dev vulkan-tools mesa-vulkan-drivers libx11-dev libx11-xcb-dev libxext-dev libxrandr-dev libxcursor-dev libxi-dev libwayland-dev libxkbcommon-dev libgl-dev libxss-dev libxfixes-dev libxtst-dev libasound2-dev libpulse-dev libpipewire-0.3-dev libjack-jackd2-dev libdbus-1-dev libibus-1.0-dev libudev-dev libegl-dev libgles-dev libgbm-dev libdrm-dev wayland-protocols libdecor-0-dev libusb-1.0-0-dev
  ```

  Ubuntu 24.04's default clang (18) is too old for this code, so on 24.04 also run
  `sudo apt install clang-20`; the build uses it automatically.

- The launcher has .NET built in but needs OpenSSL 3. Fedora 45 and Arch ship OpenSSL 4, so also run:

  **Fedora:** `sudo dnf install 'libssl.so.3()(64bit)'` (installs openssl3-libs on Fedora 45; already there on Fedora 44)

  **Arch:** `sudo pacman -S --needed openssl-3`

  **Ubuntu:** `sudo apt install libssl3t64` (normally already installed)

### Installing the archive

1. Download `FM4StaticRecomp-Launcher-linux-x64.tar.gz` and unpack it in a normal folder in your
   home directory (not `/tmp`: the launcher refuses temporary folders):

   ```sh
   tar -xzf FM4StaticRecomp-Launcher-linux-x64.tar.gz
   cd FM4StaticRecomp-Launcher-linux-x64
   python3 check-system.py
   ```

   `check-system.py` checks the build packages, OpenSSL 3, the Vulkan GPU and disk space, and
   prints the install command for anything missing (`dnf` on Fedora, `pacman` on Arch, `apt` on Ubuntu). Setup runs the same check before it builds.
2. Optionally, `./add-to-app-menu.sh` puts the launcher in your desktop's app menu (run it again
   after moving the folder; `--remove` takes it out). Start the launcher from the menu or with
   `./FM4StaticRecompLauncher`.
3. Point the launcher at your Disc 1 (an extracted disc folder or an `.iso`) and let it install.
   Setup downloads and builds the pinned ShiftGlue SDK, then compiles the game. First build: about
   6 minutes on a desktop Ryzen-class CPU, about 13 minutes on a Core i3-1215U laptop.
4. Press **PLAY**. The progress bar follows the compile file by file.

## Where the game data goes

The launcher keeps the game data (the build, settings and profiles) in a `data` folder beside the
launcher. The Flatpak keeps it in `~/.var/app/io.github.i2kiselev.FM4StaticRecomp/data/data`.

## Moving from the old Flatpak

Earlier previews used a different app ID. If you have a folder called
`~/.var/app/io.github.waterbiscuit5.FM4StaticRecomp/data/data`, the new launcher will look
in a different folder. Copy your installation once to keep your discs, settings and saves.

1. Close the game and launcher. Back up your profiles. Install the new Flatpak using steps 1–2
   above. Leave both launchers closed.
2. In your file manager, press **Ctrl+H** to show hidden folders. Open the old folder above.
   Copy its contents **except** the `source` folder. Leave the originals in place. Allow space
   for the copy and another 13 GiB for the build.
3. In your home folder, open `.var/app/io.github.i2kiselev.FM4StaticRecomp/data/data`.
   Create any missing folders. Paste the files there. If that folder already contains a
   different installation, stop before pasting to avoid overwriting it.
4. To open the new launcher while both are installed, run
   `flatpak run io.github.i2kiselev.FM4StaticRecomp`. Wait for the game to rebuild.
   Check your profile and load your career before removing the old preview. If you set a
   separate **SAVES FOLDER**, check that setting too.

## Updating

If you still use the old Flatpak ID, follow [Moving from the old Flatpak](#moving-from-the-old-flatpak)
for this update.

Back up your profiles first. On Steam Deck switch to **Desktop Mode**.

1. For a stable release, click **CHECK FOR UPDATES**, **UPDATE TO**, then **DOWNLOAD AND VERIFY**.
   Choose **SHOW IN FOLDER** after verification. If the folder does not open, use the path
   shown in the launcher. For Flatpak the downloads are under
   `~/.var/app/io.github.i2kiselev.FM4StaticRecomp/data/data/downloads/` in a version folder.
   For an archive install, open `data/downloads/` beside the launcher.
2. Close the game and launcher.
3. For **Flatpak**, open a terminal in the folder containing the verified file and run

   ```sh
   flatpak install --user ./FM4StaticRecomp.flatpak
   ```

   Accept the update and keep the existing app data.
   For an **archive** install, extract `FM4StaticRecomp-Launcher-linux-x64.tar.gz`.
   Copy the contents of the extracted folder into your current launcher folder, replacing
   matching files. Keep the existing `data` folder.
4. Open the launcher. A changed source package builds automatically, even for another
   0.4.0 preview. You can keep playing the previous build. Choose **RETRY** if the build fails.

For a preview, or if you still have an older launcher such as `0.4.0-linux-test.3`, download
the matching package from [Releases](https://github.com/i2kiselev/fm4-static-recomp/releases)
yourself and follow steps 2–4. You can keep the installed discs and settings.
Linux updates still need testing on players' systems.

## Settings and keys

See [Launcher](launcher.md) for the launcher's pages and [Keyboard](controls.md) for the keys.
Menus work with a controller and with the keyboard.

If you use **MangoHud**, turn off the game's FPS overlay. The two overlays can conflict.
In the launcher, open **SETTINGS → ADVANCED**, turn off **SHOW FPS** and press **SAVE**.
If the game's FPS counter is already visible while you play, press **F3** to hide it.

## Comparing performance on Linux

By default, the game lets Linux choose where its threads run, including on Steam Deck.
To compare thread placement, open **SETTINGS → ADVANCED** in the launcher and find
**COMMAND-LINE OPTIONS**. Keep any unrelated options. Use one row at a time, press **SAVE**
and launch the game again. If you previously set either option in `fm4_static_recomp.toml`,
remove those entries before testing.

| Test | What to enter | How the game assigns work |
|---|---|---|
| A | `--gpu_recorder_own_core=true` | Tries to reserve one physical core for recording GPU commands |
| B | Remove both test options | Lets Linux choose where the threads run (default) |
| C (Steam Deck) | `--linux_thread_cores=auto` | Tries the SDK's Steam Deck layout if the device and CPU layout match |

Drive the same race once to warm the cache. Repeat it several times per row with the same car,
view, graphics settings, power limit and frame cap. Keep the same FPS display or frame-time
measurement throughout. Note FPS and stutters. Before starting the next test, copy the lines
containing `GPU recorder:` and `thread_cores` from `logs/runtime.log` in the
[data folder](#where-the-game-data-goes). They show which layout actually ran. Remove both
test options and save to return to the default.

## What is different from Windows

**Launcher.** Linux uses Vulkan. Automatic launcher updates, **REPORT CRASH** and
**PRESENT THROUGH DXGI** are Windows-only. Linux skips the Microsoft licence screen.
Project Forza Plus 4 still needs Linux testing.

**Upscalers.** DLSS is not available on Linux, whatever the GPU: the port builds its DLSS provider
for Windows only. FSR 4 is not available either: AMD ships its runtime for Windows only. The **UPSCALER** row shows the options available on your GPU.

| | Linux |
|---|---|
| FSR 1 spatial upscaling | Built-in presenter shaders |
| FSR 2 temporal upscaling | FidelityFX 2.3.3 runtime, built from source |
| FSR 3 temporal upscaling | FidelityFX 3.1.4 runtime, built from source |
| FSR 4 temporal upscaling | Unavailable: AMD ships its runtime for Windows only |
| NVIDIA DLSS / DLAA | Unavailable: the port builds its DLSS provider for Windows only |
| Frame generation | Not part of the port on any system |

**Shaders.** Setup builds the shader cache from your disc, so the first start prepares the shaders
for your GPU before the title screen, with a progress bar; how long that takes depends on your
hardware and driver. Should that step fail, the game compiles shaders while you play, and the first
races can stutter briefly.

**[Racing wheels](wheels.md).** As on Windows, steering, pedals and buttons come
through SDL. Force feedback depends on the wheel's driver on Linux: when the wheel has none there,
the game's log says `has no force feedback; rumble only` and the wheel plays without forces. No wheel
has been tested on Linux yet.

**Development tools.** The free camera can read `freecam.txt` in the data folder.
The control channel, scripted controller input, F8 and the flight keys require Windows.
**COPY CAMERA POSITION** can appear on Linux, but it cannot write to the clipboard.

**A case-sensitive file system.** The launcher installs Disc 1 with the folder spelling the game
opens (`Media`). If you build from source by hand, point `--game-root` at the folder the launcher
installed (`<data>/game`), or at a disc folder whose top folder is spelled `Media`: a Rev 1 Europe
disc spells it `MEDIA`, and the game then finds none of its shaders.

## Known issues

- On KDE Plasma Wayland the game opens on the monitor under the mouse pointer; keep the pointer on the screen you want.
- Setup runs the game once to write its settings list, which needs a screen: it fails if no monitor is connected.

## Audio

On Linux the game picks SDL's PulseAudio backend (works through PipeWire's pipewire-pulse), because SDL's native PipeWire backend gives robotic static with the game's 6-channel audio. Override with the environment variable `SDL_AUDIO_DRIVER`.

## Build from source

Each separate stage checks for 4 GiB free in the checkout before starting. Check again before
the game stage because the SDK stays on disk. The standalone `check-system.py` checks for the
full 13 GiB in the current folder.

`--game-root` is the folder with `default.xex`. Prefer the one the launcher installed
(`<data>/game`), whose folders have the spelling the game opens. A disc folder extracted by hand
works too when its top folder is spelled `Media`: a Rev 1 Europe disc spells it `MEDIA`, and the
game then finds none of its shaders (`setup-linux.py` warns about it).

```sh
python3 linux/setup-linux.py --stage sdk
python3 linux/setup-linux.py --stage game --game-root /path/to/game
bash linux/run-linux.sh --game-root /path/to/game
```

The game build prepares shaders in `.local/state/cache` for `run-linux.sh`. Check
`.local/logs/linux-shaders.log` if setup says the cache could not be written.

`run-linux.sh` starts the game with `--fm4_skip_intro=true`, as the launcher does, unless its flags say otherwise.

Unit tests:

```sh
python3 linux/setup-linux.py --stage tests [--game-root /path/to/disc1]
```

Launcher: needs Fedora's dotnet-sdk-8.0 (`sudo dnf install --repo=fedora --repo=updates dotnet-sdk-8.0`); `dotnet test launcher/Fm4StaticRecomp.Launcher.sln`.

Package:

```sh
python3 linux/package-launcher-linux.py
```

It writes `out/launcher-linux/FM4StaticRecomp-Launcher-linux-x64.tar.gz`.

The pinned SDK already contains the race-loading fix. Setup detects it and skips the older Linux patch.

## Testing status

The port's author tested the 0.3.3 code on Fedora 44 (AMD Radeon RX 6750 XT, RADV driver, KDE
Plasma Wayland) and Fedora 45 (Intel Alder Lake laptop graphics, Mesa 26.2.6, 16 GB RAM): builds;
boots to the title screen; menus; finished races and career events; saves and reloads; full install
through the launcher on a clean Fedora 45 laptop. Not compared with the Windows build on the same
hardware.

Steam Deck players tested earlier previews on SteamOS and Bazzite. Their feedback led to
changes in 16:10 menus, shader preparation, free space checks and how the game uses the CPU.
Those changes and the [move from the old Flatpak](#moving-from-the-old-flatpak) still need
testing on those systems. Game Mode, wheel support and force feedback, quick restart,
fast post-race screens, starting on the main menu and the development tools also need
testing on Linux.
