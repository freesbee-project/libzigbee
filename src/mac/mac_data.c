/* SPDX-License-Identifier: Apache-2.0 */
/* MCPS-DATA, polling (child side) and beacons in both directions (mac.md 6, 7,
 * 11). Indirect transactions of parents are in mac_indirect.c. */
#include "zbi.h"
#include "mac_int.h"
#include "ev.h"
#include "ev_timer.h"
#include "random.h"
#include "aps_api.h"
#include "nwk_ctx.h"
#include "nwk_neighbor.h"

/* Confirmed-but-not-deliverable primitives are retried through the task queue. */
#define MAC_RSSI_NONE        (-110) /* mac.md 5.3 */
#define BEACON_TRIES         3      /* mac.md 11.2 */
#define BEACON_DELAY_MIN_MS  1
#define BEACON_DELAY_SPAN_MS 21
#define BEACON_PAYLOAD_LEN   15  /* mac.md 11.1 */
#define BEACON_HDR_FIELDS    4   /* superframe, GTS, pending spec */
#define ZB_PHY_FRAME_SYMBOLS 296 /* ZB_PHY_MAX_FRAME_DURATION */
#define WAIT_TIME_LIMIT      0xffffu
#define BEACON_ORDER_OFF     15 /* mac.md 3.5: beacon order and SO 15 */

/* Window after a poll (7.2) and the beacon delay (11.2): software timers, so
 * that they do not depend on the main loop's pace. */
static ev_timer_event_t windowEvt;
static ev_timer_event_t beaconEvt;
static bool beaconDue;    /* a beacon waits for the command buffer */
static bool beaconReqDue; /* so does a stand-alone beacon request */

/* ---- helpers ------------------------------------------------------------ */

static void copyAddr(addr_t *a, u8 mode, const tl_zb_addr_t *s)
{
	a->addrMode = mode;
	if (mode == ZB_ADDR_16BIT_DEV_OR_BROADCAST) {
		a->addr.shortAddr = s->shortAddr;
	} else if (mode == ZB_ADDR_64BIT_DEV) {
		memcpy(a->addr.extAddr, s->extAddr, sizeof(addrExt_t));
	}
}

/* Destination as the MAC confirm reports it (mac.md 6.2). */
static u16 confirmDst(u8 mode, u16 shortAddr)
{
	if (mode == ZB_ADDR_16BIT_DEV_OR_BROADCAST) {
		return shortAddr;
	}
	if (mode == ZB_ADDR_64BIT_DEV) {
		return MAC_ADDR_USE_EXT;
	}
	return MAC_SHORT_ADDR_NONE;
}

/* Posts a confirm; on overflow the buffer stays with us, so it is retried
 * through the task queue. tl_zbTaskPost releases it if that overflows too. */
static void retryDataCnf(void *arg);
static void retryPollCnf(void *arg);

static void postDataCnf(zb_buf_t *buf)
{
	if (tl_zbPrimitivePost(TL_Q_MAC2NWK, MAC_MCPS_DATA_CNF, buf) != ZB_RET_OK) {
		tl_zbTaskPost(retryDataCnf, buf);
	}
}

static void postPollCnf(zb_buf_t *buf)
{
	if (tl_zbPrimitivePost(TL_Q_MAC2NWK, MAC_MLME_POLL_CNF, buf) != ZB_RET_OK) {
		tl_zbTaskPost(retryPollCnf, buf);
	}
}

static void retryDataCnf(void *arg)
{
	postDataCnf((zb_buf_t *)arg);
}

static void retryPollCnf(void *arg)
{
	postPollCnf((zb_buf_t *)arg);
}

/* Writes the MCPS-DATA.confirm over the request and posts it. All values come
 * from the caller, so the frame in the buffer may be overwritten. */
