/*
 * PrismNet network clients - shared helpers (wget, ftp, rsh).
 * GPL-3.0-only, see LICENSE.
 *
 * Plain bsdsocket.library clients: they work with any AmiTCP-compatible stack.
 */
#ifndef PRISMNET_NETCLIENT_H
#define PRISMNET_NETCLIENT_H

/* Ctrl-C is handled here: sockets and files are closed on the way out */
void __chkabort(void) {}

struct Library *SocketBase;

/* where error messages go: a tool whose output is data says stderr */
#ifndef NC_ERR
#define NC_ERR stdout
#endif

#define NC_EINTR 4

/* Ctrl-C stays set, so every loop on the way out sees it */
static BOOL nc_broken(void)
{
    return (SetSignal(0, 0) & SIGBREAKF_CTRL_C) != 0;
}

/* after a failed socket call: the stack may have used the signal up */
static BOOL nc_interrupted(void)
{
    if (Errno() == NC_EINTR)
        SetSignal(SIGBREAKF_CTRL_C, SIGBREAKF_CTRL_C);
    return nc_broken();
}

static __attribute__((unused)) void nc_timeout(LONG s, ULONG secs)
{
    ULONG tv[2];                    /* a timeval */
    tv[0] = secs;
    tv[1] = 0;
    setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, tv, sizeof(tv));
    setsockopt(s, SOL_SOCKET, SO_SNDTIMEO, tv, sizeof(tv));
}

static __attribute__((unused)) BOOL nc_lookup(const char *tool, const char *host, struct sockaddr_in *sa)
{
    struct hostent *he = gethostbyname((STRPTR)host);
    memset(sa, 0, sizeof(*sa));
    if (!he || he->h_length != 4) {
        fprintf(NC_ERR, "%s: unknown host %s\n", tool, host);
        return FALSE;
    }
    sa->sin_len = sizeof(*sa);
    sa->sin_family = AF_INET;
    memcpy(&sa->sin_addr, he->h_addr_list[0], 4);
    return TRUE;
}

static __attribute__((unused)) BOOL nc_send(LONG s, const void *data, LONG n)
{
    const UBYTE *p = data;
    while (n > 0) {
        LONG r = send(s, (APTR)p, n, 0);
        if (r <= 0) {
            nc_interrupted();
            return FALSE;
        }
        p += r;
        n -= r;
    }
    return TRUE;
}

/* a time in 1/50 s, for rates and progress; wraps after months */
static __attribute__((unused)) ULONG nc_ticks(void)
{
    struct DateStamp d;
    DateStamp(&d);
    return (ULONG)d.ds_Days * 4320000UL + (ULONG)d.ds_Minute * 3000UL + (ULONG)d.ds_Tick;
}

/* KB/s with one decimal */
static __attribute__((unused)) void nc_rate(ULONG bytes, ULONG ticks, char *out)
{
    ULONG kb10 = bytes / 102, r;        /* tenths of a KB, near enough */
    if (!ticks) ticks = 1;
    r = kb10 < 80000000UL ? kb10 * 50 / ticks : kb10 / ticks * 50;
    sprintf(out, "%lu.%lu", (unsigned long)(r / 10), (unsigned long)(r % 10));
}

/* A name from the network as a file name here: only its last part, and
 * nothing AmigaDOS reads as a path (a server must not choose a drawer).
 * FALSE when nothing usable is left. */
static __attribute__((unused)) BOOL nc_filename(const char *from, char *out, int n)
{
    const char *p, *base = from;
    int i = 0;
    for (p = from; *p; p++)
        if (*p == '/' || *p == '\\')
            base = p + 1;
    for (p = base; *p && i < n - 1 && i < 100; p++) {
        UBYTE c = (UBYTE)*p;
        out[i++] = c == ':' || c < 32 || c == 127 ? '_' : c;
    }
    out[i] = 0;
    return i > 0 && strcmp(out, ".") && strcmp(out, "..");
}

#endif
