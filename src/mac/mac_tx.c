/* SPDX-License-Identifier: Apache-2.0 */
/* Transmit queue, CSMA-CA, acknowledgement wait and completion (mac.md 2.2,
 * 5, 7.2, 13; common.md 2).
 *
 * One frame is in progress at a time. Its state is g_txState (mac_txState_t);
 * the interrupts change it with interrupts masked, main context reads it after
 * the event that moves it has been seen. The queue entries are the SDK's
 * g_txQueue; their fields are used as follows:
 *   buf        frame (header and payload, no check sequence)
 *   psduLen    frame length
 *   seqNum     sequence number (frame[2])
 *   fAck       acknowledgement requested
 *   cnfStatus  mac_txKind_e of the frame
 *   txData     owning buffer (zb_buf_t *)
 *   pendingList indirect transaction (mac_trans_t *), NULL for a direct frame */
#include "mac_int.h"
#include "drv_hw.h"
#include "drv_timer.h"
#include "ev.h"
#include "zb_buffer.h"

/* Times in microseconds. The back-off unit is 20 symbols (mac.md 1). */
#define MAC_TX_UNIT_BACKOFF_US 320
#define MAC_TX_ZERO_BACKOFF_US 200
/* No transmit interrupt (mac.md 5.3). A build whose radio is slower, such as one
 * behind a socket, may raise it. */
#ifndef MAC_TX_IRQ_GUARD_US
#define MAC_TX_IRQ_GUARD_US 10000
#endif
#define MAC_TX_ACK_WAIT_US   2000 /* after the transmit interrupt (mac.md 5.3) */
/* After an aborted frame, the next one waits this long: the radio may still
 * raise the transmit interrupt of the aborted frame, which lasts at most
 * 296 symbols (4.7 ms) from its start. */
#define MAC_TX_LATE_GUARD_US 6000

/* Why an attempt failed. */
enum {
	MAC_TXF_NONE,
	MAC_TXF_CCA,
	MAC_TXF_NOACK
};

/* Shared with the interrupts. */
static volatile u8 s_state = MAC_TX_IDLE;
static volatile u8 s_fail;
static volatile u8 s_status;   /* result for DONE */
static volatile s8 s_rssi;     /* result for DONE */
static volatile u32 s_txStart; /* transmit started */
static volatile u32 s_txDone;  /* transmit interrupt, for the acknowledgement */
static volatile u8 s_seq;      /* of the frame in progress */
static volatile u8 s_ackReq;
static volatile u8 s_nb; /* channel assessments made in this attempt */
static volatile u8 s_be; /* current back-off exponent */
static volatile u32 s_rnd;

/* Main context only. */
static u8 s_retry;  /* failed attempts of the frame so far */
static u8 s_assess; /* channel assessments per attempt */
static volatile u8 s_txHead;
static volatile u8 s_txTail;
static u32 s_abortTick;
static bool s_abortGuard;

static void mac_txAttemptStart(void);

/* Pseudo-random numbers in interrupt context: drv_u32Rand is not RAM code. */
static _attribute_ram_code_ u32 mac_rnd(void)
{
	s_rnd ^= clock_time();
	s_rnd = s_rnd * 1103515245u + 12345u;
	return s_rnd >> 8;
}

/* One channel assessment. Returns the delay in microseconds before the next
 * one, or -1 when the attempt is over: the frame is on the air (state UNDERWAY)
 * or the attempt failed (state RETRY, fail MAC_TXF_CCA). Runs in the timer
 * interrupt and from main context. */
static _attribute_ram_code_ int mac_csmaStep(void)
{
	u32 r;
	u32 slots;

	if (rf_performCCA() == PHY_CCA_IDLE) {
		r = drv_disable_irq();
		s_txStart = clock_time();
		s_state = MAC_TX_UNDERWAY;
		rf_busyFlag |= TX_BUSY;
		drv_restore_irq(r);
		rf802154_tx();
		return -1;
	}

	s_nb++;
	if (s_nb >= s_assess) {
		r = drv_disable_irq();
		s_fail = MAC_TXF_CCA;
		s_state = MAC_TX_RETRY;
		drv_restore_irq(r);
		return -1;
	}

	slots = mac_rnd() & ((1u << s_be) - 1u);
	if (s_be < g_zbMacPib.maxBe) {
		s_be++;
	}
	return slots ? (int)(slots * MAC_TX_UNIT_BACKOFF_US) : MAC_TX_ZERO_BACKOFF_US;
}

/* Timer callback. The return value is the next delay; the driver re-arms the
 * timer with it, and a negative value stops it. */
static _attribute_ram_code_ int mac_csmaTimerCb(void *p)
{
	(void)p;
	return mac_csmaStep();
}

