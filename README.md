# DAB Daemon

Linux DAB/DAB+ receiver daemon for **wRadio C100** USB dongles, with a D-Bus API
and a Python demo application.

![DAB Daemon](docs/images/overview.png)

## Features

- AAC and MPEG Layer II audio via FIFO
- Radio text, DL+, station logos and SlideShow
- SPI/EPG, Journaline and TPEG traffic information
- Scanning, audio component selection and a persistent station database
- Service linking, alternative frequencies, announcements, EWS and FIDC
- Signal readings and reception diagnostics
- Multiple receivers, USB hotplug and recovery

## Build and run

Install the [build requirements](docs/building.md#requirements), then run:

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --parallel
./build/dab_deamon
```

[Startup options and data paths](docs/building.md#runtime-options)

## Demo application

Follow the [setup](docs/gui-setup.md), then start in a second terminal:

```sh
source .venv/bin/activate
python tools/dabctl.py
```

Choose a channel, click `Tune channel`, then double-click a station in `Services`.

[GUI guide](docs/gui-details.md)

## D-Bus

| Item | Value |
| --- | --- |
| Bus | Session bus |
| Service | `de.multilan.dabdaemon` |
| Manager | `/de/multilan/dabdaemon` |
| Tuner | `/de/multilan/dabdaemon/tuner<id>` |

[API reference](docs/dbus-api.md) · [Data types](docs/dbus-types.md)
