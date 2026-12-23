/* SOURCES: src/aps/aps_tx.c src/aps/aps_rx.c
 * ROLE: router */
/* The NWK_addr_req of APS for an unknown IEEE destination is secured by NWK
 * like any ZDP request (R22 2.4.3.1.1). */
#include "zbi.h"
#include "aps_int.h"
#include "test.h"

u16 GROUP_MESSAGE_SEND_ADDRESS;
zb_buf_pool_t g_mPool;

zb_info_t g_zbInfo;
nwk_ctx_t g_zbNwkCtx;
aps_pib_attributes_t aps_ib;
tl_zb_addr_map_t g_nwkAddrMap;
u8 APS_TX_CACHE_TABLE_SIZE = 4;
u8 APS_ACK_EXPIRY = 2;
u8 APS_MAX_FRAME_RETRIES = 3;
u8 APS_BINDING_TABLE_SIZE = 4;
aps_tx_cache_list_t aps_txCache_tbl[4];

static zb_buf_t bufs[4];
static int used;
static int requests;
static nlde_data_req_t last;

zb_buf_t *zb_buf_allocate(void)
{
	return used < 4 ? &bufs[used++] : NULL;
}

u8 tl_zbShortAddrByExtAddr(u16 *nwk, addrExt_t ext, u16 *idx)
{
	return 1; /* not mapped */
}

u8 tl_zbPrimitivePost(u8 layerQ, u8 primitive, void *arg)
{
	if (primitive == NWK_NLDE_DATA_REQ) {
		memcpy(&last, ((zb_buf_t *)arg)->buf, sizeof last);
		requests++;
	}
	return ZB_RET_OK;
}

int main(void)
{
	static zb_buf_t buf;
	aps_data_req_t req;

	g_zbNIB.nwkAddr = 0x1234;
	g_zbNwkCtx.joined = 1;
	aps_txInit();

	memset(&req, 0, sizeof req);
	req.dst_addr_mode = APS_LONG_DSTADDR_WITHEP;
	memset(req.aps_addr.dst_ext_addr, 0xab, 8);
	req.asdu = buf.buf + 64;
	req.asdu_length = 3;
	req.tx_options = APS_TX_OPT_SECURITY_ENABLED;
	memcpy(buf.buf, &req, sizeof req);
	aps_data_request(&buf);

	CHECK(requests == 1);
	CHECK(last.dstAddr == 0xfffc);
	CHECK(last.securityEnable);

	/* The Device_annce has its own handle: its confirm starts the End
	 * Device Timeout Request (aps.md 3.4). */
	{
		u8 pdu[12] = {0};

		memset(&req, 0, sizeof req);
		req.dst_addr_mode = APS_SHORT_DSTADDR_WITHEP;
		req.aps_addr.dst_short_addr = 0xfffd;
		req.cluster_id = DEVICE_ANNCE_CLID;
		req.profile_id = 0;
		(void)apsDataRequest(&req, pdu, sizeof pdu);
		CHECK(req.handle == APS_CMD_HANDLE_DEVICE_ANNOUNCE);
		req.profile_id = 0x0104;
		(void)apsDataRequest(&req, pdu, sizeof pdu);
		CHECK(req.handle < 0x40);
	}
	return t_failed != 0;
}