/* Main context: start the timer for the delay returned by mac_csmaStep. */
static void mac_csmaArm(int d)
{
	u32 r;

	if (d < 0) {
		return;
	}
	if (drv_hwTmr_set(TIMER_IDX_3, (u32)d, mac_csmaTimerCb, NULL) != HW_TIMER_SUCC) {
		ZB_EXCEPTION_POST(SYS_EXCEPTTION_ZB_MAC_TX_TIMER);
		r = drv_disable_irq();
		s_fail = MAC_TXF_CCA;
		s_state = MAC_TX_RETRY;
		drv_restore_irq(r);
	}
}

/* Main context: a new attempt of the frame at the head of the queue, with a
 * fresh count of assessments and the minimum exponent. */
static void mac_txAttemptStart(void)
{
	u32 slots;
	u32 r = drv_disable_irq();

	s_nb = 0;
	s_be = g_zbMacPib.minBe;
	s_fail = MAC_TXF_NONE;
	s_state = MAC_TX_CSMA;
	drv_restore_irq(r);

	/* Channel assessment needs the receiver; mac_rxStateUpdate switches it
	 * off again when the frame is complete. */
	rf_setTrxState(RF_STATE_RX);
	if (s_retry == 0) {
		mac_csmaArm(mac_csmaStep());
		return;
	}
	/* A retransmission starts after a random backoff: two hidden nodes whose
	 * frames collided would otherwise collide again (802.15.4 7.5.6.4.3). */
	slots = mac_rnd() & ((1u << s_be) - 1u);
	mac_csmaArm(slots ? (int)(slots * MAC_TX_UNIT_BACKOFF_US) : MAC_TX_ZERO_BACKOFF_US);
}

/* Main context: hand the MAC's frame at the head of the queue to the
 * application as complete. The entry is removed first, so that the handler
 * may queue frames. */
static void mac_txComplete(u8 status, s8 rssi)
{
	mac_genFrame_t *e = &g_txQueue[s_txHead & (MAC_TX_QUEUE_SIZE - 1)];
	mac_txFrame_t f;
	u32 r;

	f.frame = e->buf;
	f.len = e->psduLen;
	f.kind = e->cnfStatus;
	f.buf = (zb_buf_t *)e->txData;
	f.trans = (mac_trans_t *)e->pendingList;

	r = drv_disable_irq();
	s_txHead++;
	s_state = MAC_TX_IDLE;
	drv_restore_irq(r);

	mac_txDone(&f, status, rssi);
	/* After the handler: it may have opened a receive window or started a scan. */
	mac_rxStateUpdate();

	/* A frame built in the reserved buffer releases it once the handler has
	 * returned; a handler may already have released it (idempotent). */
	if (f.frame == g_zbMacCtx.txRawDataBuf) {
		mac_cmdFrameRelease();
	}
}

/* Main context: an attempt has failed. Retry while the frame's budget lasts,
 * otherwise complete it with the failure. */
static void mac_txAttemptFailed(void)
{
	u8 fail = s_fail;

	if (s_retry < g_zbMacPib.frameRetryNum) {
		s_retry++;
		if (fail == MAC_TXF_NOACK) {
			g_sysDiags.macTxUcastRetry++;
		}
		mac_txAttemptStart();
		return;
	}

	if (fail == MAC_TXF_NOACK) {
		g_sysDiags.macTxUcastFail++;
		mac_txComplete(MAC_STA_NO_ACK, -110);
	} else {
		g_sysDiags.macTxCcaFail++;
		mac_txComplete(MAC_STA_CHANNEL_ACCESS_FAILURE, -110);
	}
}

/* ---- functions of the SDK interface -------------------------------------- */

void mac_txInit(void)
{
	u32 r = drv_disable_irq();

	s_state = MAC_TX_IDLE;
	s_txHead = 0;
	s_txTail = 0;
	s_abortGuard = FALSE;
	rf_busyFlag = 0;
	drv_restore_irq(r);

	drv_hwTmr_cancel(TIMER_IDX_3);
	s_rnd = drv_u32Rand() | 1u;
}

/* mac.md 2.2: transmitter idle, queue empty, radio initialised. */
void mac_trxInit(void)
{
	mac_txInit();
	rf_init();
}

bool mac_txBusy(void)
{
	return s_state != MAC_TX_IDLE || s_txHead != s_txTail;
}

bool mac_txInFlight(void)
{
	return s_state != MAC_TX_IDLE;
}

u8 mac_getTrxState(void)
{
	return (u8)s_state;
}

bool tl_zbMacStateBusy(void)
{
	return mac_txBusy() || g_zbMacCtx.indirectData || mac_mlmeScanning() || mac_mlmeAssocRxOn();
}

