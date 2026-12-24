/* SPDX-License-Identifier: Apache-2.0 */
/* Joining, child side (nwk-join.md 3, 12): association from the discovery
 * table, orphan join, NWK rejoin, the unsolicited rejoin response, and the
 * confirms of the procedure.
 *
 * One join runs at a time, in g_join. The request buffer is kept for the
 * confirm and carries the MAC requests of the join (scan, association); the
 * rejoin request frames are separate buffers. An association runs in state
 * NLME_STATE_IDLE, the scans in NLME_STATE_REJOIN and NLME_STATE_DIRECT_JOIN.
 * Each request gets one confirm: joinFinish() is the only place it is sent. */
#include "zbi.h"
#include "zb_buffer.h"
#include "zb_task_queue.h"
#include "tl_zb_mac.h"
#include "nwk_int.h"
#include "nwk_ctx.h"
#include "nwk_nib.h"
#include "nwk_neighbor.h"
#include "nwk_addr_map.h"
#include "aps_api.h"
#include "security_service.h"
#include "ev_timer.h"

/* Association candidates with a link cost up to this are tried first
 * (nwk-join.md 2, [DEV]). */
#define JOIN_COST_FIRST 3

/* Phases of the running join. */
enum {
	JP_NONE,
	JP_SCAN,      /* scan request with the request buffer */
	JP_ASSOC,     /* MLME-ASSOCIATE request with the request buffer */
	JP_REJOIN_TX, /* rejoin request frame on its way */
	JP_RSP_WAIT   /* rejoin request acknowledged, response awaited */
};

static struct {
	zb_buf_t *buf; /* request buffer, kept until the confirm */
	bool bufInMac; /* buf is with the MAC */
	bool active;
	bool abort; /* reset or leave: confirm when buf is back */
	bool tried; /* a candidate has been tried */
	u8 method;  /* rejoinNwk_method_t of the running join */
	u8 phase;
	u8 lastStatus; /* status of the last failed candidate */
	u32 chans;     /* requested channels */
	u8 scanDur;
	capability_info_t cap;
	bool secure;       /* SecurityEnable of the request */
	extPANId_t reqExt; /* extended PAN ID requested */
	tl_zb_addition_neighbor_entry_t *cand;
	u8 origChannel; /* own network before a rejoin */
	u16 origPan;
	u16 origShort;
} _attribute_aligned_(4) g_join;

static ev_timer_event_t g_waitEvt; /* end of the rejoin response wait */
static ev_timer_event_t g_pollEvt; /* data polls during the wait */
static u32 g_pollMs;
/* Set while a timer callback runs: the callback's own timer is not stopped
 * from inside it (its return value stops it). */
static bool g_waitFiring;
static bool g_pollFiring;

static void rejoinNext(void);

/* ---- helpers ------------------------------------------------------------ */

static void timerStop(ev_timer_event_t *t)
{
	if (ev_timer_exist(t)) {
		ev_unon_timer(t);
	}
}

static int joinPollCb(void *data);
static int joinWaitCb(void *data);

static void stopWait(void)
{
	if (!g_waitFiring) {
		timerStop(&g_waitEvt);
	}
}

static void stopPoll(void)
{
	if (!g_pollFiring) {
		timerStop(&g_pollEvt);
	}
}

static void waitTimerStart(u32 ms)
{
	timerStop(&g_waitEvt);
	g_waitEvt.cb = joinWaitCb;
	g_waitEvt.data = NULL;
	ev_on_timer(&g_waitEvt, ms);
}

static void pollTimerStart(u32 ms)
{
	timerStop(&g_pollEvt);
	g_pollEvt.cb = joinPollCb;
	g_pollEvt.data = NULL;
	ev_on_timer(&g_pollEvt, ms);
}

/* macResponseWaitTime, 15.36 ms per unit, rounded up. */
static u32 respWaitMs(void)
{
	return ((u32)g_zbMacPib.respWaitTime * 15360u + 999u) / 1000u;
}

static bool extZero(const u8 *ext)
{
	u8 i;

	for (i = 0; i < sizeof(extPANId_t); i++) {
		if (ext[i] != 0) {
			return FALSE;
		}
	}
	return TRUE;
}

static u8 chanCount(u32 m)
{
	u8 n = 0;

	for (; m != 0; m &= m - 1) {
		n++;
	}
	return n;
}

/* Highest channel of the mask, 0 when none. */
static u8 chanHighest(u32 m)
{
	u8 ch;

	for (ch = TL_ZB_MAC_CHANNEL_STOP; ch >= TL_ZB_MAC_CHANNEL_START; ch--) {
		if (m & ((u32)1 << ch)) {
			return ch;
		}
	}
	return 0;
}

/* Update ids compare with wrap-around (nwk-join.md 2). */
static bool updateOlder(u8 a, u8 b)
{
	return (s8)(u8)(a - b) < 0;
}

