# BIOS

Play has two BIOS modes. The setting is `ps2.bios.mode` (`BIOS_MODE`).

- **Built-in (HLE)**, the default. Play emulates the PlayStation 2 BIOS
  itself, so no files are needed. It runs games and program files (ELF).
- **Console BIOS (LLE)**, optional. Play runs a dump of your own
  console's BIOS. Only discs boot this way. Program files and arcade
  boards always use the built-in BIOS.

The project never ships, downloads or links to BIOS files. To use the
console BIOS mode, dump the BIOS from a console you own.

## Status

The console BIOS mode opens the console's own menu and starts discs. It is
tested with an American SCPH-77001 (version 2.20):

- The menu comes up, and a controller can open the Browser, System
  Configuration and Version Information.
- Play's own test programs, on disc images laid out like retail discs, load
  and run through the console's loader, with graphics and a controller. No
  commercial game has been tried.

It is also tested with OpenPS2BIOS, an open source BIOS, which starts a
disc's program. Other consoles' dumps haven't been tried.

Not working yet:

- **Starting a disc from the console's menu.** The menu checks that a disc
  is genuine first, with a drive command Play doesn't answer, and then asks
  for a PlayStation 2 disc. By default Play skips the menu, so this only
  matters with `ps2.bios.skipmenu` off.
- **Memory cards, multitaps and the DVD remote.** The console BIOS doesn't
  find any, so the Browser shows no saved data.
- **The clock** can't be set: it is always the computer's.

## Setting up a dump

1. Dump ROM0 from your console. Play needs a file of exactly 4 MiB.
   ROM1, ROM2 and EROM dumps are optional. If you have them, put them next
   to ROM0 with the same name and the extensions `.rom1`, `.rom2` and
   `.erom` (either case).
   Two more files that dumping tools save can go there as well: `.nvm`, the
   console's settings memory (language, screen size, model name), and
   `.mec`, the version of its system controller. Without them, the console
   starts with empty settings, and its menu may not know its own model.
2. Put the file in the BIOS directory, `<base path>/bios` by default
   (`ps2.bios.directory`). Play uses the first valid dump it finds there
   (`.bin`, `.rom` or `.rom0`). To pick one file, set `ps2.bios.image` to
   its path.
3. Set the mode to *Console BIOS (LLE)*, either globally or for one game.

When a disc boots, Play reads the dump's ROM directory and its version
string, and logs the version, region and date it finds, for example
`1.60 Europe (2001-07-04)`. A file that isn't a BIOS dump is refused, and
the boot fails with the reason: wrong size, no ROM directory, no version
string, or a directory that runs past the end of the file.

## Starting discs

By default a disc starts without the console's logo and menu
(`ps2.bios.skipmenu`, *Skip the console BIOS's menu*). The BIOS starts up
as usual, and when its loader is about to run the menu, Play has it load the
program named in the disc's `SYSTEM.CNF` instead. A program that ends goes
back to the console's menu.

The console's loader expects a disc laid out like a retail one, with the
directory's path table at sector 257. Images made with ordinary tools keep
it elsewhere, and end up in the menu. The built-in BIOS runs those.

## Opening the console's menu

In the desktop app, choose *File > Boot Console BIOS*. It starts your dump
with an empty disc drive, whatever the mode setting says. If there is no
valid dump, it says why. With `playbench`, use `--no-disc`:

```
playbench --setting ps2.bios.image=my_console.rom0 --no-disc
```

Settings changed in the console's menu are kept in
`<base path>/bios_settings/`, in a file named after the dump's hash. Play
never writes to the dump or the files next to it. To go back to the dump's
own settings, delete that file.

## Per-game choice

`ps2.bios.mode` can be overridden for one game like any game-scope setting
(`docs/SETTINGS.md`). The mode is chosen before the disc boots, so Play
reads the name of the disc's boot executable from `SYSTEM.CNF`, for example
`SLUS_203.12;1`, and applies that game's file first:

```toml
# <base path>/games/SLUS_203.12_1.toml
[settings]
"ps2.bios.mode" = 1
```

## Save states

A state records the BIOS that made it: `hle`, or `lle:` followed by the
dump's hash. A state loads only under the same BIOS and, for the console
BIOS, the same dump. Otherwise it is refused with a message that says which
BIOS to boot with (`docs/SAVE_STATES.md`).
