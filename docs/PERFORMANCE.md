# Performance baseline

Overhaul plan step 0.6. These numbers are the reference that later work
(the recompiler, threading and renderer changes in phases 1 to 3) is measured
against. They come from `playbench` running the programs in `tests/bench`; see
[`tests/bench/README.md`](../tests/bench/README.md) for what each program does
and how to run them.

## Reference machine

- Cloud VM, 4 vCPUs, Intel Xeon @ 2.30 GHz, x86-64 Linux (Ubuntu 24.04)
- GCC 13.3, `bench` and `profile` presets (Release, headless)
- Commit: the commit that added this file
- 120 warm-up frames, 600 measured frames, median of 5 runs
- Frame limiter off, null GS handler (no rendering), audio discarded

Raw results: `tests/bench/baseline/x86_64-linux-release.json` and
`x86_64-linux-profile.json`. Pass one to `RunBenchmarks.py --baseline` to
compare a new build with it, on the same machine.

## Speed (`bench` preset)

| Benchmark | fps | ms/frame | Spread of 5 runs |
|---|---:|---:|---:|
| ee_int | 112.5 | 8.886 | 1.7% |
| ee_fpu | 235.9 | 4.240 | 2.8% |
| vu0_macro | 146.7 | 6.815 | 1.0% |
| gif_path3 | 436.9 | 2.289 | 3.6% |
| vu1_xform | 304.4 | 3.285 | 6.7% |

60 fps is full speed. The flat-out programs (`ee_*`, `vu0_macro`) keep the
emulated EE 100% busy, so their fps is the EE recompiler's throughput:
`ee_int` runs at 1.9x the speed of a real PS2's EE.

## Time per zone (`profile` preset)

Milliseconds per frame in each `CProfiler` zone. The timers cost 2 to 10% of speed.

| Benchmark | fps | EE | IOP | SPU | GS sync | Other | GIF | VU | VIF1 |
|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| ee_int | 110.2 | 8.789 | 0.094 | 0.100 | 0.014 | 0.077 | 0 | 0 | 0 |
| ee_fpu | 230.4 | 4.056 | 0.102 | 0.097 | 0.011 | 0.074 | 0 | 0 | 0 |
| vu0_macro | 143.2 | 6.716 | 0.082 | 0.097 | 0.012 | 0.077 | 0 | 0 | 0 |
| gif_path3 | 396.9 | 0.136 | 0.071 | 0.096 | 0.019 | 0.070 | 2.127 | 0 | 0 |
| vu1_xform | 290.2 | 0.288 | 0.073 | 0.106 | 0.012 | 0.071 | 1.716 | 0.750 | 0.430 |

What the zones cover: EE is EE code (VU0 macro mode included), IOP is IOP code,
SPU is sound rendering, GS sync is the wait for the GS thread at vblank, VU is
VU microprograms (both VUs), VIF0/VIF1 is VIF command processing (unpacking),
GIF is GIF packet processing into GS register writes, and Other is everything
else on the emulation thread. Zones nest, so VU time run from a VIF `MSCAL`
counts as VU, not VIF1.

## Observations

- In `vu1_xform`, the GIF costs more than twice as much as the VU1
  microprogram on the reference machine: about 28 ns per XGKICKed vertex,
  against 12 ns to transform it. On the CI runners (AMD EPYC 7763) the two are
  about even (0.85 against 0.96 ms per frame), so the share depends on the host,
  but on both the GIF is a large part of the cost of a vertex. Every vertex
  becomes a `WriteRegister` call into the GS handler's queue, which makes it a
  target for phase 2 (batching GS writes).
- After the GIF change, the VU1 microprogram's recompiled code is the largest
  cost in `vu1_xform` (451M of 1,137M instructions): about 300 host
  instructions per loop pass of 9 VU instruction pairs. Per multiply-add, about
  20 go to the sticky status flags (sign and zero flags ORed into the flag
  pipeline), which every FMAC instruction queues even when nothing reads them
  (the MAC flag queue is already skipped when unused); 4 go to clamping both
  operands; and vector registers are stored and reloaded between instructions.
  Unused sticky updates are now folded into the block's last queued update
  (see Changes), which removed three of the four per vertex. Clamping and
  register caching are the rest of the 3.5 work.