/* Security of the rejoin request and response (nwk-frames.md 3.7). */
static bool joinSecure(void)
{
	u8 i;

	if (SS_IB().securityLevel == 0 || !g_join.secure) {
		return FALSE;
	}
	if (SS_IB().activeSecureMaterialIndex >= SECUR_N_SECUR_MATERIAL) {
		return FALSE;
	}
	for (i = 0; i < sizeof(SS_IB().nwkSecurMaterialSet[0].key); i++) {
		if (SS_IB().nwkSecurMaterialSet[SS_IB().activeSecureMaterialIndex].key[i] != 0) {
			return TRUE;
		}
	}
	return FALSE;
}

static void ownPanSet(u16 pan)
{
	g_zbMacPib.panId = pan;
	g_zbNIB.panId = pan;
}

static void ownShortSet(u16 addr)
{
	g_zbNIB.nwkAddr = addr;
	g_zbMacPib.shortAddress = addr;
}

/* ---- confirm ------------------------------------------------------------ */

/* NLME-JOIN.confirm. Ends the join: the request buffer goes to ZDO, the
 * state of the join is cleared. */
static void joinFinish(u8 status, u16 nwkAddr, u8 channel, const u8 *extPan)
{
	zb_buf_t *buf = g_join.buf;
	nlme_join_cnf_t cnf;

	stopWait();
	stopPoll();
	if (g_zbNwkCtx.state == NLME_STATE_REJOIN || g_zbNwkCtx.state == NLME_STATE_DIRECT_JOIN) {
		g_zbNwkCtx.state = NLME_STATE_IDLE;
	}
	memset(&g_join, 0, sizeof g_join);

	memset(&cnf, 0, sizeof cnf);
	cnf.nwkAddr = nwkAddr;
	cnf.status = status;
	cnf.activeChannel = channel;
	if (extPan != NULL) {
		memcpy(cnf.extPANId, extPan, sizeof(extPANId_t));
	}
	memcpy(buf->buf, &cnf, sizeof cnf);
	TL_SCHEDULE_TASK(zdo_nlmeJoinCnf, buf);
}

/* A failed join: the own network values as they are now. */
static void joinFail(u8 status)
{
	joinFinish(status, g_zbNIB.nwkAddr, 0, NULL);
}

/* A request refused before any work: its buffer is the confirm. */
static void joinReject(zb_buf_t *buf, u8 status)
{
	nlme_join_cnf_t cnf;

	memset(&cnf, 0, sizeof cnf);
	cnf.nwkAddr = g_zbNIB.nwkAddr;
	cnf.status = status;
	memcpy(buf->buf, &cnf, sizeof cnf);
	TL_SCHEDULE_TASK(zdo_nlmeJoinCnf, buf);
}

/* ---- discovery table candidates ----------------------------------------- */

/* Eligible for a join: parent candidate (nwk-join.md 2). The extended PAN ID
 * matches when none was requested (association only). */
static bool candEligible(const tl_zb_addition_neighbor_entry_t *e, bool rejoin)
{
	if (!e->potentialParent || e->lqi < NWK_NEIGHBORTBL_ADD_LQITHRESHOLD) {
		return FALSE;
	}
	if (!ZBI_IS_UNICAST(e->shortAddr)) {
		return FALSE;
	}
	if (rejoin) {
		return memcmp(e->extPanId, g_join.reqExt, sizeof(extPANId_t)) == 0;
	}
	if (!e->permitJoining) {
		return FALSE;
	}
	return extZero(g_join.reqExt) ||
	       memcmp(e->extPanId, g_join.reqExt, sizeof(extPANId_t)) == 0;
}

/* Not older than another candidate of the same network; on rejoin not older
 * than the own update id. */
static bool candUpdateOk(const tl_zb_addition_neighbor_entry_t *e, bool rejoin)
{
	u8 i;
	u8 n = tl_zbAdditionNeighborTableNumGet();

	if (rejoin && updateOlder(e->nwkUpdateId, g_zbNIB.updateId)) {
		return FALSE;
	}
	for (i = 0; i < n; i++) {
		const tl_zb_addition_neighbor_entry_t *o = tl_zbAdditionNeighborEntryGetFromIdx(i);

		if (o != e && memcmp(o->extPanId, e->extPanId, sizeof(extPANId_t)) == 0 &&
		    updateOlder(e->nwkUpdateId, o->nwkUpdateId)) {
			return FALSE;
		}
	}
	return TRUE;
}

static u8 candCost(const tl_zb_addition_neighbor_entry_t *e)
{
	tl_zb_normal_neighbor_entry_t t;

	memset(&t, 0, sizeof t);
	t.lqi = e->lqi;
	return nwk_linkCost(&t);
}

