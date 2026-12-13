# DAB Daemon

Linux DAB/DAB+ receiver daemon for **wRadio C100** USB dongles, with a D-Bus API
and a Python demo application.

![DAB Daemon](docs/images/overview.png)

## Features

- DAB/DAB+ audio via FIFO (AAC LOAS/LATM and MPEG Layer II).
- Band III tuning, station scans and ensemble seek.
- Persistent station lists and [receiver standby](docs/dbus-api.md#standby).
- Radio text (DL/DL+), Unicode labels, station logos and MOT SlideShow.
- [SPI programme guides](docs/dbus-api.md#spi1) and station metadata.
- Journaline pages and TPEG traffic information.
- Service links, alternative frequencies, announcements and emergency warnings.
- Broadcast date, time and local offset.
- [D-Bus API](docs/dbus-api.md) with notifications and receiver discovery.
- Multiple receivers, USB hotplug and automatic recovery.
- Signal, audio, USB and FIC diagnostics.
- Python demo with playback, station browsing and programme data.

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
