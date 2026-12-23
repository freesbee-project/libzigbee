/* SOURCES: src/nwk/nwk_tx.c
 * ROLE: router */
/* NWK sends an aliased frame with the alias as source and sequence number
 * and without the own IEEE address (R22 3.2.1.1). */
#include "zbi.h"
#include "nwk_int.h"
#include "test.h"

bool NWK_HEADER_SRC_IEEE_INCLUDE = TRUE;
zb_info_t g_zbInfo;
nwk_ctx_t g_zbNwkCtx;
ss_info_base_t ss_ib;

static nwk_hdr_t sent;

void nwk_brcSend(nwk_frame_t *f)
{
	sent = f->hdr;
}

u8 nwk_nextSeq(void)
{
	return 9;
}

static void request(bool alias)
{
	static zb_buf_t buf;
	nlde_data_req_t req;

	memset(&req, 0, sizeof req);
	req.addrMode = ZB_ADDR_16BIT_DEV_OR_BROADCAST;
	req.dstAddr = 0xfffd;
	req.useAlias = alias;
	req.aliasSrcAddr = 0x7777;
	req.aliasSeqNum = 42;
	memcpy(buf.buf, &req, sizeof req);
	tl_zbNwkNldeDataRequestHandler(&buf);
}

int main(void)
{
	g_zbNwkCtx.joined = 1;
	g_zbNwkCtx.user_state = NLME_IDLE;
	g_zbNIB.nwkAddr = 0x1234;

	request(TRUE);
	CHECK(sent.srcAddr == 0x7777 && sent.seqNum == 42);
	CHECK(!sent.frameControl.srcIEEEAddr);
	request(FALSE);
	CHECK(sent.srcAddr == 0x1234 && sent.seqNum == 9);
	return t_failed != 0;
}
