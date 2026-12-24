/* SPDX-License-Identifier: Apache-2.0 */
/* Management primitives of the MAC (mac.md 9, 10, 12, 13): scan, start, reset,
 * association, disassociation, orphan handling and realignment. Defines every
 * function of the management section of mac_int.h.
 *
 * Buffers: a request buffer is reused for its confirm. Everything the confirm
 * needs is read from the request before the first write, since they overlap.
 * A buffer the MAC holds (queued, or in an indirect transaction) is given back
 * only in mac_mlmeTxDone. A confirm or indication the NWK queue refuses is
 * kept in a short retry list and posted from mac_mlmePoll.
 *
 * Timers are module-owned ev_timer_event_t objects. Their callbacks only set a
 * flag; the state change happens in mac_mlmePoll, in main context. */

#include "zbi.h"
#include "mac_int.h"

/* Parent roles are the router and the coordinator. The CMake build defines
 * ZB_COORDINATOR_ROLE without ZB_ROUTER_ROLE for the coordinator, so both are
 * tested. */
#if defined(ZB_ROUTER_ROLE) || defined(ZB_COORDINATOR_ROLE)
#define MLME_PARENT 1
#else
#define MLME_PARENT 0
#endif

#if !defined(ZB_ROUTER_ROLE) && defined(ZB_COORDINATOR_ROLE)
/* mac_int.h declares the indirect queue under ZB_ROUTER_ROLE only. */
u8 mac_indirectAdd(const mac_txFrame_t *f, u8 addrMode, const u8 *addr);
#endif

/* One base superframe is 15.36 ms: 960 symbols of 16 us. */
#define MLME_BASE_SF_US      15360u
#define MLME_POST_SLOTS      4
/* A scan request that finds the command buffer busy is tried again: 100 ms in all,
 * longer than a frame with all its retries. */
#define SCAN_REQ_RETRY_MS    5u
#define SCAN_REQ_TRIES       20u
#define SCAN_SWITCH_RETRY_MS 1u

/* ---- module state -------------------------------------------------------- */

enum {
	AS_IDLE,     /* no association */
	AS_REQ,      /* request queued or in flight, buffer held */
	AS_REQ_WAIT, /* request acknowledged, waiting for the response */
	AS_POLL,     /* data request queued or in flight */
	AS_POLL_WAIT /* poll acknowledged, waiting for the response */
};

typedef struct {
	zb_buf_t *buf; /* request buffer, which receives the confirm */
	addr_t coord;  /* parent address of the request */
	addrExt_t respParent;
	u16 respShort;
	u8 state;
	u8 respStatus;
	u8 respGot;      /* response accepted while the request was queued */
	u8 pollInFlight; /* a poll of an earlier association is still queued */
	u8 timerFired;
} _attribute_aligned_(4) mac_assoc_t;

typedef struct {
	zb_buf_t *buf; /* request buffer, which receives the confirm */
	u32 valid;     /* requested channels, 11 to 26 only */
	u32 remain;    /* requested channels not visited yet */
	u32 visited;
	u8 active;
	u8 type;
	u8 duration;
	u8 page;
	u8 cur;         /* channel being scanned */
	u8 prevChannel; /* operating channel before the scan */
	u8 edCount;
	u8 ed[MAX_ED_SCAN_RESULTS_SUPPORTED];
	u8 beacons;
	u8 found; /* orphan scan: valid realignment seen */
	u8 dwellDone;
	u8 reqPending;    /* the request of this channel is not queued yet */
	u8 switchPending; /* the next channel waits for a frame on the air */
	u8 reqTries;
} _attribute_aligned_(4) mac_scan_t;

typedef struct {
	zb_buf_t *buf; /* request buffer of the pending start */
	u16 panId;
	u8 channel;
	u8 page;
	u8 beaconOrder;
	u8 superframeOrder;
	u8 active;
} _attribute_aligned_(4) mac_start_t;

static mac_assoc_t g_assoc;
static mac_scan_t g_scan;
static mac_start_t g_start;
static ev_timer_event_t g_scanTimer;
static ev_timer_event_t g_assocTimer;

static struct {
	zb_buf_t *buf;
	u8 prim;
} _attribute_aligned_(4) g_postQ[MLME_POST_SLOTS];
static u8 g_postCount;

/* ---- timers --------------------------------------------------------------- */

static void timerStart(ev_timer_event_t *t, u32 ms)
{
	if (ev_timer_exist(t)) {
		ev_unon_timer(t);
	}
	ev_on_timer(t, ms);
}

static void timerStop(ev_timer_event_t *t)
{
	if (ev_timer_exist(t)) {
		ev_unon_timer(t);
	}
}

static int scanTimerCb(void *data)
{
	(void)data;
	g_scan.dwellDone = 1;
	return 0;
}

static int assocTimerCb(void *data)
{
	(void)data;
	g_assoc.timerFired = 1;
	return 0;
}

static u32 respWaitMs(void)
{
	return (u32)g_zbMacPib.respWaitTime * MLME_BASE_SF_US / 1000u;
}

/* ---- queue to the NWK layer ------------------------------------------------ */

