/*
 * S2Devs - which SANA-II network drivers are already loaded, and does one
 * of them work? For the installer (docs/manual/08-tools.md): a card
 * whose driver comes from its boot ROM has no file in DEVS:Networks.
 * Part of PrismNet. GPL-3.0-only, see LICENSE.
 *
 *   S2Devs LIST [MAYBE] [INFO] [ALL]   the network drivers to choose from: the
 *                                      files in DEVS:Networks, then the loaded
 *                                      drivers that have no file there and
 *                                      may be SANA-II. Opens nothing.
 *   S2Devs CHECK DEVICE=name [UNIT=n]  opens that one driver and unit, asks it
 *                                      S2_DEVICEQUERY, closes it again.
 *   S2Devs SCAN=file                   reads a driver file and tells from its
 *                                      bytes whether it is a SANA-II driver
 *                                      (tools/s2scan.c). Loads and opens nothing.
 *
 * LIST reads each file in DEVS:Networks as SCAN does. A loaded driver is
 * read where it is in memory: its jump table leads to its code, and its
 * RomTag to the rest of it, where SCAN's SANA-II tags are looked for. It
 * leaves out loaded devices that are never network drivers (the table
 * below; ALL keeps them) and the loaded ones with a file in DEVS:Networks:
 * those are offered as the file, and PrismNet opens the file first anyway
 * (port/sanaif.c). The files come first, then the loaded ones; in each the
 * SANA-II ones first, then the ones it can't tell, then the ones that are
 * probably not SANA-II. Every file is listed; a loaded driver unless it is
 * probably not SANA-II (MAYBE lists those too; a loaded device is never
 * marked that way now, as a device without the tags can't be told apart).
 * A driver that runs from a board's ROM can't be read safely, one that the
 * emulator serves (UAE's uaenet.device) has no tags in its code, and some
 * real drivers (pi-net.device) show none: all are "can't tell", so they
 * stay on the list, and CHECK decides. The labels are the bare names, unless INFO: then each has
 * its version, and a mark when it is not sure or probably not SANA-II.
 *
 * The answers also go to ENV:PrismNet-Install/, for the installer's getenv:
 *   count       how many LIST found (0-8 slots are filled)
 *   best        1 when the first slot is not marked "probably not", else 0
 *   devN        slot N's device name (N = 1..8); an unused slot is empty
 *   labelN      the line to show for it: its name, "(rom)" after a loaded one
 *               (with INFO: its name, version, "already loaded", and a mark
 *               when it is not sure or probably not SANA-II)
 *   fromN       "file" (in DEVS:Networks) or "loaded"
 *   okN         as SCAN's return code: 0, 5 or 10
 *   why         CHECK, SCAN: the reason it failed, one line (else empty)
 *   info        CHECK: what the driver reported; SCAN: its name and version
 *               (else empty)
 * CHECK returns 0 for a driver PrismNet can use, 10 (ERROR) when the device
 * opened but is not one (no SANA-II, or not Ethernet/SLIP/PPP/PLIP), and
 * 20 (FAIL) when OpenDevice failed.
 * SCAN returns 0 for a SANA-II driver, 5 (WARN) when it can't tell (a file
 * packed with a cruncher, or a device without the SANA-II tags: a disk
 * driver, or a network driver that hides them), 10 when it is not a device
 * at all, and 20 when the file can't be read. It can't tell the network type: only CHECK can.
 */
#include <string.h>
#include <stdio.h>
#include <exec/types.h>
#include <exec/io.h>
#include <exec/errors.h>
#include <exec/execbase.h>
#include <exec/memory.h>
#include <dos/dos.h>
#include <dos/dosextens.h>
#include <dos/var.h>
#include <proto/exec.h>
#include <proto/dos.h>

#include "prismnet/sana2defs.h"
#include "s2scan.h"

static const char ver[] __attribute__((used)) = "$VER: S2Devs 1.2.1 (17.12.2026) PrismNet";

#define ENVDIR   "ENV:PrismNet-Install"
#define SLOTS    8              /* dev1..dev8: the installer's askchoice has 8 */
#define MAXDEVS  48
#define NAMELEN  64

/* Devices that are never network drivers. A name not in this table stays on
 * the list: the probe of the one the user picks decides. Case does not matter. */
