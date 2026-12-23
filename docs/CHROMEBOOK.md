# Play! on a Chromebook

| | Web version | Android app | Linux version |
|---|---|---|---|
| Processor | any | any | x86-64 (build it yourself on ARM) |
| Needs | Chrome | Android apps turned on, or an unlocked `adb` for your own builds | the Linux development environment |
| Good for | trying a game with nothing to install | most games | the full desktop interface, with controller mapping |

None of them has been tried on a real Chromebook yet. Reports are welcome.

## Keyboard

The keys are the same everywhere. The web and Linux versions can change them.

| Pad | Key | Pad | Key |
|---|---|---|---|
| Directions | arrows | Start, Select | Enter, Backspace |
| Cross, Circle | Z, X | L1, L2, L3 | 1, 2, 3 |
| Square, Triangle | A, S | R1, R2, R3 | 8, 9, 0 |
| Left stick | T, F, G, H | Right stick | I, J, K, L |

## Android app

- Escape, or the back key, opens the menu (save states, settings, exit).
- The on-screen pad hides when a key or a controller's button is pressed, and
  comes back when the screen is touched. On a Chromebook without a touch screen
  it starts off, and can be turned on in the settings.
- The window can be resized while a game runs. A game pauses while its window
  isn't in front.
- Add games with *Add Folder*: the app sees the folders you choose, not all of
  ChromeOS's files.
- Vulkan is used where there is a driver for it, and OpenGL ES otherwise.

## Linux version

1. Turn on the Linux development environment in ChromeOS's settings.
2. Copy the AppImage to *Linux files* and make it executable:
   `chmod +x Play*.AppImage`.
3. Start it with `./Play*.AppImage --appimage-extract-and-run`. Without that
   option, it needs the `libfuse2` package.
4. Share the folder with your games: right click on it in the Files app, *Share
   with Linux*. It's then under `/mnt/chromeos`.

It needs glibc 2.35 (Debian 12 has 2.36). It uses OpenGL if Linux has no Vulkan
driver. If it's very slow, Linux may not have access to the graphics chip:
`glxinfo -B` (package `mesa-utils`) then says `llvmpipe`.
