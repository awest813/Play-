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
  <a href="#get-it">Get it</a> ·
  <a href="#play-a-game">Play a game</a> ·
  <a href="#what-works">What works</a> ·
  <a href="#building">Building</a> ·
  <a href="#documentation">Documentation</a>
</p>

<p align="center">
  <img src="docs/images/library.png" alt="The game library: a grid of covers, and a panel about the selected game with its last save state" width="820">
</p>

<table>
  <tr>
    <td width="42%"><img src="docs/images/web.png" alt="A game in a web browser, with its save states next to it"></td>
    <td width="58%"><img src="docs/images/touch.png" alt="The same game on a phone-sized screen, with touch controls"></td>
  </tr>
</table>

<p align="center"><sub>The desktop app, a browser and a phone-sized screen, with <a href="https://github.com/headshot2017/supertux-ps2">SuperTux-PS2</a>, a free game (GPL) by the SuperTux team and headshot2017. The other games in the library are made up.</sub></p>

## Highlights

- **Nothing to set up.** Play has its own BIOS: all you need is a disc image of
  your game.
- **One emulator everywhere.** Computers, phones, a web page, and a libretro
  core. A save state made on one opens on the others.
- **A library for your games,** with covers, the last save state one click away,
  and settings for each game. It works with a controller too.
- **Sharper than the console.** Up to 16 times the PS2's resolution, or
  automatically what fits your window. Scanlines, deinterlacing and integer
  scaling are there if you want them.
- **Steady sound.** When a game runs below full speed, the sound is stretched
  instead of breaking up.
- **Controllers just work.** Plug one in while playing, and change any button.
  On computers, up to four can play with a multitap.
- **Arcade games** of the [Namco System 2x6](docs/ARCADE.md), with light guns
  and drums.

## Get it

There are no releases yet, but every change is built for these systems. With a
GitHub account:

1. Open the page of the build for your system.
2. Choose the latest run with a green check mark.
3. Under *Artifacts*, download the file named in this table.

| System | Build | File | |
|---|---|---|---|
| Windows | [Build Windows](https://github.com/awest813/Play-/actions/workflows/build-windows.yaml?query=branch%3Amaster) | `Play_Windows_x64_Installer` | For 32-bit Windows, `Win32` in place of `x64` |
| macOS 13 or later | [Build macOS](https://github.com/awest813/Play-/actions/workflows/build-macos.yaml?query=branch%3Amaster) | `Play_MacOS_dmg` | Apple silicon and Intel. macOS [asks for permission](docs/MACOS.md) the first time |
| Linux | [Build Linux](https://github.com/awest813/Play-/actions/workflows/build-linux.yaml?query=branch%3Amaster) | `Play_Linux_x86_64_AppImage` | |
| Android 5 or later | [Build Android](https://github.com/awest813/Play-/actions/workflows/build-android.yaml?query=branch%3Amaster) | `Play_Android_APK_Unsigned` | Has no signature, so Android won't install it as it is. [Building it](docs/BUILDING.md#android) gives you one it will |
| iOS | [Build iOS](https://github.com/awest813/Play-/actions/workflows/build-ios.yaml?query=branch%3Amaster) | `Play_iOS` | Needs JIT, which iOS restricts: [read this first](docs/IOS.md) |
| Web browser | [Build JavaScript](https://github.com/awest813/Play-/actions/workflows/build-js.yaml?query=branch%3Amaster) | `Play_Web` | Needs Python 3: unpack it and run `python3 serve.py` (`py serve.py` on Windows). It can then be installed as an app, and works offline. [More about it](docs/WEB.md) |
| Chromebook | | | [Three ways](docs/CHROMEBOOK.md) to run it |

## Play a game

**You need your own games.** None are included. ISO, CSO, CHD, ISZ, CUE and MDS
disc images work, and so do `.elf` programs.

Drop a game on the window, or add the folder that holds them with **Add Games**.
These are the keys on a computer and in the web version. All of them can be
changed.

| Pad | Key | Pad | Key |
|---|---|---|---|
| Directions | Arrows | Start, Select | Enter, Backspace |
| Cross, Circle | Z, X | L1, L2, L3 | 1, 2, 3 |
| Square, Triangle | A, S | R1, R2, R3 | 8, 9, 0 |
| Left stick | T, F, G, H | Right stick | I, J, K, L |

In the desktop app, Ctrl+Shift and a digit saves in that slot, Ctrl and the
digit loads it, and Ctrl+L goes to the library and back. On a Mac, use the
Command key instead of Ctrl.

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

## What works

Many commercial games ran on the emulator this one comes from: its
[compatibility tracker](https://github.com/jpd002/Play-Compatibility) has reports
for each. They haven't been tried again since [so much changed](docs/OVERHAUL_PLAN.md).
These programs have been tested here:

| Program | How far it gets |
|---|---|
| [SuperTux-PS2](https://github.com/headshot2017/supertux-ps2) | Played, with sound and saves on the memory card |
| [PGEN](https://github.com/ps2homebrew/pgen), a Mega Drive emulator | Played, with sound and saves on the hard disk |
| [Quake II](https://github.com/glampert/quake2-ps2) and [Doom 3 BFG](https://github.com/glampert/doom3-bfg-ps2) ports | Their own graphics tests, without the games' data |
| [ps2autotests](tests/ps2autotests) | 72 of 78 give exactly what a console gave. They run again with every change |

[docs/ACCURACY.md](docs/ACCURACY.md) has the details, and what's still missing.

| | |
|---|---|
| Windows, macOS, Linux | Ready to use. The apps are started and tested with every change |
| Android, iOS | Built with every change, but not tried on a real device since the overhaul. iOS has to allow [JIT](docs/IOS.md) |
| Web browser | Experimental: slower than the apps. Tested in Chrome and Firefox, not in Safari |
| Vulkan | The default, and the [most exact renderer](docs/RENDERERS.md) |
| OpenGL | For the web, and devices without Vulkan. Has [known gaps](docs/RENDERERS.md#known-gaps-in-opengl) |
| Your console's own BIOS | Optional. Opens its menu, starts discs and uses memory cards, but is [only tested with four consoles](docs/BIOS.md) |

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

Play is a fork of [Play!](https://github.com/jpd002/Play-) by Jean-Philip
Desjardins and its contributors ([purei.org](https://purei.org)), who made
nearly everything it's built on. This version goes its own way: the
[overhaul plan](docs/OVERHAUL_PLAN.md) says what has changed, and what's next.

It is available under the [BSD 2-Clause license](License.txt). The libraries in
`deps` have [their own](deps/VENDORED.md), and so does the SuperTux artwork in
the pictures above ([GPL](https://github.com/headshot2017/supertux-ps2/blob/master/COPYING)).

PlayStation is a trademark of Sony Interactive Entertainment. This project isn't
affiliated with Sony.
