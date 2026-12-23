/*
 * ftp - a file transfer client. Part of PrismNet.
 * GPL-3.0-only, see LICENSE.
 *
 *   ftp [-n] [-v] [HOST [PORT]]         commands from the Shell or a script
 *   ftp ftp://[user@]host[:port]/file   fetch one file and end
 *
 * Passive mode only (EPSV, then PASV): nothing has to reach this machine from
 * outside. The data connection always goes to the host the control connection
 * is with, whatever address the server names. FTP sends everything, the
 * password too, as plain text.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>

#include <exec/types.h>
#include <exec/memory.h>
#include <dos/dos.h>
#include <dos/dosasl.h>
#include <proto/exec.h>
#include <proto/dos.h>

#include <sys/socket.h>
#include <netinet/in.h>
#include <netdb.h>
#include <proto/bsdsocket.h>

#include "netclient.h"

static const char ver[] __attribute__((used)) = "$VER: ftp 1.0 (23.12.2026) PrismNet";

#define LINE 1024

static LONG ctl = -1;
static struct sockaddr_in peer;
static UBYTE cbuf[1024], dbuf[16384];
static LONG cpos, clen;
static char reply[LINE];                /* the last line of the last answer */
static BOOL verbose, ascii, no_login, interactive, no_epsv, ask;
static int errors;
static int type_now = -1;            /* what the server was told last: text 1, binary 0 */

/* ---- the control connection ------------------------------------------------ */

static void drop(void)
{
    if (ctl >= 0) CloseSocket(ctl);
    ctl = -1;
    cpos = clen = 0;
}

static BOOL ctl_line(char *b, int n)
{
    int i = 0;
    for (;;) {
        char c;
        if (cpos >= clen) {
            cpos = 0;
            clen = recv(ctl, cbuf, sizeof(cbuf), 0);
            if (clen <= 0 || nc_broken()) {
                if (clen < 0) nc_interrupted();
                clen = 0;
                return FALSE;
            }
        }
        c = cbuf[cpos++];
        if (c == '\n') break;
        if (c != '\r' && i < n - 1) b[i++] = c;
    }
    b[i] = 0;
    return TRUE;
}

/* an answer, of one line or many ("230-..." up to "230 "): its code, 0 when the
 * connection is gone. Shown when it is an error, or with verbose. */
static int answer(BOOL show)
{
    char code[4];
    int n;
    if (ctl < 0) return 0;
    if (!ctl_line(reply, sizeof(reply))) goto gone;
    if (!isdigit((UBYTE)reply[0]) || !isdigit((UBYTE)reply[1]) || !isdigit((UBYTE)reply[2])) goto gone;
    memcpy(code, reply, 3);
    code[3] = 0;
    n = atoi(code);
    if (verbose || show || n >= 400) printf("%s\n", reply);
    if (reply[3] == '-')
        do {
            if (!ctl_line(reply, sizeof(reply))) goto gone;
            if (verbose || show || n >= 400) printf("%s\n", reply);
        } while (strncmp(reply, code, 3) || reply[3] != ' ');
    if (n == 421) { drop(); return 0; }
    return n;
gone:
    if (!nc_broken()) printf("ftp: the connection is gone\n");
    drop();
    return 0;
}

static BOOL tell(const char *cmd, const char *arg)
{
    static char out[LINE + 16];
    if (ctl < 0) { printf("ftp: not connected\n"); return FALSE; }
    if (arg && (strlen(arg) > LINE - 16 || strpbrk(arg, "\r\n"))) { printf("ftp: name too long\n"); return FALSE; }
    sprintf(out, arg ? "%s %s\r\n" : "%s\r\n", cmd, arg);
    if (verbose) printf("---> %s %s\n", cmd, !arg ? "" : strcmp(cmd, "PASS") ? arg : "...");
    if (nc_send(ctl, out, strlen(out))) return TRUE;
    printf("ftp: the connection is gone\n");
    drop();
    return FALSE;
}

static int ask_server(const char *cmd, const char *arg, BOOL show)
{
    return tell(cmd, arg) ? answer(show) : 0;
}

