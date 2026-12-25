/* SOURCES:
 * ROLE: router */
/* Fragmentation as seen from outside (aps.md 8, R22 2.2.8.4.5): the windows,
 * acknowledgements and retries of the sender, the reassembly and the
 * acknowledgements of the receiver, and every reason to refuse. */
#include "tl_common.h"
/* The SDK macro takes the offset through a null pointer, so the source is
 * included rather than linked. */
#undef OFFSETOF
#define OFFSETOF(s, m) __builtin_offsetof(s, m)
#include "../../../src/aps/aps_frag.c"
#include "test.h"
#include "frag_world.h"

/* The trace holds s; the trace starts afresh. */
static bool saw(const char *s)
{
	bool r = strstr(w_log, s) != NULL;

	if (!r) {
		__builtin_printf("trace: %s\nwanted: %s\n", w_log, s);
	}
	w_len = 0;
	w_log[0] = 0;
	return r;
}

static bool quiet(void)
{
	bool r = w_len == 0;

	if (!r) {
		__builtin_printf("trace: %s\n", w_log);
	}
	w_len = 0;
	w_log[0] = 0;
	return r;
}

static void fresh(void)
{
	aps_fragInit();
	w_reset();
	aps_ib.aps_max_window_size = 2;
	aps_ib.aps_interframe_delay = 50;
	aps_ib.aps_fragment_payload_size = 4;
}

static u8 request(u8 mode, u16 dst, bool secure, u16 length)
{
	aps_data_req_t r = w_req(mode, dst, secure);

	return apsDataFragmentRequest(&r, w_asdu, length);
}

static void refused(void)
{
	aps_data_req_t r = w_req(APS_SHORT_DSTADDR_WITHEP, 0x1111, FALSE);

	fresh();
	CHECK(request(APS_SHORT_DSTADDR_WITHEP, 0x1111, FALSE, 0) == 10);
	CHECK(apsDataFragmentRequest(&r, NULL, 9) == 10);
	CHECK(request(APS_SHORT_DSTADDR_WITHEP, 0x1111, FALSE, 505) == 10);
	aps_ib.aps_fragment_payload_size = 1;
	CHECK(request(APS_SHORT_DSTADDR_WITHEP, 0x1111, FALSE, 256) == 10);
	w_noEvBuf = TRUE;
	CHECK(request(APS_SHORT_DSTADDR_WITHEP, 0x1111, FALSE, 9) == 10);
	CHECK(quiet() && w_timer(FALSE) == NULL);

	/* Refused with a confirm: group, broadcast, unknown addresses. */
	fresh();
	CHECK(request(APS_SHORT_GROUPADDR_NOEP, 0x1111, FALSE, 9) == 0);
	CHECK(saw("cnf m1 e12/11 c0102 h7 n153 a1111 st170\n"));
	CHECK(request(APS_SHORT_DSTADDR_WITHEP, 0xfffc, FALSE, 9) == 0 && saw("st170"));
	w_noShort = TRUE;
	CHECK(request(APS_LONG_DSTADDR_WITHEP, 0x0021, FALSE, 9) == 0 && saw("st169"));
	w_noShort = FALSE;
	CHECK(request(APS_LONG_DSTADDR_WITHEP, 0x0121, FALSE, 9) == 0 && saw("st169"));
	w_noExt = TRUE;
	CHECK(request(APS_SHORT_DSTADDR_WITHEP, 0x1111, TRUE, 9) == 0 && saw("st173"));
	CHECK(w_evBufs == 0 && w_timer(FALSE) == NULL);

	/* One transaction at a time. */
	w_noExt = FALSE;
	CHECK(request(APS_SHORT_DSTADDR_WITHEP, 0x1111, FALSE, 9) == 0);
	CHECK(request(APS_SHORT_DSTADDR_WITHEP, 0x1111, FALSE, 9) == 4);

	/* To itself: whole, at once. */
	fresh();
	w_self = TRUE;
	CHECK(request(APS_SHORT_DSTADDR_WITHEP, 0x0000, FALSE, 3) == 0);
	CHECK(saw("cnf m2 e12/11 c0102 h7 n153 a0000 st0\ndeliver 0000 e11 c0102 n153 len 3 3 1:"));
	w_noEvBuf = TRUE;
	CHECK(request(APS_SHORT_DSTADDR_WITHEP, 0x0000, FALSE, 3) == 10);
}

