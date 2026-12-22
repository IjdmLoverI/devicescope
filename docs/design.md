# Design

One page about how DeviceScope is built and why.

## Parts

| Folder | What it is | Depends on |
| --- | --- | --- |
| `src/core` | Packet description, parser, checksums, simulator, statistics, history for the graph | C++20 and a JSON reader. No Qt. It starts no threads; only the live store has a lock and a clock, everything else gets the time from outside |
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

**The parser accounts for every byte.** Each byte is reported exactly once: in a packet, in a broken
packet or as a loose byte. That is a simple rule to test on random damaged streams and with a
fuzzer. After a broken packet the search starts again one byte after its start, so good packets
hidden behind a false length are found. A false start can make the parser wait for bytes that will
never come; when the line is quiet for a moment, it gives up waiting and looks inside.

**Loss is counted only from packet numbers.** A missing number counts as lost until it arrives: UDP
may swap neighbours. Any other step back and a huge step forward are "jumps" (a repeated packet, or
the device started again) and never add to the loss. After a reconnect the count starts anew.

**A crash loses about a quarter of a second.** The recorder saves a portion every 250 ms as one
transaction of SQLite in write-ahead mode with full synchronisation. After a crash or a power loss
the session opens, has no holes inside, and lacks only what came after the last saved portion. A
test kills the recording process and checks this; a real power cut was not tried. If the disk is slow, up to 32 MB wait in memory;
above that new data is not recorded and the session says how many bytes are missing.

**Silence has a limit, and the user sets it.** A TCP peer that lost power gives no error for
minutes, so the program does not rely on the socket state: after 5 s without a byte (the default) it
connects again. Many devices speak rarely or only when asked, so the limit belongs to each
connection and can be switched off. While a command waits for its answer the limit does not count.

**An answer belongs to one command.** Commands go out one at a time. After a timeout the next one is
held back for two seconds or for its own timeout, whichever is longer: either the late answer comes
and is shown as late, or the device has been quiet long enough. When the system does not take the
bytes of a command, the connection is dropped: they could otherwise leave later, before the next
command, and the device would answer the old one first. A command with `{id}` in the line and in the
expected answer needs no such pause.

**The web view only reads.** It has its own threads and sends every viewer the newest state twice a
second. Nothing is queued, so a slow viewer gets fewer states and holds nobody. The server listens
on 127.0.0.1; for the local network it needs a separate choice and an access code of about 40 bits,
with five wrong attempts a minute for everybody together. Requests with a foreign name in `Host` or
a foreign `Origin` are refused, because a web site could otherwise read the page through the browser
of the user.

**A damaged recording is not a short one.** Every read of the file tells an error from the end of
the data. An export stops at the damage, says so, and puts "(partial)" into the name of the file; a
replay ends with the reason.

**Time.** Intervals come from a steady clock. Wall time is only shown to people.

**Threads.** Receiving and decoding run in one thread, writing to the disk in another, the web view
in its own ones, drawing in the window thread. The window takes a copy of what it needs a few times
a second, so a fast device does not slow it down, and a slow window does not lose data. All shared
data has a size limit.

## Limits by design

- The recording file holds everything until the user deletes it; the program does not clean it up.
- One packet type per description. No bit fields and no arrays.
- Numbers are shown as `double`: a 64-bit counter above 2^53 is rounded on the screen.
- "Sent" means that the operating system took all bytes. Only an answer proves that the device got
  them.
