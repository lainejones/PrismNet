/*
 * wget - fetch files over HTTP and HTTPS. Part of PrismNet.
 * GPL-3.0-only, see LICENSE.
 *
 *   wget [options] URL [URL ...]
 *
 * Written for PrismNet; it only shares its name and the usual option letters
 * with GNU wget. HTTPS needs AmiSSL 5; plain HTTP needs nothing.
 *
 * A transfer that breaks off is carried on where it stopped, if the server
 * can do that. The file name comes from the URL given, never from the server.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>

#include <exec/types.h>
#include <exec/memory.h>
#include <exec/execbase.h>
#include <dos/dos.h>
#include <proto/exec.h>
#include <proto/dos.h>

#include <sys/socket.h>
#include <netinet/in.h>
#include <netdb.h>
#include <proto/bsdsocket.h>

#ifdef WGET_SSL
#include <proto/amisslmaster.h>
#include <proto/amissl.h>
#include <amissl/amissl.h>
#include <libraries/amisslmaster.h>
#include <libraries/amissl.h>
#endif

static BOOL to_stdout;                      /* -O -: the file goes to the output */
#define NC_ERR (to_stdout ? stderr : stdout)
#include "netclient.h"

static const char ver[] __attribute__((used)) = "$VER: wget 1.0 (23.12.2026) PrismNet";

#define URL_MAX   2048
#define REDIRECTS 8
#define NEED_STACK 65536

struct Url { BOOL tls; int port; char host[128]; char path[URL_MAX]; };

static BOOL quiet, resume, show_headers, no_check;
static const char *out_name, *out_dir, *agent = "PrismNet-wget/1.0";
static ULONG timeout = 60;
static int tries = 5;

static void say(const char *fmt, ...)
{
    va_list ap;
    if (quiet) return;
    va_start(ap, fmt);
    vfprintf(to_stdout ? stderr : stdout, fmt, ap);
    va_end(ap);
    fflush(to_stdout ? stderr : stdout);
}

static void complain(const char *fmt, ...)
{
    va_list ap;
    FILE *f = to_stdout ? stderr : stdout;          /* stderr is lost where there is no window */
    va_start(ap, fmt);
    fprintf(f, "wget: ");
    vfprintf(f, fmt, ap);
    va_end(ap);
    fflush(f);
}

/* AmigaDOS's own words for what went wrong with a file */
static void fault(LONG e)
{
    char b[84];
    if (Fault(e, NULL, b, sizeof(b))) complain("%s\n", b);
}

/* ---- addresses ----------------------------------------------------------- */

static BOOL url_parse(const char *u, struct Url *o)
{
    const char *p = strstr(u, "://"), *end;
    char *c;
    int n;

    o->tls = FALSE;
    if (p) {
        if (!strnicmp(u, "https://", 8)) o->tls = TRUE;
        else if (strnicmp(u, "http://", 7)) return FALSE;
        p += 3;
    } else
        p = u;
    end = p + strcspn(p, "/?#");
    n = end - p;
    if (n <= 0 || n >= (int)sizeof(o->host)) return FALSE;
    memcpy(o->host, p, n);
    o->host[n] = 0;
    if (strchr(o->host, '@')) return FALSE;         /* no names or passwords in a URL */
    o->port = o->tls ? 443 : 80;
    if ((c = strchr(o->host, ':'))) {
        *c++ = 0;
        o->port = atoi(c);
        if (o->port < 1 || o->port > 65535 || !o->host[0]) return FALSE;
    }
    n = strcspn(end, "#");
    if (n + 2 > (int)sizeof(o->path)) return FALSE;
    c = o->path;
    if (*end != '/') *c++ = '/';
    memcpy(c, end, n);
    c[n] = 0;
    for (c = o->path; *c; c++)                      /* one line, one request */
        if ((UBYTE)*c <= ' ' || *c == 127) return FALSE;
    return TRUE;
}

/* where a redirect leads, from the page it was found on */
static BOOL url_follow(const struct Url *from, const char *loc, struct Url *to)
{
    static char full[URL_MAX + 200];
    const char *scheme = from->tls ? "https:" : "http:";
    int n;

    if (strlen(loc) >= URL_MAX) return FALSE;
    if (!strnicmp(loc, "http://", 7) || !strnicmp(loc, "https://", 8))
        return url_parse(loc, to);
    if (loc[0] == '/' && loc[1] == '/')
        sprintf(full, "%s%s", scheme, loc);
    else {
        sprintf(full, "%s//%s:%d", scheme, from->host, from->port);
        if (loc[0] != '/') {
            const char *q = strchr(from->path, '?'), *p = q ? q : from->path + strlen(from->path);
            while (p > from->path && *p != '/') p--;
            n = p - from->path + 1;
            if (strlen(full) + n + strlen(loc) >= sizeof(full)) return FALSE;
            strncat(full, from->path, n);
        } else if (strlen(full) + strlen(loc) >= sizeof(full))
            return FALSE;
        strcat(full, loc);
    }
    return url_parse(full, to);
}

