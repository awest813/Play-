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

## Golden changes

The AutoTest goldens (`tests/goldens`) record every run's final RAM and its
output, so a timing change shows up there. Each change is reviewed here
before the goldens are updated.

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
