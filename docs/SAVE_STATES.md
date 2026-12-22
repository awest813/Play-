# Save-state format

Overhaul plan step 1.4. Code: `Source/states/StateManifest.*`,
`CPS2VM::SaveVMStateImpl` and `CPS2VM::LoadVMStateImpl` in `Source/PS2VM.cpp`.

A save state is a zip archive. Each subsystem (section) writes one or more
files into it:

| Section | Files | Written by |
|---|---|---|
| `ee` | EE, VU0 and VU1 registers; RAM, scratchpad, VU memories; DMAC, INTC, SIF, VIFs, timers, GIF, IPU; memory card library state | `Ee::CSubSystem::SaveState` |
| `iop` | IOP registers, RAM, scratchpad, SPU RAM and cores; INTC, DMAC, counters, SIO2; the IOP BIOS modules | `Iop::CSubSystem::SaveState` |
| `gs` | GS registers and memory | `CGSHandler::SaveState` |
| `vm_timing` | `vm_timing.xml`: vblank and slice counters | `CPS2VM::SaveVmTimingState` |

## Format 2

Format 2 adds `manifest.toml` to the archive:

```toml
# Play! save state manifest
build = '0.70-12-gabcdef0'
format = 2
game = 'SLUS_203.12;1'
bios = 'hle'

[sections]
ee = 1
gs = 1
iop = 1
vm_timing = 1
```

- `format` is the archive format, 2 since the manifest was added.
- `build` is the Play! version that wrote the state, shown in error messages.
- `game` is the running executable's name. Loading a state made with another
  game is allowed, but logged.
- `bios` is the BIOS that ran the machine: `hle` for the built-in one, or
  `lle:` and the dump's hash for a console BIOS (`docs/BIOS.md`). States
  without it predate the console BIOS and count as `hle`.
- `sections` holds one version number per section, for the layout of that
  section's files.

## Thumbnail

A state saved to a file also holds `thumbnail.bmp`, the picture on screen when
it was saved, 320x240 (426x240 in widescreen). It is optional and isn't a
section: loading ignores it. States saved to a stream (libretro) and states
made without a renderer that can capture the picture have none.
`StateInfo::Read` gets it for a frontend, with the build and game that made the
state and the reason it can't be loaded, if any, without a running machine.
Qt's **Virtual Machine > Save State Manager...** shows them.

## Loading

The loader reads the manifest and checks it before it changes anything:

- **No manifest:** a format 1 state, from before the manifest. Its sections
  are taken to be at version 1, which is what they still are, so it loads as
  before. States saved by the libretro core before format 2 have no
  `vm_timing` section; the machine keeps its current timing for those.
- **A newer format, a newer section version, or an unknown section:** the
  state is refused with a message that names the build that wrote it and says
  to update Play!. The running game is left as it was.
- **Another BIOS or another dump:** refused, with a message that says which
  BIOS the state needs. A state holds the BIOS's own memory, so it can't
  move between them.
- **An older section version:** loads through a migration for that section,
  or is refused with a clear message if there is none. There are none yet,
  since every section is still at version 1.
- **Not a state, or a missing or damaged archive:** refused the same way.
- **A failure while the sections load** (damaged data): the machine may be
  partly loaded, so it is paused and the error is reported.

Frontends show the reason from `CPS2VM::GetLastStateError()`.

## Changing a section's layout

1. Bump the section's version in `StateManifest::GetCurrentSectionVersions()`.
2. Either add a migration from the previous version, or accept that states
   with the old version are refused (the message says why).
3. Regenerate nothing: `tests/states/v1-ee_int.st0.zip` must keep loading, or
   the change must come with a migration that makes it load. The test
   `the committed v1 state still loads` in `PlayUnitTests` checks it.
