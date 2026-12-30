# PrismNet performance

## Size (1.0.16, 2026-11-05)

Two figures get mixed up: what the stack takes on disk, and what it takes in
memory while it runs (its code plus the packet buffers it allocates at start).

| | On disk | Running, idle |
|---|---:|---:|
| PrismNet, standard core + `bsdsocket.library` | 184 224 + 18 876 = **203 KB** | **340 KB** |
| PrismNet, small core + `bsdsocket.library` | 136 948 + 18 876 = **156 KB** | **243 KB** |
| Roadshow 1.14 (`bsdsocket.library` holds the whole stack) | **273 KB** | **452 KB** |

Running = fast RAM by `Avail FLUSH` before and after the stack comes up (DHCP on
slirp), all three in one boot of the `PrismNet test` machine on 2026-11-05
(`t-mem`): the program, its process, the library and the buffers allocated at
start. `PrismNet STATUS` reports less (178 KB for the small core) because it
counts the core alone. Roadshow keeps 34 KB after `NetShutdown`. Both stacks ship ping, traceroute and the like as separate programs,
so the rows compare like with like. Of the standard core's 167 KB of code, lwIP
2.2.1 (unmodified) is 95 KB - TCP alone 28 KB, mDNS 14 KB, DHCP 9 KB, IP
fragmentation 4 KB, plus SNTP, IGMP and ACD - our own code 60 KB (core.c 26 KB,
csock.c 12 KB, config 6 KB, sanaif 5 KB, resolver, SLIP, NetBIOS-NS) and the
libnix runtime 11 KB (mostly `vfprintf`). The core is built `-O2` for speed (+17 KB,
see below); the small core leaves the optional services out.

Measured 2026-10-16 on the WinUAE config `PrismNet test` (68030, `cpu_speed=real`,
NE2000 PCMCIA on slirp via `cnet.device`), against `tools/bench/benchserver.py` on the
host (10.0.2.2:8080/8081). Same machine, same driver, same server for all three stacks.

    httpbench 10.0.2.2 PORT=8080 PATH=/4m COUNT=3 CONNECTS=100 UPLOAD=2048
    httpbench 10.0.2.2 PORT=8080 PATH=/4m COUNT=2 BUFSIZE=4096
    ping 10.0.2.2 COUNT=10
    httpbench 10.0.2.2 PORT=8080 COUNT=0 CALLS=2000      (per-call cost)

Single runs scatter by ±5 % between emulator boots (a boot tends to be "fast" or
"slow" throughout), so the table gives the **median** of all runs: 10 for 0.4 before,
14 for after, 6 for Roadshow 1.14.

| Metric                    | PrismNet 0.4 before | PrismNet after | Roadshow 1.14 |
|---------------------------|--------------------:|---------------:|--------------:|
| Download, 16 KB buffer    |          601 KB/s   |   **650 KB/s** |     587 KB/s  |
| Download, 4 KB buffer     |          554 KB/s   |   **640 KB/s** |     610 KB/s  |
| Connections/s             |              68     |       77.5     |    **80**     |
| Upload                    |          732 KB/s   |   **844 KB/s** |     788 KB/s  |
| Ping RTT                  |          4.3 ms     |     **2.2 ms** |     2.6 ms    |
| Numeric gethostbyname     |          3.5 ms     |     **0.4 ms** |     0.6 ms    |
| One library call (getsockopt) |       814 µs    |       292 µs   |   **~130 µs** |
| Memory used by the running core | 504 KB        |       547 KB   |       -       |

## Real hardware (2026-10-16)

**A2000**, 68030, X-Surf (first generation, `x-surf.device` 1.16), 100 Mbit LAN,
against `benchserver.py` on a PC. Roadshow 4.364 measured on the same machine the
same evening.

| Metric                  | PrismNet before | PrismNet now | Roadshow 4.364 |
|-------------------------|----------------:|-------------:|---------------:|
| Download, 16 KB buffer  |      675 KB/s   |   **845 KB/s** |   880 KB/s   |
| Download, 4 KB buffer   |      640 KB/s   |     670 KB/s |        -       |
| Upload                  |      720 KB/s   |   **719 KB/s** |   640 KB/s   |
| Connections/s           |        122      |    **127**   |      124       |
| Ping to the router      |       3.8 ms    |   **3.2 ms** |     3.5 ms     |
| One library call        |      322 µs     |      322 µs  |   **131 µs**   |
| bsdtest                 |       58/58     |      58/58   |      55/58     |

The profiling build showed where a received frame's time went: lwIP input about
0.8 ms, the checksum 0.33 ms at only 4.5 MB/s, and an ACK for every 1.3 frames at
**0.7 ms each** inside `x-surf.device`. What helped, in order:

1. **Longword-aligned packets** (`ETH_PAD_SIZE 2`, `LINK_ROOM` in `port/sanaif.c`).
   With the 14-byte Ethernet header first, every IP header, TCP header and payload
   sat two bytes off a longword, and a 68020/030 needs two bus cycles for each such
   longword - in the checksum, in lwIP's header reads, in the copy to the program.
