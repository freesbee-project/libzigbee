/* SPDX-License-Identifier: Apache-2.0 */
/* APS fragmentation, both directions (aps.md 8, 2.2.8.4.5): the one outgoing
 * transaction with its windows and acknowledgements, and the one reassembly.
 * Timers are module-owned ev timers, since the one-second tick is too coarse
 * for the interframe delay. Who defines what: see aps_int.h. */
#include "zbi.h"
#include "zb_buffer.h"
#include "zb_task_queue.h"
#include "ev.h"
#include "ev_buffer.h"
#include "ev_timer.h"
#include "nwk.h"
#include "zb_af.h"
#include "aps_int.h"

/* Block payload position in a packet buffer (as aps_tx.c). */
#define FRAG_PAY_OFS            104
#define FRAG_BLOCK_MAX          80
#define FRAG_HDR_MAX            16
#define FRAG_MAX_BLOCKS         255
#define FRAG_WINDOW_MAX         8
#define FRAG_INTERFRAME_DEFAULT 100
/* Octets of an event buffer before the ASDU: the indication and a 16-bit length. */
#define FRAG_EV_HDR             (sizeof(aps_data_ind_t) + 2)
/* Largest ASDU of a transaction or reassembly: one event buffer, and at most
 * 504 octets (aps.md 8.2). */
#define FRAG_ASDU_MAX_SPEC      504
#define FRAG_ASDU_MAX                                                                              \
	((MAX_BUFFER_SIZE - FRAG_EV_HDR) > FRAG_ASDU_MAX_SPEC ? FRAG_ASDU_MAX_SPEC                 \
							      : (MAX_BUFFER_SIZE - FRAG_EV_HDR))

/* Internal result of blockSend: no packet buffer or handle, retry later. */
#define FRAG_NOBUF 0xfe

/* ---- sending ------------------------------------------------------------- */

typedef struct {
	bool used;
	bool secure;
	bool nwkSecure;
	bool waiting; /* for the acknowledgement */
	u8 *data;     /* copy of the ASDU, an event buffer */
	u16 len;
	u8 blockSize;
	u8 total; /* blocks */
	u8 winSize;
	u8 winStart;  /* first block of the window in flight */
	u8 sendMask;  /* window positions still to send */
	u8 ackedMask; /* window positions acknowledged */
	u8 retries;
	u8 nwkStatus; /* of the last block NWK could not send, 0 if none */
	u8 radius;
	u8 handles[FRAG_WINDOW_MAX]; /* NWK handle of each window position */
	u16 profile;
	u16 dstShort;
	addrExt_t dstExt;
	apsdeDataConf_t cnf; /* sent when the transaction ends */
} _attribute_aligned_(4) fragTx_t;

static fragTx_t tx;
static ev_timer_event_t txEvt; /* interframe delay or acknowledgement wait */

static void armTimer(ev_timer_event_t *evt, ev_timer_callback_t cb, u32 ms)
{
	if (ev_timer_exist(evt)) {
		ev_unon_timer(evt);
	}
	evt->cb = cb;
	evt->data = NULL;
	ev_on_timer(evt, ms);
}

static void disarmTimer(ev_timer_event_t *evt)
{
	if (ev_timer_exist(evt)) {
		ev_unon_timer(evt);
	}
}

static u8 winLen(u8 winStart, u8 winSize, u8 total)
{
	u8 rest = (u8)(total - winStart);

	return rest < winSize ? rest : winSize;
}

static u8 maskOf(u8 n)
{
	return (u8)((1u << n) - 1u);
}

/* Octet count of the positions of the window in flight is winLen; this is its
 * mask. */
static u8 txWindow(void);

static u8 apsWindow(void)
{
	u8 w = aps_ib.aps_max_window_size;

	if (w == 0) {
		w = 1;
	}
	return w > FRAG_WINDOW_MAX ? FRAG_WINDOW_MAX : w;
}

static u32 interframeMs(void)
{
	u8 d = aps_ib.aps_interframe_delay;

	return d == 0 ? FRAG_INTERFRAME_DEFAULT : d;
}

static u8 txWindow(void)
{
	return maskOf(winLen(tx.winStart, tx.winSize, tx.total));
}

static void txFinish(u8 status)
{
	apsdeDataConf_t cnf = tx.cnf;

	disarmTimer(&txEvt);
	ev_buf_free(tx.data);
	memset(&tx, 0, sizeof tx);
	aps_confirm(&cnf, status);
}

