# For programmers

PrismNet's `bsdsocket.library` is a drop-in replacement for AmiTCP's: write
and build against the usual AmiTCP or Roadshow SDK headers, and open the
library as always.

## bsdsocket.library

- **The AmiTCP 4 API**: sockets, `WaitSelect`, the resolver
  (`gethostbyname`, `gethostbyaddr`, `getaddrinfo`, `getnameinfo`),
  `SocketBaseTagList` (errno pointer and size, signal masks, the
  `SBTC_*` tags), `ReleaseSocket`/`ObtainSocket`, `sendmsg`/`recvmsg`,
  socket events (`SO_EVENTMASK` and `GetSocketEvents`).
- **Every opener gets its own library base**, with its own sockets, errno
  and signals, as on AmiTCP.
- **Roadshow's queries**: `ObtainInterfaceList`, `QueryInterfaceTagList`,
  `GetNetworkStatistics` (TCP and UDP socket lists),
  `ObtainDomainNameServerList`, `GetDefaultDomainName`,
  `GetRouteInfo`, and the matching `SBTC_HAVE_*` tags.
- **Roadshow's configuration calls**: `AddRouteTagList`,
  `DeleteRouteTagList`, `ChangeRouteTagList`, `AddInterfaceTagList`,
  `ConfigureInterfaceTagList`, `RemoveInterface`, `AddDomainNameServer`,
  `RemoveDomainNameServer`, `SetDefaultDomainName`. Changes last until
  PrismNet stops; the settings files are not touched.

**Not there yet**: the bpf, mbuf and network monitor hooks and DHCP address
messages (they exist and return 0), alias addresses and IPv6.

### IPv6

With the IPv6 core (see the Memory chapter), `socket(AF_INET6, ...)` gives a
TCP, UDP or raw socket that takes `struct sockaddr_in6` (28 bytes: `sin6_len`,
`sin6_family`, `sin6_port`, `sin6_flowinfo`, `sin6_addr`, `sin6_scope_id`).
`AF_INET6` is 28, `IPPROTO_IPV6` 41 and `IPV6_V6ONLY` 27, the same values as
AmiNetXDuo's headers, so one program runs on both stacks. What to know:

- An IPv6 socket carries IPv6 only: `IPV6_V6ONLY` reads 1 and cannot be
  cleared, and there are no IPv4-mapped addresses. A server that wants both
  opens one socket of each family; they can share a port.
- `sin6_scope_id` is the interface index for a link-local address; 0 lets
  the stack choose.
- `getaddrinfo` returns an IPv6 address first when the name has one and this
  machine has an address beyond its own link; `AF_INET6` in the hints asks
  for IPv6 only. `getnameinfo` gives an IPv6 address as text (no reverse
  lookup). `inet_pton` and `inet_ntop` take `AF_INET6` on every core.
- A raw ICMPv6 socket gets its checksum from the stack and receives packets
  without the IPv6 header.
- On the standard and small cores `socket(AF_INET6, ...)` fails with
  `EAFNOSUPPORT`, and `getaddrinfo` returns IPv4 addresses only.
- Not there yet: multicast group options, `gethostbyname2`, IPv6 addresses
  in `PrismNet NETSTAT` and PrismMon (they show 0.0.0.0 for these sockets).

## usergroup.library

The AmiTCP user and group API: `getpwnam`, `getpwuid`, `getgrnam`,
`getgrgid`, the `getpwent`/`getgrent` walks, `getuid` and friends, `crypt`,
`getpass`, `umask`. The data comes from `ENV:PrismNet/passwd` and `group`,
or a single user named after `ENV:USER`. `crypt()` is PrismNet's own hash,
not Unix DES.

## Servers under inetd

A server started by `C:inetd` gets the connection as
`SOCKET=<id>` on its command line: call `ObtainSocket(id, AF_INET,
SOCK_STREAM, 0)` and talk on the socket it returns. Any program that does
this can be added to `ENV:PrismNet/services`.

## The source

PrismNet is written in C for Bebbo's amiga-gcc and builds on Linux or WSL;
the networking core is lwIP (the development state after 2.2.1, with a few changes). See `README.md` and
`docs/DEVELOPING.md` in the source for the layout, the build and the tests.
