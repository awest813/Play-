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

<p align="center">
  <a href="#getting-it">Get it</a> ·
  <a href="#playing">Playing</a> ·
  <a href="#status">Status</a> ·
  <a href="#building">Building</a> ·
  <a href="#documentation">Documentation</a>
</p>

<p align="center">
  <img src="docs/images/library.png" alt="The game library, with a grid of covers and a panel about the selected game" width="820">
</p>

<table>
  <tr>
    <td width="42%"><img src="docs/images/web.png" alt="Play in a web browser, with its settings open"></td>
    <td width="58%"><img src="docs/images/touch.png" alt="Play on a phone's screen, with touch controls"></td>
  </tr>
</table>

<p align="center"><sub>The desktop app, a browser and a phone-sized screen. The games and their covers are made up; the picture is one of this project's own graphics tests.</sub></p>

## Why Play

- **Nothing to set up.** Play has its own BIOS, so all you need is a
  disc image of your game.
- **It runs where you are.** The same emulator on computers, phones and in a web
  page, and as a libretro core. A save state made on one opens on the others.
- **Sharper than the console.** Draw up to 16 times finer than a PS2, with
  scanlines, deinterlacing and integer scaling if you want them.
- **Sound that keeps up.** When a game runs below full speed, the sound is
  stretched instead of breaking up.
- **Controllers just work.** Plug one in while playing, and change any button.
  On computers, each game can have its own settings.
- **Checked against the real thing.** Every change runs 78 test programs, and
  72 of them give exactly what was recorded on a console.
- **Arcade games** of the [Namco System 2x6](docs/ARCADE.md), light guns and
  drums included.

## Getting it

**You need your own games.** None are included. ISO, CSO, CHD, ISZ, CUE and MDS
disc images work, and so do `.elf` programs.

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
library. These are the keys on a computer, and in the web version. All of them
can be changed.

| Pad | Key | Pad | Key |
|---|---|---|---|
| Directions | Arrows | Start, Select | Enter, Backspace |
| Cross, Circle | Z, X | L1, L2, L3 | 1, 2, 3 |
| Square, Triangle | A, S | R1, R2, R3 | 8, 9, 0 |
| Left stick | T, F, G, H | Right stick | I, J, K, L |

<details>
<summary>Command line options (Windows, macOS and Linux)</summary>

| Option | |
|---|---|
| `--disc <file>` | Start a disc image |
| `--elf <file>` | Start an ELF program |
| `--arcade <id>` | Start an arcade game |
| `--state <slot>` | Load a save state |
| `--fullscreen` | Start in full screen |

</details>

## Status

Many games work, but not all of them. The original project's
[compatibility tracker](https://github.com/jpd002/Play-Compatibility) has
reports for each game.

| | |
|---|---|
| Windows, macOS, Linux | Ready to use |
| Android | Ready to use |
| iOS | Works, on devices that allow [JIT](docs/IOS.md) |
| Web browser | Experimental: slower than the apps, and not tried in Safari |
| Vulkan | The default. The [most exact renderer](docs/RENDERERS.md) |
| OpenGL | For the web, and devices without Vulkan. Has [known gaps](docs/RENDERERS.md#known-gaps-in-opengl) |
| Your console's own BIOS | Optional, and [not finished](docs/BIOS.md) |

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
| [Game library](docs/LIBRARY.md) and [settings](docs/SETTINGS.md) | [Building](docs/BUILDING.md) |
| [Save states](docs/SAVE_STATES.md) | [Coding guidelines](CONTRIBUTING.md) |
| [Renderers](docs/RENDERERS.md) | [Testing](docs/TESTING.md) and the [test programs](tests/README.md) |
| [BIOS modes](docs/BIOS.md) | [Accuracy](docs/ACCURACY.md) and [timing](docs/TIMING.md) |
| [Arcade games](docs/ARCADE.md) | [Threads](docs/THREADING.md) and [performance](docs/PERFORMANCE.md) |
| [macOS](docs/MACOS.md), [iOS](docs/IOS.md), [Chromebook](docs/CHROMEBOOK.md), [web](docs/WEB.md) | [Overhaul plan](docs/OVERHAUL_PLAN.md) |

## Credits

This is a fork of [Play!](https://github.com/jpd002/Play-) by Jean-Philip
Desjardins and its contributors ([purei.org](https://purei.org)), who made
nearly everything it's built on. This version goes its own way: the
[overhaul plan](docs/OVERHAUL_PLAN.md) says what has changed, and what's next.
It is available under the [BSD 2-Clause license](License.txt);
the libraries in `deps` have [their own](deps/VENDORED.md).

PlayStation is a trademark of Sony Interactive Entertainment. This project isn't
affiliated with Sony.
