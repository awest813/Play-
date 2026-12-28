# Benchmark programs

Small PS2 programs that load the emulator in a known, repeatable way, for the
performance baseline (overhaul plan step 0.6). They are open source and
freestanding (no PS2 SDK, no C library), and the built ELFs are committed, so
running the benchmarks needs no MIPS toolchain.

| Program | What it exercises | Shape |
|---|---|---|
| `ee_int.elf` | EE integer code: CRC32, insertion sort, pointer chasing | runs flat out |
| `ee_fpu.elf` | EE FPU: particle update with `sqrt.s` and division, 4x4 matrix chains | runs flat out |
| `vu0_macro.elf` | VU0 macro mode (COP2): vertex transform with `vmula`/`vmadd` | runs flat out |
| `gif_path3.elf` | DMA channel 2 and the GIF (path 3): 64 packets of 2000 sprites per frame | paced to vsync |
| `vu1_xform.elf` | VIF1 DMA, UNPACK, a VU1 microprogram, XGKICK (path 1): 512 batches of 120 vertices per frame | paced to vsync |
| `gs_scenes.elf` | GS features renderers implement differently: shading, depth, blending, alpha and destination alpha tests, 32 and 8 bit (CLUT) textures, filtering, wrapping, fog, masks, scissoring, local copies, mipmaps (per primitive, per pixel, fixed LOD), sprites textured from their own frame buffer, 16 bit, 24 bit and depth-format frame buffers | paced to vsync |
| `gs_readback.elf` | GS readback: draws 48 large sprites and a small one whose colour encodes the frame number, then reads the small one back through VIF1 (local to host transfer) and exits if the colour is not this frame's | paced to vsync |
| `gs_edges.elf` | Checks pixels: bilinear filtering at the edges of a clamped texture (32 bit, and 8 bit with a CLUT) in each mipmap level, dithering, 16 bit frame buffers read back, buffers next to one another in memory, and textures drawn at their own size (32 bit, and 8 bit with a CLUT). Exits at the first wrong one and says which on the debug port (`playbench --console`) | paced to vsync |
| `gs_exact.elf` | The same for whole-number arithmetic: the texture function's product, and blending over it | paced to vsync |
| `pad_view.elf` | The first controller, through the ROM's driver and SIF RPC: a coloured square for each pressed button, a dot for each stick | paced to vsync |
| `card_save.elf` | Saves a file to the first memory card through the ROM's driver and reads it back, then says how it went on the debug port (`playbench --console`) and with a green or red background. With `playbench --data`, it counts its runs | stops when done |
| `multitap_view.elf` | The controllers in every slot of both ports, through the ROM's newer controller driver and its multitap driver. A line on the debug port (`playbench --console`) for each change, and a green background while a button is pressed | paced to vsync |

`gs_scenes` is not a speed test. It draws the same frame every frame, so the
GS memory it leaves can be compared between renderers: `playbench --gs vulkan
--gs-ram-hash 4` prints a hash of GS memory at frame 4, and
`tools/Benchmark/CompareVulkanPaths.py` (the `VulkanDrawPaths` test) checks that
the Vulkan renderer's two draw paths agree on it. `gs_readback` is a test as
well: the `VulkanReadback` tests run it on both draw paths and fail if it exits
early on stale data.
`pad_view` shows what a program sees of the controller, which is handy to try
one by hand. `PlayUnitTests` and the web page's test (`js/play_browser/e2e`)
read its answers. `PlayUnitTests` runs `card_save` and `multitap_view` as well.

"Flat out" programs never wait, so the EE is always busy and frames per second
measure how fast the recompiler runs EE code. "Paced" programs do a fixed amount
of work per frame and then wait for the vertical blank, as games do, so frames
per second measure how fast the emulator gets through that work.
`vu1_xform` checks the microprogram's output for its first batch, and exits
early if it is wrong, which `playbench` reports as an error.

## Running them

Build `playbench` (`tools/Benchmark`) with one of the presets:

```
cmake --preset bench   && cmake --build --preset bench     # speed only
cmake --preset profile && cmake --build --preset profile   # adds time per CProfiler zone
```

The `profile` preset defines `PROFILE`, so `playbench` also reports the time per
frame spent in each emulator zone (EE, IOP, SPU, VU, VIF0/VIF1, GIF, GS sync).
Its timers cost a few percent of speed.

Run one program:

```
build_cmake/build/profile/tools/Benchmark/playbench --warmup 120 --frames 600 tests/bench/vu1_xform.elf
```

`playbench` also boots disc images (`.iso`, `.chd`, `.cso`...; or any file with
`--disc`), so a private game image can be measured the same way. Such images
must stay out of this repository and out of public CI artifacts. Options:
`--warmup`, `--frames`, `--timeout`, `--name` and `--json <path>`.
`--audio-capture <path>` writes the sound to a WAV file.
`--press cross@300` presses a button in that frame, and `--press dpad_right@300+60`
holds it for 60 frames. With `--screenshot`, the frame of the picture is printed.

Run the whole suite, several times each, and get a Markdown summary:

```
tools/Benchmark/RunBenchmarks.py build_cmake/build/profile/tools/Benchmark/playbench \
    --runs 5 --out bench-results [--baseline old/results.json] [--extra private/game.iso]
```

Every test build also runs each program for a few frames (`Bench_*` tests in
CTest), to catch a program that no longer boots. The `Benchmarks` job of the
`Tests` workflow runs the suite on every push and pull request and compares it
with the last run on the default branch. The job never fails because of a
slowdown, but it warns when a program takes over 3% more host instructions
(`--instructions`, which needs valgrind). Runner speed varies, so its fps is
only a hint. Results are kept for each commit: see
[`docs/TESTING.md`](../../docs/TESTING.md#speed-by-commit).

Baseline numbers are in [`docs/PERFORMANCE.md`](../../docs/PERFORMANCE.md).

## Rebuilding the programs

Install a MIPS cross-compiler that supports the R5900 (Debian and Ubuntu:
`gcc-mipsel-linux-gnu`) and run `tests/bench/Build.py`. Set `CROSS_PREFIX` if
the compiler isn't `mipsel-linux-gnu-gcc`.

- `src/crt0.S` sets up the main thread with the `SetupThread` syscall, clears
  `.bss`, calls `main` and exits.
- `src/link.ld` loads the programs at 1 MB. It puts writable data 64 KB away
  from the code: the EE recompiler write-protects host pages that hold compiled
  code, and a store into such a page counts as self-modifying code, which would
  make the benchmark measure code invalidation instead.
- `MakeVu1Microcode.py` writes the VU1 microprogram as a C header. There is no
  free VU assembler, so it encodes the instructions directly. The upper
  instructions are the low 25 bits of the matching COP2 macro instructions, as
  GNU as assembles them.

Changing a program changes its numbers, so record a new baseline when you do.
