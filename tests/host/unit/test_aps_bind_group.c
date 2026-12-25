/* SOURCES: src/aps/aps_tx.c src/aps/aps_rx.c src/aps/aps_bind.c
 * ROLE: router */
/* A request without a destination goes to its bindings: a group binding leaves
 * as a group frame, with no address request (aps.md 4.3). The modes of the
 * binding list are those of a request, not APS_BIND_DST_ADDR_*. */
#include "zbi.h"
#include "aps_int.h"
#include "test.h"

u16 GROUP_MESSAGE_SEND_ADDRESS = 0xfffd;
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
aps_binding_entry_t g_apsBindingTbl[4];

static zb_buf_t bufs[4];
static int used, requests;
static nlde_data_req_t last;
static u8 apdu[32];

zb_buf_t *zb_buf_allocate(void)
{
	return used < 4 ? &bufs[used++] : NULL;
}

u8 *ev_buf_allocate(u16 size)
{
	static u32 pool[512];

	return size <= sizeof pool ? (u8 *)pool : NULL;
}

u8 tl_zbPrimitivePost(u8 layerQ, u8 primitive, void *arg)
{
	if (primitive == NWK_NLDE_DATA_REQ) {
		memcpy(&last, ((zb_buf_t *)arg)->buf, sizeof last);
		memcpy(apdu, last.nsdu, last.nsduLen < sizeof apdu ? last.nsduLen : sizeof apdu);
		requests++;
	}
	return ZB_RET_OK;
}

int main(void)
{
	static zb_buf_t buf;
	aps_me_bind_req_t bind;
	aps_data_req_t req;

	g_zbNIB.nwkAddr = 0x1234;
	g_zbNwkCtx.joined = 1;
	aps_txInit();

	memset(&bind, 0, sizeof bind);
	bind.src_ep = 1;
	bind.cid16_l = 6;
	bind.dst_addr_mode = APS_SHORT_GROUPADDR_NOEP;
	bind.dst_group_addr = 0x4321;
	CHECK(aps_me_bind_req(&bind) == APS_STATUS_SUCCESS);

	memset(&req, 0, sizeof req);
	req.dst_addr_mode = APS_DSTADDR_EP_NOTPRESETNT;
	req.src_endpoint = 1;
	req.cluster_id = 6;
	req.profile_id = 0x0104;
	req.asdu = buf.buf + 64;
	req.asdu_length = 3;
	memcpy(buf.buf, &req, sizeof req);
	aps_data_request(&buf);

	CHECK(requests == 1);
	CHECK(last.dstAddr == 0xfffd);
	/* Delivery mode "group", and the group address follows. */
	CHECK((apdu[0] & 0x0c) == 0x0c);
	CHECK(apdu[1] == 0x21 && apdu[2] == 0x43);
	/* The same for a request that names the group itself. */
	memset(apdu, 0, sizeof apdu);
	req.dst_addr_mode = APS_SHORT_GROUPADDR_NOEP;
	req.aps_addr.dst_group_addr = 0x5678;
	req.handle = 2; /* the first request is still unconfirmed */
	req.asdu = buf.buf + 64;
	memcpy(buf.buf, &req, sizeof req);
	aps_data_request(&buf);
	CHECK(requests == 2);
	CHECK(last.dstAddr == 0xfffd);
	CHECK((apdu[0] & 0x0c) == 0x0c);
	CHECK(apdu[1] == 0x78 && apdu[2] == 0x56);
	return t_failed != 0;
}
