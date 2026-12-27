# Settings

Overhaul plan step 1.5. The registry is in `Source/core/Settings.h`.

## Typed settings

Each core setting is a typed handle with a key, a default and a scope:

```cpp
bool limit = Play::Settings::Get(Play::Settings::LIMIT_FRAMERATE);
Play::Settings::Set(Play::Settings::SPU_BLOCK_COUNT, 44); // global value
```

The keys are those of the old `PREF_*` defines, so existing `config.xml`
files keep working, and settings screens that still use `CAppConfig` with
those keys edit the same global values.

| Setting | Key | Default | Scope |
|---|---|---|---|
| `LIMIT_FRAMERATE` | `ps2.limitframerate` | true | game |
| `SPU_BLOCK_COUNT` | `audio.spublockcount` | 100: audio updates handed over at once, about 1 ms each (iOS and libretro) | game |
| `AUDIO_LATENCY` | `audio.latency` | 80: milliseconds of audio kept queued, from 40 to 500 (desktop, Android and the web). Lower reacts faster, higher avoids gaps on slow machines | game |
| `AUDIO_TIME_STRETCH` | `audio.timestretch` | true: below or above full speed, play audio slower or faster at the same pitch; false: leave gaps or skip audio (desktop, Android and the web) | game |
| `SYSTEM_LANGUAGE` | `system.language` | 0 (Japanese) | game |
| `EXACT_EVENT_TIMING` | `ps2.timing.exactevents` | true | game |
| `REALISTIC_DISC_TIMING` | `ps2.cdvd.realistictiming` | false | game |
| `FPU_ACCURATE` | `ps2.ee.fpuaccurate` | false | game |
| `FPU_EXACT_COMPARES` | `ps2.ee.fpuexactcompares` | false | game |
| `VU_ACCURATE_ADD` | `ps2.vu.accurateadd` | false | game |
| `PRESENTATION_MODE` | `renderer.presentationmode` | fit | global |
| `GS_RAM_READS_ENABLED` | `renderer.ramreads.enabled` | true | game |
| `WIDESCREEN` | `renderer.widescreen` | false | game |
| `DISPLAY_ASPECT` | `renderer.presentation.aspect` | 0: a TV's (4:3, or 16:9 with widescreen); 1: square pixels (the drawn picture's shape) | game |
| `INTEGER_SCALING` | `renderer.presentation.integerscaling` | false: when fitting, use the largest whole multiple of the picture's height that fits | game |
| `PRESENTATION_BILINEAR` | `renderer.presentation.bilinear` | true: smooth the picture when scaling it to the window; false: sharp pixels | game |
| `DEINTERLACE` | `renderer.postprocess.deinterlace` | 0: off; 1: blend each line with the lines above and below it, which hides the combing between the fields of an interlaced picture | game |
| `SCANLINES` | `renderer.postprocess.scanlines` | 0: off; up to 100: how much darker the edges of the picture's lines are | game |
| `RESOLUTION_FACTOR` | `renderer.opengl.resfactor` | 1: how many times the console's resolution; 0: auto, the smallest that fills the window | game |
| `FORCE_BILINEAR_TEXTURES` | `renderer.opengl.forcebilineartextures` | false | game |
| `VULKAN_BASIC_FEATURES` | `renderer.vulkan.basicfeatures` | false | global |
| `PIPELINE_CACHE` | `renderer.pipelinecache` | true: keep compiled pipelines in the cache directory, and prepare the ones a game used when it starts (Vulkan) | global |
| `CACHE_DIRECTORY` | `renderer.cachedirectory` | `<base>/cache` | global |
| `ARCADE_IO_SERVER_ENABLED` | `ps2.arcade.ioserver.enabled` | false | global |
| `ARCADE_IO_SERVER_PORT` | `ps2.arcade.ioserver.port` | 9876 | global |
| `ARCADE_ROMS_DIRECTORY` | `ps2.arcaderoms.directory` | `arcaderoms` | global |
| `ROM0_DIRECTORY` | `ps2.rom0.directory.v2` | `vfs/rom0` | global |
| `HOST_DIRECTORY` | `ps2.host.directory.v2` | `vfs/host` | global |
| `MC0_DIRECTORY` | `ps2.mc0.directory.v2` | `vfs/mc0` | global |
| `MC1_DIRECTORY` | `ps2.mc1.directory.v2` | `vfs/mc1` | global |
| `HDD_DIRECTORY` | `ps2.hdd.directory` | `vfs/hdd` | global |
| `DISC_IMAGE_PATH` | `ps2.cdrom0.path.v2` | none | global |
| `MULTITAP` | `ps2.multitap` | 0 (none) | game |
| `BIOS_MODE` | `ps2.bios.mode` | 0 (built-in) | game |
| `BIOS_SKIP_MENU` | `ps2.bios.skipmenu` | on | game |
| `BIOS_DIRECTORY` | `ps2.bios.directory` | `bios` | global |
| `BIOS_IMAGE_PATH` | `ps2.bios.image` | none | global |

`MULTITAP` says which console port has a multitap, for games with three or four
players: 1 or 2. With either BIOS, players fill the slots in order. In port 1,
players 1 to 4 use the multitap's slots A to D, and port 2 is empty. In port 2,
player 1 uses port 1, and players 2 to 4 the slots A to C. Leave it off for
other games: Time Crisis 3, for one, doesn't look for a memory card if it finds
a multitap in port 1. Only the desktop version offers the setting, as the others
give games one controller.

