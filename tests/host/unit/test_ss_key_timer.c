/* SOURCES: src/ss/ss_cmd.c
 * ROLE: router */
/* A link key under negotiation whose timer the pool refused gets it from the
 * one-second tick, so it does not stay pending for ever (ss.md 8.1). */
#include "zbi.h"
#include "ss_int.h"
#include "zbi_tick.h"
#include "test.h"
#include "fake_timer.h"

ss_info_base_t ss_ib;
ss_dev_keyPair_t g_ssDevKeyPair;
ev_timer_event_t *ss_devKeyTimer;
aps_pib_attributes_t aps_ib;
zb_info_t g_zbInfo;
nwk_ctx_t g_zbNwkCtx;
zdo_appIndCb_t *zdoAppIndCbLst;
const addrExt_t g_zero_addr;

int main(void)
{
	ss_ib.ssTimeoutPeriod = 5000;
	ss_keySecondTick();
	CHECK(t_running() == NULL); /* no key pending */
	g_ssDevKeyPair.keyPair.used = 1;
	ss_keySecondTick();
	CHECK(t_running() != NULL && t_running()->period == 5000);
	return t_failed != 0;
}