/* Sends window position pos as one block (2.2.8.4.5). */
static u8 blockSend(u8 pos, bool ackReq)
{
	u8 idx = (u8)(tx.winStart + pos);
	u16 off = (u16)idx * tx.blockSize;
	u16 len = (u16)(tx.len - off);
	u8 handle, hl, aux = 0, S;
	u8 tmp[FRAG_HDR_MAX];
	u16 total;
	aps_hdr_t h;
	zb_buf_t *nb;
	u8 *apdu;

	if (len > tx.blockSize) {
		len = tx.blockSize;
	}
	handle = aps_handleAlloc();
	if (handle == 0xff) {
		return FRAG_NOBUF;
	}
	nb = zb_buf_allocate();
	if (nb == NULL) {
		return FRAG_NOBUF;
	}

	memset(&h, 0, sizeof h);
	h.fc = APS_FC_DATA | (APS_DELIVERY_UNICAST << 2) | APS_FC_EXT |
	       (ackReq ? APS_FC_ACKREQ : 0);
	h.dstEp = tx.cnf.dstEndpoint;
	h.cluster = tx.cnf.clusterId;
	h.profile = tx.profile;
	h.srcEp = tx.cnf.srcEndpoint;
	h.counter = tx.cnf.apsCnt;
	h.extFc = (idx == 0) ? 1 : 2;
	h.block = (idx == 0) ? tx.total : idx;
	hl = aps_hdrBuild(tmp, &h);

	if (tx.secure) {
		aux = SS_APS_AUX_LEN(SS_KEYID_DATA, FALSE);
	}
	S = (u8)(FRAG_PAY_OFS - hl - aux);
	apdu = nb->buf + S;
	memcpy(apdu, tmp, hl);
	memcpy(nb->buf + FRAG_PAY_OFS, tx.data + off, (size_t)len);

	total = (u16)(hl + aux + len);
	if (tx.secure) {
		apdu[0] |= APS_FC_SECURITY;
		if (!ss_apsSecure(apdu, hl, (u8)len, tx.dstExt, SS_KEYID_DATA, FALSE)) {
			zb_buf_free(nb);
			return APS_STATUS_SECURITY_FAIL;
		}
		total = (u16)(total + SS_MIC_LEN);
	}
	aps_nwkSend(nb, apdu, (u8)total, tx.dstShort, ZB_ADDR_16BIT_DEV_OR_BROADCAST, tx.radius,
		    tx.nwkSecure, TRUE, FALSE, handle);
	tx.handles[pos] = handle;
	return APS_STATUS_SUCCESS;
}

static int stepCb(void *arg);

/* Starts the sender's timer. Not called from its callback: a timer does not
 * re-arm itself there, the callback returns the next period. */
static void scheduleStep(void)
{
	tx.waiting = FALSE;
	armTimer(&txEvt, stepCb, (u32)interframeMs());
}

/* One block per interframe delay, then the acknowledgement wait; when that runs
 * out, what is missing is sent again. Returns the next period, -1 to stop. */
static int sendStep(void)
{
	u8 pos, st;
	bool last;

	if (!tx.used) {
		return -1;
	}
	if (tx.waiting) {
		if (tx.retries == 0) {
			txFinish(tx.nwkStatus != 0 ? tx.nwkStatus : APS_STATUS_NO_ACK);
			return -1;
		}
		tx.retries--;
		tx.waiting = FALSE;
		tx.sendMask = (u8)(txWindow() & ~tx.ackedMask);
		return (int)interframeMs();
	}
	if (tx.sendMask == 0) {
		tx.waiting = TRUE;
		return (int)(APS_ACK_EXPIRY * 1000u);
	}
	for (pos = 0; !(tx.sendMask & (1u << pos)); pos++) {
		/* the lowest set bit */
	}
	last = (tx.sendMask & (u8) ~(1u << pos)) == 0;

	st = blockSend(pos, last);
	if (st == FRAG_NOBUF) {
		return (int)interframeMs();
	}
	if (st != APS_STATUS_SUCCESS) {
		txFinish(st);
		return -1;
	}
	tx.sendMask = (u8)(tx.sendMask & ~(1u << pos));
	return (int)interframeMs();
}

static int stepCb(void *arg)
{
	(void)arg;
	return sendStep();
}

