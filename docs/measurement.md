# Measurement

**Question.** How many packets a second does the program take without a loss, and what does it cost
while the window draws the values, the graph and the log?

**How.** `bench/bench.cpp` starts itself a second time as the "device": a TCP server that sends
15-byte weather station packets with packet numbers at a given rate. The program receives them with
its real window (1280×800, four lines on the graph, 25 frames a second). "Behind" is the time from
the last sent packet to the last received one. CPU time and memory are those of the program,
without the sending process.

```
cmake --preset release -DDS_BUILD_BENCH=ON
cmake --build --preset release
export QT_QPA_PLATFORM=offscreen   # only for a run without a window on the screen
build/release/bin/devicescope_bench --rates 1000,10000,50000,200000 --seconds 60
build/release/bin/devicescope_bench --rates 10000,50000 --seconds 60 --record
```

**Result.** 23 December 2026, laptop with an Intel Core i7-10750H and 16 GB of memory, Windows 10,
Qt 6.8.3, RelWithDebInfo build with clang (llvm-mingw). The window was drawn into memory (the
"offscreen" platform of Qt), not on a screen. One minute for every row.

| Packets/s | Recording | Sent | Received | Lost | Broken | Behind, s | CPU, % of one core | Memory, MB |
|---|---|---|---|---|---|---|---|---|
| 1,000 | no | 60,000 | 60,000 | 0 | 0 | 0.00 | 8 | 56 |
| 9,996 | no | 600,000 | 600,000 | 0 | 0 | 0.00 | 5 | 58 |
| 49,982 | no | 3,000,000 | 3,000,000 | 0 | 0 | 0.00 | 10 | 59 |
| 199,923 | no | 12,000,000 | 12,000,000 | 0 | 0 | 0.00 | 10 | 61 |
| 9,997 | yes | 600,000 | 600,000 | 0 | 0 | 0.00 | 4 | 45 |
| 49,976 | yes | 3,000,000 | 3,000,000 | 0 | 0 | 0.00 | 9 | 46 |

An earlier run of the last row, the day before, used 10 % and 62 MB. The first two rows show that small
differences here are noise: the lowest rate did not cost the least.

**Ten minutes in a row.** CI, 22 December 2026, a GitHub runner with Windows Server 2022, the MSVC
build, a real window on the virtual screen, with recording: 6,000,000 packets sent at 10,000 a
second, all received, none lost or broken, 0.00 s behind, 2 % of one core. The program used 59 MB of
memory after the first minute and 39 MB at the end; Windows takes back memory that is not needed, so
this shows only that it did not grow. The same run is a part of every release build.

**What the measurement changed.** The first runs were 12 seconds long and showed 5 % of a core. With
a full graph it was 30 %: the painter spent most of the time on the outline of one long path. The
lines are now drawn as short pieces.

**What it does not show.** TCP slows the sender down instead of losing data, so "behind" is the
number to watch, not "lost". A serial port is far slower than any row of this table. The numbers are
from one computer, while other programs were open. CI repeats a short measurement on
every change and prints its own table.