/* Posts a confirm or indication. On overflow it is kept for mac_mlmePoll, so
 * the order is preserved and the caller's buffer is never lost. */
static void mlmePost(u8 prim, zb_buf_t *buf)
{
	if (g_postCount == 0 && tl_zbPrimitivePost(TL_Q_MAC2NWK, prim, buf) == ZB_RET_OK) {
		return;
	}
	if (g_postCount < MLME_POST_SLOTS) {
		g_postQ[g_postCount].buf = buf;
		g_postQ[g_postCount].prim = prim;
		g_postCount++;
		return;
	}
	ZB_EXCEPTION_POST(SYS_EXCEPTTION_ZB_TASK_POST);
	zb_buf_free(buf);
}

static void mlmePostRetry(void)
{
	u8 i;

	while (g_postCount != 0) {
		if (tl_zbPrimitivePost(TL_Q_MAC2NWK, g_postQ[0].prim, g_postQ[0].buf) !=
		    ZB_RET_OK) {
			break;
		}
		for (i = 1; i < g_postCount; i++) {
			g_postQ[i - 1] = g_postQ[i];
		}
		g_postCount--;
	}
}

/* ---- addresses and headers ------------------------------------------------- */

static void addrExtSet(addr_t *a, const u8 *ext)
{
	a->addrMode = ZB_ADDR_64BIT_DEV;
	memcpy(a->addr.extAddr, ext, sizeof(addrExt_t));
}

#if MLME_PARENT
static void addrShortSet(addr_t *a, u16 s)
{
	a->addrMode = ZB_ADDR_16BIT_DEV_OR_BROADCAST;
	a->addr.shortAddr = s;
}
#endif

static void ownAddr(addr_t *a)
{
	addrExtSet(a, g_zbMacPib.extAddress);
}

static void addrToTl(tl_zb_addr_t *d, const addr_t *s)
{
	if (s->addrMode == ZB_ADDR_64BIT_DEV) {
		memcpy(d->extAddr, s->addr.extAddr, sizeof(addrExt_t));
	} else {
		d->shortAddr = s->addr.shortAddr;
	}
}

/* Frame control gives the address modes (mac.md 3.1). The sequence number is
 * left to mac_cmdSend, or set by the caller for an indirect frame. */
static void hdrInit(mac_hdr_t *h, u16 fcf, u16 dstPan, u16 srcPan)
{
	memset(h, 0, sizeof(*h));
	h->fcf = fcf;
	h->dstMode = (u8)MAC_FCF_DSTMODE(fcf);
	h->srcMode = (u8)MAC_FCF_SRCMODE(fcf);
	h->dstPan = dstPan;
	h->srcPan = srcPan;
}

/* ---- confirms ------------------------------------------------------------ */

static void scanReply(zb_buf_t *buf, u8 status, u8 type, u8 page, u8 size, u32 unscanned,
		      const u8 *ed)
{
	zb_mac_mlme_scan_conf_t *c = (zb_mac_mlme_scan_conf_t *)buf;

	/* The panDesc union is never filled: PAN descriptors come as beacon
	 * notifications (mac.md 10). Only the energy list is written. */
	c->status = status;
	c->scanType = type;
	c->channelPage = page;
	c->resultListSize = size;
	c->unscannedChannels = unscanned;
	if (ed != NULL && size != 0) {
		memcpy(c->resultList.energyDetectList, ed, size);
	}
	mlmePost(MAC_MLME_SCAN_CNF, buf);
}

static void startReply(zb_buf_t *buf, u8 status)
{
	mac_mlme_startCnf_t *c = (mac_mlme_startCnf_t *)buf;

	c->status = status;
	mlmePost(MAC_MLME_START_CNF, buf);
}

/* Confirm of MLME-ASSOCIATE. parent NULL gives an all-zero address. */
static void assocConfirm(zb_buf_t *buf, u8 status, const u8 *parent, u16 shortA)
{
	zb_mlme_associate_conf_t *c = (zb_mlme_associate_conf_t *)buf;

	if (parent != NULL) {
		memcpy(c->parentAddress, parent, sizeof(addrExt_t));
	} else {
		memset(c->parentAddress, 0, sizeof(addrExt_t));
	}
	c->shortAddress = shortA;
	c->status = status;
	memset(&c->sec, 0, sizeof(c->sec));
	mlmePost(MAC_MLME_ASSOCIATE_CNF, buf);
}

static void disassocConfirm(zb_buf_t *buf, u16 pan, const addr_t *dev, u8 status)
{
	zb_mlme_disassociate_conf_t *c = (zb_mlme_disassociate_conf_t *)buf;

	c->devPanId = pan;
	c->devAddr = *dev;
	c->status = status;
	mlmePost(MAC_MLME_DISASSOCIATE_CNF, buf);
}

#if MLME_PARENT
/* MLME-COMM-STATUS.indication, written into buf. src and dst must not point
 * into buf. */
static void commStatus(zb_buf_t *buf, u8 status, u8 isAssoc, const addr_t *src, const addr_t *dst)
{
	zb_mlme_comm_status_ind_t *c = (zb_mlme_comm_status_ind_t *)buf;

	c->panId = g_zbMacPib.panId;
	c->srcAddr = *src;
	c->dstAddr = *dst;
	c->status = status;
	c->isAssoc = isAssoc;
	memset(&c->sec, 0, sizeof(c->sec));
	mlmePost(MAC_MLME_COMM_STATUS_IND, buf);
}
#endif