static const char *const not_net[] = {
    "trackdisk.device", "carddisk.device", "serial.device", "parallel.device",
    "printer.device", "timer.device", "input.device", "keyboard.device",
    "gameport.device", "console.device", "audio.device", "clipboard.device",
    "narrator.device", "ramdrive.device", "scsi.device", "2nd.scsi.device",
    "ide.device", "prismprint.device",
    /* more of the same kind, seen on real and emulated Amigas */
    "cd.device", "trackfile.device", "mfm.device", "diskimage.device",
    "ahi.device", "uaehf.device", "uaescsi.device", "printtofile.device",
    NULL
};

static char names[MAXDEVS][NAMELEN];
static int  nnames;

static int lc(int c) { return c >= 'A' && c <= 'Z' ? c + 32 : c; }

static int same(const char *a, const char *b)
{
    while (*a && lc(*a) == lc(*b)) a++, b++;
    return *a == *b;
}

static int is_filtered(const char *n)
{
    int i;
    for (i = 0; not_net[i]; i++)
        if (same(n, not_net[i])) return 1;
    return 0;
}

static BOOL setenv_(const char *name, const char *val)
{
    char path[48];
    strcpy(path, "PrismNet-Install/");
    strcat(path, name);
    /* never deleted, only emptied: OS 3.1's Installer 43.3 stops the script
     * ("GETENV: String too long") when getenv reads a variable that is not there */
    return SetVar((CONST_STRPTR)path, (STRPTR)(val ? val : ""), -1, GVF_GLOBAL_ONLY);
}

static void envdir(void)
{
    BPTR l = Lock((CONST_STRPTR)ENVDIR, ACCESS_READ);
    if (!l) l = CreateDir((CONST_STRPTR)ENVDIR);
    if (l) UnLock(l);
}

/* Copy the device names out of Exec's list. Forbid() keeps the list still;
 * nothing is allocated, printed or opened until Permit(). */
static void snapshot(void)
{
    struct ExecBase *eb = (struct ExecBase *)SysBase;
    struct Node *n;

    nnames = 0;
    Forbid();
    for (n = eb->DeviceList.lh_Head; n->ln_Succ && nnames < MAXDEVS; n = n->ln_Succ) {
        const char *s = n->ln_Name;
        int i;
        if (!s || !s[0]) continue;      /* no name: nothing to put in DEVICE= */
        for (i = 0; i < NAMELEN - 1 && s[i]; i++)
            names[nnames][i] = s[i];
        names[nnames][i] = 0;
        if (!s[i]) nnames++;            /* a longer name is no driver we can name in a file */
    }
    Permit();
}

static int loaded(const char *n)
{
    struct ExecBase *eb = (struct ExecBase *)SysBase;
    int r;
    Forbid();
    r = FindName(&eb->DeviceList, (CONST_STRPTR)n) != NULL;
    Permit();
    return r;
}

static const char *hwname(ULONG t)
{
    switch (t) {
    case S2WireType_Ethernet: return "Ethernet";
    case S2WireType_IEEE802:  return "IEEE 802.3";
    case S2WireType_PPP:      return "PPP";
    case S2WireType_SLIP:     return "SLIP";
    case S2WireType_CSLIP:    return "CSLIP";
    case S2WireType_PLIP:     return "PLIP";
    }
    return NULL;
}

/* PrismNet's own buffer hooks are not needed for a query, but some drivers
 * refuse an open without the buffer management tags: give them do-nothing
 * ones (nothing is sent or received before CloseDevice). */
static ULONG no_copy(register APTR to __asm("a0"), register APTR from __asm("a1"),
                     register ULONG n __asm("d0"))
{
    (void)to; (void)from; (void)n;
    return FALSE;
}
static struct TagItem buffer_tags[] = {
    { S2_CopyToBuff,   (ULONG)no_copy },
    { S2_CopyFromBuff, (ULONG)no_copy },
    { TAG_DONE,        0 }
};

