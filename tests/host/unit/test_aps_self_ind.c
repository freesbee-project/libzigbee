/* SOURCES:
 * ROLE: router */
/* A frame for this device itself carries its own short address as source,
 * destination and MAC source (aps.md 4.2). */
#include "zbi.h"
#include "../../../src/aps/aps_tx.c"
#include "test.h"

zb_info_t g_zbInfo;
nwk_ctx_t g_zbNwkCtx;
ss_info_base_t ss_ib;
aps_pib_attributes_t aps_ib;
u8 APS_ACK_EXPIRY = 2;
u8 APS_BINDING_TABLE_SIZE = 4;
u8 APS_MAX_FRAME_RETRIES = 3;
u8 APS_TX_CACHE_TABLE_SIZE = 4;
u16 GROUP_MESSAGE_SEND_ADDRESS = 0xfffd;
aps_tx_cache_list_t aps_txCache_tbl[4];
zb_buf_pool_t g_mPool;

int main(void)
{
	static aps_data_ind_t ind;
	aps_data_req_t req;

	memset(&req, 0, sizeof req);
	g_zbNIB.nwkAddr = 0x1234;
	aps_selfInd(&ind, &req, 1, 5, 0);
	CHECK(ind.dst_addr == 0x1234 && ind.src_short_addr == 0x1234 && ind.srcMacAddr == 0x1234);
	return t_failed != 0;
}