2. **Fewer ACKs on Ethernet**: every 8 full segments instead of 2 (`PN_ACK_EVERY`,
   `tcp_ack()` in `tcp_priv.h`), but at once for a segment with PSH. Serial links
   keep lwIP's 2. That PSH rule is not enough for a sender that sets PSH only at
   the end of a buffer and opens with a window of one or two segments: QEMU's
   libslirp does both, and a QEMU user measured about 0.7 s lost at the start of
   every download (2026-12) while the sender waited for lwIP's 250 ms delayed-ACK
   timer. Since then the core also acknowledges at once when a connection has an
   ACK on hold and nothing new has arrived on it for 20 ms (`quick_ack()` in
   `core/core.c`): a sender that has stopped is waiting for us, a stream that is
   still coming never trips it. WinUAE's older slirp sets PSH on most segments,
   so the stall does not show there and the change measured neutral in WinUAE
   (64 KB: 348 -> 393 KB/s, 4 MB: 615 -> 623 KB/s, both within scatter); it waits
   for a retest in QEMU.
3. **A 24-segment receive window with 32 driver reads queued** (was 8 and 8). A
   bigger window with too few reads made the driver drop bursts (290-460 KB/s);
   the read count alone changed nothing.
4. **A per-connection window limit for serial links** (`PN_SET_WND`, 8 segments).
   On the CD32 behind an ESP SLIP bridge, a 24-segment window let aminet's server
   overrun the bridge: the download took 26 s instead of 18 s.

Tried and dropped: delaying window updates to half the window (the sender stalls,
470 KB/s) and windows of 32+ segments (no gain over 24). Skipping the TCP checksum
on receive gains another ~5%, but stays on.

Memory: the running core grew from ~583 KB to ~646 KB (96 pool pbufs instead of 64).

**CD32** over SLIP (Rhialto `slip.device`, 115200 baud, ESP bridge): sending 160 KB
takes 15 s (Roadshow 16 s), receiving 277 KB 43 s (Roadshow 38 s). The serial port
itself is the limit there.

## Memory: run-time allocation (2026-10-17)

lwIP's heap and pools used to be static arrays (298 KB of BSS); they are now
allocated on demand within a budget (port/pnmem.c, per-size free lists so
packet buffers are reused). Emulated A1200/030, slirp, host bench server,
`httpbench PATH=/4m COUNT=3 UPLOAD=2048` and `CALLS=2000`:

| core | idle memory | download | upload | per call |
|---|---|---|---|---|
| standard, static buffers | 502 KB | 652 KB/s | 820 KB/s | 312 us |
| standard, run-time | ~290 KB | 642 KB/s | 800 KB/s | 308 us |
| small, static buffers | 218 KB | 597 KB/s | 786 KB/s | 321 us |
| small, run-time | ~175 KB | 603 KB/s | 762 KB/s | 318 us |

The differences are within run-to-run noise. On a stock 2 MB chip-only A1200
the small core now starts and passes bsdtest with 135 KB of the machine free.

## What changed, and what each bought

Measured with the profiling build (`make PROFILE=1`, see below) unless noted.

1. **Numeric host names resolved in the library** (`numeric_host()` in
   `lib/bsdsocket.c`): `gethostbyname("10.0.2.2")` no longer goes to the core,
   whose hosts-file lookup (open, 16 KB read, parse) cost 3 ms. 3.2 → 0.4 ms.
   `getaddrinfo()` already did this.
2. **Clock read once per wakeup** (`port/pnsys.c`). `sys_now()` used to read the
   E-clock (CIA access under Disable) and do a 64-bit soft divide on every call,
   and lwIP calls it many times per pass: ~190 µs per loop pass. Now the first
   `sys_now()` after a `Wait()` reads the clock, the rest of the pass reuses it,
   and the tick-to-ms conversion uses a reciprocal instead of a divide.
3. **Wakeup timer re-armed only when needed.** The loop aborted and re-sent its
   timer.device request on every pass. Now it re-arms only after the timer fired,
   when a request got a deadline, or when the timer isn't pending. Every lwIP
   timeout is at least 250 ms ahead and the timer never sleeps longer than that,
   so the timer always wakes the loop in time. A pass for a bare client request
   now does no time keeping at all; lwIP timeouts are only checked when the timer
   has fired. Together with 2: ping 4.3 → 3.1 ms, one call 381 → 302 µs.
4. **Core's port cached in the library.** `FindPort()` (a string compare per
   public port) ran on every call. The core's own `OpenLibrary()` now registers its
   port in the master base and its `CloseLibrary()` (under Forbid, right after
   `RemPort`) clears it. SANA-II port polled only when its signal arrived.
5. **68000 asm checksum** (`port/chksum.S`, `LWIP_CHKSUM`): 32 bytes per pass with
   `addx.l`, odd start/length handled like lwIP's own. Tested against lwIP's C
   routine on 1908 buffers (all offsets 0-3, lengths 0-3000, carry-heavy patterns).
6. **Core built `-O2`** (was `-Os`; libraries and tools stay `-Os`). +17 KB.
7. **TCP window 4 → 8 MSS, pbuf pool 48 → 64.** The biggest single step for
   downloads with small read buffers: the per-call cost is paid less often when
   each `recv()` finds more data. 4 KB-buffer download 595 → 659 KB/s, connections
   73 → 84/s in the same session. A slow reader could now pin more pool pbufs
   (which are also the SANA-II receive buffers), so when fewer than 16 pool pbufs
   are free, newly received TCP data is copied to heap pbufs (`keep_rx()` in
   `core/csock.c`; tested by forcing it on for every segment).
8. **68020 build** (`make core020`, `out/020/PrismNet`): measured no faster than the
   68000 build on the emulated 68030 (619 / 612 KB/s, 71 conn/s, 870 KB/s up). The
   core is no longer the bottleneck there, so it is not shipped.

### Direct calls (2026-10-17)