static int do_check(const char *dev, ULONG unit, int quiet)
{
    struct MsgPort *port;
    struct IOSana2Req *io;
    struct Sana2DeviceQuery q;
    char line[160];
    const char *hw;
    /* DEVICE= may have a path: ramlib then loads the file, but the device
     * goes into Exec's list under its bare name */
    const char *base = (const char *)FilePart((CONST_STRPTR)dev);
    LONG err;
    int rc;

    envdir();
    setenv_("why", NULL);
    setenv_("info", NULL);
    if (is_filtered(base)) {
        sprintf(line, "%s is not a network driver", dev);
        rc = RETURN_ERROR;
        goto out;
    }
    port = CreateMsgPort();
    io = port ? (struct IOSana2Req *)CreateIORequest(port, sizeof(*io)) : NULL;
    if (!io) {
        if (port) DeleteMsgPort(port);
        strcpy(line, "not enough memory");
        rc = RETURN_FAIL;
        goto out;
    }
    io->ios2_BufferManagement = buffer_tags;
    err = OpenDevice((CONST_STRPTR)dev, unit, (struct IORequest *)io, 0);
    if (err) {
        if (!loaded(base) && base != dev)
            sprintf(line, "%s can't be loaded (error %ld)", dev, (long)err);
        else if (!loaded(base))
            sprintf(line, "%s is not loaded, and DEVS: has no file of that name", dev);
        else if (err == IOERR_OPENFAIL)
            sprintf(line, "%s has no unit %lu (or its card is not there)", dev, (unsigned long)unit);
        else
            sprintf(line, "%s unit %lu does not open (error %ld, wire error %ld)", dev,
                    (unsigned long)unit, (long)err, (long)io->ios2_WireError);
        rc = RETURN_FAIL;
    } else {
        memset(&q, 0, sizeof(q));
        q.SizeAvailable = sizeof(q);
        io->ios2_StatData = &q;
        io->ios2_Req.io_Command = S2_DEVICEQUERY;
        io->ios2_Req.io_Flags = 0;
        DoIO((struct IORequest *)io);
        err = io->ios2_Req.io_Error;
        CloseDevice((struct IORequest *)io);
        hw = hwname(q.HardwareType);
        /* S2_DEVICEQUERY is CMD_NONSTD, the command number every device uses
         * for its own first command: a disk controller takes it as TD_MOTOR
         * and returns no error. Only a SANA-II driver fills in the query. */
        if (err == IOERR_NOCMD || err == IOERR_BADLENGTH
            || (!err && q.SizeSupplied == 0 && q.AddrFieldSize == 0)) {
            sprintf(line, "%s is not a SANA-II network driver", dev);
            rc = RETURN_ERROR;
        } else if (err) {
            sprintf(line, "%s does not answer a SANA-II device query (error %ld): not a network driver?",
                    dev, (long)err);
            rc = RETURN_ERROR;
        } else if (!hw || ((q.HardwareType == S2WireType_Ethernet || q.HardwareType == S2WireType_IEEE802)
                           && q.AddrFieldSize != 48)) {
            sprintf(line, "%s is a SANA-II driver, but neither Ethernet nor SLIP/PPP/PLIP "
                    "(hardware type %lu, %u-bit address)", dev, (unsigned long)q.HardwareType,
                    (unsigned)q.AddrFieldSize);
            rc = RETURN_ERROR;
        } else {
            sprintf(line, "%s, MTU %lu, %u-bit address", hw, (unsigned long)q.MTU, (unsigned)q.AddrFieldSize);
            rc = RETURN_OK;
        }
    }
    DeleteIORequest((struct IORequest *)io);
    DeleteMsgPort(port);
out:
    setenv_(rc ? "why" : "info", line);
    if (!quiet) {
        if (rc) printf("%s\n", line);
        else printf("%s unit %lu: %s\n", dev, (unsigned long)unit, line);
    }
    return rc;
}

#define MAXFILE (4L * 1024 * 1024)

/* Read a driver file and scan it. The result is in r; line gets the one
 * line SCAN shows. Returns as SCAN does. */
