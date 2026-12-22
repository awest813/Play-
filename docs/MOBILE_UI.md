# Mobile interfaces

How the Android (`Source/ui_android`, `build_android`) and iOS
(`Source/ui_ios`) apps are put together, from overhaul plan step 7.4. What the
two have in common is C++ in `Source/ui_shared` and `Source/core`; the screens
are each platform's own.

## Library

The first screen shows the games found, as a grid of covers. The library is a
database (`BootablesDbClient`), brought up to date by `UpdateLibrary`
(`BootablesProcesses.h`), which the desktop app uses too:

- **A startup update** looks only in directories that already hold games, and
  not in their subdirectories, so that it's quick. New games next to old ones
  are found.
- **A full scan** looks everywhere the app can read, with subdirectories. The
  user asks for it in the settings.
- **An empty library** gets a full scan on Android. iOS apps can only read the
  device's storage on jailbroken devices, so there it's only done when asked.
- Titles and cover addresses then come from TheGamesDB, for games without them.

| | Android | iOS |
|---|---|---|
| Everywhere | the shared storage and cards, before Android 11. Later versions don't let apps scan them | `/private/var/mobile` |
| Always searched | folders the user gave the app access to (read in Java) | the app's documents |
| Missing games | kept, since a card can come back. *Clear unavailable* forgets them, and opening one offers to | forgotten at each update: the app's path changes when it's reinstalled |

Opening a game records the time, for the *recent* list.

## Input on Android

`HardwareInput` turns keyboard and controller events into the pad's state (keys
in `docs/CHROMEBOOK.md`); `HardwareInputTest` covers it. Everything is released
when the game loses the focus or the menu opens. The on-screen pad hides while
these are used, until a finger touches the screen.

## Settings

The settings screens are built from the settings registry (`docs/SETTINGS.md`),
so a new setting there needs no work here:

- **Android:** `EmulatorSettingsFragment` reads the registry as JSON
  (`GetMobileSettingsSchema`). Values are read from and written to the core's
  configuration directly (`EmulatorDataStore`), not Android's preferences.
  Titles translated in `strings.xml` are used where there are any
  (`TRANSLATIONS`); others are the registry's, in English.
- **iOS:** `SettingsViewController` reads the registry itself.
- An on/off setting is a switch, one with choices a list, and a range a
  slider, or a number field if it's too wide.
- Directory settings are left out: apps can't choose directories freely on
  either system.
- The app's own settings (virtual pad, statistics, renderer, sound on or off)
  are listed by each app, on the same pages.
- Changes made while a game runs apply when the settings close. Those that
  need the game to start again say so.