/* ---- the data connection ---------------------------------------------------- */

static LONG data_open(void)
{
    struct sockaddr_in a = peer;
    LONG s;
    int port = 0, r;
    char *p;

    if (!no_epsv) {
        r = ask_server("EPSV", NULL, FALSE);
        if (r == 229 && (p = strchr(reply, '(')) && p[1] && p[1] == p[2] && p[2] == p[3]) port = atoi(p + 4);
        else no_epsv = TRUE;                        /* an old server: do not ask again */
        if (!r) return -1;
    }
    if (!port) {
        int v[6], i;
        r = ask_server("PASV", NULL, FALSE);
        if (r != 227) return -1;
        for (p = reply + 4; *p && !isdigit((UBYTE)*p); p++) ;
        for (i = 0; i < 6; i++) {
            v[i] = strtol(p, &p, 10);
            if (*p == ',') p++;
            else if (i < 5) break;
        }
        if (i == 6) port = (v[4] & 255) * 256 + (v[5] & 255);
    }
    if (port < 1 || port > 65535) { printf("ftp: cannot read the server's port: %s\n", reply); return -1; }
    a.sin_port = port;
    if ((s = socket(AF_INET, SOCK_STREAM, 0)) < 0) return -1;
    nc_timeout(s, 120);
    if (connect(s, (struct sockaddr *)&a, sizeof(a)) < 0) {
        nc_interrupted();
        printf("ftp: no data connection (port %d)\n", port);
        CloseSocket(s);
        return -1;
    }
    return s;
}

static BOOL set_type(BOOL text)
{
    if (type_now == text) return TRUE;
    if (ask_server("TYPE", text ? "A" : "I", FALSE) != 200) return FALSE;
    type_now = text;
    return TRUE;
}

static void result(ULONG bytes, ULONG t0)
{
    char r[24];
    nc_rate(bytes, nc_ticks() - t0, r);
    printf("%lu bytes, %s KB/s\n", (unsigned long)bytes, r);
}

/* a list or a file from the server, to out. text: CRLF becomes LF */
static BOOL fetch(const char *cmd, const char *arg, BPTR out, BOOL text, BOOL stats)
{
    LONG s, n;
    ULONG got = 0, t0 = nc_ticks();
    BOOL ok = TRUE;
    int r;

    if (!set_type(text) || (s = data_open()) < 0) return FALSE;
    r = ask_server(cmd, arg, FALSE);
    if (r != 125 && r != 150) { CloseSocket(s); return FALSE; }
    while ((n = recv(s, dbuf, sizeof(dbuf), 0)) > 0) {
        LONG w = n;
        if (text) {
            LONG i;
            for (i = w = 0; i < n; i++) if (dbuf[i] != '\r') dbuf[w++] = dbuf[i];
        }
        if (Write(out, dbuf, w) != w) {
            PrintFault(IoErr(), (CONST_STRPTR)"ftp");
            ok = FALSE;
            break;
        }
        got += n;
        if (nc_broken()) { ok = FALSE; break; }
    }
    if (n < 0) { nc_interrupted(); ok = FALSE; }
    CloseSocket(s);
    if (nc_broken()) { drop(); return FALSE; }      /* the answers would be out of step */
    r = answer(FALSE);
    if (r / 100 != 2) ok = FALSE;
    if (ok && stats) result(got, t0);
    return ok;
}

