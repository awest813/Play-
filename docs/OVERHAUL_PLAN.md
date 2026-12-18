# Play! Overhaul: Audit and Plan

_Status: approved direction · Date: 2026-12-15 · Decisions recorded in §6_

This document audits the current emulator and lays out a phased plan to overhaul it. Each phase ends with exit criteria you can check. Phases are ordered so that every later change can be measured against a regression baseline built first.

> **What this audit covers.** It covers everything in this repository (`Source/`, `tools/`, `js/`, build and CI files). The git submodules (`deps/CodeGen`, the JIT back end; `deps/Framework`; `deps/Nuanceur`, the shader DSL; `deps/libchdr`; `deps/AltKit`; `deps/Dependencies`) are not checked out in this workspace, so their internals were not reviewed. Nothing was built or run for this audit.

---

## 1. Audit

### 1.1 Shape of the codebase

About 138k lines of C++/ObjC in `Source/`, not counting submodules:

| Area | Lines | Notes |
|---|---|---|
| `iop/` (IOP CPU, SPU2, HLE IOP modules, arcade) | ~31k | `IopBios.cpp` alone is 4.1k lines |
| `ee/` (EE, VU0/1, VIF, GIF, DMAC, IPU, HLE kernel) | ~30k | `PS2OS.cpp` alone is 3.9k lines |
| `gs/` (GS core + 4 renderers) | ~22k | Vulkan 9.4k, OpenGL 4.7k, D3D9 2.5k |
| `ui_qt/` (desktop + debugger) | ~17k | debugger is 9.8k of that |
| `ui_libretro`, `ui_js`, `ui_android`, `ui_ios` | ~5k combined (excluding vendored `libretro.h`) | |

There are seven frontends (Qt desktop, libretro, web/Emscripten, Android, iOS, PsfPlayer, and the AutoTest harness), and they all drive `CPS2VM` directly.

### 1.2 Core / VM architecture

- **`CPS2VM` (`Source/PS2VM.cpp`) does too much.** It owns the emulation thread, the frame scheduler, SPU pacing, the frame limiter, handler lifetime (GS, pad, sound), save states, debugger single-stepping, and touch/gun input. Frontends reach into public members (`m_ee`, `m_iop`, `m_pad`, `m_cdrom0`), so there is no stable core API.
- **The scheduler uses fixed slices.** `EmuThread()` runs the EE in 4800-cycle steps (`m_eeTickStep`) and the IOP in proportional steps. hblank, vblank and SPU work are driven by countdown counters checked between slices. Events can only fire at slice boundaries, which limits timing accuracy. Timing-sensitive titles are tuned by hand in `GameConfig.xml`, through idle-loop and frequency-scale entries.
- **Control goes through a polled mailbox.** While paused, the emulation thread wakes every 100 ms (`sleep_for(100ms)`) to check `CMailBox`. Most frontend calls are synchronous `SendCall(..., true)` round trips. The web build already needed special cases (`CreateHandlersOnVmThread`, `SaveVMState`/`LoadVMState`) to avoid deadlocks. That is a sign the threading contract is implicit, not designed.
- **Save states have no global version.** Each subsystem writes its own files into a zip, and only a few modules (`Iop_FileIo`, `Iop_Loadcore`) record a module version. There is no top-level format version or migration path, so any structural change silently breaks old states.

### 1.3 CPUs

- **EE / IOP:** recompilers built on the out-of-tree CodeGen library (`MipsJitter`, `BasicBlock`, `BlockLookupOneWay/TwoWay`). Rounding and denormals are set process-wide on the emulation thread (`fesetround(FE_TOWARDZERO)`). Per-game FPU fixes are done with `BlockFpRoundingMode` patches.
- **VU1 runs on the EE thread.** Nothing runs VU1 on its own thread (an "MTVU"-style design). On the 3D-heavy titles this is likely the largest single CPU-side bottleneck.
- **Unfinished VU work:** flag and pipeline modelling is incomplete. There are `TODO: Write A/CF/P` comments in `VUShared_Reflection.cpp` and `MA_VU_LowerReflection.cpp`, a block-boundary hazard in `VuBasicBlock.cpp:388/513`, and per-block `Vu1BlockNoClamping` workarounds in `GameConfig.xml`.
- **VIF/GIF path arbitration is approximate.** `Vif.cpp:536` (`MSCALF`) does not wait for PATH1/2, and `Vif.cpp:213/220` does not reset the FIFO.

### 1.4 HLE BIOS

- The EE kernel (`PS2OS.cpp`) and IOP kernel (`IopBios.cpp`) are each a single large file that combines syscalls, the thread scheduler, module loading and debug info.
- **Known correctness gaps:**
  - `IopBios.cpp:1374`: an alarm can fire after it has been cancelled.
  - `IopBios.cpp:795-801`: module unload does not invalidate analysis and ignores return values.
  - `IopBios.cpp:1311/1324`: there is no real wait state when a thread is relinked.
  - `Iop_Ioman.cpp:157/882`: file handles leak on failure.
- Fully HLE has a cost: compatibility depends on how faithfully each SDK module is reimplemented, and there is no LLE fallback to compare against.
- **Gaps that block a real-BIOS (LLE) option.** The EE BIOS address range (`0x1FC00000`) is mapped in `Ee_SubSystem.cpp:88/102`, but it holds the built-in HLE stub code, not a user-supplied ROM. CDVD exists only as the HLE `cdvdman`/`cdvdfsv` modules; the CDVD hardware register block (`0x1F402000`) and the MechaCon/NVRAM aren't emulated. SIO2 has a register interface (`Iop_Sio2.h`), but how complete it is at hardware level needs checking.

### 1.5 GS / rendering

- There are **four hardware back ends**: OpenGL (desktop, GLES, and WebGL through `ui_js`), Vulkan (two separate draw paths, `GSH_VulkanDrawDesktop` with 1.1k lines and `GSH_VulkanDrawMobile` with 1.8k), Direct3D 9 (Windows only, with known gaps at `GSH_Direct3D9.cpp:467-469/1550`), and a separate OpenGL-Win32 shim.
- **Features differ by back end.** Upscaling (`renderer.opengl.resfactor`) exists only on OpenGL. The Vulkan back end emulates GS memory on the GPU for accuracy but has no upscaling. The OpenGL back end cannot honour some write masks (`GSH_OpenGL_Shader.cpp:561-595`).
- The GS runs on its own thread with its own `CMailBox`. EE↔GS synchronisation (readback, `SyncMemoryCache`) works through that mailbox, so GS readbacks stall the EE thread.

### 1.6 Audio