/* ---- MLME-START ------------------------------------------------------------ */

static void startApply(u16 pan, u8 chan, u8 page, u8 bo, u8 so)
{
	g_zbMacPib.beaconOrder = bo;
	g_zbMacPib.superframeOrder = (bo == 15) ? 15 : so;
	g_zbMacPib.panId = pan;
	g_zbMacPib.phyPageCur = page;
	tl_zbMacChannelSet(chan);
	g_zbMacPib.associationPermit = 0; /* pib.md: MAC clears it at start */
	mac_rxStateUpdate();
}

/* ---- scan ------------------------------------------------------------------ */

/* Ends the scan. The channel from before the scan is restored when any channel
 * was visited; the result is posted with the buffer of the request. */
static void scanFinish(void)
{
	u8 st;
	u8 size;
	zb_buf_t *buf = g_scan.buf;

	timerStop(&g_scanTimer);
	g_scan.dwellDone = 0;
	if (g_scan.visited != 0) {
		tl_zbMacChannelSet(g_scan.prevChannel);
	}
	g_scan.active = 0;
	g_scan.buf = NULL;
	g_zbMacCtx.status = ZB_MAC_STATE_NORMAL;
	mac_rxStateUpdate();

	size = 0;
	st = MAC_SUCCESS;
	switch (g_scan.type) {
	case ED_SCAN:
		size = g_scan.edCount;
		break;
	case ACTIVE_SCAN:
		size = g_scan.beacons;
		if (size == 0) {
			st = MAC_STA_NO_BEACON;
		}
		break;
	default: /* ORPHAN_SCAN */
		if (!g_scan.found) {
			st = MAC_STA_NO_BEACON;
		}
		break;
	}
	scanReply(buf, st, g_scan.type, g_scan.page, size, g_scan.valid & ~g_scan.visited,
		  g_scan.ed);
}

/* Beacon request (active) or orphan notification (orphan), sent on the channel
 * just tuned. Both are broadcast without acknowledgement. The result is not
 * waited for: the receiver listens for the full time anyway (mac.md 10). */
static bool scanSendRequest(void)
{
	u8 st;
	mac_hdr_t h;
	u8 p[1];
	addr_t own;

	if (g_scan.type == ACTIVE_SCAN) {
		hdrInit(&h, 0x0803, MAC_PAN_ID_BROADCAST, 0);
		h.dst.shortAddr = MAC_SHORT_ADDR_BROADCAST;
		p[0] = MAC_CMD_BEACON_REQUEST;
		st = mac_cmdSend(&h, p, 1, MAC_TXK_BEACON_REQ, NULL);
	} else {
		hdrInit(&h, 0xC803, MAC_PAN_ID_BROADCAST, MAC_PAN_ID_BROADCAST);
		h.dst.shortAddr = MAC_SHORT_ADDR_BROADCAST;
		ownAddr(&own);
		addrToTl(&h.src, &own);
		p[0] = MAC_CMD_ORPHAN_NOTIFICATION;
		st = mac_cmdSend(&h, p, 1, MAC_TXK_ORPHAN_REQ, NULL);
	}
	return st == MAC_SUCCESS;
}

static void scanStartDwell(void)
{
	u32 ms;

	if (g_scan.type == ORPHAN_SCAN) {
		ms = respWaitMs();
	} else {
		ms = (((u32)1 << g_scan.duration) + 1u) * MLME_BASE_SF_US / 1000u;
	}
	timerStart(&g_scanTimer, ms);
}

/* The command buffer may still hold an earlier frame, the poll of an end
 * device for instance: the request is tried again shortly, and the dwell
 * starts once it is queued. */
static void scanAsk(void)
{
	if (!scanSendRequest() && g_scan.reqTries < SCAN_REQ_TRIES) {
		g_scan.reqTries++;
		g_scan.reqPending = 1;
		timerStart(&g_scanTimer, SCAN_REQ_RETRY_MS);
		return;
	}
	g_scan.reqPending = 0;
	scanStartDwell();
}

/* Visits the lowest requested channel that is not visited yet, or ends the
 * scan when none is left. */
static void scanNext(void)
{
	u8 ch;
	u32 bit;

	/* The channel is not changed under a frame and its acknowledgement. */
	if (mac_txInFlight()) {
		g_scan.switchPending = 1;
		timerStart(&g_scanTimer, SCAN_SWITCH_RETRY_MS);
		return;
	}
	g_scan.switchPending = 0;
	if (g_scan.remain == 0) {
		scanFinish();
		return;
	}
	for (ch = TL_ZB_MAC_CHANNEL_START; ch <= TL_ZB_MAC_CHANNEL_STOP; ch++) {
		if (g_scan.remain & ((u32)1 << ch)) {
			break;
		}
	}
	bit = (u32)1 << ch;
	g_scan.remain &= ~bit;
	g_scan.visited |= bit;
	g_scan.cur = ch;

	tl_zbMacChannelSet(ch);
	if (g_scan.type == ED_SCAN) {
		rf_startEDScan();
		scanStartDwell();
	} else {
		g_scan.reqTries = 0;
		scanAsk();
	}
}