bool aps_fragAck(u16 src, const aps_hdr_t *h)
{
	u8 n, mask, ack;

	if (!tx.used || APS_FC_TYPE(h->fc) != APS_FC_ACK || (h->fc & APS_FC_ACKFMT) ||
	    !(h->fc & APS_FC_EXT) || h->extFc == 0 || h->extFc > 2) {
		return FALSE;
	}
	if (src != tx.dstShort || h->counter != tx.cnf.apsCnt || h->cluster != tx.cnf.clusterId ||
	    h->profile != tx.profile || h->dstEp != tx.cnf.srcEndpoint ||
	    h->srcEp != tx.cnf.dstEndpoint || h->block != tx.winStart) {
		return FALSE;
	}
	disarmTimer(&txEvt);
	tx.nwkStatus = 0;

	n = winLen(tx.winStart, tx.winSize, tx.total);
	mask = txWindow();
	ack = h->ackBits & mask;
	if (ack == mask) {
		tx.winStart = (u8)(tx.winStart + n);
		if (tx.winStart >= tx.total) {
			txFinish(APS_STATUS_SUCCESS);
			return TRUE;
		}
		mask = txWindow();
		ack = 0;
	}
	tx.ackedMask = ack;
	tx.sendMask = (u8)(mask & ~ack);
	tx.retries = APS_MAX_FRAME_RETRIES;
	scheduleStep();
	return TRUE;
}

bool aps_fragNwkConfirm(u8 handle, u8 status)
{
	u8 i, n;

	if (!tx.used) {
		return FALSE;
	}
	n = winLen(tx.winStart, tx.winSize, tx.total);
	for (i = 0; i < n; i++) {
		if (tx.handles[i] == handle) {
			/* A block that was not sent is a block without an
			 * acknowledgement: it is sent again after the wait
			 * (R22 2.2.8.4.5). */
			if (status != NWK_STATUS_SUCCESS && status != MAC_STA_FRAME_PENDING) {
				tx.nwkStatus = status;
			}
			return TRUE;
		}
	}
	return FALSE;
}

/* A request to the device itself: indicated whole, without blocks. */
static u8 selfDeliver(const aps_data_req_t *req, const u8 *asdu, u16 length)
{
	u8 *d = ev_buf_allocate((u16)(FRAG_EV_HDR + length));
	aps_data_ind_t *ind = (aps_data_ind_t *)d;

	if (d == NULL) {
		return 10;
	}
	aps_selfInd(ind, req, req->aps_addr.dst_endpoint, req->apsCnt, length);
	zbi_put16(d + sizeof(aps_data_ind_t), length);
	ind->asdu = d + FRAG_EV_HDR;
	memcpy(ind->asdu, asdu, length);
	aps_reqConfirm(req, APS_STATUS_SUCCESS);
	(void)tl_zbTaskPost(af_aps_data_fragment_entry, d); /* consumes d in any case */
	return 0;
}