/* Highest LQI among the eligible candidates; with cheap only those whose link
 * cost is at most JOIN_COST_FIRST. */
static tl_zb_addition_neighbor_entry_t *candBest(bool rejoin, bool cheap)
{
	tl_zb_addition_neighbor_entry_t *best = NULL;
	tl_zb_addition_neighbor_entry_t *e;
	u8 i;
	u8 n = tl_zbAdditionNeighborTableNumGet();

	for (i = 0; i < n; i++) {
		e = tl_zbAdditionNeighborEntryGetFromIdx(i);
		if (!candEligible(e, rejoin) || !candUpdateOk(e, rejoin)) {
			continue;
		}
		if (cheap && candCost(e) > JOIN_COST_FIRST) {
			continue;
		}
		if (best == NULL || e->lqi > best->lqi) {
			best = e;
		}
	}
	return best;
}

/* The entry of the current parent in the discovery table, or NULL. */
static tl_zb_addition_neighbor_entry_t *candPrevParent(void)
{
	tl_zb_normal_neighbor_entry_t *p = nwk_parentGet();
	tl_zb_addition_neighbor_entry_t *e;
	addrExt_t pe;
	u16 ps;
	u8 i;
	u8 n = tl_zbAdditionNeighborTableNumGet();

	if (p == NULL) {
		return NULL;
	}
	ps = tl_zbshortAddrByIdx(p->addrmapIdx);
	tl_zbExtAddrByIdx(p->addrmapIdx, pe);
	for (i = 0; i < n; i++) {
		e = tl_zbAdditionNeighborEntryGetFromIdx(i);
		if ((e->addrMode == ADDR_MODE_EXT &&
		     memcmp(e->extAddr, pe, sizeof(addrExt_t)) == 0) ||
		    (ZBI_IS_UNICAST(ps) && e->shortAddr == ps)) {
			return e;
		}
	}
	return NULL;
}

/* Next candidate: on rejoin the previous parent first when configured, then
 * the cheap ones, then all, each by highest LQI (nwk-join.md 2). */
static tl_zb_addition_neighbor_entry_t *candPick(bool rejoin)
{
	tl_zb_addition_neighbor_entry_t *c;

	if (rejoin && PRE_PARENT_FIRST_WHEN_REJOIN) {
		c = candPrevParent();
		if (c != NULL && candEligible(c, TRUE) && candUpdateOk(c, TRUE)) {
			return c;
		}
	}
	c = candBest(rejoin, TRUE);
	if (c == NULL) {
		c = candBest(rejoin, FALSE);
	}
	return c;
}

/* ---- scan and rejoin timers --------------------------------------------- */

static void joinPollSend(void)
{
	zb_buf_t *buf = zb_buf_allocate();
	mac_mlme_poll_req_t req;

	if (buf == NULL) {
		return;
	}
	memset(&req, 0, sizeof req);
	req.coordPanId = g_zbMacPib.panId;
	req.coordAddr.shortAddr = g_join.cand->shortAddr;
	req.coordAddrMode = ZB_ADDR_16BIT_DEV_OR_BROADCAST;
	memcpy(buf->buf, &req, sizeof req);
	if (tl_zbMacPollRequest(buf) != ZB_RET_OK) {
		zb_buf_free(buf);
	}
}

static int joinPollCb(void *data)
{
	int again;

	(void)data;
	if (!g_join.active || g_join.phase != JP_RSP_WAIT || g_zbMacPib.rxOnWhenIdle) {
		return -1;
	}
	g_pollFiring = TRUE;
	joinPollSend();
	again = (int)g_pollMs;
	g_pollFiring = FALSE;
	return again;
}

static int joinWaitCb(void *data)
{
	(void)data;
	g_waitFiring = TRUE;
	timerStop(&g_pollEvt);
	if (g_join.active && g_join.phase == JP_RSP_WAIT) {
		g_join.phase = JP_NONE;
		g_join.lastStatus = NWK_STATUS_NOT_PERMITTED;
		if (g_join.abort) {
			joinFail(NWK_STATUS_INVALID_REQUEST);
		} else {
			rejoinNext();
		}
	}
	g_waitFiring = FALSE;
	return -1;
}

/* ---- association (method 0) --------------------------------------------- */

