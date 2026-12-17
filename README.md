# Glover • Native PC Port

**An unofficial, playable x86-64 port of the Nintendo 64 version of *Glover*.**
The original game logic compiles directly to native PC code. OpenGL draws the
world, SDL3 handles input and audio playback, and the game reads its levels,
models, textures, and music from your own cartridge dump. No emulator is required.

This fork builds on **[0perand9’s matching decompilation of Glover](https://github.com/0perand9/glover-decomp)**.
Development of the PC port is **AI-assisted**.

> [!WARNING]
> **Here be dragons!** We haven’t completed a full playthrough of the PC port yet.
> All 48 levels have run in automated tests without graphics, but you may still
> encounter broken puzzles, crashes, or bugs that block progress.

[Build and play](#build-and-play) · [Controls](#controls) · [Port guide](port/README.md) · [Original decompilation](DECOMPILATION.md)

## What’s new on PC

| | |
| --- | --- |
| **Display** | Choose classic 4:3 or widescreen that follows your window, with the HUD anchored to the corners. Render at window resolution or at 1×, 2×, 4×, or 8× the original resolution. |
| **Motion** | Optional interpolation follows your monitor’s refresh rate or a custom FPS target while gameplay keeps its original timing. |
| **Camera** | Rotate with the right stick, adjust sensitivity and inversion, or turn off automatic rotation. Scripted shots still take over when needed. |
| **Controls** | Rebind keyboard and gamepad inputs in-game. Adjust stick deadzones and sensitivity. |
| **Saves** | Continue from a local save with automatic backup recovery. Settings persist alongside it in `config.ini`. |

## Build and play

**Windows x64 public alpha:** Download `Glover-PC-Port-Windows-x64.zip` from
**Assets** on the [alpha release page](https://github.com/Bunie89/Glover-PC-Port/releases/tag/v0.1.0-alpha.1).
No GitHub sign-in is required. Extract the entire ZIP, put your own Glover
(USA, revision 0) dump beside `Play.cmd` as `baserom.us.z64`, and double-click
`Play.cmd`. SDL3 is included; your graphics driver needs OpenGL 3.3 support.

**Development builds:** Sign in to GitHub and download the Windows ZIP from
a successful [port workflow run](https://github.com/Bunie89/Glover-PC-Port/actions/workflows/port.yml).
The same setup steps apply. **Code → Download ZIP** is source code only.

### 1. Supply your own ROM

No ROM or extracted game assets are included. You can compile without a ROM.
To play, place your own **Glover (USA, revision 0)** dump in the repository
root as `baserom.us.z64`.

| Expected `.z64` dump | Value |
| --- | --- |
| Size | 8,388,608 bytes (8 MiB) |
| SHA-1 | `270be17b3c8da9b88a7b99c2a545b0bce16837f4` |

The port verifies the dump at startup. You can also keep it outside the
repository and pass its path to `--rom`.

### 2. Install the build tools

**Windows:** Install [MSYS2](https://www.msys2.org/), open the **MINGW64**
terminal, and install the following packages:

```sh
pacman -S --needed mingw-w64-x86_64-{gcc,cmake,ninja,python}
```

**Linux:** Install GCC or Clang, CMake 3.28+, Ninja, Python 3.8+, and the
development packages for SDL3 3.2+ and OpenGL. Windowed play requires an
OpenGL 3.3-capable graphics driver.

### 3. Compile and launch

From the repository root, configure **Windows** with the official,
checksum-verified SDL3 download:

```sh
cmake -S . -B build-port -G Ninja -DCMAKE_BUILD_TYPE=Release -DGLOVER_WINDOWS_PACKAGE=ON
```

On **Linux**, configure with system SDL3:

```sh
cmake -S . -B build-port -G Ninja -DCMAKE_BUILD_TYPE=Debug
```

Then on either platform:

```sh
cmake --build build-port
./build-port/glover --rom baserom.us.z64 --game --window
```

To build the [portable Windows ZIP](port/README.md#portable-windows-build),
run `cmake --build build-port --target windows_zip`.

Keep `--game --window` in your launch command. Without `--game`, the
executable checks the assets and exits. If you can't open a window, check
that CMake reported `Native OpenGL renderer enabled`.

## Controls

| Action | Keyboard | Gamepad |
| --- | --- | --- |
| Move / navigate menus | W A S D | Left stick |
| A / confirm | X | Bottom face button |
| B / back | C | Right face button |
| Z | Left Shift | Left trigger |
| L / R | Q / E | Left / right shoulder |
| Start / pause | Enter | Start |
| D-pad | Arrow keys | D-pad |
| Camera | I J K L (C-buttons) | Right stick (free look) |

Open **Options → Enhancements** to customize the display, camera, controls,
audio, and system settings. Press **F11** to toggle fullscreen.

For smoother motion, enable interpolation in the Display menu or append
`--interpolate` to the launch command. Use `--fps 144` to request a specific
presentation rate. Run `./build-port/glover --print-paths` to find your
save, configuration, and logs.

## Development

The [PC port guide](port/README.md) covers launch flags, settings, and tests.
The [port roadmap](notes/PC_PORT_PLAN.md) tracks ongoing work. For the
original game’s internals, see the [game documentation](docs/README.md).
The [matching N64 build](DECOMPILATION.md) uses the separate `Makefile`.

When reporting a bug, include your OS, level, relevant settings, and steps
to reproduce it. Please remove personal paths from logs and leave ROMs and
extracted game data out of issues and pull requests.

## Credits and license

- **[SDL](https://www.libsdl.org/)** — windowing, input, and audio playback.
  The Windows package includes the unmodified SDL3 DLL and its zlib license.
- **[0perand9](https://github.com/0perand9)** — the original
  [Glover decompilation](https://github.com/0perand9/glover-decomp), matching
  build, tools, and technical documentation that made this port possible.
- **AI assistance** — AI tools assisted with implementation, debugging,
  testing, and documentation for this fork. The upstream project describes
  its own process in the [original README](DECOMPILATION.md).

See [LICENSE](LICENSE) for the CC0 1.0 dedication covering the project's
own work. *Glover* and its game assets belong to their respective rights
holders. This is an independent fan project.