/* End of the dwell on one channel. */
static void scanDwellEnd(void)
{
	u8 e;

	if (g_scan.switchPending) {
		scanNext();
		return;
	}
	if (g_scan.reqPending) {
		scanAsk();
		return;
	}
	if (g_scan.type == ED_SCAN) {
		e = rf_stopEDScan();
		if (g_scan.edCount < MAX_ED_SCAN_RESULTS_SUPPORTED) {
			g_scan.ed[g_scan.edCount] = e;
			g_scan.edCount++;
		}
	}
	/* A valid realignment ends the scan after its channel (mac.md 12.1). */
	if (g_scan.found) {
		scanFinish();
	} else {
		scanNext();
	}
}

void mac_scanReq(zb_buf_t *buf)
{
	zb_mac_mlme_scan_req_t *r = (zb_mac_mlme_scan_req_t *)buf;
	u32 chans = r->scanChannels & ZB_TRANSCEIVER_ALL_CHANNELS_MASK;
	u8 type = r->scanType;
	u8 dur = r->scanDuration;
	u8 page = r->channelPage;

	if (dur > 7 || (type != ED_SCAN && type != ACTIVE_SCAN && type != ORPHAN_SCAN)) {
		scanReply(buf, MAC_STA_INVALID_PARAMETER, type, page, 0, chans, NULL);
		return;
	}
	if (g_scan.active) {
		/* The running scan is not disturbed. */
		scanReply(buf, MAC_STA_IN_SCAN_DOING, type, page, 0, chans, NULL);
		return;
	}

	g_scan.buf = buf;
	g_scan.active = 1;
	g_scan.type = type;
	g_scan.duration = dur;
	g_scan.page = page;
	g_scan.valid = chans;
	g_scan.remain = chans;
	g_scan.visited = 0;
	g_scan.edCount = 0;
	g_scan.beacons = 0;
	g_scan.found = 0;
	g_scan.dwellDone = 0;
	g_scan.reqPending = 0;
	g_scan.switchPending = 0;
	g_scan.prevChannel = g_zbMacCtx.curChannel;

	if (type == ED_SCAN) {
		g_zbMacCtx.status = ZB_MAC_STATE_ED_SCAN;
	} else if (type == ACTIVE_SCAN) {
		g_zbMacCtx.status = ZB_MAC_STATE_ACTIVE_SCAN;
	} else {
		g_zbMacCtx.status = ZB_MAC_STATE_ORPHAN_SCAN;
	}
	mac_rxStateUpdate();
	scanNext();
}

void mac_mlmeBeaconSeen(void)
{
	if (g_scan.active && g_scan.type == ACTIVE_SCAN && g_scan.beacons != 0xFF) {
		g_scan.beacons++;
	}
}

bool mac_mlmeScanning(void)
{
	return g_scan.active != 0;
}

/* ---- MLME-START and MLME-RESET --------------------------------------------- */

void mac_startReq(zb_buf_t *buf)
{
	zb_mac_mlme_start_req_t *r = (zb_mac_mlme_start_req_t *)buf;
	u16 pan = r->panId;
	u8 chan = r->logicalChannel;
	u8 page = r->channelPage;
	u8 bo = r->beaconOrder;
	u8 so = r->superframeOrder;
	u8 st = MAC_SUCCESS;
#if MLME_PARENT
	u8 realign = r->coordRealignment;
#endif

	if (bo > 15 || (so > bo && so != 15) || g_zbNwkCtx.joined_pro) {
		st = MAC_STA_INVALID_PARAMETER;
	} else if (g_zbMacPib.shortAddress == MAC_SHORT_ADDR_NONE) {
		st = MAC_STA_NO_SHORT_ADDRESS;
	} else if (g_start.active) {
		st = MAC_STA_TX_ACTIVE;
	}
	if (st != MAC_SUCCESS) {
		startReply(buf, st);
		return;
	}

#if MLME_PARENT
	if (realign) {
		/* Broadcast realignment on the old channel and PAN, before the
		 * change. The change takes effect only when it was sent. */
		mac_hdr_t h;
		u8 p[8];
		addr_t own;

		hdrInit(&h, 0xC803, MAC_PAN_ID_BROADCAST, g_zbMacPib.panId);
		h.dst.shortAddr = MAC_SHORT_ADDR_BROADCAST;
		ownAddr(&own);
		addrToTl(&h.src, &own);
		p[0] = MAC_CMD_COORDINATOR_REALIGNMENT;
		zbi_put16(p + 1, pan);
		zbi_put16(p + 3, g_zbMacPib.shortAddress);
		p[5] = chan;
		zbi_put16(p + 6, MAC_SHORT_ADDR_BROADCAST);
		if (mac_cmdSend(&h, p, 8, MAC_TXK_REALIGN, buf) != MAC_SUCCESS) {
			startReply(buf, MAC_STA_CHANNEL_ACCESS_FAILURE);
			return;
		}
		g_start.buf = buf;
		g_start.panId = pan;
		g_start.channel = chan;
		g_start.page = page;
		g_start.beaconOrder = bo;
		g_start.superframeOrder = so;
		g_start.active = 1;
		return;
	}
#endif
	startApply(pan, chan, page, bo, so);
	startReply(buf, MAC_SUCCESS);
}