/* ---- the connection: plain or TLS ----------------------------------------- */

static LONG cs = -1;
static UBYTE cbuf[8192];
static LONG cpos, clen;

#ifdef WGET_SSL
struct Library *AmiSSLMasterBase, *AmiSSLBase, *AmiSSLExtBase;
static SSL_CTX *ctx;
static SSL *ssl;
/* RSA first: quick to check on a 68020; everything after a server that has no
 * RSA certificate (the same way as PrismNetUpdate) */
#define SIGALGS_RSA "rsa_pss_rsae_sha256:rsa_pss_rsae_sha384:rsa_pss_rsae_sha512:RSA+SHA256:RSA+SHA384:RSA+SHA512"
#define SIGALGS_ALL SIGALGS_RSA ":ECDSA+SHA256:ECDSA+SHA384:ECDSA+SHA512:ed25519"

static BOOL tls_init(void)
{
    if (ctx) return TRUE;
    if (!(SysBase->AttnFlags & AFF_68020)) {        /* AmiSSL is 68020 code: do not even open it */
        complain("https needs a 68020 or better\n");
        return FALSE;
    }
    if (!AmiSSLMasterBase && !(AmiSSLMasterBase = OpenLibrary((STRPTR)"amisslmaster.library", AMISSLMASTER_MIN_VERSION))) {
        complain("https needs AmiSSL 5 (amisslmaster.library)\n");
        return FALSE;
    }
    if (!AmiSSLBase && OpenAmiSSLTags(AMISSL_V3xx,
                       AmiSSL_UsesOpenSSLStructs, FALSE,
                       AmiSSL_GetAmiSSLBase, (ULONG)&AmiSSLBase,
                       AmiSSL_GetAmiSSLExtBase, (ULONG)&AmiSSLExtBase,
                       AmiSSL_SocketBase, (ULONG)SocketBase,
                       AmiSSL_ErrNoPtr, (ULONG)&errno,
                       TAG_DONE) != 0) {
        complain("AmiSSL would not start\n");
        AmiSSLBase = NULL;
        return FALSE;
    }
    if (!(ctx = SSL_CTX_new(TLS_client_method()))) {
        complain("no SSL context\n");
        return FALSE;
    }
    SSL_CTX_set1_sigalgs_list(ctx, SIGALGS_RSA);
    SSL_CTX_set1_groups_list(ctx, "X25519:P-256:P-384");
    if (!no_check) {
        SSL_CTX_set_default_verify_paths(ctx);      /* AmiSSL:Certs */
        SSL_CTX_set_verify(ctx, SSL_VERIFY_PEER, NULL);
    }
    return TRUE;
}

static void tls_exit(void)
{
    if (ctx) SSL_CTX_free(ctx);
    if (AmiSSLBase) CloseAmiSSL();
    if (AmiSSLMasterBase) CloseLibrary(AmiSSLMasterBase);
    ctx = NULL;
    AmiSSLBase = AmiSSLMasterBase = NULL;
}
#endif

static void conn_close(void)
{
#ifdef WGET_SSL
    if (ssl) {
        if (!nc_broken()) SSL_shutdown(ssl);
        SSL_free(ssl);
        ssl = NULL;
    }
#endif
    if (cs >= 0) CloseSocket(cs);
    cs = -1;
    cpos = clen = 0;
}

static BOOL tcp_open(const struct Url *u)
{
    struct sockaddr_in sa;
    if (!nc_lookup("wget", u->host, &sa)) return FALSE;
    sa.sin_port = u->port;
    if ((cs = socket(AF_INET, SOCK_STREAM, 0)) < 0) {
        complain("no socket (errno %ld)\n", (long)Errno());
        return FALSE;
    }
    nc_timeout(cs, timeout);
    if (connect(cs, (struct sockaddr *)&sa, sizeof(sa)) < 0) {
        if (!nc_interrupted())
            complain("no connection to %s port %d (errno %ld)\n", u->host, u->port, (long)Errno());
        conn_close();
        return FALSE;
    }
    return TRUE;
}

