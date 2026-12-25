/* SOURCES: src/zdo/zdo.c src/zdo/zdo_leave.c src/zbapi/zb_api.c
 * ROLE: ed */
/* zb_setPollRate is compared with the polling that runs, not only with the
 * last value set (zdo.md 4.11); zb_getPollRate is the period that runs, also
 * the 500 ms after a join, which do not use the attribute (zbapi.md). */
#include "zbi.h"
#include "zdo_int.h"
#include "zdo_if.h"
#include "test.h"
#include "fake_timer.h"

nwk_ctx_t g_zbNwkCtx;
aps_pib_attributes_t aps_ib;
zb_info_t g_zbInfo;
ss_info_base_t ss_ib;
const addrExt_t g_zero_addr;
const zdo_attrCfg_t zdoCfgAttrDefault;

u8 APS_BINDING_TABLE_SIZE;
aps_binding_entry_t g_apsBindingTbl[1];

static u32 period(void)
{
	ev_timer_event_t *t = t_running();

	return t != NULL ? t->period : 0;
}

int main(void)
{
	g_zbNwkCtx.joined = 1;

	/* The poll that follows a join, the attribute still 0. */
	zdo_pollStart(500);
	CHECK(zb_getPollRate() == 500);
	zdo_pollStop();
	CHECK(zb_getPollRate() == 0);

	zdo_af_set_syn_rate(3000);
	CHECK(period() == 3000);
	/* A rejoin polls fast; the application sets its own rate again. */
	zdo_pollStart(500);
	zdo_af_set_syn_rate(3000);
	CHECK(period() == 3000);
	/* Polling stopped with the parent. */
	zdo_pollStop();
	zdo_af_set_syn_rate(3000);
	CHECK(period() == 3000);
	/* 0 stops polling that was started apart from the attribute. */
	zdo_af_set_syn_rate(0);
	zdo_pollStart(500);
	zdo_af_set_syn_rate(0);
	CHECK(period() == 0);
	return t_failed != 0;
}