- There are three platform back ends (`SH_OpenAL`, `SH_WaveOut`, `SH_XAudio2`) plus libretro and web, behind a four-method interface (`Write`, `HasFreeBuffers`, `RecycleBuffers`, `Reset`).
- Audio is pushed in 45-sample blocks at a fixed 44.1 kHz. There is no time-stretching and no resampler, so audio crackles whenever the emulator runs below full speed.

### 1.7 Input

- Desktop has four native input stacks: evdev (`ui_qt/unix`), macOS HID, DirectInput and XInput. Each has its own device discovery and naming, and there is no hot-plug parity between them.
- Only the DualShock 2 pad, multitap, the Buzz USB buzzer and the arcade gun/touch inputs are modelled. Pressure-sensitive buttons and other USB devices are partial or missing.

### 1.8 Frontends / UX

- **Qt:** `mainwindow.cpp` is 1.3k lines that combine UI, VM lifecycle and settings. Settings are stored as flat string keys spread across `PreferenceDefs.h` and per-module `PREF_*` defines. Per-game settings are only available through `GameConfig.xml`, which ships with just 48 entries.
- **Mobile:** Android and iOS each implement their own library scanning and settings. The design notes in `UiDesign.md` predate the current UI.
- **Web:** works, but depends on the threading workarounds described in §1.2.

### 1.9 Testing and CI

- **Unit tests exist** for VU (`VuTest`, 20+ cases), SPU (`SpuTest`), GS area tracking (`GsAreaTest`), McServ (`McServTest`) and the debugger (`PlayDebugSupportTests`). They run on Linux, macOS, Windows and arm64. VuTest is skipped on arm32.
- **Nothing checks for end-to-end regressions.** `AutoTest` runs ELFs and writes JUnit reports, but CI does not run it, and there are no golden frame or audio hashes. Most compatibility regressions would go unnoticed.
- CI runs no sanitizers, static analysis or fuzzing. The disc-image parsers (`discimages/`, `ISO9660/`, CHD, ELF) handle untrusted input and are good fuzzing targets.
- **The build has no explicit C++ standard.** `CMakeLists.txt` never sets `CMAKE_CXX_STANDARD`, so the standard is set implicitly by `deps/Dependencies` cmake modules. Third-party code is pulled in as submodules owned by the upstream author, so changing the JIT or Framework means coordinating across repositories.

---

## 2. Goals of the overhaul

This fork is diverging from upstream `jpd002/Play-` for good, so upstream compatibility is not a constraint on any of the goals below.


1. **Measurable:** every change runs against an automated compatibility and regression baseline.
2. **One core, many shells:** a small, documented core API that every frontend uses, with no reaching into internals.
3. **Accuracy without per-game hacks:** an event scheduler and correct VU/VIF/GIF behaviour replace most `GameConfig.xml` workarounds.
4. **Performance:** VU1 runs on its own thread, the GS has fewer synchronisation stalls, and the JIT improves.
5. **Fewer back ends, better each:** one primary renderer, one audio stack and one desktop input stack.
6. **BIOS choice:** the built-in HLE BIOS stays the default, and users can boot with their own BIOS dump (LLE) instead.
7. **Durable user data:** save states are versioned and can be migrated, and settings are typed and per-game.

---

## 3. Phased plan

Rough effort is given for one experienced contributor. Phases 2–5 can overlap once Phase 1 is done.

### Phase 0: Safety net (2–4 weeks) — **do this first**

| # | Work | Files / areas |
|---|---|---|
| 0.0 | ✅ **Done.** **Vendor the submodules** (`deps/CodeGen`, `Framework`, `Nuanceur`, `libchdr`, `AltKit`, `Dependencies`) into this repository with `git subtree` or a plain import, keeping each one's licence file. Remove `.gitmodules`. JIT, Framework and shader changes can then land in the same PR as the code that uses them. | `deps/`, `.gitmodules`, all workflows |
| 0.1 | ✅ **Done, except warnings-as-errors.** Pin `CMAKE_CXX_STANDARD 20` and add `CMakePresets` for asan/ubsan/tsan. Done: C++20 everywhere, the `PLAY_SANITIZERS` option (`cmake/PlaySanitizers.cmake`), and the `asan` and `tsan` presets. All unit tests pass under both presets. Still to do: turning warnings into errors for new code. | `CMakeLists.txt`, `CMakePresets.json`, `cmake/` |
| 0.2 | ✅ **Done.** **Golden regression suite:** `autotest --goldens <dir>` records, per frame, a hash of all EE→GS traffic (through a new `CGSHandler::TraceListener`) and of the audio, plus the printed output and final EE/IOP/SPU RAM hashes. It compares them with stored records and fails on any difference. Also: `--update-goldens`, `--check-determinism`, `--max-frames`, `--outdir`, and a fresh settings directory per run. The `AutoTestGoldens` CTest runs the in-repo corpus. All 78 tests are deterministic and give identical records with GCC, Clang, ASan and TSan builds. Not done: frame-buffer image hashes, which need a reference renderer. | `tools/AutoTest`, `Source/gs/GSHandler.*`, `tests/` |
| 0.3 | ✅ **Done for the existing suite.** The ISC-licensed `ps2autotests` corpus (78 EE/IOP tests: CPU, FPU, VU, DMA, VIF, GS, kernel) is in `tests/ps2autotests`, with golden records in `tests/goldens`. 47 of 78 match their `.expected` output today. Still to do: more timer and SPU2 coverage. | `tests/` |
| 0.3b | **Commercial-game corpus:** pick about 30–50 titles that stress different subsystems (VU-heavy 3D, FMV/IPU, streaming audio, multitap, memory-card heavy). Store disc images from discs you own, and their golden hashes, in **private storage** (a private bucket or self-hosted runner disk), never in the repository or its public CI artifacts. Run them on a self-hosted runner for each PR and nightly. Store a short scripted input sequence per title so it reaches gameplay. AutoTest still needs two things for this: booting disc images and replaying input scripts. Today it only boots ELF and IRX files. | `tools/AutoTest`, private storage, new self-hosted workflow |
| 0.4 | ✅ **Done.** There are libFuzzer targets for ISO9660 (through `COpticalMedia`), CHD, CSO, ISZ, cue sheets, MDS and ELF, in `tools/Fuzz`. Build them with `cmake --preset fuzz`. Their seed corpora and crash repros in `tests/fuzz` are replayed by CTest in every build, with a standalone driver when libFuzzer isn't available. The first campaigns found and fixed these problems: an ELF section-name overread; a CSO leak, and unchecked header fields leading to huge allocations and overflowing shifts; an ISZ out-of-memory and a buffer overflow; a CHD multi-hunk heap overflow, out-of-memory, undefined shifts, a null parent, unbounded self-reference recursion and a metadata list that loops; an ISO9660 directory scan that read stale blocks past the end of the image; a `SYSTEM.CNF` claiming a size of gigabytes being parsed byte by byte; and a `string_format` `va_list` reuse that crashed the cue-sheet parser. A seed-decode test (`FuzzSeedImagesDecode`) checks that valid images still decode correctly. It caught ISZ returning padding past the end of the image. Still to do: run the fuzzers continuously in CI (0.5). | `tools/Fuzz`, `tests/fuzz`, `discimages/`, `ISO9660/`, `ELF.h` |
| 0.5 | ✅ **Done.** The `Tests` workflow (`.github/workflows/tests.yaml`) runs on Linux on every push and pull request:<br>• the regression suite (unit tests, AutoTest goldens, fuzz-corpus replay) in a headless Clang build;<br>• the same tests under the `asan` preset;<br>• a 60-second libFuzzer run of every parser target, whose corpus is cached between runs.<br>A nightly run adds the `tsan` preset and fuzzes each target for 20 minutes. Failed runs upload the AutoTest results or the fuzz findings as artifacts. `AutoTestGoldens` is limited to x86-64 Linux by default (`PLAY_TEST_GOLDENS`), because the records haven't been checked on other platforms. Still to do: check the goldens on ARM64, macOS and Windows, and turn the test on there once they match. | `.github/workflows/tests.yaml`, `tools/Fuzz/RunFuzzers.sh` |
| 0.6 | ✅ **Done.** `playbench` (`tools/Benchmark`) runs a program or disc image headless with the frame limiter off and reports frames per second, plus time per frame in each `CProfiler` zone (EE, IOP, SPU, VU, VIF, GIF, GS sync) when built with the new `profile` preset. `tests/bench` holds five open-source benchmark programs (EE integer, EE FPU, VU0 macro, GIF path 3, VIF1 + VU1 microprogram + XGKICK), built with a stock MIPS cross-compiler and committed as ELFs. `RunBenchmarks.py` runs the suite and compares it with a baseline. The `Tests` workflow runs it on every push, without failing on slowdowns, and CTest checks that each program still boots. Baseline numbers and first findings (the GIF costs as much as VU1 or more per vertex) are in `docs/PERFORMANCE.md`. Still to do: baselines on ARM64, macOS and Windows, and real-game numbers from private storage. | `tools/Benchmark`, `tests/bench`, `docs/PERFORMANCE.md` |

