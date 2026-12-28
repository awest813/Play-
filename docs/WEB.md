# The web version

`js/play_browser` is the page, and `Source/ui_js` is the emulator's side of it.

## Getting it

The *Build JavaScript* workflow makes `Play_Web`, the page with everything it
needs. Unpack it, then with Python 3:

```
python3 serve.py
```

On Windows, that's `py serve.py`. The page opens at `http://localhost:8000`, for
this computer only. Another port can be given (`python3 serve.py 8001`), but saves
and settings belong to the address, port included. After the first visit, the
page also opens when `serve.py` isn't running.

To put it on a site of your own, copy all of its files there, in any folder. The
site has to use HTTPS. It's best if it sends these with every file, because
browsers don't let the page start threads otherwise:

```
Cross-Origin-Opener-Policy: same-origin
Cross-Origin-Embedder-Policy: require-corp
```

Where they can't be set, as on GitHub Pages, the page adds them itself, and
loads twice on the first visit. It can't in browsers
or private windows that don't have service workers.
The files have to arrive as they are: a service that changes them on the way
(to make them smaller, or to add a script) breaks this and working offline.

## Using it

- **Open a game** from the start page, or drop it anywhere on the page. Files
  stay on the device. *Recent games* opens one again with a click: Chrome and
  Edge only, since the others don't let a page keep a file.
- **Saves:** ten slots for each game, with pictures. They're kept in the
  browser's own storage, so clearing the browser's data removes them: download
  the ones that matter. A downloaded save can be opened in any slot, or dropped
  on the running game, and is the same file as in the other versions.
- **Memory cards:** what games save themselves is on the start page, and in the
  *Memory cards* tab of *Saves* during a game. It's in the browser's storage too,
  so download what matters. A downloaded save is a `.psu` file, which the other
  versions, other emulators and memory card tools read. *Add a save*, or dropping
  a file on the page, takes `.psu`, `.max`, `.sps` and `.xps` saves, and all of
  them from a whole memory card (`.ps2`). Nothing on the card is replaced without
  asking. A running game may only notice a save after it starts over.
- **As an app:** *Install* on the start page (Chrome and Edge), or the browser's
  own menu, gives Play its own window and icon. The saves are the same ones.
- **Without a connection:** the page is kept on the device after the first visit,
  installed or not. When a newer version has been downloaded, the start page
  says so. It's used after a click, or once all of the page's tabs were closed.
- **Start page** (the house in the toolbar) leaves the game waiting, paused.
  *Continue* goes back to it. Opening another game, or starting over, asks
  first.
- **Settings** apply at once, and are kept for all games.
- **Controls:** every key can be changed (the defaults are in
  [CHROMEBOOK.md](CHROMEBOOK.md)). Controllers that the browser knows (its
  "standard" layout) work when one of their buttons is pressed. Touch screens
  get on-screen buttons until a controller is connected.

| Key | |
|---|---|
| F2, F4 | Save and load in the current slot |
| P | Pause and resume |
| M | Sound on and off |
| Escape | Close the side panel |

A key that's given to the pad stops being a shortcut. After a click on one of the
page's buttons, only Enter and Space are for that button: the game gets the
other keys.

## How the page and the emulator talk

`Main.cpp` exports what the page calls (`EMSCRIPTEN_BINDINGS`). Nothing in it
waits: calls are queued for the emulation thread, and answers come through
functions that the page puts on the module.

| Callback | When |
|---|---|
| `onVmReady(persistent, oldFilesStored)` | The machine is ready to boot something |
| `onBootResult(ok, message)` | After `bootElf` or `bootDiscImage` |
| `onRunningStateChange(running)` | It paused or resumed, for any reason |
| `onStateResult(action, ok, message)` | After anything about save states or the memory cards |

- **Input:** the page decides what presses a button. The emulator only gets
  `setPadInput(button, value)`, with the first pad's buttons in the order of
  `PS2::CControllerInfo::BUTTON`. `src/input` puts the keyboard, controllers
  and on-screen buttons together, and releases everything when the page is left.
- **Picture:** the canvas goes to the GS thread when the emulator starts, and
  can't come back. It has to stay in the page, and only `setPictureSize` may
  change its size.
