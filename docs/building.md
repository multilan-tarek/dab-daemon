# Building

## Requirements

- Linux
- C compiler and C++20 compiler/library with `std::format`
- CMake 4.2+, pkg-config, Make or Ninja
- sdbus-c++ 2.x and libusb 1.0 development packages
- zlib development package for SPI or Journaline
- `dbus-run-session` when tests are enabled (default)

## Build and run

Use the [quick-start commands](../README.md#build-and-run) from the repository root.
See [Feature flags](#feature-flags) for optional components.

## Runtime options

| Option | Default | Purpose |
| --- | --- | --- |
| `--audio-buffer-kib 0..16384` | `0` (OS default) | Encoded AAC/MP2 FIFO capacity per tuner, in KiB |
| `--receiver-priority 0..99` | Build setting, normally `0` | Receiver thread scheduling: `0` normal, `1..99` SCHED_RR |
| `--runtime-dir PATH` | `/tmp/dab-daemon` | Root for tuner FIFOs, SlideShow and SPI files |
| `--ensemble-cache-dir PATH` | XDG/HOME cache | Directory containing `ensembles.cache` |
| `--logo-cache-dir PATH` | XDG/HOME cache, `logos/` | Independent station logo directory |
| `--logo-cache-max-kib 0..1048576` | `32768` | Maximum cached image bytes in KiB; `0` disables logo caching |
| `--debug` | Off | Diagnostic logging |
| `--help` | — | Command-line help |

```sh
./build/dab_deamon --audio-buffer-kib 256
```

- Paths must be absolute.
- Database default: `$XDG_CACHE_HOME/dab-daemon` or `$HOME/.cache/dab-daemon`.
- Logo default: the same default directory with `/logos`; setting the database path
  does not change the logo path. Use persistent paths for both to retain them after reboot.
- `--cache-dir` is replaced by the two directory options above.
- Cleanup runs on the SPI worker when the cache starts and before writes. It
  removes the oldest modified logos first and reserves room for each temporary
  copy before writing. Filesystem metadata uses additional space. The 256-image
  and 30-day age limits still apply; abandoned temporary files and empty cache
  directories are removed. A logo larger than the total budget is not cached.
- Tuner files: `<runtime-dir>/tuner-<id>/`.
- FIFO resizing and realtime scheduling depend on OS limits and permissions;
  a denied request is logged and reception continues.
- The FIFO holds encoded data. Decoded PCM buffering belongs to the player.

## Feature flags

All `DAB_ENABLE_*` options default to `ON`.

| CMake option | Feature |
| --- | --- |
| `DAB_ENABLE_AAC` | DAB+ AAC audio |
| `DAB_ENABLE_MP2` | MPEG Layer II audio |
| `DAB_ENABLE_SLIDESHOW` | SlideShow |
| `DAB_ENABLE_SPI` | Service information and programme schedules |
| `DAB_ENABLE_LOGO_CACHE` | Persistent station logos; requires SPI |
| `DAB_ENABLE_JOURNALINE` | Journaline |
| `DAB_ENABLE_TPEG` | TPEG traffic information |
| `DAB_ENABLE_EWS` | Emergency warnings |
| `DAB_ENABLE_FIDC` | Fast Information Data Channel |
| `DAB_ENABLE_ANNOUNCEMENTS` | Announcements |
| `DAB_ENABLE_SERVICE_LINKING` | Service linking |
| `DAB_ENABLE_FREQUENCY_INFO` | Alternative frequencies |
| `DAB_ENABLE_SEEK` | Seek up/down |
| `DAB_ENABLE_FAST_SCAN` | Ensemble scanning |
| `DAB_ENABLE_FULL_SCAN` | Ensemble and station scanning |
| `DAB_ENABLE_DIAGNOSTICS` | Diagnostics and statistics |

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release -DDAB_ENABLE_SLIDESHOW=OFF
cmake --build build --parallel
```

`-DDAB_RECEIVER_REALTIME_PRIORITY=0..99` sets the default receiver priority.
`--receiver-priority` overrides it. Leave the other daemon threads normally scheduled.

## Tests

Tests are enabled with `BUILD_TESTING=ON` (default):

```sh
ctest --test-dir build --output-on-failure
```