**Exit:** the build has no submodules, CI fails on any rendering, audio or timing change in either corpus, and a fps baseline is recorded.

### Phase 1: Core boundary and lifecycle (4–6 weeks)

| # | Work |
|---|---|
| 1.1 | 🔶 **API in place.** `Play::CCore` (`Source/core/Core.h`) owns the machine and its thread: host handlers (video, input, audio), boot (ELF, disc, IOP module) with an error message on failure, run/pause, unlimited speed, save/load state, executable name, CPU use, memory regions, program output, and `OnNewFrame`/`OnProgramExit` events. AutoTest and `playbench` use only `CCore` now, and the goldens are unchanged. `CPS2VM::Initialize()` now waits until the emulation thread has created the machine, which closes a start-up race every frontend had. Arcade boot is in the core too: the drivers moved from `ui_shared` to `Source/core/arcade`. `GetVirtualMachine()` exists only in builds with the debugger (`DEBUGGER_INCLUDED`), for the Qt debugger, which inspects the machine by design. Still to do: a log callback, and making `CPS2VM`'s members private (the core's own users, such as `GameConfig` and the arcade drivers, still reach them). |
| 1.2 | ✅ **Done.** Move each frontend (Qt, libretro, web, Android JNI, iOS, AutoTest, PsfPlayer) onto `PlayCore`, one at a time behind the same API. Done: AutoTest, `playbench`, the Qt frontend (which reaches `CPS2VM` only through `GetVirtualMachine()` for the debugger) and libretro. libretro runs the video handler on its own thread, so it pauses with `CCore::PauseAsync()` and serves the GS while it waits, and saves states on its own thread until 1.3. Its reset now boots the loaded game again; before, it always booted the disc drive, then booted the game a second time. The shared helpers `CStatsManager` and `CScreenShotUtils` take core types now. `CCore` gained the running-state and executable-change events, gun and touch input, and `ReloadSettings()`. Replacing the video handler keeps the GS state, so the renderer can be switched in a running game. Android and iOS own a `CCore` too; a failed boot now reports its error (a Java exception on Android, a log line on iOS) instead of escaping. The web build uses `CCore`'s async commands; its `CPs2VmJs` subclass is gone, and the Wasm function registration moved into the core. It was checked in headless Chromium with a harness page (boot, frames, save, query and load of slot 0, a failed boot). The subsystem test tools (VuTest, SpuTest, McServTest) keep using the subsystems directly by design. PsfPlayer drives the IOP and SPU on its own, without `CPS2VM`, so it stays as it is. |
| 1.3 | ✅ **Done.** **Rework the threading contract.** Replace the polled `CMailBox` with a command queue that blocks on a condition variable, so the paused thread no longer polls every 100 ms. Write down which calls are async and which are sync. Make the web build's special cases the general design, not exceptions. Done: the paused emulation thread now sleeps on the mailbox, so commands to a paused machine run at once (ctest went from 69 s to 23 s); the contract is in `docs/THREADING.md` and `Core.h`. The frame rate limit is applied on the emulation thread at any time; before, it was written from the host thread while the game ran. libretro's states are saved on the emulation thread too, with the host serving the GS while it waits (`serveHost`), the same way it pauses. The web build's special cases became the general design: async commands with callbacks on the emulation thread (`SetHandlersAsync`, `BootElfAsync`, `SaveStateSlotAsync` and others), which any host can use. |
| 1.4 | ✅ **Done.** States now carry `manifest.toml` (format version, build, game ID, a version per section: `ee`, `iop`, `gs`, `vm_timing`). The loader checks it before changing anything: v1 states (no manifest) load as before, and states from newer builds are refused with a message naming the build, leaving the game running. The libretro core now writes the same states as the other frontends, through `CPS2VM::SaveStateToStream`. Qt and Android show why a save or load failed. `PlayUnitTests` (doctest) covers the manifest and round trips on a running VM, and loads a committed v1 state (`tests/states`). Format: `docs/SAVE_STATES.md`. libretro's save and load moved onto the emulation thread in 1.3. |
| 1.5 | ✅ **Done.** **Typed settings registry** (key, type, default, scope global/per-game), replacing the scattered `PREF_*` string defines. Per-game overrides are stored next to the user's data and layered on `GameConfig.xml`. Done: `Source/core/Settings.h` holds the core's ten settings as typed handles, under their old keys. The core reads them only through it. Per-game overrides are TOML files in `<base>/games/` that apply when the game's executable loads (see `docs/SETTINGS.md`). The directory settings and the disc image path are in the registry too, which creates their default directories (`PrepareDirectories()`); the core and the frontends read them through it. Each setting describes itself (label, choices or range), and Qt's *Settings for This Game* dialog is built from those descriptions. Android, iOS and the web have no per-game screen yet. |