/* fatal: trying again will not help */
static BOOL conn_open(const struct Url *u, BOOL *fatal)
{
    *fatal = FALSE;
#ifdef WGET_SSL
    if (u->tls) {
        static BOOL all_sigs;
        int round;
        long bad = 0;
        if (!tls_init()) { *fatal = TRUE; return FALSE; }
        for (round = 0; round < 2; round++) {
            if (!tcp_open(u)) return FALSE;
            if (!(ssl = SSL_new(ctx))) break;
            SSL_set_tlsext_host_name(ssl, u->host);
            if (!no_check) SSL_set1_host(ssl, u->host);     /* the certificate must be this host's */
            SSL_set_fd(ssl, cs);
            if (SSL_connect(ssl) == 1) return TRUE;
            bad = no_check ? X509_V_OK : SSL_get_verify_result(ssl);
            SSL_free(ssl);                                  /* never got up: no shutdown */
            ssl = NULL;
            conn_close();
            if (nc_broken()) return FALSE;
            if (bad != X509_V_OK || all_sigs) break;
            all_sigs = TRUE;
            SSL_CTX_set1_sigalgs_list(ctx, SIGALGS_ALL);
        }
        if (bad != X509_V_OK) {
            complain("the certificate of %s is not right: %s\n", u->host, X509_verify_cert_error_string(bad));
            complain("AmiSSL:Certs and the clock must be right; --no-check-certificate goes on without the check\n");
            *fatal = TRUE;
        } else
            complain("the TLS handshake with %s failed\n", u->host);
        conn_close();
        return FALSE;
    }
#else
    if (u->tls) {
        complain("this wget was built without https\n");
        *fatal = TRUE;
        return FALSE;
    }
#endif
    return tcp_open(u);
}

static BOOL conn_send(const char *p, int n)
{
#ifdef WGET_SSL
    if (ssl) {
        while (n > 0) {
            int r = SSL_write(ssl, p, n);
            if (r <= 0 || nc_broken()) return FALSE;
            p += r;
            n -= r;
        }
        return TRUE;
    }
#endif
    return nc_send(cs, p, n);
}

/* more input: its length, 0 at the end, -1 broken off */
static LONG conn_fill(void)
{
    LONG n;
    if (nc_broken()) return -1;
#ifdef WGET_SSL
    if (ssl) {
        n = SSL_read(ssl, cbuf, sizeof(cbuf));
        if (n <= 0) n = SSL_get_error(ssl, n) == SSL_ERROR_ZERO_RETURN ? 0 : -1;
    } else
#endif
    {
        n = recv(cs, cbuf, sizeof(cbuf), 0);
        if (n < 0) nc_interrupted();
    }
    cpos = 0;
    clen = n > 0 ? n : 0;
    return n < 0 || nc_broken() ? -1 : n;
}

static BOOL conn_line(char *buf, int n)
{
    int i = 0;
    for (;;) {
        char c;
        if (cpos >= clen && conn_fill() <= 0) return FALSE;
        c = cbuf[cpos++];
        if (c == '\n') break;
        if (c != '\r' && i < n - 1) buf[i++] = c;
    }
    buf[i] = 0;
    return TRUE;
}

/* ---- one file --------------------------------------------------------------- */

static char target[512];
static BPTR file;
static ULONG have;                          /* bytes of the file that are there */
static ULONG total;                         /* its whole size, 0 when unknown */
static ULONG started, shown, start_have;

static void progress(BOOL last)
{
    ULONG now = nc_ticks();
    char r[24];
    if (quiet || to_stdout) return;
    if (!last && (!IsInteractive(Output()) || now - shown < 50)) return;
    shown = now;
    nc_rate(have - start_have, now - started, r);
    if (total && !last)
        printf("\r%lu of %lu KB (%lu%%), %s KB/s  ", (unsigned long)(have / 1024), (unsigned long)(total / 1024),
               (unsigned long)(total < 42000000UL ? have * 100 / total : have / (total / 100)), r);
    else
        printf("%s%lu bytes, %s KB/s      %s", IsInteractive(Output()) ? "\r" : "", (unsigned long)have, r, last ? "\n" : "");
    fflush(stdout);
}

/* 1 written, 0 the disk said no */
static BOOL put(const UBYTE *p, LONG n)
{
    if (Write(file, (APTR)p, n) != n) {
        LONG e = IoErr();
        progress(TRUE);
        complain("cannot write %s\n", to_stdout ? "the output" : target);
        fault(e);
        return FALSE;
    }
    have += n;
    progress(FALSE);
    return TRUE;
}