static int scan_file(const char *file, struct s2scan *r, char *line)
{
    UBYTE *buf = NULL;
    BPTR fh;
    LONG len = -1;
    int rc;

    memset(r, 0, sizeof(*r));
    fh = Open((CONST_STRPTR)file, MODE_OLDFILE);
    if (fh && Seek(fh, 0, OFFSET_END) >= 0)
        len = Seek(fh, 0, OFFSET_BEGINNING);
    if (len > 0 && len <= MAXFILE)
        buf = AllocVec(len, MEMF_ANY);
    if (!fh || len < 0) {
        sprintf(line, "%s can't be read (error %ld)", file, (long)IoErr());
        rc = RETURN_FAIL;
    } else if (len == 0 || len > MAXFILE) {
        sprintf(line, "%s is %s for a driver", file, len ? "too big" : "empty");
        rc = RETURN_ERROR;
    } else if (!buf) {
        strcpy(line, "not enough memory");
        rc = RETURN_FAIL;
    } else if (Read(fh, buf, len) != len) {
        sprintf(line, "%s can't be read (error %ld)", file, (long)IoErr());
        rc = RETURN_FAIL;
    } else {
        rc = s2scan(buf, (unsigned long)len, r);
        if (rc == S2SCAN_YES)
            sprintf(line, "%s", r->id[0] ? r->id : r->name[0] ? r->name : "SANA-II driver");
        else
            sprintf(line, "%s: %s", r->name[0] ? r->name : (const char *)FilePart((CONST_STRPTR)file), r->why);
    }
    if (buf) FreeVec(buf);
    if (fh) Close(fh);
    return rc;
}

static int do_scan(const char *file, int quiet)
{
    struct s2scan r;
    char line[200];
    int rc;

    envdir();
    setenv_("why", NULL);
    setenv_("info", NULL);
    rc = scan_file(file, &r, line);
    setenv_(rc ? "why" : "info", line);
    if (!quiet) {
        if (rc) printf("%s\n", line);
        else printf("%s: a SANA-II driver, %s\n", file, line);
    }
    return rc;
}

/* ---- LIST ---------------------------------------------------------------- */

#define MAXENTS  64
#define LABELLEN 120
#define IDLEN    80
#define MEMBACK  65536UL        /* how far below its code a RomTag is looked for */
#define MEMSPAN  262144UL       /* how much of a driver's memory is read at most */

struct ent {
    char name[NAMELEN];
    char id[IDLEN];             /* its version string, or empty */
    UBYTE loaded;               /* 0: a file in DEVS:Networks */
    UBYTE ok;                   /* S2SCAN_YES/UNSURE/NO */
};
static struct ent ents[MAXENTS];
static int nents;

/* Memory that can be read without side effects: RAM (Exec knows it) and the
 * Kickstart ROM. Not a board's ROM or registers in Zorro space. */
static int readable(ULONG a)
{
    if (a >= 0xF80000UL && a < 0x1000000UL) return 1;
    return TypeOfMem((APTR)a) != 0;
}

/* How many bytes from a on are readable, at most len, page by page. */
static ULONG readable_len(ULONG a, ULONG len)
{
    ULONG p = a;
    while (p - a < len) {
        if (!readable(p)) break;
        p = (p | 4095) + 1;
    }
    return p - a < len ? p - a : len;
}

static void copy_str(char *out, const char *s, int max)
{
    int i = 0;
    if (s && readable((ULONG)s) && readable((ULONG)s + max - 1))
        for (; i < max - 1 && s[i] && s[i] != '\r' && s[i] != '\n'; i++)
            out[i] = s[i] >= 32 && s[i] < 127 ? s[i] : '?';
    out[i] = 0;
}

/* A loaded device, read where it is: its version string, and whether its
 * code holds the SANA-II buffer tags. The lowest JMP of its jump table
 * leads into its code; the RomTag below it (with the device's name)
 * starts the module, and rt_EndSkip ends it. Without a RomTag, or in
 * memory that can't be read safely (a board's ROM), it can't tell. */