- `gif_path3` puts 384,000 quadwords per frame through path 3 at about 5.5 ns
  each, the same per-register cost as path 1.
- The fixed cost of an idle frame (IOP, SPU, GS sync and Other) is about
  0.3 ms, so an otherwise idle game can't run faster than about 3,000 fps.
- Writable data on the same host page as recompiled code is very expensive:
  each store faults and flushes the page's code. A first version of the
  benchmarks did this and ran up to twice as slow. Games that mix code and data
  in a page will see the same; worth counting in phase 1.

## Changes

Speed changes are measured in instructions (`valgrind --tool=callgrind
--smc-check=all-non-file`, `playbench --warmup 5 --frames 30`), because
wall-clock fps on shared machines varies by 20-35% between runs. `playbench --setting key=value` runs with a setting changed. The counts
include a fixed start-up cost of about 170M instructions (VM reset).

| Change | Benchmark | Instructions before | After | Change |
|---|---|---:|---:|---:|
| VIF V4-32 unpack fast path (no mask, mode 0, CL == WL): copy whole runs from the stream | `vu1_xform` | 1,296M | 1,178M | -9.1% (unpack: 124M to 12M) |
| EE FPU `DIV.S`/`SQRT.S`/`RSQRT.S` through `Ps2Float` (exact hardware rounding) instead of inline host instructions. Accepted for correctness: the benchmark divides and takes a root for every particle every frame | `ee_fpu` | 2,912M | 3,133M | +7.6% |
| `ps2.ee.fpuaccurate` on (opt-in): every EE FPU add/multiply through `Ps2Float`. The benchmark does about 41M multiplies in 35 frames | `ee_fpu` | 3,133M | about 8,300M | about 2.7× |
| `ps2.vu.accurateadd` on (opt-in): masked SIMD adds in VU micro mode | `vu1_xform` | 1,186M | 1,460M | +23% |
| `ps2.ee.fpuexactcompares` on (opt-in): exact `Ps2Float` add/multiply for values that reach a compare or a conversion to integer in the same block. The benchmark bounds-checks every particle, so this is close to the worst case | `ee_fpu` | 3,213M | 3,806M | +18% |
| GIF `PACKED` loop keeps its state in locals and writes straight into the GS write buffer (the compiler reloaded every member after each buffered write); the emulation thread's scan of each batch for `SIGNAL`/`FINISH`/`LABEL` writes is skipped when the batch has none | `gif_path3` | 1,631M | 1,363M | -16% (`ProcessPacked` 691M to 604M, write-buffer scan 180M to 0) |
| Same change | `vu1_xform` | 1,187M | 1,137M | -4% |
| VU blocks with no `FSAND`/`FSOR`/`FSSET`: an FMAC instruction leaves its sticky flags to a later one of the block (through a scratch word outside the saved state) when that one's result is visible before the block ends; VuTest `StickyCarryTest` checks what the next block sees | `vu1_xform` | 1,137M | 1,072M | -5.7% (VU1 code 451M to 384M, -15%) |
| IPU, bit-identical output: VLC codes up to 10 bits found with one table lookup instead of a search per code length; the reference IDCT skips zero rows and is arranged so it vectorises; colour conversion uses precomputed chroma products and reads its input a run of bytes at a time instead of bit by bit. Measured with `PlayUnitTests --no-skip -tc="IPU IDEC benchmark"` (100 pictures of 128×96, 4,800 macroblocks; the test's own stream parsing, about 98M, excluded) | IPU `IDEC` | 773M (161k per macroblock) | 409M (85k per macroblock) | -47% |
| Software code protection (only on WebAssembly, 32-bit ARM Apple and tvOS; native builds keep page protection, and their code is unchanged): forced on for the measurement | `ee_int` / `ee_fpu` / `vu1_xform` | 2,924M / 3,134M / 1,072M | 2,952M / 3,162M / 1,101M | +0.9% / +0.9% / +2.7% |
| Not done, measured: a VU1 thread. In `vu1_xform`, VU1 programs are 48% of all instructions (516M over 18,433 programs), and all of it runs inside the EE store that starts the VIF1 DMA chain, so there is nothing to run alongside. VIF1 work between two programs is about 2,300 instructions against 28,000 for a program, so overlap could save at most about 4% (see 3.1 in `docs/OVERHAUL_PLAN.md`) | `vu1_xform` | | | |
| Phase 4 (HLE kernel split, kernel fixes, syscall tracing hook, BIOS provider interface): no change intended; the trace hook costs one pointer check per syscall when off | `ee_int` / `vu1_xform` | 2,924M / 1,072M | 2,927M / 1,075M | +0.1% / +0.3% |

For scale: a 640×448 picture is 1,120 macroblocks, so before this change a
30 fps movie cost about 1 billion host instructions per second on the EE
thread, and now about half that.

## The web version

Frames per second of `tests/bench` in headless Chromium, from 12 seconds after
the program starts. Each number is the range of the medians of two runs, done
in turns on the same shared machine. The native column is `playbench` there.

| Benchmark | Before | After | Native |
|---|---:|---:|---:|
| `ee_int` | 50-54 | 82-84 | 84 |
| `ee_fpu` | 26-30 | 65-74 | 120 |
| `vu0_macro` | 62 | 64-75 | 78 |
| `vu1_xform` | 64-70 | 65-72 | 309 |

- The change keeps registers in WebAssembly locals, calls helpers without going
  through JavaScript, and links blocks with tail calls (see
  [WEB.md](WEB.md)). Without tail calls, `ee_int` stays at about 56.
- `ee_fpu` got slower as it ran, because its particles' values became
  denormals, which are slow on the host. They're now turned into zeros.
- `vu1_xform` draws with a software GPU here, which is what it waits for. The
  native number doesn't draw.
- Truncating every vector operation halved `vu0_macro` (73 to 37), so that's
  only done where exact additions are asked for. Scalar truncation costs about
  5% on `ee_fpu`.
- Tried later with a homebrew game (SuperTux), with little or no effect on its
  speed (38-41 before, 39-41 after): direct access to memory for unaligned loads
  and stores, which were at most 6% of the emulation thread and only while
  loading, and the browser's own exceptions, kept because `Play.wasm` is 9%
  smaller. Compiling with `-msimd128` as well gained nothing, so it isn't used.
- In that game's menu, the emulation thread waits for the graphics thread 40-48%
  of the time. The graphics thread works about 55 ms in each second. The browser
  takes about 43 ms after each picture to go on, with a software GPU. Not
  measured with a real one.

## Memory and loading

Measured on the reference machine's kind, with a software GPU, so a frame
buffer counts as the process's own memory. `gs_scenes`:

| | Before | After |
|---|---:|---:|
| Process, no rendering | 183 MB | 32 MB |
| Process, OpenGL at 1x | 304 MB | 147 MB |
| Process, OpenGL at 4x | 425 MB | 197 MB |
| Process, OpenGL at 16x | 2,366 MB | 999 MB |
| Web page and its graphics process at 1x | 447 MB | 317 MB |
| Web page and its graphics process at 4x | 582 MB | 370 MB |
| Instructions to start up and run `gs_scenes` | 954M | 810M |
| Instructions to start up and run `card_save` | 529M | 379M |

- Recompiled code shares 1 MB blocks (`CCodeMemoryPool`) rather than taking a
  page or more for each function, and tables the machine doesn't touch take no
  memory.
- OpenGL's frame buffers have the size that's used
  ([RENDERERS.md](RENDERERS.md)).
- Reading and writing pixels of GS memory (transfers, texture updates) goes a
  line at a time, 2 to 2.9 times as fast as pixel by pixel.

Reading 12 MB in order from a compressed disc, 128 KB each frame: how long the
game waits in total.

| | Before | After |
|---|---:|---:|
| CHD | 465 to 483 ms | 10 to 11 ms |
| CSO | 85 ms | 6 ms |

It's the same work, done ahead on another thread: reading flat out isn't faster.

## Real games

Commercial games can't be part of the public suite. To measure one, keep its
image in private storage and run
`RunBenchmarks.py <playbench> --extra /private/game.iso`, which adds it to the
summary. Record such results only in private storage, along with the machine.
