# Testing

What checks Play, when each check runs, and how to run it yourself. All of it
is in the `Tests` workflow (`.github/workflows/tests.yaml`) except the builds
for each platform, which have their own workflows and test the packaged apps.

| Check | When | What it's for |
|---|---|---|
| Regression suite | Every push | Unit tests, and what PS2 test programs do compared with a console or an earlier version |
| AddressSanitizer + UBSan | Every push | Memory errors and undefined behaviour in the same tests |
| Fuzzing | Every push (1 minute a target), nightly (20 minutes) | Damaged disc images and program files. See `tests/fuzz/README.md` |
| Benchmarks | Every push | Speed. See `tests/bench/README.md` |
| ThreadSanitizer | Nightly | Threads using the same data without coordinating |
| clang-tidy | Nightly | Likely mistakes, found by reading the code |
| Test coverage | Nightly | Which code the tests never run |

To run the nightly checks at any time, use *Run workflow* on the `Tests`
workflow in GitHub's *Actions* tab.

## Adding a test with a fix

Each compatibility fix should come with a test that fails without it. Use the
first of these that can show the problem:

1. A unit test in `tools/UnitTests`, or a case in `tools/VuTest`,
   `tools/SpuTest`, `tools/GsAreaTest` or `tools/McServTest`.
2. A small PS2 program in `tests/ps2autotests`, with its golden record.
3. For drawing, a scene in `tests/bench/gs_scenes`, which both renderers must
   draw the same.
4. For a file that made the emulator crash, that file, or the smallest one that
   still does it, in `tests/fuzz`.

Nothing from a commercial game or a BIOS may go into the repository.

## Static analysis

```
cmake --preset tidy
tools/RunClangTidy.py build_cmake/build/tidy
```

`.clang-tidy` lists the checks and why some are off. The code has no findings,
so any finding fails the run. To check only what you're working on, add files
or folders to the command. It covers the code in `Source` and `tools` that the
headless Linux build has, so not the Qt, Android, iOS or web frontends.

If a finding is wrong, make the code clearer if that's possible. Otherwise put
`// NOLINTNEXTLINE(name-of-the-check)` before the line, with the reason.

## ThreadSanitizer

```
cmake --preset tsan
cmake --build --preset tsan
ctest --preset tsan
```

The renderer tests are skipped in the nightly run, which has no graphics
driver. With Mesa's software drivers installed they run and fail, on races
inside Mesa: the report's own frames are in `libvulkan_lvp.so` or
`libgallium`. See `docs/BUILDING.md` if it won't start.

## Coverage

```
cmake --preset coverage
cmake --build --preset coverage
tools/RunCoverage.py build_cmake/build/coverage
```

This prints a table by folder and writes `coverage/html/index.html`, which shows
each line. The nightly run has the same report as its `coverage` artifact.
Code that the recompilers generate isn't measured, only the code that generates
it. There's no minimum: the report shows where a test is missing.

## Speed by commit

Each push to `master` adds its benchmark results to a history, kept as the
`bench-history` artifact of the `Benchmarks` job. Its `index.html` is a page
that charts them. An artifact lasts 90 days, and each push makes a new one with
the whole history, so the history is only lost if nothing is pushed for that
long.

- **Host instructions** repeat within 1 or 2% on any machine, so they show what
  a commit did. A rise of over 3% is a warning on the run.
- **Frames per second** depend on which machine GitHub happens to use, and
  differ by 30% without any change to the code.

To have GitHub publish the page, turn on Pages in the repository's settings,
with *GitHub Actions* as the source. The next push to `master` publishes it.
Pages are public, even for some private repositories.
