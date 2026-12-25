/* SOURCES: src/nwk/nwk_brc.c src/nwk/nwk_util.c
 * ROLE: router */
/* The work of a received broadcast: the relay after its delay, the repeats
 * while neighbours are unheard, a copy for every sleepy child, and then the
 * kept buffer goes (nwk-routing.md 7). */
#include "zbi.h"
#include "ev_timer.h"
#include "nwk_int.h"
#include "test.h"
#include "fake_timer.h"

zb_info_t g_zbInfo;
nwk_ctx_t g_zbNwkCtx;
ss_info_base_t ss_ib;
tl_zb_neighbor_entry_t g_zb_neighborTbl;
tl_zb_addr_map_t g_nwkAddrMap;
nwk_brcTransRecordEntry_t g_brcTransTab[8];
u8 NWK_BRC_TRANSTBL_SIZE = 8;
u32 NWK_BRC_JITTER = 4;
bool NWK_BRC_PASSIVE_ACK_ENABLE = TRUE;

static int toAll, toChild, held;

void nwk_frameTransmit(nwk_frame_t *f, u16 macDst)
{
	CHECK(f->len == 4 && f->payload[3] == 4 && f->hdr.radius == 4);
	if (macDst == MAC_SHORT_ADDR_BROADCAST) {
		toAll++;
	} else {
		toChild++;
		CHECK(macDst == 0x5555);
	}
	zb_buf_free(f->buf);
}

/* Buffers in use: the kept one is what stays. */
static zb_buf_t pool[16];
static bool used[16];

zb_buf_t *zb_buf_allocate(void)
{
	int i;

	for (i = 0; i < 16; i++) {
		if (!used[i]) {
			used[i] = true;
			held++;
			return &pool[i];
		}
	}
	return NULL;
}

u8 zb_buf_free(zb_buf_t *b)
{
	used[b - pool] = false;
	held--;
	return 0;
}

void *tl_bufInitalloc(zb_buf_t *p, u8 size)
{
	return p->buf + sizeof p->buf - size;
}

u8 *ev_buf_allocate(u16 size)
{
	static u16 b[TL_ZB_NEIGHBOR_TABLE_NUM];

	(void)size;
	return (u8 *)b;
}

u8 tl_zbNeighborTableNumGet(void)
{
	return 1;
}

u8 tl_zbNeighborTableChildEDNumGet(void)
{
	return 1;
}

tl_zb_normal_neighbor_entry_t *tl_zbNeighborEntryGetFromIdx(u8 idx)
{
	tl_zb_normal_neighbor_entry_t *e = &g_zb_neighborTbl.neighborTbl[0];

	e->relationship = NEIGHBOR_IS_CHILD;
	e->deviceType = NWK_DEVICE_TYPE_ED;
	e->rxOnWhileIdle = 0;
	return idx == 0 ? e : NULL;
}

u16 tl_zbshortAddrByIdx(u16 idx)
{
	(void)idx;
	return 0x5555;
}

int main(void)
{
	static zb_buf_t in;
	static u8 payload[4] = {1, 2, 3, 4};
	nwk_rx_t rx;
	int ticks = 0;

	g_zbNwkCtx.joined = 1;
	g_zbNIB.nwkAddr = 0x1234;
	g_zbNIB.maxBroadcastRetries = 2;
	g_zbNIB.passiveAckTimeout = 30000; /* microseconds: three ticks */

	memset(&rx, 0, sizeof rx);
	rx.buf = &in;
	rx.macSrc = 0x3333;
	rx.payload = payload;
	rx.payloadLen = sizeof payload;
	rx.hdr.dstAddr = 0xffff;
	rx.hdr.srcAddr = 0x2222;
	rx.hdr.seqNum = 9;
	rx.hdr.radius = 5;
	CHECK(nwk_brcReceive(&rx));
	CHECK(held == 1 && toAll == 0);
	while (t_running() != NULL && ticks < 100) {
		t_expire(t_running());
		ticks++;
	}
	/* The relay and the child copy, then two repeats three ticks apart. */
	CHECK(toAll == 3 && toChild == 1 && held == 0);
	CHECK(ticks == 6);

	/* No timer in the pool when a broadcast is taken: the repeats start
	 * with the next second. */
	t_poolFull = 1;
	rx.hdr.seqNum = 10;
	toAll = 0;
	CHECK(nwk_brcReceive(&rx));
	CHECK(t_running() == NULL);
	t_poolFull = 0;
	nwk_brcSecondTick();
	CHECK(t_running() != NULL);
	for (ticks = 0; t_running() != NULL && ticks < 100; ticks++) {
		t_expire(t_running());
	}
	CHECK(toAll == 3 && held == 0);
	return t_failed != 0;
}