static void dataConfirmFields(zb_buf_t *buf, u8 handle, u8 *msdu, u16 macDst, u8 status, s8 rssi)
{
	zb_mscp_data_conf_t c;

	buf->hdr.rssi = rssi;
	buf->hdr.macTxFifo = 0;
	memset(&c, 0, sizeof c);
	c.msdu = msdu;
	c.msduHandle = handle;
	c.status = status;
	c.macDstAddr = macDst;
	c.rssi = rssi;
	c.lqi = rf_getLqi(rssi);
	memcpy(buf->buf, &c, sizeof c);
	postDataCnf(buf);
}

/* ---- MCPS-DATA.request (mac.md 6.1) -------------------------------------- */

void tl_zbMacMcpsDataRequestProc(void *arg)
{
	zb_buf_t *buf = (zb_buf_t *)arg;
	/* The request lies at offset 0 and is overwritten by the header below,
	 * so every field is read first. */
	zb_mscp_data_req_t req;
	mac_hdr_t h;
	u8 hdrBuf[MAC_MAX_HDR_LEN];
	u8 *frame;
	u32 off;
	u8 hl, len, status;
	u8 ack, compress, bcast;
	mac_txFrame_t f;

	memcpy(&req, buf->buf, sizeof req);
	if (req.dstAddr.addrMode > ZB_ADDR_64BIT_DEV ||
	    req.dstAddr.addrMode == ZB_ADDR_16BIT_GROUP ||
	    req.srcAddr.addrMode > ZB_ADDR_64BIT_DEV ||
	    req.srcAddr.addrMode == ZB_ADDR_16BIT_GROUP) {
		dataConfirmFields(buf, req.msduHandle, req.msdu, MAC_SHORT_ADDR_NONE,
				  MAC_STA_INVALID_PARAMETER, MAC_RSSI_NONE);
		return;
	}

	bcast = req.dstAddr.addrMode == ZB_ADDR_16BIT_DEV_OR_BROADCAST &&
		req.dstAddr.addr.shortAddr == MAC_SHORT_ADDR_BROADCAST;
	ack = (req.txOptions & MAC_TX_OPTION_ACKNOWLEDGED_BIT) != 0 && !bcast;
	compress = req.dstAddr.addrMode != ZB_ADDR_NO_ADDR &&
		   req.srcAddr.addrMode != ZB_ADDR_NO_ADDR && req.dstPanId == g_zbMacPib.panId;

	memset(&h, 0, sizeof h);
	h.fcf = MAC_FRAME_TYPE_DATA | (ack ? MAC_FCF_ACKREQ : 0) |
		(compress ? MAC_FCF_COMPRESS : 0) | ((u16)req.dstAddr.addrMode << 10) |
		((u16)req.srcAddr.addrMode << 14);
	h.dstMode = req.dstAddr.addrMode;
	h.srcMode = req.srcAddr.addrMode;
	h.dstPan = req.dstPanId;
	h.srcPan = compress ? req.dstPanId : g_zbMacPib.panId;
	if (h.dstMode == ZB_ADDR_16BIT_DEV_OR_BROADCAST) {
		h.dst.shortAddr = req.dstAddr.addr.shortAddr;
	} else if (h.dstMode == ZB_ADDR_64BIT_DEV) {
		memcpy(h.dst.extAddr, req.dstAddr.addr.extAddr, sizeof(addrExt_t));
	}
	if (h.srcMode == ZB_ADDR_16BIT_DEV_OR_BROADCAST) {
		h.src.shortAddr = g_zbMacPib.shortAddress;
	} else if (h.srcMode == ZB_ADDR_64BIT_DEV) {
		memcpy(h.src.extAddr, g_zbMacPib.extAddress, sizeof(addrExt_t));
	}
	h.seq = ZB_MAC_DSN();

	hl = mac_hdrBuild(hdrBuf, &h);
	len = (u8)(hl + req.msduLength);
	if (len > MAC_MAX_FRAME) {
		dataConfirmFields(buf, req.msduHandle, req.msdu,
				  confirmDst(h.dstMode, h.dst.shortAddr), MAC_STA_FRAME_TOO_LONG,
				  MAC_RSSI_NONE);
		return;
	}
	/* The header goes in front of the payload, inside the buffer. */
	if (req.msdu == NULL) {
		dataConfirmFields(buf, req.msduHandle, req.msdu,
				  confirmDst(h.dstMode, h.dst.shortAddr), MAC_STA_INVALID_PARAMETER,
				  MAC_RSSI_NONE);
		return;
	}
	off = (u32)(req.msdu - buf->buf);
	if (off < hl || off + req.msduLength + 2 > ZB_BUF_SIZE) {
		dataConfirmFields(buf, req.msduHandle, req.msdu,
				  confirmDst(h.dstMode, h.dst.shortAddr), MAC_STA_INVALID_PARAMETER,
				  MAC_RSSI_NONE);
		return;
	}
	frame = buf->buf + off - hl;
	memcpy(frame, hdrBuf, hl);
	ZB_INC_MAC_DSN();

	if (h.dstMode == ZB_ADDR_16BIT_DEV_OR_BROADCAST) {
		if (bcast) {
			g_sysDiags.macTxBcast++;
		} else {
			g_sysDiags.macTxUcast++;
		}
	}

	/* What the confirm needs, kept in the header of the buffer (see
	 * mac_dataConfirm). */
	buf->hdr.handle = req.msduHandle;
	buf->hdr.id = (u8)(frame - buf->buf);
	buf->hdr.macTxFifo = 1;

	f.frame = frame;
	f.len = len;
	f.kind = MAC_TXK_DATA;
	f.buf = buf;
	f.trans = NULL;

#if ZB_ROUTER_ROLE
	if ((req.txOptions & MAC_TX_OPTION_INDIRECT_TRANSMISSION_BIT) && !bcast &&
	    (h.dstMode == ZB_ADDR_16BIT_DEV_OR_BROADCAST || h.dstMode == ZB_ADDR_64BIT_DEV)) {
		/* Kept by the indirect queue; the confirm comes at its completion,
		 * in this buffer. */
		status = mac_indirectAdd(&f, h.dstMode, (const u8 *)&h.dst);
		if (status == MAC_SUCCESS) {
			return;
		}
		mac_dataConfirm(buf, status, MAC_RSSI_NONE);
		return;
	}
#endif

	status = mac_txEnqueue(&f);
	if (status != MAC_SUCCESS) {
		mac_dataConfirm(buf, status, MAC_RSSI_NONE);
	}
}

