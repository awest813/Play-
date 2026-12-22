# Play! on macOS

## Installing

Open `Play.dmg` and copy the app to Applications. The app runs natively on
Apple silicon and Intel, and needs the oldest macOS that its Qt supports: 13
for the current builds.

Builds made without an Apple developer certificate, such as those of a fork's
GitHub Actions, are signed for local use only. macOS then refuses to open the
downloaded app the first time. Allow it in System Settings, Privacy & Security,
with **Open Anyway**.

## What's specific to macOS

- **Graphics:** Vulkan, through MoltenVK (inside the app). OpenGL can be
  chosen in the settings, but Apple's stops at version 4.1.
- **Opening files:** disc images and `.elf` programs can be opened from the
  Finder with *Open With*, or dropped on the Dock's icon.
- **Display:** it stays on while a game runs, since macOS doesn't take a
  controller's buttons for activity.
- **Speed:** the emulation and graphics threads ask for performance cores. In
  full screen, the app asks for Game Mode (macOS 14, Apple silicon).
- **libretro core:** OpenGL only.

## Building and releasing

`README.md` has the build steps. For the app that others will download:

- `macdeployqt` copies Qt into the app. Every other file must be added before
  the app is signed: macOS reports an app with files that its signature doesn't
  cover as damaged. The *Build macOS* workflow checks the signature.
- `LSMinimumSystemVersion` is the later of `CMAKE_OSX_DEPLOYMENT_TARGET` and
  the oldest system Qt supports.
- Outside an app, MoltenVK is taken from `$VULKAN_SDK/lib`, so that the
  renderer tests can use it.
