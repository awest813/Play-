# Fuzzing corpora

Play reads disc images and executables that come from users, so their parsers have to survive malformed input. `tools/Fuzz` has one libFuzzer target for each parser:

| Target | Parser | Corpus |
|---|---|---|
| `fuzz_opticalmedia` | `COpticalMedia::CreateAuto`, ISO9660 (volume descriptor, path table, directories, files), `SYSTEM.CNF` parsing | `opticalmedia/` |
| `fuzz_chd` | `CChdCdImageStream`, `CChdImageStream` and libchdr | `chd/` |
| `fuzz_cso` | `CCsoImageStream` | `cso/` |
| `fuzz_isz` | `CIszImageStream` | `isz/` |
| `fuzz_cuesheet` | `CCueSheet` | `cuesheet/` |
| `fuzz_mds` | `CMdsDiscImage` | `mds/` |
| `fuzz_save` | `CSaveImporter`: saves (`.psu`, `.max`, `.sps`) and whole memory cards (`.ps2`). It also fails if one writes outside the memory card's directory | `save/` |
| `fuzz_elf` | `CELF` (sections, programs, string tables, symbols) | `elf/` |

Each directory here is that target's corpus:

- `seed*` files are small, valid inputs made by `tools/Fuzz/MakeSeeds.py`. They give the fuzzer a valid starting point.
- `repro-*` files are inputs that once crashed, hung or ran out of memory. They are kept so the bugs stay fixed.

## Replaying in normal builds

Every build with `BUILD_TESTS` (the default) builds the targets with a small standalone driver and adds a `Fuzz<Target>Corpus` test that runs each file in the corpus once. The test fails if any input crashes. Under a sanitizer preset it also fails on memory errors:

```
cmake --preset asan
cmake --build --preset asan
ctest --preset asan -R Fuzz
```

`FuzzSeedImagesDecode` checks the other direction: the valid seed images must still decode to the expected contents, so a parser fix can't break good images unnoticed.

## Fuzzing

Fuzzing needs Clang. The `fuzz` preset builds the targets with libFuzzer, AddressSanitizer and UndefinedBehaviorSanitizer. It only builds the headless parts of Play:

```
cmake --preset fuzz
cmake --build --preset fuzz
ctest --preset fuzz          # replay the corpora once, with libFuzzer's limits
```

Run a target with a scratch corpus directory first, so new inputs don't land in the repository. It also reads the committed corpus:

```
cd build_cmake/build/fuzz/tools/Fuzz
mkdir -p /tmp/corpus-chd
./fuzz_chd -max_total_time=600 -timeout=10 -malloc_limit_mb=512 /tmp/corpus-chd ../../../../../tests/fuzz/chd
```

To run every target for a fixed time, several at once, the way CI does:

```
tools/Fuzz/RunFuzzers.sh build_cmake/build/fuzz 300 /tmp/fuzz-work
```

It keeps each target's growing corpus in the work directory, which you can reuse between runs. It also prints any findings and exits with 1 if there are some.

## In CI

The `fuzz` job in `.github/workflows/tests.yaml` replays this directory, then runs `RunFuzzers.sh`: 60 seconds per target on every push and pull request, and 20 minutes nightly. The corpus it grows is cached between runs. When the job fails, download its `fuzz-findings` artifact, then follow the steps below.

When running a target by hand, use `-jobs=N -workers=N` to fuzz on several cores. `-malloc_limit_mb` turns a huge allocation caused by a corrupt header into a reported failure. Without it, such an allocation would just slow everything down.

## When a fuzzer finds something

1. Reproduce it: `./fuzz_chd crash-<hash>`.
2. Fix the parser. Reject or clamp the bad field where it's read, rather than in the fuzz target.
3. Shrink the input if it is large: `./fuzz_chd -minimize_crash=1 -runs=100000 crash-<hash>`.
4. Copy it into the target's directory with a name that describes the bug, for example `chd/repro-missing-parent.chd`. CTest will replay it from then on.

If the bug is in a vendored library (`deps/`), record the change in `deps/VENDORED.md`.

## Regenerating the seeds

```
python3 tools/Fuzz/MakeSeeds.py
```

The script needs `genisoimage` and `chdman` (from `mame-tools`). Its output is reproducible: file times and volume dates are fixed. If you change the ISO's contents, update `ExpectedFileBin` in `tools/Fuzz/SeedCheck.cpp` to match.

Don't add commercial disc images or BIOS files here. Everything in this directory is public.