static BOOL send_file(const char *local, const char *remote)
{
    static UBYTE wide[2 * sizeof(dbuf)];
    BPTR in = Open((CONST_STRPTR)local, MODE_OLDFILE);
    LONG s, n;
    ULONG sent = 0, t0 = nc_ticks();
    BOOL ok = TRUE;
    int r;

    if (!in) { PrintFault(IoErr(), (CONST_STRPTR)local); return FALSE; }
    if (!set_type(ascii) || (s = data_open()) < 0) { Close(in); return FALSE; }
    r = ask_server("STOR", remote, FALSE);
    if (r != 125 && r != 150) { CloseSocket(s); Close(in); return FALSE; }
    while ((n = Read(in, dbuf, sizeof(dbuf))) > 0) {
        UBYTE *p = dbuf;
        if (ascii) {
            LONG i, w = 0;
            for (i = 0; i < n; i++) { if (dbuf[i] == '\n') wide[w++] = '\r'; wide[w++] = dbuf[i]; }
            p = wide;
            n = w;
        }
        if (!nc_send(s, p, n)) { ok = FALSE; break; }
        sent += n;
        if (nc_broken()) { ok = FALSE; break; }
    }
    if (n < 0) { PrintFault(IoErr(), (CONST_STRPTR)local); ok = FALSE; }
    CloseSocket(s);
    Close(in);
    if (nc_broken()) { drop(); return FALSE; }
    if (answer(FALSE) / 100 != 2) ok = FALSE;
    if (ok) result(sent, t0);
    return ok;
}

/* into NAME.part first: a transfer that breaks off leaves the old file alone */
static BOOL get_file(const char *remote, const char *local)
{
    static char part[300];
    BPTR out;
    BOOL ok;
    if (strlen(local) > sizeof(part) - 8) { printf("ftp: name too long\n"); return FALSE; }
    sprintf(part, "%s.part", local);
    if (!(out = Open((CONST_STRPTR)part, MODE_NEWFILE))) { PrintFault(IoErr(), (CONST_STRPTR)part); return FALSE; }
    printf("%s -> %s\n", remote, local);
    ok = fetch("RETR", remote, out, ascii, TRUE);
    if (!Close(out)) ok = FALSE;
    if (ok) {
        DeleteFile((CONST_STRPTR)local);
        if (!Rename((CONST_STRPTR)part, (CONST_STRPTR)local)) { PrintFault(IoErr(), (CONST_STRPTR)local); ok = FALSE; }
    } else
        DeleteFile((CONST_STRPTR)part);
    return ok;
}

/* ---- the Shell side ----------------------------------------------------------- */

static BOOL read_line(const char *prompt, char *b, int n, BOOL hide)
{
    int i = 0;
    if (interactive && prompt) { printf("%s", prompt); fflush(stdout); }
    if (hide && interactive) {                      /* a password: no echo */
        SetMode(Input(), 1);
        for (;;) {
            UBYTE c;
            if (Read(Input(), &c, 1) != 1 || c == 3) { SetMode(Input(), 0); printf("\n"); return FALSE; }
            if (c == '\r' || c == '\n') break;
            if (c == 8 || c == 127) { if (i) i--; }
            else if (i < n - 1) b[i++] = c;
        }
        SetMode(Input(), 0);
        printf("\n");
        b[i] = 0;
        return TRUE;
    }
    if (!FGets(Input(), b, n - 1)) return FALSE;
    b[strcspn(b, "\r\n")] = 0;
    return TRUE;
}

/* words, with "quotes" for names with spaces */
static int split(char *p, char **w, int max)
{
    int n = 0;
    while (n < max) {
        while (*p == ' ' || *p == '\t') p++;
        if (!*p) break;
        if (*p == '"') {
            w[n++] = ++p;
            while (*p && *p != '"') p++;
        } else {
            w[n++] = p;
            while (*p && *p != ' ' && *p != '\t') p++;
        }
        if (*p) *p++ = 0;
    }
    return n;
}

static BOOL yes(const char *what, const char *name)
{
    char q[300], a[8];
    if (!ask || !interactive) return TRUE;
    sprintf(q, "%.20s %.200s? [y/n] ", what, name);
    return read_line(q, a, sizeof(a), FALSE) && (a[0] == 'y' || a[0] == 'Y');
}

static BOOL login(const char *user, const char *pass)
{
    char u[128], p[128];
    int r;
    BOOL ok;
    if (!user) {
        if (!read_line("Name (empty: anonymous): ", u, sizeof(u), FALSE)) return FALSE;
        user = u[0] ? u : "anonymous";
    }
    r = ask_server("USER", user, FALSE);
    if (r == 331) {
        if (!pass) {
            if (!strcmp(user, "anonymous")) pass = "amiga@";
            else if (!read_line("Password: ", p, sizeof(p), TRUE)) return FALSE;
            else pass = p;
        }
        r = ask_server("PASS", pass, FALSE);
        memset(p, 0, sizeof(p));
    }
    ok = r == 230 || r == 202;
    if (ok) printf("Logged in as %s\n", user);
    return ok;
}

