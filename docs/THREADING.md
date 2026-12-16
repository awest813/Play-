# Threading contract

This is the contract between a host (a frontend or tool) and the emulator
core (`Play::CCore`, `Source/core/Core.h`), from overhaul plan step 1.3.

## Threads

| Thread | Owner | Runs |
|---|---|---|
| Host thread | the frontend | UI, and every `CCore` call |
| Emulation thread | `CPS2VM` | EE, IOP, SPU, timing; every command |
| GS thread | the video handler | rendering; on libretro and the web build, this is the host thread |
| Audio thread | the audio handler | some backends only |

## Commands

Every call that changes the machine is a command. The host sends it, and
the emulation thread runs it between execution slices, in the order sent.

- **Sync** calls wait until the command has run: the handler setters, the
  boot functions, `Resume`, `Pause`, `SaveStateToStream` and
  `LoadStateFromStream`.
- **Async** calls return at once: `PauseAsync`, `ReloadSettings` and
  `SetFrameRateUnlimited`. A later sync call runs after them.
- `SaveState` and `LoadState` (files) return a `std::future<bool>`.

While paused, the emulation thread sleeps on the command queue and wakes
as soon as a command arrives. Before step 1.3 it polled every 100 ms, so
every command sent to a paused machine took up to 100 ms.

Boot functions do part of their work on the host thread, while the
machine is paused. That is safe because nothing else runs then.

## Events

`OnNewFrame`, `OnProgramExit` and `OnExecutableChange` fire on the
emulation thread. `OnRunningStateChange` fires on the thread that called
`Resume` or `Pause`, or on the emulation thread when the debugger stops.

A handler must be quick and must not call back into `CCore`: the emulation
thread would wait on itself. To act on an event, post it to the host
thread. Qt does this with a queued signal.

## Hosts that run the GS themselves

libretro (and the web build) run the video handler on the host thread,
and the emulation thread can wait on it in the middle of a command. A sync
call from that thread would then deadlock. Such a host:

- pauses with `PauseAsync()` and serves the video handler until
  `IsRunning()` is false;
- passes a `serveHost` function to `SaveStateToStream` and
  `LoadStateFromStream`, which the core calls repeatedly while it waits;
- boots only while paused. The boot functions' own pause then does nothing.

See `PauseCore()` and `ServeVideoHandler()` in
`Source/ui_libretro/main_libretro.cpp`.

## Still to do

- The web build (`Source/ui_js`, `CPs2VmJs`) still uses its own special
  cases (`CreateHandlersOnVmThread`, `QueueStartup`). It should move onto
  `CCore` and the rules above.
- Some `CPS2VM` calls the debugger uses (stepping, breakpoints) are not
  part of `CCore` yet.
