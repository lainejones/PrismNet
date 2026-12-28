/*
 * PrismNet - ip6test: the IPv6 socket API against the running core, over
 * loopback. On an IPv4 core it checks that IPv6 is refused cleanly and that
 * the text conversions still work. Usage: ip6test
 * GPL-3.0-only, see LICENSE.
 */
#include <stdio.h>
#include <string.h>
#include <exec/types.h>
#include <proto/exec.h>
#include <proto/dos.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <netdb.h>
#include <bsdsocket/socketbasetags.h>
#include <proto/bsdsocket.h>

#define AF_INET6_      28
#define IPPROTO_IPV6_  41
#define IPPROTO_ICMP6_ 58
#define IPV6_V6ONLY_   27

struct sa6 {                    /* sockaddr_in6 */
    UBYTE len, family;
    UWORD port;
    ULONG flow;
    UBYTE addr[16];
    ULONG scope;
};

struct Library *SocketBase;
static LONG my_errno;
static int fails, passes;
static UBYTE big[32768], back[32768];

static void check(int ok, const char *what)
{
    if (ok) passes++;
    else { fails++; printf("FAIL %s (errno %ld)\n", what, (long)my_errno); }
}

static void mk(struct sa6 *s, const char *text, int port)
{
    memset(s, 0, sizeof(*s));
    s->len = sizeof(*s); s->family = AF_INET6_; s->port = port;
    if (text) inet_pton(AF_INET6_, (STRPTR)text, s->addr);
}

static void text(void)
{
    static const char *rt[] = { "::", "::1", "fe80::5054:5ff:fe32:3334", "2001:db8::1",
        "2001:db8:0:1:1:1:1:1", "1:2:3:4:5:6:7:8", "2001:0:0:1::1", "ff02::1:ff00:1", "1::" };
    static const char *bad[] = { "", ":", ":::", "1::2::3", "12345::", "1:2:3:4:5:6:7", "1:2:3:4:5:6:7:8:9",
        "g::1", "1:", "::1.2.3", "1:2:3:4:5:6:7::8" };
    UBYTE a[16], b[16];
    char t[64];
    unsigned i;

    for (i = 0; i < sizeof(rt) / sizeof(rt[0]); i++) {
        t[0] = 0;
        check(inet_pton(AF_INET6_, (STRPTR)rt[i], a) == 1 &&
              inet_ntop(AF_INET6_, a, (STRPTR)t, sizeof(t)) && !strcmp(t, rt[i]), rt[i]);
    }
    for (i = 0; i < sizeof(bad) / sizeof(bad[0]); i++)
        check(inet_pton(AF_INET6_, (STRPTR)bad[i], a) == 0, bad[i]);
    check(inet_pton(AF_INET6_, (STRPTR)"2001:DB8:0000:0000:0000:0000:0000:0001", a) == 1 &&
          inet_pton(AF_INET6_, (STRPTR)"2001:db8::1", b) == 1 && !memcmp(a, b, 16), "long form");
    check(inet_pton(AF_INET6_, (STRPTR)"::ffff:1.2.3.4", a) == 1 && a[10] == 0xff && a[12] == 1 && a[15] == 4,
          "IPv4 in the last 32 bits");
    check(inet_ntop(AF_INET6_, a, (STRPTR)t, 4) == NULL, "ntop with a short buffer");
    check(inet_pton(AF_INET, (STRPTR)"10.1.2.3", a) == 1 && a[0] == 10 && a[3] == 3, "IPv4 pton still works");
}

