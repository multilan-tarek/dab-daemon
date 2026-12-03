# Building

## Requirements

- Linux
- C compiler
- C++20 compiler and standard library with std::format support
- CMake 4.2 or newer
- pkg-config
- GNU Make or Ninja
- sdbus-c++ 2.x development headers and libraries
- libusb 1.0 development headers and libraries
- POSIX thread support
- zlib development headers and libraries (only if SPI or Journaline is enabled)

## Build and run

Run these commands from the project root:

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --parallel
./build/dab_deamon
```

Add `-G Ninja` to the configure command to use Ninja.

The executable is named `dab_deamon`.\
Pass `--debug` when starting it to enable detailed logging.

## Feature flags

All `DAB_ENABLE_*` options default to **ON**. Set them to `OFF` and rebuild
to disable features. The D-Bus interfaces and GUI follow the enabled features.

| CMake option | Enables |
| --- | --- |
| `DAB_ENABLE_AAC` | DAB+ AAC audio |
| `DAB_ENABLE_MP2` | DAB MPEG Layer II audio |
| `DAB_ENABLE_SLIDESHOW` | MOT SlideShow images and metadata |
| `DAB_ENABLE_SPI` | SPI service information, programme schedules, and image assets |
| `DAB_ENABLE_LOGO_CACHE` | Persistent caching of received station logos; requires SPI |
| `DAB_ENABLE_JOURNALINE` | Journaline text services and navigation data |
| `DAB_ENABLE_TPEG` | TPEG service directories and transport frames |
| `DAB_ENABLE_EWS` | Emergency warning signalling |
| `DAB_ENABLE_FIDC` | Fast Information Data Channel entries |
| `DAB_ENABLE_ANNOUNCEMENTS` | Announcement support and switching information |
| `DAB_ENABLE_SERVICE_LINKING` | Linked services and other-ensemble service references |
| `DAB_ENABLE_FREQUENCY_INFO` | Alternative frequency information |
| `DAB_ENABLE_SEEK` | Seek up/down to the next received Band III ensemble |
| `DAB_ENABLE_FAST_SCAN` | Fast Band III ensemble scanning |
| `DAB_ENABLE_FULL_SCAN` | Full Band III scans with service collection |
| `DAB_ENABLE_DIAGNOSTICS` | FIC inspector, hardware/data diagnostics, and audio statistics |

For example, disable the slideshow and diagnostics:

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release -DAB_ENABLE_DIAGNOSTICS=OFF -DAB_ENABLE_SLIDESHOW=OFF
cmake --build build --parallel
```

- Turning off both audio codecs removes the audio interface.
- Seek remains available when both fast/full scan modes are disabled.
- Turning off seek and both scan modes removes the scan interface.
- Disabling diagnostics keeps normal reception and basic signal readings available.
- Cache files already on disk are retained when logo caching is disabled.

## Receiver scheduling

`-DDAB_RECEIVER_REALTIME_PRIORITY=0` (default) keeps normal scheduling.
A value from 1 to 99 requests `SCHED_RR` only for each receiver thread;
all D-Bus, command, USB event and SPI processing threads keep normal scheduling.
The process needs permission to use realtime scheduling. Failure is logged and
reception continues with its existing policy.

The tested Combox profile uses `-DDAB_RECEIVER_REALTIME_PRIORITY=16`, with the
MOST service at 20 and the application's PCM worker at 15. This lets receiver
FIFO draining preempt PCM decoding while keeping MOST first. Do not start the
whole daemon with `chrt`: long SPI work must remain normally scheduled.

## Reed-Solomon performance check

Release builds optimize only the Reed-Solomon decoder C module with `-O3` even
when the surrounding target uses `-Os`. On SH4 this inlines the frequently called
Galois-field reduction; the decoding algorithm and error-correction limits are
unchanged. The isolated target comparison used about 44–46% less decoder CPU time
for the actual shortened audio RS(120,110) and packet-data RS(204,188) profiles.
This is not a whole-daemon CPU percentage.

With `BUILD_TESTING=ON`, `ctest --test-dir build -R rs_optimization` compares
separately compiled `-Os` and `-O3` versions of the actual decoder. It tests clean,
correctable and uncorrectable codewords, with and without erasures, and checks
return counts, corrected data and error locations before timing clean codewords.

