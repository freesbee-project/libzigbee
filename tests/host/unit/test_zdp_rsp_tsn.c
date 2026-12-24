/* SOURCES: src/zdo/zdp_client.c
 * ROLE: router */
/* A response keeps the TSN of its request, which the open dispatcher puts in
 * the payload only (R22 2.4.2.8.1). */
#include "zbi.h"
#include "zdo_int.h"
#include "test.h"

aps_pib_attributes_t aps_ib;
zb_info_t g_zbInfo;
ss_info_base_t ss_ib;
nwk_ctx_t g_zbNwkCtx;

static u8 first;
static int called; /* a bit for each callback that ran */

static void cb1(void *p)
{
	called |= 1;
}

static void cb2(void *p)
{
	called |= 2;
}

/* Registers cb under tsn by sending a request. */
static void request(u8 tsn, zdo_callback cb)
{
	u8 zdu[2] = {0, 0};
	zdo_zdp_req_t req;

	memset(&req, 0, sizeof req);
	req.zdu = zdu;
	req.zduLen = sizeof zdu;
	req.cluster_id = 0x0034;
	req.zdpSeqNum = tsn;
	req.zdoRspReceivedIndCb = cb;
	zdo_send_req(&req);
}

/* The callbacks a response with tsn runs. */
static int response(u8 tsn)
{
	u8 pdu[2] = {tsn, 0};
	zdo_zdpDataInd_t ind;

	memset(&ind, 0, sizeof ind);
	ind.zpdu = pdu;
	ind.length = sizeof pdu;
	called = 0;
	zdp_cb_process(tsn, &ind);
	return called;
}

/* Four places; a new request of a TSN replaces the old one; a full table gives
 * up the oldest registration. */
static void callbacks(void)
{
	request(1, cb1);
	request(2, cb1);
	request(3, cb1);
	request(4, cb1);
	CHECK(response(1) == 1 && response(1) == 1 && response(4) == 1 && response(9) == 0);
	request(1, cb2); /* now the newest; the rest keep their age */
	request(5, cb1); /* drops 2 */
	CHECK(response(2) == 0 && response(3) == 1 && response(1) == 2 && response(5) == 1);
	request(3, NULL); /* frees its place */
	request(6, cb2);
	CHECK(response(3) == 0 && response(4) == 1 && response(6) == 2);
	request(7, cb1); /* drops 4 */
	CHECK(response(4) == 0 && response(1) == 2 && response(5) == 1 && response(7) == 1);
}

u8 af_dataSend(u8 srcEp, epInfo_t *pDstEpInfo, u16 clusterId, u16 cmdPldLen, u8 *cmdPld, u8 *apsCnt)
{
	(void)srcEp;
	(void)pDstEpInfo;
	(void)clusterId;
	(void)cmdPldLen;
	(void)apsCnt;
	first = cmdPld[0];
	return 0;
}

int main(void)
{
	u8 zdu[2] = {0x5a, 0x84};
	zdo_zdp_req_t req;

	memset(&req, 0, sizeof req);
	req.zdu = zdu;
	req.zduLen = sizeof zdu;
	req.cluster_id = 0x8034;
	zdo_send_req(&req);
	CHECK(first == 0x5a);
	req.cluster_id = 0x0034;
	req.zdpSeqNum = 7;
	zdo_send_req(&req);
	CHECK(first == 7);
	callbacks();
	return t_failed != 0;
}
