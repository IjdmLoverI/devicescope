# Measurement

**Question.** How many packets a second does the program take without a loss, and what does it cost
while the window draws the values, the graph and the log?

**How.** `bench/bench.cpp` starts itself a second time as the "device": a TCP server that sends
15-byte weather station packets with packet numbers at a given rate. The program receives them with
its real window (1280×800, four lines on the graph, 25 pictures a second). "Behind" is the time from
the last sent packet to the last received one. Processor time and memory are those of the program,
without the sending process.

```
cmake --preset release -DDS_BUILD_BENCH=ON
cmake --build --preset release
build/release/bin/devicescope_bench --rates 1000,10000,50000,200000 --seconds 12
build/release/bin/devicescope_bench --rates 10000,50000 --seconds 12 --record
```

**Result.** 22 December 2026, laptop with an Intel Core i7-10750H and 16 GB of memory, Windows 10,
Qt 6.8.3, RelWithDebInfo build with clang (llvm-mingw). The window was drawn into memory (the
"offscreen" platform of Qt), not on a screen.

| Packets/s | Recording | Sent | Received | Lost | Broken | Behind, s | Processor, % of one core | Memory, MB |
|---|---|---|---|---|---|---|---|---|
| 998 | no | 12,000 | 12,000 | 0 | 0 | 0.03 | 5 | 53 |
| 9,985 | no | 120,000 | 120,000 | 0 | 0 | 0.00 | 5 | 57 |
| 49,871 | no | 600,000 | 600,000 | 0 | 0 | 0.00 | 5 | 58 |
| 199,601 | no | 2,400,000 | 2,400,000 | 0 | 0 | 0.00 | 6 | 60 |
| 9,986 | yes | 120,000 | 120,000 | 0 | 0 | 0.00 | 7 | 43 |
| 49,888 | yes | 600,000 | 600,000 | 0 | 0 | 0.00 | 9 | 45 |

@SOAK@

**What it does not show.** TCP slows the sender down instead of losing data, so "behind" is the
number to watch, not "lost". A serial port is far slower than any row of this table. The numbers are
from one computer and one run; CI repeats the measurement on every change and prints its own table.