/* open the target: at its end when carrying on, else empty */
static BOOL target_open(BOOL carry_on)
{
    if (to_stdout) {
        file = Output();
        return TRUE;
    }
    if (file && !carry_on) {
        Close(file);
        file = 0;
    }
    if (!file) {
        file = Open((CONST_STRPTR)target, carry_on ? MODE_OLDFILE : MODE_NEWFILE);
        if (file && carry_on) Seek(file, 0, OFFSET_END);
    }
    if (!file) {
        LONG e = IoErr();
        complain("cannot open %s\n", target);
        fault(e);
        return FALSE;
    }
    return TRUE;
}

static ULONG file_size(const char *name)
{
    static struct FileInfoBlock __attribute__((aligned(4))) fib;
    BPTR l = Lock((CONST_STRPTR)name, ACCESS_READ);
    ULONG n = 0;
    if (l) {
        if (Examine(l, &fib) && fib.fib_DirEntryType < 0) n = fib.fib_Size;
        UnLock(l);
    }
    return n;
}

static BOOL exists(const char *name)
{
    BPTR l = Lock((CONST_STRPTR)name, ACCESS_READ);
    if (l) UnLock(l);
    return l != 0 || IoErr() == ERROR_OBJECT_IN_USE;
}

static BOOL target_name(const struct Url *u)
{
    char name[110], tmp[URL_MAX];
    int n = strcspn(u->path, "?");
    target[0] = 0;
    if (out_dir) {
        if (strlen(out_dir) > 300) return FALSE;
        strcpy(target, out_dir);
    }
    if (out_name) {
        if (strlen(out_name) > 180) return FALSE;
        return AddPart(target, (CONST_STRPTR)out_name, sizeof(target)) != 0;
    }
    memcpy(tmp, u->path, n);
    tmp[n] = 0;
    if (!nc_filename(tmp, name, sizeof(name) - 6)) strcpy(name, "index.html");
    if (!AddPart(target, (CONST_STRPTR)name, sizeof(target) - 6)) return FALSE;
    if (!resume && exists(target)) {                /* never over a file that is there */
        char *e = target + strlen(target);
        for (n = 1; n < 1000; n++) {
            sprintf(e, ".%d", n);
            if (!exists(target)) return TRUE;
        }
        return FALSE;
    }
    return TRUE;
}

enum { GOT, AGAIN, FAILED, MOVED };