static BOOL connect_to(const char *host, int port)
{
    int r;
    if (ctl >= 0) { printf("ftp: still connected; close first\n"); return FALSE; }
    if (port < 1 || port > 65535 || !nc_lookup("ftp", host, &peer)) return FALSE;
    peer.sin_port = port;
    if ((ctl = socket(AF_INET, SOCK_STREAM, 0)) < 0) return FALSE;
    nc_timeout(ctl, 120);
    no_epsv = FALSE;
    type_now = -1;
    if (connect(ctl, (struct sockaddr *)&peer, sizeof(peer)) < 0) {
        if (!nc_interrupted()) printf("ftp: no connection to %s port %d (errno %ld)\n", host, port, (long)Errno());
        drop();
        return FALSE;
    }
    do r = answer(FALSE); while (r == 120);
    if (r != 220) { drop(); return FALSE; }
    printf("Connected to %s\n", host);
    return TRUE;
}

static BOOL open_and_login(const char *host, int port, const char *user, const char *pass)
{
    return connect_to(host, port) && (no_login || login(user, pass));
}

/* mget: the server's list of names goes to a file in T: first */
static BOOL mget(const char *pattern)
{
    char tmp[40], line[LINE], name[110];
    BPTR f;
    BOOL ok;
    sprintf(tmp, "T:ftp-%lx", (unsigned long)FindTask(NULL));
    if (!(f = Open((CONST_STRPTR)tmp, MODE_NEWFILE))) { PrintFault(IoErr(), (CONST_STRPTR)tmp); return FALSE; }
    ok = fetch("NLST", pattern, f, TRUE, FALSE);
    Close(f);
    if (ok && (f = Open((CONST_STRPTR)tmp, MODE_OLDFILE))) {
        while (!nc_broken() && ctl >= 0 && FGets(f, line, sizeof(line) - 1)) {
            line[strcspn(line, "\r\n")] = 0;
            if (!line[0]) continue;
            if (!nc_filename(line, name, sizeof(name))) { printf("ftp: skipped: %s\n", line); ok = FALSE; continue; }
            if (yes("get", line) && !get_file(line, name)) ok = FALSE;
        }
        Close(f);
    }
    DeleteFile((CONST_STRPTR)tmp);
    return ok;
}

static BOOL mput(const char *pattern)
{
    struct AnchorPath *ap = AllocVec(sizeof(*ap) + 300, MEMF_CLEAR);
    BOOL ok = TRUE;
    LONG e;
    if (!ap) return FALSE;
    ap->ap_Strlen = 300;
    ap->ap_BreakBits = SIGBREAKF_CTRL_C;
    for (e = MatchFirst((CONST_STRPTR)pattern, ap); !e && !nc_broken() && ctl >= 0; e = MatchNext(ap)) {
        if (ap->ap_Info.fib_DirEntryType > 0) continue;
        if (!yes("put", ap->ap_Buf)) continue;
        printf("%s -> %s\n", ap->ap_Buf, ap->ap_Info.fib_FileName);
        if (!send_file(ap->ap_Buf, ap->ap_Info.fib_FileName)) ok = FALSE;
    }
    if (e && e != ERROR_NO_MORE_ENTRIES) { PrintFault(e, (CONST_STRPTR)pattern); ok = FALSE; }
    MatchEnd(ap);
    FreeVec(ap);
    return ok;
}

