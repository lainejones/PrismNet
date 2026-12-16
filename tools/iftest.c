/*
 * iftest - which interface does a packet leave on, with two interfaces on
 * the same subnet? Counts the packets each one sends (IFQ_PacketsSent).
 *
 *   iftest [IF=eth0] [IF2=zz1] [IP=10.0.2.15] [IP2=10.0.2.99] [TO=10.0.2.2]
 *
 * IF has the default route; IF2 came up last (test/amiga/cfg/twonet).
 * GPL-3.0-only, see LICENSE.
 */
#include <stdio.h>
#include <string.h>
#include <exec/types.h>
#include <dos/dos.h>
#include <utility/tagitem.h>
#include <proto/exec.h>
#include <proto/dos.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <libraries/bsdsocket.h>
#include <proto/bsdsocket.h>

struct Library *SocketBase;
static int fails;

#define SENDS 10

static const char *arg(int argc, char **argv, const char *key, const char *def)
{
    int i;
    size_t n = strlen(key);
    for (i = 1; i < argc; i++)
        if (!strncmp(argv[i], key, n) && argv[i][n] == '=')
            return argv[i] + n + 1;
    return def;
}

static void check(int ok, const char *what)
{
    printf("  %-50s %s\n", what, ok ? "ok" : "FAIL");
    if (!ok)
        fails++;
}

static ULONG sent(const char *ifname)
{
    ULONG n = 0;
    if (QueryInterfaceTags((STRPTR)ifname, IFQ_PacketsSent, (ULONG)&n, TAG_END) != 0)
        printf("  %s: no such interface\n", ifname);
    return n;
}

static void addr(struct sockaddr_in *a, const char *ip, UWORD port)
{
    memset(a, 0, sizeof(*a));
    a->sin_len = sizeof(*a);
    a->sin_family = AF_INET;
    a->sin_port = port;
    a->sin_addr.s_addr = ip ? inet_addr((STRPTR)ip) : INADDR_ANY;
}

/* SENDS datagrams from a socket bound to from (NULL: not bound) to to:9;
 * they must leave on want and not on other. */
static void leaves_on(const char *from, const char *to, const char *want, const char *other,
                      const char *what)
{
    struct sockaddr_in a;
    ULONG w, o;
    LONG s = socket(AF_INET, SOCK_DGRAM, 0);
    int i, bad = 0;

    if (s < 0) { check(0, what); return; }
    if (from) {
        addr(&a, from, 0);
        if (bind(s, (struct sockaddr *)&a, sizeof(a)) < 0)
            bad++;
    }
    addr(&a, to, 9);
    w = sent(want); o = sent(other);
    for (i = 0; i < SENDS; i++) {
        if (sendto(s, (APTR)"iftest", 6, 0, (struct sockaddr *)&a, sizeof(a)) != 6)
            bad++;
        Delay(5);
    }
    Delay(50);
    w = sent(want) - w; o = sent(other) - o;
    printf("  %s +%lu, %s +%lu, %d errors\n", want, (unsigned long)w, other, (unsigned long)o, bad);
    check(!bad && w >= SENDS && o < SENDS / 2, what);
    CloseSocket(s);
}

/* A datagram to one of our own addresses comes back to us. */
static void own(const char *ip, const char *what)
{
    struct sockaddr_in a;
    LONG r = socket(AF_INET, SOCK_DGRAM, 0), s = socket(AF_INET, SOCK_DGRAM, 0);
    char b[16];
    int i, got = 0;

    if (r >= 0 && s >= 0) {
        addr(&a, ip, 7777);
        if (bind(r, (struct sockaddr *)&a, sizeof(a)) == 0 &&
            sendto(s, (APTR)"iftest", 6, 0, (struct sockaddr *)&a, sizeof(a)) == 6)
            for (i = 0; i < 20 && !got; i++) {
                got = recv(r, b, sizeof(b), MSG_DONTWAIT) == 6;
                if (!got)
                    Delay(5);
            }
    }
    check(got, what);
    if (r >= 0) CloseSocket(r);
    if (s >= 0) CloseSocket(s);
}

int main(int argc, char **argv)
{
    const char *if1 = arg(argc, argv, "IF", "eth0"),       *if2 = arg(argc, argv, "IF2", "zz1");
    const char *ip1 = arg(argc, argv, "IP", "10.0.2.15"),  *ip2 = arg(argc, argv, "IP2", "10.0.2.99");
    const char *to  = arg(argc, argv, "TO", "10.0.2.2");

    if (!(SocketBase = OpenLibrary((CONST_STRPTR)"bsdsocket.library", 4))) {
        printf("cannot open bsdsocket.library\n");
        return RETURN_FAIL;
    }
    leaves_on(NULL, to, if1, if2, "not bound: the default route's interface");
    leaves_on(ip1,  to, if1, if2, "bound to the first address: its interface");
    leaves_on(ip2,  to, if2, if1, "bound to the second address: its interface");
    own(ip1, "to our own first address");
    own(ip2, "to our own second address");
    printf("iftest: %d failed -> %s\n", fails, fails ? "FAIL" : "PASS");
    CloseLibrary(SocketBase);
    return fails ? RETURN_ERROR : RETURN_OK;
}