A library call used to be a message round trip to the core task: PutMsg,
switch to the core, one loop pass, ReplyMsg, switch back, about 290-316 µs.
Socket calls now run the core's request handler in the caller's own task
(struct PnDirect in pnmsg.h): the core holds a public semaphore whenever it
is not asleep, the library takes it, runs the handler on a private 6 KB stack,
and lets go. A request that has to wait still goes onto the core's pending
list and is answered by message. Same session, emulated A1200/030, slirp,
`httpbench CALLS=2000` and `PATH=/4m COUNT=2 CONNECTS=100 UPLOAD=2048`:

| | messages | direct calls |
|---|---|---|
| per call (getsockopt / idle recv) | 316 µs | 101-104 µs |
| connections/s | 73.2 | 80.5 |
| download | 601 KB/s | 607 KB/s |
| upload | 794 KB/s | 797 KB/s |

A call that only reads state, or finds nothing to do (a recv that would
block), skips the rest of a loop pass (pending requests, socket events); that
took the per-call figure from 129 to about 102 µs.

## A4000 and A2000 on 0.6 (2026-10-19)

Against `benchserver.py` on a PC over 1 Gbit LAN, and AmiSpeedTest 0.8 (Speedtest.net,
the nearest servers, 15-31 ms away; the PC itself gets 900 Mbit/s there, so the Amiga
is the limit).

| Machine, card | Download | Upload | Conn/s | Call | AmiSpeedTest down / up |
|---|---:|---:|---:|---:|---:|
| A4000, 68060, ZZ9000Net (100 Mbit) | 1750 KB/s | 950 KB/s | 60 | 14 us | 12.6 / 7.8 Mbit/s |
| A2000, 68030, X-Surf (10 Mbit) | 832 KB/s | 686 KB/s | 126 | 102 us | 6.8 / 5.6 Mbit/s |

The A2000 is where it was on 0.5 (845 KB/s); a 10 Mbit card can't go much further.

**Send buffer.** `TCP_SND_BUF` was 8 segments. On the A4000, with the receive
window left at 24 segments:

| `PN_SND_MSS` | Download | Upload | AmiSpeedTest up |
|---:|---:|---:|---:|
| 8 (before) | 1710 KB/s | 952 KB/s | 7.7 Mbit/s |
| 16 | 1756 KB/s | 1199 KB/s | 9.7 Mbit/s |
| 24 (**now**) | 1743 KB/s | 1254 KB/s | 10.7 Mbit/s |
| 32 | 1701 KB/s | 1255 KB/s | - |

A bigger receive window (44 segments) **lost** 20 % of download (1378 KB/s) with
either send buffer, so the window stays at 24. The small core keeps 4/6.

**Where the A4000's download time goes** (profiling core, 6 x 4 MB at 1.49 MB/s =
17 s): lwIP input 2.0 s (~240 us a frame), checksums 0.6 s (12.7 MB at 20 MB/s),
each transmit into `ZZ9000Net.device` ~1.45 ms (1851 of them, 2.7 s), the rest of
the main loop under 0.5 s. The core is busy for about 3.3 s of the 17: the stack
waits on the driver for the rest, so the ZZ9000Net path (frames copied over
Zorro III from the card's ARM side) looks like the ceiling, not the stack.
Roadshow on the same machine would settle it; not measured yet.

## Receive queue: O(1) append (2026-11-05, in 1.0.16)

A socket's unread TCP data is a pbuf chain; each delivered segment used to be
added with `pbuf_cat()`, which walks the whole chain to keep every node's
`tot_len` cumulative - 4 % of a download in the A2000 sample above, more the
deeper the queue. Now only the head carries the queue total, a tail pointer
appends in O(1) and the recv path restores the new head's `tot_len` after
`pbuf_free_header()` (`rxq_append` / `rxq_consumed` in `core/csock.c`; lwIP's
copy and free helpers go by each node's `len`, so they never see the interior
values).

Measured on the **A4000** (68060, ZZ9000Net) with the profiling core, 4 x 4 MB
from `benchserver.py` per pass, base and new cores alternated in one Shell
script (A/B/A/B twice), the production core restored after. E-clock ticks of
the lwIP input section per received frame, with the checksum's ticks (the same
work in both) taken out:

| pair | base | new |
|---|---:|---:|
| 1 | 119.2 | 111.1 |
| 2 | 111.9 | 106.1 |
| 3 | 118.2 | 106.2 |
| 4 | 113.3 | 105.4 |

Every new pass is below every base pass: -7 % of the non-checksum input time,
-5 % of input including the checksum (172 -> 164 ticks, about 12 us a frame on
the 060). Download speed 1613 -> 1636 KB/s median, inside the run-to-run noise
on a machine where the driver path is the ceiling. On the emulator (not CPU
bound) throughput was unchanged (607 / 606 KB/s, A/B/A/B in one boot); the gate
passed 7/7.

## Where an A2000's download time goes (2026-10-20, 0.6.5 + xsurfnet 1.2)

A2000, TF536 68030 at 50 MHz, X-Surf with xsurfnet.device 1.2, `httpbench` 4 x 4 MB:
**915 KB/s**, and the CPU is 100 % busy (CPUMeter). Sampled with `pcsample` every 2 ms
(the sampling itself costs about 10 %: 821 KB/s while it runs).

Samples taken while the PrismNet task had been pre-empted:

| Share | Where |
|---:|---|
| 19 % | `pn_chksum` - the TCP checksum of each received segment |
| 18 % | the OS (exec in ROM: messages, signals, Disable/Enable) |
| 17 % | `tcp_input` - spread evenly over its 9 KB, no single hot loop |
| 7 % | the driver's own request handling (and its software interrupt) |
| 6 % | `sanaif_poll` |
| 5 % | `ip4_input` |
| 4 % | `pbuf_cat` - appending a segment to a socket's receive queue walks the chain |
| 3 % each | `pbuf_alloc`, `inet_chksum_pseudo`, `pn_systime`, `pn_mem_malloc` |

The receiving program's task is nearly always either waiting for PrismNet's
semaphore or woken and waiting for the CPU; its own work is a few per cent.

**The checksum is at memory speed.** On the same machine `pn_chksum` sums 15.9 MB/s
of 1460-byte segments in fast RAM (about 92 us a segment); a `movem.l` burst
variant was slower (14.4 MB/s) and was dropped. What is left to gain in the core
is a few per cent per item (the receive queue, the per-frame driver calls, the
clock read), or skipping the receive checksum on Ethernet, which was measured
before at about 5 % and kept on: it is what catches a driver or bus fault.

### The same test with 1.0.26 (2026-12-28)

PrismNet 1.0.26 (checksum during the driver's copy), same A4000, card, script
and PC; the core was swapped in without a restart. AmiNetXDuo's column is the
run of 12-27, not repeated.

| | PrismNet 1.0.24 | PrismNet 1.0.26 | AmiNetXDuo 1.0.0 (68020 build) |
|---|---:|---:|---:|
| LAN download | 2,035 / 2,061 KB/s | 2,071 / 2,099 KB/s | 2,901 / 2,903 KB/s |
| LAN upload | 1,925 / 1,936 KB/s | 1,932 / 1,926 KB/s | 2,104 / 2,034 KB/s |
| AmiSpeedTest download | 17,951 kbit/s | 19,062 kbit/s | 24,044 kbit/s |
| AmiSpeedTest upload | 16,881 kbit/s | 17,124 kbit/s | 18,729 kbit/s |

Download is now 39 % behind on the LAN (was 42 %) and 26 % behind in
AmiSpeedTest (was 34 %); upload is unchanged at 7 to 9 % behind.

## Loopback against AmiNetXDuo (2026-12-27, 1.0.25)

TCP over 127.0.0.1 with bsdsocktest 0.2.3's throughput tests (8 KB calls), both
stacks on the same emulated machines in WinUAE, no network hardware involved:

| Machine | PrismNet 1.0.25 | AmiNetXDuo 1.0.0 (68000 build / 68020 build) |
|---|---:|---:|
| 68030 cycle-exact | 850-866 KB/s | 1520 / 1625 KB/s |
| 68030 JIT | 32-38 MB/s | - / 47-57 MB/s |

A ping over loopback takes PrismNet a third of the time (0.06 against 0.19 ms
under JIT); it idles in 277 KB where theirs takes about 390 KB (68000 build) or
610 KB (68020 build).

Skipping the checksums on the loopback interface (nothing can damage a packet
between the stack and itself) brings PrismNet to **1050 KB/s** (+22 %) on the
cycle-exact machine. The profile of what is left, sampled in the test program's
task (socket calls run the core's code there): about 31 % memory copies (three
per byte: into the send queue, lwIP's copy across the loopback, out to the
program), 20 % lwIP's TCP/IP input and output per 1460-byte segment, 15 %
allocating and freeing a packet buffer and heap blocks per segment, the rest
semaphores, signals and small helpers. No single hot spot is left; the next
steps would be a loopback that hands the pbuf across without copying it, and
fewer allocations per segment. Whether the real-network path differs as much is
not measured yet (same card, both stacks, on a real machine).

## Where an A4000's download time goes, PrismNet and AmiNetXDuo (2026-12-28)

Same machine and method as the comparison above (68060, ZZ9000Net.device 2.4,
`httpbench` 4 x 4 MB from the LAN). `tools/whoran` sampled every 1 ms which task
had the CPU; it costs about 13 % of the speed under both stacks. The CPU is fully
busy under both. Shares are of the time the download ran.

| | PrismNet 1.0.25 | AmiNetXDuo 1.0.0 |
|---|---:|---:|
| Speed, not sampled / sampled | 1,986 / 1,736 KB/s | 2,917 / 2,446 KB/s |
| Driver's task (`ZZ9000NetFramer`) | 46 % | 65 % |
| of that, reading the frame from the card | 28 % | 40 % |
| The stack's own task | 27 % (core) | 11 % (`ZZ9000Net rx`) |
| The downloading program (copy to its buffer) | 18 % | 15 % |
| CPU time per 1,000 KB: driver's task | 262 ms | 266 ms |
| CPU time per 1,000 KB: stack task + program | 262 ms | 107 ms |

The driver costs the same per byte under both and is the largest single item:
one `movem.l` loop that reads the frame from the card. What differs is the
stack's side: PrismNet spends about 2.4 times as much CPU per megabyte.

In the core (27 %): `pn_chksum` 6 %, `tcp_input` 3.7 %, `sanaif_poll` 1.8 %,
woken but not yet running 1.6 %, `ip4_input` 1.3 %, the rest spread over some
forty functions at 0.6 % or less. In the program (18 %): 13 % is exec's
`CopyMem` moving the data to its buffer; the same bytes cost the driver's copy
hook 7.5 %, because there the source is still in the data cache.

Ruled out: the compiler target. A core built with `-m68020` ran 1,982 and
2,052 KB/s against 1,969 and 2,022 KB/s for the 68000 code, alternating.

Not known: how AmiNetXDuo spends less. Its receive checksum does not show up as
a pass of its own (none, or folded into a copy).

## Receive checksum during the copy from the driver (2026-12-28)

The profile above showed 6 % of a download in `pn_chksum`: every received TCP
segment was read twice, once when the driver's copy hook copied it into our
packet buffer and once when lwIP summed it. `copy_to_buff` (port/sanaif.c) now
copies and sums in one pass (`pn_copysum`, port/chksum.S). `rx_done` adds the
pseudo header and, if the result is good, marks the packet
(`PBUF_FLAG_PN_TCPSUM`); lwIP's `tcp_input` skips its own pass for a marked
packet. Anything else takes lwIP's check as before: fragments, IP options,
packets the driver padded or copied in pieces, IPv6, drivers that use the
direct-buffer hook (unless they hand in a sum themselves, see 2026-12-29
below), and every packet whose sum does not come out right.

Real A4000 (68060, ZZ9000Net.device 2.4), `httpbench` 4 x 4 MB, three cores of
the same source swapped live, two rounds:

| Core | Round 1 | Round 2 |
|---|---:|---:|
| as before (`-DPN_NO_RXSUM`) | 1,938 KB/s | 1,935 KB/s |
| sum during the copy | 2,077 KB/s | 2,073 KB/s |
| no TCP check at all (upper bound, test only) | 2,085 KB/s | 2,055 KB/s |

About 7 % faster, and all of what the checksum cost. WinUAE (68030): a test
core that ran both checks marked 5,769 of 6,244 received segments and lwIP's
own sum agreed on every one. Not measured: other machines and drivers.

## The copy into the program's buffer: at the memory's limit (2026-12-28)

After the checksum, the largest item on PrismNet's side of an A4000 download
is the copy of the data from our packet buffers into the program's buffer
(11 to 13 % of the time, exec `CopyMem`, about 16 MB/s). `tools/cpbench`
copies 1,440-byte pieces from a 512 KB area into a 16 KB buffer, as a
download does, on the same machine (68060, memory of the TF4060):

| Copy | Speed |
|---|---:|
| exec `CopyMem`, longword aligned | 17,900 KB/s |
| exec `CopyMem`, destination on an odd word | 15,400 KB/s |
| own longword loop | 18,100 KB/s |
| `MOVE16`, both ends on 16-byte boundaries | 23,800 KB/s |

So `CopyMem` is already as fast as a plain loop can be here: the copy waits
for memory, not for instructions. `MOVE16` is a third faster, but needs source
and destination 16 bytes apart in step. A TCP segment is 1,460 bytes, so the
place in the program's buffer moves on by 4 bytes modulo 16 with every
segment: at best one segment in four qualifies, which is under 1 % of a
download. Not done.

## Per-packet work in the core: receive buffers reused (2026-12-29)

What is left of the core's share of a download has no hot spot. On the A4000
sample of 12-28 the largest function is `tcp_input` at 3 % of the time, spread
evenly over its 9 KB; some forty more take 0.6 % or less each. A profiling
core on an A2000 (68030 at 50 MHz, X-Surf, xsurfnet.device 1.2) handled 4.6
frames per pass of the main loop, so what the loop does once per pass does not
count; what is done once per frame does.

`pcsample` on that A2000 with 1.0.27, two 4 MB downloads, CPU time of the core's
task and the program's task together (time spent ready but not running left
out):