`RESOLUTION_FACTOR` applies to both the OpenGL and the Vulkan renderers. Its key
keeps the `opengl` name so existing configuration files still work. The two
renderers upscale differently:

- OpenGL draws everything at the higher resolution.
- Vulkan keeps GS memory at the console's resolution, so games that read it
  back or texture from it see exactly what the console would. Draws to the
  buffers being displayed are drawn a second time at the higher resolution,
  for display only.

  As a result, Vulkan upscales the frame that is shown but not effects drawn
  elsewhere and then copied or textured into it: those keep the console's
  resolution. Lines stay one pixel wide. Vulkan's factor is also limited by
  the device's largest viewport (8x on most GPUs).

Auto goes up to 8x. It takes the smallest factor whose picture has about as many
lines as the window shows it with, and waits for the window to keep its size for
15 frames, since a change means drawing everything again. libretro has no auto:
the core has to say how big its pictures are before a game starts.

A path's default is relative to the app's base path. `RegisterAll()` touches
no files; `PrepareDirectories()`, which the machine calls when it is
created, creates the default directories and puts back the default of any
directory setting whose directory no longer exists. A path override in a
game's file is a UTF-8 string, but every path setting is global for now.

## Per-game overrides

A setting with game scope can be overridden for one game. Overrides live in
`<base path>/games/<game id>.toml`, where the game id is the running
executable's name (such as `SLUS_203.12;1`), with unsafe characters replaced
by `_` (`SLUS_203.12_1.toml`):

```toml
[settings]
"ps2.limitframerate" = false
"renderer.opengl.resfactor" = 2
```

Overrides apply when the game's executable loads: the machine reapplies the
frame rate limit, the SPU block count and the video settings. A disc boot
also applies them before the boot, under the name from the disc's
`SYSTEM.CNF`, so a game's file can choose the BIOS (`docs/BIOS.md`). The layers,
from lowest to highest:

1. the setting's default;
2. the global value (`config.xml`);
3. the fixes `GameConfig.xml` applies to that game (patches, idle loops,
   clock scale). These are not settings, so they do not conflict;
4. the game's overrides.

A value of the wrong type is ignored, and so is a damaged file (with a log
line). Keys this build does not know are kept when the file is saved.

## Compatibility reports

**Compatibility Report...**, under **More** and in the context menu of a game in
the Qt library, makes a text for
a game's entry on the [compatibility tracker](https://github.com/jpd002/Play-compatibility)
(`Source/ui_shared/CompatibilityReport`): the game, the version of Play, the
system, the game's overrides, and the global settings that aren't the defaults.
Directories and files are left out, since they can hold the user's name. The
user copies or saves it; nothing is sent. The game's part can be used as that
game's settings file by someone else.

**Look Up on Compatibility Tracker**, and *Compatibility* in Android's game
details, open the tracker at the game's serial number.

## Settings screens

Each setting carries what a screen needs to show it: a label, a longer help
text, the page it belongs on (`GetPages()` lists them in order), the platforms
it matters on (`PLATFORM`, one bit each), and for an integer either a list of choices
(`SYSTEM_LANGUAGE`, `RESOLUTION_FACTOR`) or a range and a step
(`SPU_BLOCK_COUNT`). `Find(key)` and the key-based functions
(`GetGlobalBoolean`, `SetGlobalPath` and so on) let a screen work from
`GetAll()` without naming each setting. `CGameOverrides` edits the overrides
of any game, running or not.

Qt builds both its screens that way, with one control per setting
(`Source/ui_qt/SettingEditor`):

- **Options > Settings...** has a page for each `PAGE`, editing the global
  values. The renderer, the Vulkan device and the preferences only Qt has are
  added by hand.
- **Settings for This Game...**, in the Options menu while a game runs and in
  a game's **Settings** button in the library, has every setting with game scope, each with a
  box to give the game its own value. Unticked rows show the global value.

A new setting appears in them without changes to the dialogs. A setting with
`PAGE::NONE` appears in neither. `PlayQtTests` checks this.

Android and iOS build theirs from it too, without the directories
(`docs/MOBILE_UI.md`); Android gets it as JSON (`Source/ui_shared/SettingsSchema`).

## libretro options

The libretro core makes its options from the registry too
(`Source/ui_libretro/CoreOptions`), in one category per page. Frontends
without version 2 of the options interface get them as a plain list. An
option's name is `play_` and the setting's key with underscores for dots, such
as `play_system_language`. Two keep the names they had before:
`play_res_multi` (`RESOLUTION_FACTOR`, up to 8x) and
`play_bilinear_filtering` (`FORCE_BILINEAR_TEXTURES`). `play_renderer` chooses
the renderer (`docs/RENDERERS.md`).

These have no option:

- the frame rate limit, the presentation mode and integer scaling: the
  frontend keeps the speed and scales the picture. The core gives it the whole
  picture and its shape (4:3, 16:9 with widescreen, or square pixels);
- paths, which libretro has no option type for;
- the arcade settings, and those that only matter on the desktop.

Changes apply while the game runs, but for the renderer. The options are
global values while a game is loaded. The core then puts back the values that
were there, because the desktop frontend may use the same `config.xml`.
A game's own overrides win over the options.

## Still to do

- libretro always reports 60 frames a second, so PAL games (50) may run too
  fast there.
- Frontend-only preferences (UI, input bindings) stay in each frontend.
- Android, iOS and the web have no per-game settings screen yet; the
  registry's descriptions are there for one.