static void tcp(void)
{
    struct sa6 sa, peer;
    struct sockaddr_in s4;
    LONG ls, l4, c, a, n, got, v, i;
    socklen_t len;
    struct timeval tv;

    ls = socket(AF_INET6_, SOCK_STREAM, 0);
    check(ls >= 0, "socket(AF_INET6, STREAM)");
    v = 1; setsockopt(ls, SOL_SOCKET, SO_REUSEADDR, &v, 4);
    mk(&sa, NULL, 7106);
    check(bind(ls, (struct sockaddr *)&sa, sizeof(sa)) == 0, "bind [::]:7106");
    check(listen(ls, 2) == 0, "listen");
    v = 0; len = 4;
    check(getsockopt(ls, IPPROTO_IPV6_, IPV6_V6ONLY_, &v, &len) == 0 && v == 1, "IPV6_V6ONLY reads 1");
    v = 1;
    check(setsockopt(ls, IPPROTO_IPV6_, IPV6_V6ONLY_, &v, 4) == 0, "IPV6_V6ONLY = 1 accepted");
    v = 0;
    check(setsockopt(ls, IPPROTO_IPV6_, IPV6_V6ONLY_, &v, 4) < 0, "IPV6_V6ONLY = 0 refused");

    /* an IPv4 listener on the same port lives beside it */
    l4 = socket(AF_INET, SOCK_STREAM, 0);
    memset(&s4, 0, sizeof(s4));
    s4.sin_len = sizeof(s4); s4.sin_family = AF_INET; s4.sin_port = 7106;
    check(bind(l4, (struct sockaddr *)&s4, sizeof(s4)) == 0 && listen(l4, 1) == 0, "IPv4 listener on the same port");

    c = socket(AF_INET6_, SOCK_STREAM, 0);
    my_errno = 0;
    check(connect(c, (struct sockaddr *)&s4, sizeof(s4)) < 0 && my_errno == 47 /* EAFNOSUPPORT */,
          "IPv4 address on an IPv6 socket is refused");
    mk(&sa, "::1", 7106);
    check(connect(c, (struct sockaddr *)&sa, sizeof(sa)) == 0, "connect [::1]:7106");
    len = sizeof(peer); memset(&peer, 0, sizeof(peer));
    a = accept(ls, (struct sockaddr *)&peer, &len);
    check(a >= 0 && len == 28 && peer.len == 28 && peer.family == AF_INET6_ && peer.addr[15] == 1 && peer.port != 0,
          "accept gives a sockaddr_in6 for ::1");
    len = sizeof(peer); memset(&peer, 0, sizeof(peer));
    check(getpeername(c, (struct sockaddr *)&peer, &len) == 0 && len == 28 && peer.port == 7106 && peer.addr[15] == 1,
          "getpeername");
    len = sizeof(peer); memset(&peer, 0, sizeof(peer));
    check(getsockname(a, (struct sockaddr *)&peer, &len) == 0 && peer.family == AF_INET6_ && peer.port == 7106,
          "getsockname");
    len = 16; memset(&peer, 0xee, sizeof(peer));      /* a too-short buffer is filled as far as it goes */
    check(getpeername(c, (struct sockaddr *)&peer, &len) == 0 && len == 28 && peer.scope == 0xeeeeeeeeUL,
          "getpeername into 16 bytes");

    tv.tv_secs = 10; tv.tv_micro = 0;
    setsockopt(a, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    for (i = 0; i < (LONG)sizeof(big); i++) big[i] = (UBYTE)(i * 7 + (i >> 8));
    n = send(c, big, sizeof(big), 0);
    check(n == sizeof(big), "send 32 KB");
    for (got = 0; got < (LONG)sizeof(back); got += n)
        if ((n = recv(a, back + got, sizeof(back) - got, 0)) <= 0) break;
    check(got == sizeof(back) && !memcmp(big, back, sizeof(big)), "receive 32 KB unchanged");
    CloseSocket(c); CloseSocket(a); CloseSocket(ls); CloseSocket(l4);
}

static void udp(void)
{
    struct sa6 sa, from;
    LONG r, s, n;
    socklen_t len;
    struct timeval tv;

    r = socket(AF_INET6_, SOCK_DGRAM, 0);
    s = socket(AF_INET6_, SOCK_DGRAM, 0);
    check(r >= 0 && s >= 0, "socket(AF_INET6, DGRAM)");
    mk(&sa, "::1", 7107);
    check(bind(r, (struct sockaddr *)&sa, sizeof(sa)) == 0, "bind [::1]:7107");
    check(sendto(s, "hello six", 9, 0, (struct sockaddr *)&sa, sizeof(sa)) == 9, "sendto");
    tv.tv_secs = 5; tv.tv_micro = 0;
    setsockopt(r, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    len = sizeof(from); memset(&from, 0, sizeof(from));
    n = recvfrom(r, back, 100, 0, (struct sockaddr *)&from, &len);
    check(n == 9 && !memcmp(back, "hello six", 9), "recvfrom data");
    check(len == 28 && from.family == AF_INET6_ && from.addr[15] == 1 && from.port != 0, "recvfrom address");
    check(sendto(r, "back", 4, 0, (struct sockaddr *)&from, len) == 4, "reply to the sender's address");
    setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    check(recv(s, back, 100, 0) == 4, "reply arrives");
    CloseSocket(r); CloseSocket(s);
}

static void icmp(void)
{
    struct sa6 sa, from;
    UBYTE req[16], rep[64];
    LONG s, n = -1, tries;
    socklen_t len;
    struct timeval tv;

    s = socket(AF_INET6_, SOCK_RAW, IPPROTO_ICMP6_);
    check(s >= 0, "socket(AF_INET6, RAW, ICMPv6)");
    memset(req, 0, sizeof(req));
    req[0] = 128;                               /* echo request; the stack writes the checksum */
    req[4] = 0x12; req[5] = 0x34; req[7] = 1;
    memcpy(req + 8, "PrismNet", 8);
    mk(&sa, "::1", 0);
    check(sendto(s, req, sizeof(req), 0, (struct sockaddr *)&sa, sizeof(sa)) == 16, "send echo request to ::1");
    tv.tv_secs = 3; tv.tv_micro = 0;
    setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    for (tries = 0; tries < 4; tries++) {       /* our own request comes round first */
        len = sizeof(from);
        n = recvfrom(s, rep, sizeof(rep), 0, (struct sockaddr *)&from, &len);
        if (n < 0 || rep[0] == 129) break;
    }
    check(n == 16 && rep[0] == 129 && rep[4] == 0x12 && rep[5] == 0x34 && !memcmp(rep + 8, "PrismNet", 8),
          "echo reply, without an IP header");
    CloseSocket(s);
}

static void names(int v6core)
{
    struct addrinfo hints, *res, *ai;
    struct sa6 sa;
    char host[64], serv[16];
    int n4 = 0, n6 = 0, first = 0;

    memset(&hints, 0, sizeof(hints));
    hints.ai_socktype = SOCK_STREAM;
    res = NULL;
    check(getaddrinfo((STRPTR)"2001:db8::7", (STRPTR)"80", &hints, &res) == 0 && res &&
          res->ai_family == AF_INET6_ && res->ai_addrlen == 28 &&
          ((struct sa6 *)res->ai_addr)->port == 80 && ((struct sa6 *)res->ai_addr)->addr[15] == 7,
          "getaddrinfo of an IPv6 literal");
    if (res) freeaddrinfo(res);
    res = NULL;
    check(getaddrinfo((STRPTR)"fe80::1%2", NULL, &hints, &res) == 0 && res &&
          ((struct sa6 *)res->ai_addr)->scope == 2, "literal with an interface index");
    if (res) freeaddrinfo(res);
    hints.ai_family = AF_INET; res = NULL;
    check(getaddrinfo((STRPTR)"::1", NULL, &hints, &res) != 0, "IPv6 literal with AF_INET is refused");
    if (res) freeaddrinfo(res);

    hints.ai_family = 0; hints.ai_flags = AI_PASSIVE; res = NULL;
    check(getaddrinfo(NULL, (STRPTR)"7108", &hints, &res) == 0 && res, "getaddrinfo(NULL, passive)");
    for (ai = res; ai; ai = ai->ai_next) {
        if (!first) first = ai->ai_family;
        if (ai->ai_family == AF_INET6_) n6++; else if (ai->ai_family == AF_INET) n4++;
    }
    if (res) freeaddrinfo(res);
    if (v6core) check(n4 == 1 && n6 == 1 && first == AF_INET6_, "passive: IPv6 first, then IPv4");
    else        check(n4 == 1 && n6 == 0, "passive on an IPv4 core: IPv4 only");

    hints.ai_family = AF_INET6_; hints.ai_flags = 0; res = NULL;
    if (v6core)
        check(getaddrinfo((STRPTR)"localhost", NULL, &hints, &res) == 0 && res &&
              ((struct sa6 *)res->ai_addr)->addr[15] == 1, "localhost as AF_INET6 is ::1");
    else
        check(getaddrinfo((STRPTR)"localhost", NULL, &hints, &res) != 0, "AF_INET6 name lookup fails on an IPv4 core");
    if (res) freeaddrinfo(res);

    mk(&sa, "2001:db8::1:2", 443);
    host[0] = serv[0] = 0;
    check(getnameinfo((struct sockaddr *)&sa, sizeof(sa), (STRPTR)host, sizeof(host), (STRPTR)serv, sizeof(serv),
                      NI_NUMERICHOST | NI_NUMERICSERV) == 0 && !strcmp(host, "2001:db8::1:2") && !strcmp(serv, "443"),
          "getnameinfo of a sockaddr_in6");
}

int main(void)
{
    LONG s;
    int v6core;

    SocketBase = OpenLibrary((STRPTR)"bsdsocket.library", 4);
    if (!SocketBase) { printf("no bsdsocket.library\n"); return 10; }
    SocketBaseTags(SBTM_SETVAL(SBTC_ERRNOLONGPTR), (ULONG)&my_errno, TAG_END);
    s = socket(AF_INET6_, SOCK_STREAM, 0);
    v6core = s >= 0;
    if (v6core) CloseSocket(s);
    else check(my_errno == 47, "IPv4 core: socket(AF_INET6) gives EAFNOSUPPORT");
    printf("ip6test: %s core\n", v6core ? "IPv6" : "IPv4");
    text();
    if (v6core) { tcp(); udp(); icmp(); }
    names(v6core);
    printf("ip6test: %d passed, %d failed\n", passes, fails);
    CloseLibrary(SocketBase);
    return fails ? 10 : 0;
}
