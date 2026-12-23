/* SOURCES: src/aps/aps_tx.c src/aps/aps_rx.c
 * ROLE: router */
/* An aliased request reaches NWK with its alias, without an APS
 * acknowledgement request (aps.md 4.5). */
#include "zbi.h"
#include "aps_int.h"
#include "test.h"

zb_info_t g_zbInfo;
nwk_ctx_t g_zbNwkCtx;
aps_pib_attributes_t aps_ib;
tl_zb_addr_map_t g_nwkAddrMap;
u16 GROUP_MESSAGE_SEND_ADDRESS;
zb_buf_pool_t g_mPool;
u8 APS_TX_CACHE_TABLE_SIZE = 4;
u8 APS_ACK_EXPIRY = 2;
u8 APS_MAX_FRAME_RETRIES = 3;
u8 APS_BINDING_TABLE_SIZE = 4;
aps_tx_cache_list_t aps_txCache_tbl[4];

static nlde_data_req_t last;
static u8 fc;

zb_buf_t *zb_buf_allocate(void)
{
	static int used;

	return used < 4 ? &g_mPool.pool[used++] : NULL;
}

u8 tl_zbPrimitivePost(u8 layerQ, u8 primitive, void *arg)
{
	if (primitive == NWK_NLDE_DATA_REQ) {
		memcpy(&last, ((zb_buf_t *)arg)->buf, sizeof last);
		fc = last.nsdu[0];
	}
	return ZB_RET_OK;
}

static void send(aps_data_req_t *req)
{
	static zb_buf_t buf;
	static u8 handle;

	req->handle = handle++;
	req->asdu = buf.buf + 64;
	req->asdu_length = 3;
	memcpy(buf.buf, req, sizeof *req);
	aps_data_request(&buf);
}

int main(void)
{
	aps_data_req_t req;

	g_zbNIB.nwkAddr = 0x1234;
	g_zbNwkCtx.joined = 1;
	aps_txInit();

	memset(&req, 0, sizeof req);
	req.dst_addr_mode = APS_SHORT_DSTADDR_WITHEP;
	req.aps_addr.dst_short_addr = 0x5555;
	req.tx_options = APS_TX_OPT_ACK_TX;
	req.useAlias = TRUE;
	req.aliasSrcAddr = 0x7777;
	req.aliasSeqNum = 42;
	send(&req);
	CHECK(last.useAlias && last.aliasSrcAddr == 0x7777 && last.aliasSeqNum == 42);
	CHECK(!(fc & 0x40));

	req.useAlias = FALSE;
	send(&req);
	CHECK(!last.useAlias);
	CHECK(fc & 0x40);
	return t_failed != 0;
}