**Exit:** no frontend includes `ee/` or `iop/` headers directly, Phase 0 goldens are unchanged, and v1 states still load.

✅ **Met.** No frontend or host tool includes `PS2VM.h`, `ee/` or `iop/` headers, except the Qt debugger (`Source/ui_qt/DebugSupport`). The `CoreBoundary` CTest (`tools/CheckCoreBoundary.py`) fails the build if one does. The goldens are unchanged and the committed v1 state still loads (`PlayUnitTests`).

### Phase 2: Timing and scheduling (4–8 weeks)

| # | Work |
|---|---|
| 2.1 | Replace the fixed 4800-cycle slices in `CPS2VM::EmuThread` with an **event scheduler** (a priority queue keyed by EE cycle). Timers, hblank/vblank, DMA completion, SPU ticks, CDVD seeks and SIF transfers become scheduled events. The JIT exits at the next-event deadline. Done: `CEventScheduler` (`Source/EventScheduler.h`) drives the SPU update, hblank and vblank, and each slice now ends at the next event (*exact event timing*, a per-game setting, on by default). The EE timers, the IOP root counters, pending disc commands and delayed IOP threads report when they next need attention, and the slice ends there too. The SIF needs no events: its countdowns are polled status and a bind timeout. EE DMA still completes at once; timing it is DMA accuracy work (phase 3). Every golden change was reviewed (`docs/TIMING.md`): RAM contents moved, frame output didn't, and the same 47 of 78 tests match the hardware. Cost: about 1.3% more instructions. |
| 2.2 | ✅ **Done.** Make EE↔IOP synchronisation deadline-based (IOP runs at EE/8 between events) instead of using interleaved fixed steps. Done with 2.1: after each slice the IOP runs an eighth of the EE cycles that actually ran (frequency scale included, remainder carried), instead of a fixed 600, and IOP deadlines are converted to EE time. |
| 2.3 | 🔶 **Model in place.** Model CDVD read and seek timing explicitly. Many HLE timing workarounds exist only because disc reads complete too quickly. Done: `CCdvdDriveModel` tracks the head and times reads (4x DVD, 24x CD) and seeks (by distance), for cdvdman and cdvdfsv. It is behind a per-game setting, off by default, because it has not been tried on games. Still to do: try it on the private corpus (0.3b) and turn it on. |
| 2.4 | ⏸ **Blocked on 0.3b.** Remove `IdleLoopBlock` and frequency-scale entries from `GameConfig.xml` once the corresponding titles pass without them. Each entry names a commercial game, so checking it needs the private game corpus. |

**Exit:** goldens are unchanged or improved (any change is reviewed and accepted), most timing workarounds are deleted, and fps is within 5% of baseline.

### Phase 3: CPU, VU and DMA accuracy and speed (8–12 weeks, can overlap with Phase 2)