static void sender(void)
{
	aps_hdr_t a;
	u16 i;

	fresh();
	for (i = 0; i < sizeof w_asdu; i++) {
		w_asdu[i] = i;
	}
	CHECK(request(APS_SHORT_DSTADDR_WITHEP, 0x1111, FALSE, 9) == 0);
	CHECK(w_timer(FALSE)->period == 1);
	w_trace("");
	w_len = 0;
	/* Block 0 without, block 1 with an acknowledgement request. */
	w_expire(FALSE);
	CHECK(saw("send 1111 2 r5 110 h0:800b020104030c99010300010203\ntimer 0 50\n"));
	w_expire(FALSE);
	CHECK(saw("send 1111 2 r5 110 h1:c00b020104030c99020104050607\ntimer 0 50\n"));
	w_expire(FALSE);
	CHECK(saw("timer 0 2000\n"));

	/* Acknowledgements of something else. */
	a = w_ack(0, 0xff);
	CHECK(!aps_fragAck(0x1112, &a));
	a.counter++;
	CHECK(!aps_fragAck(0x1111, &a));
	a = w_ack(0, 0xff);
	a.cluster++;
	CHECK(!aps_fragAck(0x1111, &a));
	a = w_ack(0, 0xff);
	a.profile++;
	CHECK(!aps_fragAck(0x1111, &a));
	a = w_ack(0, 0xff);
	a.dstEp++;
	CHECK(!aps_fragAck(0x1111, &a));
	a = w_ack(0, 0xff);
	a.srcEp++;
	CHECK(!aps_fragAck(0x1111, &a));
	a = w_ack(1, 0xff);
	CHECK(!aps_fragAck(0x1111, &a));
	a = w_ack(0, 0xff);
	a.fc |= APS_FC_ACKFMT;
	CHECK(!aps_fragAck(0x1111, &a));
	a = w_ack(0, 0xff);
	a.extFc = 3;
	CHECK(!aps_fragAck(0x1111, &a));
	a.extFc = 0;
	CHECK(!aps_fragAck(0x1111, &a));
	CHECK(quiet());

	/* Block 0 missing: sent again, now asking. */
	a = w_ack(0, 0xfe);
	CHECK(aps_fragAck(0x1111, &a));
	CHECK(w_timer(FALSE)->period == 50);
	w_expire(FALSE);
	CHECK(saw("send 1111 2 r5 110 h2:c00b020104030c99010300010203\ntimer 0 50\n"));
	a = w_ack(0, 0xff);
	CHECK(aps_fragAck(0x1111, &a));
	/* The window moves to the last block. */
	w_expire(FALSE);
	CHECK(saw("send 1111 2 r5 110 h3:c00b020104030c99020208\ntimer 0 50\n"));
	a = w_ack(2, 0xff);
	CHECK(aps_fragAck(0x1111, &a));
	CHECK(saw("cnf m2 e12/11 c0102 h7 n153 a1111 st0\n"));
	CHECK(!aps_fragAck(0x1111, &a) && w_timer(FALSE) == NULL && w_evBufs == 0);
}

/* Runs the sender until it confirms. */
static void run(void)
{
	int i;

	for (i = 0; i < 50 && w_timer(FALSE) != NULL; i++) {
		w_expire(FALSE);
	}
}