static void assocNext(void)
{
	tl_zb_addition_neighbor_entry_t *c;
	zb_mlme_associate_req_t r;
	capability_info_t cap;

	for (;;) {
		if (g_join.abort) {
			joinFail(NWK_STATUS_INVALID_REQUEST);
			return;
		}
		c = candPick(FALSE);
		if (c == NULL) {
			joinFail(g_join.tried ? g_join.lastStatus : NWK_STATUS_NOT_PERMITTED);
			return;
		}
		c->potentialParent = 0;
		g_join.tried = TRUE;
		g_join.cand = c;
		g_zbNwkCtx.join.pAssocJoinParent = c;

		/* The PAN, extended PAN ID and capability go to the NIB before the
		 * request; the receiver of the MAC follows the capability. */
		ownPanSet(c->panId);
		memcpy(g_zbNIB.extPANId, c->extPanId, sizeof(extPANId_t));
		g_zbNIB.capabilityInfo = g_join.cap;
		g_zbNIB.parentInfo = 0;
		g_zbMacPib.rxOnWhenIdle = g_join.cap.rcvOnWhenIdle;

		cap = g_join.cap;
#if ZB_ROUTER_ROLE
		/* Stack profile 1 network: the router joins as end device. */
		if (c->stackProfile == 1) {
			cap.devType = 0;
		}
#endif
		memset(&r, 0, sizeof r);
		r.logicalChannel = c->logicChannel;
		r.channelPage = g_zbMacPib.phyPageCur;
		r.coordPanId = c->panId;
		if (c->addrMode == ADDR_MODE_EXT) {
			r.coordAddress.addrMode = ZB_ADDR_64BIT_DEV;
			memcpy(r.coordAddress.addr.extAddr, c->extAddr, sizeof(addrExt_t));
		} else {
			r.coordAddress.addrMode = ZB_ADDR_16BIT_DEV_OR_BROADCAST;
			r.coordAddress.addr.shortAddr = c->shortAddr;
		}
		r.capbilityInfo = cap;
		memcpy(g_join.buf->buf, &r, sizeof r);
		g_join.bufInMac = TRUE;
		g_join.phase = JP_ASSOC;
		if (tl_zbMacAssociateRequest(g_join.buf) == ZB_RET_OK) {
			return;
		}
		g_join.bufInMac = FALSE;
		g_join.lastStatus = MAC_STA_NO_RESOURCES;
	}
}

/* MLME-ASSOCIATE.confirm of this join: the parent is recorded (nwk-join.md
 * 3.1). */
static void assocSucceeded(const zb_mlme_associate_conf_t *c)
{
	tl_zb_addition_neighbor_entry_t *ad = g_join.cand;
	tl_zb_normal_neighbor_entry_t ne;
	addrExt_t pext;
	u16 ref = 0;
	u8 depth;

	memcpy(pext, c->parentAddress, sizeof(addrExt_t));
	if (tl_zbNwkAddrMapAdd(ad->shortAddr, pext, &ref) != NWK_STATUS_SUCCESS) {
		joinFail(NWK_STATUS_NEIGHBOR_TABLE_FULL);
		return;
	}
	memset(&ne, 0, sizeof ne);
	ne.addrmapIdx = ref;
	ne.relationship = NEIGHBOR_IS_PARENT;
	ne.deviceType = ad->deviceType;
	ne.rxOnWhileIdle = g_zbMacPib.rxOnWhenIdle;
	ne.lqi = ad->lqi;
	ne.depth = ad->depth;
	ne.outgoingCost = nwk_linkCost(&ne);
	if (tl_zbNeighborTableUpdate(&ne, 0) == NULL) {
		joinFail(NWK_STATUS_NEIGHBOR_TABLE_FULL);
		return;
	}

	ownShortSet(c->shortAddress);
	g_zbMacPib.coordShortAddress = ad->shortAddr;
	memcpy(g_zbMacPib.coordExtAddress, c->parentAddress, sizeof(addrExt_t));
	depth = (u8)(ad->depth + 1);
	g_zbNIB.depth = depth > g_zbNIB.maxDepth ? g_zbNIB.maxDepth : depth;
	g_zbNIB.updateId = ad->nwkUpdateId;
#if ZB_ROUTER_ROLE
	/* A router that joined a stack profile 1 network works as end device. */
	if (ad->stackProfile == 1) {
		g_zbNwkCtx.joined_pro = 1;
	}
#endif
	ZB_SET_USER_STATE(NLME_JOINING);
	joinFinish(NWK_STATUS_SUCCESS, c->shortAddress, ad->logicChannel, ad->extPanId);
}

void tl_zbMacMlmeAssociateConfirmHandler(void *arg)
{
	zb_buf_t *buf = (zb_buf_t *)arg;
	zb_mlme_associate_conf_t c;

	memcpy(&c, buf->buf, sizeof c);
	if (!g_join.active || g_join.method != NLME_REJOIN_METHOD_ASSOCIATION ||
	    g_join.phase != JP_ASSOC) {
		zb_buf_free(buf);
		return;
	}
	g_join.buf = buf;
	g_join.bufInMac = FALSE;
	g_join.phase = JP_NONE;
	if (g_join.abort) {
		joinFail(NWK_STATUS_INVALID_REQUEST);
		return;
	}
	if (c.status != MAC_SUCCESS) {
		g_join.lastStatus = c.status;
		assocNext();
		return;
	}
	assocSucceeded(&c);
}

