/*
 * s2scan - is a .device file a SANA-II driver? Read from the file's bytes,
 * without LoadSeg or OpenDevice (see s2scan.h).
 * Part of PrismNet. GPL-3.0-only, see LICENSE.
 *
 * Nothing in a driver says "SANA-II", so this looks for two things:
 *  1. a Resident structure (RomTag) of type NT_DEVICE: RTC_MATCHWORD whose
 *     rt_MatchTag points back at itself through a HUNK_RELOC32 entry;
 *  2. the SANA-II buffer management tags (S2_CopyToBuff = TAG_USER+0xB0001
 *     ...): every SANA-II driver reads them from ios2_BufferManagement at
 *     OpenDevice. They are found as immediates or table entries, or negated
 *     (gcc turns a switch on them into an add of the negative value), or
 *     as cmp.w #$800B,Dn for the high word alone (older assembler drivers).
 * A device that has both is a SANA-II driver; a device without the tags
 * can't be told apart (some drivers keep them out of sight). A file packed with a cruncher
 * shows neither (only the decruncher is readable), so "no RomTag" means
 * "can't tell", not "no".
 */
#include <string.h>
#include "s2scan.h"

#define HUNK_UNIT        0x3E7
#define HUNK_NAME        0x3E8
#define HUNK_CODE        0x3E9
#define HUNK_DATA        0x3EA
#define HUNK_BSS         0x3EB
#define HUNK_RELOC32     0x3EC
#define HUNK_RELOC16     0x3ED
#define HUNK_RELOC8      0x3EE
#define HUNK_EXT         0x3EF
#define HUNK_SYMBOL      0x3F0
#define HUNK_DEBUG       0x3F1
#define HUNK_END         0x3F2
#define HUNK_HEADER      0x3F3
#define HUNK_OVERLAY     0x3F5
#define HUNK_BREAK       0x3F6
#define HUNK_DREL32      0x3F7   /* in a program: HUNK_RELOC32SHORT (V37 LoadSeg) */
#define HUNK_DREL16      0x3F8
#define HUNK_DREL8       0x3F9
#define HUNK_RELOC32SHORT 0x3FC
#define HUNK_RELRELOC32  0x3FD

#define RTC_MATCHWORD    0x4AFC
#define NT_DEVICE        3
#define NT_RESOURCE      8
#define NT_LIBRARY       9
#define S2_DUMMY         0x800B0000UL   /* TAG_USER + 0xB0000 */
#define S2_LAST          9              /* S2_DMACopyFromBuff32 */

#define MAXHUNKS 64

struct hunk {
    const unsigned char *data;  /* code or data bytes, NULL for BSS */
    unsigned long size;
    const unsigned char *rel;   /* its first RELOC32 block, or NULL */
    int relshort;               /* that block uses 16-bit counts and offsets */
};

static struct hunk hk[MAXHUNKS];
static int nhunks;
static const unsigned char *fbuf, *fend;

static unsigned long g32(const unsigned char *p)
{
    return (unsigned long)p[0] << 24 | (unsigned long)p[1] << 16 | (unsigned long)p[2] << 8 | p[3];
}
static unsigned g16(const unsigned char *p) { return (unsigned)p[0] << 8 | p[1]; }

/* bounds-checked readers on the file: 0 when past the end */
static int rd32(unsigned long *pos, unsigned long *v)
{
    if (*pos + 4 > (unsigned long)(fend - fbuf)) return 0;
    *v = g32(fbuf + *pos);
    *pos += 4;
    return 1;
}
static int rd16(unsigned long *pos, unsigned long *v)
{
    if (*pos + 2 > (unsigned long)(fend - fbuf)) return 0;
    *v = g16(fbuf + *pos);
    *pos += 2;
    return 1;
}
static int skip(unsigned long *pos, unsigned long n)
{
    if (n > (unsigned long)(fend - fbuf) - *pos) return 0;
    *pos += n;
    return 1;
}

/* Skip a reloc table: (count, hunk, offsets...) blocks up to a zero count,
 * with 32- or 16-bit fields. The 16-bit form ends on a longword. */
static int skip_relocs(unsigned long *pos, int shortform)
{
    unsigned long n, h;
    for (;;) {
        if (!(shortform ? rd16(pos, &n) : rd32(pos, &n))) return 0;
        if (!n) break;
        if (!(shortform ? rd16(pos, &h) : rd32(pos, &h))) return 0;
        if (!skip(pos, n * (shortform ? 2 : 4))) return 0;
    }
    if (shortform && (*pos & 2)) *pos += 2;
    return 1;
}

