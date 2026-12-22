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
- **Async with a callback**, for hosts whose thread must never block (the
  web build's page thread): `SetHandlersAsync`, `BootElfAsync`,
  `BootDiscAsync` (these boot and run), and `SaveStateSlotAsync`,
  `LoadStateSlotAsync` and `QueryStateSlotAsync`. The callback runs on the
  emulation thread once the work is done. It may read the handlers, but
  must not call any other `CCore` function: it posts what it needs to the
  host thread (the web build uses `MAIN_THREAD_EM_ASM`).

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

A libretro frontend takes pictures only from `retro_run`. When the core serves
the video handler at any other time, it drops the pictures: handing one over
can deadlock the frontend. When the frontend destroys its graphics context, as
it does for full screen, the machine pauses until there is a new one.

See `PauseCore()` and `ServeVideoHandler()` in
`Source/ui_libretro/main_libretro.cpp`.

## The web build

The page thread can never block. Blocking it would stop the GS worker
from presenting, and a disc read can be waiting on the page. So the page
only sends async commands, and their callbacks report back through
`Module.onBootResult`, `Module.onStateResult` and `FinishWebStartup`.
There is no web-specific `CPS2VM` subclass any more. The Wasm function
registration the recompilers need is part of the core.

## Still to do

- Some `CPS2VM` calls the debugger uses (stepping, breakpoints) are not
  part of `CCore` yet.