| Share | Where |
|---:|---|
| 17 % | exec `CopyMem`, the data into the program's buffer |
| 14 % | `pn_chksum`: xsurfnet reads each frame straight into our buffer (direct-buffer hook), so the sum cannot be taken during a copy as in 1.0.26 |
| 12 % | `tcp_input` |
| 10 % | allocating and freeing one packet buffer per frame (`pbuf_alloc`, `memp_malloc`, `mem_malloc`, `pn_mem_malloc` and the four on the way back) |
| 4 % each | `ip4_input`, `sanaif_poll` |

The buffer item is ours. The program's `recv` freed one pool pbuf per segment
and the core allocated one for the next driver read, each through four layers.
Consumed receive buffers now go on a list in `port/sanaif.c`
(`sanaif_rx_recycle`, up to 24, 6 in the small core) and `queue_read` takes
them from there. They are given back when the pool runs short, when memory is
trimmed, and on the first timed pass with no traffic, so an idle stack holds
what it held before. The core grows by 616 bytes.

A2000, base and new core alternated three times in one script, 4 x 4 MB each.
In 6 of the 24 downloads, 3 base and 3 new, about 0.7 s went missing (765 to
800 KB/s); those are left out here. They are not the Amiga's: the test PC's
network stalls for about half a second once a minute (pings from it to the
router, the A2000 and the A4000 are all 420 to 640 ms late in the same second),
and a download that starts in that moment waits for its first packets. Windows
counts no retransmission in them, xsurfnet no lost frame:

| Core | Downloads | Range | Median |
|---|---:|---:|---:|
| 1.0.27 | 9 | 887 to 918 KB/s | 909 KB/s |
| buffers reused | 9 | 920 to 936 KB/s | 928 KB/s |

About 2 % faster; every run of the new core is above every run of the old one.
The gate passed 11 of 11.

A4000 (68060, ZZ9000Net) later the same day, same script with 4 x 16 MB, no
slow downloads:

| Core | Downloads | Range | Median |
|---|---:|---:|---:|
| 1.0.27 | 12 | 2288 to 2329 KB/s | 2314 KB/s |
| buffers reused | 12 | 2344 to 2392 KB/s | 2376 KB/s |

About 2.7 % faster, again every new run above every old one. Not measured: the
small and the IPv6 core (built only).

The larger item on this machine, the checksum pass for drivers that use the
direct-buffer hook, is the next section.

## Receive checksum taken by the driver while it reads the card (2026-12-29)

The item left over above. xsurfnet.device reads a frame from the X-Surf
straight into our packet buffer (`S2_DMACopyToBuff32`), so there is no copy
of ours to fold the sum into, and `pn_chksum` read every segment again: 14 %
of the stack's CPU time in a download on the A2000.

The driver now sums the frame in the loop that reads it from the card and
hands us the result. The interface is a buffer-management tag of our own,
`S2_PN_RxSum` (port/include/prismnet/sana2defs.h): its function takes the
request's cookie, the 16-bit one's complement sum of the packet data (the part
after the Ethernet header) and its length, and the driver calls it after a
direct-buffer read. `rx_sum` in port/sanaif.c stores the two values where
`copy_to_buff` stores its own, so `rx_tcpsum` and lwIP are unchanged. A driver
that does not know the tag ignores it; a stack that does not pass it gets
xsurfnet's old read loop. xsurfnet.device 1.3 (branch `feature/rxsum` there)
has the driver's side: `xs_readsum` in dev/readsum.S, one `addx.l` per long
word read.

**What the sum costs in the read loop.** `xssum` (XSurfNet, tools/) on the
A2000 (68030 at 50 MHz), with the stack stopped, 2,048 frames of 1,460 bytes
from the card into fast memory, three rounds within 1 us of each other:

| | per frame |
|---|---:|
| read (the 1.2 loop) | 525 us |
| read and sum in one pass | 533 us |
| read, then sum the buffer (what the stack did) | 609 us |

So the sum costs 8 us where the separate pass cost 84 us. The same tool read
every length from 1 to 1,514 bytes: all sums right, nothing written past the
end of the buffer.

**Download.** Same A2000, `httpbench` 4 x 4 MB from the LAN. Old pair
(xsurfnet 1.2 with the core of the section above) and new pair (xsurfnet 1.3
with this core) alternated three times in one script, the driver flushed from
memory and the stack restarted for each, and the whole script run twice: 24
downloads each.

| Pair | Median of all 24 | Downloads at full speed | Their range | Their median |
|---|---:|---:|---:|---:|
| xsurfnet 1.2, core as above | 917 KB/s | 17 | 900 to 925 KB/s | 918 KB/s |
| xsurfnet 1.3, sum from the driver | 935 KB/s | 22 | 896 to 948 KB/s | 935 KB/s |

About 2 % faster. The lost time of the section above showed again: 7 of the
old pair's downloads took 0.7 s longer (790 to 798 KB/s), 2 of the new pair's
took 0.3 and 0.5 s longer (870 and 841 KB/s). Counting everything, the old
pair moved its 96 MB at 878 KB/s and the new pair at 923 KB/s. That lost
time is the test PC's network (see the section above), so it says nothing
about either pair: the medians are the comparison. One thing in these runs
does not fit that explanation yet: the idle counter below found only 0.12 to
0.16 s of idle CPU in each of the old pair's rounds, all three of which had
one download 0.7 s late.

The gain is less than the 76 us a frame the read loop saves would give (about
5 % of the 1.55 ms a frame takes). `idlecnt` showed the CPU 98 to 99 % busy
during the downloads under both pairs, so the processor is the limit; why the
rest of the saving does not show as speed was not examined.

**The sums agree.** A test core (`make rxsumtest`) compared every sum the
driver handed in with its own `pn_chksum` pass over the same bytes and marked
no packet, so that lwIP checked every segment too. Two runs of 4 x 4 MB on the
A2000: 11,603 and 11,713 sums handed in, every one the same as our own, none
different; 11,498 and 11,496 of them complete TCP segments that the normal core
would have marked; no TCP checksum error from lwIP.