| # | Work |
|---|---|
| 3.1 | ⏸ **Deferred, measured.** Run VU1 on its own thread, fed by VIF1, with a sync point on `VU1`-dependent EE reads and on `FBRST`/`VPU-STAT` polling. Make it a setting with per-game opt-out. Why it waits: Play runs a VU1 program to its end (up to 500,000 cycles) as soon as VIF1 or `CMSAR1` starts it, and VIF1 processes a DMA chain to its end inside the EE store that starts it. So nothing else is running while VU1 works: in `vu1_xform`, the 18,433 programs (527 a frame) take 48% of all instructions, all of it inside that store, and VIF1's own work between two `MSCAL`s, the only work a VU1 thread could overlap without changing results, is about 2,300 instructions against 28,000 for a program (a ceiling of about 4%, less than a thread handoff per program costs). A VU1 thread pays off once VIF1 DMA runs in emulated time, so the EE runs while VU1 works, as on hardware. That is a timing-model change that goes with the DMA timing work (2.3, 2.4) and needs the game corpus to check. The design for then: hand each program to the worker; have the EE thread wait for it before any access to VU1 memory, VIF1, the GIF or GS registers, `FBRST`/`CMSAR1`, and before every save, load or reset; run the program inline when `FBRST` enables T/D-bit interrupts; and pass the GS `SIGNAL`/`FINISH` interrupts the worker raises to the INTC at the next sync point, so results stay deterministic. |
| 3.2 | ✅ **Done** (except as listed). Finish VU flag and pipeline modelling: the `TODO: Write A/CF/P` items, the cross-block hazard in `VuBasicBlock.cpp`, and the Q/P pipeline. Grow `VuTest` for each fix. Done: `CLIP` clamps its operands; the EFU has the missing `EATAN`, takes `ESQRT`/`ERSQRT` of the absolute value, and computes `ESQRT`/`ERSQRT`/`ERCPR`/`ESADD`/`ERSADD`/`ELENG`/`ERLENG`/`ESUM`/`ESIN` with PS2 float arithmetic (`VuEfu.cpp`; `vu/lower/efu` from 123 to 55 differing lines; VuTest `EfuTest`); `DIV`/`SQRT`/`RSQRT` set the I/D and sticky status flags and `CFC2` reads CMSAR0/1 and the reserved registers (`DivFlagsTest`); opt-in exact addition `ps2.vu.accurateadd` in micro mode (`AccurateAddTest`, `vu/games/triace`) and in COP2 macro mode (`PlayUnitTests`); `WAITQ` and a DIV/SQRT/RSQRT on a busy FDIV unit stall, and every EFU instruction waits for the previous EFU result (`QpSyncTest`; this was the "Write P" item); FMAC writes still pending at the end of a short block carry to the next one (`CrossBlockStallTest`); unread sticky-flag updates fold within a block (`StickyCarryTest`). "Write A" and "Write CF" need no tracking: ACC is forwarded (MULA/MADDA chains issue every cycle) and the clip flag has its own pipeline. VuTest assertions now fail in optimized builds. Not done: the last-bit precision of `EATAN`/`EEXP` and of a few other EFU results (the hardware's algorithms aren't known); a VU multiplier last-bit quirk (no hardware test covers VU multiplies, so no evidence it matches the EE FPU's); replacing the BGDA "special integer loop" case and the `Vu1BlockNoClamping` entries, which need the game corpus to check. |
| 3.3 | ✅ **Done.** Arbitrate VIF/GIF paths correctly: `MSCALF` waits for PATH1/2. Model GIF PATH3 masking. Done so far: `STMOD` mode 3, V2 unpacks fill z/w, VIF1 `NUM` reads 256 for a pending 256-item unpack, a bulk-copy path for V4-32 unpacks (-9% instructions on `vu1_xform`), and the VIF FIFO: DMA finishes into it while the VIF is stalled on an `i` bit, and `FBRST.RST` empties it (`dma/vif/intstall`). All `dma/vif` tests match. `GIF_MODE.M3R` now masks PATH3 like VIF1 `MSKPATH3` (PATH3 resumes only when both are clear), and `GIF_STAT` reports `M3R` and `IMT` (`tools/UnitTests/GifTests.cpp`). `MSCALF` needs no stall: PATH1 packets go to the GIF whole when kicked, and the only way to leave a PATH2 packet open is a `DIRECT` without EOP whose rest comes through the same VIF after the `MSCALF`, which deadlocks hardware too. |
| 3.4 | ✅ **Done** (default pending the corpus). EE FPU: make clamping and rounding modes per-block analysis results instead of per-game patches. Done so far: `C.cond.S` compares exactly and `CVT.W.S` saturates on every host; FCR31 I/D/O/U cause and sticky flags; `DIV.S`/`SQRT.S`/`RSQRT.S` correctly rounded on every host (`Ps2Float`); `MAX.S`/`MIN.S` in sign-magnitude order; and the opt-in exact mode `ps2.ee.fpuaccurate` (the "slow path"), whose add/multiply models reproduce all 452 hardware add/sub/mul/madd results in the tests. EE MMI: the missing `PADSBH`, `PMADDW`, `PMSUBW`, `PMADDUW`, `PMSUBH`, `PDIVUW`, `PMTHL`, `PMFHL.SLW`; branches in delay slots; EE `LWR` keeps the upper 32 bits. All `cpu/ee_fpu` and `cpu/ee_simd` tests match except one `RSQRT` last bit and a `BC1T` chain quirk. Per-block analysis: with `ps2.ee.fpuexactcompares`, each block compiles the arithmetic whose results reach a compare or a conversion to integer with the exact models (`CCOP_FPU::FindCompareInputs`, +18% on `ee_fpu`). The rounding patches in `GameConfig.xml` fix collisions, hangs and soft-locks, all of them decided by such compares. It is opt-in for now: the same expression could come out exact in one block and host-rounded in another, where hardware gives one value, and only the game corpus can show that this fixes the patched games without breaking others. Turning it on by default and removing those patches is a corpus step, like 2.4. |
| 3.5 | ✅ **Done.** JIT (vendored `deps/CodeGen`): block linking (already in place), register caching across blocks, and a block-invalidation audit on self-modifying code. Done: the EE performance counters are exact to the block inside an execution slice (`cpu/ee_cop0/performance`); VU blocks fold unread sticky-flag updates into one (-15% VU1 code in `vu1_xform`, VuTest `StickyCarryTest`); the GIF `PACKED` loop and the GS write-buffer scan are cheaper (-16% on `gif_path3`). The carried flags live in a scratch word on `CMIPS`, outside the saved state, because a block always runs to its end before a state can be saved, so the save-state format didn't change. SMC audit: native builds catch writes to compiled EE pages with page protection, which covers every writer (EE stores, DMA, HLE modules). WebAssembly, 32-bit ARM Apple and tvOS had no detection at all. They now use a software scheme: compiled pages are removed from a separate store page table (`CMIPS::m_pageWriteLookup`), so EE stores to them take the memory proxies, and every other writer to EE RAM (DMA channels 3 and 8, SIF, the HLE CDVD/file I/O/memory card modules, the HLE kernel's program loads) reports through `CDMAC::NotifyRamWrite`. Cost on the benchmarks when forced on: +1% `ee_int`/`ee_fpu`, +2.7% `vu1_xform`; native code is unchanged. `SmcTests.cpp` forces it on so every CI host runs it. VU micro memory needs no audit: VIF `MPG` already drops the VU blocks it overwrites. Deferred, with reasons: *VU operand clamping per block*: the clamp is what keeps exponent-255 values from turning into host infinities and NaNs, so removing it from a block needs proof that no input can be exponent 255, which an analysis inside one block can't give (inputs come from memory and earlier blocks). Only a game corpus could show which blocks are worth a guarded fast path. *Register caching across blocks*: blocks are linked, but each one loads and stores guest registers through the context; keeping them in host registers across links needs CodeGen to support live-in register maps for every backend (x86-64, AArch64, AArch32, wasm), a larger change than this phase, and the profiles so far (`docs/PERFORMANCE.md`) show time in FPU and VU arithmetic, not register traffic. Both move to phase 8, where the corpus and the performance dashboard can measure them. |
| 3.6 | ✅ **Done** (threading deferred, as below). IPU: move MPEG decode off the EE thread and verify it against reference output. Done so far: a reference test (`tools/UnitTests/IpuTests.cpp`, data in `tests/ipu`) drives the IPU the way an MPEG-1 player does (headers on the EE, `SETIQ`, one `IDEC` per slice) and compares the pictures with ffmpeg's decode of the same stream (63.5 dB, at most 3 levels off), plus a hash of the exact output; decode is about twice as fast with bit-identical output (`docs/PERFORMANCE.md`). Threading: the IPU works in lockstep with DMA channels 3 and 4 through 240-byte FIFOs, and games refill the movie buffers in RAM while it decodes, so a decoder thread would have to stop at every FIFO refill to stay deterministic. Making decode cheap on the EE thread does more for less risk, so threading waits for game profiles that show the IPU as the bottleneck. Open accuracy questions, which need hardware results: the colour conversion uses full-range (JPEG) coefficients, while MPEG video is studio-range; and dequantisation always uses MPEG-1 oddification, without MPEG-2's mismatch control. |

**Exit:** VuTest and the regression suite pass, and 3D-heavy test scenes speed up measurably.

**Exit check (phase 3 closed):** VuTest, `PlayUnitTests` (including the new GIF, VU macro, FPU compare and SMC tests) and all 22 ctest targets pass; AutoTest matches every golden (63 of 78 ps2autotests match hardware). Speed, in instructions on the benchmarks (`docs/PERFORMANCE.md`): `vu1_xform` from 1,296M to 1,072M (-17%) and `gif_path3` from 1,631M to 1,363M (-16%); IPU decode -47%. The accuracy settings that cost speed are opt-in per game (`ps2.ee.fpuaccurate`, `ps2.ee.fpuexactcompares`, `ps2.vu.accurateadd`). Moved on: the VU1 thread (3.1) waits for DMA timing in emulated time; IPU threading (3.6) waits for game profiles; per-block VU clamping and register caching (3.5) move to phase 8; the defaults of the opt-in settings, and the last EFU bits, VU multiplier quirk, BGDA loop and `Vu1BlockNoClamping` items of 3.2, need the corpus or hardware traces.