/* Which hunk the RELOC32 entry at hunk h, offset off points into, or -1. */
static int reloc_target(int h, unsigned long off)
{
    const unsigned char *p = hk[h].rel;
    int sh = hk[h].relshort, w = sh ? 2 : 4;
    unsigned long n, t, i;

    if (!p) return -1;
    for (;;) {
        if (p + w > fend) return -1;
        n = sh ? g16(p) : g32(p); p += w;
        if (!n) return -1;
        if (p + w + n * w > fend) return -1;
        t = sh ? g16(p) : g32(p); p += w;
        for (i = 0; i < n; i++, p += w)
            if ((sh ? g16(p) : g32(p)) == off) return t < (unsigned long)nhunks ? (int)t : -1;
    }
}

/* Read the hunks of a load file. 0 = not a program, -1 = cut short (what
 * was read is kept), 1 = fine. */
static int parse(void)
{
    unsigned long pos = 0, v, n, first, last, i;
    int cur = 0;

    nhunks = 0;
    if (!rd32(&pos, &v) || v != HUNK_HEADER) return 0;
    for (;;) {                          /* resident library names: none in a program */
        if (!rd32(&pos, &n)) return 0;
        if (!n) break;
        if (!skip(&pos, n * 4)) return 0;
    }
    if (!rd32(&pos, &v) || !rd32(&pos, &first) || !rd32(&pos, &last)) return 0;
    if (last < first || last - first >= MAXHUNKS) return 0;
    nhunks = (int)(last - first + 1);
    for (i = 0; i < (unsigned long)nhunks; i++) {
        if (!rd32(&pos, &v)) return 0;
        if ((v & 0xC0000000UL) == 0xC0000000UL && !rd32(&pos, &v)) return 0;
    }
    memset(hk, 0, sizeof(hk));

    while (cur < nhunks && rd32(&pos, &v)) {
        switch (v & 0x3FFFFFFFUL) {
        case HUNK_CODE:
        case HUNK_DATA:
            if (!rd32(&pos, &n)) return -1;
            n = (n & 0x3FFFFFFFUL) * 4;
            if (n > (unsigned long)(fend - fbuf) - pos) return -1;
            hk[cur].data = fbuf + pos;
            hk[cur].size = n;
            pos += n;
            break;
        case HUNK_BSS:
            if (!rd32(&pos, &n)) return -1;
            break;
        case HUNK_RELOC32:
        case HUNK_RELOC32SHORT:
        case HUNK_DREL32:
            if (!hk[cur].rel) {
                hk[cur].rel = fbuf + pos;
                hk[cur].relshort = (v & 0x3FFFFFFFUL) != HUNK_RELOC32;
            }
            if (!skip_relocs(&pos, (v & 0x3FFFFFFFUL) != HUNK_RELOC32)) return -1;
            break;
        case HUNK_RELOC16:
        case HUNK_RELOC8:
        case HUNK_RELRELOC32:
            if (!skip_relocs(&pos, 0)) return -1;
            break;
        case HUNK_DREL16:
        case HUNK_DREL8:
            if (!skip_relocs(&pos, 1)) return -1;
            break;
        case HUNK_SYMBOL:
            for (;;) {
                if (!rd32(&pos, &n)) return -1;
                if (!n) break;
                if (!skip(&pos, (n & 0x00FFFFFFUL) * 4 + 4)) return -1;
            }
            break;
        case HUNK_NAME:
        case HUNK_UNIT:
        case HUNK_DEBUG:
            if (!rd32(&pos, &n) || !skip(&pos, n * 4)) return -1;
            break;
        case HUNK_END:
            cur++;
            break;
        case HUNK_OVERLAY:
        case HUNK_BREAK:
            return 1;                   /* the rest is overlay nodes: not read */
        default:                        /* HUNK_EXT (an object file) or unknown */
            return -1;
        }
    }
    return 1;
}

/* A NUL-ended string at a relocated pointer (hunk t, offset off) into out. */
static void str_at(int t, unsigned long off, char *out, int max)
{
    int i = 0;
    out[0] = 0;
    if (t < 0 || !hk[t].data || off >= hk[t].size) return;
    while (i < max - 1 && off + i < hk[t].size) {
        unsigned char c = hk[t].data[off + i];
        if (!c || c == '\r' || c == '\n') break;
        if (c < 32 || c > 126) { out[0] = 0; return; }   /* not text: no name */
        out[i++] = c;
    }
    out[i] = 0;
}

/* The first RomTag of type want (or of any type, want < 0). Its hunk and
 * offset are returned through h/off; the result is rt_Type, or -1. */