The gate passed 11 of 11 with this core (WinUAE, cnet.device: the copy path;
WinUAE's X-Surf passes 16-bit data byte-swapped, so the driver does not use
direct buffers there and the new path runs on real hardware only). The core
grows by 24 bytes, the driver by 532. Not measured: the small and the IPv6
core (the same code, not built here), an X-Surf in another machine, IP
fragments and packets with IP options beyond what the 4 x 4 MB runs happened
to carry (those are never marked and take lwIP's check).

## A4000 on ZZ9000 3.0.0-rc3: where the time goes now, and a driver that reads into our buffer (2026-12-29)

Same machine after the card went to firmware and drivers 3.0.0-rc3
(ZZ9000Net.device 2.6). rc3 itself changed nothing for a download: 2357, 2357
and 2361 KB/s before, 2377 and 2336 KB/s after (4 x 16 MB, 1.0.27). Neither
does the card's new bus level (`zorro3_write`): safe, fast and fastest all
gave 2330 to 2358 KB/s.

`whoran` over 8 s in the middle of a download with the core of `main`
(receive buffers reused, sum during the copy):

| Share | Where |
|---:|---|
| 55 % | the driver's task `ZZ9000NetFramer` |
| 35 % | of that: the driver reads the frame from the card into its own buffer |
| 10 % | of that: `pn_copysum`, our hook copies it from there into the packet buffer |
| 22 % | the core: `tcp_input` 4.5 %, `sanaif_poll` 2.6 %, `ip4_input` 1.2 %, nothing else above 1 % |
| 14 % | the program: 9 % is the copy into its buffer |
| 4 % | `PrismD` (PrismRTG's task; 1.5 % on the idle machine) |

So every byte is copied three times, and the core's own work has no item
left that is worth a round of its own.

**Test: the driver reads straight into our buffer.** ZZ9000Net stages each
frame in a buffer of its own because a stack's copy hook may read the card
badly. PrismNet offers SANA-II's direct buffer (`S2_DMACopyToBuff32`), which
ZZ9000Net does not use. A test build of the rc3 driver (patch in
`dist/upstream/zz9000net-direct-rx.patch` is the same change on their master with host tests, `zz9000net-direct-rx-proposal.md` the text; not sent anywhere) asks for
that buffer when a frame has one reader that is not raw, reads the packet
from the card into it in aligned long words, sums it in the same loop and
hands the sum in through `S2_PN_RxSum`. It grows by 496 bytes.

`make rxsumtest` core on that driver, 2 x 16 MB down and 4 MB up: 24,788 sums
handed in, every one the same as our own pass, 22,998 good TCP segments, no
checksum error from lwIP.

Stock and test driver alternated three times in one script, core of `main`,
4 x 16 MB each (KB/s):

| Driver | Downloads | Median |
|---|---|---:|
| rc3 as released | 2387 2364 2377 2248, 2363 2340 2357 2371, 2371 2380 2370 2369 | 2370 |
| test, direct buffer | 2471 2461 2457 2452, 2444 2453 2467 2450, 2467 2475 2392 1830 | 2455 |

About 3.6 % faster, not the 10 % the removed copy took. The likely reason,
not measured: the staging buffer is always in the data cache, a packet buffer
never is, so the cost of writing cold memory moved from our copy into the
driver's read. The two slow downloads (2248, 1830) look like the test PC's
network stalls described above. Upload is the same under both (1976 to
2008 KB/s). Not tested: more than one reader of a frame, raw readers, other
stacks, anything but downloads and one upload.

**The same change on their master (2026-12-29, evening).** The driver built
from the proposal commit (their master 59ce695 plus the change, 10,080 bytes
against 9,380) ran on the A4000 from RAM:. `make rxsumtest` core, 2 x 16 MB
down and 8 MB up: 26,213 sums handed in, every one the same, 23,015 good TCP
segments, no lwIP error. Master and changed build alternated three times,
core of `main`, 4 x 16 MB each (KB/s):

| Driver | Downloads | Median |
|---|---|---:|
| master 59ce695 | 2388 2387 2399 2383, 2405 2397 2387 2406, 2371 2390 2389 2390 | 2389 |
| master with the change | 2501 2409 2484 2467, 2494 2519 2432 2487, 2495 2487 2485 2505 | 2487 |

About 4.1 % faster; upload the same (1971 to 2032 KB/s). The card ran rc3
firmware. Sent as BlitterStudio/zz9000-drivers pull request 342.

**After the maintainer's review (2026-12-30).** The driver now sets
`ios2_DataLength` before it asks for our buffer, and copies without summing
for a stack that does not pass `S2_PN_RxSum`. `make rxsumtest` counts the
three hooks apart (`PrismNet LOG`); `-DPN_NO_DRVSUM` builds a core that does
not offer `S2_PN_RxSum`, for measuring only. On the A4000, 2 x 16 MB down and
8 MB up: copy hook 0 calls, direct buffer 26,264, driver sum 26,264; 26,221
sums compared, none different. A counting build of the driver: 26,264 frames
into our buffer, 0 staged, all 26,264 in the OFFSET2 layout.

Three builds alternated three times, 4 x 16 MB each (KB/s):

| Driver, core | Downloads | Median |
|---|---|---:|
| master, `main` | 2387 2367 2358 2366, 2360 2345 2367 2338, 2376 2394 2386 2377 | 2367 |
| changed, `PN_NO_DRVSUM` (direct buffer only) | 2308 2303 2221 2297, 2315 2303 2301 2292, 2291 2325 2314 2300 | 2302 |
| changed, `main` (direct buffer and sum) | 2473 2449 2479 2467, 2461 2444 2457 2460, 2454 2441 2320 2487 | 2458 |

The direct buffer without the driver's sum is 2.7 % slower than the stock
driver: our copy hook sums while it copies, and without it lwIP makes its own
pass for the TCP checksum. With the sum it is 3.8 % faster. So a driver that
fills our buffer has to hand in the sum too, or we should not offer it the
buffer.

## No direct buffer for a driver that hands in no sum (2026-12-30)

A driver that fills our receive buffer itself (`S2_DMACopyToBuff32`) but does
not hand in the sum (`S2_PN_RxSum`) takes away the copy hook, which sums while
it copies, and leaves a second pass over every TCP packet. `rx_done()` now
notices the first such packet (a mark `dma_to_buff` leaves in front of the
buffer, and no sum) and the interface stops offering its buffers; the driver
then calls `S2_CopyToBuff` as before. One log line says so. A driver that does
hand in the sum is not affected. Standard core 189,272 -> 189,292 bytes.

A4000 (68060, ZZ9000Net 2.7 from BlitterStudio master a133b37, firmware
3.0.0-rc3), test cores that leave the `S2_PN_RxSum` tag out, so the driver
cannot hand in a sum:

- Counts, two 16 MB downloads and an 8 MB upload: with the tag, copy hook 0,
  direct buffer 26,160, driver sum 26,160. Without the tag, copy hook 26,139,
  direct buffer 27 (the reads already queued when the first packet came back),
  driver sum 0. 0 different sums and 0 lwIP errors in both.
- Speed, three rounds of four 16 MB downloads, cores alternated in one script
  (KB/s):

| | Downloads | Median |
|---|---|---:|
| no sum from the driver, before | 2338 2312 2332 2315, 2311 2324 2309 2331, 2296 2328 2313 2321 | 2318 |
| no sum from the driver, now | 2388 2377 2381 2361, 2375 2376 2364 2388, 2364 2386 2370 2362 | 2376 |
| standard core (driver sums) | 2494 2506 2491 2518, 2017 2509 2492 2493, 2335 2254 2489 2513 | 2492 |

2.5 % faster for such a driver. The three low figures in the last row are
from harness commands I sent during those downloads. Uploads 1995 to 2030 KB/s
in all. Not tested with a real driver of that kind: none is known here, the
case was made by leaving out the tag.

## Tools

- `httpbench ... CALLS=n`: n× `getsockopt(SO_TYPE)` and n× `recv(MSG_DONTWAIT)` on
  an idle UDP socket, the per-call cost of any stack.
- `make PROFILE=1`: the core logs E-clock ticks per main-loop section every 16384
  passes (`PrismNet LOG`), and the first `LOG` request also logs pbuf pool use,
  queued SANA-II reads, every TCP pcb's window state and every pending request.
  The profiling marks themselves cost ~26 ticks (~37 µs) each.
- `make prof-tools`: `out/pcsample` and `out/PrismNet.sym` (an unstripped core with
  the same code as `out/PrismNet`). `pcsample TASK TASK2 SECONDS=n US=2000 TO=file`
  (TASK2 may be a name prefix ending in `*`, written `**` inside quotes) records the
  saved context of each watched task whenever it has just been pre-empted;
  `MSYS_NO_PATHCONV=1 python tools/pcsample.py file out/PrismNet.sym CODEBASE CODESIZE`
  maps the PCs onto functions (CODEBASE/CODESIZE from NetHarness `TASKS`). It records
  64 longwords and finds each task's PC by itself: a task that has used the FPU
  has its FPU state saved before the PC. Code outside
  the core shows up as addresses; NetHarness `DISASM`/`PEEK` tell what they are.
- `tools/cpbench.c` (built by hand, link with `-lm`): lists the memory areas and times copies of
  packet-sized pieces with `CopyMem`, a longword loop and `MOVE16`.
- `tools/idlecnt.c` (built by hand): `idlecnt COMMAND` runs the command with a counting
  loop at priority -20 beside it and prints how much of the time the CPU was busy.
- `make rxsumtest`: `out/rxt/PrismNet` compares every receive sum handed in by a driver
  or taken by the copy hook with its own pass and lets lwIP check every segment;
  `PrismNet LOG` shows the counts.
- `tools/whoran.c` (built by hand): `whoran SECONDS=n US=1000 TO=file` records which task
  had the CPU and its PC, under any stack.
- `make diag`: `out/diag/PrismNet` publishes its loop state in a public port
  `PrismNet.diag`; `out/diag/pndiag` reads it **without** messaging the core (so it
  can't wake a core that has lost a wakeup). Run it from a background loop.

## Known issue: cnet.device stops answering (WinUAE NE2000)

In heavy test sessions (`t-bench`, `t-regress`) the emulated NE2000/`cnet.device`
occasionally stops completing I/O: every write stays with the driver, received
counters freeze, the core keeps running (TCP retries, `tx dropped` climbs). Seen
in 8 of about 45 heavy sessions with the new code, and in none of 8 with 0.4 or
2 with Roadshow, mostly in the first minute after boot. Our use of the
driver did not change (same requests, same hooks); only timing did. The likely
cause is a lost PCMCIA interrupt in the driver, which more back-to-back I/O hits
more often. Not root-caused.

`sanaif_watchdog()` (called on timer passes) treats a write held for 2 s as a
stall: it aborts all I/O, collects what comes back within 1 s (the rest is marked
lost and never reused), sends `S2_OFFLINE` + `S2_ONLINE` and requeues the reads,
logging `eth0: cnet.device stopped answering, restarted it`. The limit doubles
after each reset (up to 64 s) and returns to 2 s when a write completes. The reset
path is tested by forcing it every ~5 s during downloads, connects and uploads
(`-DSANAIF_TEST_RESET=20`): all transfers complete. Whether it revives a genuinely
stuck `cnet.device` has not been observed yet.

## A4000 against AmiNetXDuo, same machine (2026-12-27)

A4000, 68060, ZZ9000Net.device 2.4, Kickstart 3.2.3. The same script ran under
each stack after a fresh boot: `httpbench` against the PC on the LAN (4 MB,
8 downloads and 2 uploads) and AmiSpeedTest 0.8.

| | PrismNet 1.0.24 | AmiNetXDuo 1.0.0 (68020 build) |
|---|---:|---:|
| LAN download | 2,035 / 2,061 KB/s | 2,901 / 2,903 KB/s |
| LAN upload | 1,925 / 1,936 KB/s | 2,104 / 2,034 KB/s |
| AmiSpeedTest download | 17,951 kbit/s | 24,044 kbit/s |
| AmiSpeedTest upload | 16,881 kbit/s | 18,729 kbit/s |

Download is 42 % behind, upload 7 %. No profile was taken in this run, so
where the download time goes on this card is not known yet; the October
profile above is the last one.
