/*
 * PrismNet - ip6tool: try IPv6 on a real network.
 *   ip6tool PING addr          ICMPv6 echo; lists every host that answers
 *                              (ff02::1 = all hosts on the link)
 *   ip6tool RS index           ask the routers on that interface for their advertisement
 *   ip6tool LOOKUP host        what getaddrinfo returns, in order
 *   ip6tool GET host port path fetch over the first address that connects
 * GPL-3.0-only, see LICENSE.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <exec/types.h>
#include <dos/dos.h>
#include <proto/exec.h>
#include <proto/dos.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <netdb.h>
#include <bsdsocket/socketbasetags.h>
#include <proto/bsdsocket.h>

#define AF_INET6_ 28

struct sa6 { UBYTE len, family; UWORD port; ULONG flow; UBYTE addr[16]; ULONG scope; };

struct Library *SocketBase;
static LONG my_errno;
static UBYTE buf[16384];

static LONG ms(void)
{
    struct DateStamp d;
    DateStamp(&d);
    return (d.ds_Minute * 3000L + d.ds_Tick) * 20;
}

static const char *show(const UBYTE *sa, char *t)
{
    char a[64];
    if (sa[1] == AF_INET6_) {
        const struct sa6 *s = (const struct sa6 *)sa;
        inet_ntop(AF_INET6_, (APTR)s->addr, (STRPTR)a, sizeof(a));
        if (s->scope) sprintf(t, "%s%%%lu", a, (unsigned long)s->scope);
        else          strcpy(t, a);
    } else
        sprintf(t, "%d.%d.%d.%d", sa[4], sa[5], sa[6], sa[7]);
    return t;
}

static int do_ping(const char *host)
{
    struct addrinfo hints, *res = NULL;
    struct sa6 from;
    struct timeval tv;
    UBYTE req[16];
    socklen_t len;
    LONG s, n, t0, answers = 0;
    char t[80];

    memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_INET6_; hints.ai_socktype = SOCK_RAW; hints.ai_protocol = 58;
    if (getaddrinfo((STRPTR)host, NULL, &hints, &res) || !res) { printf("not an IPv6 address: %s\n", host); return 10; }
    s = socket(AF_INET6_, SOCK_RAW, 58);
    if (s < 0) { printf("socket: errno %ld (IPv4 core?)\n", (long)my_errno); return 10; }
    memset(req, 0, sizeof(req));
    req[0] = 128; req[4] = 0x50; req[5] = 0x4e; req[7] = 1;
    memcpy(req + 8, "PrismNet", 8);
    t0 = ms();
    if (sendto(s, req, sizeof(req), 0, res->ai_addr, res->ai_addrlen) < 0) {
        printf("sendto: errno %ld\n", (long)my_errno); return 10;
    }
    tv.tv_secs = 1; tv.tv_micro = 0;
    setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    while (ms() - t0 < 3000) {
        len = sizeof(from);
        n = recvfrom(s, buf, 200, 0, (struct sockaddr *)&from, &len);
        if (n >= 8 && buf[0] == 129 && buf[4] == 0x50 && buf[5] == 0x4e) {
            printf("reply from %s, %ld ms\n", show((UBYTE *)&from, t), (long)(ms() - t0));
            answers++;
        }
    }
    printf("%ld answer%s\n", (long)answers, answers == 1 ? "" : "s");
    CloseSocket(s);
    return answers ? 0 : 5;
}

/* Send a router solicitation and print what router advertisements come back. */
static int do_rs(const char *dst)
{
    struct sa6 to, from;
    struct timeval tv;
    UBYTE rs[8];
    socklen_t len;
    LONG s, n, t0, i, seen = 0;
    char t[80], a[64];

    memset(&to, 0, sizeof(to));
    to.len = sizeof(to); to.family = AF_INET6_;
    if (inet_pton(AF_INET6_, (STRPTR)"ff02::2", to.addr) != 1) return 10;
    to.scope = atol(dst);
    s = socket(AF_INET6_, SOCK_RAW, 58);
    if (s < 0) { printf("socket: errno %ld\n", (long)my_errno); return 10; }
    memset(rs, 0, sizeof(rs));
    rs[0] = 133;
    if (sendto(s, rs, sizeof(rs), 0, (struct sockaddr *)&to, sizeof(to)) < 0)
        printf("sendto: errno %ld\n", (long)my_errno);
    tv.tv_secs = 1; tv.tv_micro = 0;
    setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    t0 = ms();
    while (ms() - t0 < 6000) {
        len = sizeof(from);
        n = recvfrom(s, buf, 1500, 0, (struct sockaddr *)&from, &len);
        if (n < 8) continue;
        if (buf[0] != 134) { printf("icmp6 type %d from %s\n", buf[0], show((UBYTE *)&from, t)); continue; }
        seen++;
        printf("advertisement from %s: %ld bytes, hop limit %d, flags %02x, lifetime %d s\n", show((UBYTE *)&from, t),
               (long)n, buf[4], buf[5], (buf[6] << 8) | buf[7]);
        for (i = 16; i + 8 <= n && buf[i + 1]; i += buf[i + 1] * 8) {
            if (buf[i] == 3 && i + 32 <= n) {
                inet_ntop(AF_INET6_, buf + i + 16, (STRPTR)a, sizeof(a));
                printf("  prefix %s/%d flags %02x valid %lu s\n", a, buf[i + 2], buf[i + 3], (unsigned long)(
                       ((ULONG)buf[i + 4] << 24) | ((ULONG)buf[i + 5] << 16) | (buf[i + 6] << 8) | buf[i + 7]));
            } else
                printf("  option %d, %d bytes\n", buf[i], buf[i + 1] * 8);
        }
    }
    printf("%ld advertisement%s\n", (long)seen, seen == 1 ? "" : "s");
    CloseSocket(s);
    return 0;
}

