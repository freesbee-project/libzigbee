/* SOURCES: src/gp/gp_base.c
 * ROLE: router */
/* The Device_annce of an alias goes through the stack, which secures it, with
 * the alias as NWK source (gp.md 6). */
#include "zbi.h"
#include "gp_base.h"
#include "zb_af.h"
#include "test.h"

zb_info_t g_zbInfo;
ss_info_base_t ss_ib;
nwk_ctx_t g_zbNwkCtx;
gp_data_ind_entry_t g_gpDataIndSecReqTab[8];
u8 zclGpAttr_gpSharedSecKey[CCM_KEY_SIZE];
u8 zclGpAttr_gpSharedSecKeyType;

static epInfo_t sent;
static u8 pdu[16];
static u16 cluster, len;

u8 af_dataSend(u8 srcEp, epInfo_t *pDstEpInfo, u16 clusterId, u16 cmdPldLen, u8 *cmdPld, u8 *apsCnt)
{
	(void)srcEp;
	(void)apsCnt;
	sent = *pDstEpInfo;
	cluster = clusterId;
	len = cmdPldLen;
	memcpy(pdu, cmdPld, cmdPldLen);
	return 0;
}

int main(void)
{
	gpDevAnnceAliasSend(0x0107);
	CHECK(cluster == 0x0013 && len == 12);
	CHECK(sent.useAlias && sent.aliasSrcAddr == 0x0107 && sent.aliasSeqNum == 0);
	CHECK(sent.dstAddr.shortAddr == 0xfffd);
	CHECK(pdu[0] == 0 && pdu[1] == 0x07 && pdu[2] == 0x01 && pdu[3] == 0xff && pdu[11] == 0);
	return t_failed != 0;
}
