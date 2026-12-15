# Play! Overhaul: Audit and Plan

_Status: proposal · Date: 2026-12-15_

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

1. **Measurable:** every change runs against an automated compatibility and regression baseline.
2. **One core, many shells:** a small, documented core API that every frontend uses, with no reaching into internals.
3. **Accuracy without per-game hacks:** an event scheduler and correct VU/VIF/GIF behaviour replace most `GameConfig.xml` workarounds.
4. **Performance:** VU1 runs on its own thread, the GS has fewer synchronisation stalls, and the JIT improves.
5. **Fewer back ends, better each:** one primary renderer, one audio stack and one desktop input stack.
6. **Durable user data:** save states are versioned and can be migrated, and settings are typed and per-game.

---

## 3. Phased plan

Rough effort is given for one experienced contributor. Phases 2–5 can overlap once Phase 1 is done.

### Phase 0: Safety net (2–4 weeks) — **do this first**

| # | Work | Files / areas |
|---|---|---|
| 0.1 | Pin `CMAKE_CXX_STANDARD 20` and turn warnings into errors for new code; add `CMakePresets` for asan/ubsan/tsan | `CMakeLists.txt`, `CMakePresets.json` |
| 0.2 | **Golden regression suite:** extend `AutoTest` to run a homebrew/test-ELF corpus headless with `GSH_Null` plus frame dumps, and record per-frame GS-RAM/framebuffer hashes and SPU output hashes. Fail on any difference. Store goldens in-repo or as a CI artifact. | `tools/AutoTest`, `FrameDump.*`, `gs/GSH_Null.*` |
| 0.3 | Add a `ps2tests`-style CPU/VU/DMA/timer conformance corpus (open-source homebrew tests only) | new `tests/` |
| 0.4 | libFuzzer targets for ISO9660, CHD, CSO/ISZ, and ELF parsing | `discimages/`, `ISO9660/`, `ElfFile.*` |
| 0.5 | Run the regression suite and one sanitizer build in CI on Linux | `.github/workflows/` |
| 0.6 | Performance baseline: headless runs with the frame limiter off, reporting frames per second and EE/IOP/VU/GS time per frame from `CProfiler` | `Profiler.*`, AutoTest |

**Exit:** CI fails on any rendering, audio or timing change in the corpus, and a fps baseline is recorded.

### Phase 1: Core boundary and lifecycle (4–6 weeks)

| # | Work |
|---|---|
| 1.1 | **Define `PlayCore` (`Source/core/Core.h`):** a narrow API covering create, destroy, boot (disc/ELF/arcade), run/pause/step, reset, save/load state, register host callbacks (video, audio, input, log), and get/set typed settings. Make `CPS2VM` internals private. |
| 1.2 | Move each frontend (Qt, libretro, web, Android JNI, iOS, AutoTest, PsfPlayer) onto `PlayCore`, one at a time behind the same API |
| 1.3 | **Rework the threading contract.** Replace the polled `CMailBox` with a command queue that blocks on a condition variable, so the paused thread no longer polls every 100 ms. Write down which calls are async and which are sync. Make the web build's special cases the general design, not exceptions. |
| 1.4 | **Save-state v2:** add a top-level manifest with format version, build, game ID and per-subsystem section versions. Write a loader that migrates v1 states or refuses them with a clear message. |
| 1.5 | **Typed settings registry** (key, type, default, scope global/per-game), replacing the scattered `PREF_*` string defines. Per-game overrides are stored next to the user's data and layered on `GameConfig.xml`. |

**Exit:** no frontend includes `ee/` or `iop/` headers directly, Phase 0 goldens are unchanged, and v1 states still load.

### Phase 2: Timing and scheduling (4–8 weeks)

| # | Work |
|---|---|
| 2.1 | Replace the fixed 4800-cycle slices in `CPS2VM::EmuThread` with an **event scheduler** (a priority queue keyed by EE cycle). Timers, hblank/vblank, DMA completion, SPU ticks, CDVD seeks and SIF transfers become scheduled events. The JIT exits at the next-event deadline. |
| 2.2 | Make EE↔IOP synchronisation deadline-based (IOP runs at EE/8 between events) instead of using interleaved fixed steps |
| 2.3 | Model CDVD read and seek timing explicitly. Many HLE timing workarounds exist only because disc reads complete too quickly. |
| 2.4 | Remove `IdleLoopBlock` and frequency-scale entries from `GameConfig.xml` once the corresponding titles pass without them |

**Exit:** goldens are unchanged or improved (any change is reviewed and accepted), most timing workarounds are deleted, and fps is within 5% of baseline.

### Phase 3: CPU, VU and DMA accuracy and speed (8–12 weeks, can overlap with Phase 2)