/* ---- orphan join (method 1) --------------------------------------------- */

static void orphanDone(u8 status, u32 unscanned)
{
	u8 ch;
	u8 parentDepth = 0;
	u16 parentShort;
	addrExt_t parentExt;
	tl_zb_normal_neighbor_entry_t *prev = nwk_parentGet();
	tl_zb_normal_neighbor_entry_t ne;
	bool changed;
	u16 ref = 0;

	if (status != MAC_SUCCESS) {
		joinFail(NWK_STATUS_NO_NETWORKS);
		return;
	}
	/* The channel of the answer: the highest requested one that was scanned
	 * (mac.md 10). It is set before anything else is sent. */
	ch = chanHighest(g_join.chans & ~unscanned);
	if (ch == 0 || g_zbMacPib.coordShortAddress == ZBI_ADDR_NONE) {
		joinFail(NWK_STATUS_NO_NETWORKS);
		return;
	}
	tl_zbMacChannelSet(ch);

	parentShort = g_zbMacPib.coordShortAddress;
	memcpy(parentExt, g_zbMacPib.coordExtAddress, sizeof(addrExt_t));
	changed = prev == NULL || tl_zbshortAddrByIdx(prev->addrmapIdx) != parentShort;
	if (!changed) {
		parentDepth = prev->depth;
	}

	ownPanSet(g_zbMacPib.panId);
	ownShortSet(g_zbMacPib.shortAddress);
	if (!extZero(g_join.reqExt)) {
		memcpy(g_zbNIB.extPANId, g_join.reqExt, sizeof(extPANId_t));
	}

	if (changed && prev != NULL) {
		tl_zbNeighborTableDelete(prev);
	}
	if (tl_zbNwkAddrMapAdd(parentShort, parentExt, &ref) != NWK_STATUS_SUCCESS) {
		joinFail(NWK_STATUS_NEIGHBOR_TABLE_FULL);
		return;
	}
	memset(&ne, 0, sizeof ne);
	ne.addrmapIdx = ref;
	ne.relationship = NEIGHBOR_IS_PARENT;
	ne.deviceType = parentShort == 0 ? NWK_DEVICE_TYPE_COORDINATOR : NWK_DEVICE_TYPE_ROUTER;
	ne.rxOnWhileIdle = g_zbMacPib.rxOnWhenIdle;
	ne.lqi = 0;
	ne.depth = parentShort == 0 ? 0 : parentDepth;
	ne.outgoingCost = nwk_linkCost(&ne);
	if (tl_zbNeighborTableUpdate(&ne, 0) == NULL) {
		joinFail(NWK_STATUS_NEIGHBOR_TABLE_FULL);
		return;
	}
	g_zbMacPib.coordShortAddress = parentShort;
	memcpy(g_zbMacPib.coordExtAddress, parentExt, sizeof(addrExt_t));
	g_zbNwkCtx.parentIsChanged = changed ? 1 : 0;
	joinFinish(NWK_STATUS_SUCCESS, g_zbMacPib.shortAddress, ch, g_zbNIB.extPANId);
}

/* ---- NWK rejoin (method 2) ---------------------------------------------- */

/* The own network values of the wanted network, back after a failed rejoin. */
static void rejoinRestore(void)
{
	tl_zbMacChannelSet(g_join.origChannel);
	ownPanSet(g_join.origPan);
	ownShortSet(g_join.origShort);
}

/* Tunes to the next candidate and sends its rejoin request. Ends the join
 * when none is left. The request buffer is only used for the confirm. */
static void rejoinNext(void)
{
	for (;;) {
		tl_zb_addition_neighbor_entry_t *c = candPick(TRUE);
		nwkCmd_t cmd;
		nwk_hdr_t h;
		nwk_frame_t f;

		if (c == NULL) {
			rejoinRestore();
			joinFail(NWK_STATUS_NOT_PERMITTED);
			return;
		}
		c->potentialParent = 0;
		g_join.tried = TRUE;
		g_join.cand = c;
		g_zbNwkCtx.join.pRejoinParent = c;

		/* Tuned to the candidate: its channel, PAN ID and coordinator
		 * addresses, parentInfo 0 (nwk-join.md 3.3). */
		tl_zbMacChannelSet(c->logicChannel);
		ownPanSet(c->panId);
		g_zbMacPib.coordShortAddress = c->shortAddr;
		if (c->addrMode == ADDR_MODE_EXT) {
			memcpy(g_zbMacPib.coordExtAddress, c->extAddr, sizeof(addrExt_t));
		} else {
			memset(g_zbMacPib.coordExtAddress, 0, sizeof(addrExt_t));
		}
		g_zbNIB.parentInfo = 0;

		memset(&cmd, 0, sizeof cmd);
		cmd.cmdId = NWK_CMD_REJOIN_REQUEST;
		cmd.rejoinReq.capabilityInfo = g_join.cap;
		cmd.rejoinReq.capabilityInfo.allocAddr = 0; /* self-selected address */
		nwk_cmdHdrInit(&h, c->shortAddr, 1,
			       c->addrMode == ADDR_MODE_EXT ? c->extAddr : NULL);
		if (!nwk_cmdFrame(&f, &h, &cmd, NWK_INTERNAL_REJOIN_REQ_CMD_HANDLE)) {
			g_join.lastStatus = MAC_STA_NO_RESOURCES;
			continue;
		}
		f.flags = joinSecure() ? NWK_TXF_SECURE : 0;
		g_join.phase = JP_REJOIN_TX;
		nwk_frameTransmit(&f, c->shortAddr);
		return;
	}
}