/* Receiver on or off. Nothing changes while a frame is in progress: its
 * completion decides again. */
void mac_rxStateUpdate(void)
{
	bool on = g_zbMacPib.rxOnWhenIdle || g_zbMacCtx.indirectData || mac_mlmeScanning() ||
		  mac_mlmeAssocRxOn();
	u32 r = drv_disable_irq();

	if (s_state == MAC_TX_IDLE) {
		rf_setTrxState(on ? RF_STATE_RX : RF_STATE_OFF);
	}
	drv_restore_irq(r);
}

/* A scan owns the channel (802.15.4 7.5.2.1): only the frames of the MAC's own
 * buffer go out, the request of the scan among them; the rest waits. Moves the
 * first such frame to the head. FALSE: there is none. */
static bool mac_txPickOwn(void)
{
	u32 r = drv_disable_irq();
	bool found = FALSE;
	u8 i;

	for (i = s_txHead; i != s_txTail; i++) {
		if (g_txQueue[i & (MAC_TX_QUEUE_SIZE - 1)].buf == g_zbMacCtx.txRawDataBuf) {
			found = TRUE;
			break;
		}
	}
	if (found) {
		mac_genFrame_t own = g_txQueue[i & (MAC_TX_QUEUE_SIZE - 1)];

		for (; i != s_txHead; i--) {
			g_txQueue[i & (MAC_TX_QUEUE_SIZE - 1)] =
				g_txQueue[(u8)(i - 1) & (MAC_TX_QUEUE_SIZE - 1)];
		}
		g_txQueue[s_txHead & (MAC_TX_QUEUE_SIZE - 1)] = own;
	}
	drv_restore_irq(r);
	return found;
}

/* Starts the frame at the head of the queue, unless one is in progress, the
 * queue is empty, a post-poll window is open or a late transmit interrupt may
 * still come. arg is ignored. */
void mac_trigger_tx(void *arg)
{
	mac_genFrame_t *e;

	(void)arg;
	if (s_state != MAC_TX_IDLE || s_txHead == s_txTail || g_zbMacCtx.indirectData) {
		return;
	}
	if (s_abortGuard) {
		if (!clock_time_exceed(s_abortTick, MAC_TX_LATE_GUARD_US)) {
			return;
		}
		s_abortGuard = FALSE;
	}
	if (mac_mlmeScanning() && !mac_txPickOwn()) {
		return;
	}

	e = &g_txQueue[s_txHead & (MAC_TX_QUEUE_SIZE - 1)];
	s_ackReq = e->fAck;
	s_seq = e->seqNum;
	s_retry = 0;
	s_assess = g_zbMacPib.maxCsmaBackoffs ? g_zbMacPib.maxCsmaBackoffs : 1;
	rf802154_tx_ready(e->buf, e->psduLen);
	mac_txAttemptStart();
}

/* Main context, once per pass of the task procedure: due timeouts, completion
 * of a frame whose result is known, and the start of the next frame. */
void mac_txPoll(void)
{
	u32 r = drv_disable_irq();

	if (s_state == MAC_TX_UNDERWAY && clock_time_exceed(s_txStart, MAC_TX_IRQ_GUARD_US)) {
		s_state = MAC_TX_TIME_OUT;
		rf_busyFlag &= ~TX_BUSY;
	} else if (s_state == MAC_TX_WAIT_ACK && clock_time_exceed(s_txDone, MAC_TX_ACK_WAIT_US)) {
		s_fail = MAC_TXF_NOACK;
		s_state = MAC_TX_RETRY;
	}
	drv_restore_irq(r);

	switch (s_state) {
	case MAC_TX_TIME_OUT:
		g_sysDiags.macTxIrqTimeoutCnt++;
		rf_setTrxState(RF_STATE_RX);
		s_abortTick = clock_time();
		s_abortGuard = TRUE;
		mac_txComplete(MAC_TX_ABORTED, -110);
		break;
	case MAC_TX_DONE:
		mac_txComplete(s_status, s_rssi);
		break;
	case MAC_TX_RETRY:
		mac_txAttemptFailed();
		break;
	default:
		break;
	}

	if (s_state == MAC_TX_IDLE) {
		mac_trigger_tx(NULL);
	}
}

