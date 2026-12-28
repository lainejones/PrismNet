/* cpbench - how fast can this machine copy received data? Copies 1460-byte
 * pieces from a 512 KB area (cold, like packet buffers) into a 16 KB buffer
 * (like a program's), with exec CopyMem, a longword loop and MOVE16. */
#include <stdio.h>
#include <string.h>
#include <exec/types.h>
#include <exec/memory.h>
#include <exec/execbase.h>
#include <devices/timer.h>
#include <proto/exec.h>
#include <proto/timer.h>

struct Device *TimerBase;
extern struct ExecBase *SysBase;
void cp_long(void *dst __asm("a1"), const void *src __asm("a0"), ULONG n __asm("d0"));
void cp_m16(void *dst __asm("a1"), const void *src __asm("a0"), ULONG n __asm("d0"));
asm("	.text\n	.globl _cp_long\n_cp_long:\n	lsr.l #5,d0\n	subq.l #1,d0\n"
    "1:	move.l (a0)+,(a1)+\n	move.l (a0)+,(a1)+\n	move.l (a0)+,(a1)+\n	move.l (a0)+,(a1)+\n"
    "	move.l (a0)+,(a1)+\n	move.l (a0)+,(a1)+\n	move.l (a0)+,(a1)+\n	move.l (a0)+,(a1)+\n"
    "	dbra d0,1b\n	rts\n"
    "	.globl _cp_m16\n_cp_m16:\n	lsr.l #5,d0\n	subq.l #1,d0\n"
    "1:	.word 0xf620,0x9000\n	.word 0xf620,0x9000\n	dbra d0,1b\n	rts\n");

static void w_copymem(void *d, const void *s, ULONG n) { CopyMem((APTR)s, d, n); }
static void w_long(void *d, const void *s, ULONG n) { cp_long(d, s, n); }
static void w_m16(void *d, const void *s, ULONG n) { cp_m16(d, s, n); }

static UBYTE *src, *dst;
#define PIECE 1440          /* a multiple of 32, close to a TCP segment */
#define STRIDE 1472
#define NP 350

static void run(const char *name, void (*f)(void *, const void *, ULONG), int so, int dof)
{
    struct EClockVal a, b; unsigned long hz, us; int pass, i;
    hz = ReadEClock(&a);
    for (pass = 0; pass < 8; pass++)
        for (i = 0; i < NP; i++)
            f(dst + dof + (i % 11) * PIECE, src + so + i * STRIDE, PIECE);
    ReadEClock(&b);
    us = (unsigned long)(((b.ev_lo - a.ev_lo) / (double)hz) * 1000000.0);
    printf("%-10s src+%-2d dst+%-2d  %7lu us  %6lu KB/s\n", name, so, dof, us,
           (unsigned long)(8.0 * NP * PIECE / 1024.0 * 1000000.0 / us));
}

int main(void)
{
    struct timerequest tr; struct MemHeader *mh; int m16;
    if (OpenDevice("timer.device", UNIT_MICROHZ, (struct IORequest *)&tr, 0)) return 20;
    TimerBase = tr.tr_node.io_Device;
    Forbid();
    for (mh = (struct MemHeader *)SysBase->MemList.lh_Head; mh->mh_Node.ln_Succ;
         mh = (struct MemHeader *)mh->mh_Node.ln_Succ)
        printf("memory %08lx-%08lx pri %3d attr %04x free %8lu %s\n", (unsigned long)mh->mh_Lower,
               (unsigned long)mh->mh_Upper, mh->mh_Node.ln_Pri, mh->mh_Attributes, mh->mh_Free,
               mh->mh_Node.ln_Name ? mh->mh_Node.ln_Name : "");
    Permit();
    src = AllocMem(NP * STRIDE + 64, MEMF_ANY);
    dst = AllocMem(11 * PIECE + 64, MEMF_ANY);
    if (!src || !dst) return 20;
    printf("src %08lx dst %08lx AttnFlags %04x\n", (unsigned long)src, (unsigned long)dst, SysBase->AttnFlags);
    m16 = (SysBase->AttnFlags & AFF_68040) != 0;
    src = (UBYTE *)(((unsigned long)src + 15) & ~15); dst = (UBYTE *)(((unsigned long)dst + 15) & ~15);
    memset(src, 0x55, NP * STRIDE);
    run("CopyMem", w_copymem, 0, 0);
    run("CopyMem", w_copymem, 8, 0);
    run("CopyMem", w_copymem, 8, 4);
    run("CopyMem", w_copymem, 8, 8);
    run("CopyMem", w_copymem, 8, 2);
    run("longs", w_long, 0, 0);
    run("longs", w_long, 8, 0);
    run("longs", w_long, 8, 8);
    if (m16) { run("move16", w_m16, 0, 0); run("move16", w_m16, 16, 0); }
    run("CopyMem", w_copymem, 0, 0);
    CloseDevice((struct IORequest *)&tr);
    return 0;
}