static void rejoinStart(void)
{
	g_zbNwkCtx.state = NLME_STATE_REJOIN;
	g_join.origChannel = g_zbMacCtx.curChannel;
	g_join.origPan = g_zbMacPib.panId;
	g_join.origShort = g_zbNIB.nwkAddr;
	memcpy(g_zbNIB.extPANId, g_join.reqExt, sizeof(extPANId_t));
	/* Only the beacons of this scan are candidates. */
	tl_zbAdditionNeighborReset();
}

/* Solicited response, from the candidate during the wait (nwk-join.md 3.3). */
static void rejoinRspSolicited(nwk_rx_t *rx, const nwkCmd_t *cmd)
{
	tl_zb_addition_neighbor_entry_t *c = g_join.cand;
	tl_zb_normal_neighbor_entry_t *prev;
	tl_zb_normal_neighbor_entry_t ne;
	addrExt_t parentExt;
	addrExt_t ownExt;
	u16 newAddr = cmd->rejoinRsp.nwkAddr;
	u16 ref = 0;
	bool changed;
	u8 depth;

	/* Both devices are named, the sender is the candidate asked, and the
	 * protection is that of the request (R22 3.6.1.4.2). Anything else is
	 * not the answer: the wait goes on. */
	if (rx->macSrc != c->shortAddr || rx->secured != joinSecure() ||
	    !rx->hdr.frameControl.dstIEEEAddr || !rx->hdr.frameControl.srcIEEEAddr ||
	    memcmp(rx->hdr.dstIeeeAddr, NIB_IEEE_ADDRESS(), sizeof(addrExt_t)) != 0 ||
	    (c->addrMode == ADDR_MODE_EXT &&
	     memcmp(rx->hdr.srcIeeeAddr, c->extAddr, sizeof(addrExt_t)) != 0)) {
		zb_buf_free(rx->buf);
		return;
	}
	/* rx->buf holds the header: taken before it is released. */
	memcpy(parentExt, rx->hdr.srcIeeeAddr, sizeof(addrExt_t));
	timerStop(&g_waitEvt);
	timerStop(&g_pollEvt);
	g_join.phase = JP_NONE;
	zb_buf_free(rx->buf);

	if (cmd->rejoinRsp.rejoinStatus != 0 || !ZBI_IS_UNICAST(newAddr) || newAddr == 0) {
		g_join.lastStatus = NWK_STATUS_NOT_PERMITTED;
		if (g_join.abort) {
			joinFail(NWK_STATUS_INVALID_REQUEST);
		} else {
			rejoinNext();
		}
		return;
	}

	prev = nwk_parentGet();
	changed = prev == NULL || tl_zbshortAddrByIdx(prev->addrmapIdx) != c->shortAddr;
	if (changed && prev != NULL) {
		tl_zbNeighborTableDelete(prev);
	}
	if (tl_zbNwkAddrMapAdd(c->shortAddr, parentExt, &ref) != NWK_STATUS_SUCCESS) {
		joinFail(NWK_STATUS_NEIGHBOR_TABLE_FULL);
		return;
	}
	memset(&ne, 0, sizeof ne);
	ne.addrmapIdx = ref;
	ne.relationship = NEIGHBOR_IS_PARENT;
	ne.deviceType = c->deviceType;
	ne.rxOnWhileIdle = g_zbMacPib.rxOnWhenIdle;
	ne.lqi = c->lqi;
	ne.depth = c->depth;
	ne.outgoingCost = nwk_linkCost(&ne);
	if (tl_zbNeighborTableUpdate(&ne, 0) == NULL) {
		joinFail(NWK_STATUS_NEIGHBOR_TABLE_FULL);
		return;
	}

	/* The own address in the map, then the adopted address everywhere. */
	memcpy(ownExt, NIB_IEEE_ADDRESS(), sizeof(addrExt_t));
	(void)tl_zbNwkAddrMapAdd(newAddr, ownExt, &ref);
	ownShortSet(newAddr);
	ownPanSet(c->panId);
	memcpy(g_zbNIB.extPANId, c->extPanId, sizeof(extPANId_t));
	g_zbNIB.updateId = c->nwkUpdateId;
	depth = (u8)(c->depth + 1);
	g_zbNIB.depth = depth > g_zbNIB.maxDepth ? g_zbNIB.maxDepth : depth;
	g_zbMacPib.coordShortAddress = c->shortAddr;
	memcpy(g_zbMacPib.coordExtAddress, parentExt, sizeof(addrExt_t));
	g_zbNwkCtx.parentIsChanged = changed ? 1 : 0;
	ZB_SET_USER_STATE(NLME_JOINING);
	joinFinish(NWK_STATUS_SUCCESS, newAddr, c->logicChannel, c->extPanId);
}

