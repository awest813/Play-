# Tests

## ps2autotests corpus

`ps2autotests/` is a copy of [ps2autotests](https://github.com/jpd002/ps2autotests) at commit `97469ffbed8631277b94e28d01dabd702aa97ef3`, unchanged. It is ISC-licensed (see `ps2autotests/LICENSE.md`). It contains 78 prebuilt PS2 test programs (`.elf` for the EE, `.irx` for the IOP), each with the output it prints on real hardware (`.expected`).

## IPU streams

`ipu/` holds a small MPEG-1 stream of intra pictures made from ffmpeg's synthetic `testsrc2` pattern, and ffmpeg's decode of it, for the IPU reference test in `tools/UnitTests/IpuTests.cpp`. `ipu/Make.py` regenerates both.

## Golden records

`goldens/ps2autotests/` holds one golden record per test. A record stores everything AutoTest observed the last time the records were accepted:

- whether the test finished or timed out
- whether its printed output matched `.expected`, and a hash of that output
- per frame: a hash of everything the EE sent to the GS (register writes, image transfers, privileged register writes), and a hash of the audio produced
- hashes of EE RAM, IOP RAM and SPU RAM at the moment the test stopped

The `AutoTestGoldens` CTest test runs the corpus and fails if any test differs from its record. That catches changes in behaviour even in tests whose output already mismatches `.expected` (31 of the 78 at the time the records were created).

The records were made on x86-64 Linux, so `AutoTestGoldens` only exists there by default. WebAssembly gives the same results, and the web workflow checks them. Other platforms may differ, for example in floating-point results, and haven't been checked yet. To check one, configure with `-DPLAY_TEST_GOLDENS=ON` and run the test. If it matches, add the platform to the default in `tools/AutoTest/CMakeLists.txt`.

### When a golden test fails

AutoTest lists what changed for each test, for example:

```
Testing '.../cpu/ee/alu.elf': SUCCEEDED, golden DIFFERS.
    frame 0: GS differs
    final EE RAM differs
```

A line starting with `REGRESSION` means a test that used to match `.expected` no longer does. `IMPROVEMENT` means the reverse.

If the change is intended (an accuracy fix, for example), regenerate the records and commit them with the change:

```
autotest --goldens tests/goldens/ps2autotests --update-goldens tests/ps2autotests/tests
```

Only records that changed are rewritten. Say in the commit message which tests changed and why.

### Other options

- `--check-determinism` runs each test twice and fails if the runs differ.
- `--max-frames <n>` stops a test that hasn't finished after `<n>` frames (default 3600).
- `--outdir <dir>` writes `.result` files under `<dir>` instead of next to each test.

AutoTest uses a fresh settings directory for every run, so your own Play! settings never affect the results, and AutoTest never changes them.

## Private game corpus

The same `--goldens` mechanism works for commercial games (overhaul plan step 0.3b). Their disc images and golden records must stay in private storage, never in this repository.

## Fuzzing corpora

`tests/fuzz` holds the seed inputs and crash repros for the disc-image and ELF parser fuzzers. Every test build replays them through the `Fuzz*Corpus` tests. See [`fuzz/README.md`](fuzz/README.md).

## Benchmarks

`tests/bench` holds the benchmark programs for `playbench`, the performance
baseline tool. See [`bench/README.md`](bench/README.md).
