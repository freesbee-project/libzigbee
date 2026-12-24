/* SPDX-License-Identifier: Apache-2.0 */
/* Router roles: unicast frames that wait for a route (nwk-frames.md 7,
 * nwk-routing.md 4.6). Who defines what: nwk_int.h.
 *
 * A waiting frame keeps its buffer and its nwk_frame_t. Each frame leaves the
 * queue exactly once: sent when its route is found, confirmed or dropped when
 * the discovery fails, when it has waited PEND_LIFE_S seconds, or when the
 * queue is cleared. */
#include "zbi.h"
#include "nwk_int.h"

#if ZB_ROUTER_ROLE

#define PEND_NUM    4
#define PEND_LIFE_S 60 /* no frame waits longer */

typedef struct {
	nwk_frame_t f;
	u32 seq;    /* arrival order */
	u16 macSrc; /* MAC sender of a relayed frame */
	u8 age;     /* s waited */
	bool used;
	bool relayed; /* not an own frame */
} _attribute_aligned_(4) pend_t;

static pend_t pend[PEND_NUM];
static u32 pendSeq;

/* Ends the wait of one frame with status. A relayed frame is reported to its
 * source when no route was found; an own frame gets its confirm. */
static void pendComplete(pend_t *p, u8 status, bool report)
{
	nwk_frame_t f = p->f;
	bool relayed = p->relayed;
	u16 dst = f.hdr.dstAddr;

	p->used = FALSE;
	if (relayed && report) {
		nwk_statusSend(f.hdr.srcAddr, NWK_COMMAND_STATUS_NO_ROUTE_AVAILABLE, dst);
	}
	nwk_txDone(f.buf, f.handle, status, dst, ZBI_ADDR_NONE, !relayed);
}

bool nwk_pendAdd(nwk_frame_t *f, bool relayed, u16 macSrc)
{
	u8 i;

	for (i = 0; i < PEND_NUM; i++) {
		pend_t *p = &pend[i];

		if (!p->used) {
			p->f = *f;
			p->seq = ++pendSeq;
			p->age = 0;
			p->used = TRUE;
			p->relayed = relayed;
			p->macSrc = macSrc;
			return TRUE;
		}
	}
	return FALSE;
}

/* The route to dst exists: send the frames that waited for it, in order of
 * arrival. Frames queued again meanwhile (no usable next hop yet) are not
 * taken again here. */
void nwk_pendRouteFound(u16 dst)
{
	u32 limit = pendSeq;

	for (;;) {
		pend_t *best = NULL;
		nwk_frame_t f;
		bool relayed;
		u16 macSrc;
		u8 i;

		for (i = 0; i < PEND_NUM; i++) {
			pend_t *p = &pend[i];

			if (p->used && p->seq <= limit && p->f.hdr.dstAddr == dst &&
			    (best == NULL || p->seq < best->seq)) {
				best = p;
			}
		}
		if (best == NULL) {
			return;
		}
		f = best->f;
		relayed = best->relayed;
		macSrc = best->macSrc;
		best->used = FALSE;
		nwk_unicastSend(&f, relayed, macSrc);
	}
}

/* The discovery for dst failed: every frame waiting for it fails. */
void nwk_pendRouteFailed(u16 dst)
{
	u8 i;

	for (i = 0; i < PEND_NUM; i++) {
		pend_t *p = &pend[i];

		if (p->used && p->f.hdr.dstAddr == dst) {
			pendComplete(p, NWK_STATUS_ROUTE_DISCOVERY_FAILED, TRUE);
		}
	}
}

/* Leave or reset: the frames are not sent; own frames are confirmed. */
void nwk_pendClear(void)
{
	u8 i;

	for (i = 0; i < PEND_NUM; i++) {
		if (pend[i].used) {
			pendComplete(&pend[i], MAC_STA_BAD_STATE, FALSE);
		}
	}
}

void nwk_pendSecondTick(void)
{
	u8 i;

	for (i = 0; i < PEND_NUM; i++) {
		pend_t *p = &pend[i];

		if (p->used && ++p->age >= PEND_LIFE_S) {
			pendComplete(p, NWK_STATUS_ROUTE_DISCOVERY_FAILED, TRUE);
		}
	}
}

#endif /* ZB_ROUTER_ROLE */
