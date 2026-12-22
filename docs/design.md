# Design

One page about how DeviceScope is built and why.

## Parts

| Folder | What it is | Depends on |
| --- | --- | --- |
| `src/core` | Packet description, parser, checksums, simulator, statistics, history for the graph | C++20 and a JSON reader. No Qt, no threads, no clock |
| `src/engine` | Sources (serial, TCP, UDP, simulator, recording), reconnect, recorder, replay, export | core, Qt Core, Network, SerialPort, Sql |
| `src/web` | Read-only page for a phone | core, a small HTTP library |
| `src/gui`, `src/app` | Window and program | everything above, Qt Widgets |

```
source -> decoder (parser + packet numbers + limits) -> live store -> window, web page
   \----> recorder (raw bytes, own thread) -> SQLite -> replay, export (the same decoder)
```

## Decisions

**The recording keeps raw bytes, not values.** Replay and export run the same decoder as the live
view, so they cannot disagree. The session also keeps a copy of the packet description it was
recorded with.

**The parser accounts for every byte.** Each byte is reported exactly once: in a packet, in a
broken packet or as a loose byte. That is a simple rule to test on random damaged streams and with
a fuzzer. After a broken packet the search starts again one byte after its start, so good packets
hidden behind a false length are found. A false start can make the parser wait for bytes that will
never come; when the line is quiet for a moment, it gives up waiting and looks inside.

**Loss is counted only from packet numbers.** A step back or a huge step forward is counted as a
"jump" (the device started again), not as a loss. After a reconnect the count starts anew.

**A silent link is a dead link.** A TCP peer that lost power gives no error for minutes, so the
program has its own limit of silence and does not rely on the socket state.

**Time.** Intervals come from a steady clock. Wall time is only shown to people.

**Threads.** Receiving and decoding run in one thread, writing to the disk in another, drawing in
the window thread. The window takes a copy of what it needs a few times a second, so a fast device
does not slow it down, and a slow window does not lose data. All shared data has a size limit.

## Limits by design

- One packet type per description. No bit fields and no arrays.
- Numbers are shown as `double`: a 64-bit counter above 2^53 is rounded on the screen.
- "Sent" means that the operating system took all bytes. Only an answer proves that the device got
  them.
