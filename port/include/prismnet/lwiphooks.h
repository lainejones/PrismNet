/*
 * PrismNet - lwIP hook prototypes (LWIP_HOOK_FILENAME).
 * GPL-3.0-only, see LICENSE.
 */
#ifndef PRISMNET_LWIPHOOKS_H
#define PRISMNET_LWIPHOOKS_H

#include "lwip/ip_addr.h"
#include "lwip/err.h"

u32_t prismnet_tcp_isn(const ip_addr_t *local_ip, u16_t local_port,
                       const ip_addr_t *remote_ip, u16_t remote_port);

/* Static routes (core.c): the interface (src NULL) and the gateway for a
 * destination that is on no interface's own subnet. NULL = no static route.
 * With src: the interface that has this source address, if it will do. */
struct netif;
struct netif *pn_route_netif_src(const ip4_addr_t *src, const ip4_addr_t *dest);
const ip4_addr_t *pn_route_gw(struct netif *netif, const ip4_addr_t *dest);
/* The same for a destination that IS on an interface's subnet: only a static
 * route with a longer prefix than that subnet (a host route, say) wins over
 * it, as on any other stack. Two interfaces on the same subnet: the one with
 * the default route. NULL = the subnet itself. */
struct netif *pn_route_netif_first(const ip4_addr_t *dest);
const ip4_addr_t *pn_route_gw_onlink(struct netif *netif, const ip4_addr_t *dest);

/* Urgent data (core/csock.c): URG flag and pointer on the segment that carries
 * a byte sent with MSG_OOB; an incoming URG marks the socket for WaitSelect's
 * exception set and FD_OOB. */
struct pbuf; struct tcp_hdr; struct tcp_pcb;
u32_t *pn_tcp_out_urg(struct pbuf *p, struct tcp_hdr *hdr, const struct tcp_pcb *pcb, u32_t *opts);
err_t pn_tcp_in_urg(struct tcp_pcb *pcb, struct tcp_hdr *hdr, struct pbuf *p);

#endif
