# DeviceScope

[![CI](https://github.com/IjdmLoverI/devicescope/actions/workflows/ci.yml/badge.svg)](https://github.com/IjdmLoverI/devicescope/actions/workflows/ci.yml)

A desktop program for people who work with hardware: it shows live data from a device on a serial
port, TCP or UDP, records it, and exports it to Excel or CSV.

![The window of DeviceScope: values, live graph with a limit, raw log](docs/images/window.png)

## Try it (Windows, no device needed)

You need Windows 10 (version 1809) or newer, 64-bit.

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
- **Recording.** Sessions are saved to SQLite. Replay them from half speed to as fast as
  possible, export to `.xlsx` or CSV.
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
- A USB adapter comes back under another port name. It is found by its serial number. The search is
  tested; pulling out a real adapter is not.
- A driver hangs. The window still answers, and you can start another session.
- An answer comes after its timeout. It is not taken for the answer to the next command.
- The disk is full, slow or damaged. The live view goes on, and the program says what is missing.

## How it works

```
source -> decoder (parser + packet numbers + limits) -> live store -> window, web page
   \----> recorder (raw bytes, own thread) -> SQLite -> replay, export (the same decoder)
```

C++20, Qt 6 Widgets, CMake. The core has no Qt and no threads. [Design notes](docs/design.md).

On a laptop with a Core i7-10750H it took 50,000 packets a second for a minute with recording and
the graph on, lost none, and used about 10 % of one processor core and 46 to 62 MB of memory (two runs).
[How this was measured](docs/measurement.md).

## Build it yourself

You need Qt 6.8 with the Serial Port module, for example from the Qt installer. Change the path below
if your Qt is somewhere else. CMake (3.25 or newer) downloads the other libraries. CI runs exactly
these commands on a clean Windows and a clean Ubuntu.

**Windows**, with Visual Studio 2022, in its "x64 Native Tools Command Prompt", in the folder of the
source code:

```bat
set PATH=C:\Qt\6.8.3\msvc2022_64\bin;%PATH%
cmake --preset release -DCMAKE_PREFIX_PATH=C:\Qt\6.8.3\msvc2022_64
cmake --build --preset release
build\release\bin\devicescope.exe --demo
```

**Ubuntu 24.04**, with its own compiler:

```sh
sudo apt install build-essential cmake ninja-build libgl1-mesa-dev libxkbcommon-dev \
  libglib2.0-0t64 libfontconfig1 libdbus-1-3 libxkbcommon-x11-0 libxcb-cursor0 libxcb-icccm4 \
  libxcb-keysyms1 libxcb-randr0 libxcb-shape0 libxcb-xkb1
cmake --preset release -DCMAKE_PREFIX_PATH=$HOME/Qt/6.8.3/gcc_64
cmake --build --preset release
build/release/bin/devicescope --demo
```

Tests: `ctest --preset release`. CI also runs them with the address, undefined behaviour and thread
sanitizers, fuzzes the parser, and starts the Windows zip in an empty folder.

## Limits

- One packet type per description; no bit fields and no arrays.
- A lost packet is counted only when the packets carry a number. When a device restarts and its
  number falls from near the top back to zero, this can look like a loss, most often with a number
  of one byte.
- Whole numbers of 64 bits above 2^53 (about 9,000,000,000,000,000) are rounded on the screen and in
  exports. The recording keeps the exact bytes.
- "Sent" means that the system took the bytes. Only an answer proves that the device got them.
- UDP: packets from every sender count as one device. Without a device address, commands go to the one
  that sent last.
- The web view is not encrypted. Use it in a network you trust.
- A firewall may block the web view and incoming UDP. Windows asks about it once, and the answer can
  need an administrator.
- Serial ports were tested with a pseudo-terminal on Linux, not with real hardware. On Windows no
  test opens a port.
- Many USB boards send nothing until the computer raises the DTR line, so the program raises DTR and
  RTS when it opens a port. Some other boards restart because of that. For those, on Windows, clear
  "Raise DTR and RTS" in the Connect window; anywhere, switch the silence limit off, or every
  reconnect restarts the board.

## About

This is my own demo project, not client work. The devices in the examples are imaginary.

[MIT licence](LICENSE). Qt is used under the LGPL 3 and other libraries under permissive licences:
[THIRD_PARTY.md](THIRD_PARTY.md).
