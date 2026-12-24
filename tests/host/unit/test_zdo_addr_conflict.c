/* SOURCES: src/zdo/zdo_leave.c
 * ROLE: router */
/* A received network status 0x0D reaches the conflict handling of NWK
 * (zdo.md 4.12, R22 3.6.1.9.3). */
#include "zbi.h"
#include "zdo_int.h"
#include "test.h"

aps_pib_attributes_t aps_ib;
zb_info_t g_zbInfo;
ss_info_base_t ss_ib;
nwk_ctx_t g_zbNwkCtx;
zdo_attrCfg_t zdo_cfg_attributes;
zdo_appIndCb_t *zdoAppIndCbLst;
zdo_touchLinkCb_t *zdoTouchLinkCb;
const addrExt_t g_zero_addr;

static u16 seen;

void tl_zbNwkStatusAddrConflictInd(void *arg)
{
	u8 *p = ((zb_buf_t *)arg)->buf;

	seen = (u16)(p[0] | (p[1] << 8));
}

int main(void)
{
	static zb_buf_t buf;
	nlme_nwkStatus_ind_t ind;

	ind.status = NWK_COMMAND_STATUS_ADDRESS_CONFLICT;
	ind.nwkAddr = 0x1234;
	memcpy(buf.buf, &ind, sizeof ind);
	zdo_nlmeStatusInd(&buf);
	CHECK(seen == 0x1234);
	return t_failed != 0;
}
