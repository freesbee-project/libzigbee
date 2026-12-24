/* SOURCES: src/nwk/nwk_parent.c src/nwk/nwk_util.c
 * ROLE: router */
/* A rejoin keeps the frame counter of a known neighbour, and a sleeping device
 * gets its response indirectly (R22 4.3.1.2, 3.6.1.4.2). */
#include "zbi.h"
#include "nwk_int.h"
#include "test.h"

/* nwk_util.c walks it. */
tl_zb_neighbor_entry_t g_zb_neighborTbl;

u32 NWK_UNAUTH_CHILD_TABLE_LIFE_TIME = 5000;
ss_info_base_t ss_ib;
zb_info_t g_zbInfo;
nwk_ctx_t g_zbNwkCtx;

static tl_zb_normal_neighbor_entry_t known, updated;
static u8 flags;
static zb_buf_t out;

tl_zb_normal_neighbor_entry_t *nwk_neTblGetByExtAddr(addrExt_t ext)
{
	return &known;
}

tl_zb_normal_neighbor_entry_t *tl_zbNeighborTableUpdate(tl_zb_normal_neighbor_entry_t *e, u8 a)
{
	updated = *e;
	return &updated;
}

u16 tl_zbshortAddrByIdx(u16 idx)
{
	return 0x1234;
}

bool nwk_cmdFrame(nwk_frame_t *f, const nwk_hdr_t *h, const nwkCmd_t *cmd, u8 handle)
{
	memset(f, 0, sizeof *f);
	f->buf = &out;
	return TRUE;
}

void nwk_frameTransmit(nwk_frame_t *f, u16 macDst)
{
	flags = f->flags;
}

static void rejoin(u8 rxOnWhenIdle)
{
	static zb_buf_t in;
	nwk_rx_t rx;
	nwkCmd_t cmd;

	memset(&rx, 0, sizeof rx);
	memset(&cmd, 0, sizeof cmd);
	rx.buf = &in;
	rx.hdr.frameControl.srcIEEEAddr = 1;
	rx.hdr.srcAddr = rx.macSrc = 0x1234;
	rx.secured = TRUE;
	cmd.rejoinReq.capabilityInfo.rcvOnWhenIdle = rxOnWhenIdle;
	known.deviceType = NWK_DEVICE_TYPE_ED;
	known.incomingFrameCnt = 500;
	known.keySeqNum = 3;
	nwk_rejoinReqCmd(&rx, &cmd);
}

int main(void)
{
	g_zbNwkCtx.joined = 1;

	rejoin(0);
	CHECK(updated.incomingFrameCnt == 500 && updated.keySeqNum == 3);
	CHECK(flags & NWK_TXF_INDIRECT);
	CHECK(flags & NWK_TXF_SECURE);
	rejoin(1);
	CHECK(!(flags & NWK_TXF_INDIRECT));
	return t_failed != 0;
}
