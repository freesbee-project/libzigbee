/* SOURCES: src/aps/aps_tx.c src/aps/aps_rx.c
 * ROLE: router */
/* An address map entry with an unknown short address is no destination: the
 * address is asked for, nothing is sent to 0xFFFF (aps.md 4.3). */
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

static int requests;
static u16 lastDst;

zb_buf_t *zb_buf_allocate(void)
{
	static int used;

	return used < 4 ? &g_mPool.pool[used++] : NULL;
}

u8 tl_zbShortAddrByExtAddr(u16 *nwk, addrExt_t ext, u16 *idx)
{
	*nwk = 0xffff; /* bound, address taken by another node */
	return 0;
}

u8 tl_zbPrimitivePost(u8 layerQ, u8 primitive, void *arg)
{
	if (primitive == NWK_NLDE_DATA_REQ) {
		nlde_data_req_t req;

		memcpy(&req, ((zb_buf_t *)arg)->buf, sizeof req);
		lastDst = req.dstAddr;
		requests++;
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
	req.dst_addr_mode = APS_LONG_DSTADDR_WITHEP;
	memset(req.aps_addr.dst_ext_addr, 0xab, 8);
	send(&req);
	CHECK(requests == 1);
	CHECK(lastDst == 0xfffc); /* the NWK_addr_req */
	return t_failed != 0;
}
