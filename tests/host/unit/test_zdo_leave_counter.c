/* SOURCES: src/zdo/zdo_leave.c
 * ROLE: router */
/* After a leave without rejoin the outgoing frame counter is in NV again
 * (zdo.md 4.10). */
#include "zbi.h"
#include "zdo_int.h"
#include "zdo_if.h"
#include "drv_nv.h"
#include "test.h"
#include "fake_timer.h"

aps_pib_attributes_t aps_ib;
zb_info_t g_zbInfo;
ss_info_base_t ss_ib;
nwk_ctx_t g_zbNwkCtx;
zdo_attrCfg_t zdo_cfg_attributes;
zdo_appIndCb_t *zdoAppIndCbLst;
zdo_touchLinkCb_t *zdoTouchLinkCb;
const addrExt_t g_zero_addr;

static u32 stored = 100;

nv_sts_t nv_resetToFactoryNew(void)
{
	stored = 0;
	return NV_SUCC;
}

nv_sts_t nv_nwkFrameCountSaveToFlash(u32 frameCount)
{
	stored = frameCount;
	return NV_SUCC;
}

int main(void)
{
	static zb_buf_t buf;
	nlme_leave_cnf_t cnf;

	ss_ib.outgoingFrameCounter = 5000;
	memset(&cnf, 0, sizeof cnf);
	memcpy(buf.buf, &cnf, sizeof cnf);
	zdo_nlmeLeaveCnf(&buf);
	CHECK(t_running() != NULL);
	t_expire(t_running());
	CHECK(stored == 5000);
	return t_failed != 0;
}
