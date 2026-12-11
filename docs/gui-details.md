# Demo application

[Setup](gui-setup.md)

## Tuning and playback

1. Select a channel or frequency and click `Tune channel`.
2. Open `Services` and double-click a station.

`Details` shows alternative ensembles, frequencies and linked services.
Station logos and programme data may take time to arrive.

![Overview](images/overview.png)

## Data

| Tab | Use |
| --- | --- |
| SPI / EPG | Filter schedules by station and date; select a programme for details |
| Services | Station descriptions, genres and images |
| Groups | Select a group to view its programmes across all dates |
| Objects / Assets | Inspect received SPI objects and image files |
| Journaline | Open broadcast text pages and follow links |
| TPEG | Select a transport and click `Receive selected`; `Stop` retains received data |

`Refresh` reloads the SPI data already received.
Group results include subgroups; the EPG station/date filters do not apply.

TPEG offers decoded traffic messages, service information and raw frames.
TMC locations appear as IDs; road names require a separate location table.
See [Data reception](dbus-api.md#data-reception) for how packet TPEG and
Journaline affect radio playback and SPI reception.

![Programme guide](images/spi-epg.png)

## Scan

| Action | Result |
| --- | --- |
| Fast scan | Find ensembles |
| Full scan | Find ensembles and collect stations |
| Select a result | Tune to that ensemble or station |

## Diagnostics

- `Diagnostics`: USB errors, reception counters, ensemble state, EWS and FIDC.
- `FIC inspector`: Filter records and select a row for decoded fields and raw bytes.
  `Pause` freezes the view while reception continues.

These views depend on the daemon's [feature flags](building.md#feature-flags).
