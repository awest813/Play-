# Timing and scheduling

Overhaul plan phase 2. This describes how the machine's time advances.

## The event scheduler

`CEventScheduler` (`Source/EventScheduler.h`) counts time in EE cycles from
the last reset. Each event is registered once (a name and a handler) and is
then either idle or scheduled at an absolute time. Due events fire in time
order; events due at the same time fire in registration order, so a run is
deterministic.

`CPS2VM` registers these events:

| Event | Period | What it does |
|---|---|---|
| `spu_update` | 45 samples at 44.1 kHz (keeps the fraction of a cycle) | renders a block of SPU audio |
| `hblank` | one scanline | raises hblank on the GS |
| `vblank` | 90% of a frame on screen, then 10% in vblank | vblank start and end on the EE, IOP and GS, pad update, frame pacing |
| `device_deadline` | set before each slice | nothing: it ends the slice when the next EE timer or IOP root counter interrupt is due, a disc command completes, or a delayed IOP thread wakes up |

The timers still count as the processors run and raise their own
interrupts. `CTimer::GetTicksUntilNextInterrupt()` and
`CRootCounters::GetTicksUntilNextInterrupt()` predict when that happens,
using the same clock dividers as their counting (`PlayUnitTests` checks
that they agree), so the slice can end there instead of up to 4800 cycles
later. A counter set up in the middle of a slice is only seen at the next
one.

Periodic handlers schedule their next occurrence from their own scheduled
time, not from the time they ran, so they do not drift.

## The emulation loop

Each turn of `CPS2VM::EmuThread` dispatches the due events, then runs one
slice:

1. The EE runs up to the next event's time, at most 4800 cycles (one block
   can overrun the deadline a little; the clock counts what really ran).
2. The IOP runs for an eighth of the EE cycles that ran (scaled by the EE
   frequency scale), with the remainder carried to the next slice.

This is **exact event timing**, the `ps2.timing.exactevents` setting (on by
default, can be set per game). Turned off, the machine runs as it did before
the scheduler: fixed slices of 4800 EE and 600 IOP cycles, with events
checked only between slices, so an event could fire up to a slice late.
It is kept as a fallback for a game that turns out to depend on the old
timing; report such a game.

Save states keep the timing format they had before the scheduler: each
event is saved as the ticks left before it.

## Disc timing

Disc commands (`CdRead` and `CdSeek` in cdvdman, the EE's reads through
cdvdfsv) complete after a delay, counted down as the IOP runs. Their
completion is a device deadline too, so the slice ends when it is due.

`CCdvdDriveModel` (`Source/iop/CdvdDriveModel.h`) tracks the drive's head
and computes that delay:

- **Reading** at the drive's rated speed: 4x DVD (about 5.5 MB a second,
  0.37 ms a sector) or 24x CD (about 3.7 MB a second, 0.56 ms a sector),
  chosen from the disc image.
- **Seeking** costs nothing when a read carries on where the last one
  stopped. Up to 16 sectors ahead, the drive reads through the sectors in
  between. Further, or backwards, a seek takes 20 ms plus a part that grows
  with the square root of the distance, up to 100 ms (DVD) or 120 ms (CD)
  across the whole disc.

These numbers come from the drive's public specifications, not from
measurements of a real PS2, and have not been tried on games yet. So the
model is behind the setting `ps2.cdvd.realistictiming`, off by
default and settable per game. Off, the delays stay as they were: 0.1 ms
plus 0.5 ms a sector for a read, 0.5 ms for a seek, wherever the head is.
The head position is tracked either way and saved in states.

Turning it on by default, and deleting the `GameConfig.xml` workarounds
that exist because reads complete too fast (step 2.4), needs the private
game corpus (step 0.3b).

## Cost

Measured as instructions executed (`valgrind --tool=callgrind`, 35 frames of
`gif_path3`), since the shared machines' fps varies by more than the
differences: the scheduler with exact event timing adds about 0.8%, and the
device deadlines about 215 instructions a slice (0.5%). In fps, this is
within the noise of `RunBenchmarks.py`.

## Golden changes

The AutoTest goldens (`tests/goldens`) record every run's final RAM and its
output, so a timing change shows up there. Each change is reviewed here
before the goldens are updated.

### IOP thread wake-ups (step 2.1)

- The 23 IOP module (`.irx`) tests changed their final IOP RAM only. When
  every IOP thread is waiting, the IOP idles through the rest of a slice;
  a thread delayed with `DelayThread` used to wake at the next slice, and
  now wakes when its delay ends. Output, frames and EE RAM are unchanged,
  and no test changed between matching and not matching its `.expected`
  output.

### Disc timing (step 2.3)

No record changed: the corpus runs programs from the host, not a disc.

### Timer deadlines (step 2.1)

No record changed. The HLE EE kernel keeps a timer armed through most of
each run, but its interrupts never fall inside a slice in this corpus, and
no test arms an IOP root counter's interrupt.

### Exact event timing (step 2.1)

- 77 of 78 records changed. In all of them the final IOP RAM differs, and in
  42 the final EE RAM too: the IOP now runs a different number of cycles
  between events, which moves kernel bookkeeping (thread run times, timer
  counts, stack contents). The GS and SPU output of every frame and the
  number of frames are unchanged.
- No test changed between matching and not matching the real hardware's
  `.expected` output: 47 of 78 match, as before.
- `cpu/ee_cop0/performance` printed different output. It fails both before
  and after, on different lines: it checks whether the performance counters
  advance across a few instructions, and Play counts them only between
  blocks of execution, so the answer depends on where a block ends. Counting
  them inside blocks is CPU accuracy work (phase 3).
