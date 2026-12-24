/* SOURCES: src/zdo/zdo_mgr.c
 * ROLE: ed */
/* The rejoin with back off goes on from its own timer callbacks: a timer that
 * is started again there must not be removed by the callback's return. */
#include "zbi.h"
#include "zdo_int.h"
#include "zdo_if.h"
#include "test.h"
#include "fake_timer.h"

u32 TRANSPORT_NETWORK_KEY_WAIT_TIME = 3000;
aps_pib_attributes_t aps_ib;
zb_info_t g_zbInfo;
nwk_ctx_t g_zbNwkCtx;
ss_info_base_t ss_ib;
zdo_appIndCb_t *zdoAppIndCbLst;
zdo_attrCfg_t zdo_cfg_attributes;

static int posted;

zb_buf_t *zb_buf_allocate(void)
{
	static zb_buf_t buf;

	return &buf;
}

u8 tl_zbPrimitivePost(u8 layerQ, u8 primitive, void *arg)
{
	posted++;
	return ZB_RET_OK;
}

u8 zdo_af_get_rejoin_times(void)
{
	return 2;
}

u16 zdo_af_get_rejoin_duration(void)
{
	return 6;
}

u16 zdo_af_get_rejoin_backoff_time(void)
{
	return 30;
}

u16 zdo_af_get_max_rejoin_backoff_time(void)
{
	return 90;
}

int main(void)
{
	int i;

	memset(aps_ib.aps_use_ext_panid, 0x11, sizeof aps_ib.aps_use_ext_panid);
	CHECK(zdo_nwkRejoinWithBackOff(1ul << 11, 3) == ZDO_SUCCESS);
	/* Attempt, attempt, end of the phase, backoff, attempt ... */
	for (i = 0; i < 6; i++) {
		CHECK(t_running() != NULL);
		if (t_running() == NULL) {
			break;
		}
		t_expire(t_running());
		/* Attempts are "rejoin duration" apart, whatever the scan
		 * duration (zdo_api.h). */
		if (i == 0) {
			CHECK(t_running() != NULL && t_running()->period == 6000);
		}
	}
	return t_failed != 0;
}
