/*
 * PrismNet - echotest: send 256 KB to a TCP echo service and read it back,
 * reporting every short or failed call with its errno. Written to pin down
 * bsdsocktest's test 42. Usage: echotest HOST PORT [KB]
 * GPL-3.0-only, see LICENSE.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <exec/types.h>
#include <proto/exec.h>
#include <proto/dos.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <bsdsocket/socketbasetags.h>
#include <proto/bsdsocket.h>

struct Library *SocketBase;
static LONG my_errno;
static UBYTE sbuf[8192], rbuf[8192];

int main(int argc, char **argv)
{
    struct sockaddr_in sa;
    struct timeval tv;
    LONG fd, n, i, sent = 0, got = 0, kb = 256, chunks;

    if (argc < 3) { printf("usage: echotest HOST PORT [KB]\n"); return 10; }
    if (argc > 3) kb = atol(argv[3]);
    chunks = kb * 1024 / 8192;
    SocketBase = OpenLibrary((STRPTR)"bsdsocket.library", 4);
    if (!SocketBase) { printf("no bsdsocket.library\n"); return 10; }
    SocketBaseTags(SBTM_SETVAL(SBTC_ERRNOLONGPTR), (ULONG)&my_errno, TAG_END);
    fd = socket(AF_INET, SOCK_STREAM, 0);
    memset(&sa, 0, sizeof(sa));
    sa.sin_len = sizeof(sa); sa.sin_family = AF_INET;
    sa.sin_port = htons(atoi(argv[2])); sa.sin_addr.s_addr = inet_addr((STRPTR)argv[1]);
    if (connect(fd, (struct sockaddr *)&sa, sizeof(sa)) < 0) { printf("connect: errno %ld\n", (long)my_errno); return 10; }
    tv.tv_secs = 30; tv.tv_micro = 0;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    for (i = 0; i < 8192; i++) sbuf[i] = (UBYTE)i;
    for (i = 0; i < chunks; i++) {
        n = send(fd, sbuf, 8192, 0);
        if (n != 8192) { printf("send #%ld: %ld errno %ld (sent %ld so far)\n", (long)i, (long)n, (long)my_errno, (long)sent); if (n <= 0) break; }
        sent += n;
    }
    printf("sent %ld\n", (long)sent);
    while (got < sent) {
        n = recv(fd, rbuf, 8192, 0);
        if (n <= 0) { printf("recv: %ld errno %ld after %ld bytes\n", (long)n, (long)my_errno, (long)got); break; }
        got += n;
    }
    printf("received %ld of %ld\n", (long)got, (long)sent);
    CloseSocket(fd);
    CloseLibrary(SocketBase);
    return got == sent ? 0 : 5;
}