void mac_resetReq(zb_buf_t *buf)
{
	/* The PIB is kept whatever setAsDefault says (mac.md 13). */
	mac_mlme_reset_conf_t *c = (mac_mlme_reset_conf_t *)buf;

	c->status = MAC_SUCCESS;
	mlmePost(MAC_MLME_RESET_CNF, buf);
}

/* ---- association, child side ----------------------------------------------- */

static void assocFinish(u8 status, u16 shortA, const u8 *parent)
{
	zb_buf_t *buf = g_assoc.buf;

	timerStop(&g_assocTimer);
	g_assoc.timerFired = 0;
	g_assoc.state = AS_IDLE;
	g_assoc.buf = NULL;
	g_assoc.respGot = 0;
	mac_rxStateUpdate();
	assocConfirm(buf, status, parent, shortA);
}

static u8 assocReqSend(zb_buf_t *buf, u16 pan, const addr_t *coord, u8 cap)
{
	mac_hdr_t h;
	u8 p[2];
	addr_t own;

	/* Parent address short: 0xC823; extended: 0xCC23 (mac.md 3.3). */
	hdrInit(&h, coord->addrMode == ZB_ADDR_64BIT_DEV ? 0xCC23 : 0xC823, pan,
		MAC_PAN_ID_BROADCAST);
	addrToTl(&h.dst, coord);
	ownAddr(&own);
	addrToTl(&h.src, &own);
	p[0] = MAC_CMD_ASSOCIATION_REQUEST;
	p[1] = cap;
	return mac_cmdSend(&h, p, 2, MAC_TXK_ASSOC_REQ, buf);
}

/* Data request of a joining device, extended source (mac.md 9.1). */
static u8 assocPollSend(void)
{
	mac_hdr_t h;
	u8 p[1];
	addr_t own;

	hdrInit(&h, g_assoc.coord.addrMode == ZB_ADDR_64BIT_DEV ? 0xCC63 : 0xC863, g_zbMacPib.panId,
		0);
	addrToTl(&h.dst, &g_assoc.coord);
	ownAddr(&own);
	addrToTl(&h.src, &own);
	p[0] = MAC_CMD_DATA_REQUEST;
	return mac_cmdSend(&h, p, 1, MAC_TXK_ASSOC_POLL, NULL);
}

/* The response wait of the request ran out, or the poll wait did. */
static void assocTimeout(void)
{
	if (g_assoc.state == AS_REQ_WAIT) {
		if (assocPollSend() != MAC_SUCCESS) {
			assocFinish(MAC_STA_NO_RESOURCES, MAC_SHORT_ADDR_NONE, NULL);
			return;
		}
		g_assoc.pollInFlight = 1;
		g_assoc.state = AS_POLL;
	} else if (g_assoc.state == AS_POLL_WAIT) {
		assocFinish(MAC_STA_NO_DATA, MAC_SHORT_ADDR_NONE, NULL);
	}
}

void mac_assocReq(zb_buf_t *buf)
{
	zb_mlme_associate_req_t *r = (zb_mlme_associate_req_t *)buf;
	u8 chan = r->logicalChannel;
	u16 pan = r->coordPanId;
	addr_t coord = r->coordAddress;
	u8 cap;
	u8 st = MAC_SUCCESS;

	memcpy(&cap, &r->capbilityInfo, 1);

	if (g_assoc.state != AS_IDLE || g_assoc.pollInFlight) {
		st = MAC_STA_TX_ACTIVE;
	} else if (coord.addrMode != ZB_ADDR_16BIT_DEV_OR_BROADCAST &&
		   coord.addrMode != ZB_ADDR_64BIT_DEV) {
		st = MAC_STA_INVALID_PARAMETER;
	}
	if (st != MAC_SUCCESS) {
		assocConfirm(buf, st, NULL, MAC_SHORT_ADDR_NONE);
		return;
	}

	tl_zbMacChannelSet(chan);
	if (assocReqSend(buf, pan, &coord, cap) != MAC_SUCCESS) {
		assocConfirm(buf, MAC_STA_TX_ACTIVE, NULL, MAC_SHORT_ADDR_NONE);
		return;
	}
	g_assoc.buf = buf;
	g_assoc.coord = coord;
	g_assoc.respGot = 0;
	g_assoc.state = AS_REQ;
	mac_rxStateUpdate();
}

bool mac_mlmeAssocRxOn(void)
{
	return g_assoc.state != AS_IDLE;
}

bool mac_mlmeAssocAwaitingData(void)
{
	return g_assoc.state == AS_POLL_WAIT;
}

/* Association response from the parent (mac.md 9.1). Accepted at any time
 * while a request is outstanding. */
