# DeviceScope

[![CI](https://github.com/IjdmLoverI/devicescope/actions/workflows/ci.yml/badge.svg)](https://github.com/IjdmLoverI/devicescope/actions/workflows/ci.yml)

A desktop program for people who work with hardware: it shows live data from a device on a serial
port, TCP or UDP, records it, and exports it to Excel or CSV.

![The window of DeviceScope: values, live graph with a limit, raw log](docs/images/window.png)

## Try it (Windows, no device needed)

1. Download the zip from [Releases](https://github.com/IjdmLoverI/devicescope/releases/latest).
2. Unzip it and run `devicescope.exe`. Nothing is installed.
3. Press **Start demo**. A built-in simulator plays a weather station on a slightly noisy line.

The program is not signed, so Windows may ask before the first start: "More info", "Run anyway".
For Linux, see [Build it yourself](#build-it-yourself).

## What it does

- **Your packets, no code.** A small JSON file describes the start bytes, length, fields and
  checksum. A mistake in it is shown with the line and the column.
  [How to write one](docs/packet-format.md).
- **Live view.** Current values, a graph with pause and zoom, a raw log in hex, binary or text, and
  counters of good, broken and lost packets.
- **Recording.** Sessions are saved to SQLite. Replay them at any speed, export to `.xlsx` or CSV.
  After a crash the session opens and lacks only the last quarter of a second or so.
- **Limits.** A value outside its range is marked at once, and the event is saved with the session.
- **Commands.** Send a line as text or hex, save the ones you use, see the answer or the timeout.
- **Web view.** A read-only page for a phone. It is off by default, works only on this computer, and
  opens to the local network only by a separate choice, with an access code.
- English and Ukrainian, light and dark.

## When things go wrong

Most of the work went into bad lines and bad days. Each of these has a test:

- Packets come cut, glued together, with noise between them. The parser finds the next good packet
  and loses nothing after the broken one.
- A dead connection gives no error. After a set time of silence the program connects again, with
  growing pauses. The time is a setting, because some devices speak rarely.
- A USB adapter comes back under another port name. It is found by its serial number.
- A driver hangs. The window still answers, and you can start another session.
- An answer comes after its timeout. It is not taken for the answer to the next command.
- The disk is full, slow or damaged. The live view goes on, and the program says what is missing.

## How it works

```
source -> decoder (parser + packet numbers + limits) -> live store -> window, web page
   \----> recorder (raw bytes, own thread) -> SQLite -> replay, export (the same decoder)
```

C++20, Qt 6 Widgets, CMake. The core has no Qt and no threads. [Design notes](docs/design.md).

On a laptop with a Core i7-10750H it took 50,000 packets a second for 12 seconds with recording and
the graph on, lost none, and used 9 % of one processor core and 45 MB of memory.
[How this was measured](docs/measurement.md).

## Build it yourself

You need CMake 3.25, Ninja, a C++20 compiler and Qt 6.8 with the Serial Port module. The other
libraries are downloaded by CMake.

```
cmake --preset release -DCMAKE_PREFIX_PATH=<path to Qt>
cmake --build --preset release
build/release/bin/devicescope --demo
```

Tests: `ctest --preset release`. CI also runs them with the address, undefined behaviour and thread
sanitizers, fuzzes the parser, and starts the Windows zip in an empty folder.

## Limits

- One packet type per description; no bit fields and no arrays.
- A lost packet is counted only when the packets carry a number.
- "Sent" means that the system took the bytes. Only an answer proves that the device got them.
- The web view is not encrypted. Use it in a network you trust.
- Serial ports were tested with a pseudo-terminal on Linux, not with real hardware. Some boards
  restart when their port is opened; for those switch the silence limit off, or every reconnect
  restarts them.

## About

This is my own demo project, not client work. The devices in the examples are imaginary.

[MIT licence](LICENSE). Qt is used under the LGPL 3 and other libraries under permissive licences:
[THIRD_PARTY.md](THIRD_PARTY.md).
