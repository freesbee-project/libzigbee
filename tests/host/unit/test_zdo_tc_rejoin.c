/* SOURCES: src/zdo/zdo_mgr.c src/zdo/zdo_post.c
 * ROLE: ed */
/* The Trust Center rejoin asks NWK for a rejoin without network security and
 * waits for the key again (ss.md 8.1, R22 4.6.3.3). */
#include "zbi.h"
#include "zdo_int.h"
#include "zdo_if.h"
#include "test.h"
#include "fake_timer.h"

u32 TRANSPORT_NETWORK_KEY_WAIT_TIME = 2000;
aps_pib_attributes_t aps_ib;
zb_info_t g_zbInfo;
nwk_ctx_t g_zbNwkCtx;
ss_info_base_t ss_ib;
zdo_appIndCb_t *zdoAppIndCbLst;
zdo_attrCfg_t zdo_cfg_attributes;

static nlme_join_req_t join;
static int posted;

zb_buf_t *zb_buf_allocate(void)
{
	static zb_buf_t buf;

	return &buf;
}

u8 tl_zbPrimitivePost(u8 layerQ, u8 primitive, void *arg)
{
	if (primitive == NWK_NLME_JOIN_REQ) {
		memcpy(&join, ((zb_buf_t *)arg)->buf, sizeof join);
		posted++;
	}
	return ZB_RET_OK;
}

int main(void)
{
	memset(aps_ib.aps_use_ext_panid, 0x11, sizeof aps_ib.aps_use_ext_panid);
	aps_ib.aps_authenticated = 1;
	g_zbNwkCtx.joined = 1;

	zdo_ssRejoinNeeded();
	CHECK(posted == 1);
	CHECK(!join.securityEnabled);
	CHECK(!aps_ib.aps_authenticated);
	CHECK(!aps_ib.aps_use_insecure_join); /* the setting of the application */
	return t_failed != 0;
}