/* Unsolicited rejoin response, from the parent while joined (nwk-join.md
 * 3.4). rx->buf is consumed. */
static void rejoinRspUnsolicited(nwk_rx_t *rx, const nwkCmd_t *cmd)
{
	u16 newAddr = cmd->rejoinRsp.nwkAddr;
	addrExt_t ownExt;
	u16 ref = 0;

	if (!g_zbNwkCtx.joined || !rx->secured || rx->macSrc != tl_zbNeighborParentShortAddrGet() ||
	    cmd->rejoinRsp.rejoinStatus != 0 || !ZBI_IS_UNICAST(newAddr) ||
	    !rx->hdr.frameControl.dstIEEEAddr ||
	    memcmp(rx->hdr.dstIeeeAddr, NIB_IEEE_ADDRESS(), sizeof(addrExt_t)) != 0) {
		zb_buf_free(rx->buf);
		return;
	}
	memcpy(ownExt, NIB_IEEE_ADDRESS(), sizeof(addrExt_t));
	(void)tl_zbNwkAddrMapAdd(newAddr, ownExt, &ref);
	ownShortSet(newAddr);
	/* ZDO announces the device and saves zb_info (zdo_if.h). */
	zdo_ownAddrChanged();
	tl_zbNwkNlmeNwkStatusInd(rx->buf, newAddr, NWK_COMMAND_STATUS_NETWORK_ADDRESS_UPDATE);
}

void nwk_rejoinRspCmd(nwk_rx_t *rx, const nwkCmd_t *cmd)
{
	if (g_join.active && g_join.method == NLME_REJOIN_METHOD_REJOIN &&
	    g_join.phase == JP_RSP_WAIT) {
		rejoinRspSolicited(rx, cmd);
		return;
	}
	rejoinRspUnsolicited(rx, cmd);
}

/* nwk_txDone() for the rejoin request frame. An acknowledged request waits for
 * the response, polling when the receiver is off; otherwise the next
 * candidate. */
void nwk_rejoinReqDone(zb_buf_t *buf, u8 status)
{
	u32 waitMs;

	zb_buf_free(buf);
	if (!g_join.active || g_join.method != NLME_REJOIN_METHOD_REJOIN ||
	    g_join.phase != JP_REJOIN_TX) {
		return;
	}
	if (g_join.abort) {
		joinFail(NWK_STATUS_INVALID_REQUEST);
		return;
	}
	if (status != MAC_SUCCESS) {
		g_join.lastStatus = status;
		rejoinNext();
		return;
	}
	g_join.phase = JP_RSP_WAIT;
	waitMs = respWaitMs();
	waitTimerStart(waitMs);
	if (!g_zbMacPib.rxOnWhenIdle) {
		/* Polls more than once in the wait (nwk-join.md 3.3). */
		g_pollMs = waitMs / 4 < 10 ? 10 : waitMs / 4;
		joinPollSend();
		pollTimerStart(g_pollMs);
	}
}

/* ---- scan confirms ------------------------------------------------------ */

/* MAC scan confirm for the rejoin (active) and the orphan join. The buffer is
 * the request buffer of the join. */
void nwk_joinScanCnf(zb_buf_t *buf)
{
	zb_mac_mlme_scan_conf_t *mc = (zb_mac_mlme_scan_conf_t *)buf->buf;
	u8 status = mc->status;
	u32 unscanned = mc->unscannedChannels;

	if (!g_join.active) {
		zb_buf_free(buf);
		return;
	}
	g_join.buf = buf;
	g_join.bufInMac = FALSE;
	g_join.phase = JP_NONE;
	if (g_join.abort) {
		joinFail(NWK_STATUS_INVALID_REQUEST);
		return;
	}

	if (g_zbNwkCtx.state == NLME_STATE_REJOIN && g_join.method == NLME_REJOIN_METHOD_REJOIN) {
		if (status != MAC_SUCCESS) {
			joinFail(status);
			return;
		}
		if (candPick(TRUE) == NULL) {
			joinFail(NWK_STATUS_NOT_PERMITTED);
			return;
		}
		/* A device with no valid own address takes a random one first. */
		if (!ZBI_IS_UNICAST(g_zbNIB.nwkAddr) || g_zbNIB.nwkAddr == 0) {
			ownShortSet(tl_zbNwkStochasticAddrCal());
		}
		rejoinNext();
		return;
	}
	if (g_zbNwkCtx.state == NLME_STATE_DIRECT_JOIN &&
	    g_join.method == NLME_REJOIN_METHOD_DIRECT) {
		orphanDone(status, unscanned);
		return;
	}
	joinFail(NWK_STATUS_INVALID_REQUEST);
}