static BOOL local_cd(const char *to)
{
    char b[256];
    BPTR l;
    static struct FileInfoBlock __attribute__((aligned(4))) fib;
    if (to) {
        if (!(l = Lock((CONST_STRPTR)to, ACCESS_READ))) { PrintFault(IoErr(), (CONST_STRPTR)to); return FALSE; }
        if (!Examine(l, &fib) || fib.fib_DirEntryType < 0) { printf("ftp: %s is not a drawer\n", to); UnLock(l); return FALSE; }
        UnLock(CurrentDir(l));
    }
    l = Lock((CONST_STRPTR)"", ACCESS_READ);
    if (l && NameFromLock(l, b, sizeof(b))) printf("Local drawer: %s\n", b);
    if (l) UnLock(l);
    return TRUE;
}

static void help(void)
{
    printf("open host [port]    connect                close           end the connection\n"
           "user name           log in                 bye, quit       end ftp\n"
           "ls, dir [name]      list                   pwd             where am I there\n"
           "cd drawer           change there           lcd [drawer]    change here\n"
           "get file [as]       fetch a file           put file [as]   send a file\n"
           "mget pattern        fetch several          mput pattern    send several (#? etc.)\n"
           "delete file         delete there           rename old new  rename there\n"
           "mkdir drawer        make there             rmdir drawer    remove there\n"
           "binary, ascii       how files are sent     prompt          ask for each of several\n"
           "quote command       send as it is          verbose         show the talk\n"
           "A name with spaces goes in \"quotes\".\n");
}

/* 0: leave */
static int command(char *line)
{
    char *w[4];
    int n = split(line, w, 4);
    BOOL ok = TRUE;
    const char *a, *b;
    char base[110];

    if (!n || w[0][0] == ';' || w[0][0] == '#') return 1;
    a = n > 1 ? w[1] : NULL;
    b = n > 2 ? w[2] : NULL;
#define IS(x) !stricmp(w[0], x)
#define NEED(x) if (!(x)) { printf("ftp: %s needs more; see help\n", w[0]); errors++; return 1; }
    if (IS("bye") || IS("quit") || IS("exit")) return 0;
    else if (IS("help") || IS("?")) help();
    else if (IS("open")) { NEED(a); ok = open_and_login(a, b ? atoi(b) : 21, NULL, NULL); }
    else if (IS("user")) { NEED(a); ok = login(a, b); }
    else if (IS("close") || IS("disconnect")) { if (ctl >= 0) { ask_server("QUIT", NULL, FALSE); drop(); } }
    else if (IS("binary") || IS("bin") || IS("image")) { ascii = FALSE; printf("Files are sent as they are.\n"); }
    else if (IS("ascii")) { ascii = TRUE; printf("Files are sent as text: line ends are changed.\n"); }
    else if (IS("prompt")) { ask = !ask; printf("Ask for each file: %s\n", ask ? "yes" : "no"); }
    else if (IS("verbose")) { verbose = !verbose; printf("Show the talk: %s\n", verbose ? "yes" : "no"); }
    else if (IS("lcd")) ok = local_cd(a);
    else if (ctl < 0) { printf("ftp: not connected, or no such command (help)\n"); ok = FALSE; }
    else if (IS("ls") || IS("dir") || IS("list")) { fflush(stdout); ok = fetch("LIST", a, Output(), TRUE, FALSE); }
    else if (IS("cd")) { NEED(a); ok = (strcmp(a, "..") ? ask_server("CWD", a, FALSE) : ask_server("CDUP", NULL, FALSE)) / 100 == 2; }
    else if (IS("pwd")) ok = ask_server("PWD", NULL, TRUE) == 257;
    else if (IS("get") || IS("recv")) {
        NEED(a);
        if (!b && nc_filename(a, base, sizeof(base))) b = base;
        NEED(b);
        ok = get_file(a, b);
    }
    else if (IS("put") || IS("send")) {
        NEED(a);
        if (!b) b = (const char *)FilePart((CONST_STRPTR)a);
        printf("%s -> %s\n", a, b);
        ok = send_file(a, b);
    }
    else if (IS("mget")) { NEED(a); ok = mget(a); }
    else if (IS("mput")) { NEED(a); ok = mput(a); }
    else if (IS("delete") || IS("del") || IS("rm")) { NEED(a); ok = ask_server("DELE", a, FALSE) / 100 == 2; }
    else if (IS("mkdir")) { NEED(a); ok = ask_server("MKD", a, FALSE) / 100 == 2; }
    else if (IS("rmdir")) { NEED(a); ok = ask_server("RMD", a, FALSE) / 100 == 2; }
    else if (IS("rename")) { NEED(b); ok = ask_server("RNFR", a, FALSE) == 350 && ask_server("RNTO", b, FALSE) / 100 == 2; }
    else if (IS("quote")) {
        char all[LINE] = "";
        int i;
        NEED(a);
        for (i = 2; i < n; i++) { if (i > 2) strcat(all, " "); strncat(all, w[i], 250); }
        ok = ask_server(a, all[0] ? all : NULL, TRUE) != 0;
    }
    else { printf("ftp: no such command: %s (help)\n", w[0]); ok = FALSE; }
    if (!ok) errors++;
    return 1;
}