/* one request. MOVED: *u is the new address */
static int attempt(struct Url *u, char *line, int linesz)
{
    static char loc[URL_MAX];
    static struct Url next;
    BOOL fatal, chunked = FALSE, has_len = FALSE, ranged = FALSE;
    ULONG length = 0, from = have, whole = 0, got = 0;
    int status, n;

    if (!conn_open(u, &fatal)) return fatal ? FAILED : AGAIN;
    n = sprintf(line, "GET %s HTTP/1.1\r\nHost: %s", u->path, u->host);
    if (u->port != (u->tls ? 443 : 80)) n += sprintf(line + n, ":%d", u->port);
    n += sprintf(line + n, "\r\nUser-Agent: %s\r\nAccept: */*\r\nAccept-Encoding: identity\r\n", agent);
    if (from) n += sprintf(line + n, "Range: bytes=%lu-\r\n", (unsigned long)from);
    n += sprintf(line + n, "Connection: close\r\n\r\n");
    if (!conn_send(line, n)) return AGAIN;

    do {                                            /* 100 Continue and the like come first */
        if (!conn_line(line, linesz)) return AGAIN;
        if (strncmp(line, "HTTP/", 5) || !strchr(line, ' ')) {
            complain("%s does not answer in HTTP\n", u->host);
            return FAILED;
        }
        if (show_headers) say("%s\n", line);
        status = atoi(strchr(line, ' ') + 1);
        if (status / 100 != 2 && status / 100 != 3 && status / 100 != 1 && status != 416)
            complain("%s%s: %s\n", u->host, u->path, strchr(line, ' ') + 1);
        loc[0] = 0;
        for (;;) {
            char *v;
            if (!conn_line(line, linesz)) return AGAIN;
            if (!line[0]) break;
            if (show_headers) say("  %s\n", line);
            if (!(v = strchr(line, ':'))) continue;
            *v++ = 0;
            while (*v == ' ' || *v == '\t') v++;
            if (!stricmp(line, "Content-Length")) { length = strtoul(v, NULL, 10); has_len = TRUE; }
            else if (!stricmp(line, "Transfer-Encoding")) chunked = !strnicmp(v, "chunked", 7);
            else if (!stricmp(line, "Location")) { strncpy(loc, v, sizeof(loc) - 1); loc[sizeof(loc) - 1] = 0; }
            else if (!stricmp(line, "Content-Range") && !strnicmp(v, "bytes ", 6)) {
                char *t = strchr(v, '/');
                ranged = strtoul(v + 6, NULL, 10) == from && v[6] != '*';
                if (t && t[1] != '*') whole = strtoul(t + 1, NULL, 10);
            }
        }
    } while (status / 100 == 1);

    if (status == 301 || status == 302 || status == 303 || status == 307 || status == 308) {
        if (!loc[0] || !url_follow(u, loc, &next)) {
            complain("a redirect that leads nowhere: %s\n", loc);
            return FAILED;
        }
        if (u->tls && !next.tls) say("wget: note: from https to plain http\n");
        *u = next;
        return MOVED;
    }
    if (status == 416 && from) {                    /* nothing after what is there */
        if (whole && whole != from) {
            complain("%s is another file than the server's (%lu bytes here, %lu there)\n", target,
                     (unsigned long)from, (unsigned long)whole);
            return FAILED;
        }
        total = from;
        say("wget: %s is complete already\n", target);
        return GOT;
    }
    if (status / 100 != 2) return status == 408 || status == 429 || status >= 500 ? AGAIN : FAILED;

    if (from && status == 206 && ranged) {
        if (total && whole && whole != total) {
            complain("the file changed on the server\n");
            return FAILED;
        }
        total = whole ? whole : has_len ? from + length : 0;
        if (!target_open(TRUE)) return FAILED;
    } else {
        if (from && to_stdout) {
            complain("broken off, and the server cannot carry on\n");
            return FAILED;
        }
        if (from) say("wget: the server cannot carry on; from the start\n");
        have = start_have = 0;
        total = has_len && !chunked ? length : 0;
        if (!target_open(FALSE)) return FAILED;
    }

    if (chunked) {
        for (;;) {
            ULONG left;
            char *e;
            if (!conn_line(line, linesz)) return AGAIN;
            left = strtoul(line, &e, 16);
            if (e == line) return AGAIN;
            if (!left) return GOT;
            while (left) {
                LONG m;
                if (cpos >= clen && conn_fill() <= 0) return AGAIN;
                m = clen - cpos;
                if ((ULONG)m > left) m = left;
                if (!put(cbuf + cpos, m)) return FAILED;
                cpos += m;
                left -= m;
            }
            if (!conn_line(line, linesz)) return AGAIN;
        }
    }
    while (!has_len || got < length) {
        LONG m, r = 1;
        if (cpos >= clen && (r = conn_fill()) <= 0) {
            if (r == 0 && !has_len) return GOT;     /* the end is the only sign of it */
            return AGAIN;
        }
        m = clen - cpos;
        if (has_len && (ULONG)m > length - got) m = length - got;
        if (!put(cbuf + cpos, m)) return FAILED;
        cpos += m;
        got += m;
    }
    return GOT;
}

static BOOL fetch(const char *address)
{
    static struct Url u, first;
    static char line[URL_MAX + 700];
    int moves = 0, t = 0, r;

    if (!url_parse(address, &first)) {
        if (!strnicmp(address, "ftp://", 6)) complain("for ftp:// use: ftp %s\n", address);
        else complain("not an address I can use: %s\n", address);
        return FALSE;
    }
    if (!to_stdout && !target_name(&first)) {
        complain("no usable file name for %s\n", address);
        return FALSE;
    }
    u = first;
    file = 0;
    total = 0;
    have = resume && !to_stdout ? file_size(target) : 0;
    start_have = have;
    started = shown = nc_ticks();
    say("%s -> %s\n", address, to_stdout ? "output" : target);
    for (;;) {
        ULONG before = have;
        r = attempt(&u, line, sizeof(line));
        conn_close();
        if (nc_broken()) {
            say("\n");
            complain("stopped%s\n", have && !to_stdout ? "; wget -c carries on from here" : "");
            r = FAILED;
            break;
        }
        if (r == MOVED) {
            if (++moves > REDIRECTS) {
                complain("too many redirects\n");
                r = FAILED;
                break;
            }
            continue;
        }
        if (r != AGAIN) break;
        if (have > before) t = 0;                   /* it got further: a fresh count */
        if (++t >= tries) {
            complain("given up after %d tries\n", tries);
            r = FAILED;
            break;
        }
        say("\nwget: broken off at %lu bytes, once more\n", (unsigned long)have);
        Delay(50 * t);
    }
    if (file && !to_stdout) Close(file);
    file = 0;
    if (r == GOT) progress(TRUE);
    return r == GOT;
}