- **Settings:** `getSettings` returns the same pages as the mobile apps', from
  the registry ([SETTINGS.md](SETTINGS.md)). `SettingsPanel.tsx` lists the ones
  that make no sense here.
- **Discs** aren't copied: the emulator asks the page's thread for each part of
  the file. That thread must never wait for the emulator, or both stop. Anything
  that reads a disc belongs on the emulation thread.
- **Files** are in the origin private file system. `OpfsBackend.cpp` builds
  Emscripten's code for it with a fix: without that, about one page in twenty
  never got ready.
- **Memory cards** are directories, and the page can't see them. `CardSaves`
  (`Source/saves`) does what the page asks, between two instructions of the game
  (`CCore::RunOnEmulationThread`). An added file is unpacked in memory first, so a
  damaged one changes nothing.
- **Crashes:** a thread that dies takes the emulator with it, and nothing can
  start it again in the same page. `watchForCrashes` notices, and the page offers
  to reload. Nothing in the page may wait for an answer that would then never
  come.
- **Sound:** the emulator's sound goes through the same queue as on a computer
  (`CAudioQueue`: latency and time-stretching settings). A thread
  (`SH_WebAudio.cpp`) moves it to a ring buffer in shared memory, and an
  AudioWorklet (`public/SoundOutput.worklet.js`) plays that on the browser's own
  sound thread. So the page's thread has no part in it, and can be busy without
  being heard. The ring holds 17 ms, and more after a gap.
- **Offline:** `public/service-worker.js` keeps the files of one build, and never
  mixes two: threads load `Play.js` again while the emulator runs, so a newer
  build waits until no page uses the older one. `npm run build` gives it the list
  of files with their hashes (`ListFiles.js`). It also adds the headers that
  threads need. On `localhost`, it asks the server first, and removes itself if
  another program answers there. `src/Offline.ts` is the page's side. None of it
  is in `npm start`.
- Browsers keep a page silent until it's clicked, and phones stop its sound for
  a call. `resumeSound` turns it on again at each click and key. Meanwhile, what
  the game plays is dropped.

## How the recompiler works here

Every block of PS2 code becomes a small WebAssembly module
(`deps/CodeGen/src/Jitter_CodeGen_Wasm*.cpp`).

- **Registers** are WebAssembly locals, which the browser puts in real
  registers.
- **Helper functions** are called through the emulator's own function table.
  Blocks can only call what `WasmFunctions::Register` lists: a helper that's
  missing from it fails when the first block that needs it is compiled.
- **Threads** each have their own copy of the function table, so a block only
  exists on the thread that compiled it, which is also the only one that can
  free it. Every thread has a stack of 1 MB (`Header.cmake`): Emscripten's
  default is 64 KB, and nothing notices when that is too small.
- **128-bit values** can't be given to helper functions here. Loads and stores of
  quadwords that need one go through four words instead.
- **Block linking:** a block jumps straight to the next one with a tail call.
  The destination is in a small array that each block has (its link slots).
  Browsers without tail calls go back to the dispatcher after each block.
- **Floating point:** WebAssembly rounds to nearest and keeps denormals. The
  generated code turns denormals into zeros, as the PS2 does, and scalar
  operations truncate, with the largest number for what is too big. Vector
  operations only truncate in blocks that ask for exact additions, because it
  made VU code twice as slow.

## Building and testing

[BUILDING.md](BUILDING.md) says how to build. In `js/play_browser`:

```
npm test                      # the page alone, with a stand-in for the emulator
npm run build
node e2e/run.js shot.png 3    # the built page in Chrome, with tests/bench's programs
node e2e/run.js shot.png 2 firefox    # opens a window
```

The browser test plays the programs and discs made from them, and also opens
damaged files. It then stops the server, changes the version, and serves the page
from a folder without the headers. `js/psfplayer_browser` has one too, which listens to a tone.

These are built with the emulator and run in Node.js, 24 or later (before that,
Node.js needs about 480 KB of memory for each block of generated code). CI runs
them all:

- `CodeGenTestSuite`, the recompiler's own tests
- `VuTest`, `SpuTest`, `GsAreaTest` and `PlayUnitTests`, as on the other systems
- `autotest`, with programs whose results on a real PS2 are known. It gives
  exactly the same results as on a computer:
  `node autotest.js --goldens tests/goldens/ps2autotests tests/ps2autotests/tests`