/* Sends the scan request for the join in the request buffer. */
static bool joinScanPost(u32 chans, u8 scanType, u8 duration)
{
	zb_mac_mlme_scan_req_t sr;

	memset(&sr, 0, sizeof sr);
	sr.scanChannels = chans;
	sr.scanType = scanType;
	sr.scanDuration = duration;
	memcpy(g_join.buf->buf, &sr, sizeof sr);
	g_join.bufInMac = TRUE;
	g_join.phase = JP_SCAN;
	if (tl_zbMacScanRequest(g_join.buf) == ZB_RET_OK) {
		return TRUE;
	}
	g_join.bufInMac = FALSE;
	return FALSE;
}

/* ---- request ------------------------------------------------------------ */

void tl_zbNwkNlmeJoinRequestHandler(void *arg)
{
	zb_buf_t *buf = (zb_buf_t *)arg;
	nlme_join_req_t req;
	u8 status = NWK_STATUS_SUCCESS;

	memcpy(&req, buf->buf, sizeof req);
	if (g_zbNwkCtx.state != NLME_STATE_IDLE || g_join.active) {
		joinReject(buf, NWK_STATUS_INVALID_REQUEST);
		return;
	}
	switch (req.rejoinNwk) {
	case NLME_REJOIN_METHOD_ASSOCIATION:
		if (g_zbNwkCtx.joined) {
			status = NWK_STATUS_INVALID_REQUEST;
		}
		break;
	case NLME_REJOIN_METHOD_DIRECT:
	case NLME_REJOIN_METHOD_REJOIN:
		break;
	case NLME_REJOIN_METHOD_CHANGE_CHANNEL:
		/* Not supported (nwk-join.md 3). */
		status = chanCount(req.scanChannels & ZB_TRANSCEIVER_ALL_CHANNELS_MASK) > 1
				 ? NWK_STATUS_INVALID_REQUEST
				 : NWK_STATUS_UNSUPPORTED_ATTRIBUTE;
		break;
	default:
		status = NWK_STATUS_INVALID_PARAMETER;
		break;
	}
	if (status != NWK_STATUS_SUCCESS) {
		joinReject(buf, status);
		return;
	}

	memset(&g_join, 0, sizeof g_join);
	g_join.buf = buf;
	g_join.active = TRUE;
	g_join.method = req.rejoinNwk;
	g_join.chans = req.scanChannels & ZB_TRANSCEIVER_ALL_CHANNELS_MASK;
	g_join.scanDur = req.scanDuration;
	g_join.cap = req.capabilityInfo;
	g_join.secure = req.securityEnabled;
	memcpy(g_join.reqExt, req.extPANId, sizeof(extPANId_t));
	g_join.lastStatus = NWK_STATUS_NOT_PERMITTED;

	if (req.rejoinNwk != NLME_REJOIN_METHOD_ASSOCIATION) {
		/* The receiver follows the capability (R22 3.2.2.13). An
		 * association sets it per candidate. */
		g_zbMacPib.rxOnWhenIdle = g_join.cap.rcvOnWhenIdle;
	}
	switch (req.rejoinNwk) {
	case NLME_REJOIN_METHOD_ASSOCIATION:
		assocNext();
		break;
	case NLME_REJOIN_METHOD_DIRECT:
		g_zbNwkCtx.state = NLME_STATE_DIRECT_JOIN;
		if (!joinScanPost(g_join.chans, ORPHAN_SCAN, g_join.scanDur)) {
			joinFail(NWK_STATUS_INVALID_REQUEST);
		}
		break;
	default: /* NLME_REJOIN_METHOD_REJOIN */
		rejoinStart();
		if (!joinScanPost(g_join.chans, ACTIVE_SCAN, g_join.scanDur)) {
			joinFail(NWK_STATUS_INVALID_REQUEST);
		}
		break;
	}
}

/* Reset or leave while a join runs. The confirm goes out when the request
 * buffer is back with NWK; a buffer with the MAC is confirmed at its return. */
void nwk_joinAbort(void)
{
	stopWait();
	stopPoll();
	if (!g_join.active) {
		return;
	}
	g_join.abort = TRUE;
	if (!g_join.bufInMac) {
		joinFail(NWK_STATUS_INVALID_REQUEST);
	}
}