/* ftp://[user[:password]@]host[:port]/path */
static BOOL from_url(const char *u)
{
    char host[256], name[110], *at, *c, *user = NULL, *pass = NULL;
    const char *p = u + 6, *slash = strchr(p, '/');
    int n = slash ? slash - p : 0, port = 21;
    BOOL ok;
    if (!slash || !slash[1] || n <= 0 || n >= (int)sizeof(host) || !nc_filename(slash, name, sizeof(name))) {
        printf("ftp: use ftp://host/file\n");
        return FALSE;
    }
    memcpy(host, p, n);
    host[n] = 0;
    c = host;
    if ((at = strrchr(host, '@'))) {
        *at = 0;
        user = host;
        c = at + 1;
        if ((pass = strchr(user, ':'))) *pass++ = 0;
    }
    if ((at = strchr(c, ':'))) { *at = 0; port = atoi(at + 1); }
    ok = open_and_login(c, port, user ? user : "anonymous", pass) && get_file(slash + 1, name);
    if (ctl >= 0) ask_server("QUIT", NULL, FALSE);
    drop();
    return ok;
}

int main(int argc, char **argv)
{
    static char line[LINE];
    const char *host = NULL;
    int i, port = 21, rc = RETURN_OK;
    BPTR start, now;

    if (argc == 0) return RETURN_FAIL;
    for (i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "-n")) no_login = TRUE;
        else if (!strcmp(argv[i], "-v")) verbose = TRUE;
        else if (argv[i][0] == '-' || !strcmp(argv[i], "?")) {
            printf("ftp [-n] [-v] [HOST [PORT]]       -n: do not log in, -v: show the talk\n"
                   "ftp ftp://[user@]host/file        fetch one file\n\nCommands:\n");
            help();
            return RETURN_OK;
        } else if (!host) host = argv[i];
        else port = atoi(argv[i]);
    }
    if (!(SocketBase = OpenLibrary((CONST_STRPTR)"bsdsocket.library", 4))) {
        printf("ftp: no TCP/IP stack (bsdsocket.library)\n");
        return RETURN_FAIL;
    }
    Flush(Input());                     /* the Shell leaves our arguments in its buffer */
    interactive = IsInteractive(Input()) != 0;
    ask = interactive;
    start = Lock((CONST_STRPTR)"", ACCESS_READ);        /* lcd works on a lock of our own */
    now = CurrentDir(start);
    if (host && !strnicmp(host, "ftp://", 6)) {
        if (!from_url(host)) rc = RETURN_ERROR;
    } else {
        if (host && !open_and_login(host, port, NULL, NULL)) {
            errors++;
            if (!interactive) goto out;                 /* a script has nothing to work with */
        }
        while (!nc_broken()) {
            fflush(stdout);
            if (!read_line("ftp> ", line, sizeof(line), FALSE) || !command(line)) break;
            fflush(stdout);
        }
        if (ctl >= 0 && !nc_broken()) ask_server("QUIT", NULL, FALSE);
out:
        drop();
        if (nc_broken()) { printf("ftp: ***Break\n"); rc = RETURN_WARN; }
        if (errors && !interactive) rc = RETURN_ERROR;
    }
    UnLock(CurrentDir(now));
    CloseLibrary(SocketBase);
    return rc;
}
