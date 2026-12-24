<h1 align="center">
  <img src="docs/images/logo.png" alt="Play" width="440">
</h1>

<p align="center">
  A PlayStation 2 emulator for Windows, macOS, Linux, Android, iOS and the web browser.
</p>

<p align="center">
  <a href="https://github.com/awest813/Play-/actions/workflows/tests.yaml"><img src="https://github.com/awest813/Play-/actions/workflows/tests.yaml/badge.svg?branch=master" alt="Tests"></a>
  <a href="https://github.com/awest813/Play-/actions/workflows/build-js.yaml"><img src="https://github.com/awest813/Play-/actions/workflows/build-js.yaml/badge.svg?branch=master" alt="Web build"></a>
  <a href="License.txt"><img src="https://img.shields.io/badge/license-BSD--2--Clause-blue" alt="License: BSD 2-Clause"></a>
</p>

- **No BIOS file needed.** Play emulates the console's BIOS itself. Running a
  dump of your own console's BIOS is optional and
  [still in development](docs/BIOS.md).
- **One emulator everywhere.** The same core and the same save files on every
  platform, and as a libretro core.
- **Vulkan and OpenGL** renderers, with upscaling on Vulkan.
- **Arcade games** for the [Namco System 2x6](docs/ARCADE.md).

Games aren't included: use disc images of your own. ISO, CSO, CHD, ISZ, CUE and
MDS images work, and so do `.elf` programs.

## Getting it

There are no releases yet. Every push is built, and the results can be
downloaded with a GitHub account: open the
[Actions](https://github.com/awest813/Play-/actions?query=branch%3Amaster) page,
choose the build for your system, then its latest successful run, and look under
*Artifacts*.

| System | Build | Notes |
|---|---|---|
| Windows | Build Windows | An installer, 64-bit or 32-bit |
| macOS 13 or later | Build macOS | Apple silicon and Intel. macOS [asks for permission](docs/MACOS.md) the first time |
| Linux | Build Linux | An AppImage for x86-64 |
| Android 5 or later | Build Android | An APK |
| iOS | Build iOS | Needs JIT, which iOS restricts: [read this first](docs/IOS.md) |
| Chromebook | | [Three ways](docs/CHROMEBOOK.md) to run it |
| Web browser | Build JavaScript | [About the web version](docs/WEB.md). Chrome, Edge or Firefox |

## Playing

Open a disc image from the menu, or add the folder that holds your games to the
library. Keyboard, controller and touch controls can be used, depending on the
system.

On Windows, macOS and Linux, Play also takes these options:

| Option | |
|---|---|
| `--disc <file>` | Start a disc image |
| `--elf <file>` | Start an ELF program |
| `--arcade <id>` | Start an arcade game |
| `--state <slot>` | Load a save state |
| `--fullscreen` | Start in full screen |

Many games work, but not all of them. The original project's
[compatibility tracker](https://github.com/jpd002/Play-Compatibility) has
reports for each game.

## Building

[docs/BUILDING.md](docs/BUILDING.md) covers every platform. On Linux, with Qt
and the packages listed there:

```
git clone https://github.com/awest813/Play-.git
cd Play-
cmake --preset linux-ninja
cmake --build --preset linux-ninja-release
```

## Documentation

| For players | For developers |
|---|---|
| [Settings](docs/SETTINGS.md) | [Building](docs/BUILDING.md) |
| [Save states](docs/SAVE_STATES.md) | [Coding guidelines](CONTRIBUTING.md) |
| [Renderers](docs/RENDERERS.md) | [Tests](tests/README.md) |
| [BIOS modes](docs/BIOS.md) | [Accuracy](docs/ACCURACY.md) and [timing](docs/TIMING.md) |
| [Arcade games](docs/ARCADE.md) | [Threads](docs/THREADING.md) and [performance](docs/PERFORMANCE.md) |
| [macOS](docs/MACOS.md), [iOS](docs/IOS.md), [Chromebook](docs/CHROMEBOOK.md), [web](docs/WEB.md) | [Overhaul plan](docs/OVERHAUL_PLAN.md) |

## Credits

This is a fork of [Play!](https://github.com/jpd002/Play-) by Jean-Philip
Desjardins and its contributors ([purei.org](https://purei.org)), and goes its
own way from there. It is available under the [BSD 2-Clause license](License.txt);
the libraries in `deps` have [their own](deps/VENDORED.md).

PlayStation is a trademark of Sony Interactive Entertainment. This project isn't
affiliated with Sony.