Progress is logged in `docs/ACCURACY.md`: 63 of 78 ps2autotests now match hardware, up from 47, and no golden got worse.

### Phase 4: HLE BIOS restructuring (6–10 weeks)

| # | Work |
|---|---|
| 4.1 | ✅ **Done.** Split `PS2OS.cpp` and `IopBios.cpp` into per-domain units (threads, semaphores/events, alarms/timers, memory, module loader, interrupts). Behaviour must stay identical, enforced by the goldens. Done: the IOP kernel is `IopBios.cpp` (setup, state, exceptions), `IopBios_Modules`, `_Threads`, `_Sync` (semaphores, event flags, message boxes), `_Memory` (FPL/VPL), `_Interrupts` (alarms, VBlank and interrupt handlers) and `_Debug`; the EE kernel is `PS2OS.cpp` (boot, ELF loading, syscall dispatch), `PS2OS_Assembler`, `_Threads`, `_Semaphores`, `_Interrupts` (INTC/DMAC handlers, alarms), `_Tlb`, `_Syscalls` and `_Debug`. The shared layout and syscall numbers are in `IopBios_Private.h` and `PS2OS_Private.h`. The functions moved unchanged; every file is under 1,000 lines and every golden is unchanged. |
| 4.2 | ✅ **Done.** Fix the known HLE defects: alarm cancel race (`IopBios.cpp:1374`), module unload (`795-801`), thread relink wait state (`1311/1324`), ioman handle leaks (`Iop_Ioman.cpp:157/882`), and McServ operations beyond rename (`Iop_McServ.cpp:860`). Done: `CancelAlarm` matches the handler and its argument, and a handler can't cancel its own alarm while it runs (`PlayUnitTests` `IopKernelTests.cpp`); `UnloadModule` drops the module's subroutines and debugger entry and checks the memory release; `DelayThread` is a wait state, and the thread goes to the end of its priority's queue when it wakes; a user device's open and close run through thunks that free the file handle and its descriptor when the open fails or the file closes; McServ `SetFileInfo` keeps the modification time on the host file, and accepts the creation time and attributes, which host files can't keep (`McServTests.cpp`). The IOP kernel tests found more: event flags, message boxes, thread creation and status, `ReleaseWaitThread`, `pAllocateVpl` and `printf` formatting now match hardware (`docs/ACCURACY.md`; ps2autotests from 63 to 72 of 78). |
| 4.3 | ✅ **Done.** Build a syscall trace/diff tool that runs a title, logs HLE syscalls with arguments and results, and diffs two builds. Done: `CCore::SetSyscallTraceListener` reports every EE syscall and IOP HLE module call with its thread, arguments, result and caller; `tools/SyscallTrace` adds `playtrace`, which writes them to a text file, and `diff_traces.py`, which compares the EE and IOP calls of two traces and shows the first difference and the changed call counts (`tools/SyscallTrace/README.md`, ctest `SyscallTrace`). Its first trace found that IOP `printf` returned a stale V0 instead of the number of characters printed; fixed. |
| 4.4 | ✅ **Done.** Put the HLE BIOS behind a `BiosProvider` interface (EE kernel syscalls, IOP module set, boot sequence) so Phase 4b can add a second provider without touching the HLE code. Done: the machine reaches its BIOS through three interfaces. `Ee::CBiosBase` (`Source/ee/Ee_BiosBase.h`, new) is what the EE subsystem needs: the syscall, TLB, interrupt and return-from-exception hooks, reset, vblank and save state; `CPS2OS` implements it and the EE subsystem calls only it. `Iop::CBiosBase` already played that role on the IOP. `Play::CBiosProvider` (`Source/BiosProvider.h`) is the machine-level side: connecting the BIOS to the machine's devices after a reset, the boot sequence (ELF, disc, a BIOS path for `LoadExecPS2`), the running program's name, the disc, pads, program output and syscall tracing, and the events the BIOS sends back. `CHleBiosProvider` implements it with the HLE kernels; `CPS2VM`, `CCore` and `GameConfig` use only the provider. Still HLE-only by design: the debugger, the arcade drivers (they install HLE modules) and `CCore::BootIopModule` (the test tools' module runner). For Phase 4b, a console-BIOS provider adds its own `Ee::CBiosBase` and `Iop::CBiosBase` and is chosen in `CPS2VM::CreateVM`; the subsystems still build the HLE kernels themselves, so that step moves the construction into the providers. All goldens are unchanged. |

**Exit:** no kernel source file over about 1,000 lines, and the regression suite is unchanged or improved.

**Exit check (phase 4 closed):** the largest kernel source file is `IopBios_Modules.cpp` at 976 lines (from 4,367 for `IopBios.cpp` and 3,862 for `PS2OS.cpp`). ps2autotests: 72 of 78 match hardware, up from 63; the six that don't are listed in `docs/ACCURACY.md`. All 23 ctest targets pass (`SyscallTrace` is new) and AutoTest matches every golden. Speed is unchanged: `ee_int` 2,927M instructions and `vu1_xform` 1,075M, against 2,924M and 1,072M at the end of phase 3 (`docs/PERFORMANCE.md`). Moved on: building the kernels inside the BIOS providers, rather than in the EE and IOP subsystems, is the first step of Phase 4b (see 4.4).

### Phase 4b: Optional real-BIOS (LLE) boot (12–20 weeks, after Phases 2 and 4)

The built-in HLE BIOS stays the default and still needs no files. LLE is opt-in: the user selects a BIOS dump from their own console. **The project never ships, downloads or links to BIOS files.**

| # | Work |
|---|---|
| 4b.1 | ✅ **Done.** **BIOS management:** a setting for the BIOS directory, plus detection of region and version by hashing known dumps, with clear errors for bad dumps. Global setting with per-game override: `Built-in (HLE)` / `Console BIOS (LLE)`. Done: `CBiosImage` (`Source/BiosImage.h`) checks a dump's size, finds its ROM directory, reads ROMVER (version, region, console or development unit, date), hashes ROM0 for its identity and picks up ROM1/ROM2/EROM files next to it. There is no table of known dumps: the ROM's own version string identifies it, and the hash keys save states. Settings: `ps2.bios.mode` (game scope), `ps2.bios.directory`, `ps2.bios.image`. User guide: `docs/BIOS.md`. |
| 4b.2 | ✅ **Done.** **ROM mapping:** map the user's ROM0 at `0x1FC00000` for both the EE and IOP, and ROM1/ROM2/EROM where present. Reset vectors start in the ROM, and the HLE syscall hooks and module substitutions are turned off in LLE mode. Done: ROM0 is mapped on both processors and the other ROMs at `0x1E000000`. `CLleBiosProvider` puts `Ee::CLleBios` and `Iop::CLleBios` in place of the HLE kernels: both start at `0xBFC00000` and deliver system calls and interrupts to the BIOS's vectors (BEV or RAM). The IOP gets RFE and can run code from ROM. The machine holds both providers and `CPS2VM::SelectBios` picks one at each boot: disc boots follow the setting, and program files and arcade boards always use HLE. A disc's per-game settings apply before the boot, by the boot executable named in `SYSTEM.CNF`. Tested with a synthetic ROM that the test assembles (`tools/UnitTests/LleBiosTests.cpp`); no real dump is used in CI. HLE goldens unchanged. |
| 4b.3 | ⏳ **Not started; needs a dump to validate.** **Hardware the HLE path skips:** the CDVD register block at `0x1F402000` with MechaCon commands, NVRAM (stored per BIOS dump), and S-commands such as the RTC; SIO2 at full hardware level for pads and memory cards (including memory-card authentication); SIF hardware handshake; IOP DMA channels and interrupt controller; DEV9 and SPEED stubs; GS privileged registers during BIOS boot. |
| 4b.4 | ⏳ **Blocked on 4b.3.** **Boot paths:** a "fast boot" option that skips the BIOS logo/menu and boots the disc directly, plus a "full boot" option that runs the browser, so memory-card management and system configuration can use the real OSD |
| 4b.5 | ⏳ **Blocked on 4b.3.** **Hybrid mode (stretch goal):** a real IOP running the BIOS's own modules with the HLE EE kernel, or the reverse. Useful for isolating HLE bugs. |
| 4b.6 | ⏳ **Blocked on 4b.3.** **HLE vs LLE diffing:** use the syscall trace tool (4.3) to run a title in both modes and report where HLE results diverge. This turns LLE into a tool for improving HLE accuracy. |
| 4b.7 | ✅ **Done.** Save states record which BIOS mode and dump hash they were made with, and refuse to load across modes. Done: the manifest's `bios` field (`hle`, or `lle:` and the dump's hash). Loading under another mode or dump is refused before anything changes, with a message naming the BIOS to boot. Older states count as `hle`. |