static void failures(void)
{
	/* No acknowledgement: three retries. */
	fresh();
	CHECK(request(APS_SHORT_DSTADDR_WITHEP, 0x1111, FALSE, 4) == 0);
	run();
	CHECK(saw("h3:c00b020104030c99010100010203\ntimer 0 50\ntimer 0 2000\n"
		  "cnf m2 e12/11 c0102 h7 n153 a1111 st167\ntimer 0 -1\n"));

	/* What NWK said of a block is what is confirmed. */
	fresh();
	CHECK(request(APS_SHORT_DSTADDR_WITHEP, 0x1111, FALSE, 4) == 0);
	CHECK(!aps_fragNwkConfirm(0x30, MAC_STA_NO_ACK));
	w_expire(FALSE);
	CHECK(aps_fragNwkConfirm(0, MAC_STA_NO_ACK));
	CHECK(aps_fragNwkConfirm(0, NWK_STATUS_SUCCESS));
	CHECK(aps_fragNwkConfirm(0, MAC_STA_FRAME_PENDING));
	CHECK(!aps_fragNwkConfirm(0x30, MAC_STA_NO_ACK));
	w_len = 0;
	run();
	CHECK(saw("st233\n"));
	CHECK(!aps_fragNwkConfirm(0, MAC_STA_NO_ACK));

	/* No buffer or handle: the same block after the delay. */
	fresh();
	CHECK(request(APS_SHORT_DSTADDR_WITHEP, 0x1111, FALSE, 4) == 0);
	w_noBuf = TRUE;
	w_expire(FALSE);
	CHECK(saw("timer 0 50\n"));
	w_noBuf = FALSE;
	w_noHandle = TRUE;
	w_expire(FALSE);
	CHECK(saw("timer 0 50\n"));
	w_noHandle = FALSE;
	w_expire(FALSE);
	CHECK(saw("send 1111"));

	/* APS security per block. */
	fresh();
	CHECK(request(APS_LONG_DSTADDR_WITHEP, 0x0021, TRUE, 4) == 0);
	w_len = 0;
	w_expire(FALSE);
	CHECK(saw("secure 10 4 21 0 0\nsend 4321 2 r5 110 h0:e00b020104030c9901015a5a5a5a5a"
		  "00010203c3c3c3c3\ntimer 0 50\n"));
	w_noSecure = TRUE;
	aps_fragInit();
	CHECK(request(APS_SHORT_DSTADDR_WITHEP, 0x1111, TRUE, 4) == 0);
	w_len = 0;
	w_expire(FALSE);
	CHECK(saw("free\ncnf m2 e12/11 c0102 h7 n153 a1111 st173\ntimer 0 -1\n"));
}

static void receiver(void)
{
	/* Three blocks of five octets, window of two, out of order. */
	fresh();
	w_block(0x1000, 1, 1, 3, 5);
	CHECK(saw("free\n") && w_timer(TRUE) != NULL);
	w_block(0x1000, 1, 2, 1, 5);
	CHECK(saw("ack 1000 n1 01 b0 ff\nfree\n"));
	/* The completed window is acknowledged again, the next one is not full. */
	w_block(0x1000, 1, 1, 3, 5);
	CHECK(saw("ack 1000 n1 01 b0 ff\nfree\n"));
	w_block(0x1001, 1, 2, 2, 5);
	CHECK(saw("free\n"));
	w_block(0x1000, 2, 2, 2, 5);
	CHECK(saw("free\n"));
	w_block(0x1000, 1, 2, 2, 3);
	CHECK(saw("ack 1000 n1 01 b2 ff\ndeliver 1000 e3 c0006 n1 len 13 13 1:"
		  "01020304051112131415212223\nfree\n"));
	/* Remembered: acknowledged, not delivered again. */
	w_block(0x1000, 1, 2, 2, 3);
	CHECK(saw("ack 1000 n1 01 b2 ff\nfree\n"));
	w_block(0x1000, 1, 1, 3, 5);
	CHECK(saw("ack 1000 n1 01 b0 ff\nfree\n"));
	w_block(0x1000, 1, 2, 3, 3);
	CHECK(saw("free\n"));
	/* A new transaction takes its place. */
	w_block(0x1000, 2, 1, 1, 2);
	CHECK(saw("ack 1000 n2 01 b0 ff\ndeliver 1000 e3 c0006 n2 len 2 2 1:0203\nfree\n"));
	w_expire(TRUE);
	CHECK(w_timer(TRUE) == NULL && w_evBufs == 0);

	/* A lost block: the window is acknowledged with its place clear, then
	 * on every block. */
	fresh();
	w_block(0x1000, 3, 1, 4, 5);
	w_len = 0;
	w_block(0x1000, 3, 2, 2, 5); /* beyond the window */
	CHECK(saw("free\n"));
	w_block(0x1000, 3, 1, 4, 5);
	CHECK(saw("free\n"));
	aps_fragInit();
	fresh();
	aps_ib.aps_max_window_size = 4;
	w_block(0x1000, 3, 1, 4, 5);
	w_len = 0;
	w_block(0x1000, 3, 2, 3, 5);
	CHECK(saw("ack 1000 n3 01 b0 f9\nfree\n"));
	w_block(0x1000, 3, 2, 1, 4); /* short block that is not the last */
	CHECK(saw("free\n"));
	w_block(0x1000, 3, 2, 2, 6); /* longer than the first */
	CHECK(saw("free\n"));
	w_block(0x1000, 3, 2, 2, 5);
	CHECK(saw("ack 1000 n3 01 b0 fd\nfree\n"));
	w_block(0x1000, 3, 2, 4, 5); /* beyond the last */
	CHECK(saw("free\n"));
	/* The vanished sender. */
	w_expire(TRUE);
	CHECK(w_evBufs == 0 && w_timer(TRUE) == NULL);
}