| # | Work |
|---|---|
| 3.1 | **Run VU1 on its own thread**, fed by VIF1, with a sync point on `VU1`-dependent EE reads and on `FBRST`/`VPU-STAT` polling. Make it a setting with per-game opt-out. |
| 3.2 | Finish VU flag and pipeline modelling: the `TODO: Write A/CF/P` items, the cross-block hazard in `VuBasicBlock.cpp:388/513`, and the Q/P pipeline. Grow `VuTest` for each fix. Remove `Vu1BlockNoClamping` entries once they are no longer needed. |
| 3.3 | Arbitrate VIF/GIF paths correctly: `MSCALF` waits for PATH1/2 and FIFO reset happens on `FBRST` (`Vif.cpp:213-220, 536`). Model GIF PATH3 masking. |
| 3.4 | EE FPU: make clamping and rounding modes per-block analysis results instead of per-game patches, and add a "full IEEE-compatible" slow path for debugging |
| 3.5 | JIT (`deps/CodeGen`): block linking, register caching across blocks, and a block-invalidation audit on self-modifying code. Coordinate this with the CodeGen repository. |
| 3.6 | IPU: move MPEG decode off the EE thread and verify it against reference output |

**Exit:** VuTest and the regression suite pass, and 3D-heavy test scenes speed up measurably.

### Phase 4: HLE BIOS restructuring (6–10 weeks)

| # | Work |
|---|---|
| 4.1 | Split `PS2OS.cpp` and `IopBios.cpp` into per-domain units (threads, semaphores/events, alarms/timers, memory, module loader, interrupts). Behaviour must stay identical, enforced by the goldens. |
| 4.2 | Fix the known HLE defects: alarm cancel race (`IopBios.cpp:1374`), module unload (`795-801`), thread relink wait state (`1311/1324`), ioman handle leaks (`Iop_Ioman.cpp:157/882`), and McServ operations beyond rename (`Iop_McServ.cpp:860`) |
| 4.3 | Build a syscall trace/diff tool that runs a title, logs HLE syscalls with arguments and results, and diffs two builds |
| 4.4 | **Decision needed:** whether to add an optional LLE BIOS path. It is a large project and would change the project's "no BIOS needed" promise. The recommendation is to defer it and reconsider after Phase 4.3 shows where HLE fidelity is lacking. |

**Exit:** no kernel source file over about 1,000 lines, and the regression suite is unchanged or improved.

### Phase 5: Graphics (10–16 weeks)

| # | Work |
|---|---|
| 5.1 | **Settle the back-end strategy.** Make Vulkan the primary renderer on desktop and Android, with Metal through MoltenVK on Apple platforms. Keep OpenGL ES / WebGL only for the web build and legacy devices. **Drop D3D9 and GL-Win32** after one release cycle with deprecation warnings. |
| 5.2 | Merge `GSH_VulkanDrawDesktop` and `GSH_VulkanDrawMobile` into one path with capability flags |
| 5.3 | Add upscaling to Vulkan (internal resolution multiplier with correct handling of upscaled readback), so it matches the OpenGL feature set |
| 5.4 | Reduce EE stalls on GS readback: track transfers asynchronously and only sync when the EE actually reads GS memory |
| 5.5 | Add post-processing (deinterlace modes, CRT/scanline, integer scaling, aspect correction) as one shared presentation pass |
| 5.6 | Add a pipeline/shader cache on disk with prewarming to remove first-use stutter |

**Exit:** two back ends are left, Vulkan has feature parity, and GS golden hashes match between back ends where the output is deterministic.

### Phase 6: Audio and input (3–5 weeks)

| # | Work |
|---|---|
| 6.1 | Replace OpenAL, WaveOut and XAudio2 with **one cross-platform back end** (cubeb or SDL3 audio). Keep libretro and web as host-provided sinks. |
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

1. `build: pin C++20 and add sanitizer presets` (0.1)
2. `autotest: headless golden-hash mode with GSH_Null + frame dumps` (0.2)
3. `ci: run regression corpus and ASan build on Linux` (0.5)
4. `fuzz: libFuzzer targets for ISO9660/CHD/ELF` (0.4)
5. `states: add v2 manifest with versioning, keep v1 loader` (1.4)
6. `core: introduce PlayCore API and migrate AutoTest as first consumer` (1.1/1.2)

Each of these is small, can be reviewed on its own, and does not change emulation behaviour.

## 5. Risks

| Risk | Mitigation |
|---|---|
| Changes to the scheduler and VU threading cause widespread regressions | Phase 0 goldens are required, and new behaviour sits behind settings until it reaches parity |
| JIT and Framework changes span submodule repositories owned upstream | Decide early whether to vendor the submodules into this fork or coordinate upstream (see §6) |
| Dropping D3D9 and the native input/audio stacks affects some users | Give one release of deprecation warnings, and choose SDL3 and Vulkan for their broad platform coverage |
| Diverging from upstream `jpd002/Play-` makes merges painful | Land behaviour-preserving refactors first, in small PRs, so they can also be offered upstream |

## 6. Decisions needed from the maintainer

1. **Fork or upstream:** will this fork diverge for good, or should changes stay upstreamable? This decides whether to vendor `deps/*`.
2. **Back-end cuts:** are you happy to drop D3D9 and GL-Win32, and to standardise on Vulkan (desktop/Android/Apple via MoltenVK) plus GLES/WebGL?
3. **Audio and input dependency:** SDL3 for both, or cubeb for audio and SDL3 for input only?
4. **LLE BIOS:** stay HLE-only (recommended for now), or add an optional LLE path?
5. **Test corpus licensing:** only open-source homebrew in-repo, or also private commercial-game traces in CI storage?