**Exit:** a representative slice of the commercial corpus boots and passes its goldens in LLE mode, fast boot and full boot both work, and HLE results are unchanged.

### Phase 5: Graphics (10–16 weeks)

| # | Work |
|---|---|
| 5.1 | ✅ **D3D9 and GL-Win32 dropped; Vulkan is the default.** **Settle the back-end strategy.** Make Vulkan the primary renderer on desktop and Android, with Metal through MoltenVK on Apple platforms. Keep OpenGL ES / WebGL only for the web build and legacy devices. **Drop D3D9 and GL-Win32** after one release cycle with deprecation warnings. Done: `GSH_Direct3D9` and `GSH_OpenGLWin32` are removed. Their only remaining user was AutoTest on Windows (`--gs-handler d3d9/ogl`); the Qt frontend had already stopped offering them. There was no deprecation cycle because this fork has no releases (decision 1). The Qt frontend now falls back to OpenGL when Vulkan is selected but no Vulkan device is present, rather than failing. Vulkan is now the default renderer in Qt and Android, since it supports upscaling (5.3). Both fall back to OpenGL when no Vulkan device is present: Android gained the check that Qt already had. Existing installs keep the renderer saved in their configuration, because every preference is saved, so only new installs start on Vulkan. The Android setting no longer calls Vulkan experimental. |
| 5.2 | ✅ **One renderer, chosen per device, one shader generator.** Merge `GSH_VulkanDrawDesktop` and `GSH_VulkanDrawMobile` into one path with capability flags. Done:<br>• Every build has both draw paths, picked at run time from the device's features (`CGSH_Vulkan::GetDeviceCaps`). Fragment shader interlock selects the interlock path, used on desktop until now. Without it, the renderer uses the render-pass path, used on Android until now. 8 and 16 bit storage selects the transfers' direct stores. The `GSH_VULKAN_FLAVOR` compile switch is gone. Devices without interlock are now usable on desktop instead of being refused, and the instance asks for Vulkan 1.2 only where the loader has it.<br>• The setting `renderer.vulkan.basicfeatures` forces the render-pass path, to work around driver problems and to test it on desktop.<br>• `playbench --gs vulkan` draws off screen, and `--gs-ram-hash`/`--gs-ram-dump` capture GS memory at a frame. The new `tests/bench/gs_scenes.elf` draws the GS features the paths implement differently.<br>• The `VulkanDrawPaths` test checks that both paths leave the same GS memory, allowing a few off-by-one bytes from bilinear rounding ties. CI runs it on lavapipe. It found that the render-pass path drew points as triangles. The fix moved the topology choice into the shared `CDraw`.<br>• The draw fragment shaders share one generator in `CDraw`: texture sampling (mip level, filtering, clamping, CLUT), the texture function, fog, the depth test and blending. Only reading and writing the frame and depth buffers differs: GS memory under interlock, input attachments between the load and store subpasses otherwise. The render-pass path gained what only the interlock path had: dynamic mipmap LOD, the level a static LOD picks (it sampled level-one memory with base-level coordinates), and the guard for infinite ST. While a render pass draws, GS memory still holds what was there when it began, so that path needs no memory copy to texture from the frame buffer.<br>• `gs_scenes` now covers mipmaps picked per primitive, per pixel and by K; sprites textured from their own frame buffer; and 24 bit and depth-format frame buffers. Breaking the render-pass path's mip uniform offset makes `VulkanDrawPaths` fail.<br>• Fixed in both paths: a sprite that ended a batch, because it overlapped an earlier one while texturing from the frame buffer, was left out of the next batch's drawn area. A later sprite over it would read stale memory.<br>Open, for the game corpus to settle: sprites carry a Q of one, so dynamic LOD always picks the base level for them. And a sprite that textures from an area drawn earlier in the same batch reads it as it was before the batch. Checking each sprite's source area would fix that, but it would split the tiled full-screen effects the batching is there for (MGS3, Shaolin Monks, Tales of Legendia), and the GS texture cache may make games expect the older data anyway. |
| 5.3 | ✅ **Add upscaling to Vulkan** (internal resolution multiplier with correct handling of upscaled readback), so it matches the OpenGL feature set. Done:<br>• `renderer.opengl.resfactor` now applies to Vulkan as well, and can be changed while a game runs.<br>• Upscaled readback is handled by never letting the upscaled pixels reach GS memory. GS memory is drawn at the console's resolution as before, so reads, local copies and textures from the frame buffer are exact by construction. `CDrawScaled` follows the native-resolution draw and replays draws to the buffers being displayed into scaled images. It uses the render-pass path's pipelines with a larger viewport, and a separate image for each frame buffer and depth buffer, keyed by address, width and format.<br>• The scaled images track GS memory page by page. Pages become invalid when something writes memory that the images didn't mirror: transfers, draws to other buffers or other views of the same memory (such as a 24 bit view of a 32 bit buffer), and resets. Before an image is drawn to or displayed, a compute shader scales its invalid pages up from memory. Presentation reads displayed buffers from their images, and screenshots read them at the scaled size.<br>• On the render-pass path, a render pass is never ended early for the replay: the scaled draws are recorded when it ends. Ending it early would change what its later draws read, and so change GS memory.<br>• `playbench --screenshot` writes the displayed image. The `VulkanUpscaling` test runs `gs_scenes` at 1x and 3x on both draw paths. It checks that GS memory is identical and that the centre of each 3x3 block matches the 1x pixel. `gs_scenes` now sets up a display and draws through a 24 bit view of its frame buffer. The test fails when transfers or draws don't invalidate pages, or when invalid pages aren't scaled up.<br>Differences from OpenGL: effects drawn into other buffers and then copied or textured into the displayed one keep the console's resolution. Lines stay one pixel wide. The factor is limited by the device's largest viewport. |
| 5.4 | Reduce EE stalls on GS readback: track transfers asynchronously and only sync when the EE actually reads GS memory |
| 5.5 | Add post-processing (deinterlace modes, CRT/scanline, integer scaling, aspect correction) as one shared presentation pass |
| 5.6 | Add a pipeline/shader cache on disk with prewarming to remove first-use stutter |