u8 apsDataFragmentRequest(aps_data_req_t *dataReq, u8 *asdu, u16 length)
{
	u16 bs, total;
	u8 *copy;
	u16 short_ = 0;
	u16 ext_idx = 0;
	addrExt_t ext;
	bool secure, unicast;
	u8 st;

	if (tx.used) {
		return 4;
	}
	bs = aps_ib.aps_fragment_payload_size;
	if (bs == 0) {
		bs = APS_FRAGMEMT_PAYLOAD_SIZE;
	}
	if (bs > FRAG_BLOCK_MAX) {
		bs = FRAG_BLOCK_MAX;
	}
	if (length == 0 || asdu == NULL) {
		return 10;
	}
	total = (u16)((length + bs - 1) / bs);
	if (total > FRAG_MAX_BLOCKS || length > FRAG_ASDU_MAX) {
		return 10;
	}
	if (aps_dstIsSelf(dataReq->dst_addr_mode, &dataReq->aps_addr)) {
		return selfDeliver(dataReq, asdu, length);
	}
	copy = ev_buf_allocate(length);
	if (copy == NULL) {
		return 10;
	}
	memcpy(copy, asdu, length);

	unicast = FALSE;
	if (dataReq->dst_addr_mode == APS_SHORT_DSTADDR_WITHEP) {
		short_ = dataReq->aps_addr.dst_short_addr;
		unicast = ZBI_IS_UNICAST(short_);
		memset(ext, 0, sizeof ext);
	} else if (dataReq->dst_addr_mode == APS_LONG_DSTADDR_WITHEP) {
		memcpy(ext, dataReq->aps_addr.dst_ext_addr, sizeof(addrExt_t));
		unicast = TRUE;
		{
			u16 idx = 0;

			if (tl_zbShortAddrByExtAddr(&short_, ext, &idx) != 0 ||
			    !ZBI_IS_UNICAST(short_)) {
				st = APS_STATUS_NO_SHORT_ADDRESS;
				goto fail;
			}
		}
	}
	if (!unicast) {
		st = APS_STATUS_NOT_SUPPORTED;
		goto fail;
	}
	secure = (dataReq->tx_options & APS_TX_OPT_SECURITY_ENABLED) != 0;
	if (secure && dataReq->dst_addr_mode == APS_SHORT_DSTADDR_WITHEP &&
	    tl_zbExtAddrByShortAddr(short_, ext, &ext_idx) != 0) {
		st = APS_STATUS_SECURITY_FAIL;
		goto fail;
	}

	memset(&tx, 0, sizeof tx);
	tx.used = TRUE;
	tx.secure = secure;
	tx.nwkSecure = dataReq->enableNWKsecurity;
	tx.data = copy;
	tx.len = length;
	tx.blockSize = (u8)bs;
	tx.total = (u8)total;
	tx.winSize = apsWindow();
	tx.winStart = 0;
	tx.sendMask = txWindow();
	tx.retries = APS_MAX_FRAME_RETRIES;
	tx.radius = dataReq->radius;
	tx.profile = dataReq->profile_id;
	tx.dstShort = short_;
	memcpy(tx.dstExt, ext, sizeof(addrExt_t));
	aps_cnfFill(&tx.cnf, dataReq);

	armTimer(&txEvt, stepCb, 1);
	return 0;
fail:
	ev_buf_free(copy);
	aps_reqConfirm(dataReq, st);
	return 0;
}

/* ---- receiving ------------------------------------------------------------- */

typedef struct {
	bool active; /* a reassembly, or a completed one still remembered */
	bool completed;
	u16 src;
	u8 cnt;
	u8 total;
	u16 blockSize; /* octets of every block but the last */
	u16 totalLen;  /* ASDU length, known with the last block */
	u8 winStart;   /* first block of the window being received */
	u8 winSize;
	bool winAcked; /* the window was acknowledged once */
	u8 got;        /* blocks of the window, bit 0: winStart */
	u8 *ev;        /* event buffer: indication, length, ASDU */
} _attribute_aligned_(4) fragRx_t;

static fragRx_t rx;
static ev_timer_event_t rxEvt;

/* Bitfield of the window: 1 for received blocks and for positions beyond the
 * window or the last block (aps.md 8.2). */
static u8 windowBits(void)
{
	u8 i, bits = 0;

	for (i = 0; i < FRAG_WINDOW_MAX; i++) {
		u8 k = (u8)(rx.winStart + i);

		if (i >= rx.winSize || k >= rx.total || (rx.got & (1u << i))) {
			bits |= (u8)(1u << i);
		}
	}
	return bits;
}

static int rxTimeoutCb(void *arg)
{
	(void)arg;
	if (rx.ev != NULL) {
		ev_buf_free(rx.ev);
	}
	memset(&rx, 0, sizeof rx);
	return -1;
}

static void rxArm(void)
{
	u32 ms = (u32)APS_MAX_FRAME_RETRIES * (u32)APS_ACK_EXPIRY * 1000u;

	armTimer(&rxEvt, rxTimeoutCb, ms);
}

static void rxDeliver(void)
{
	u8 *d = rx.ev;
	aps_data_ind_t *hdr = (aps_data_ind_t *)d;

	zbi_put16(d + sizeof(aps_data_ind_t), rx.totalLen);
	hdr->asduLength = rx.totalLen;
	hdr->asdu = d + FRAG_EV_HDR;
	rx.ev = NULL;
	rx.completed = TRUE;
	tl_zbTaskPost(af_aps_data_fragment_entry, d);
	rxArm();
}

/* Acknowledges a block of the reassembly with a window bitfield. */
static void rxAck(const aps_data_ind_t *ind, const aps_hdr_t *h, bool secured, bool nwkSecured,
		  u8 block, u8 bits)
{
	aps_ackSend(ind, h, secured, nwkSecured, block, bits);
	rxArm();
}