/* Queue a frame. Transmission starts in a later pass of mac_txPoll. */
u8 mac_txEnqueue(const mac_txFrame_t *f)
{
	mac_genFrame_t *e;
	u8 st = MAC_SUCCESS;
	u32 r;

	if (f->len > MAC_MAX_FRAME) {
		return MAC_STA_FRAME_TOO_LONG;
	}
	if (f->len < MAC_MIN_HDR_LEN) {
		return MAC_STA_INVALID_PARAMETER;
	}

	r = drv_disable_irq();
	/* One entry stays free for the MAC's own buffer, so that a scan can send
	 * its request while other frames wait for it to end. */
	if ((u8)(s_txTail - s_txHead) >=
	    (f->frame == g_zbMacCtx.txRawDataBuf ? MAC_TX_QUEUE_SIZE : MAC_TX_QUEUE_SIZE - 1)) {
		st = MAC_STA_NO_RESOURCES;
	} else {
		e = &g_txQueue[s_txTail & (MAC_TX_QUEUE_SIZE - 1)];
		e->buf = f->frame;
		e->psduLen = f->len;
		e->seqNum = f->frame[2];
		e->fAck = (f->frame[0] & (MAC_FCF_ACKREQ & 0xff)) ? 1 : 0;
		e->fFramePending = 0;
		e->cnfStatus = f->kind;
		e->txData = (u8 *)f->buf;
		e->pendingList = f->trans;
		s_txTail++;
	}
	drv_restore_irq(r);

	return st;
}

/* Interrupt context: the acknowledgement of the frame in progress. Ignored
 * after its deadline, which the timeout in mac_txPoll decides. */
_attribute_ram_code_ void mac_txAckReceived(u8 seq, bool pending, s8 rssi)
{
	u32 r = drv_disable_irq();

	if (s_state == MAC_TX_WAIT_ACK && seq == s_seq &&
	    !clock_time_exceed(s_txDone, MAC_TX_ACK_WAIT_US)) {
		s_status = pending ? MAC_STA_FRAME_PENDING : MAC_SUCCESS;
		s_rssi = rssi;
		s_state = MAC_TX_DONE;
	}
	drv_restore_irq(r);
}

/* Interrupt context: the filter delivers an acknowledgement only while this is
 * true. */
_attribute_ram_code_ bool mac_txAckAwaited(void)
{
	return s_state == MAC_TX_WAIT_ACK && !clock_time_exceed(s_txDone, MAC_TX_ACK_WAIT_US);
}

/* Interrupt context: the frame has left the antenna. A transmit interrupt that
 * comes after the guard time, or when no frame is under transmission, is left
 * to the timeout or ignored. */
_attribute_ram_code_ void zb_macDataSendHandler(void)
{
	u32 r = drv_disable_irq();

	if (s_state == MAC_TX_UNDERWAY && !clock_time_exceed(s_txStart, MAC_TX_IRQ_GUARD_US)) {
		s_txDone = clock_time();
		if (s_ackReq) {
			s_state = MAC_TX_WAIT_ACK;
		} else {
			s_status = MAC_SUCCESS;
			s_rssi = -110;
			s_state = MAC_TX_DONE;
		}
	}
	drv_restore_irq(r);
}

/* ---- command frames in the reserved buffer ------------------------------- */

u8 *mac_cmdFrameGet(void)
{
	zb_buf_t *b = (zb_buf_t *)g_zbMacCtx.txRawDataBuf;
	u8 *frame = NULL;
	u32 r = drv_disable_irq();

	if (b && !b->hdr.active) {
		b->hdr.active = 1;
		frame = b->buf;
	}
	drv_restore_irq(r);
	return frame;
}

void mac_cmdFrameRelease(void)
{
	zb_buf_t *b = (zb_buf_t *)g_zbMacCtx.txRawDataBuf;
	u32 r = drv_disable_irq();

	if (b) {
		b->hdr.active = 0;
	}
	drv_restore_irq(r);
}

u8 mac_cmdSend(mac_hdr_t *h, const u8 *payload, u8 len, u8 kind, zb_buf_t *buf)
{
	u8 *frame = mac_cmdFrameGet();
	mac_txFrame_t f;
	u8 hl;
	u8 st;
	u8 i;

	if (!frame) {
		return MAC_STA_TX_ACTIVE;
	}

	h->seq = (kind == MAC_TXK_BEACON) ? g_zbMacPib.beaconSeqNum : g_zbMacPib.seqNum;
	hl = mac_hdrBuild(frame, h);
	if ((u16)hl + len > MAC_MAX_FRAME) {
		mac_cmdFrameRelease();
		return MAC_STA_FRAME_TOO_LONG;
	}
	for (i = 0; i < len; i++) {
		frame[hl + i] = payload[i];
	}

	f.frame = frame;
	f.len = hl + len;
	f.kind = kind;
	f.buf = buf;
	f.trans = NULL;
	st = mac_txEnqueue(&f);
	if (st != MAC_SUCCESS) {
		mac_cmdFrameRelease();
		return st;
	}

	if (kind == MAC_TXK_BEACON) {
		g_zbMacPib.beaconSeqNum++;
	} else {
		g_zbMacPib.seqNum++;
	}
	return MAC_SUCCESS;
}