void mac_rxAssocRsp(mac_rxFrame_t *rx)
{
	u16 shortA;
	u8 status;

	if (g_assoc.state == AS_IDLE || rx->payloadLen < 4 ||
	    rx->hdr.srcMode != ZB_ADDR_64BIT_DEV) {
		zb_buf_free(rx->buf);
		return;
	}
	shortA = zbi_get16(rx->payload + 1);
	status = rx->payload[3];
	memcpy(g_assoc.respParent, rx->hdr.src.extAddr, sizeof(addrExt_t));
	zb_buf_free(rx->buf);

	g_zbMacPib.shortAddress = shortA;
	g_assoc.respStatus = status;
	g_assoc.respShort = shortA;
	if (g_assoc.state == AS_REQ) {
		/* The request is still queued; its completion confirms. */
		g_assoc.respGot = 1;
		return;
	}
	assocFinish(status, shortA, g_assoc.respParent);
}

/* ---- association and orphan, parent side ----------------------------------- */

void mac_rxAssocReq(mac_rxFrame_t *rx)
{
#if MLME_PARENT
	zb_mlme_associate_ind_t ind;
	u8 cap;

	if (rx->payloadLen < 2 || rx->hdr.srcMode != ZB_ADDR_64BIT_DEV) {
		zb_buf_free(rx->buf);
		return;
	}
	cap = rx->payload[1];
	memset(&ind, 0, sizeof(ind));
	memcpy(ind.devAddress, rx->hdr.src.extAddr, sizeof(addrExt_t));
	memcpy(&ind.capbilityInfo, &cap, 1);
	ind.lqi = rx->lqi;

	if (macAppIndCb != NULL && macAppIndCb->macAssociationReqRcvCb != NULL &&
	    !macAppIndCb->macAssociationReqRcvCb(&ind)) {
		zb_buf_free(rx->buf);
		return;
	}
	*(zb_mlme_associate_ind_t *)rx->buf = ind;
	mlmePost(MAC_MLME_ASSOCIATE_IND, rx->buf);
#else
	zb_buf_free(rx->buf);
#endif
}

/* MLME-ASSOCIATE.response: queued as an indirect transaction (mac.md 9.2). */
void mac_assocRsp(zb_buf_t *buf)
{
#if MLME_PARENT
	zb_mlme_associate_resp_t *r = (zb_mlme_associate_resp_t *)buf;
	u16 shortA;
	u8 status;
	addr_t child;
	addr_t own;
	mac_hdr_t h;
	mac_txFrame_t f;
	u8 frame[MAC_MAX_HDR_LEN + 4];
	u8 len;
	u8 st;

	if (g_zbNwkCtx.joined_pro) {
		zb_buf_free(buf);
		return;
	}
	shortA = r->shortAddress;
	status = r->status;
	addrExtSet(&child, r->devAddress);
	ownAddr(&own);

	hdrInit(&h, 0xCC63, g_zbMacPib.panId, 0);
	h.seq = ZB_MAC_DSN();
	ZB_INC_MAC_DSN();
	addrToTl(&h.dst, &child);
	addrToTl(&h.src, &own);
	len = mac_hdrBuild(frame, &h);
	frame[len] = MAC_CMD_ASSOCIATION_RESPONSE;
	zbi_put16(frame + len + 1, shortA);
	frame[len + 3] = status;

	f.frame = frame;
	f.len = len + 4;
	f.kind = MAC_TXK_ASSOC_RSP;
	f.buf = buf;
	f.trans = NULL;
	st = mac_indirectAdd(&f, ZB_ADDR_64BIT_DEV, child.addr.extAddr);
	if (st == MAC_SUCCESS) {
		return; /* the buffer goes with the transaction */
	}
	commStatus(buf, st, 1, &own, &child);
#else
	zb_buf_free(buf);
#endif
}

void mac_rxOrphan(mac_rxFrame_t *rx)
{
#if MLME_PARENT
	mac_mlme_orphan_ind_t ind;

	if (rx->hdr.srcMode != ZB_ADDR_64BIT_DEV) {
		zb_buf_free(rx->buf);
		return;
	}
	memcpy(ind.orphanAddr, rx->hdr.src.extAddr, sizeof(addrExt_t));
	*(mac_mlme_orphan_ind_t *)rx->buf = ind;
	mlmePost(MAC_MLME_ORPHAN_IND, rx->buf);
#else
	/* An end device may discard orphan notifications (mac.md 12.2). */
	zb_buf_free(rx->buf);
#endif
}

/* MLME-ORPHAN.response: a realignment to the orphan, with acknowledgement. */
void mac_orphanRsp(zb_buf_t *buf)
{
#if MLME_PARENT
	mac_mlme_orphan_resp_t *r = (mac_mlme_orphan_resp_t *)buf;
	addr_t orphan;
	addr_t shortD;
	addr_t own;
	mac_hdr_t h;
	u8 p[8];
	u8 st;

	addrExtSet(&orphan, r->orphanAddr);
	addrShortSet(&shortD, r->shortAddr);
	if (!r->associated) {
		zb_buf_free(buf);
		return;
	}

	ownAddr(&own);
	hdrInit(&h, 0xCC23, MAC_PAN_ID_BROADCAST, g_zbMacPib.panId);
	addrToTl(&h.dst, &orphan);
	addrToTl(&h.src, &own);
	p[0] = MAC_CMD_COORDINATOR_REALIGNMENT;
	zbi_put16(p + 1, g_zbMacPib.panId);
	zbi_put16(p + 3, g_zbMacPib.shortAddress);
	p[5] = g_zbMacCtx.curChannel;
	zbi_put16(p + 6, shortD.addr.shortAddr);

	st = mac_cmdSend(&h, p, 8, MAC_TXK_ORPHAN_RSP, buf);
	if (st != MAC_SUCCESS) {
		commStatus(buf, st, 0, &orphan, &shortD);
	}
#else
	zb_buf_free(buf);
#endif
}

