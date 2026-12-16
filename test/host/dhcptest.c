/*
 * The DHCP timing in port/include/lwipopts.h, run through lwIP's own macros:
 * an unanswered request must be repeated soon however long nobody answered
 * (a network that comes up after us: WiFi still joining at boot), and the
 * lease times must come out as lwIP's defaults have them.
 * GPL-3.0-only, see LICENSE.
 */
#include <stdio.h>
#include <stdint.h>
typedef uint8_t u8_t;
typedef uint16_t u16_t;
typedef uint32_t u32_t;
#define PRISMNET_PNMEM_H                  /* Amiga types: not needed here */
#include "lwipopts.h"
#ifndef DHCP_COARSE_TIMER_SECS
#define DHCP_COARSE_TIMER_SECS 60
#endif
typedef u16_t dhcp_timeout_t;
struct offer { u32_t offered_t0_lease, offered_t1_renew, offered_t2_rebind; };

/* lwIP 2.2.1's SET_TIMEOUT_FROM_OFFERED */
static u16_t lwip_ticks(u32_t offered)
{
    u32_t t = (offered + DHCP_COARSE_TIMER_SECS / 2) / DHCP_COARSE_TIMER_SECS;
    if (t > 0xffff) t = 0xffff;
    if (t == 0) t = 1;
    return (u16_t)t;
}

int main(void)
{
    static const u32_t secs[] = { 0, 1, 29, 30, 60, 89, 90, 3600, 43200, 86400, 3932099, 3932100, 4000000, 0xfffffff0 };
    int bad = 0, tries, i;
    u32_t at = 0;

    for (tries = 1; tries <= 255; tries++) {
        u16_t ms = DHCP_REQUEST_BACKOFF_SEQUENCE(tries);
        if (ms < 2000 || ms > 8000) { printf("try %d: %u ms\n", tries, ms); bad++; }
        at += ms;
        if (tries == 3 && at > 14000) { printf("third repeat after %lu ms\n", (unsigned long)at); bad++; }
    }
    for (i = 0; i < (int)(sizeof(secs) / sizeof(secs[0])); i++) {
        struct offer o = { secs[i], secs[i], secs[i] }, *d = &o;
        dhcp_timeout_t t0, t1, t2;
        DHCP_SET_TIMEOUT_FROM_OFFERED_T0_LEASE(t0, d);
        DHCP_SET_TIMEOUT_FROM_OFFERED_T1_RENEW(t1, d);
        DHCP_SET_TIMEOUT_FROM_OFFERED_T2_REBIND(t2, d);
        if (t0 != lwip_ticks(secs[i]) || t1 != t0 || t2 != t0) { printf("%lu s: %u %u %u\n", (unsigned long)secs[i], t0, t1, t2); bad++; }
    }
    if (DHCP_NEXT_TIMEOUT_THRESHOLD != 1) { printf("threshold %d\n", (int)DHCP_NEXT_TIMEOUT_THRESHOLD); bad++; }
    printf(bad ? "dhcptest: %d FAILED\n" : "dhcptest: all passed\n", bad);
    return bad != 0;
}
