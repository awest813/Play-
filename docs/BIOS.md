# BIOS

Play! has two BIOS modes. The setting is `ps2.bios.mode` (`BIOS_MODE`).

- **Built-in (HLE)**, the default. Play! emulates the PlayStation 2 BIOS
  itself, so no files are needed. It runs games and program files (ELF).
- **Console BIOS (LLE)**, optional. Play! runs a dump of your own
  console's BIOS. Only discs boot this way. Program files and arcade
  boards always use the built-in BIOS.

The project never ships, downloads or links to BIOS files. To use the
console BIOS mode, dump the BIOS from a console you own.

## Status

The console BIOS mode is not finished. Play! maps the dump, starts both
processors at its reset vector, and delivers system calls and interrupts to
the BIOS's own handlers. It does not yet emulate the hardware the built-in
BIOS stands in for: the CDVD drive controller, SIO2 (pads and memory cards)
and the SIF handshake between the processors (step 4b.3 in
`docs/OVERHAUL_PLAN.md`). Until then, a real BIOS stops early in its boot
and doesn't reach a game.

## Setting up a dump

1. Dump ROM0 from your console. Play! needs a file of exactly 4 MiB.
   ROM1, ROM2 and EROM dumps are optional. If you have them, put them next
   to ROM0 with the same name and the extensions `.rom1`, `.rom2` and
   `.erom` (either case).
2. Put the file in the BIOS directory, `<base path>/bios` by default
   (`ps2.bios.directory`). Play! uses the first valid dump it finds there
   (`.bin`, `.rom` or `.rom0`). To pick one file, set `ps2.bios.image` to
   its path.
3. Set the mode to *Console BIOS (LLE)*, either globally or for one game.

When a disc boots, Play! reads the dump's ROM directory and its version
string, and logs the version, region and date it finds, for example
`1.60 Europe (2001-07-04)`. A file that isn't a BIOS dump is refused, and
the boot fails with the reason: wrong size, no ROM directory, no version
string, or a directory that runs past the end of the file.

## Per-game choice

`ps2.bios.mode` can be overridden for one game like any game-scope setting
(`docs/SETTINGS.md`). The mode is chosen before the disc boots, so Play!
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