static int do_get(const char *host, const char *port, const char *path, int fetch)
{
    struct addrinfo hints, *res = NULL, *ai;
    struct timeval tv;
    LONG e, s, n, total, t0, dt;
    char t[80];

    memset(&hints, 0, sizeof(hints));
    hints.ai_socktype = SOCK_STREAM;
    t0 = ms();
    e = getaddrinfo((STRPTR)host, (STRPTR)port, &hints, &res);
    if (e) { printf("getaddrinfo %s: error %ld\n", host, (long)e); return 10; }
    printf("lookup took %ld ms\n", (long)(ms() - t0));
    for (ai = res; ai; ai = ai->ai_next) {
        printf("%s %s\n", ai->ai_family == AF_INET6_ ? "IPv6" : "IPv4", show((UBYTE *)ai->ai_addr, t));
        if (!fetch) continue;
        s = socket(ai->ai_family, SOCK_STREAM, 0);
        if (s < 0) { printf("  socket: errno %ld\n", (long)my_errno); continue; }
        tv.tv_secs = 8; tv.tv_micro = 0;
        setsockopt(s, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
        setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
        t0 = ms();
        if (connect(s, ai->ai_addr, ai->ai_addrlen) < 0) {
            printf("  connect: errno %ld after %ld ms\n", (long)my_errno, (long)(ms() - t0));
            CloseSocket(s);
            continue;
        }
        printf("  connected in %ld ms\n", (long)(ms() - t0));
        sprintf((char *)buf, "GET %s HTTP/1.0\r\nHost: %s\r\n\r\n", path, host);
        send(s, buf, strlen((char *)buf), 0);
        t0 = ms();
        for (total = 0; (n = recv(s, buf, sizeof(buf), 0)) > 0; total += n)
            if (!total) { buf[n < 40 ? n : 40] = 0; if (strchr((char *)buf, '\r')) *strchr((char *)buf, '\r') = 0; printf("  %s\n", buf); }
        dt = ms() - t0;
        printf("  %ld bytes in %ld ms", (long)total, (long)dt);
        if (dt > 0 && total > 100000) printf(" = %ld KB/s", (long)(total / dt * 1000 / 1024));
        printf("\n");
        CloseSocket(s);
        if (total > 0) break;
    }
    freeaddrinfo(res);
    return 0;
}

int main(int argc, char **argv)
{
    int rc = 10;
    SocketBase = OpenLibrary((STRPTR)"bsdsocket.library", 4);
    if (!SocketBase) { printf("no bsdsocket.library\n"); return 10; }
    SocketBaseTags(SBTM_SETVAL(SBTC_ERRNOLONGPTR), (ULONG)&my_errno, TAG_END);
    if (argc == 3 && !stricmp(argv[1], "PING"))        rc = do_ping(argv[2]);
    else if (argc == 3 && !stricmp(argv[1], "RS"))     rc = do_rs(argv[2]);
    else if (argc == 3 && !stricmp(argv[1], "LOOKUP")) rc = do_get(argv[2], "80", "/", 0);
    else if (argc == 5 && !stricmp(argv[1], "GET"))    rc = do_get(argv[2], argv[3], argv[4], 1);
    else printf("usage: ip6tool PING addr | LOOKUP host | GET host port path\n");
    CloseLibrary(SocketBase);
    return rc;
}