void aps_fragReceive(zb_buf_t *buf, const aps_data_ind_t *ind, const aps_hdr_t *h, bool secured,
		     bool nwkSecured)
{
	bool first = h->extFc == 1;
	u8 k, total;
	u16 len = ind->asduLength;
	u8 ws = apsWindow();

	if (APS_FC_TYPE(h->fc) != APS_FC_DATA || APS_FC_DELIVERY(h->fc) != APS_DELIVERY_UNICAST ||
	    h->dstEp == 0xff || (h->extFc != 1 && h->extFc != 2) || len == 0) {
		zb_buf_free(buf);
		return;
	}
	/* A delivered transaction is only remembered: the first block of another
	 * one takes its place. */
	if (rx.active && rx.completed && (ind->src_short_addr != rx.src || h->counter != rx.cnt) &&
	    first && h->block != 0) {
		memset(&rx, 0, sizeof rx);
	}
	if (rx.active && (ind->src_short_addr != rx.src || h->counter != rx.cnt)) {
		zb_buf_free(buf);
		return;
	}

	if (!rx.active) {
		/* Only a reassembly that starts with block 0 is supported: the block
		 * size is taken from it. */
		u32 size;

		if (!first || h->block == 0 || (u32)h->block * len > FRAG_ASDU_MAX) {
			zb_buf_free(buf);
			return;
		}
		size = FRAG_EV_HDR + (u32)h->block * len;
		rx.ev = ev_buf_allocate((u16)size);
		if (rx.ev == NULL) {
			zb_buf_free(buf);
			return;
		}
		memset(rx.ev, 0, FRAG_EV_HDR);
		memcpy(rx.ev, ind, sizeof(aps_data_ind_t));
		rx.active = TRUE;
		rx.completed = FALSE;
		rx.src = ind->src_short_addr;
		rx.cnt = h->counter;
		rx.total = h->block;
		rx.blockSize = len;
		rx.totalLen = 0;
		rx.winStart = 0;
		rx.winSize = ws;
		rx.winAcked = FALSE;
		rx.got = 0;
		/* The sender may vanish before anything is acknowledged. */
		rxArm();
	}

	if (rx.completed) {
		/* Remembered until the timer ends: repetitions are acknowledged only. */
		k = first ? 0 : h->block;
		if (k < rx.total) {
			goto ackAgain;
		}
		zb_buf_free(buf);
		return;
	}

	if (first) {
		total = h->block;
		if (total != rx.total) {
			zb_buf_free(buf);
			return;
		}
		k = 0;
	} else {
		total = rx.total;
		k = h->block;
	}
	if (k >= total) {
		zb_buf_free(buf);
		return;
	}
	if (k < rx.winStart) {
		/* A block of a completed window: acknowledged again (aps.md 8.2). */
ackAgain:
		rxAck(ind, h, secured, nwkSecured, (u8)((k / rx.winSize) * rx.winSize), 0xff);
		zb_buf_free(buf);
		return;
	}
	if (k >= rx.winStart + rx.winSize) {
		zb_buf_free(buf);
		return;
	}
	if ((k != total - 1 && len != rx.blockSize) || len > rx.blockSize) {
		zb_buf_free(buf);
		return;
	}
	if (!(rx.got & (1u << (k - rx.winStart)))) {
		u8 *dst = rx.ev + FRAG_EV_HDR + (u32)k * rx.blockSize;

		memcpy(dst, ind->asdu, len);
		rx.got |= (u8)(1u << (k - rx.winStart));
		if (k == total - 1) {
			rx.totalLen = (u16)((u32)k * rx.blockSize + len);
		}
	}

	{
		u8 bits = windowBits();
		u8 n = winLen(rx.winStart, rx.winSize, rx.total);
		bool last = (k == rx.total - 1) || (k == rx.winStart + rx.winSize - 1);

		if (last || rx.winAcked) {
			rxAck(ind, h, secured, nwkSecured, rx.winStart, bits);
			rx.winAcked = TRUE;
			if ((bits & maskOf(n)) == maskOf(n)) {
				rx.winStart = (u8)(rx.winStart + n);
				rx.winAcked = FALSE;
				rx.got = 0;
				if (rx.winStart >= rx.total) {
					rxDeliver();
				}
			}
		}
	}
	zb_buf_free(buf);
}

/* ---- initialisation ------------------------------------------------------- */

void aps_fragInit(void)
{
	disarmTimer(&txEvt);
	disarmTimer(&rxEvt);
	memset(&tx, 0, sizeof tx);
	memset(&rx, 0, sizeof rx);
}
