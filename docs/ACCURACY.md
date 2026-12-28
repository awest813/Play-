# Accuracy log

This file records changes that make Play behave more like real hardware,
measured with the `ps2autotests` suite (`tests/ps2autotests`). Each test's
`.expected` file was captured on a real PS2, and the AutoTest goldens
(`tests/goldens/ps2autotests`) record what Play currently does. A change in
accuracy shows up as a golden that differs, and the change's commit updates
that golden.

The bar is the number of tests whose output matches `.expected`. Run:

```
build_cmake/build/bench/tools/AutoTest/autotest --outdir OUT \
    --goldens tests/goldens/ps2autotests tests/ps2autotests/tests
```

A test can run with settings other than the defaults: a `<test>.settings`
file next to its golden record holds `key = value` lines, which AutoTest
applies to that test only (for example `cpu/ee_fpu/fcr.elf.settings` turns on
`ps2.ee.fpuaccurate`).

| Change | Tests fixed | Matching (of 78) |
|---|---|---|
| Baseline (phase 2 end) | — | 47 |
| VU `CLIP`: clamp the operands before comparing, since the PS2 has no NaN or infinity and treats exponent-255 values as large finite numbers | `vu/upper/clip` | 48 |
| EE `LWR`: on 64-bit registers, sign-extend only when the whole word is loaded (aligned address) and keep the upper 32 bits otherwise | `cpu/ee/lsu` | 49 |
| EE FPU `C.cond.S`: compare on integer keys (denormals and -0 are zero, exponent-255 values are ordinary large numbers) instead of clamped host floats, which made distinct exponent-255 values equal | `cpu/ee_fpu/compare` | 50 |
| EE FPU `CVT.W.S`: positive out-of-range values saturate to `0x7FFFFFFF`, on every host | `cpu/ee_fpu/convert` | 51 |
| VIF `STMOD` mode 3 (undocumented): writes the data unchanged and copies it into the row registers | `dma/vif/stmod` | 52 |
| VIF V2 unpacks fill z/w with copies of x/y; VIF1 `NUM` reads 256 for a pending 256-item unpack | `dma/vif/unpack` | 53 |
| VU EFU: add the missing `EATAN` (it was decoded as illegal), clamp EFU operands, take `ESQRT`/`ERSQRT` of the absolute value, saturate exponent-255 results to ±`0x7FFFFFFF`. VuTest `EfuTest` covers it | `vu/lower/efu` improves from 123 to 88 differing lines; still fails on last-bit precision of the series and on exponent-255 inputs, which need a soft-float path (3.4) | 53 |
| VU status: `DIV`/`SQRT`/`RSQRT` set I (0/0, root of a negative) or D (x/0) and the IS/DS sticky bits; `CTC2` to the status register keeps US/OS/IS/DS; `CFC2` reads CMSAR0, CMSAR1 and the reserved registers 19 and 24 as on hardware. VuTest `DivFlagsTest` covers the flags | `cpu/vu0_macro/transfer` | 54 |
| EE FPU: `DIV.S`, `SQRT.S` and `RSQRT.S` set the I/D cause bits and SI/SD sticky bits, and x/0 gives ±`0x7FFFFFFF`. New per-game setting `ps2.ee.fpuoverflow` (off: it costs about 20% on FPU-heavy code) makes `ADD.S`/`SUB.S`/`MUL.S` saturate overflowing results to ±`0x7FFFFFFF` and set O/SO | `cpu/ee_fpu/fcr` (with the setting); `muldiv` 155 to 146 and `sqrt` 37 to 31 differing lines; `arithmetic` 83 to 67 with the setting | 55 |
| EE: a branch in another branch's delay slot. When both are taken, one instruction runs at the first target, then the second branch is taken; when the first isn't taken, the second runs as an ordinary branch | `cpu/ee/branchdelay`; `bc1tl` in `cpu/ee_fpu/branchdelay` | 56 |
| EE MMI: add the missing `PADSBH` (it was decoded as illegal) | `cpu/ee_simd/arithmetic` | 57 |
| EE MMI: add the missing `PMADDW`, `PMSUBW`, `PMADDUW`, `PMSUBH`, `PDIVUW`, `PMTHL.LW` and `PMFHL.SLW` (saturates HI:LO to a signed 32-bit value); `PHMADH`/`PHMSBH` leave the upper product (inverted for `PHMSBH`) in the second word of LO/HI, as on hardware | `cpu/ee_simd/muldiv` | 58 |
| VIF FIFO: when the VIF stalls on an `i` bit, the DMA keeps filling the FIFO (8 qwords on VIF0, 16 on VIF1) and can finish; the FIFO is drained when `FBRST.STC` clears the stall or the next transfer arrives. `FBRST.RST` empties the FIFO | `dma/vif/intstall` | 59 |
| EE FPU: `DIV.S` and `SQRT.S` are correctly rounded (to nearest, as on hardware, though the EE runs the host FPU in round-toward-zero) and treat exponent-255 operands as numbers; `RSQRT.S` takes the root of the absolute value, truncates the quotient, and on x/0 takes the sign from fs only. New `Ps2Float` module, bit-exact on every host, with unit tests | `sqrt` 88 to 4 differing lines (one known last-bit case, `1 / RSQRT(25)`); all `div` lines in `muldiv` match | 59 |
| EE FPU: `MAX.S`/`MIN.S` compare the raw bits in sign-magnitude order (-0 below +0, denormals kept, exponent 255 a number). The setting `ps2.ee.fpuoverflow` becomes `ps2.ee.fpuaccurate`: all `ADD`/`SUB`/`MUL`/`MADD`/`MSUB` forms use exact `Ps2Float` models fitted to the 452 hardware results in the tests (truncating adder with one guard bit; Booth multiplier missing its lowest column, which makes 1.0 × x one unit low for some x; an overflowing product wins in `MADD`), and set O/U with their sticky bits. The per-game accurate add/sub hint and the Tri-Ace VU `ADDi` hint use the same adder (now also on WebAssembly), replacing `FpAddTruncate` | `cpu/ee_fpu/arithmetic`, `cpu/ee_fpu/muldiv` (with the setting) | 61 |
| VU: new per-game setting `ps2.vu.accurateadd` (off: about +23% on `vu1_xform`) makes every VU0/VU1 micro-mode `ADD`/`SUB`/`MADD`/`MSUB` form (and the ACC variants) use the truncating adder, in SIMD: the smaller operand's bits below the guard bit are masked off before the host's round-toward-zero add. VuTest `AccurateAddTest` checks it against `Ps2Float::Add`. VuTest, SpuTest and GsAreaTest assertions now abort in optimized builds too (a null-pointer write was used, which the compiler could drop) | `vu/games/triace` (with the setting) | 62 |
| EE performance counters: `MTPS`, `MTPC` and `MFPC` bring `PCR0`/`PCR1` up to date with the cycles run so far in the current slice (from the JIT's cycle quota), instead of only at the end of each slice, so a counter enabled for a short loop counts it | `cpu/ee_cop0/performance` | 63 |
| VU EFU: `ESQRT`, `ERSQRT`, `ERCPR`, `ESADD`, `ERSADD`, `ELENG`, `ERLENG`, `ESUM` and `ESIN` compute with PS2 float arithmetic (`Source/ee/VuEfu.cpp`, on `Ps2Float`): exponent-255 operands are numbers, squares saturate, `ESUM` adds left to right, `ESIN` builds each power from the previous one. VuTest `EfuTest` covers exponent-255 cases | `vu/lower/efu` improves from 88 to 55 differing lines: `ESADD`, `ERSADD` and `ESUM` match; 1-2 lines each of the others still differ in the last bit (the hardware's approximations aren't a fixed rounding mode); `EATAN`/`EEXP` keep the host series, which matches more often than PS2 arithmetic did | 64 |
| VU: `ps2.vu.accurateadd` also covers COP2 macro mode (`VADD`, `VSUB`, `VMADD`, `VMSUB` and their forms run from EE code). The EE now passes its compile hints to COP2 as it did to COP1. `PlayUnitTests` checks macro `VADD` against `Ps2Float::Add`. On 32-bit ARM the last bit can still be off (16% of random additions): that CPU's vector unit always rounds to nearest, so the option gains little there. | — (unit test) | 65 |
| EE FPU: new per-game setting `ps2.ee.fpuexactcompares` (off: +18% on `ee_fpu`). Each block finds the add/subtract/multiply instructions (including ACC forms) whose results reach a `C.cond.S`, `CVT.W.S` or `TRUNC.W.S` later in the block, and compiles only those with the exact `Ps2Float` models. Blocks with a GameConfig FPU patch keep the patch. Meant to replace the `BlockFpRoundingMode`/`BlockFpUseAccurateAddSub` patches once the game corpus confirms it fixes those games. `PlayUnitTests` covers which instructions are chosen and checks the results | — (unit test) | 66 |
| EE self-modifying code on hosts without memory protection (WebAssembly, 32-bit ARM Apple, tvOS): EE RAM pages with compiled code are left out of the EE's store page table, so stores there go through the memory proxies, which drop the page's blocks; DMA (IPU to RAM, scratchpad to RAM, SIF), the HLE IOP modules (CDVD reads, file I/O, memory card fast reads) and the HLE kernel's program loads report their writes the same way. Before this, those hosts ran stale code after a game rewrote it. Native builds still use page protection. `PlayUnitTests` (`SmcTests.cpp`) forces the scheme on | no test in the suite rewrites code | 67 |
| IOP kernel event flags: `DeleteEventFlag` wakes the waiting threads with `KE_WAIT_DELETE`; `WaitEventFlag`/`PollEventFlag` return `KE_EVF_MULTI` when a flag without the multi attribute already has a waiting thread, and `WaitEventFlag` returns the proper errors for a bad id or an empty pattern; `ReferEventFlagStatus` counts waiting threads | `kernel/iop/eventflag/delete`, `kernel/iop/eventflag/poll` | 65 |
| IOP kernel message boxes: the `THPRI` and `MSPRI` attributes (highest-priority waiting thread first; messages in priority order); queued messages form a ring, as on the kernel; `ReferMbxStatus` reports the attributes and the number of waiting threads; `DeleteMbx` wakes waiting threads with `KE_WAIT_DELETE` | `kernel/iop/messagebox/receive`, `kernel/iop/messagebox/send` | 67 |
| IOP kernel threads: `CreateThread` rejects unsupported attributes (`KE_ILLEGAL_ATTR`), stacks under 0x130 bytes (`KE_ILLEGAL_STACK_SIZE`) and stacks too large to allocate; `DelayThread` is a wait state (`ReferThreadStatus` reports it, `ReleaseWaitThread` ends it with `KE_RELEASE_WAIT`), and the thread goes to the end of its priority's queue when it wakes rather than when it starts waiting; modules start in a thread whose initial priority is 8 | `kernel/iop/thread/create`, `kernel/iop/thread/stat`, `kernel/iop/thread/releasewait` | 70 |
| IOP kernel: `pAllocateVpl` returns `KE_ILLEGAL_MEMSIZE` for more than the pool can hold; IOP `printf`/`sprintf` honour widths, flags and precisions (and print `%p` without `0x`) | `kernel/iop/vpool/pallocate`, `kernel/iop/libc/sprintf` | 72 |
| IOP `printf` returns the number of characters printed; it returned whatever was left in V0. Found with the syscall trace tool (`tools/SyscallTrace`) | no test checks the result | 72 |
| WebAssembly floating point: results that are denormals become zeros, and scalar operations round towards zero, as on the other hosts. Vector operations do too in blocks that use exact additions (`ps2.vu.accurateadd` and the Tri-Ace `ADDi` hint); the others still round to nearest. `CodeGenTestSuite` (`FpDenormalTest`, `FpTruncateTest`) and `VuTest` now check this on WebAssembly | — (unit test) | 72 |
| WebAssembly runs the whole suite in CI and matches every golden. That took: overflow gives the largest number instead of infinity, also in vectors; TLB, trap and address translation helpers can be called; a call whose result is unused compiles; `LQC2`/`SQC2` work outside directly accessible memory (registers, and pages that also hold code) | all 78 give the same result as x86-64 | 72 |
| VU EFU: `EATAN`, `EATANxy` and `EATANxz` use PS2 float arithmetic too, so that every host gives the same result | `vu/lower/efu` | 72 |
| GIF: DMA transfers that go past the end of the RAM continue at its start; word writes to a FIFO that can't drain no longer go past its end. IPU: commands that don't exist are ignored instead of crashing | — (unit test) | 72 |

## Two PS2 ports (2026-12)

[quake2-ps2](https://github.com/glampert/quake2-ps2) and
[doom3-bfg-ps2](https://github.com/glampert/doom3-bfg-ps2) are recent homebrew
ports of Quake II and Doom 3 BFG. They were built with today's ps2sdk and run
without the games' data, which isn't free: Quake II up to its console and its
VU1 test scenes, Doom 3 BFG up to its headless main loop, and through its own
test script with playbench in place of PCSX2. That script checks the
pictures pixel by pixel.

Fixed:

- **IOP module and library lists.** Programs read them at `0x800` to find what
  to patch (ps2sdk's `sbv` library). They're made when a program looks, so
  others keep the memory (`IopBios_ModuleList.cpp`).
- **IOP modules:** the result of a module's start function reaches the program
  that loaded it, and a module's name is found when its `.iopmod` section
  has none, as with today's tools.
- **IOP devices added by modules** are found with a unit number (`mass0:`), and
  can be removed.
- **Files on `host:` and other folders:** opening one for writing no longer
  empties it, unless the program asks for that. Appending, removing files and
  removing folders work, making a folder that exists says so, and renaming
  reports success. Paths can't leave the folder.
- **`GIF_CTRL.RST`** resets the GIF.
- **GS, both renderers:** bilinear filtering is right at the left and top
  edges of a clamped texture. It mixed in the next texel there. OpenGL
  was also half a texel off with CLUT textures.
- **GS, both renderers:** mipmaps. OpenGL had none; Vulkan filtered smaller
  levels wrongly. The addresses `MTBA` gives are right for textures whose
  width and height differ.
- **GS, OpenGL:** dithering of draws without blending, bilinear filtering of
  textures that repeat a region, and readback of a frame buffer that has
  another right after it in memory (its first lines could be black).
- **GS, Vulkan:** dithering, and texture colours multiplied as whole numbers.
  Blending over them gave one step too much in 16 bit frame buffers.
- **GS readback:** `PSMCT16S` and `PSMZ16` are read back. OpenGL reads back
  any part of a frame buffer, in any format.

Doom 3 BFG's picture tests (NTSC and PAL) now pass on both renderers. On OpenGL
that takes a device that lets shaders read the frame buffer: others don't dither
blended draws (`docs/RENDERERS.md`). One pixel of the PAL text scene, with a
texture coordinate of 0.996 texels, is drawn as PCSX2 does since the change to
point sampling below. What a console draws there isn't known.

## PGEN (2026-12)

[PGEN](https://github.com/ps2homebrew/pgen) is a Mega Drive emulator for the PS2
from 2003, built here with the ps2sdk of its time. A game was played through its
menus and into the first fights with each renderer and on the web: the pictures
of both renderers are the same, pixel by pixel.

Fixed:

- **GS, both renderers:** a texture drawn at its own size comes out unchanged.
  With point sampling, coordinates that fall right between two texels could go
  to the wrong one, which shifted parts of the picture by a pixel.
- **GS, OpenGL:** texture colours are multiplied as whole numbers, as on Vulkan.
  Where shaders can read the frame buffer, blending is exact too: it wraps with
  `COLCLAMP` off, and sees 16 and 24 bit frame buffers' real precision.
- **Host rounding:** the renderer's threads, and those its driver starts, took
  over the EE's rounding towards zero. Colours could come out a step too dark.
  The same went for controllers and sound (`FpUtils::CDefaultEnvironment`).
- **IOP, `iomanX`:** programs can format, mount and unmount hard disk partitions,
  so PGEN's saves on the hard disk work. These calls, 64 bit seeks and syncs
  returned garbage before. File details and folder entries have `iomanX`'s own
  layout. Partition names can't lead out of the hard disk's folder.

## SuperTux-PS2 (2026-12)

[SuperTux-PS2](https://github.com/headshot2017/supertux-ps2) is a port of a
platform game with the older ps2sdk and SDL. It brings its own drivers for the
disc, the controllers and the sound, and loads them on the IOP. It was played
with each renderer and on the web: menus, map, levels, and a finished level's
save on the memory card, loaded again after a restart.

Fixed:

- **IOP, devices added by modules:** only opening, closing, reading and seeking
  files reached a module's device. Listing directories, file details, writing,
  making, removing and renaming do now too, from programs on the IOP and through
  `FILEIO`. Results are converted between `ioman`'s and `iomanX`'s structures.
  SuperTux couldn't find its data on the disc before.
- **IOP, `AddDrv`:** gives 0 when a device was added, whatever its
  initialization returned, and doesn't add it if that failed. The USB storage
  driver took its own success for an error.
- **IOP, functions a device doesn't have** give an error. Reading from such a
  device jumped to address 0.
- **IOP, stack:** the code that calls a module's function leaves it the 16 bytes
  it can use on its caller's stack. Some overwrote the return address.

Not Play's: "Quit" in its menu is selected at the start, because its SDL takes a
controller without sticks for one that points up, and choosing it can freeze the
picture, because its SDL doesn't wait for its sound thread.

Known gaps: `devctl`, `chdir`, `mount`, `umount` and symbolic links don't reach
modules' devices, nor does anything through the newer `FILEIO` versions
(2100 and later). Removing a device doesn't call its `deinit`.

## SPU2 audit (phase 6.4)

No hardware trace covers the SPU2, so these come from public documentation (PCSX2's [write-back areas](https://pcsx2.net/blog/2010/spu2-is-more-than-just-sound/), [ps2tek](https://psi-rockin.github.io/ps2tek/)) and from reading the code. `SpuTest` covers the fixes.

Fixed:

- **Output area IRQs.** The SPU2 keeps writing its outputs and mixes at the start of its RAM, and games set an IRQ address there as a timer. The documented addresses are in 16-bit units but were used as bytes, so the IRQ came every 256 samples instead of 512, most areas never gave one, and core 1's IRQ address was ignored. All areas up to `0x1FFF` now work for both cores. PS1 programs (PsfPlayer) keep the PS1's smaller range.
- Linear rising volume sweeps wrapped to silence when they went past the maximum.
- Exponential rising volume sweeps were silent.
- Writes to `ENVX` lost their scale.
- Changing the middle of a sample block left the old one in the sample cache.
- DMA across the end of SPU RAM dropped the data, or read past the end.
- `IRQA`, `VMIXE`, and the low halves of `TSA` and `EEA` read as 0.

Known gaps, left because they change what games sound like or when they get IRQs, and need the game corpus or hardware to check:

- Master volume (`MVOL`), effect volume (`EVOL`), the dry mix switches (`VMIXL`/`VMIXR`), noise and pitch modulation are ignored.
- DMA, and reads of the input buffers and of the reverb area, don't check the IRQ address.
- The output areas advance at the host's 44.1 kHz instead of 48 kHz, so their IRQs come 9% late.
- Samples are decoded a block ahead, so a sample that ends without looping stops up to a block early.
- Negative-phase volume sweeps play in positive phase.

## Known failures

| Test | Cause | Plan |
|---|---|---|
| `cpu/ee_fpu/branchdelay` (`bc1t` only) | A chain of `BC1T`s in each other's delay slots ends at the last target on hardware, unlike other branches | Not planned |
| `cpu/ee_fpu/sqrt` (one line) | `1 / RSQRT(25)` is one unit low; the RSQRT model fits the other cases | 3.4 |
| `vu/lower/efu` | Last-bit precision: the EFU's internal algorithms aren't known (`EATAN`, `EEXP` and a few results of the others) | Not planned without a hardware trace |
| `cpu/iop/lsudelay` | IOP load delay slot | Later (IOP CPU, not the HLE kernel) |
| `kernel/iop/vpool/create` | Hardware accepts a huge or negative pool size and reports its size as -4; the kernel's arithmetic behind that isn't known | Not planned without the kernel code |