static void rejected(void)
{
	static zb_buf_t buf;
	aps_data_ind_t ind;
	aps_hdr_t h;

	fresh();
	memset(&ind, 0, sizeof ind);
	memset(&h, 0, sizeof h);
	ind.asdu = w_asdu;
	ind.asduLength = 4;
	h.extFc = 1;
	h.block = 2;
	h.dstEp = 3;
	h.fc = APS_FC_CMD;
	aps_fragReceive(&buf, &ind, &h, FALSE, TRUE);
	CHECK(saw("free\n"));
	h.fc = APS_FC_DATA | (APS_DELIVERY_GROUP << 2);
	aps_fragReceive(&buf, &ind, &h, FALSE, TRUE);
	CHECK(saw("free\n"));
	h.fc = APS_FC_DATA;
	h.dstEp = 0xff;
	aps_fragReceive(&buf, &ind, &h, FALSE, TRUE);
	CHECK(saw("free\n"));
	h.dstEp = 3;
	h.extFc = 3;
	aps_fragReceive(&buf, &ind, &h, FALSE, TRUE);
	CHECK(saw("free\n"));
	h.extFc = 1;
	ind.asduLength = 0;
	aps_fragReceive(&buf, &ind, &h, FALSE, TRUE);
	CHECK(saw("free\n"));
	ind.asduLength = 4;
	h.block = 0;
	aps_fragReceive(&buf, &ind, &h, FALSE, TRUE);
	CHECK(saw("free\n"));
	h.block = 127; /* 508 octets */
	aps_fragReceive(&buf, &ind, &h, FALSE, TRUE);
	CHECK(saw("free\n"));
	h.block = 2;
	h.extFc = 2; /* no first block seen */
	aps_fragReceive(&buf, &ind, &h, FALSE, TRUE);
	CHECK(saw("free\n"));
	h.extFc = 1;
	w_noEvBuf = TRUE;
	aps_fragReceive(&buf, &ind, &h, FALSE, TRUE);
	CHECK(saw("free\n") && w_timer(TRUE) == NULL);
}

/* No timer in the pool: the sender confirms with an error, the receiver does
 * not start a reassembly it could never drop. */
static void noTimer(void)
{
	fresh();
	t_poolFull = 1;
	CHECK(request(APS_SHORT_DSTADDR_WITHEP, 0x1111, FALSE, 8) == 0);
	CHECK(saw(" st185"));
	CHECK(w_evBufs == 0 && t_running() == NULL);
	CHECK(request(APS_SHORT_DSTADDR_WITHEP, 0x1111, FALSE, 8) == 0); /* not busy */
	fresh();
	w_block(0x2222, 1, 1, 2, 4);
	CHECK(w_evBufs == 0 && w_bufs == 0 && t_running() == NULL);
	t_poolFull = 0;
}

int main(void)
{
	noTimer();
	refused();
	sender();
	failures();
	receiver();
	rejected();
	return t_failed != 0;
}
