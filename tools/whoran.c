/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 Laine Jones */
/*
 * whoran - which task had the CPU (developer tool, works under any stack).
 *
 *   whoran SECONDS/N,US/N,TO/A
 *
 * Wakes every US microseconds (default 1000) at priority 30 and records the
 * head of exec's ready list, which is the task that was running, and its
 * saved PC; nothing ready counts as idle. File: two longwords (samples,
 * tasks), then task pointer and PC per sample, then per task its pointer,
 * priority and 40 bytes of name. See docs/PERFORMANCE.md.
 */
#include <exec/types.h>
#include <exec/tasks.h>
#include <exec/execbase.h>
#include <exec/memory.h>
#include <devices/timer.h>
#include <dos/dos.h>
#include <proto/exec.h>
#include <proto/dos.h>
#include <string.h>
extern struct ExecBase *SysBase;
#define MAXT 32
int main(void)
{
    LONG args[3] = { 0, 0, 0 };
    struct RDArgs *rda = ReadArgs((CONST_STRPTR)"SECONDS/N,US/N,TO/A", args, NULL);
    struct MsgPort *port; struct timerequest *tr; struct Task *me = FindTask(NULL), *seen[MAXT];
    char names[MAXT][40]; BYTE pri[MAXT]; int ns = 0, k;
    ULONG secs, us, n, i, *buf, *p; BPTR f; BYTE old;
    if (!rda) return 20;
    secs = args[0] ? *(LONG *)args[0] : 6; us = args[1] ? *(LONG *)args[1] : 1000;
    n = secs * (1000000 / us);
    buf = AllocVec(n * 8 + MAXT * 48 + 8, MEMF_ANY); if (!buf) return 20;
    port = CreateMsgPort(); tr = (struct timerequest *)CreateIORequest(port, sizeof(*tr));
    if (OpenDevice((STRPTR)TIMERNAME, UNIT_MICROHZ, (struct IORequest *)tr, 0)) return 20;
    old = SetTaskPri(me, 30);
    p = buf;
    for (i = 0; i < n; i++) {
        struct Task *t;
        tr->tr_node.io_Command = TR_ADDREQUEST; tr->tr_time.tv_secs = 0; tr->tr_time.tv_micro = us;
        DoIO((struct IORequest *)tr);
        Disable();
        t = (struct Task *)SysBase->TaskReady.lh_Head;
        if (t->tc_Node.ln_Succ) {
            p[0] = (ULONG)t; p[1] = ((ULONG *)t->tc_SPReg)[3];
            for (k = 0; k < ns && seen[k] != t; k++) ;
            if (k == ns && ns < MAXT) {
                seen[ns] = t; pri[ns] = t->tc_Node.ln_Pri;
                strncpy(names[ns], t->tc_Node.ln_Name ? t->tc_Node.ln_Name : "?", 39); names[ns][39] = 0; ns++;
            }
        } else { p[0] = 0; p[1] = 0; }
        Enable();
        p += 2;
    }
    SetTaskPri(me, old);
    if ((f = Open((STRPTR)args[2], MODE_NEWFILE))) {
        ULONG hdr[2]; hdr[0] = n; hdr[1] = ns;
        Write(f, hdr, 8); Write(f, buf, n * 8);
        for (k = 0; k < ns; k++) { ULONG e[2]; e[0] = (ULONG)seen[k]; e[1] = (ULONG)(LONG)pri[k]; Write(f, e, 8); Write(f, names[k], 40); }
        Close(f);
    }
    CloseDevice((struct IORequest *)tr); DeleteIORequest((struct IORequest *)tr); DeleteMsgPort(port); FreeVec(buf); FreeArgs(rda);
    return 0;
}