/* Completion of a data frame, main context, from mac_txDone. Also used by the
 * indirect queue. The frame is still in the buffer; the header tells where. */
void mac_dataConfirm(zb_buf_t *buf, u8 status, s8 rssi)
{
	u8 handle = buf->hdr.handle;
	u32 off = buf->hdr.id;
	u8 *frame = buf->buf + off;
	mac_hdr_t h;
	u8 *msdu;

	memset(&h, 0, sizeof h);
	if (!mac_hdrParse(&h, frame, (u8)(ZB_BUF_SIZE - off))) {
		h.len = 0;
	}
	msdu = frame + h.len;
	dataConfirmFields(buf, handle, msdu, confirmDst(h.dstMode, h.dst.shortAddr), status, rssi);
}

/* ---- polling, child side (mac.md 7) -------------------------------------- */

/* Ends the receive window; caller has already decided it is over. */
static void windowEnd(void)
{
	if (g_zbMacCtx.indirectData) {
		g_zbMacCtx.indirectData = 0;
		mac_rxStateUpdate();
		mac_trigger_tx(NULL);
	}
}

static int windowTimeoutCb(void *arg)
{
	(void)arg;
	windowEnd();
	return -1;
}

void mac_pollWindowOpen(void)
{
	u32 ms = (u32)g_zbMacPib.frameTotalWaitTime * ZB_US_PER_SYMBOL / 1000;

	if (ms == 0) {
		ms = 1;
	}
	windowEvt.cb = windowTimeoutCb;
	windowEvt.data = NULL;
	ev_on_timer(&windowEvt, ms);
	g_zbMacCtx.indirectData = 1;
	mac_rxStateUpdate();
}