static int mem_scan(struct ent *e)
{
    struct ExecBase *eb = (struct ExecBase *)SysBase;
    struct Library *d;
    struct Resident *rt = NULL;
    ULONG lo = 0xFFFFFFFFUL, hi = 0, a, stop, end, len;
    char rn[NAMELEN];
    int i, ok = S2SCAN_UNSURE;

    Forbid();
    d = (struct Library *)FindName(&eb->DeviceList, (CONST_STRPTR)e->name);
    if (!d) goto out;
    copy_str(e->id, (const char *)d->lib_IdString, IDLEN);
    /* Open, Close, Expunge, Reserved, BeginIO, AbortIO */
    for (i = 1; i <= 6; i++) {
        ULONG j = (ULONG)d - 6 * i, t;
        if (readable_len(j, 6) < 6 || *(UWORD *)j != 0x4EF9) continue;     /* JMP abs.l */
        t = *(ULONG *)(j + 2);
        if ((t & 1) || !readable(t)) continue;
        if (t < lo) lo = t;
        if (t > hi) hi = t;
    }
    if (!hi) goto out;
    stop = lo > MEMBACK ? lo - MEMBACK : 0;
    for (a = lo & ~1UL; a >= stop && a >= 2; a -= 2) {
        if ((a & 4095) == 4094 && !readable(a)) break;
        if (*(UWORD *)a != 0x4AFC || *(ULONG *)(a + 2) != a) continue;
        if (readable_len(a, 26) < 26) break;
        if (((struct Resident *)a)->rt_Type != NT_DEVICE) continue;
        copy_str(rn, (const char *)((struct Resident *)a)->rt_Name, NAMELEN);
        if (same(rn, e->name)) { rt = (struct Resident *)a; break; }
    }
    if (!rt) goto out;
    end = (ULONG)rt->rt_EndSkip;
    if (end <= hi || end - (ULONG)rt > MEMSPAN)         /* the module doesn't say where it ends */
        end = hi + 32768;
    len = readable_len((ULONG)rt, end - (ULONG)rt < MEMSPAN ? end - (ULONG)rt : MEMSPAN);
    /* without the tags it can't tell, as SCAN: some network drivers keep
     * them out of sight (pi-net.device) */
    if (s2scan_tags((const unsigned char *)rt, len) & S2SCAN_BUFTAGS) ok = S2SCAN_YES;
out:
    Permit();
    return ok;
}

static struct ent *add_ent(const char *name, int loaded)
{
    struct ent *e;
    int i;
    for (i = 0; i < nents; i++)
        if (same(ents[i].name, name)) return NULL;    /* a file and a loaded one: the file */
    if (nents >= MAXENTS || strlen(name) >= NAMELEN) return NULL;
    e = &ents[nents++];
    memset(e, 0, sizeof(*e));
    strcpy(e->name, name);
    e->loaded = loaded;
    return e;
}

static void list_files(void)
{
    struct FileInfoBlock *fib = AllocDosObject(DOS_FIB, NULL);
    BPTR dir = Lock((CONST_STRPTR)"DEVS:Networks", ACCESS_READ);
    char path[NAMELEN + 16], line[200];
    struct s2scan r;
    struct ent *e;
    int n;

    if (fib && dir && Examine(dir, fib) && fib->fib_DirEntryType > 0) {
        while (ExNext(dir, fib)) {
            n = strlen(fib->fib_FileName);
            if (fib->fib_DirEntryType >= 0 || n < 8 || !same(fib->fib_FileName + n - 7, ".device"))
                continue;
            if (!(e = add_ent(fib->fib_FileName, 0))) continue;
            strcpy(path, "DEVS:Networks/");
            strcat(path, e->name);
            n = scan_file(path, &r, line);
            e->ok = n == S2SCAN_YES || n == S2SCAN_UNSURE ? n : S2SCAN_NO;
            strcpy(e->id, r.id[0] ? r.id : r.name);
        }
    }
    if (dir) UnLock(dir);
    if (fib) FreeDosObject(DOS_FIB, fib);
}

/* "a2065.device 2.16 (8.1.93)": the version string without the name it
 * starts with, then what the user should know about it. */
static void make_label(const struct ent *e, char *out, int info)
{
    const char *v = e->id;
    int n = strlen(e->name), i, k;

    /* the first word, if it is the name, with or without ".device" */
    for (i = 0; v[i] && v[i] != ' '; i++) ;
    if (v[i] == ' ' && (i == n || i == n - 7)) {
        for (k = 0; k < i && lc(v[k]) == lc(e->name[k]); k++) ;
        if (k == i) v += i + 1;
    }
    strcpy(out, e->name);
    if (!info) {                        /* a loaded driver has no file: "(rom)" */
        if (e->loaded) strcat(out, " (rom)");
        return;
    }
    if (*v && strlen(out) + strlen(v) + 2 < LABELLEN) {
        strcat(out, " ");
        strcat(out, v);
    }
    if (e->loaded && strlen(out) + 18 < LABELLEN) strcat(out, ", already loaded");
    if (e->ok == S2SCAN_UNSURE && strlen(out) + 28 < LABELLEN) strcat(out, " - not sure it is SANA-II");
    if (e->ok == S2SCAN_NO && strlen(out) + 28 < LABELLEN) strcat(out, " - probably not SANA-II");
}