/* Orphan notification and realignment outside a scan are ignored, as is a
 * realignment that does not match (mac.md 12.1). */
void mac_rxRealign(mac_rxFrame_t *rx)
{
	const u8 *p = rx->payload;

	if (g_scan.active && g_scan.type == ORPHAN_SCAN && !g_scan.found && rx->payloadLen >= 8) {
		u16 pan = zbi_get16(p + 1);
		u16 sender = zbi_get16(p + 3);
		u16 assigned = zbi_get16(p + 6);

		if (pan == g_zbMacPib.panId && p[5] == g_scan.cur &&
		    assigned == g_zbMacPib.shortAddress) {
			g_zbMacPib.coordShortAddress = sender;
			if (rx->hdr.srcMode == ZB_ADDR_64BIT_DEV) {
				memcpy(g_zbMacPib.coordExtAddress, rx->hdr.src.extAddr,
				       sizeof(addrExt_t));
			} else {
				memset(g_zbMacPib.coordExtAddress, 0, sizeof(addrExt_t));
			}
			g_scan.found = 1;
		}
	}
	zb_buf_free(rx->buf);
}

void mac_rxPanConflict(mac_rxFrame_t *rx)
{
#if defined(ZB_COORDINATOR_ROLE)
	zb_mlme_sync_loss_ind_t *s = (zb_mlme_sync_loss_ind_t *)rx->buf;
	u16 pan = g_zbMacPib.panId;
	u8 chan = g_zbMacCtx.curChannel;
	u8 page = g_zbMacPib.phyPageCur;

	s->panId = pan;
	s->reason = ZB_SYNC_LOSS_REASON_PAN_ID_CONFLICT;
	s->logicalChannel = chan;
	s->channelPage = page;
	mlmePost(MAC_MLME_SYNC_LOSS_IND, rx->buf);
#else
	zb_buf_free(rx->buf);
#endif
}

/* ---- disassociation -------------------------------------------------------- */

void mac_disassocReq(zb_buf_t *buf)
{
	zb_mlme_disassociate_req_t *r = (zb_mlme_disassociate_req_t *)buf;
	u16 pan = r->devPanId;
	addr_t dev = r->devAddr;
	u8 reason = r->disassociateReason;
	u8 indirect = r->txIndirect;
	u8 ok = (pan == g_zbMacPib.panId);
	mac_hdr_t h;
	u8 p[2];
	addr_t own;
	u8 st;

	if (dev.addrMode != ZB_ADDR_16BIT_DEV_OR_BROADCAST && dev.addrMode != ZB_ADDR_64BIT_DEV) {
		ok = 0;
	}
#ifndef ZB_COORDINATOR_ROLE
	/* End device and router: only the parent may be told. */
	if (ok) {
		if (dev.addrMode == ZB_ADDR_64BIT_DEV) {
			ok = memcmp(dev.addr.extAddr, g_zbMacPib.coordExtAddress,
				    sizeof(addrExt_t)) == 0;
		} else {
			ok = (dev.addr.shortAddr == g_zbMacPib.coordShortAddress);
		}
	}
#endif
	if (!ok) {
		disassocConfirm(buf, pan, &dev, MAC_STA_INVALID_PARAMETER);
		return;
	}

	hdrInit(&h, dev.addrMode == ZB_ADDR_64BIT_DEV ? 0xCC63 : 0xC863, g_zbMacPib.panId, 0);
	addrToTl(&h.dst, &dev);
	ownAddr(&own);
	addrToTl(&h.src, &own);
	p[0] = MAC_CMD_DISASSOCIATION_NOTIFICATION;
	p[1] = reason;

#if defined(ZB_COORDINATOR_ROLE)
	if (indirect) {
		mac_txFrame_t f;
		u8 frame[MAC_MAX_HDR_LEN + 2];
		u8 addr[sizeof(addrExt_t)];
		u8 len;

		h.seq = ZB_MAC_DSN();
		ZB_INC_MAC_DSN();
		len = mac_hdrBuild(frame, &h);
		frame[len] = p[0];
		frame[len + 1] = p[1];
		f.frame = frame;
		f.len = len + 2;
		f.kind = MAC_TXK_DISASSOC;
		f.buf = buf;
		f.trans = NULL;
		if (dev.addrMode == ZB_ADDR_16BIT_DEV_OR_BROADCAST) {
			zbi_put16(addr, dev.addr.shortAddr);
		} else {
			memcpy(addr, dev.addr.extAddr, sizeof(addrExt_t));
		}
		st = mac_indirectAdd(&f, dev.addrMode, addr);
		if (st != MAC_SUCCESS) {
			disassocConfirm(buf, pan, &dev, st);
		}
		return;
	}
#else
	(void)indirect; /* ignored outside the coordinator */
#endif
	st = mac_cmdSend(&h, p, 2, MAC_TXK_DISASSOC, buf);
	if (st != MAC_SUCCESS) {
		disassocConfirm(buf, pan, &dev, st);
	}
}

