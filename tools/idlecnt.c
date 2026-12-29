/*
 * idlecnt - how much CPU time does a command leave unused? (measuring helper)
 * GPL-3.0-only, see LICENSE.
 *
 *   idlecnt COMMAND/A/F
 *
 * Runs a counting loop in a task at priority -20, which gets the CPU only
 * when nothing else wants it, and runs the command. Afterwards it lets the
 * loop run alone for three seconds to learn its speed, and prints how long
 * the command took and how much of that time the CPU was busy. Two builds of
 * a stack can then be compared by the CPU time a download costs, which shows
 * a saving even where the speed is held back by something else.
 * Built by hand:
 *   m68k-amigaos-gcc -O2 -noixemul -Wall -Wno-pointer-sign -s -o out/idlecnt tools/idlecnt.c
 */
#include <stdio.h>
#include <exec/types.h>
#include <exec/memory.h>
#include <exec/tasks.h>
#include <dos/dos.h>
#include <dos/dostags.h>
#include <devices/timer.h>
#include <proto/exec.h>
#include <proto/dos.h>
#include <proto/timer.h>

struct Device *TimerBase;
static volatile ULONG count;
static ULONG efreq;

static void counter(void)
{
    for (;;) count++;
}

static ULONG now_ms(void)
{
    struct EClockVal e;
    ReadEClock(&e);
    return (ULONG)((((unsigned long long)e.ev_hi << 32) | e.ev_lo) * 1000ULL / efreq);
}

#define STACK 2048

int main(void)
{
    LONG args[1] = { 0 };
    struct RDArgs *rda = ReadArgs((CONST_STRPTR)"COMMAND/A/F", args, NULL);
    struct timerequest tr;
    struct Task *t;
    ULONG t0, t1, c0, c1, c2, cal_ms, ms, idle;

    if (!rda) { printf("usage: idlecnt COMMAND\n"); return 20; }
    if (OpenDevice("timer.device", UNIT_ECLOCK, (struct IORequest *)&tr, 0)) return 20;
    TimerBase = tr.tr_node.io_Device;
    { struct EClockVal e; efreq = ReadEClock(&e); }
    t = AllocMem(sizeof(*t) + STACK, MEMF_PUBLIC | MEMF_CLEAR);
    if (!t) return 20;
    t->tc_Node.ln_Type = NT_TASK;
    t->tc_Node.ln_Pri  = -20;
    t->tc_Node.ln_Name = "idlecnt counter";
    t->tc_SPLower = (APTR)(t + 1);
    t->tc_SPUpper = (APTR)((UBYTE *)(t + 1) + STACK);
    t->tc_SPReg   = t->tc_SPUpper;
    AddTask(t, (APTR)counter, NULL);

    c0 = count; t0 = now_ms();
    SystemTags((CONST_STRPTR)args[0], TAG_DONE);
    c1 = count; t1 = now_ms();
    Delay(150);
    c2 = count; cal_ms = now_ms() - t1;

    Forbid();
    RemTask(t);
    Permit();
    FreeMem(t, sizeof(*t) + STACK);

    ms   = t1 - t0;
    idle = (ULONG)((unsigned long long)(c1 - c0) * cal_ms / (c2 - c1 ? c2 - c1 : 1));
    if (idle > ms) idle = ms;
    printf("idlecnt: %lu ms, CPU busy %lu ms, idle %lu ms (%lu counts, alone %lu in %lu ms)\n",
           (unsigned long)ms, (unsigned long)(ms - idle), (unsigned long)idle,
           (unsigned long)(c1 - c0), (unsigned long)(c2 - c1), (unsigned long)cal_ms);
    CloseDevice((struct IORequest *)&tr);
    FreeArgs(rda);
    return 0;
}
