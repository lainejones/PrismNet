# About

## Licence

PrismNet is free software: you can redistribute it and/or modify it under
the terms of the GNU General Public License, version 3 (GPL-3.0-only). It
comes with no warranty. The full text is in `Docs/LICENSE` in the archive.

lwIP, the networking core inside PrismNet, is under the BSD licence: see
`Docs/lwIP-COPYING`.

## Credits

- **PrismNet**: Laine Jones.
- **lwIP**: Adam Dunkels, Swedish Institute of Computer Science, and the
  lwIP contributors.
- The SMB and NFS clients are written from the public specifications
  (Microsoft's MS-SMB2 and MS-NLMP, RFC 1813 for NFS version 3).

## History

- **1.0.30** (2026-12-30): Fixed: on OS 3.1 the `Info` command without a
  name stopped with "Program failed (error #80000005)" while a network share
  was mounted that had not connected yet. The share reported a size of 0
  blocks until its first use, and that `Info` divides by the size. OS 3.2
  was not affected.
- **1.0.29** (2026-12-30): A network driver may read a packet straight into
  PrismNet's buffer. If such a driver does not also hand in the checksum,
  PrismNet now stops offering its buffer to it and the driver copies the
  packet as before, because PrismNet adds up the checksum during that copy
  (about 2.5 % faster for such a driver on an Amiga 4000). ZZ9000Net.device
  2.7 and xsurfnet.device 1.3 hand in the checksum and are not affected.
- **1.0.28** (2026-12-29): Downloads are a little faster. A receive buffer
  that a program has read is kept and handed to the driver for its next
  packet, without going through the memory allocator (about 2 % on an
  Amiga 2000 with an X-Surf, about 2.7 % on an Amiga 4000 with a ZZ9000).
  A driver can hand in the checksum of a packet it has added up while
  reading it from the card, and PrismNet then skips its own pass over the
  data: xsurfnet.device 1.3 does (about 2 % more on the Amiga 2000). Other
  drivers work as before.
- **1.0.27** (2026-12-28): The lwIP inside PrismNet is brought up from
  version 2.2.1 to its current development state, with the fixes its
  authors made since: stricter length checks on received IPv4, IPv6, ARP
  and DHCP packets, sequence number checks on a connection that is being
  set up, a correction for data outside the receive window, and for IPv6
  the router's options are all read, not only the first.
- **1.0.26** (2026-12-28): A connection over a link with a small MTU (SLIP,
  PPP, a VPN) could stall for good while sending: when the other side's
  connection request arrived twice, PrismNet took its segment size and sent
  packets too large for the link. Downloads are faster where the driver
  copies packets (about 7 % on an Amiga 4000 with a ZZ9000): the checksum is
  taken during that copy. New: a second core with IPv6 (`Tools/IPv6`), which
  the installer offers at Intermediate and Expert level.
- **1.0.25** (2026-12-27): Urgent data: `send()` with `MSG_OOB` now sets
  TCP's urgent flag, and urgent data that arrives shows in `WaitSelect`'s
  exception set and as an `FD_OOB` socket event until it is read. Found with
  the independent bsdsocktest suite, which PrismNet now passes but for the
  parts that need a "networks" database.
- **1.0.24** (2026-12-24): Downloads from a server that sends a few segments
  and then waits for an acknowledgement, such as QEMU's built-in network or
  an old server, no longer lose a few tenths of a second at the start:
  PrismNet acknowledges at once when the sender has stopped. Thanks to the
  QEMU user who measured it.
- **1.0.23** (2026-12-23): New network tools: `wget` (http, and https with
  AmiSSL 5), `ftp`, `rsh`, `Online` and `Offline`. The installer asks before
  it replaces another program of the same name.
- **1.0.22** (2026-12-17): The installer says more clearly when it can't
  tell whether a driver is a SANA-II network driver, and why (thanks to
  fboldog).
- **1.0.21** (2026-12-17): A network driver that isn't ready when PrismNet
  starts, such as a USB WiFi adapter's, no longer leaves its interface out
  until the next restart. PrismNet waits for the driver and brings the
  interface up by itself; `PrismNet STATUS` shows what it is waiting for.
- **1.0.20** (2026-12-16): An Amiga whose network comes up after PrismNet,
  such as WiFi that is still connecting or a cable plugged in later, gets
  its address by DHCP sooner. PrismNet waited longer after each unanswered
  request, up to a minute; it now asks again every 8 seconds at most.
- **1.0.19** (2026-12-15): Two connections on the same network, such as a
  network card and a USB WiFi adapter: PrismNet sent all local traffic
  through the one that came up last, even when that was the slow one. It
  now uses the one with the default route. Programs using the other card's
  address could not send UDP, and the Amiga could not reach that address
  itself; both work now. The installer also offers network drivers that
  are already loaded, such as one a card brings in its boot ROM, and
  checks that the driver you choose is a network driver (by fboldog, with
  the new command `S2Devs`).
- **1.0.18** (2026-11-13): The installer works on a fresh AmigaOS. A new
  install has no DEVS:Networks and no network driver, and the installer
  stopped there; it now creates DEVS:Networks and, when no driver is in
  it, offers to copy one in from wherever you saved it. A driver picked
  outside DEVS:Networks is copied there.
- **1.0.17** (2026-11-06): Check for updates works on a stock A1200
  (68020 at 14 MHz). The secure connection to GitHub took so long there
  (19 seconds) that GitHub gave up on it; it now asks for the kind of
  certificate that is quick to check and is ready in about 8 seconds.
  When it starts the Installer, the update window now says that the
  Installer's questions come in a window of its own on the Workbench
  screen.
- **1.0.16** (2026-11-05): a little less work per received packet. Each
  TCP segment was appended to a socket's unread data by walking the whole
  queue; it is now added at the end directly. Measured on an A4000 as 5 %
  less stack time per received frame; it shows most on machines where the
  processor, not the network card, sets the download speed. The manual's
  size figures are now measured: the standard core and the library take about
  340 KB when idle (203 KB on disk), the small core 243 KB (156 KB on disk).
- **1.0.15** (2026-11-04): a share whose server is off, mounted at boot.
  Workbench keeps trying such a volume's icon, and each try held the share
  client for the whole connection timeout (15 s), so `Info` and the like
  waited behind it. Until a share has connected once, a connection attempt
  now gives up after 5 seconds, and for 30 seconds after a failed one the
  share answers "no disk" at once. The SMB and NFS clients are 0.5.
- **1.0.14** (2026-11-04): network shares. A mounted share's volume (`NAS:`)
  appeared only after the share's first connection, so a path through the
  volume name failed ("not mounted") until something had used the device
  name first, and `Activate = 1` made no difference. The volume is now there
  as soon as the share is mounted; the share still connects only when first
  used. Prefs and the sample mount files write `Activate = 1`. With the server
  off, a share that has not connected yet no longer holds things up: `Info`
  does not wait for it, and after one failed try the next accesses fail at
  once for 15 seconds.
- **1.0.13** (2026-11-03): the clock on a machine without a saved Locale.
  Network time kept the zone the clock was already in and only took out the
  drift; on an Amiga whose battery is dead the clock starts at 1-Jan-78, that
  "zone" was decades, and the clock was never set. A clock nowhere near the
  real time is now set to UTC (the log says "assumed"); save a time zone in
  Prefs/Locale to get local time.
- **1.0.12** (2026-11-02): routes. The most specific route now wins: a
  static route to a single address (or a small network) inside a network
  you are on is used ahead of that network, so one PC on your LAN can be
  reached through another gateway. Before, such a route was ignored.
- **1.0.11** (2026-10-30): packaging. The installer gives the PrismNet
  drawer, and the drawers it makes, your Workbench's own drawer icon; the
  drawers inside the package no longer have icons of their own.
- **1.0.10** (2026-10-30): PrismNet Prefs' menus are complete: Project has
  Check for updates and About, Edit has Restore (the settings as they were
  when the window opened). Cancel now also undoes changes made with
  `Edit hosts...`: the hosts list is edited as a copy and only Use or Save
  put it in place.
- **1.0.9** (2026-10-30): the install floppy carries everything the `.lha`
  does again, servers and manual included, packed with PrismPack: double-click
  `Install_PrismNet` on it. Fixed: the stack no longer keeps the drawer it was
  started from in use (an install floppy could not be ejected cleanly, or an
  installer's temporary drawer not removed, until PrismNet stopped).
- **1.0.8** (2026-10-28): printing over the network: `DEVS:prismprint.device`
  is a printer port for printer.device that sends each job to a PostScript or
  PCL printer over TCP port 9100 or LPD, and `C:PrismPrint` sets it up (see
  [Printing](11-printing.md); OS 3.1 gets the same port as a
  `parallel.device`). OpenVPN with AmiOpenVPN and its `vpn.device`: the
  scripts in `SYS:Storage/OpenVPN` set the tunnel's address, routes and name
  servers and undo them when it closes (see [VPN](13-vpn.md)). `C:NetCtl`
  adds interfaces, routes and name servers to the running stack from any
  script. Fixed: a point-to-point driver that brings no netmask no longer
  takes every destination for its own network, and a route through a
  point-to-point link's far end now finds that link. `SETCLOCK` follows a
  time zone changed in Prefs/Locale without a restart.
- **1.0.7** (2026-10-23): a web server, `C:httpd`: one folder of the Amiga
  in any browser, read-only (see [Servers](10-servers.md)); the installer
  and PrismNet Prefs set it up beside FTP and telnet. Fixed: a server that
  got more connections at once than its listen queue held reset the extra
  ones (a browser opening 8 connections got "connection reset" for some);
  they now wait and are answered, as on other systems, and the queue holds
  16.
- **1.0.6** (2026-10-22): `STALL=` in an interface file sets how long a
  packet may sit with the driver before PrismNet resets the card (the
  default stays 2 seconds). A DaynaPORT on a SCSI bus it shares with a
  ZuluSCSI's disks holds packets for seconds while the ZuluSCSI commits
  writes, and PrismNet kept resetting it; `STALL=10000` lets it be. Found
  on an A1200 with a DataFlyer SCSI+.
- **1.0.5** (2026-10-21): Remove now also deletes C:PrismNetUpdate (it was
  left behind). bsdtest no longer crashes on a bsdsocket.library that lacks
  the newer getaddrinfo/getnameinfo calls (WinUAE's emulated one), and on a
  stack other than PrismNet lists that stack's known differences as notes
  instead of failures.
- **1.0.4** (2026-10-21): the update check no longer crashes the Amiga. With
  AmiSSL 5 it could bring the machine down (gurus of every kind, mostly on the
  second or third check): started from a Shell with a small stack it ran a
  second copy of itself meant to have 64 KB of stack, which got the Shell's
  4 KB instead, and AmiSSL overran it. It now runs on its own 64 KB stack.
  The install floppy opens to a proper window with the installer in the top
  row, and the drawer and floppy icons show on an OS 3.0/3.1 Workbench too
  (they had only an 8x8 classic image). Install 1.0.4 by hand: an older
  check may crash while looking for it.
- **1.0.3** (2026-10-21): the update check works with GitHub again. GitHub began
  answering pretty-printed (a space after each colon) and every check through
  GitHub ended in "could not check for an update"; install 1.0.3 by hand once.
- **1.0.2** (2026-10-21): an install floppy, `PrismNet-<version>.adf` (880 KB),
  for Amigas with no other way to get the archive across yet. To fit on one
  disk it leaves out the manual (in the `.lha` and on GitHub), the
  duplicate network tools of `Tools/Net` and the test programs; the
  installer copies the manual only when it is there.
- **1.0.1** (2026-10-20): WHDLoad games. A game that takes the whole Amiga
  over could hang on a black screen while the network card kept signalling
  (The Settlers with an X-Surf). `PrismNet STOP HOLD` stops the network and
  keeps it stopped until `START`, and the installer offers WHDLoad's hooks
  to do that around every game (see Troubleshooting). `STOP` now returns
  only once PrismNet has really let go of the card. The installer opens in
  Intermediate mode and names itself PrismNet. The update check: a mirror
  that is not a Forgejo repository falls back to `latest.txt`, the result
  line names the step that failed, and a beta looks at the newest version
  rather than at the release GitHub lists first. The manual shows a
  complete SMB mount file.
- **1.0** (2026-10-20): the first full release, on five real Amigas (68030 and 68060;
  X-Surf, ZZ9000, BlueSCSI and ZuluSCSI DaynaPORT, A314, built-in SLIP).
  Network shares: a folder of icons on an SMB share loads about 2.8 times
  faster (the client remembers the folders it just listed and reads a small
  file in one request); `Protect` no longer clears a file's hidden, system
  and archive attributes on the server; a signed SMB session no longer
  accepts unsigned replies. The installer offers to move `smb2-handler` and
  its `filesysbox.library` aside when the SMB client goes in. The manual was
  checked against the program and corrected; *Getting connected* now starts
  with Prefs and PrismMon.
- **0.6.5** (2026-10-20): checks for updates. `C:PrismNetUpdate` (68020 and
  AmiSSL 5) asks GitHub or a mirror whether a newer PrismNet is out, and can
  download and install it; PrismNet Prefs has **Updates**, **Mirror** and
  **Check now** on its Startup page. The installer asks all its questions
  before it stops PrismNet, so an update takes the network away for only a
  few seconds. See [Checking for updates](02-installing.md#checking-for-updates).
- **0.6.4** (2026-10-19): serial links queue a burst of packets instead of
  dropping it: no more lost sends on SLIP, sending at full line speed, and the
  built-in SLIP is now as fast as `slip.device`. A rewritten
  [Serial links](12-serial.md) chapter with every option.
- **0.6.3** (2026-10-19): offers network drivers SANA-II's direct buffers
  (`S2_DMACopyToBuff32`/`S2_DMACopyFromBuff32`), so a driver that supports them
  skips a copy of every packet: faster uploads on the A1200's A314, the
  A4000's ZZ9000 and the X-Surf with xsurfnet.device 1.1.
- **0.6.2** (2026-10-19): with two network cards, a NetBIOS name query is
  answered with the address of the card it came in on; a driver that refuses
  the multicast write command gets plain writes instead.
- **0.6.1** (2026-10-19): an audit: 18 fixes, among them an anonymous FTP
  user reaching other volumes, the SMB client on a crafted reply, and long
  paths in the NFS client; a bigger TCP send buffer (faster uploads).
- **0.6** (2026-10-18): FTP and telnet servers with the inetd dispatcher,
  the Services tab, account passwords in Prefs, the small core in the
  package, this manual.
- **0.5** (2026-10-18): first release. bsdsocket.library and
  usergroup.library, Roadshow's query and configuration calls, PrismNet
  Prefs and PrismMon, NFS and SMB shares, ping, traceroute, nslookup,
  network time.