void mac_pollWindowClose(void)
{
	ev_unon_timer(&windowEvt);
	windowEnd();
}

/* MLME-POLL.request: data request command to the coordinator (mac.md 7.1). */
void mac_pollReq(zb_buf_t *buf)
{
	mac_mlme_poll_req_t req;
	mac_hdr_t h;
	u8 cmd = MAC_CMD_DATA_REQUEST;
	u8 shortSrc = g_zbMacPib.shortAddress <= 0xfffdu;
	u8 st;

	memcpy(&req, buf->buf, sizeof req);

	if (req.coordAddrMode != ZB_ADDR_16BIT_DEV_OR_BROADCAST &&
	    req.coordAddrMode != ZB_ADDR_64BIT_DEV) {
		mac_pollDone(buf, MAC_STA_INVALID_PARAMETER);
		return;
	}

	memset(&h, 0, sizeof h);
	h.fcf = MAC_FRAME_TYPE_COMMAND | MAC_FCF_ACKREQ | MAC_FCF_COMPRESS |
		((u16)req.coordAddrMode << 10) |
		((u16)(shortSrc ? ZB_ADDR_16BIT_DEV_OR_BROADCAST : ZB_ADDR_64BIT_DEV) << 14);
	h.dstMode = req.coordAddrMode;
	h.dstPan = g_zbMacPib.panId;
	h.dst = req.coordAddr;
	h.srcMode = shortSrc ? ZB_ADDR_16BIT_DEV_OR_BROADCAST : ZB_ADDR_64BIT_DEV;
	h.srcPan = g_zbMacPib.panId;
	if (shortSrc) {
		h.src.shortAddr = g_zbMacPib.shortAddress;
	} else {
		memcpy(h.src.extAddr, g_zbMacPib.extAddress, sizeof(addrExt_t));
	}

	st = mac_cmdSend(&h, &cmd, 1, MAC_TXK_POLL, buf);
	if (st != MAC_SUCCESS) {
		mac_pollDone(buf, MAC_STA_NO_RESOURCES);
	}
}

/* Completion of MAC_TXK_POLL. An acknowledgement without pending bit is
 * MAC_STA_NO_DATA; a pending bit opens the receive window. */
void mac_pollDone(zb_buf_t *buf, u8 status)
{
	mac_mlme_poll_conf_t c;
	u8 st = status;

	if (st == MAC_SUCCESS) {
		st = MAC_STA_NO_DATA;
	}
	if (st == MAC_STA_FRAME_PENDING) {
		mac_pollWindowOpen();
	}
	c.status = st;
	memcpy(buf->buf, &c, sizeof c);
	postPollCnf(buf);
}

/* ---- beacons (mac.md 11) ------------------------------------------------- */

/* Layout of a received beacon payload (mac.md 3.5). FALSE when it is not one
 * this stack accepts (11.1). */
static bool beaconLayout(const u8 *p, u8 n, u16 *sf, u8 *pend, u8 *payloadOff)
{
	u8 listLen;
	u8 gts;

	if (n < BEACON_HDR_FIELDS) {
		return false;
	}
	*sf = zbi_get16(p);
	gts = p[2];
	*pend = p[3];
	if ((*sf & 0x0fff) != 0x0fff || gts != 0) {
		return false;
	}
	listLen = (u8)((*pend & 7) * 2 + ((*pend >> 4) & 7) * 8);
	if (n < BEACON_HDR_FIELDS + listLen + BEACON_PAYLOAD_LEN) {
		return false;
	}
	*payloadOff = (u8)(BEACON_HDR_FIELDS + listLen);
	return true;
}

