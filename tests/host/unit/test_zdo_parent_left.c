/* SOURCES: src/zdo/zdo_leave.c
 * ROLE: ed */
/* After the parent left, the device looks for another one: a leave indication
 * without an address is followed by a rejoin. */
#include "zbi.h"
#include "zdo_int.h"
#include "test.h"

aps_pib_attributes_t aps_ib;
zb_info_t g_zbInfo;
nwk_ctx_t g_zbNwkCtx;
ss_info_base_t ss_ib;
const addrExt_t g_zero_addr;
zdo_appIndCb_t *zdoAppIndCbLst;
zdo_touchLinkCb_t *zdoTouchLinkCb;
zdo_attrCfg_t zdo_cfg_attributes;

static int rejoins, told;

zdo_status_t zdo_nwkRejoinStart(u32 scanChannels, u8 scanDuration)
{
	rejoins++;
	return ZDO_SUCCESS;
}

static void leaveInd(nlme_leave_ind_t *ind)
{
	told++;
}

static void indicate(u8 addr)
{
	static zb_buf_t buf;
	nlme_leave_ind_t ind;

	memset(&ind, 0, sizeof ind);
	memset(ind.deviceAddr, addr, sizeof ind.deviceAddr);
	memcpy(buf.buf, &ind, sizeof ind);
	zdo_nlmeLeaveInd(&buf);
}

int main(void)
{
	static zdo_appIndCb_t cb = {.zdpLeaveIndCb = leaveInd};

	zdoAppIndCbLst = &cb;
	g_zbNwkCtx.joined = 1;
	g_zbMacPib.phyChannelCur = 11;

	indicate(0x33);
	CHECK(told == 1 && rejoins == 0);
	indicate(0);
	CHECK(told == 2 && rejoins == 1);
	return t_failed != 0;
}