**Exit:** two back ends are left, Vulkan has feature parity, and GS golden hashes match between back ends where the output is deterministic.

### Phase 6: Audio and input (3–5 weeks)

| # | Work |
|---|---|
| 6.1 | Replace OpenAL, WaveOut and XAudio2 with **SDL3 audio** on desktop. SDL3 is already needed for input (6.3), so one dependency covers both, and SDL3 also handles device hot-swap. Keep libretro, web and the mobile platforms as host-provided sinks. |
| 6.2 | Add a resampler and **time-stretching** so audio stays clean below full speed. Make latency a setting. |
| 6.3 | Replace evdev, macOS HID, DirectInput and XInput with **SDL3 gamepad** on desktop. This gives hot-plug, a controller database, rumble, gyro, and pressure-sensitive buttons where the hardware supports them. |
| 6.4 | Audit the SPU2 TODOs (`Iop_SpuBase.cpp:818`) and extend `SpuTest` |

### Phase 7: Frontends and UX (6–10 weeks, can start after Phase 1)

| # | Work |
|---|---|
| 7.1 | **Qt:** split `mainwindow.cpp` into a library view, a session controller and settings pages built from the typed settings registry (1.5). Add per-game settings UI, a save-state manager with thumbnails, and a controller-mapping UI on top of SDL3. |
| 7.2 | **libretro:** bring core options up to the full settings registry, add a Vulkan hardware-render path, and support save states through v2 |
| 7.3 | **Web player:** remove its threading special cases (they become the norm after 1.3), and add OPFS-backed save storage |
| 7.4 | **Android/iOS:** share library scanning and the settings schema through `PlayCore`, and retire `UiDesign.md` in favour of current design notes |
| 7.5 | Compatibility: link the compatibility tracker from the game list, and let users export a game config to report |

### Phase 8: Continuous hardening (ongoing)

- Run fuzzers nightly, run sanitizer CI on every PR, and schedule clang-tidy and coverage reports.
- Grow the regression corpus with each compatibility fix (one test or golden per fixed issue).
- Publish a performance dashboard tracking fps per corpus title per commit.

---

## 4. Suggested sequence of first PRs

1. `deps: vendor submodules into the repository` (0.0)
2. `build: pin C++20 and add sanitizer presets` (0.1)
3. `autotest: headless golden-hash mode with GSH_Null + frame dumps` (0.2)
4. `ci: run homebrew corpus and ASan build on Linux` (0.5)
5. `ci: self-hosted commercial-corpus job reading from private storage` (0.3b)
6. `fuzz: libFuzzer targets for ISO9660/CHD/ELF` (0.4)
7. `states: add v2 manifest with versioning, keep v1 loader` (1.4)
8. `core: introduce PlayCore API and migrate AutoTest as first consumer` (1.1/1.2)

Each of these is small, can be reviewed on its own, and does not change emulation behaviour.

## 5. Risks

| Risk | Mitigation |
|---|---|
| Changes to the scheduler and VU threading cause widespread regressions | Phase 0 goldens are required, and new behaviour sits behind settings until it reaches parity |
| Fixes made upstream after the fork are no longer picked up automatically | Review upstream commits monthly and cherry-pick compatibility fixes by hand |
| Dropping D3D9 and the native input/audio stacks affects some users | Give one release of deprecation warnings, and choose SDL3 and Vulkan for their broad platform coverage |
| Commercial disc images or BIOS files leak through CI | Keep them only in private storage on a self-hosted runner, never upload them as artifacts, and keep logs to hashes and titles |
| LLE work turns into a second emulator | Build it on the Phase 4 `BiosProvider` seam, and measure progress against the corpus instead of trying for full LLE coverage up front |

## 6. Decisions (recorded 2026-12-15)

| # | Question | Decision | Effect on the plan |
|---|---|---|---|
| 1 | Fork or upstream? | **This fork diverges for good.** | Vendor all submodules (0.0). No need to keep changes upstreamable. |
| 2 | Drop D3D9 and GL-Win32, standardise on Vulkan + GLES/WebGL? | **Yes.** | Phase 5.1 as written. |
| 3 | Audio and input dependency? | **SDL3 for both** (maintainer left the choice open). | One dependency instead of two. It also brings hot-plug for audio devices and controllers. Phase 6. |
| 4 | LLE BIOS? | **Add it as an option.** HLE stays the default. | New Phase 4b, built on the `BiosProvider` seam (4.4). |
| 5 | Limit the test corpus to homebrew? | **No.** Commercial games are included. | New 0.3b: commercial-game corpus in private storage on a self-hosted runner. |
