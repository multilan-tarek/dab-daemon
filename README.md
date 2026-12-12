# DAB Daemon

Linux DAB/DAB+ receiver daemon for **wRadio C100** USB dongles, with a D-Bus API
and a Python demo application.

![DAB Daemon](docs/images/overview.png)

## Features

### Reception and audio

- DAB+ AAC in LOAS/LATM and DAB MPEG Layer II audio through a local FIFO,
  ready for an external decoder or player.
- Band III tuning by channel name or frequency, with primary and alternative
  audio component selection.
- Fast ensemble scans and full station scans with progress and cancellation;
  scans return to the previous frequency and try to restore the station.
- Seek up and down to the next received ensemble, wrapping at band boundaries.
- A persistent ensemble and station database shared by all receivers; incomplete
  reception and fast scans preserve previously collected station lists.
- [Receiver standby](docs/dbus-api.md#standby) that pauses reception while
  retaining the frequency, station, audio component and cached lists, with
  D-Bus control available throughout.
- Automatic audio muting during tuning, USB errors and poor reception, with
  audio resuming after stable reception and old audio cleared on station changes.

### Programme information and data

- Dynamic Label radio text and structured DL+ title, artist, album and item status.
- Unicode ensemble, station and component names, including extended labels and
  separate short names.
- SPI station logos with a persistent disk cache for reuse across daemon restarts.
- MOT SlideShow images with category, display timing, expiry and link metadata.
- SPI station descriptions, languages, genres and multimedia references,
  collected automatically in the background alongside radio playback.
- An electronic programme guide with time-range queries, programme details,
  programme groups and subgroups through the [SPI API](docs/dbus-api.md#spi1).
- Journaline text pages, menu links and a cached page index.
- TPEG service information, TEC traffic events, TFP traffic flow and TMC location
  references, with versioned messages, cancellation status and raw frame history.
- Broadcast UTC date and time, plus the signalled local time offset.

### Broadcast signalling

- Decoded service links, other-ensemble service references and alternative
  DAB, FM, DRM and AMSS frequency information.
- Announcement support and switching references, including FM/RDS and
  other-ensemble announcements.
- EWS emergency-warning support and active alerts, including phases,
  incident identifiers and location codes.
- Fast Information Data Channel entries with decoded type information and raw data.

### Integration and diagnostics

- A [D-Bus API](docs/dbus-api.md) with typed commands, property notifications
  and ObjectManager discovery; property reads remain available during tuning.
- Multiple wRadio C100 receivers with separate tuner objects and audio FIFOs.
- USB hotplug detection and automatic hardware recovery after repeated USB
  errors or sustained FEC synchronization loss.
- Signal quality, antenna level, OFDM/FEC locks and FIC/MSC error rates.
- Audio, packet-data, SlideShow and USB diagnostics, recovery counters and a
  FIC history with decoded fields and original bytes.
- Configurable encoded-audio buffering, receiver realtime priority and runtime
  and cache directories; see [runtime options](docs/building.md#runtime-options).
- A Python demo with playback, station browsing, programme guides, Journaline,
  TPEG views and a live FIC inspector.

Optional decoders and diagnostics can be selected with the
[build flags](docs/building.md#feature-flags). Programme data and signalling
reflect the information transmitted by the broadcaster.

## Build and run

Install the [build requirements](docs/building.md#requirements), then run:

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --parallel
./build/dab_deamon
```

[Startup options and data paths](docs/building.md#runtime-options)

## Demo application

[Install and run the demo](docs/gui-setup.md), then follow the
[GUI guide](docs/gui-details.md) for tuning, playback and diagnostics.

## D-Bus

See the [API reference](docs/dbus-api.md) for session-bus access, commands
and properties, and [data types](docs/dbus-types.md) for field layouts.
