/*
 * rsh - run a command on another machine (the BSD "shell" service, port 514).
 * Part of PrismNet. GPL-3.0-only, see LICENSE.
 *
 *   rsh [-l user] [-n] HOST command ...
 *
 * An old service without a password: the other side trusts the address and the
 * user name, and everything is plain text. For a network of one's own only.
 * Input that is redirected is sent along; -n: none.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <exec/types.h>
#include <dos/dos.h>
#include <dos/var.h>
#include <proto/exec.h>
#include <proto/dos.h>

#include <sys/socket.h>
#include <netinet/in.h>
#include <netdb.h>
#include <proto/bsdsocket.h>

#define NC_ERR stderr
#include "netclient.h"

static const char ver[] __attribute__((used)) = "$VER: rsh 1.0 (23.12.2026) PrismNet";

#define PORT 514

/* the service only answers a port below 1024 */
static LONG open_reserved(struct sockaddr_in *to)
{
    int port;
    for (port = 1023; port >= 512; port--) {
        struct sockaddr_in a;
        LONG s = socket(AF_INET, SOCK_STREAM, 0);
        if (s < 0) break;
        memset(&a, 0, sizeof(a));
        a.sin_len = sizeof(a);
        a.sin_family = AF_INET;
        a.sin_port = port;
        if (bind(s, (struct sockaddr *)&a, sizeof(a)) < 0) { CloseSocket(s); continue; }
        nc_timeout(s, 60);
        if (connect(s, (struct sockaddr *)to, sizeof(*to)) == 0) return s;
        nc_interrupted();
        if (!nc_broken()) fprintf(stderr, "rsh: no connection (errno %ld)\n", (long)Errno());
        CloseSocket(s);
        return -1;
    }
    fprintf(stderr, "rsh: no free port below 1024\n");
    return -1;
}

int main(int argc, char **argv)
{
    static char cmd[1024], out[1400];
    static UBYTE buf[2048], ibuf[1024];
    const char *host = NULL, *user = NULL;
    char me[64];
    struct sockaddr_in to;
    LONG s, n, ilen = 0, ipos = 0;
    BOOL input, ok = FALSE;
    int i, rc = RETURN_ERROR;
    UBYTE c = 1;

    if (argc == 0) return RETURN_FAIL;
    for (i = 1, input = TRUE; i < argc && !cmd[0]; i++) {
        if (!strcmp(argv[i], "-l") && i + 1 < argc) user = argv[++i];
        else if (!strcmp(argv[i], "-n")) input = FALSE;
        else if (!host) host = argv[i];
        else break;
    }
    for (; i < argc; i++) {
        if (strlen(cmd) + strlen(argv[i]) + 2 > sizeof(cmd)) { printf("rsh: the command is too long\n"); return RETURN_ERROR; }
        if (cmd[0]) strcat(cmd, " ");
        strcat(cmd, argv[i]);
    }
    if (!host || !cmd[0]) {
        printf("rsh [-l user] [-n] HOST command ...\n");
        return RETURN_WARN;
    }
    if (GetVar((CONST_STRPTR)"USER", me, 32, 0) <= 0) strcpy(me, "amiga");
    if (!user) user = me;
    if (strlen(user) > 60) { printf("rsh: the user name is too long\n"); return RETURN_ERROR; }
    if (!(SocketBase = OpenLibrary((CONST_STRPTR)"bsdsocket.library", 4))) {
        printf("rsh: no TCP/IP stack (bsdsocket.library)\n");
        return RETURN_FAIL;
    }
    if (!nc_lookup("rsh", host, &to)) goto out;
    to.sin_port = PORT;
    if ((s = open_reserved(&to)) < 0) goto out;

    /* port for a separate error stream (none), local user, remote user, command; each ends with a 0 */
    n = 0;
    out[n++] = '0'; out[n++] = 0;
    strcpy(out + n, me);   n += strlen(me) + 1;
    strcpy(out + n, user); n += strlen(user) + 1;
    strcpy(out + n, cmd);  n += strlen(cmd) + 1;
    if (!nc_send(s, out, n) || recv(s, &c, 1, 0) != 1) {
        nc_interrupted();
        if (!nc_broken()) fprintf(stderr, "rsh: the other side closed the connection\n");
        goto shut;
    }
    if (c == 0) {                                   /* accepted: the program's output follows */
        ULONG on = 1;
        ok = TRUE;
        if (!input || IsInteractive(Input())) { input = FALSE; shutdown(s, 1); }
        nc_timeout(s, 0);                           /* it may think for as long as it likes */
        IoctlSocket(s, 0x8004667EUL, (APTR)&on);    /* FIONBIO: sending must not hold up the output */
    }
    for (;;) {
        fd_set rd, wr;
        ULONG sigs = SIGBREAKF_CTRL_C;
        if (input && ok && ipos >= ilen) {
            ipos = 0;
            ilen = Read(Input(), ibuf, sizeof(ibuf));
            if (ilen <= 0) { ilen = 0; input = FALSE; shutdown(s, 1); }
        }
        FD_ZERO(&rd); FD_ZERO(&wr);
        FD_SET(s, &rd);
        if (input && ok) FD_SET(s, &wr);
        n = WaitSelect(s + 1, &rd, &wr, NULL, NULL, &sigs);
        if ((sigs & SIGBREAKF_CTRL_C) || nc_broken()) { SetSignal(SIGBREAKF_CTRL_C, SIGBREAKF_CTRL_C); ok = FALSE; break; }
        if (n < 0) { ok = FALSE; break; }
        if (FD_ISSET(s, &wr)) {
            n = send(s, ibuf + ipos, ilen - ipos, 0);
            if (n > 0) ipos += n;
        }
        if (FD_ISSET(s, &rd)) {
            n = recv(s, buf, sizeof(buf), 0);
            if (n == 0) break;
            if (n < 0) { if (Errno() == 35) continue; ok = FALSE; break; }
            if (Write(Output(), buf, n) != n) { ok = FALSE; break; }
        }
    }
    if (ok) rc = RETURN_OK;
shut:
    CloseSocket(s);
out:
    if (nc_broken()) { fprintf(stderr, "rsh: ***Break\n"); rc = RETURN_WARN; }
    CloseLibrary(SocketBase);
    return rc;
}
