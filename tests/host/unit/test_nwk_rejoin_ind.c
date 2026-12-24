/* SOURCES: src/common/zb_buffer.c
 * ROLE: router */
/* The indication of a rejoin is delivered when its response was: it must
 * survive the MAC request and confirm in the same buffer. */
#include "../../../src/nwk/nwk_parent.c"
#include "test.h"

u8 ZB_BUF_POOL_SIZE = ZB_BUF_POOL_NUM;
u8 RX_ZBBUF_OFFSET;
zb_buf_pool_t g_mPool;
zb_info_t g_zbInfo;
tl_zb_mac_ctx_t g_zbMacCtx;
sys_diagnostics_t g_sysDiags;

u32 NWK_UNAUTH_CHILD_TABLE_LIFE_TIME;
nwk_ctx_t g_zbNwkCtx;
ss_info_base_t ss_ib;

static zb_buf_t *posted;

u8 sys_exceptionPost(u16 line, u8 evt)
{
	return 0;
}

u8 tl_zbTaskPost(tl_zb_callback_t func, void *arg)
{
	CHECK(func == zdo_nlmeJoinInd);
	posted = arg;
	return ZB_RET_OK;
}

void zdo_nlmeJoinInd(void *arg)
{
}

/* TRUE when the indication reached ZDO with the values kept. */
static bool delivered(bool kept, u8 status)
{
	zb_buf_t *buf = zb_buf_allocate();
	nlme_join_ind_t ind, got;

	memset(&ind, 0, sizeof ind);
	memset(ind.extAddr, 0x5a, sizeof ind.extAddr);
	ind.nwkAddr = 0x1234;
	ind.secureRejoin = 1;
	rejoinIndKeep(buf, &ind, kept);
	/* The frame, its MIC and the confirm use the front of the buffer. */
	memset(buf->buf, 0xee, ZB_BUF_SIZE - sizeof(rejoinInd_t));
	posted = NULL;
	nwk_rejoinRspDone(buf, status, 0x1234);
	if (posted == NULL) {
		CHECK(!buf->hdr.used);
		return FALSE;
	}
	memcpy(&got, buf->buf, sizeof got);
	CHECK(memcmp(&got, &ind, sizeof ind) == 0);
	zb_buf_free(buf);
	return TRUE;
}

int main(void)
{
	int i;

	tl_zbBufferInit();
	CHECK(delivered(TRUE, MAC_SUCCESS));
	CHECK(delivered(TRUE, MAC_STA_FRAME_PENDING));
	CHECK(!delivered(TRUE, MAC_STA_NO_ACK));
	CHECK(!delivered(FALSE, MAC_SUCCESS));
	for (i = 0; i < 3 * ZB_BUF_POOL_NUM; i++) {
		CHECK(delivered(TRUE, MAC_SUCCESS));
	}
	CHECK(g_mPool.usedNum == 0);
	return t_failed != 0;
}