void mac_rxDisassoc(mac_rxFrame_t *rx)
{
	zb_mlme_disassociate_ind_t ind;

	if (rx->payloadLen < 2 || rx->hdr.srcMode != ZB_ADDR_64BIT_DEV) {
		zb_buf_free(rx->buf);
		return;
	}
	memset(&ind, 0, sizeof(ind));
	memcpy(ind.devAddress, rx->hdr.src.extAddr, sizeof(addrExt_t));
	ind.disassociateReason = rx->payload[1];
	*(zb_mlme_disassociate_ind_t *)rx->buf = ind;
	mlmePost(MAC_MLME_DISASSOCIATE_IND, rx->buf);
}

/* ---- completions ----------------------------------------------------------- */

static int txOk(u8 status)
{
	return status == MAC_SUCCESS || status == MAC_STA_FRAME_PENDING;
}

void mac_mlmeTxDone(const mac_txFrame_t *f, u8 status)
{
	switch (f->kind) {
	case MAC_TXK_BEACON_REQ:
	case MAC_TXK_ORPHAN_REQ:
		/* Scan requests: the scan does not wait for them. */
		break;

	case MAC_TXK_ASSOC_REQ:
		if (g_assoc.state != AS_REQ) {
			break;
		}
		if (g_assoc.respGot) {
			assocFinish(g_assoc.respStatus, g_assoc.respShort, g_assoc.respParent);
		} else if (txOk(status)) {
			g_assoc.state = AS_REQ_WAIT;
			timerStart(&g_assocTimer, respWaitMs());
		} else {
			assocFinish(status, MAC_SHORT_ADDR_NONE, NULL);
		}
		break;

	case MAC_TXK_ASSOC_POLL:
		g_assoc.pollInFlight = 0;
		if (g_assoc.state != AS_POLL) {
			/* The response came first: nothing more to do. */
			break;
		}
		if (txOk(status)) {
			g_assoc.state = AS_POLL_WAIT;
			timerStart(&g_assocTimer, respWaitMs());
			mac_rxStateUpdate();
		} else {
			assocFinish(status, MAC_SHORT_ADDR_NONE, NULL);
		}
		break;

	case MAC_TXK_REALIGN:
		if (!g_start.active) {
			break;
		}
		g_start.active = 0;
		if (status == MAC_SUCCESS) {
			startApply(g_start.panId, g_start.channel, g_start.page,
				   g_start.beaconOrder, g_start.superframeOrder);
		}
		startReply(f->buf, status);
		break;

	case MAC_TXK_DISASSOC:
		if (f->buf != NULL) {
			zb_mlme_disassociate_req_t *r = (zb_mlme_disassociate_req_t *)f->buf;
			u16 pan = r->devPanId;
			addr_t dev = r->devAddr;

			disassocConfirm(f->buf, pan, &dev, status);
		}
		break;

#if MLME_PARENT
	case MAC_TXK_ASSOC_RSP:
		if (f->buf != NULL) {
			zb_mlme_associate_resp_t *r = (zb_mlme_associate_resp_t *)f->buf;
			addr_t child;
			addr_t own;

			addrExtSet(&child, r->devAddress);
			ownAddr(&own);
			commStatus(f->buf, status, 1, &own, &child);
		}
		break;

	case MAC_TXK_ORPHAN_RSP:
		if (f->buf != NULL) {
			mac_mlme_orphan_resp_t *r = (mac_mlme_orphan_resp_t *)f->buf;
			addr_t orphan;
			addr_t shortD;

			addrExtSet(&orphan, r->orphanAddr);
			addrShortSet(&shortD, r->shortAddr);
			commStatus(f->buf, status, 0, &orphan, &shortD);
		}
		break;
#endif

	default:
		/* Kinds of other modules never reach here. */
		break;
	}
}

/* ---- main context ---------------------------------------------------------- */

void mac_mlmeInit(void)
{
	timerStop(&g_scanTimer);
	timerStop(&g_assocTimer);
	g_scanTimer.cb = scanTimerCb;
	g_scanTimer.data = NULL;
	g_assocTimer.cb = assocTimerCb;
	g_assocTimer.data = NULL;
	memset(&g_assoc, 0, sizeof(g_assoc));
	memset(&g_scan, 0, sizeof(g_scan));
	memset(&g_start, 0, sizeof(g_start));
	g_postCount = 0;
}

void mac_mlmePoll(void)
{
	mlmePostRetry();
	if (g_scan.dwellDone) {
		g_scan.dwellDone = 0;
		if (g_scan.active) {
			scanDwellEnd();
		}
	}
	if (g_assoc.timerFired) {
		g_assoc.timerFired = 0;
		assocTimeout();
	}
}
