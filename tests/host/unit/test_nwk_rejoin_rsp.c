/* SOURCES: src/nwk/nwk_util.c
 * ROLE: ed */
/* A Rejoin Response counts only when it names both devices and is protected as
 * the request was (R22 3.6.1.4.2). The source is included for its state. */
#include "../../../src/nwk/nwk_join.c"
#include "test.h"

/* nwk_util.c walks it. */
tl_zb_neighbor_entry_t g_zb_neighborTbl;

u8 NWK_NEIGHBORTBL_ADD_LQITHRESHOLD;
bool PRE_PARENT_FIRST_WHEN_REJOIN;
tl_zb_mac_ctx_t g_zbMacCtx;
zb_info_t g_zbInfo;
const addrExt_t g_zero_addr;
nwk_ctx_t g_zbNwkCtx;
ss_info_base_t ss_ib;

static const u8 own[8] = {1, 1, 1, 1, 1, 1, 1, 1};
static const u8 parent[8] = {2, 2, 2, 2, 2, 2, 2, 2};
static const u8 other[8] = {3, 3, 3, 3, 3, 3, 3, 3};

/* TRUE when the response ends the wait. A refusing status is sent, so that
 * an accepted one does nothing further than that. */
static bool taken(bool secured, const u8 *srcIeee, const u8 *dstIeee)
{
	static zb_buf_t buf, req;
	static tl_zb_addition_neighbor_entry_t cand;
	nwk_rx_t rx;
	nwkCmd_t cmd;

	memset(&cand, 0, sizeof cand);
	cand.shortAddr = 0x1000;
	cand.addrMode = ADDR_MODE_EXT;
	memcpy(cand.extAddr, parent, 8);
	g_join.buf = &req;
	g_join.active = TRUE;
	g_join.method = NLME_REJOIN_METHOD_REJOIN;
	g_join.phase = JP_RSP_WAIT;
	g_join.secure = TRUE;
	g_join.abort = TRUE;
	g_join.cand = &cand;

	memset(&rx, 0, sizeof rx);
	memset(&cmd, 0, sizeof cmd);
	rx.buf = &buf;
	rx.macSrc = 0x1000;
	rx.secured = secured;
	if (srcIeee != NULL) {
		rx.hdr.frameControl.srcIEEEAddr = 1;
		memcpy(rx.hdr.srcIeeeAddr, srcIeee, 8);
	}
	if (dstIeee != NULL) {
		rx.hdr.frameControl.dstIEEEAddr = 1;
		memcpy(rx.hdr.dstIeeeAddr, dstIeee, 8);
	}
	cmd.rejoinRsp.rejoinStatus = 1;
	nwk_rejoinRspCmd(&rx, &cmd);
	return g_join.phase != JP_RSP_WAIT;
}

int main(void)
{
	memcpy(NIB_IEEE_ADDRESS(), own, 8);
	ss_ib.securityLevel = 5;
	memset(ss_ib.nwkSecurMaterialSet[0].key, 0x42, 16);

	CHECK(!taken(FALSE, parent, own));
	CHECK(!taken(TRUE, NULL, own));
	CHECK(!taken(TRUE, parent, NULL));
	CHECK(!taken(TRUE, other, own));
	CHECK(!taken(TRUE, parent, other));
	CHECK(taken(TRUE, parent, own));
	return t_failed != 0;
}