static int do_list(int all, int maybe, int info)
{
    char key[20], label[LABELLEN], num[12];
    int i, rank, slot = 0, total = 0, best = 0;

    nents = 0;
    list_files();
    snapshot();
    for (i = 0; i < nnames; i++) {
        struct ent *e;
        if (!all && is_filtered(names[i])) continue;
        if ((e = add_ent(names[i], 1)) != NULL)
            e->ok = mem_scan(e);
    }
    envdir();
    /* the files, then the loaded ones; in each SANA-II first, then not sure,
     * then probably not */
    for (rank = 0; rank < 6; rank++) {
        int ok = rank % 3 == 0 ? S2SCAN_YES : rank % 3 == 1 ? S2SCAN_UNSURE : S2SCAN_NO;
        for (i = 0; i < nents; i++) {
            struct ent *e = &ents[i];
            if (e->ok != ok || e->loaded != (rank >= 3)) continue;
            if (e->loaded && ok == S2SCAN_NO && !maybe) continue;
            make_label(e, label, info);
            printf("%s\n", label);
            total++;
            if (slot >= SLOTS) continue;
            slot++;
            if (slot == 1) best = ok != S2SCAN_NO;
            sprintf(key, "dev%d", slot);   setenv_(key, e->name);
            sprintf(key, "label%d", slot); setenv_(key, label);
            sprintf(key, "from%d", slot);  setenv_(key, e->loaded ? "loaded" : "file");
            sprintf(key, "ok%d", slot);    sprintf(num, "%d", ok); setenv_(key, num);
        }
    }
    for (i = slot + 1; i <= SLOTS; i++) {
        sprintf(key, "dev%d", i);   setenv_(key, NULL);
        sprintf(key, "label%d", i); setenv_(key, NULL);
        sprintf(key, "from%d", i);  setenv_(key, NULL);
        sprintf(key, "ok%d", i);    setenv_(key, NULL);
    }
    if (total > SLOTS) printf("(%d more not offered)\n", total - SLOTS);
    setenv_("best", best ? "1" : "0");
    sprintf(num, "%d", slot);
    /* written last: without it the installer must not read the others */
    if (!setenv_("count", num)) {
        printf("S2Devs: can't write ENV:PrismNet-Install/count\n");
        return RETURN_ERROR;
    }
    return RETURN_OK;
}

int main(void)
{
    LONG args[9] = { 0, 0, 0, 0, 0, 0, 0, 0, 0 };
    struct RDArgs *rda;
    struct Process *me = (struct Process *)FindTask(NULL);
    APTR oldwin = me->pr_WindowPtr;
    int rc;

    rda = ReadArgs((CONST_STRPTR)"LIST/S,CHECK/S,DEVICE/K,UNIT/K/N,ALL/S,QUIET/S,SCAN/K,MAYBE/S,INFO/S", args, NULL);
    if (!rda) {
        PrintFault(IoErr(), (CONST_STRPTR)"S2Devs");
        return RETURN_FAIL;
    }
    me->pr_WindowPtr = (APTR)-1;        /* no "insert volume" requester for DEVS:Networks */
    if (args[6]) {
        rc = do_scan((const char *)args[6], args[5] != 0);
    } else if (args[1] && args[2]) {
        rc = do_check((const char *)args[2], args[3] ? *(ULONG *)args[3] : 0, args[5] != 0);
    } else if (args[0]) {
        rc = do_list(args[4] != 0, args[7] != 0, args[8] != 0);
    } else {
        printf("S2Devs LIST [MAYBE] [INFO] [ALL]\nS2Devs CHECK DEVICE=name [UNIT=n] [QUIET]\nS2Devs SCAN=file [QUIET]\n");
        rc = RETURN_WARN;
    }
    me->pr_WindowPtr = oldwin;
    FreeArgs(rda);
    return rc;
}
