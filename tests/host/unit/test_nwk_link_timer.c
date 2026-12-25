/* SOURCES: src/nwk/nwk_link.c src/nwk/nwk_util.c
 * ROLE: router */
/* Link status goes on when the pool had no timer for its period, and not after
 * it was stopped (nwk-tables.md 1). */
#include "zbi.h"
#include "nwk_int.h"
#include "test.h"
#include "fake_timer.h"

zb_info_t g_zbInfo;
nwk_ctx_t g_zbNwkCtx;
sys_diagnostics_t g_sysDiags;
tl_zb_neighbor_entry_t g_zb_neighborTbl;
ss_info_base_t ss_ib;

int main(void)
{
	g_zbNIB.linkStatusPeriod = 15;
	t_poolFull = 1;
	tl_zbNwkLinkStatusStart();
	CHECK(t_running() == NULL);
	nwk_linkSecondTick();
	CHECK(t_running() == NULL);
	t_poolFull = 0;
	nwk_linkSecondTick();
	CHECK(t_running() != NULL && t_running()->period >= 15000);

	tl_zbNwkLinkStatusStop();
	nwk_linkSecondTick();
	CHECK(t_running() == NULL);
	return t_failed != 0;
}