static int find_romtag(int want, int *h, unsigned long *off)
{
    int i;
    unsigned long o;
    for (i = 0; i < nhunks; i++) {
        const unsigned char *d = hk[i].data;
        if (!d || hk[i].size < 26) continue;
        for (o = 0; o + 26 <= hk[i].size; o += 2) {
            if (g16(d + o) != RTC_MATCHWORD || g32(d + o + 2) != o) continue;
            if (reloc_target(i, o + 2) != i) continue;
            if (want >= 0 && d[o + 12] != want) continue;
            *h = i;
            *off = o;
            return d[o + 12];
        }
    }
    return -1;
}

/* cmp.w #imm,Dn or cmpi.w #imm,Dn at d: the immediate, or -1 */
static long cmpw_imm(const unsigned char *d)
{
    unsigned w = g16(d);
    if ((w & 0xF1FF) == 0xB07C || (w & 0xFFF8) == 0x0C40) return (long)g16(d + 2);
    return -1;
}

#define CMPW_AHEAD 48           /* how far after the high word the low words are looked for */

unsigned s2scan_tags(const unsigned char *d, unsigned long len)
{
    unsigned mask = 0;
    unsigned long o, v, k;
    for (o = 0; o + 4 <= len; o += 2) {
        /* Older drivers (slip.device 37.4) test a tag in halves: the high
         * word with cmp.w #$800B,Dn, then the low word on its own, so the
         * long never shows up. The low words follow close behind. */
        if (cmpw_imm(d + o) == (long)(S2_DUMMY >> 16)) {
            mask |= S2SCAN_HIWORD;
            for (k = o + 4; k + 4 <= len && k < o + 4 + CMPW_AHEAD; k += 2) {
                long n = cmpw_imm(d + k);
                if (n >= 1 && n <= S2_LAST) mask |= 1u << n;
            }
        }
        v = g32(d + o);
        if (v - S2_DUMMY - 1 >= S2_LAST)
            v = (~v + 1) & 0xFFFFFFFFUL;        /* the negated tag, as 32 bits */
        if (v - S2_DUMMY - 1 < S2_LAST)
            mask |= 1u << (v - S2_DUMMY);
    }
    return mask;
}

static unsigned find_tags(void)
{
    unsigned mask = 0;
    int i;
    for (i = 0; i < nhunks; i++)
        if (hk[i].data) mask |= s2scan_tags(hk[i].data, hk[i].size);
    return mask;
}

int s2scan(const unsigned char *buf, unsigned long len, struct s2scan *r)
{
    int p, t, h = 0;
    unsigned long off = 0;

    memset(r, 0, sizeof(*r));
    fbuf = buf;
    fend = buf + len;
    p = parse();
    if (!p) {
        if (len >= 4 && (!memcmp(buf, "PP20", 4) || !memcmp(buf, "IMP!", 4) ||
                         !memcmp(buf, "CrM!", 4) || !memcmp(buf, "CrM2", 4))) {
            strcpy(r->why, "packed as data: unpack it to check");
            return S2SCAN_UNSURE;
        }
        if (len >= 4 && !memcmp(buf, "\177ELF", 4))
            strcpy(r->why, "a program for AmigaOS 4 or MorphOS, not for this Amiga");
        else
            strcpy(r->why, "not an Amiga program");
        return S2SCAN_NO;
    }

    t = find_romtag(NT_DEVICE, &h, &off);
    if (t < 0) t = find_romtag(-1, &h, &off);
    if (t >= 0) {
        str_at(reloc_target(h, off + 14), g32(hk[h].data + off + 14), r->name, sizeof(r->name));
        str_at(reloc_target(h, off + 18), g32(hk[h].data + off + 18), r->id, sizeof(r->id));
    }
    r->tags = find_tags();

    if (t < 0) {
        strcpy(r->why, p < 0 ? "a damaged or unusual program: no device header found"
                             : "no device header found: packed with a cruncher?");
        return S2SCAN_UNSURE;
    }
    if (t != NT_DEVICE) {
        strcpy(r->why, t == NT_LIBRARY ? "a library, not a device"
                     : t == NT_RESOURCE ? "a resource, not a device" : "not a device");
        return S2SCAN_NO;
    }
    if (!(r->tags & S2SCAN_BUFTAGS)) {
        /* disk and serial drivers look like this, but so do some network
         * drivers that keep the tags where they can't be seen (pi-net.device) */
        strcpy(r->why, "no SANA-II buffer tags found. It may be a disk or other driver, "
                       "or a network driver that doesn't show them.");
        return S2SCAN_UNSURE;
    }
    return S2SCAN_YES;
}
