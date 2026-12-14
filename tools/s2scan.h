/*
 * s2scan - is a .device file a SANA-II driver? Read from the file's bytes,
 * without LoadSeg or OpenDevice (tools/s2devs.c, SCAN). Plain C, so it also
 * builds on the host for testing.
 * Part of PrismNet. GPL-3.0-only, see LICENSE.
 */
#ifndef S2SCAN_H
#define S2SCAN_H

#define S2SCAN_YES    0         /* a device that uses the SANA-II buffer tags */
#define S2SCAN_UNSURE 5         /* can't tell: packed, no RomTag, or a device without the tags */
#define S2SCAN_NO     10        /* not a program, or a program that is not a device */

struct s2scan {
    char name[64];              /* the RomTag's rt_Name, or empty */
    char id[80];                /* its rt_IdString, without the line end, or empty */
    char why[96];               /* the reason, one line */
    unsigned tags;              /* bit n: S2_Dummy + n seen (1 = S2_CopyToBuff ...);
                                   S2SCAN_HIWORD: a cmp.w #$800B */
};

/* buf/len: the whole file. Returns one of S2SCAN_*. */
int s2scan(const unsigned char *buf, unsigned long len, struct s2scan *r);

/* The S2_Dummy + n tags (bit n) in len bytes of code or data, read as
 * longwords on every even offset, also negated, and cmp.w #$800B,Dn
 * (S2SCAN_HIWORD). For a driver in memory. */
unsigned s2scan_tags(const unsigned char *d, unsigned long len);

/* a cmp.w #$800B,Dn: the tags' high word, tested on its own */
#define S2SCAN_HIWORD  0x10000u

/* the copy hooks a driver reads at OpenDevice (all but S2_PacketFilter),
 * or a test of their high word */
#define S2SCAN_BUFTAGS (0x3F6u | S2SCAN_HIWORD)

#endif
