/* SOURCES:
 * ROLE: router */
/* Fragmentation: pacing, retry after a NWK failure, the reassembly timer and a
 * new transaction after a completed one (R22 2.2.8.4.5). The source is
 * included for its state. */
#include "tl_common.h"
/* The SDK macro takes the offset through a null pointer. */
#undef OFFSETOF
#define OFFSETOF(s, m) __builtin_offsetof(s, m)
#include "../../../src/aps/aps_frag.c"
#include "test.h"
#include "fake_timer.h"

zb_info_t g_zbInfo;
nwk_ctx_t g_zbNwkCtx;
aps_pib_attributes_t aps_ib;
u8 APS_ACK_EXPIRY = 2;
u8 APS_MAX_FRAME_RETRIES = 3;
u8 APS_FRAGMEMT_PAYLOAD_SIZE = 32;

static int delivered, confirms;
static u8 lastStatus;

u8 *ev_buf_allocate(u16 size)
{
	static u32 pool[4][200];
	static int n;

	return (u8 *)pool[n++ & 3];
}

u8 tl_zbTaskPost(tl_zb_callback_t func, void *arg)
{
	delivered++;
	return ZB_RET_OK;
}

void aps_confirm(const apsdeDataConf_t *cnf, u8 status)
{
	confirms++;
	lastStatus = status;
}

static void block(u8 cnt, u8 extFc, u8 num)
{
	static zb_buf_t buf;
	static u8 data[8];
	aps_data_ind_t ind;
	aps_hdr_t h;

	memset(&ind, 0, sizeof ind);
	memset(&h, 0, sizeof h);
	ind.src_short_addr = 0x1000;
	ind.asdu = data;
	ind.asduLength = sizeof data;
	h.fc = APS_FC_DATA;
	h.counter = cnt;
	h.extFc = extFc;
	h.block = num;
	aps_fragReceive(&buf, &ind, &h, FALSE, TRUE);
}

/* The acknowledgement wait runs out. */
static void ackExpire(void)
{
	tx.waiting = TRUE;
	(void)sendStep();
}

int main(void)
{
	aps_ib.aps_max_window_size = 2;
	aps_ib.aps_interframe_delay = 50;

	/* A reassembly whose sender vanishes is discarded. */
	block(1, 1, 3);
	CHECK(ev_timer_exist(&rxEvt));
	t_expire(&rxEvt);
	CHECK(!rx.active);

	/* A new transaction starts while the completed one is remembered. */
	block(2, 1, 2);
	block(2, 2, 1);
	CHECK(delivered == 1);
	block(3, 1, 2);
	block(3, 2, 1);
	CHECK(delivered == 2);

	/* The window is paced by the interframe delay. */
	memset(&tx, 0, sizeof tx);
	tx.used = TRUE;
	tx.total = 2;
	tx.winSize = 2;
	tx.sendMask = 0;
	tx.retries = 1;
	armTimer(&txEvt, stepCb, 1);
	tx.handles[0] = 0x50;

	/* A block that NWK could not send is sent again after the wait. */
	CHECK(aps_fragNwkConfirm(0x50, MAC_STA_NO_ACK));
	CHECK(tx.used && confirms == 0);
	ackExpire();
	CHECK(tx.used && tx.sendMask == 3);
	/* Without retries left the NWK status is confirmed. */
	CHECK(aps_fragNwkConfirm(0x50, MAC_STA_NO_ACK));
	ackExpire();
	CHECK(!tx.used && confirms == 1 && lastStatus == MAC_STA_NO_ACK);
	return t_failed != 0;
}