The byte-symbol codec also prepares a multiplication table for each syndrome
root at initialization. Decoding evaluates the same recurrence with one table
lookup per symbol and root. Error location, correction, erasure handling and
the public codec functions are unchanged. The audio RS(120,110) table uses
2,560 bytes per codec; packet-data RS(204,188) uses 4,096 bytes. If this optional
allocation fails, decoding keeps the original generic calculation.

`ctest --test-dir build -R rs_syndromes` compares the table and fallback paths
with an independent frozen copy of the preceding codec, including its original
initializer and control-block layout. It covers the actual DAB profiles and all
primitive binary fields with two through eight bits per symbol, varied roots,
shortening, primitive steps and first roots, clean/correctable/uncorrectable
words, erasures, omitted error-location output and allocation failures. Every
corrected byte, return count and error-location entry must match; guard bytes
must remain intact. Release validation runs the same cases against the actual
old/new SH4 production objects and measures clean and one-error blocks in
balanced, bounded batches. Component timing is not a whole-daemon CPU figure.

## Register page reuse

The receiver reuses a register page only after its complete USB page-selection
write succeeds. Register/FIFO reads preserve that knowledge. Every write and
bridge command invalidates it, including interrupt acknowledgements; short
transfers, USB errors, timeouts and cancellation also discard it. The owning
tuner mutex serializes all hardware access. A new helper starts with no known
page, and cached page selection still checks the current operation deadline.

This removes a repeated USB OUT request from an idle poll when the page is
already confirmed. Poll intervals, FIFO sizes and decoding remain unchanged.
The `tuner_background` test uses simulated USB to check received data and
register values, repeated polls, page changes, writes, short reads/writes,
error recovery, deadlines and cancellation. The same test runs on SH4 without
opening the physical tuner.

## SPI aggregate work

SPI updates rebuild only the affected aggregate maps and published vectors.
Programme changes also rebuild groups derived from memberships. Replacement,
removal and expiry account for both the removed and incoming object contents;
an empty replacement still clears the previous values. Every accepted object
keeps the existing publication/callback behavior and programme ordering.
Published vectors are immutable shared snapshots, so a callback that re-enters
the decoder retains its original complete view. No SPI data or decoding feature
is disabled, and worker scheduling is unchanged.

With `BUILD_TESTING=ON`, `ctest --test-dir build -R spi_aggregates` exercises
service/programme/group fixtures, overlapping objects, transport-ID and
content-name replacements, empty objects, object/programme expiry, malformed
inputs, a changing carousel and reset during publication. Release validation
also compares every callback field and process result with the prior decoder
in separately named host and SH4 implementations. Use a controlled metadata
workload to assess CPU work; its speedup is not a total daemon CPU percentage.

## LOAS packet work

LOAS/LATM packaging reserves the complete packet capacity once, shifts unaligned
payload bytes directly into their output positions and returns the owned vector
without copying it. The existing header, sample-rate/channel mapping, length
fields and padding bits are unchanged. This changes packet construction only;
AAC decoding, error checks and audio samples are unaffected.

With `BUILD_TESTING=ON`, `ctest --test-dir build -R loas_encoder` compares every
output byte against the prior generic bit writer. The 9,936 cases cover empty
and large payloads, byte patterns, random data, sample-rate/channel branches,
255-byte length continuations and the existing 13-bit length-field behavior.
For a captured recording produced by the daemon, run
`dab_loas_encoder_tests --recording capture.loas` to reconstruct and compare
all complete packets. Release validation also links the actual old/new SH4
encoder objects into a bounded timing harness. Use its result for the packaging
component; it is not a whole-daemon CPU percentage.

## Slideshow text on D-Bus

Slideshow object names, category titles and URLs may contain invalid UTF-8 bytes
from the broadcast. Keep those raw bytes as internal MOT identities, and keep
image data unchanged. The D-Bus snapshot exports valid UTF-8 and replaces NUL
or malformed bytes with U+FFFD. Existing valid Unicode text is byte-identical.
This prevents a malformed slideshow name from disconnecting the daemon's bus
connection and interrupting audio.

`dbus_text` checks every nonzero Unicode scalar, random byte sequences and the
observed malformed name. `dbus_slideshow` reads the real getter and emits the
real property signal on a private bus with simulated USB. It checks every
snapshot field and verifies that the internal raw keys and values are unchanged.
Neither test opens the physical receiver.
