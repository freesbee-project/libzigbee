/* SOURCES: src/nwk/nwk_brc.c
 * ROLE: router */
/* A member of the group restores the non-member radius of a relayed group frame
 * and makes it member mode; others count it down (R22 3.6.6.3, 3.6.6.4). */
#include "zbi.h"
#include "ev_timer.h"
#include "nwk_int.h"
#include "test.h"
#include "fake_timer.h"

zb_info_t g_zbInfo;
nwk_ctx_t g_zbNwkCtx;
ss_info_base_t ss_ib;
nwk_brcTransRecordEntry_t g_brcTransTab[8];
u8 NWK_BRC_TRANSTBL_SIZE = 8;
u32 NWK_BRC_JITTER = 4;
bool NWK_BRC_PASSIVE_ACK_ENABLE = TRUE;

static bool member;
static nwk_hdr_t sent;
static int sends;

aps_group_tbl_ent_t *aps_group_search_by_addr(u16 addr)
{
	static aps_group_tbl_ent_t g;

	(void)addr;
	return member ? &g : NULL;
}

void nwk_frameTransmit(nwk_frame_t *f, u16 macDst)
{
	(void)macDst;
	sent = f->hdr;
	sends++;
}

zb_buf_t *zb_buf_allocate(void)
{
	static zb_buf_t b[64];
	static int n;

	return &b[n++ % 64];
}

void *tl_bufInitalloc(zb_buf_t *p, u8 size)
{
	return p->buf + sizeof p->buf - size;
}

u8 *ev_buf_allocate(u16 size)
{
	static u16 b[64][TL_ZB_NEIGHBOR_TABLE_NUM];
	static int n;

	(void)size;
	return (u8 *)b[n++ % 64];
}

static void relay(u8 seq, u8 radius, u8 mode)
{
	static zb_buf_t buf;
	static u8 payload[4];
	nwk_rx_t rx;
	int i;

	memset(&rx, 0, sizeof rx);
	rx.buf = &buf;
	rx.macSrc = 0x3333;
	rx.payload = payload;
	rx.payloadLen = sizeof payload;
	rx.hdr.dstAddr = 0x0100;
	rx.hdr.srcAddr = 0x2222;
	rx.hdr.seqNum = seq;
	rx.hdr.radius = 5;
	rx.hdr.frameControl.multicastFlg = 1;
	rx.hdr.mcastControl.multicastMode = mode;
	rx.hdr.mcastControl.nonmemberRadius = radius;
	rx.hdr.mcastControl.maxNonmemberRadius = 4;
	sends = 0;
	CHECK(nwk_brcReceive(&rx));
	for (i = 0; i < 200 && sends == 0 && t_running(); i++) {
		t_expire(t_running());
	}
}

int main(void)
{
	g_zbNwkCtx.joined = 1;
	g_zbNIB.nwkAddr = 0x1234;

	member = TRUE;
	relay(1, 0, 0);
	CHECK(sends == 1 && sent.mcastControl.multicastMode == 1 &&
	      sent.mcastControl.nonmemberRadius == 4);
	member = FALSE;
	relay(2, 2, 1);
	CHECK(sends == 1 && sent.mcastControl.nonmemberRadius == 1);
	relay(3, 0, 1);
	CHECK(sends == 0);
	return t_failed != 0;
}
