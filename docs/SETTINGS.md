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
| `SPU_BLOCK_COUNT` | `audio.spublockcount` | 100 | game |
| `SYSTEM_LANGUAGE` | `system.language` | 0 (Japanese) | game |
| `PRESENTATION_MODE` | `renderer.presentationmode` | fit | global |
| `GS_RAM_READS_ENABLED` | `renderer.ramreads.enabled` | true | game |
| `WIDESCREEN` | `renderer.widescreen` | false | game |
| `RESOLUTION_FACTOR` | `renderer.opengl.resfactor` | 1 | game |
| `FORCE_BILINEAR_TEXTURES` | `renderer.opengl.forcebilineartextures` | false | game |
| `ARCADE_IO_SERVER_ENABLED` | `ps2.arcade.ioserver.enabled` | false | global |
| `ARCADE_IO_SERVER_PORT` | `ps2.arcade.ioserver.port` | 9876 | global |

## Per-game overrides

A setting with game scope can be overridden for one game. Overrides live in
`<base path>/games/<game id>.toml`, where the game id is the running
executable's name (such as `SLUS_203.12`), with unsafe characters replaced
by `_`:

```toml
[settings]
"ps2.limitframerate" = false
"renderer.opengl.resfactor" = 2
```

Overrides apply when the game's executable loads: the machine reapplies the
frame rate limit, the SPU block count and the video settings. The layers,
from lowest to highest:

1. the setting's default;
2. the global value (`config.xml`);
3. the fixes `GameConfig.xml` applies to that game (patches, idle loops,
   clock scale). These are not settings, so they do not conflict;
4. the game's overrides.

A value of the wrong type is ignored, and so is a damaged file (with a log
line). Keys this build does not know are kept when the file is saved.

## Still to do

- Directory and path settings (`PREF_PS2_*_DIRECTORY`) still go through
  `CAppConfig` directly: their defaults are computed at run time.
- Frontend-only preferences (UI, input bindings) stay in each frontend.
- No settings screen edits per-game overrides yet.