/* MLME-BEACON-NOTIFY.indication (mac.md 11.1). */
void mac_rxBeacon(mac_rxFrame_t *rx)
{
	const u8 *p = rx->payload;
	u16 sf = 0;
	u8 pend = 0;
	u8 off = 0;
	u8 pl[BEACON_PAYLOAD_LEN];
	u8 *psdu;
	zb_mlme_beacon_notify_ind_t ind;

	if (!beaconLayout(p, rx->payloadLen, &sf, &pend, &off)) {
		zb_buf_free(rx->buf);
		return;
	}
	mac_mlmeBeaconSeen();
	if (macAppIndCb && macAppIndCb->macBeaconRcvCb && !macAppIndCb->macBeaconRcvCb(rx->frame)) {
		zb_buf_free(rx->buf);
		return;
	}
	if (g_zbMacPib.autoReq) {
		zb_buf_free(rx->buf);
		return;
	}

	/* The indication overlaps the frame: everything is taken from the frame
	 * first, the payload is saved and put back at the end of the buffer. */
	memcpy(pl, p + off, BEACON_PAYLOAD_LEN);
	psdu = rx->buf->buf + ZB_BUF_SIZE - BEACON_PAYLOAD_LEN;
	memcpy(psdu, pl, BEACON_PAYLOAD_LEN);

	memset(&ind, 0, sizeof ind);
	ind.panDesc.timestamp = rx->timestamp;
	ind.panDesc.coordPanId = rx->hdr.srcPan;
	ind.panDesc.superframeSpec = sf;
	copyAddr(&ind.panDesc.coordAddr, rx->hdr.srcMode, &rx->hdr.src);
	ind.panDesc.logicalChannel = g_zbMacCtx.curChannel;
	ind.panDesc.channelPage = 0;
	ind.panDesc.linkQuality = rx->lqi;
	ind.pAddrList = NULL;
	ind.psdu = psdu;
	ind.bsn = rx->hdr.seq;
	ind.pendAddrSpec = pend;
	ind.psduLength = BEACON_PAYLOAD_LEN;
	memcpy(rx->buf->buf, &ind, sizeof ind);

	/* Overflow releases the buffer inside the queue (common.md 4.2). */
	tl_zbPrimitivePost(TL_Q_MAC2NWK, MAC_MLME_BEACON_NOTIFY_IND, rx->buf);
}

/* Beacon request, a stand-alone one, all roles (mac.md 10, last paragraph). */
void mac_beaconRequestSend(void)
{
	mac_hdr_t h;
	u8 cmd = MAC_CMD_BEACON_REQUEST;

	memset(&h, 0, sizeof h);
	h.fcf = MAC_FRAME_TYPE_COMMAND | ((u16)ZB_ADDR_16BIT_DEV_OR_BROADCAST << 10);
	h.dstMode = ZB_ADDR_16BIT_DEV_OR_BROADCAST;
	h.dstPan = MAC_PAN_ID_BROADCAST;
	h.dst.shortAddr = MAC_SHORT_ADDR_BROADCAST;
	beaconReqDue = mac_cmdSend(&h, &cmd, 1, MAC_TXK_BEACON_REQ, NULL) == MAC_STA_TX_ACTIVE;
}

#if ZB_ROUTER_ROLE

