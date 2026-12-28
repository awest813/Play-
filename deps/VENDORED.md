# Vendored dependencies

These libraries used to be git submodules. They were imported into this repository on 2026-12-15 (overhaul plan step 0.0), so changes to them can land in the same commit as the code that uses them. Each directory keeps its upstream licence file.

Imported revisions:

| Path | Upstream | Commit | Describe |
|---|---|---|---|
| `deps/AltKit` | https://github.com/jpd002/AltKit.git | `f799f60ef6fa8b9676b4102b7dfa169fb40b6c92` | f799f60 |
| `deps/CodeGen` | https://github.com/jpd002/Play--CodeGen.git | `a5009f7dca062695b8e5aebbd71e67b4ddfa9251` | a5009f7 |
| `deps/Dependencies` | https://github.com/jpd002/Play-Dependencies.git | `8a5f6b1dea0b888b5a42b821e79470142bbea4e3` | 8a5f6b1 |
| `deps/Dependencies/SDWebImage` | https://github.com/rs/SDWebImage.git | `0df32ea232aca587d5b67760b7f877079c51966c` | 4.0.0-22-g0df32ea2 |
| `deps/Dependencies/SDWebImage/Vendors/FLAnimatedImage` | https://github.com/Flipboard/FLAnimatedImage | `25307796cfcf66cb5b98774e050e93f64e0f2cde` | 1.0.12 |
| `deps/Dependencies/SDWebImage/Vendors/libwebp` | https://github.com/webmproject/libwebp | `3d97bb75144147e47db278ec76e5e70c6b2243db` | v0.5.1 |
| `deps/Dependencies/ghc_filesystem` | https://github.com/gulrak/filesystem.git | `2a8b380f8d4e77b389c42a194ab9c70d8e3a0f1e` | v1.5.4 |
| `deps/Dependencies/xxHash` | https://github.com/Cyan4973/xxHash.git | `e626a72bc2321cd320e953a0ccf1584cad60f363` | v0.8.3 |
| `deps/Dependencies/zlib` | https://github.com/madler/zlib.git | `5a82f71ed1dfc0bec044d9702463dbdf84ea3b71` | v1.3.1-201-g5a82f71 |
| `deps/Dependencies/zstd` | https://github.com/facebook/zstd.git | `f8745da6ff1ad1e7bab384bd1f9d742439278e99` | v1.5.7 |
| `deps/Framework` | https://github.com/jpd002/Play--Framework.git | `587f278917acc0026bf5fc34b39f995fc26bd015` | 587f278 |
| `deps/Nuanceur` | https://github.com/jpd002/Nuanceur.git | `d96578b5a18edc67a268ed4811f0a035c56de7a0` | d96578b |
| `deps/Nuanceur/deps/vkrunner` | https://github.com/jpd002/vkrunner | `1b28778d9593d708aaa9dfa579e61c6cb08146dc` | 1b28778 |
| `deps/libchdr` | https://github.com/jpd002/libchdr.git | `284e38b6e53e0a7270cc234934e45230ed915a25` | 284e38b |

Added later (overhaul plan phase 1), single-header releases only, with their licence files:

| Path | Upstream | Commit | Describe | Licence | Used for |
|---|---|---|---|---|---|
| `deps/tomlplusplus` | https://github.com/marzer/tomlplusplus.git | `efd80e03356af65c7d4e61c56ffb326b34f8d0f4` | v3.5.1 | MIT | settings files (`toml.hpp`) |
| `deps/doctest` | https://github.com/doctest/doctest.git | `2d0a9359a60c51affe2a9bebb1be1dca47868151` | v2.5.3 | MIT | unit tests (`doctest/doctest.h`) |

To update one, copy the single header and licence from the new release and update this table. Each has a small `CMakeLists.txt` that is ours, not upstream's.

Added in phase 6, from the official release archive (https://www.libsdl.org/release/SDL3-3.4.22.tar.gz, SHA-256 `60311d7eb782ba4db8dcf29c01c25e04071973a464a31dd96016dcdbe3ec9427`):

| Path | Upstream | Revision | Licence | Used for |
|---|---|---|---|---|
| `deps/SDL3/SDL` | https://github.com/libsdl-org/SDL | `release-3.4.22-0-g4efb4a0d9` | zlib | audio output and game controllers on desktop |

Only `src`, `include`, `cmake`, `CMakeLists.txt`, `LICENSE.txt` and `REVISION.txt` are kept, unchanged. To update, replace those with the new release's, using `git add -f`, as our `.gitignore` matches a few of the sources. `deps/SDL3/CMakeLists.txt` is ours and picks what gets built.

## Local changes

- `deps/libchdr/deps/zlib-1.3.1/CMakeLists.txt`: removed the configure step that renamed the in-tree `zconf.h`, so building no longer changes tracked files. zlib's sources then get the stock `zconf.h`, so `Z_HAVE_UNISTD_H` is passed as a compile definition when `unistd.h` exists. Without it, Apple Clang fails on implicit declarations of `write` and `close`.
- `CMAKE_CXX_STANDARD` raised from 17 to 20 in `Dependencies/cmake-modules/Header.cmake`, `CodeGen/CMakeLists.txt`, `Framework/build_cmake/Framework_Common.cmake` and `Nuanceur/build_cmake/CMakeLists.txt`, so the whole build uses C++20.
- Hardening found by fuzzing (overhaul plan step 0.4, see `tests/fuzz/README.md`). Changes in libchdr are marked with a `Play!:` comment.
  - `libchdr/src/libchdr_bitstream.c`: shifts done on `uint32_t`. Reads wider than 24 bits are split in two. `bitstream_remove` refills before removing and never shifts by 32 or more.
  - `libchdr/src/libchdr_chd.c`:
    - `get_bigendian_uint32_t` shifts are done on `uint32_t`.
    - The v5 map size is capped at 256 MB.
    - Map bit widths over 32 are rejected.
    - A legacy (v1–v4) map must fit in the file.
    - Self-references must point to an earlier hunk.
    - A missing parent returns `CHDERR_REQUIRES_PARENT` instead of dereferencing null.
    - The metadata list walk stops after 65536 entries, so a list that loops back on itself can't hang.
    - A legacy "mini" hunk fills hunks shorter than its 8-byte pattern without writing past them.
  - `Framework/include/string_format.h`: each `vsnprintf` attempt uses its own `va_list` copy. Reusing the list after the first attempt was undefined behaviour for strings over 256 characters.
  - `Framework/src/LzAri.cpp`: decompressing throws when the data ends too soon. It went on with zeros, for as long as the size in the file said.
  - `Framework/src/PtrStream.cpp`: `Read` returns early for zero bytes, so it never passes a null pointer to `memcpy`.

Later local changes are recorded in git history. To compare one of these directories with its upstream, check out the commit listed above into a separate directory and diff the two.
