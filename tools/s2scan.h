/*
 * s2scan - is a .device file a SANA-II driver? Read from the file's bytes,
 * without LoadSeg or OpenDevice (tools/s2devs.c, SCAN). Plain C, so it also
 * builds on the host for testing.
 * Part of PrismNet. GPL-3.0-only, see LICENSE.
 */
#ifndef S2SCAN_H
#define S2SCAN_H

#define S2SCAN_YES    0         /* a device that uses the SANA-II buffer tags */
#define S2SCAN_UNSURE 5         /* can't tell: packed, or no RomTag found */
#define S2SCAN_NO     10        /* not a program, not a device, or a device without SANA-II */

struct s2scan {
    char name[64];              /* the RomTag's rt_Name, or empty */
    char id[80];                /* its rt_IdString, without the line end, or empty */
    char why[96];               /* the reason, one line */
    unsigned tags;              /* bit n: S2_Dummy + n seen (1 = S2_CopyToBuff ...) */
};

/* buf/len: the whole file. Returns one of S2SCAN_*. */
int s2scan(const unsigned char *buf, unsigned long len, struct s2scan *r);

/* The S2_Dummy + n tags (bit n) in len bytes of code or data, read as
 * longwords on every even offset, also negated. For a driver in memory. */
unsigned s2scan_tags(const unsigned char *d, unsigned long len);

/* the copy hooks a driver reads at OpenDevice (all but S2_PacketFilter) */
#define S2SCAN_BUFTAGS 0x3F6u

#endif