/* Sends the pending beacon once the command buffer is free. */
static void beaconSend(void)
{
	mac_hdr_t h;
	u8 pl[BEACON_HDR_FIELDS + sizeof(zb_mac_beacon_payload_t)];
	u8 n;
	zb_superframe_spec_t sf;

	nwk_beaconPayloadUpdate();

	memset(&h, 0, sizeof h);
	h.fcf = MAC_FRAME_BEACON | ((u16)ZB_ADDR_16BIT_DEV_OR_BROADCAST << 14);
	h.srcMode = ZB_ADDR_16BIT_DEV_OR_BROADCAST;
	h.srcPan = g_zbMacPib.panId;
	h.src.shortAddr = g_zbMacPib.shortAddress;

	memset(&sf, 0, sizeof sf);
	sf.beaconOrder = BEACON_ORDER_OFF;
	sf.superframeOrder = BEACON_ORDER_OFF;
	sf.finalCapSlot = BEACON_ORDER_OFF;
	sf.batteryLifeExtension = g_zbMacPib.battLifeExt ? 1 : 0;
	sf.panCoordinator = aps_ib.aps_designated_coordinator ? 1 : 0;
	sf.associatePermit = g_zbMacPib.associationPermit ? 1 : 0;
	memcpy(pl, &sf, 2);
	pl[2] = 0; /* GTS specification */
	pl[3] = 0; /* pending address specification */

	n = g_zbMacPib.beaconPayloadLen;
	if (n > sizeof(zb_mac_beacon_payload_t)) {
		n = sizeof(zb_mac_beacon_payload_t);
	}
	memcpy(pl + BEACON_HDR_FIELDS, &g_zbMacPib.beaconPayload, n);

	if (mac_cmdSend(&h, pl, (u8)(BEACON_HDR_FIELDS + n), MAC_TXK_BEACON, NULL) == MAC_SUCCESS) {
		beaconDue = false;
	}
}

static int beaconDelayCb(void *arg)
{
	(void)arg;
	beaconDue = true;
	return -1;
}

/* Beacon request received (mac.md 11.2). */
void mac_rxBeaconReq(mac_rxFrame_t *rx)
{
	bool ok;

	ok = macAppIndCb == NULL || macAppIndCb->macBeaconReqRcvCb == NULL ||
	     macAppIndCb->macBeaconReqRcvCb(rx->frame);
	ok = ok && g_zbNwkCtx.joined && !g_zbNwkCtx.joined_pro;
	ok = ok && rx->lqi >= NWK_NEIGHBORTBL_ADD_LQITHRESHOLD;
	ok = ok && g_zbNIB.capabilityInfo.devType;
	ok = ok && g_zbMacPib.beaconPayloadLen != 0;
	ok = ok && g_zbMacCtx.beaconTriesNum == 0;
	ok = ok && rx->payloadLen >= 1 && rx->payload[0] == MAC_CMD_BEACON_REQUEST;

	if (ok) {
		g_zbMacCtx.beaconTriesNum = BEACON_TRIES;
		beaconDue = false;
		beaconEvt.cb = beaconDelayCb;
		beaconEvt.data = NULL;
		ev_on_timer(&beaconEvt, BEACON_DELAY_MIN_MS + (u32)(rand() % BEACON_DELAY_SPAN_MS));
	}
	zb_buf_free(rx->buf);
}

/* Completion of MAC_TXK_BEACON. A failed beacon is built again, up to
 * BEACON_TRIES in all (mac.md 11.2). */
void mac_beaconDone(u8 status)
{
	if (status == MAC_SUCCESS) {
		g_zbMacCtx.beaconTriesNum = 0;
	} else if (g_zbMacCtx.beaconTriesNum > 1) {
		g_zbMacCtx.beaconTriesNum--;
		beaconDue = true;
	} else {
		g_zbMacCtx.beaconTriesNum = 0;
	}
}

#else

void mac_rxBeaconReq(mac_rxFrame_t *rx)
{
	zb_buf_free(rx->buf);
}

void mac_beaconDone(u8 status)
{
	(void)status;
}

#endif /* ZB_ROUTER_ROLE */

/* ---- initialisation and the main-context poll ---------------------------- */

