/* SOURCES: src/nwk/nwk_util.c
 * ROLE: ed */
/* The receiver follows the capability whatever the way in (R22 3.2.2.13). */
#include "../../../src/nwk/nwk_join.c"
#include "test.h"

/* nwk_util.c walks it. */
tl_zb_neighbor_entry_t g_zb_neighborTbl;

zb_info_t g_zbInfo;
const addrExt_t g_zero_addr;
nwk_ctx_t g_zbNwkCtx;
ss_info_base_t ss_ib;
u8 NWK_NEIGHBORTBL_ADD_LQITHRESHOLD;
bool PRE_PARENT_FIRST_WHEN_REJOIN;
tl_zb_mac_ctx_t g_zbMacCtx;

static u8 join(u8 method, u8 rxOn)
{
	static zb_buf_t buf;
	nlme_join_req_t req;

	memset(&g_join, 0, sizeof g_join);
	g_zbNwkCtx.state = NLME_STATE_IDLE;
	g_zbMacPib.rxOnWhenIdle = !rxOn;
	memset(&req, 0, sizeof req);
	req.rejoinNwk = method;
	req.scanChannels = 1ul << 11;
	req.capabilityInfo.rcvOnWhenIdle = rxOn;
	req.extPANId[0] = 1;
	memcpy(buf.buf, &req, sizeof req);
	tl_zbNwkNlmeJoinRequestHandler(&buf);
	return g_zbMacPib.rxOnWhenIdle;
}

int main(void)
{
	CHECK(join(NLME_REJOIN_METHOD_REJOIN, 1) == 1);
	CHECK(join(NLME_REJOIN_METHOD_REJOIN, 0) == 0);
	CHECK(join(NLME_REJOIN_METHOD_DIRECT, 1) == 1);
	CHECK(join(NLME_REJOIN_METHOD_DIRECT, 0) == 0);
	return t_failed != 0;
}
