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
	return t_failed != 0;
}
