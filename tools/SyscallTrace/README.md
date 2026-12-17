# playtrace: HLE BIOS call traces

`playtrace` runs a PS2 program with no display and no audio and writes
every HLE BIOS call it makes to a text file:

- EE kernel syscalls (`kernel`), libmc2 calls (`libmc2`), and syscalls the
  program installed itself (`custom`).
- IOP calls into HLE modules (`sysclib`, `thbase`, `thmsgbx`, `stdio` and so
  on).

`diff_traces.py` compares two traces. Use it to see what a change to the HLE
BIOS does to a program: trace the program with the build before the change
and the build after it, then diff.

```
playtrace --frames 600 -o before.trace game.iso
# rebuild with the change
playtrace --frames 600 -o after.trace game.iso
tools/SyscallTrace/diff_traces.py before.trace after.trace
```

Traces of commercial games stay on your own machine, like the games.

## Running

```
playtrace [options] -o <trace file> <program.elf | module.irx | disc image>
```

| Option | |
|---|---|
| `-o <path>` | Where to write the trace (required). |
| `--frames <n>` | Stops after this many frames (default 600). |
| `--timeout <seconds>` | Gives up after this long (default 600). |
| `--disc` | Boots the file as a disc image (default for anything but `.elf` and `.irx`). |
| `--iop` | Runs the file as an IOP module, as AutoTest does (default for `.irx`). |
| `--setting <key=value>` | Changes a boolean or integer setting for this run. Repeatable. |

Recording stops at the frame limit or when the program exits. Both happen on
the emulation thread, so two runs of one build give the same file.

## Trace format

Tab-separated text, one call per line; lines starting with `#` are comments.

| Field | |
|---|---|
| frame | Frames since boot. |
| cpu | `ee` or `iop`. |
| thread | The calling thread's id in that processor's kernel. |
| module | `kernel`, `libmc2` or `custom` (EE); the module the call is imported from (IOP). |
| function | The function's name, or `?` if the BIOS has none for it. |
| id | Syscall number (EE) or import index (IOP). |
| a0 a1 a2 a3 | The first four arguments, in hex. |
| result | V0 after the call, in hex; `-` when the call blocked or switched threads (its result comes later), or ran a handler the program installed. |
| address | The `SYSCALL` instruction (EE) or the caller's return address (IOP). |

## Comparing

`diff_traces.py A B` compares the EE calls and the IOP calls as two separate
sequences, since how the two processors interleave can change without either
behaving differently. For each processor it prints the first call that
differs, with the calls before it and which fields differ, then the
functions whose call counts differ. It exits with 0 if the traces match and
1 if they differ.

By default the frame field isn't compared, since a timing change moves calls
between frames without changing them. `--ignore` names fields to skip (for
example `--ignore frame,address` when the program itself was rebuilt), and
`--compare-all` compares every field. `--cpu ee` or `--cpu iop` compares one
processor only.

## Tests

The `SyscallTrace` ctest test traces an EE program and an IOP module twice,
checks that the two runs match and that known calls are there, and checks
that the diff finds a changed result and ignores a changed frame.
