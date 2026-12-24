/* SOURCES: src/nwk/nwk_tx.c src/nwk/nwk_hdr.c
 * ROLE: ed */
/* An end device sends a group frame to its parent, not as a MAC broadcast. */
#include "zbi.h"
#include "nwk_int.h"
#include "test.h"

bool NWK_HEADER_SRC_IEEE_INCLUDE = TRUE;
zb_info_t g_zbInfo;
nwk_ctx_t g_zbNwkCtx;
ss_info_base_t ss_ib;

static u16 macDst;

u16 tl_zbNeighborParentShortAddrGet(void)
{
	return 0;
}

void tl_zbMacMcpsDataRequest(void *arg)
{
	zb_mscp_data_req_t req;

	memcpy(&req, ((zb_buf_t *)arg)->buf, sizeof req);
	macDst = req.dstAddr.addr.shortAddr;
}

int main(void)
{
	static zb_buf_t buf;
	nwk_frame_t f;

	g_zbNwkCtx.joined = 1;
	g_zbNIB.nwkAddr = 0x1234;
	memset(&f, 0, sizeof f);
	f.buf = &buf;
	f.payload = buf.buf + 100;
	f.len = 4;
	f.hdr.frameControl.multicastFlg = 1;
	f.hdr.dstAddr = 0x0100;
	f.hdr.radius = 5;
	macDst = 0x1111;
	nwk_frameTransmit(&f, MAC_SHORT_ADDR_BROADCAST);
	CHECK(macDst == 0);
	return t_failed != 0;
}
