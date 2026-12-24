/* SOURCES: src/zdo/zdo_leave.c
 * ROLE: ed */
/* Every role keeps the PAN ID it moved to (zdo.md 4.12). */
#include "zbi.h"
#include "zdo_int.h"
#include "test.h"

nwk_ctx_t g_zbNwkCtx;
ss_info_base_t ss_ib;
zdo_touchLinkCb_t *zdoTouchLinkCb;
zdo_attrCfg_t zdo_cfg_attributes;
aps_pib_attributes_t aps_ib;
zb_info_t g_zbInfo;
const addrExt_t g_zero_addr;
zdo_appIndCb_t *zdoAppIndCbLst;

static int saved;

void zb_info_save(void *arg)
{
	saved++;
}

int main(void)
{
	static zb_buf_t buf;
	nlme_nwkStatus_ind_t ind;

	memset(&ind, 0, sizeof ind);
	ind.status = NWK_COMMAND_STATUS_PAN_IDENTIFIER_UPDATE;
	memcpy(buf.buf, &ind, sizeof ind);
	zdo_nlmeStatusInd(&buf);
	CHECK(saved == 1);
	return t_failed != 0;
}