/* Frame total wait time (mac.md 7.2): 296 x (1 + S) symbols, limited. */
static void frameTotalWaitTimeCompute(void)
{
	u32 n = g_zbMacPib.maxCsmaBackoffs;
	u32 minBe = g_zbMacPib.minBe;
	u32 maxBe = g_zbMacPib.maxBe;
	u32 m = 0;
	u32 s = 0;
	u32 k;
	u32 total;

	if (minBe > 16 || maxBe > 16) {
		g_zbMacPib.frameTotalWaitTime = WAIT_TIME_LIMIT;
		return;
	}
	if (maxBe > minBe) {
		m = maxBe - minBe;
		if (m > n) {
			m = n;
		}
	}
	for (k = 0; k < m; k++) {
		s += 1ul << (minBe + k);
	}
	if (n > m) {
		s += (n - m) * ((1ul << maxBe) - 1);
	}
	total = ZB_PHY_FRAME_SYMBOLS * (1 + s);
	if (total > WAIT_TIME_LIMIT) {
		total = WAIT_TIME_LIMIT;
	}
	g_zbMacPib.frameTotalWaitTime = (u16)total;
}

void mac_dataInit(void)
{
	frameTotalWaitTimeCompute();
	ev_unon_timer(&windowEvt);
	ev_unon_timer(&beaconEvt);
	beaconDue = false;
	beaconReqDue = false;
	g_zbMacCtx.indirectData = 0;
	g_zbMacCtx.beaconTriesNum = 0;
}

void mac_dataPoll(void)
{
	if (beaconReqDue) {
		mac_beaconRequestSend();
	}
#if ZB_ROUTER_ROLE
	if (beaconDue) {
		beaconSend();
	}
#endif
}

/* ---- receive: MCPS-DATA.indication ----------------------------------------- */

/* MCPS-DATA.indication (mac.md 6.3). Its structure is written over the frame;
 * the payload is moved to the end of the buffer first when it would be hit. */
void mac_rxData(mac_rxFrame_t *rx)
{
	zb_mscp_data_ind_t ind;
	mac_hdr_t *h = &rx->hdr;
	u8 *payload = rx->payload;
	u8 len = rx->payloadLen;
	bool pending;

	if (len == 0 || mac_mlmeScanning()) {
		zb_buf_free(rx->buf);
		return;
	}

	if (h->dstMode == ZB_ADDR_16BIT_DEV_OR_BROADCAST) {
		if (h->dst.shortAddr == MAC_SHORT_ADDR_BROADCAST) {
			g_sysDiags.macRxBcast++;
		} else {
			g_sysDiags.macRxUcast++;
		}
	}
	pending = (h->fcf & MAC_FCF_PENDING) != 0 && !g_zbMacPib.rxOnWhenIdle;

	if ((u32)(payload - rx->buf->buf) < sizeof(zb_mscp_data_ind_t)) {
		memmove(rx->buf->buf + ZB_BUF_SIZE - len, payload, len);
		payload = rx->buf->buf + ZB_BUF_SIZE - len;
	}

	memset(&ind, 0, sizeof ind);
	ind.timestamp = rx->timestamp;
	ind.msdu = payload;
	ind.msduLength = len;
	ind.mpduLinkQuality = rx->lqi;
	ind.dsn = h->seq;
	ind.srcPanId = h->srcPan;
	ind.dstPanId = h->dstMode == ZB_ADDR_NO_ADDR ? h->srcPan : h->dstPan;
	copyAddr(&ind.srcAddr, h->srcMode, &h->src);
	copyAddr(&ind.dstAddr, h->dstMode, &h->dst);
	memcpy(rx->buf->buf, &ind, sizeof ind);

	rx->buf->hdr.rssi = rx->rssi;
	rx->buf->hdr.pending = pending ? 1 : 0;
	/* Overflow releases the buffer inside the queue (mac.md 6.3). */
	tl_zbPrimitivePost(TL_Q_MAC2NWK, MAC_MCPS_DATA_IND, rx->buf);
}