/* ---- main --------------------------------------------------------------------- */

static void usage(void)
{
    printf("wget [options] URL [URL ...]    fetch files over http and https\n"
           "  -O file   write to this file (- : to the output)\n"
           "  -P drawer put the files there\n"
           "  -c        carry on with a file that is partly there\n"
           "  -q        say nothing but errors\n"
           "  -S        show the server's answer\n"
           "  -t n      tries without getting further (5; 1 = once)\n"
           "  -T secs   give up waiting after this long (60)\n"
           "  -U name   the User-Agent to send\n"
           "  --no-check-certificate   https without checking who answers\n");
}

static int g_argc;
static char **g_argv;

static int wget_main(void)
{
    int i, urls = 0, bad = 0;
    const char *const *av = (const char *const *)g_argv;
    static const char *list[64];

    for (i = 1; i < g_argc; i++) {
        const char *a = av[i], *v = NULL;
        if (a[0] != '-' || !a[1]) {
            if (urls < 64) list[urls++] = a;
            else { complain("too many addresses\n"); return RETURN_ERROR; }
            continue;
        }
        if (!strcmp(a, "--no-check-certificate")) { no_check = TRUE; continue; }
        if (!strcmp(a, "--help") || !strcmp(a, "-h")) { usage(); return RETURN_OK; }
        if (strchr("OPtTU", a[1])) {
            v = a[2] ? a + 2 : i + 1 < g_argc ? av[++i] : NULL;
            if (!v) { complain("%s needs a value\n", a); return RETURN_ERROR; }
        } else if (a[2]) { complain("unknown option %s\n", a); return RETURN_ERROR; }
        switch (a[1]) {
        case 'O': out_name = v; to_stdout = !strcmp(v, "-"); break;
        case 'P': out_dir = v; break;
        case 't': tries = atoi(v); if (tries < 1) tries = 1; break;
        case 'T': timeout = atoi(v); if (timeout < 1) timeout = 1; break;
        case 'U':
            agent = v;
            if (strlen(v) > 200 || strpbrk(v, "\r\n")) { complain("not a usable -U\n"); return RETURN_ERROR; }
            break;
        case 'c': resume = TRUE; break;
        case 'q': quiet = TRUE; break;
        case 'S': show_headers = TRUE; break;
        default: complain("unknown option %s\n", a); return RETURN_ERROR;
        }
    }
    if (!urls) { usage(); return RETURN_WARN; }
    if (out_name && urls > 1) { complain("-O is for one address\n"); return RETURN_ERROR; }
    if (!(SocketBase = OpenLibrary((CONST_STRPTR)"bsdsocket.library", 4))) {
        complain("no TCP/IP stack (bsdsocket.library)\n");
        return RETURN_FAIL;
    }
    for (i = 0; i < urls && !nc_broken(); i++)
        if (!fetch(list[i])) bad++;
#ifdef WGET_SSL
    tls_exit();
#endif
    CloseLibrary(SocketBase);
    return bad || i < urls ? RETURN_ERROR : RETURN_OK;
}

/* AmiSSL needs far more stack than a Shell gives (see tools/update/update.c);
 * across the swap only globals are used */
static struct StackSwapStruct swap;
static APTR swapMem;
static int swapRc;

int main(int argc, char **argv)
{
    struct Task *me = FindTask(NULL);
    g_argc = argc;
    g_argv = argv;
    if (argc == 0) return RETURN_FAIL;              /* from the Workbench: nothing to do */
    if ((ULONG)me->tc_SPUpper - (ULONG)me->tc_SPLower >= NEED_STACK - 4096)
        return wget_main();
    if (!(swapMem = AllocVec(NEED_STACK, MEMF_ANY))) {
        complain("not enough memory for its stack\n");
        return RETURN_FAIL;
    }
    swap.stk_Lower = swapMem;
    swap.stk_Upper = (ULONG)swapMem + NEED_STACK;
    swap.stk_Pointer = (APTR)swap.stk_Upper;
    StackSwap(&swap);
    swapRc = wget_main();
    StackSwap(&swap);
    FreeVec(swapMem);
    return swapRc;
}
